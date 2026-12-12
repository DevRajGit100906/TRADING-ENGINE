#include <gtest/gtest.h>
#include <cstddef>
#include <cstdint>
#include <ostream>
#include <vector>
#include "me/order_book.hpp"
#include "me/types.hpp"
namespace {
using me::Depth;
using me::DepthLevel;
using me::Event;
using me::EventKind;
using me::OrderType;
using me::RejectReason;
using me::Side;
using Events = std::vector<Event>;
using Levels = std::vector<DepthLevel>;
class OrderBookTest : public ::testing::Test {
protected:
    me::OrderBook book{"TEST", 5, 9000, 11000};
    int64_t now = 0;
    Events buy(uint64_t id, int64_t price, int64_t qty) {
        return book.submit({id, Side::Buy, OrderType::Limit, price, qty, ++now});
    }
    Events sell(uint64_t id, int64_t price, int64_t qty) {
        return book.submit({id, Side::Sell, OrderType::Limit, price, qty, ++now});
    }
    Events market(uint64_t id, Side side, int64_t qty) {
        return book.submit({id, side, OrderType::Market, 0, qty, ++now});
    }
    Events cancel(uint64_t id) { return book.cancel(id, ++now); }
    Events modify(uint64_t id, int64_t new_qty, int64_t new_price) {
        return book.modify(id, new_qty, new_price, ++now);
    }
};
Event accepted(uint64_t seq, int64_t ts, uint64_t id, Side side, int64_t price, int64_t qty) {
    return {seq, EventKind::Accepted, ts, id, 0, side, price, qty, RejectReason::None};
}
Event trade(uint64_t seq, int64_t ts, uint64_t incoming, uint64_t waiting, Side side,
            int64_t price, int64_t qty) {
    return {seq, EventKind::Trade, ts, incoming, waiting, side, price, qty, RejectReason::None};
}
Event cancelled(uint64_t seq, int64_t ts, uint64_t id, Side side, int64_t price, int64_t qty) {
    return {seq, EventKind::Cancelled, ts, id, 0, side, price, qty, RejectReason::None};
}
Event changed(uint64_t seq, int64_t ts, Side side, int64_t price, int64_t total) {
    return {seq, EventKind::BookChanged, ts, 0, 0, side, price, total, RejectReason::None};
}
struct Fill {
    uint64_t incoming;
    uint64_t waiting;
    int64_t price;
    int64_t qty;
    bool operator==(const Fill&) const = default;
};
std::ostream& operator<<(std::ostream& os, const Fill& f) {
    return os << f.incoming << " vs " << f.waiting << " px=" << f.price << " qty=" << f.qty;
}
using Fills = std::vector<Fill>;
Fills fills(const Events& events) {
    Fills out;
    for (const Event& e : events) {
        if (e.kind == EventKind::Trade) {
            out.push_back({e.order_id, e.counter_id, e.price_paise, e.qty});
        }
    }
    return out;
}
void expect_rejected(const Events& events, uint64_t id, RejectReason reason) {
    ASSERT_EQ(events.size(), 1u) << "wanted one Rejected event for id " << id;
    EXPECT_EQ(events[0].kind, EventKind::Rejected) << events[0];
    EXPECT_EQ(events[0].order_id, id) << events[0];
    EXPECT_EQ(events[0].reason, reason)
        << "got " << me::to_string(events[0].reason) << ", wanted " << me::to_string(reason);
}
TEST_F(OrderBookTest, NewBookIsEmpty) {
    EXPECT_EQ(book.depth(5), Depth{});
}
TEST_F(OrderBookTest, LimitWithNothingToMatchWaits) {
    EXPECT_EQ(buy(1, 10000, 70), (Events{
        accepted(1, 1, 1, Side::Buy, 10000, 70),
        changed(2, 1, Side::Buy, 10000, 70),
    }));
    EXPECT_EQ(book.depth(5).bids, (Levels{{10000, 70}}));
}
TEST_F(OrderBookTest, PricesThatDoNotMeetBothWait) {
    buy(1, 10000, 10);
    EXPECT_TRUE(fills(sell(2, 10005, 20)).empty());
    EXPECT_EQ(book.depth(5), (Depth{{{10000, 10}}, {{10005, 20}}}));
}
TEST_F(OrderBookTest, EqualPricesTrade) {
    sell(1, 10000, 10);
    EXPECT_EQ(fills(buy(2, 10000, 10)), (Fills{{2, 1, 10000, 10}}));
    EXPECT_EQ(book.depth(5), Depth{});
}
TEST_F(OrderBookTest, TradeHappensAtTheWaitingPrice) {
    sell(1, 10000, 10);
    EXPECT_EQ(fills(buy(2, 10050, 10)), (Fills{{2, 1, 10000, 10}}));
    buy(3, 10000, 10);
    EXPECT_EQ(fills(sell(4, 9950, 10)), (Fills{{4, 3, 10000, 10}}));
}
TEST_F(OrderBookTest, SmallIncomingPartlyFillsWaitingOrder) {
    sell(1, 10000, 100);
    EXPECT_EQ(fills(buy(2, 10000, 30)), (Fills{{2, 1, 10000, 30}}));
    EXPECT_EQ(book.depth(5), (Depth{{}, {{10000, 70}}}));
}
TEST_F(OrderBookTest, LargeIncomingWaitsWithWhatIsLeft) {
    sell(1, 10000, 30);
    EXPECT_EQ(fills(buy(2, 10000, 100)), (Fills{{2, 1, 10000, 30}}));
    EXPECT_EQ(book.depth(5), (Depth{{{10000, 70}}, {}}));
}
TEST_F(OrderBookTest, TradeKnowsWhoBoughtAndWhoSold) {
    buy(1, 10000, 10);
    const Events events = sell(2, 10000, 10);
    ASSERT_EQ(events.size(), 3u);
    EXPECT_EQ(events[1].kind, EventKind::Trade);
    EXPECT_EQ(events[1].buy_order_id(), 1u);
    EXPECT_EQ(events[1].sell_order_id(), 2u);
}
class WorkedExample : public OrderBookTest {
protected:
    static constexpr uint64_t kEsha = 1, kFarah = 2, kAlice = 3, kCarol = 4, kBob = 5, kYou = 6;
    void SetUp() override {
        buy(kEsha, 9995, 100);
        buy(kFarah, 10000, 70);
        sell(kAlice, 10005, 50);
        sell(kCarol, 10005, 40);
        sell(kBob, 10010, 80);
    }
};
TEST_F(WorkedExample, Buy120) {
    EXPECT_EQ(buy(kYou, 10010, 120), (Events{
        accepted(11, 6, kYou, Side::Buy, 10010, 120),
        trade(12, 6, kYou, kAlice, Side::Buy, 10005, 50),
        trade(13, 6, kYou, kCarol, Side::Buy, 10005, 40),
        changed(14, 6, Side::Sell, 10005, 0),
        trade(15, 6, kYou, kBob, Side::Buy, 10010, 30),
        changed(16, 6, Side::Sell, 10010, 50),
    }));
    EXPECT_EQ(book.depth(5), (Depth{{{10000, 70}, {9995, 100}}, {{10010, 50}}}));
}
TEST_F(WorkedExample, Buy200LeavesThirtyAsTheNewBestBid) {
    EXPECT_EQ(fills(buy(kYou, 10010, 200)), (Fills{
        {kYou, kAlice, 10005, 50},
        {kYou, kCarol, 10005, 40},
        {kYou, kBob, 10010, 80},
    }));
    EXPECT_EQ(book.depth(5), (Depth{{{10010, 30}, {10000, 70}, {9995, 100}}, {}}));
}
TEST_F(OrderBookTest, IncomingBuyTakesTheCheapestSellFirst) {
    sell(1, 10010, 10);
    sell(2, 10000, 10);
    sell(3, 10005, 10);
    EXPECT_EQ(fills(buy(4, 10010, 30)),
              (Fills{{4, 2, 10000, 10}, {4, 3, 10005, 10}, {4, 1, 10010, 10}}));
}
TEST_F(OrderBookTest, IncomingSellTakesTheHighestBuyFirst) {
    buy(1, 9990, 10);
    buy(2, 10000, 10);
    buy(3, 9995, 10);
    EXPECT_EQ(fills(sell(4, 9990, 30)),
              (Fills{{4, 2, 10000, 10}, {4, 3, 9995, 10}, {4, 1, 9990, 10}}));
}
TEST_F(OrderBookTest, SamePriceFillsInArrivalOrder) {
    sell(9, 10000, 10);
    sell(5, 10000, 10);
    sell(1, 10000, 10);
    EXPECT_EQ(fills(buy(20, 10000, 25)),
              (Fills{{20, 9, 10000, 10}, {20, 5, 10000, 10}, {20, 1, 10000, 5}}));
}
TEST_F(OrderBookTest, PartlyFilledOrderStaysAtTheFront) {
    sell(1, 10000, 50);
    sell(2, 10000, 50);
    buy(3, 10000, 20);
    EXPECT_EQ(fills(buy(4, 10000, 40)), (Fills{{4, 1, 10000, 30}, {4, 2, 10000, 10}}));
}
TEST_F(OrderBookTest, MarketBuyTakesSeveralLevels) {
    sell(1, 10000, 10);
    sell(2, 10500, 10);
    EXPECT_EQ(fills(market(3, Side::Buy, 15)), (Fills{{3, 1, 10000, 10}, {3, 2, 10500, 5}}));
    EXPECT_EQ(book.depth(5), (Depth{{}, {{10500, 5}}}));
}
TEST_F(OrderBookTest, MarketSellTakesSeveralLevels) {
    buy(1, 10000, 10);
    buy(2, 9500, 10);
    EXPECT_EQ(fills(market(3, Side::Sell, 15)), (Fills{{3, 1, 10000, 10}, {3, 2, 9500, 5}}));
    EXPECT_EQ(book.depth(5), (Depth{{{9500, 5}}, {}}));
}
TEST_F(OrderBookTest, MarketLeftoverIsCancelledAndNeverWaits) {
    sell(1, 10000, 10);
    EXPECT_EQ(market(2, Side::Buy, 25), (Events{
        accepted(3, 2, 2, Side::Buy, 0, 25),
        trade(4, 2, 2, 1, Side::Buy, 10000, 10),
        changed(5, 2, Side::Sell, 10000, 0),
        cancelled(6, 2, 2, Side::Buy, 0, 15),
    }));
    EXPECT_EQ(book.depth(5), Depth{});
}
TEST_F(OrderBookTest, MarketOnAnEmptyBookIsFullyCancelled) {
    EXPECT_EQ(market(1, Side::Buy, 10), (Events{
        accepted(1, 1, 1, Side::Buy, 0, 10),
        cancelled(2, 1, 1, Side::Buy, 0, 10),
    }));
}
TEST_F(OrderBookTest, MarketIgnoresItsPriceField) {
    sell(1, 10000, 10);
    const Events events = book.submit({2, Side::Buy, OrderType::Market, 1, 10, ++now});
    EXPECT_EQ(fills(events), (Fills{{2, 1, 10000, 10}}));
}
TEST_F(OrderBookTest, CancelRemovesTheOrder) {
    buy(1, 10000, 40);
    buy(2, 10000, 60);
    EXPECT_EQ(cancel(1), (Events{
        cancelled(5, 3, 1, Side::Buy, 10000, 40),
        changed(6, 3, Side::Buy, 10000, 60),
    }));
    EXPECT_EQ(book.depth(5).bids, (Levels{{10000, 60}}));
}
TEST_F(OrderBookTest, CancelReportsOnlyTheSharesStillWaiting) {
    sell(1, 10000, 100);
    buy(2, 10000, 30);
    const Events events = cancel(1);
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events[0].qty, 70);
    EXPECT_EQ(events[1].qty, 0);
    EXPECT_EQ(book.depth(5), Depth{});
}
TEST_F(OrderBookTest, CancelFromTheMiddleKeepsTheQueueInOrder) {
    sell(1, 10000, 10);
    sell(2, 10000, 10);
    sell(3, 10000, 10);
    cancel(2);
    EXPECT_EQ(fills(buy(4, 10000, 20)), (Fills{{4, 1, 10000, 10}, {4, 3, 10000, 10}}));
}
TEST_F(OrderBookTest, CancelUnknownIdIsRejected) {
    expect_rejected(cancel(99), 99, RejectReason::UnknownId);
}
TEST_F(OrderBookTest, CancelTwiceIsRejected) {
    buy(1, 10000, 10);
    cancel(1);
    expect_rejected(cancel(1), 1, RejectReason::UnknownId);
}
TEST_F(OrderBookTest, CancelAfterAFullFillIsRejected) {
    sell(1, 10000, 10);
    buy(2, 10000, 10);
    expect_rejected(cancel(1), 1, RejectReason::UnknownId);
    expect_rejected(cancel(2), 2, RejectReason::UnknownId);
}
TEST_F(OrderBookTest, LoweringQuantityKeepsItsPlace) {
    sell(1, 10000, 50);
    sell(2, 10000, 50);
    EXPECT_EQ(modify(1, 20, 10000), (Events{
        accepted(5, 3, 1, Side::Sell, 10000, 20),
        changed(6, 3, Side::Sell, 10000, 70),
    }));
    EXPECT_EQ(fills(buy(3, 10000, 30)), (Fills{{3, 1, 10000, 20}, {3, 2, 10000, 10}}));
}
TEST_F(OrderBookTest, ModifyThatChangesNothingKeepsItsPlace) {
    sell(1, 10000, 50);
    sell(2, 10000, 50);
    modify(1, 50, 10000);
    EXPECT_EQ(fills(buy(3, 10000, 10)), (Fills{{3, 1, 10000, 10}}));
}
TEST_F(OrderBookTest, RaisingQuantityGoesToTheBack) {
    sell(1, 10000, 50);
    sell(2, 10000, 50);
    EXPECT_EQ(modify(1, 60, 10000), (Events{
        accepted(5, 3, 1, Side::Sell, 10000, 60),
        changed(6, 3, Side::Sell, 10000, 50),
        changed(7, 3, Side::Sell, 10000, 110),
    }));
    EXPECT_EQ(fills(buy(3, 10000, 70)), (Fills{{3, 2, 10000, 50}, {3, 1, 10000, 20}}));
}
TEST_F(OrderBookTest, ChangingPriceMovesToTheBackOfTheNewLevel) {
    sell(1, 10000, 50);
    sell(2, 10005, 50);
    modify(1, 40, 10005);
    EXPECT_EQ(book.depth(5).asks, (Levels{{10005, 90}}));
    EXPECT_EQ(fills(buy(3, 10005, 60)), (Fills{{3, 2, 10005, 50}, {3, 1, 10005, 10}}));
}
TEST_F(OrderBookTest, ModifyToACrossingPriceTrades) {
    buy(1, 9990, 50);
    sell(2, 10000, 30);
    EXPECT_EQ(fills(modify(1, 50, 10000)), (Fills{{1, 2, 10000, 30}}));
    EXPECT_EQ(book.depth(5), (Depth{{{10000, 20}}, {}}));
}
TEST_F(OrderBookTest, ModifiedOrderCanStillBeCancelled) {
    buy(1, 9990, 50);
    modify(1, 60, 9995);
    const Events events = cancel(1);
    ASSERT_EQ(events.size(), 2u);
    EXPECT_EQ(events[0].price_paise, 9995);
    EXPECT_EQ(events[0].qty, 60);
    EXPECT_EQ(book.depth(5), Depth{});
}
TEST_F(OrderBookTest, ModifyUnknownIdIsRejected) {
    expect_rejected(modify(99, 10, 10000), 99, RejectReason::UnknownId);
}
TEST_F(OrderBookTest, RejectedModifyLeavesTheOldOrderAlone) {
    sell(1, 10000, 50);
    sell(2, 10000, 50);
    expect_rejected(modify(1, 0, 10000), 1, RejectReason::ZeroQty);
    expect_rejected(modify(1, 10, 10001), 1, RejectReason::NotTickMultiple);
    expect_rejected(modify(1, 10, 11005), 1, RejectReason::OutsideBand);
    EXPECT_EQ(book.depth(5).asks, (Levels{{10000, 100}}));
    EXPECT_EQ(fills(buy(3, 10000, 10)), (Fills{{3, 1, 10000, 10}}));
}
TEST_F(OrderBookTest, PriceOffTheTickGridIsRejected) {
    expect_rejected(buy(1, 10001, 10), 1, RejectReason::NotTickMultiple);
    EXPECT_EQ(book.depth(5), Depth{});
}
TEST_F(OrderBookTest, PriceOutsideTheBandIsRejected) {
    expect_rejected(buy(1, 8995, 10), 1, RejectReason::OutsideBand);
    expect_rejected(sell(2, 11005, 10), 2, RejectReason::OutsideBand);
    EXPECT_EQ(book.depth(5), Depth{});
}
TEST_F(OrderBookTest, PricesExactlyOnTheBandAreAllowed) {
    buy(1, 9000, 10);
    sell(2, 11000, 10);
    EXPECT_EQ(book.depth(5), (Depth{{{9000, 10}}, {{11000, 10}}}));
}
TEST_F(OrderBookTest, ZeroOrNegativeQuantityIsRejected) {
    expect_rejected(buy(1, 10000, 0), 1, RejectReason::ZeroQty);
    expect_rejected(buy(2, 10000, -5), 2, RejectReason::ZeroQty);
    expect_rejected(market(3, Side::Buy, 0), 3, RejectReason::ZeroQty);
}
TEST_F(OrderBookTest, IdAlreadyWaitingIsRejected) {
    buy(1, 10000, 10);
    expect_rejected(buy(1, 9995, 20), 1, RejectReason::DuplicateId);
    EXPECT_EQ(book.depth(5).bids, (Levels{{10000, 10}}));
}
TEST_F(OrderBookTest, SequenceNumbersNeverSkipAcrossCalls) {
    Events log;
    auto add = [&log](const Events& events) {
        log.insert(log.end(), events.begin(), events.end());
    };
    add(sell(1, 10000, 10));
    add(buy(2, 10001, 10));
    add(buy(3, 10000, 20));
    add(modify(3, 5, 10000));
    add(cancel(3));
    add(cancel(3));
    ASSERT_EQ(log.size(), 12u);
    for (std::size_t i = 0; i < log.size(); ++i) EXPECT_EQ(log[i].seq, i + 1);
}
TEST_F(OrderBookTest, DepthIsBestFirstAndStopsAtTheRequestedLevels) {
    buy(1, 9990, 1);
    buy(2, 10000, 2);
    buy(3, 9995, 3);
    sell(4, 10015, 4);
    sell(5, 10005, 5);
    sell(6, 10010, 6);
    sell(7, 10005, 10);
    EXPECT_EQ(book.depth(2), (Depth{{{10000, 2}, {9995, 3}}, {{10005, 15}, {10010, 6}}}));
    EXPECT_EQ(book.depth(0), Depth{});
}
}
