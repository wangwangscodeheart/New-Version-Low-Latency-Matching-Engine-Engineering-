#ifndef P01_S1_STACK_DIAGNOSTIC_HPP
#define P01_S1_STACK_DIAGNOSTIC_HPP
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>
#include <cstdio>
#include <exception>
#include <new>
#include <typeinfo>

// Ignored-build diagnostic only. Never linked into a project target.
inline const char* p01_stage = "startup";
inline void p01_stack() {
    if (auto error = std::current_exception()) {
        try { std::rethrow_exception(error); }
        catch (const std::bad_alloc& e) { std::fprintf(stderr, "exception=std::bad_alloc (%s)\n", typeid(e).name()); }
        catch (const std::exception& e) { std::fprintf(stderr, "exception=%s what=%s\n", typeid(e).name(), e.what()); }
        catch (...) { std::fputs("exception=non-std\n", stderr); }
    } else std::fputs("exception=none\n", stderr);
    HANDLE process = GetCurrentProcess();
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_LOAD_LINES);
    if (!SymInitialize(process, ".", TRUE)) return;
    void* frames[80];
    const auto count = CaptureStackBackTrace(0, 80, frames, nullptr);
    std::fprintf(stderr, "stage=%s frames=%hu\n", p01_stage, count);
    for (USHORT i = 0; i < count; ++i) {
        struct SymbolBuffer { SYMBOL_INFO symbol; char name[2048]; } buffer{};
        buffer.symbol.SizeOfStruct = sizeof(SYMBOL_INFO);
        buffer.symbol.MaxNameLen = 2048;
        const auto address = reinterpret_cast<DWORD64>(frames[i]);
        DWORD64 displacement = 0;
        IMAGEHLP_LINE64 line{};
        line.SizeOfStruct = sizeof(line);
        DWORD line_displacement = 0;
        if (SymFromAddr(process, address, &displacement, &buffer.symbol)) {
            std::fprintf(stderr, "%02hu %s", i, buffer.symbol.Name);
            if (SymGetLineFromAddr64(process, address, &line_displacement, &line))
                std::fprintf(stderr, " [%s:%lu]", line.FileName, line.LineNumber);
            std::fputc('\n', stderr);
        } else std::fprintf(stderr, "%02hu unresolved=%p\n", i, frames[i]);
    }
    SymCleanup(process);
}
#endif
