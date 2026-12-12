#include "me/order_book.hpp"
#include <algorithm>
#include <iterator>
#include <utility>
namespace me {
    namespace {
        Event make_event(EventKind kind, int64_t ts_ns, uint64_t order_id, uint64_t counter_id, Side side,
                        int64_t price, int64_t qty, RejectReason reason = RejectReason::None) {
            return {0, kind, ts_ns, order_id, counter_id, side, price, qty, reason};
        };
        Event book_changed(int64_t ts_ns, Side side, int64_t price, int64_t new_total) {
            return make_event(EventKind::BookChanged, ts_ns, 0, 0, side, price, new_total);
        };
        Side opposite_of(Side s) {
            return s == Side::Buy ?
            Side::Sell : Side::Buy;
        };
        bool can_trade_at(const Order& o, int64_t price) {
            if (o.type == OrderType::Market) return true;
            return o.side == Side::Buy ? price <= o.price_paise : price >= o.price_paise;
        };
    };
    OrderBook::OrderBook(std::string symbol, int64_t tick_paise, int64_t band_low, int64_t band_high)
        : symbol_(std::move(symbol)), tick_(tick_paise), low_(band_low), high_(band_high) {}
    RejectReason OrderBook::check_price(int64_t price) const {
        if (price % tick_ != 0) return RejectReason::NotTickMultiple;
        if (price < low_ || price > high_) return RejectReason::OutsideBand;
        return RejectReason::None;
    };
    std::vector<Event> OrderBook::submit(const Order& o) {
        std::vector<Event> out;
        RejectReason reason = RejectReason::None;
        if (o.qty <= 0) {
            reason = RejectReason::ZeroQty;
        }
        else if (index_.contains(o.id)) {
            reason = RejectReason::DuplicateId;
        }
        else if (o.type == OrderType::Limit) {
            reason = check_price(o.price_paise);
        };
        if (reason != RejectReason::None) {
            emit(out, make_event(EventKind::Rejected, o.ts_ns, o.id, 0, o.side, o.price_paise, o.qty,
                                reason));
            return out;
        };
        emit(out, make_event(EventKind::Accepted, o.ts_ns, o.id, 0, o.side, o.price_paise, o.qty));
        match_or_rest(o, out);
        return out;
    };
    void OrderBook::match_or_rest(Order o, std::vector<Event>& out) {
        if (o.side == Side::Buy) match(asks_, o, out);
        else                     match(bids_, o, out);
        if (o.qty == 0) return;
        if (o.type == OrderType::Market) {
            emit(out, make_event(EventKind::Cancelled, o.ts_ns, o.id, 0, o.side, o.price_paise, o.qty));
            return;
        }
        if (o.side == Side::Buy) rest(bids_, o, out);
        else                     rest(asks_, o, out);
    }
    template <class Map>
    void OrderBook::match(Map& opposite, Order& o, std::vector<Event>& out) {
        while (o.qty > 0 && !opposite.empty()) {
            auto best = opposite.begin();
            const int64_t price = best->first;
            if (!can_trade_at(o, price)) break;
            Level& level = best->second;
            while (o.qty > 0 && !level.queue.empty()) {
                Order& waiting = level.queue.front();
                const int64_t traded = std::min(o.qty, waiting.qty);
                o.qty -= traded;
                waiting.qty -= traded;
                level.total -= traded;
                emit(out, make_event(EventKind::Trade, o.ts_ns, o.id, waiting.id, o.side, price,
                                    traded));
                if (waiting.qty == 0) {
                    index_.erase(waiting.id);
                    level.queue.pop_front();
                }
            }
            emit(out, book_changed(o.ts_ns, opposite_of(o.side), price, level.total));
            if (level.queue.empty()) opposite.erase(best);
        }
    }
    template <class Map>
    void OrderBook::rest(Map& own, const Order& o, std::vector<Event>& out) {
        Level& level = own[o.price_paise];
        level.queue.push_back(o);
        level.total += o.qty;
        index_[o.id] = {o.side, o.price_paise, std::prev(level.queue.end())};
        emit(out, book_changed(o.ts_ns, o.side, o.price_paise, level.total));
    }
    int64_t OrderBook::remove(const Handle& h) {
        auto remove_from = [&h](auto& levels) {
            auto found = levels.find(h.price);
            Level& level = found->second;
            level.total -= h.it->qty;
            level.queue.erase(h.it);
            const int64_t left = level.total;
            if (level.queue.empty()) levels.erase(found);
            return left;
        };
        return h.side == Side::Buy ? remove_from(bids_) : remove_from(asks_);
    }
    std::vector<Event> OrderBook::cancel(uint64_t id, int64_t ts_ns) {
        std::vector<Event> out;
        auto found = index_.find(id);
        if (found == index_.end()) {
            emit(out, make_event(EventKind::Rejected, ts_ns, id, 0, Side::Buy, 0, 0,
                                RejectReason::UnknownId));
            return out;
        }
        const Handle h = found->second;
        index_.erase(found);
        emit(out, make_event(EventKind::Cancelled, ts_ns, id, 0, h.side, h.price, h.it->qty));
        const int64_t left = remove(h);
        emit(out, book_changed(ts_ns, h.side, h.price, left));
        return out;
    }
    std::vector<Event> OrderBook::modify(uint64_t id, int64_t new_qty, int64_t new_price,
                                        int64_t ts_ns) {
        std::vector<Event> out;
        auto found = index_.find(id);
        RejectReason reason = RejectReason::None;
        if (found == index_.end()) reason = RejectReason::UnknownId;
        else if (new_qty <= 0)     reason = RejectReason::ZeroQty;
        else                       reason = check_price(new_price);
        if (reason != RejectReason::None) {
            emit(out, make_event(EventKind::Rejected, ts_ns, id, 0, Side::Buy, new_price, new_qty,
                                reason));
            return out;
        }
        const Handle h = found->second;
        emit(out, make_event(EventKind::Accepted, ts_ns, id, 0, h.side, new_price, new_qty));
        if (new_price == h.price && new_qty <= h.it->qty) {
            Level& level = h.side == Side::Buy ? bids_.at(h.price) : asks_.at(h.price);
            level.total += new_qty - h.it->qty;
            h.it->qty = new_qty;
            emit(out, book_changed(ts_ns, h.side, h.price, level.total));
            return out;
        };
        index_.erase(found);
        const int64_t left = remove(h);
        emit(out, book_changed(ts_ns, h.side, h.price, left));
        match_or_rest({id, h.side, OrderType::Limit, new_price, new_qty, ts_ns}, out);
        return out;
    };
    Depth OrderBook::depth(int levels) const {
        auto top = [levels](const auto& side) {
            std::vector<DepthLevel> result;
            for (const auto& [price, level] : side) {
                if (static_cast<int>(result.size()) >= levels) break;
                result.push_back({price, level.total});
            };
            return result;
        };
        return {top(bids_), top(asks_)};
    };
};
