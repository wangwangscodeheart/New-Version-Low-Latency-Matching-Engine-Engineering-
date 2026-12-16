#ifndef SYSTEM_EVENTS_HPP
#define SYSTEM_EVENTS_HPP

#include "commands.hpp"
#include "events.hpp"
#include "instrument_id.hpp"
#include "symbol.hpp"
#include "types.hpp"
#include <cstdint>
#include <string>
#include <utility>
#include <variant>

// System events live outside the matching core. They add routing and wall/event
// time context while preserving the existing deterministic Command/EngineEvent
// model used by OrderBook.
struct MarketDataEvent {
    Price price;
    Quantity volume;
    Price bid;
    Price ask;
};

struct OrderEvent {
    Command command;
};

enum class CommandOutcome : uint8_t {
    APPLIED = 0,
    BUSINESS_REJECTED = 1,
    SEQUENCE_REJECTED = 2,
    UNKNOWN_SYMBOL = 3,
    SYSTEM_UNAVAILABLE = 4
};

struct ProcessingLatencyEvent {
    uint64_t nanoseconds;
    CommandOutcome outcome;
    CommandSequence command_sequence;
    OrderId order_id;
};

enum class DataQualitySeverity : uint8_t { WARNING = 0, ERROR = 1 };
enum class DataQualityCode : uint8_t {
    MISSING_FIELD = 0,
    PARSE_ERROR = 1,
    TIMESTAMP_BACKWARDS = 2,
    INVALID_VALUE = 3,
    CROSSED_MARKET = 4,
    PRICE_JUMP = 5,
    STALE_SYMBOL = 6
};

struct DataQualityEvent {
    DataQualitySeverity severity;
    DataQualityCode code;
    std::string message;
};

using SystemEventPayload =
    std::variant<MarketDataEvent, OrderEvent, EngineEvent, ProcessingLatencyEvent,
                 DataQualityEvent>;

enum class SystemEventType : uint8_t {
    MARKET_DATA = 0,
    ORDER = 1,
    TRADE = 2,
    ORDER_RESTED = 3,
    CANCEL = 4,
    ORDER_REJECTED = 5,
    PROCESSING_LATENCY = 6,
    DATA_QUALITY = 7
};

inline bool is_valid_system_event_type(SystemEventType type) noexcept {
    switch (type) {
        case SystemEventType::MARKET_DATA:
        case SystemEventType::ORDER:
        case SystemEventType::TRADE:
        case SystemEventType::ORDER_RESTED:
        case SystemEventType::CANCEL:
        case SystemEventType::ORDER_REJECTED:
        case SystemEventType::PROCESSING_LATENCY:
        case SystemEventType::DATA_QUALITY:
            return true;
    }
    return false;
}

inline SystemEventType to_system_event_type(const EngineEvent& event) noexcept {
    switch (get_event_type(event)) {
        case EventType::TRADE: return SystemEventType::TRADE;
        case EventType::ORDER_RESTED: return SystemEventType::ORDER_RESTED;
        case EventType::ORDER_CANCELLED: return SystemEventType::CANCEL;
        case EventType::ORDER_REJECTED: return SystemEventType::ORDER_REJECTED;
    }
    return SystemEventType::ORDER_REJECTED;
}

struct SystemEvent {
    Timestamp timestamp;
    SystemEventType event_type;
    Symbol symbol;
    SystemEventPayload payload;
    InstrumentId instrument_id{};

    static SystemEvent market_data(Timestamp timestamp, Symbol symbol,
                                   MarketDataEvent event) {
        return SystemEvent{timestamp, SystemEventType::MARKET_DATA,
                           std::move(symbol), std::move(event), InstrumentId{}};
    }

    static SystemEvent order(Timestamp timestamp, Symbol symbol, Command command,
                             InstrumentId instrument_id = InstrumentId()) {
        return SystemEvent{timestamp, SystemEventType::ORDER, std::move(symbol),
                           OrderEvent{std::move(command)}, instrument_id};
    }

    static SystemEvent engine(Timestamp timestamp, Symbol symbol,
                              EngineEvent event,
                              InstrumentId instrument_id = InstrumentId()) {
        const SystemEventType type = to_system_event_type(event);
        return SystemEvent{timestamp, type, std::move(symbol), std::move(event),
                           instrument_id};
    }

    static SystemEvent processing_latency(Timestamp timestamp, Symbol symbol,
                                          ProcessingLatencyEvent event,
                                          InstrumentId instrument_id = InstrumentId()) {
        return SystemEvent{timestamp, SystemEventType::PROCESSING_LATENCY,
                           std::move(symbol), event, instrument_id};
    }

    static SystemEvent data_quality(Timestamp timestamp, Symbol symbol,
                                    DataQualityEvent event) {
        return SystemEvent{timestamp, SystemEventType::DATA_QUALITY,
                           std::move(symbol), std::move(event), InstrumentId{}};
    }
};

inline bool engine_event_matches_system_type(const EngineEvent& event,
                                             SystemEventType type) noexcept {
    switch (type) {
        case SystemEventType::TRADE:
            return std::holds_alternative<TradeEvent>(event) &&
                   std::get<TradeEvent>(event).type == EventType::TRADE;
        case SystemEventType::ORDER_RESTED:
            return std::holds_alternative<OrderRestedEvent>(event) &&
                   std::get<OrderRestedEvent>(event).type == EventType::ORDER_RESTED;
        case SystemEventType::CANCEL:
            return std::holds_alternative<OrderCancelledEvent>(event) &&
                   std::get<OrderCancelledEvent>(event).type == EventType::ORDER_CANCELLED;
        case SystemEventType::ORDER_REJECTED:
            return std::holds_alternative<OrderRejectedEvent>(event) &&
                   std::get<OrderRejectedEvent>(event).type == EventType::ORDER_REJECTED;
        default:
            return false;
    }
}

inline bool is_valid_system_event(const SystemEvent& event) noexcept {
    if (!is_valid_system_event_type(event.event_type)) return false;
    switch (event.event_type) {
        case SystemEventType::MARKET_DATA:
            return std::holds_alternative<MarketDataEvent>(event.payload);
        case SystemEventType::ORDER:
            return std::holds_alternative<OrderEvent>(event.payload);
        case SystemEventType::TRADE:
        case SystemEventType::ORDER_RESTED:
        case SystemEventType::CANCEL:
        case SystemEventType::ORDER_REJECTED:
            return std::holds_alternative<EngineEvent>(event.payload) &&
                   engine_event_matches_system_type(std::get<EngineEvent>(event.payload),
                                                    event.event_type);
        case SystemEventType::PROCESSING_LATENCY:
            return std::holds_alternative<ProcessingLatencyEvent>(event.payload);
        case SystemEventType::DATA_QUALITY:
            return std::holds_alternative<DataQualityEvent>(event.payload);
    }
    return false;
}

#endif
