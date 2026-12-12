#pragma once
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
#include "me/types.hpp"
namespace me {
    class SlowBook {
    public:
        SlowBook(std::string symbol, int64_t tick_paise, int64_t band_low, int64_t band_high);
        std::vector<Event> submit(const Order& o);
        std::vector<Event> cancel(uint64_t id, int64_t ts_ns);
        std::vector<Event> modify(uint64_t id, int64_t new_qty, int64_t new_price, int64_t ts_ns);
        Depth depth(int levels) const;
    private:
        std::optional<std::size_t> find(uint64_t id) const;
        std::optional<std::size_t> best(Side side) const;
        int64_t total_at(Side side, int64_t price) const;
        std::vector<DepthLevel> top(Side side, int levels) const;
        RejectReason check_price(int64_t price) const;
        void process(Order o);
        void log(EventKind kind, int64_t ts_ns, uint64_t order_id, uint64_t counter_id, Side side,
                int64_t price, int64_t qty, RejectReason reason = RejectReason::None);
        void log_level(Side side, int64_t price, int64_t ts_ns);
        std::string symbol_;
        int64_t tick_, low_, high_;
        uint64_t seq_ = 0;
        std::vector<Order> waiting_;
        std::vector<Event> events_;
    };
};
