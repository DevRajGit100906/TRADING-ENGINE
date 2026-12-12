#include "me/slow_book.hpp"
#include <algorithm>
#include <functional>
#include <utility>
namespace me {
SlowBook::SlowBook(std::string symbol, int64_t tick_paise, int64_t band_low, int64_t band_high)
    : symbol_(std::move(symbol)), tick_(tick_paise), low_(band_low), high_(band_high) {}
void SlowBook::log(EventKind kind, int64_t ts_ns, uint64_t order_id, uint64_t counter_id, Side side,
                   int64_t price, int64_t qty, RejectReason reason) {
    events_.push_back({++seq_, kind, ts_ns, order_id, counter_id, side, price, qty, reason});
}
void SlowBook::log_level(Side side, int64_t price, int64_t ts_ns) {
    log(EventKind::BookChanged, ts_ns, 0, 0, side, price, total_at(side, price));
}
std::optional<std::size_t> SlowBook::find(uint64_t id) const {
    for (std::size_t i = 0; i < waiting_.size(); ++i) {
        if (waiting_[i].id == id) return i;
    }
    return std::nullopt;
}
std::optional<std::size_t> SlowBook::best(Side side) const {
    std::optional<std::size_t> pick;
    for (std::size_t i = 0; i < waiting_.size(); ++i) {
        if (waiting_[i].side != side) continue;
        if (!pick) {
            pick = i;
            continue;
        }
        const int64_t price = waiting_[i].price_paise;
        const int64_t current = waiting_[*pick].price_paise;
        if (side == Side::Buy ? price > current : price < current) pick = i;
    }
    return pick;
}
int64_t SlowBook::total_at(Side side, int64_t price) const {
    int64_t total = 0;
    for (const Order& o : waiting_) {
        if (o.side == side && o.price_paise == price) total += o.qty;
    }
    return total;
}
RejectReason SlowBook::check_price(int64_t price) const {
    if (price % tick_ != 0) return RejectReason::NotTickMultiple;
    if (price < low_ || price > high_) return RejectReason::OutsideBand;
    return RejectReason::None;
}
void SlowBook::process(Order o) {
    const Side other = o.side == Side::Buy ? Side::Sell : Side::Buy;
    std::optional<int64_t> level;
    while (o.qty > 0) {
        const auto pick = best(other);
        if (!pick) break;
        Order& w = waiting_[*pick];
        const int64_t price = w.price_paise;
        if (o.type == OrderType::Limit) {
            if (o.side == Side::Buy && price > o.price_paise) break;
            if (o.side == Side::Sell && price < o.price_paise) break;
        }
        if (level && *level != price) log_level(other, *level, o.ts_ns);
        level = price;
        const int64_t traded = std::min(o.qty, w.qty);
        log(EventKind::Trade, o.ts_ns, o.id, w.id, o.side, price, traded);
        o.qty -= traded;
        w.qty -= traded;
        if (w.qty == 0) waiting_.erase(waiting_.begin() + static_cast<std::ptrdiff_t>(*pick));
    }
    if (level) log_level(other, *level, o.ts_ns);
    if (o.qty == 0) return;
    if (o.type == OrderType::Market) {
        log(EventKind::Cancelled, o.ts_ns, o.id, 0, o.side, o.price_paise, o.qty);
        return;
    }
    waiting_.push_back(o);
    log_level(o.side, o.price_paise, o.ts_ns);
}
std::vector<Event> SlowBook::submit(const Order& o) {
    events_.clear();
    RejectReason reason = RejectReason::None;
    if (o.qty <= 0)                      reason = RejectReason::ZeroQty;
    else if (find(o.id))                 reason = RejectReason::DuplicateId;
    else if (o.type == OrderType::Limit) reason = check_price(o.price_paise);
    if (reason != RejectReason::None) {
        log(EventKind::Rejected, o.ts_ns, o.id, 0, o.side, o.price_paise, o.qty, reason);
        return events_;
    }
    log(EventKind::Accepted, o.ts_ns, o.id, 0, o.side, o.price_paise, o.qty);
    process(o);
    return events_;
}
std::vector<Event> SlowBook::cancel(uint64_t id, int64_t ts_ns) {
    events_.clear();
    const auto at = find(id);
    if (!at) {
        log(EventKind::Rejected, ts_ns, id, 0, Side::Buy, 0, 0, RejectReason::UnknownId);
        return events_;
    }
    const Order o = waiting_[*at];
    waiting_.erase(waiting_.begin() + static_cast<std::ptrdiff_t>(*at));
    log(EventKind::Cancelled, ts_ns, id, 0, o.side, o.price_paise, o.qty);
    log_level(o.side, o.price_paise, ts_ns);
    return events_;
}
std::vector<Event> SlowBook::modify(uint64_t id, int64_t new_qty, int64_t new_price,
                                    int64_t ts_ns) {
    events_.clear();
    const auto at = find(id);
    RejectReason reason = RejectReason::None;
    if (!at)               reason = RejectReason::UnknownId;
    else if (new_qty <= 0) reason = RejectReason::ZeroQty;
    else                   reason = check_price(new_price);
    if (reason != RejectReason::None) {
        log(EventKind::Rejected, ts_ns, id, 0, Side::Buy, new_price, new_qty, reason);
        return events_;
    }
    const Order old = waiting_[*at];
    log(EventKind::Accepted, ts_ns, id, 0, old.side, new_price, new_qty);
    if (new_price == old.price_paise && new_qty <= old.qty) {
        waiting_[*at].qty = new_qty;
        log_level(old.side, new_price, ts_ns);
        return events_;
    }
    waiting_.erase(waiting_.begin() + static_cast<std::ptrdiff_t>(*at));
    log_level(old.side, old.price_paise, ts_ns);
    process({id, old.side, OrderType::Limit, new_price, new_qty, ts_ns});
    return events_;
}
std::vector<DepthLevel> SlowBook::top(Side side, int levels) const {
    std::vector<int64_t> prices;
    for (const Order& o : waiting_) {
        if (o.side == side) prices.push_back(o.price_paise);
    }
    if (side == Side::Buy) std::sort(prices.begin(), prices.end(), std::greater<>());
    else                   std::sort(prices.begin(), prices.end());
    prices.erase(std::unique(prices.begin(), prices.end()), prices.end());
    std::vector<DepthLevel> result;
    for (int64_t price : prices) {
        if (static_cast<int>(result.size()) >= levels) break;
        result.push_back({price, total_at(side, price)});
    }
    return result;
}
Depth SlowBook::depth(int levels) const {
    return {top(Side::Buy, levels), top(Side::Sell, levels)};
}
}
