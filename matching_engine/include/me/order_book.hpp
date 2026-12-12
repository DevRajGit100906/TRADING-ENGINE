#pragma once
#include <cstdint>
#include <functional>
#include <list>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>
#include "me/types.hpp"
namespace me {
    class OrderBook {
        public:
            OrderBook(std::string symbol, int64_t tick_paise, int64_t band_low, int64_t band_high);
            std::vector<Event> submit(const Order& o);
            std::vector<Event> cancel(uint64_t id, int64_t ts_ns);
            std::vector<Event> modify(uint64_t id, int64_t new_qty, int64_t new_price, int64_t ts_ns);
            Depth depth(int levels) const;
        private:
            struct Level  {
                int64_t total = 0;
                std::list<Order> queue;
            };
            struct Handle {
                Side side;
                int64_t price;
                std::list<Order>::iterator it;
            };
            RejectReason check_price(int64_t price) const;
            void emit(std::vector<Event>& out, Event e) {
                e.seq = ++seq_;
                out.push_back(e);
            };
            void match_or_rest(Order o, std::vector<Event>& out);
            template <class Map>
            void match(Map& opposite, Order& o, std::vector<Event>& out);
            template <class Map>
            void rest(Map& own, const Order& o, std::vector<Event>& out);
            int64_t remove(const Handle& h);
            std::string symbol_;
            int64_t tick_, low_, high_;
            uint64_t seq_ = 0;
            std::map<int64_t, Level, std::greater<int64_t>> bids_;
            std::map<int64_t, Level> asks_;
            std::unordered_map<uint64_t, Handle> index_;
    };
};
