#include <gtest/gtest.h>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>
#include <vector>
#include "me/order_book.hpp"
#include "me/types.hpp"
#include "random_orders.hpp"
namespace {
constexpr std::size_t kOps = 100'000;
me::OrderBook new_book() {
    return me::OrderBook("TEST", me_test::kTick, me_test::kBandLow, me_test::kBandHigh);
}
void write(std::ostream& log, const std::vector<me::Event>& events) {
    for (const me::Event& e : events) log << e << " ts=" << e.ts_ns << '\n';
}
std::string run(const std::vector<me_test::Op>& ops) {
    me::OrderBook book = new_book();
    std::ostringstream log;
    for (const me_test::Op& op : ops) write(log, apply(book, op));
    return log.str();
}
TEST(Determinism, SameInputTwiceGivesTheSameLog) {
    const std::vector<me_test::Op> ops = me_test::random_ops(7, kOps);
    const std::string first = run(ops);
    const std::string second = run(ops);
    ASSERT_FALSE(first.empty());
    EXPECT_TRUE(first == second) << "the two logs differ";
}
TEST(Determinism, DifferentInputGivesADifferentLog) {
    EXPECT_FALSE(run(me_test::random_ops(7, 1000)) == run(me_test::random_ops(8, 1000)));
}
TEST(Determinism, TwoBooksDoNotAffectEachOther) {
    const std::vector<me_test::Op> ops = me_test::random_ops(7, 1000);
    me::OrderBook a = new_book();
    me::OrderBook b = new_book();
    std::ostringstream log_a;
    std::ostringstream log_b;
    for (const me_test::Op& op : ops) {
        write(log_a, apply(a, op));
        write(log_b, apply(b, op));
    }
    ASSERT_FALSE(log_a.str().empty());
    EXPECT_TRUE(log_a.str() == log_b.str()) << "the two logs differ";
}
TEST(Determinism, SequenceHasNoGapsAndTimeComesFromTheCaller) {
    const std::vector<me_test::Op> ops = me_test::random_ops(7, kOps);
    me::OrderBook book = new_book();
    uint64_t last_seq = 0;
    for (const me_test::Op& op : ops) {
        const std::vector<me::Event> events = apply(book, op);
        for (const me::Event& e : events) {
            ASSERT_EQ(e.seq, last_seq + 1) << op;
            ASSERT_EQ(e.ts_ns, op.order.ts_ns) << op;
            last_seq = e.seq;
        }
    }
    EXPECT_GT(last_seq, kOps);
}
}
