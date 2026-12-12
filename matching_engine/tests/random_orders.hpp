#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <random>
#include <vector>
#include "me/types.hpp"
namespace me_test {
inline constexpr int64_t kTick = 5;
inline constexpr int64_t kBandLow = 9000;
inline constexpr int64_t kBandHigh = 11000;
enum class OpKind { Submit, Cancel, Modify };
struct Op {
    OpKind kind = OpKind::Submit;
    me::Order order;
};
inline std::ostream& operator<<(std::ostream& os, const Op& op) {
    const me::Order& o = op.order;
    switch (op.kind) {
        case OpKind::Submit:
            os << "submit " << me::to_string(o.type) << ' ' << me::to_string(o.side);
            break;
        case OpKind::Cancel: os << "cancel"; break;
        case OpKind::Modify: os << "modify"; break;
    }
    return os << " id=" << o.id << " px=" << o.price_paise << " qty=" << o.qty;
}
template <class Book>
std::vector<me::Event> apply(Book& book, const Op& op) {
    const me::Order& o = op.order;
    switch (op.kind) {
        case OpKind::Submit: return book.submit(o);
        case OpKind::Cancel: return book.cancel(o.id, o.ts_ns);
        case OpKind::Modify: return book.modify(o.id, o.qty, o.price_paise, o.ts_ns);
    }
    return {};
}
inline std::vector<Op> random_ops(uint64_t seed, std::size_t count) {
    std::mt19937_64 rng(seed);
    auto roll = [&rng](int64_t n) {
        return static_cast<int64_t>(rng() % static_cast<uint64_t>(n));
    };
    std::vector<Op> ops;
    ops.reserve(count);
    std::vector<int64_t> price_of{0};
    int64_t mid = 10000;
    auto near_mid = [&] {
        return std::clamp(mid + (roll(41) - 20) * kTick, kBandLow, kBandHigh);
    };
    auto recent_id = [&]() -> uint64_t {
        const auto issued = static_cast<int64_t>(price_of.size()) - 1;
        if (issued == 0) return 1;
        return static_cast<uint64_t>(issued - roll(std::min<int64_t>(issued, 100)));
    };
    auto maybe_break = [&](me::Order& o) {
        switch (roll(100)) {
            case 0: o.price_paise += 1; break;
            case 1: o.price_paise = kBandHigh + kTick; break;
            case 2: o.price_paise = kBandLow - kTick; break;
            case 3: o.qty = 0; break;
            case 4: o.qty = -o.qty; break;
            default: break;
        }
    };
    for (std::size_t i = 0; i < count; ++i) {
        if (roll(10) == 0) {
            mid = std::clamp(mid + (roll(3) - 1) * kTick, int64_t{9300}, int64_t{10700});
        }
        Op op;
        me::Order& o = op.order;
        o.ts_ns = static_cast<int64_t>(i + 1) * 1000;
        const int64_t pick = roll(100);
        if (pick < 70) {
            o.side = roll(2) == 0 ? me::Side::Buy : me::Side::Sell;
            if (pick < 60) {
                o.type = me::OrderType::Limit;
                o.price_paise = near_mid();
                o.qty = 1 + roll(100);
                maybe_break(o);
            } else {
                o.type = me::OrderType::Market;
                o.qty = 1 + roll(100);
            }
            if (roll(25) == 0) {
                o.id = recent_id();
            } else {
                o.id = price_of.size();
                price_of.push_back(o.price_paise);
            }
        } else if (pick < 90) {
            op.kind = OpKind::Cancel;
            o.id = recent_id();
        } else {
            op.kind = OpKind::Modify;
            o.id = recent_id();
            o.qty = 1 + roll(100);
            const bool known = o.id < price_of.size();
            o.price_paise = (known && roll(2) == 0) ? price_of[o.id] : near_mid();
            maybe_break(o);
            if (known) price_of[o.id] = o.price_paise;
        }
        ops.push_back(op);
    }
    return ops;
}
}
