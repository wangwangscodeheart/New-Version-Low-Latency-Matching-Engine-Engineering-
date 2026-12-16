#ifndef MARKET_SNAPSHOT_HPP
#define MARKET_SNAPSHOT_HPP

#include "market_manager.hpp"
#include "snapshot_file.hpp"
#include "snapshot_recovery.hpp"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef ERROR
#undef ERROR
#endif
#else
#include <fcntl.h>
#include <unistd.h>
#endif

struct MarketSnapshotRecoveryResult {
    uint64_t snapshot_sequence = 0;
    std::unique_ptr<MarketManager> markets;
    std::string error;
    bool success() const noexcept { return markets != nullptr && error.empty(); }
};

class MarketSnapshotStore {
    static void durable_flush(const std::filesystem::path& path) {
#ifdef _WIN32
        HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) throw std::runtime_error("Cannot flush manifest");
        const BOOL flushed = FlushFileBuffers(file);
        CloseHandle(file);
        if (!flushed) throw std::runtime_error("Manifest flush failed");
#else
        const int file = ::open(path.c_str(), O_RDONLY);
        if (file < 0) throw std::runtime_error("Cannot flush manifest");
        const int result = ::fsync(file);
        ::close(file);
        if (result != 0) throw std::runtime_error("Manifest flush failed");
#endif
    }

    static uint64_t checksum(const std::string& text) noexcept {
        uint64_t hash = 1469598103934665603ULL;
        for (unsigned char byte : text) {
            hash ^= byte;
            hash *= 1099511628211ULL;
        }
        return hash;
    }

    static uint64_t parse_u64(const std::string& text) {
        if (text.empty() || !std::all_of(text.begin(), text.end(),
                [](char value) { return value >= '0' && value <= '9'; })) {
            throw std::runtime_error("Invalid manifest integer");
        }
        try {
            size_t consumed = 0;
            const uint64_t value = std::stoull(text, &consumed);
            if (consumed != text.size()) throw std::runtime_error("Invalid manifest integer");
            return value;
        } catch (const std::runtime_error&) {
            throw;
        } catch (...) {
            throw std::runtime_error("Invalid manifest integer");
        }
    }

    static void replace_manifest(const std::filesystem::path& temporary,
                                 const std::filesystem::path& current) {
#ifdef _WIN32
        durable_flush(temporary);
        if (!MoveFileExW(temporary.c_str(), current.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            throw std::runtime_error("Atomic manifest replacement failed");
        }
#else
        durable_flush(temporary);
        std::filesystem::rename(temporary, current);
        const std::filesystem::path parent = current.parent_path().empty()
            ? std::filesystem::current_path() : current.parent_path();
        const int directory = ::open(parent.c_str(), O_RDONLY | O_DIRECTORY);
        if (directory < 0) throw std::runtime_error("Cannot open manifest directory");
        const int result = ::fsync(directory);
        ::close(directory);
        if (result != 0) throw std::runtime_error("Manifest directory flush failed");
#endif
    }

public:
    static void save_atomic(const std::filesystem::path& manifest,
                            uint64_t snapshot_sequence,
                            const MarketManager& markets) {
        const std::filesystem::path directory = manifest.parent_path().empty()
            ? std::filesystem::current_path() : manifest.parent_path();
        if (manifest.filename().string().find_first_of(",\r\n") != std::string::npos) {
            throw std::runtime_error("Unsafe snapshot manifest filename");
        }
        if (manifest.filename().empty() || manifest.filename() == "." || manifest.filename() == "..") {
            throw std::runtime_error("Snapshot manifest needs a filename");
        }
        // No generation file may be written before every book passes the
        // output barrier. Snapshot format intentionally excludes pending output.
        // Manifest rows are written in InstrumentId registration order so that
        // loading in row order restores the same Symbol<->InstrumentId mapping.
        const size_t market_count = markets.symbol_count();
        if (market_count == 0 || market_count > 100'000) {
            throw std::runtime_error("Invalid snapshot market count");
        }
        std::vector<Symbol> symbols;
        symbols.reserve(market_count);
        for (size_t i = 0; i < market_count; ++i) {
            const InstrumentId id(static_cast<uint32_t>(i));
            const Symbol* symbol = markets.symbol(id);
            const OrderBook* book = markets.find_book(id);
            if (!symbol || !book || !book->ready_for_commands()) {
                throw std::logic_error("Cannot snapshot a book with unfinished output");
            }
            if (symbol->value().find_first_of(",\r\n") != std::string::npos) {
                throw std::runtime_error("Symbol cannot be encoded in manifest");
            }
            if (book->capacity() == 0) {
                throw std::runtime_error("Invalid snapshot book capacity");
            }
            symbols.push_back(*symbol);
        }
        const std::string generation = manifest.filename().string() + ".g" +
                                       std::to_string(snapshot_sequence);
        std::vector<std::filesystem::path> book_paths;
        book_paths.reserve(symbols.size());
        // Check ALL destinations before the first write, including legacy
        // generations that have no reservation marker. symlink_status also
        // treats dangling symlinks as occupied rather than overwriting them.
        for (size_t index = 0; index < symbols.size(); ++index) {
            const auto path = directory / (generation + "." + std::to_string(index) + ".book");
            auto temporary = path;
            temporary += ".tmp";
            if (std::filesystem::exists(std::filesystem::symlink_status(path)) ||
                std::filesystem::exists(std::filesystem::symlink_status(temporary))) {
                throw std::runtime_error("Snapshot generation path already exists");
            }
            book_paths.push_back(path);
        }
        // A persistent tombstone consumes this generation even if a later
        // write fails. Retry with a new sequence; never recycle it implicitly.
        // Control-plane callers must serialize saves to the same manifest.
        if (!std::filesystem::create_directory(directory / (generation + ".reserved"))) {
            throw std::runtime_error("Snapshot generation already reserved");
        }
        std::ostringstream body;
        body << "DME_MARKET_SNAPSHOT,1," << snapshot_sequence << ','
             << market_count << '\n';
        for (size_t index = 0; index < symbols.size(); ++index) {
            const OrderBook* book = markets.find_book(
                InstrumentId(static_cast<uint32_t>(index)));
            if (!book) throw std::runtime_error("Symbol disappeared during snapshot");
            const Symbol& symbol = symbols[index];
            if (symbol.value().find_first_of(",\r\n") != std::string::npos) {
                throw std::runtime_error("Symbol cannot be encoded in manifest");
            }
            const auto& path = book_paths[index];
            const std::string filename = path.filename().string();
            SnapshotFile::save_atomic(path, snapshot_sequence,
                                      book->create_snapshot());
            body << symbol.value() << ',' << filename << ',' << book->capacity() << '\n';
        }
        const std::string payload = body.str();
        std::filesystem::path temporary = manifest;
        temporary += ".tmp";
        {
            std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
            if (!output) throw std::runtime_error("Cannot create snapshot manifest");
            output << payload << "CHECKSUM," << checksum(payload) << '\n';
            output.flush();
            if (!output) throw std::runtime_error("Cannot write snapshot manifest");
        }
        // Validate every generation file and the temporary manifest before the
        // single commit point makes this generation visible.
        const MarketSnapshotRecoveryResult verified = load(temporary);
        if (!verified.success()) throw std::runtime_error(verified.error);
        replace_manifest(temporary, manifest);
    }

    static MarketSnapshotRecoveryResult load(const std::filesystem::path& manifest) noexcept {
        try {
            std::ifstream input(manifest, std::ios::binary);
            if (!input) throw std::runtime_error("Cannot open snapshot manifest");
            std::vector<std::string> lines;
            std::string line;
            while (std::getline(input, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                lines.push_back(line);
            }
            if (input.bad()) throw std::runtime_error("Cannot read snapshot manifest");
            if (lines.size() < 2 || lines.back().rfind("CHECKSUM,", 0) != 0) {
                throw std::runtime_error("Truncated snapshot manifest");
            }
            std::string payload;
            for (size_t i = 0; i + 1 < lines.size(); ++i) payload += lines[i] + '\n';
            if (parse_u64(lines.back().substr(9)) != checksum(payload)) {
                throw std::runtime_error("Snapshot manifest checksum mismatch");
            }
            std::vector<std::string> header;
            std::stringstream header_stream(lines.front());
            while (std::getline(header_stream, line, ',')) header.push_back(line);
            if (header.size() != 4 || header[0] != "DME_MARKET_SNAPSHOT" || header[1] != "1") {
                throw std::runtime_error("Unsupported snapshot manifest");
            }
            const uint64_t sequence = parse_u64(header[2]);
            const uint64_t count = parse_u64(header[3]);
            if (count == 0 || count != lines.size() - 2 || count > 100'000) {
                throw std::runtime_error("Invalid snapshot manifest count");
            }
            auto restored_markets = std::make_unique<MarketManager>(EmptyMarketManagerTag{});
            const std::filesystem::path directory = manifest.parent_path().empty()
                ? std::filesystem::current_path() : manifest.parent_path();
            for (size_t i = 1; i + 1 < lines.size(); ++i) {
                std::vector<std::string> fields;
                std::stringstream row(lines[i]);
                while (std::getline(row, line, ',')) fields.push_back(line);
                if (fields.size() != 3 || fields[0].empty()) {
                    throw std::runtime_error("Invalid snapshot manifest row");
                }
                const std::filesystem::path filename(fields[1]);
                if (filename != filename.filename()) {
                    throw std::runtime_error("Unsafe snapshot generation path");
                }
                const uint64_t capacity_value = parse_u64(fields[2]);
                if (capacity_value == 0 ||
                    capacity_value > static_cast<uint64_t>(std::numeric_limits<size_t>::max())) {
                    throw std::runtime_error("Invalid snapshot book capacity");
                }
                const size_t capacity = static_cast<size_t>(capacity_value);
                const SnapshotFileData file = SnapshotFile::load(directory / filename);
                if (file.snapshot_sequence != sequence) {
                    throw std::runtime_error("Mixed snapshot generations");
                }
                SnapshotRestoreResult restored = SnapshotRecovery::restore(file.snapshot, capacity);
                if (!restored.success()) {
                    throw std::runtime_error(std::string("Invalid book snapshot: ") +
                                             to_string(restored.error));
                }
                const Symbol symbol(fields[0]);
                if (restored_markets->contains(symbol)) {
                    throw std::runtime_error("Duplicate symbol in snapshot manifest");
                }
                restored_markets->install_restored_book(symbol,
                                                        std::move(restored.book));
            }
            return MarketSnapshotRecoveryResult{sequence, std::move(restored_markets), {}};
        } catch (const std::exception& error) {
            try {
                return MarketSnapshotRecoveryResult{0, nullptr, error.what()};
            } catch (...) {
                return MarketSnapshotRecoveryResult{0, nullptr, {}};
            }
        } catch (...) {
            return MarketSnapshotRecoveryResult{0, nullptr, {}};
        }
    }
};

#endif
