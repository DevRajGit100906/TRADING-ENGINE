#include <gtest/gtest.h>
#include <cstddef>
#include <cstdint>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "me/order_book.hpp"
#include "me/slow_book.hpp"
#include "me/types.hpp"
#include "random_orders.hpp"
namespace {
using me::EventKind;
using me::RejectReason;
using me_test::kBandHigh;
using me_test::kBandLow;
using me_test::kTick;
constexpr uint64_t kSessions = 100;
constexpr std::size_t kOpsPerSession = 10'000;
TEST(Differential, OneMillionRandomOrders) {
    std::map<EventKind, int64_t> kinds;
    std::map<RejectReason, int64_t> reasons;
    for (uint64_t seed = 1; seed <= kSessions; ++seed) {
        me::OrderBook fast("TEST", kTick, kBandLow, kBandHigh);
        me::SlowBook slow("TEST", kTick, kBandLow, kBandHigh);
        const std::vector<me_test::Op> ops = me_test::random_ops(seed, kOpsPerSession);
        for (std::size_t i = 0; i < ops.size(); ++i) {
            auto where = [&] {
                std::ostringstream os;
                os << "seed " << seed << ", op " << i << ": " << ops[i];
                return os.str();
            };
            const std::vector<me::Event> fast_events = apply(fast, ops[i]);
            const std::vector<me::Event> slow_events = apply(slow, ops[i]);
            ASSERT_EQ(fast_events, slow_events) << where();
            const me::Depth depth = fast.depth(5);
            const me::Depth slow_depth = slow.depth(5);
            ASSERT_EQ(depth.bids, slow_depth.bids) << where();
            ASSERT_EQ(depth.asks, slow_depth.asks) << where();
            if (!depth.bids.empty() && !depth.asks.empty()) {
                ASSERT_LT(depth.bids[0].price_paise, depth.asks[0].price_paise)
                    << "best bid is not below best ask. " << where();
            }
            for (const me::DepthLevel& level : depth.bids) ASSERT_GT(level.qty, 0) << where();
            for (const me::DepthLevel& level : depth.asks) ASSERT_GT(level.qty, 0) << where();
            for (const me::Event& e : fast_events) {
                ++kinds[e.kind];
                if (e.kind == EventKind::Rejected) ++reasons[e.reason];
            }
        }
        ASSERT_EQ(fast.depth(1000), slow.depth(1000)) << "final book differs, seed " << seed;
    }
    for (EventKind k : {EventKind::Accepted, EventKind::Rejected, EventKind::Trade,
                        EventKind::Cancelled, EventKind::BookChanged}) {
        EXPECT_GT(kinds[k], 1000) << me::to_string(k);
    }
    for (RejectReason r : {RejectReason::NotTickMultiple, RejectReason::OutsideBand,
                           RejectReason::ZeroQty, RejectReason::UnknownId,
                           RejectReason::DuplicateId}) {
        EXPECT_GT(reasons[r], 1000) << me::to_string(r);
    }
}
}
