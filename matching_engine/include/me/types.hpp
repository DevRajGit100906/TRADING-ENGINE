#pragma once
#include <cstdint>
#include <ostream>
#include <vector>
namespace me {
    enum class Side : uint8_t {
        Buy,
        Sell
    };
    enum class OrderType : uint8_t {
        Limit,
        Market
    };
    struct Order {
        uint64_t id = 0;
        Side side = Side::Buy;
        OrderType type = OrderType::Limit;
        int64_t price_paise = 0;
        int64_t qty = 0;
        int64_t ts_ns = 0;
        bool operator==(const Order&) const = default;
    };
    enum class EventKind : uint8_t {
        Accepted,
        Rejected,
        Trade,
        Cancelled,
        BookChanged
    };
    enum class RejectReason : uint8_t {
        None,
        NotTickMultiple,
        OutsideBand,
        ZeroQty,
        UnknownId,
        DuplicateId
    };
    struct Event {
        uint64_t seq = 0;
        EventKind kind = EventKind::Accepted;
        int64_t ts_ns = 0;
        uint64_t order_id = 0;
        uint64_t counter_id = 0;
        Side side = Side::Buy;
        int64_t price_paise = 0;
        int64_t qty = 0;
        RejectReason reason = RejectReason::None;
        constexpr uint64_t buy_order_id() const {
            return side == Side::Buy ? order_id : counter_id;
        };
        constexpr uint64_t sell_order_id() const {
            return side == Side::Buy ? counter_id : order_id;
        };
        bool operator==(const Event&) const = default;
    };
    struct DepthLevel {
        int64_t price_paise = 0;
        int64_t qty = 0;
        bool operator==(const DepthLevel&) const = default;
    };
    struct Depth {
        std::vector<DepthLevel> bids;
        std::vector<DepthLevel> asks;
        bool operator==(const Depth&) const = default;
    };
    inline const char* to_string(Side s) {
        return s == Side::Buy ? "BUY" : "SELL";
    };
    inline const char* to_string(OrderType t) {
        return t == OrderType::Limit ? "LIMIT" : "MARKET";
    };
    inline const char* to_string(EventKind k) {
        switch (k) {
            case EventKind::Accepted: return "ACCEPTED";
            case EventKind::Rejected: return "REJECTED";
            case EventKind::Trade: return "TRADE";
            case EventKind::Cancelled: return "CANCELLED";
            case EventKind::BookChanged: return "BOOK_CHANGED";
        };
        return "UNKNOWN";
    };
    inline const char* to_string(RejectReason r) {
        switch (r) {
            case RejectReason::None: return "NONE";
            case RejectReason::NotTickMultiple: return "NOT_TICK_MULTIPLE";
            case RejectReason::OutsideBand: return "OUTSIDE_BAND";
            case RejectReason::ZeroQty: return "ZERO_QTY";
            case RejectReason::UnknownId: return "UNKNOWN_ID";
            case RejectReason::DuplicateId: return "DUPLICATE_ID";
        };
        return "UNKNOWN";
    };
    inline std::ostream& operator<<(std::ostream& os, const Event& e) {
        os << '#' << e.seq << ' ' << to_string(e.kind) << " id=" << e.order_id;
        if (e.kind == EventKind::Trade)    os << " vs=" << e.counter_id;
        if (e.kind == EventKind::Rejected) os << " reason=" << to_string(e.reason);
        return os << ' ' << to_string(e.side)
                    << " px=" << e.price_paise << " qty=" << e.qty;
    };
};
