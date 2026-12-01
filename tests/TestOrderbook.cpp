#include <gtest/gtest.h>
#include "Orderbook.h"

#include <algorithm>
#include <cstdint>
#include <random>
#include <vector>

// These tests describe the *intended* behaviour of a price-time priority
// limit order book. Orders are created with explicit IDs so tests are
// deterministic and independent of Order::countId.

namespace
{
    Order limit(uint64_t id, OrderSide side, uint64_t qty, int64_t px)
    {
        return Order(id, OrderType::Limit, side, qty, px);
    }

    Order market(uint64_t id, OrderSide side, uint64_t qty)
    {
        return Order(id, OrderType::Market, side, qty);
    }

    constexpr auto Buy = OrderSide::Buy;
    constexpr auto Sell = OrderSide::Sell;

    // Remaining quantity of a resting order, or 0 if it is not in the book.
    uint64_t remainingOf(const Orderbook& book, uint64_t id)
    {
        const auto& orders = book.getOrders();
        auto it = orders.find(id);
        return it == orders.end() ? 0 : it->second.getRemainingQuantity();
    }

    bool hasOrder(const Orderbook& book, uint64_t id)
    {
        return book.contains(id);
    }

    // Walks a level's linked list head -> tail and returns the order IDs.
    std::vector<uint64_t> queueAt(const std::map<int64_t, priceLevel>& levels, int64_t px)
    {
        std::vector<uint64_t> ids;
        auto it = levels.find(px);
        if (it == levels.end()) return ids;
        for (Order* o = it->second.head; o; o = o->getNextOrder())
            ids.push_back(o->getID());
        return ids;
    }

    // Checks the structural invariants every book state must satisfy.
    void expectConsistent(const Orderbook& book)
    {
        auto orders = book.getOrders();
        size_t ordersInLevels = 0;

        auto checkSide = [&](const std::map<int64_t, priceLevel>& levels, OrderSide side)
        {
            for (const auto& [px, level] : levels)
            {
                EXPECT_EQ(level.price, px);
                EXPECT_NE(level.head, nullptr) << "empty price level left in book at " << px;
                EXPECT_GT(level.quantity, 0u) << "zero-quantity level at " << px;

                uint64_t sum = 0;
                Order* prev = nullptr;
                for (Order* o = level.head; o; o = o->getNextOrder())
                {
                    EXPECT_EQ(o->getPrevOrder(), prev) << "broken prev link at " << px;
                    EXPECT_EQ(o->getPrice(), px);
                    EXPECT_EQ(o->getSide(), side);
                    EXPECT_GT(o->getRemainingQuantity(), 0u);
                    EXPECT_EQ(orders.count(o->getID()), 1u);
                    sum += o->getRemainingQuantity();
                    prev = o;
                    ++ordersInLevels;
                }
                EXPECT_EQ(level.tail, prev) << "tail mismatch at " << px;
                EXPECT_EQ(level.quantity, sum) << "level quantity != sum of orders at " << px;
            }
        };

        auto bids = book.getBidPriceLevels();
        auto asks = book.getAskPriceLevels();
        checkSide(bids, Buy);
        checkSide(asks, Sell);
        EXPECT_EQ(ordersInLevels, orders.size()) << "orders map and price levels disagree";

        if (!bids.empty() && !asks.empty())
            EXPECT_LT(bids.rbegin()->first, asks.begin()->first) << "book is crossed";
    }
}

// ---------------------------------------------------------------------------
// Order
// ---------------------------------------------------------------------------

TEST(Order, constructs_with_explicit_id)
{
    Order o = limit(42, Buy, 100, 1050);
    EXPECT_EQ(o.getID(), 42u);
    EXPECT_EQ(o.getType(), OrderType::Limit);
    EXPECT_EQ(o.getSide(), Buy);
    EXPECT_EQ(o.getPrice(), 1050);
    EXPECT_EQ(o.getInitialQuantity(), 100u);
    EXPECT_EQ(o.getRemainingQuantity(), 100u);
    EXPECT_EQ(o.getFillQuantity(), 0u);
    EXPECT_EQ(o.getNextOrder(), nullptr);
    EXPECT_EQ(o.getPrevOrder(), nullptr);
}

TEST(Order, auto_ids_are_unique_and_increasing)
{
    Order a(OrderType::Limit, Buy, 1, 1);
    Order b(OrderType::Limit, Buy, 1, 1);
    EXPECT_EQ(b.getID(), a.getID() + 1);
}

TEST(Order, fill_reduces_remaining_and_tracks_filled)
{
    Order o = limit(1, Sell, 100, 10);
    o.fill(30);
    EXPECT_EQ(o.getRemainingQuantity(), 70u);
    EXPECT_EQ(o.getFillQuantity(), 30u);
    o.fill(70);
    EXPECT_EQ(o.getRemainingQuantity(), 0u);
    EXPECT_EQ(o.getFillQuantity(), 100u);
}

// ---------------------------------------------------------------------------
// Resting orders (no crossing)
// ---------------------------------------------------------------------------

TEST(Resting, empty_book)
{
    Orderbook book;
    EXPECT_TRUE(book.getOrders().empty());
    EXPECT_TRUE(book.getBidPriceLevels().empty());
    EXPECT_TRUE(book.getAskPriceLevels().empty());
}

TEST(Resting, limit_buy_rests_on_bid_side)
{
    Orderbook book;
    book.add(limit(1, Buy, 100, 1000));

    auto bids = book.getBidPriceLevels();
    ASSERT_EQ(bids.size(), 1u);
    EXPECT_EQ(bids.at(1000).quantity, 100u);
    EXPECT_TRUE(book.getAskPriceLevels().empty());
    EXPECT_TRUE(hasOrder(book, 1));
    expectConsistent(book);
}

TEST(Resting, limit_sell_rests_on_ask_side)
{
    Orderbook book;
    book.add(limit(1, Sell, 100, 1000));

    auto asks = book.getAskPriceLevels();
    ASSERT_EQ(asks.size(), 1u);
    EXPECT_EQ(asks.at(1000).quantity, 100u);
    EXPECT_TRUE(book.getBidPriceLevels().empty());
    expectConsistent(book);
}

TEST(Resting, non_crossing_orders_both_rest)
{
    Orderbook book;
    book.add(limit(1, Buy, 100, 99));
    book.add(limit(2, Sell, 100, 101));

    EXPECT_EQ(book.getOrders().size(), 2u);
    EXPECT_EQ(book.getBidPriceLevels().at(99).quantity, 100u);
    EXPECT_EQ(book.getAskPriceLevels().at(101).quantity, 100u);
    expectConsistent(book);
}

TEST(Resting, same_price_orders_queue_in_fifo_order)
{
    Orderbook book;
    book.add(limit(1, Buy, 10, 500));
    book.add(limit(2, Buy, 20, 500));
    book.add(limit(3, Buy, 30, 500));

    auto bids = book.getBidPriceLevels();
    ASSERT_EQ(bids.size(), 1u);
    EXPECT_EQ(bids.at(500).quantity, 60u);
    EXPECT_EQ(bids.at(500).head->getID(), 1u);
    EXPECT_EQ(bids.at(500).tail->getID(), 3u);
    EXPECT_EQ(queueAt(bids, 500), (std::vector<uint64_t>{1, 2, 3}));
    expectConsistent(book);
}

TEST(Resting, different_prices_create_separate_levels)
{
    Orderbook book;
    book.add(limit(1, Sell, 10, 105));
    book.add(limit(2, Sell, 10, 103));
    book.add(limit(3, Sell, 10, 104));

    auto asks = book.getAskPriceLevels();
    ASSERT_EQ(asks.size(), 3u);
    EXPECT_EQ(asks.begin()->first, 103);  // best ask is lowest
    expectConsistent(book);
}

TEST(Resting, duplicate_id_is_ignored)
{
    Orderbook book;
    book.add(limit(1, Buy, 10, 100));
    book.add(limit(1, Buy, 50, 100));

    EXPECT_EQ(book.getOrders().size(), 1u);
    EXPECT_EQ(book.getBidPriceLevels().at(100).quantity, 10u);
    expectConsistent(book);
}

TEST(Resting, zero_quantity_order_is_not_added)
{
    Orderbook book;
    book.add(limit(1, Buy, 0, 100));
    EXPECT_TRUE(book.getOrders().empty());
    EXPECT_TRUE(book.getBidPriceLevels().empty());
}

TEST(Resting, market_order_on_empty_book_does_not_rest)
{
    Orderbook book;
    book.add(market(1, Buy, 100));
    book.add(market(2, Sell, 100));
    EXPECT_TRUE(book.getOrders().empty());
    EXPECT_TRUE(book.getBidPriceLevels().empty());
    EXPECT_TRUE(book.getAskPriceLevels().empty());
}

// ---------------------------------------------------------------------------
// Remove
// ---------------------------------------------------------------------------

TEST(Remove, removing_head_relinks_queue)
{
    Orderbook book;
    book.add(limit(1, Buy, 10, 100));
    book.add(limit(2, Buy, 20, 100));
    book.add(limit(3, Buy, 30, 100));

    book.remove(1);

    auto bids = book.getBidPriceLevels();
    EXPECT_EQ(queueAt(bids, 100), (std::vector<uint64_t>{2, 3}));
    EXPECT_EQ(bids.at(100).quantity, 50u);
    EXPECT_FALSE(hasOrder(book, 1));
    expectConsistent(book);
}

TEST(Remove, removing_middle_relinks_queue)
{
    Orderbook book;
    book.add(limit(1, Sell, 10, 100));
    book.add(limit(2, Sell, 20, 100));
    book.add(limit(3, Sell, 30, 100));

    book.remove(2);

    auto asks = book.getAskPriceLevels();
    EXPECT_EQ(queueAt(asks, 100), (std::vector<uint64_t>{1, 3}));
    EXPECT_EQ(asks.at(100).quantity, 40u);
    expectConsistent(book);
}

TEST(Remove, removing_tail_relinks_queue)
{
    Orderbook book;
    book.add(limit(1, Buy, 10, 100));
    book.add(limit(2, Buy, 20, 100));

    book.remove(2);

    auto bids = book.getBidPriceLevels();
    EXPECT_EQ(queueAt(bids, 100), (std::vector<uint64_t>{1}));
    EXPECT_EQ(bids.at(100).tail->getID(), 1u);
    EXPECT_EQ(bids.at(100).quantity, 10u);
    expectConsistent(book);
}

TEST(Remove, removing_last_order_removes_price_level)
{
    Orderbook book;
    book.add(limit(1, Buy, 10, 100));
    book.add(limit(2, Buy, 10, 99));

    book.remove(1);

    auto bids = book.getBidPriceLevels();
    EXPECT_EQ(bids.count(100), 0u) << "empty level should not linger as best bid";
    EXPECT_EQ(bids.rbegin()->first, 99);
    expectConsistent(book);
}

TEST(Remove, unknown_id_throws)
{
    Orderbook book;
    EXPECT_THROW(book.remove(999), std::out_of_range);
}

TEST(Remove, can_add_again_after_remove)
{
    Orderbook book;
    book.add(limit(1, Buy, 10, 100));
    book.remove(1);
    book.add(limit(2, Buy, 25, 100));

    auto bids = book.getBidPriceLevels();
    EXPECT_EQ(queueAt(bids, 100), (std::vector<uint64_t>{2}));
    EXPECT_EQ(bids.at(100).quantity, 25u);
    expectConsistent(book);
}

// ---------------------------------------------------------------------------
// Limit buy matching against asks
// ---------------------------------------------------------------------------

TEST(LimitBuy, exact_fill_clears_both_orders)
{
    Orderbook book;
    book.add(limit(1, Sell, 100, 1000));
    book.add(limit(2, Buy, 100, 1000));

    EXPECT_TRUE(book.getOrders().empty());
    EXPECT_TRUE(book.getAskPriceLevels().empty());
    EXPECT_TRUE(book.getBidPriceLevels().empty());
}

TEST(LimitBuy, crosses_at_better_price)
{
    Orderbook book;
    book.add(limit(1, Sell, 100, 990));
    book.add(limit(2, Buy, 100, 1000));

    EXPECT_TRUE(book.getOrders().empty());
}

TEST(LimitBuy, partially_fills_resting_ask)
{
    Orderbook book;
    book.add(limit(1, Sell, 100, 1000));
    book.add(limit(2, Buy, 30, 1000));

    EXPECT_EQ(remainingOf(book, 1), 70u);
    EXPECT_FALSE(hasOrder(book, 2));
    EXPECT_EQ(book.getAskPriceLevels().at(1000).quantity, 70u);
    EXPECT_TRUE(book.getBidPriceLevels().empty());
    expectConsistent(book);
}

TEST(LimitBuy, remainder_rests_at_limit_price)
{
    Orderbook book;
    book.add(limit(1, Sell, 40, 1000));
    book.add(limit(2, Buy, 100, 1000));

    EXPECT_TRUE(book.getAskPriceLevels().empty());
    EXPECT_EQ(remainingOf(book, 2), 60u);
    EXPECT_EQ(book.getBidPriceLevels().at(1000).quantity, 60u);
    expectConsistent(book);
}

TEST(LimitBuy, does_not_cross_above_limit)
{
    Orderbook book;
    book.add(limit(1, Sell, 100, 1001));
    book.add(limit(2, Buy, 100, 1000));

    EXPECT_EQ(remainingOf(book, 1), 100u);
    EXPECT_EQ(remainingOf(book, 2), 100u);
    expectConsistent(book);
}

TEST(LimitBuy, sweeps_levels_best_price_first_and_stops_at_limit)
{
    Orderbook book;
    book.add(limit(1, Sell, 10, 101));
    book.add(limit(2, Sell, 10, 102));
    book.add(limit(3, Sell, 10, 103));
    book.add(limit(4, Buy, 25, 102));

    // 101 and 102 consumed (20), 103 untouched, 5 left rests at 102.
    auto asks = book.getAskPriceLevels();
    ASSERT_EQ(asks.size(), 1u);
    EXPECT_EQ(asks.begin()->first, 103);
    EXPECT_EQ(remainingOf(book, 3), 10u);
    EXPECT_EQ(remainingOf(book, 4), 5u);
    EXPECT_EQ(book.getBidPriceLevels().at(102).quantity, 5u);
    expectConsistent(book);
}

TEST(LimitBuy, fills_in_time_priority_within_level)
{
    Orderbook book;
    book.add(limit(1, Sell, 10, 100));
    book.add(limit(2, Sell, 10, 100));
    book.add(limit(3, Sell, 10, 100));
    book.add(limit(4, Buy, 15, 100));

    EXPECT_FALSE(hasOrder(book, 1));          // fully filled first
    EXPECT_EQ(remainingOf(book, 2), 5u);      // then partially
    EXPECT_EQ(remainingOf(book, 3), 10u);     // untouched
    EXPECT_EQ(queueAt(book.getAskPriceLevels(), 100), (std::vector<uint64_t>{2, 3}));
    EXPECT_EQ(book.getAskPriceLevels().at(100).quantity, 15u);
    expectConsistent(book);
}

// ---------------------------------------------------------------------------
// Limit sell matching against bids (best bid = highest price)
// ---------------------------------------------------------------------------

TEST(LimitSell, exact_fill_clears_both_orders)
{
    Orderbook book;
    book.add(limit(1, Buy, 100, 1000));
    book.add(limit(2, Sell, 100, 1000));

    EXPECT_TRUE(book.getOrders().empty());
    EXPECT_TRUE(book.getBidPriceLevels().empty());
    EXPECT_TRUE(book.getAskPriceLevels().empty());
}

TEST(LimitSell, partially_fills_resting_bid)
{
    Orderbook book;
    book.add(limit(1, Buy, 100, 1000));
    book.add(limit(2, Sell, 30, 1000));

    EXPECT_EQ(remainingOf(book, 1), 70u);
    EXPECT_FALSE(hasOrder(book, 2));
    EXPECT_EQ(book.getBidPriceLevels().at(1000).quantity, 70u);
    expectConsistent(book);
}

TEST(LimitSell, matches_highest_bid_first)
{
    Orderbook book;
    book.add(limit(1, Buy, 10, 98));
    book.add(limit(2, Buy, 10, 100));
    book.add(limit(3, Buy, 10, 99));
    book.add(limit(4, Sell, 10, 97));

    EXPECT_FALSE(hasOrder(book, 2));   // 100 is the best bid
    EXPECT_EQ(remainingOf(book, 1), 10u);
    EXPECT_EQ(remainingOf(book, 3), 10u);
    expectConsistent(book);
}

TEST(LimitSell, sweeps_bids_and_stops_at_limit)
{
    Orderbook book;
    book.add(limit(1, Buy, 10, 103));
    book.add(limit(2, Buy, 10, 102));
    book.add(limit(3, Buy, 10, 101));
    book.add(limit(4, Sell, 25, 102));

    auto bids = book.getBidPriceLevels();
    ASSERT_EQ(bids.size(), 1u);
    EXPECT_EQ(bids.begin()->first, 101);
    EXPECT_EQ(remainingOf(book, 4), 5u);
    EXPECT_EQ(book.getAskPriceLevels().at(102).quantity, 5u);
    expectConsistent(book);
}

TEST(LimitSell, does_not_cross_below_limit)
{
    Orderbook book;
    book.add(limit(1, Buy, 100, 999));
    book.add(limit(2, Sell, 100, 1000));

    EXPECT_EQ(remainingOf(book, 1), 100u);
    EXPECT_EQ(remainingOf(book, 2), 100u);
    expectConsistent(book);
}

// ---------------------------------------------------------------------------
// Market orders
// ---------------------------------------------------------------------------

TEST(Market, buy_partially_consumes_best_ask)
{
    Orderbook book;
    book.add(limit(1, Sell, 100, 1000));
    book.add(market(2, Buy, 40));

    EXPECT_EQ(remainingOf(book, 1), 60u);
    EXPECT_FALSE(hasOrder(book, 2));
    EXPECT_EQ(book.getAskPriceLevels().at(1000).quantity, 60u);
    expectConsistent(book);
}

TEST(Market, buy_sweeps_multiple_levels)
{
    Orderbook book;
    book.add(limit(1, Sell, 10, 100));
    book.add(limit(2, Sell, 10, 200));
    book.add(limit(3, Sell, 10, 300));
    book.add(market(4, Buy, 25));

    auto asks = book.getAskPriceLevels();
    ASSERT_EQ(asks.size(), 1u);
    EXPECT_EQ(remainingOf(book, 3), 5u);
    EXPECT_TRUE(book.getBidPriceLevels().empty());
    expectConsistent(book);
}

TEST(Market, buy_larger_than_book_empties_it_and_does_not_rest)
{
    Orderbook book;
    book.add(limit(1, Sell, 10, 100));
    book.add(limit(2, Sell, 10, 101));
    book.add(market(3, Buy, 1000));

    EXPECT_TRUE(book.getOrders().empty());
    EXPECT_TRUE(book.getAskPriceLevels().empty());
    EXPECT_TRUE(book.getBidPriceLevels().empty());
}

TEST(Market, sell_consumes_highest_bid_first)
{
    Orderbook book;
    book.add(limit(1, Buy, 10, 99));
    book.add(limit(2, Buy, 10, 100));
    book.add(market(3, Sell, 15));

    EXPECT_FALSE(hasOrder(book, 2));
    EXPECT_EQ(remainingOf(book, 1), 5u);
    expectConsistent(book);
}

TEST(Market, sell_larger_than_book_empties_it_and_does_not_rest)
{
    Orderbook book;
    book.add(limit(1, Buy, 10, 100));
    book.add(market(2, Sell, 50));

    EXPECT_TRUE(book.getOrders().empty());
    EXPECT_TRUE(book.getBidPriceLevels().empty());
    EXPECT_TRUE(book.getAskPriceLevels().empty());
}

// ---------------------------------------------------------------------------
// Randomised comparison against a naive reference book
// ---------------------------------------------------------------------------

namespace
{
    struct RefOrder { uint64_t id; OrderSide side; int64_t px; uint64_t qty; uint64_t seq; };

    // Deliberately simple O(n) price-time priority book used as an oracle.
    struct ReferenceBook
    {
        std::vector<RefOrder> resting;
        uint64_t seq = 0;

        void add(uint64_t id, OrderType type, OrderSide side, uint64_t qty, int64_t px)
        {
            for (const auto& r : resting) if (r.id == id) return;

            while (qty > 0)
            {
                auto best = resting.end();
                for (auto it = resting.begin(); it != resting.end(); ++it)
                {
                    if (it->side == side) continue;
                    bool crosses = type == OrderType::Market ||
                                   (side == Buy ? it->px <= px : it->px >= px);
                    if (!crosses) continue;
                    if (best == resting.end()) { best = it; continue; }
                    bool better = side == Buy ? it->px < best->px : it->px > best->px;
                    if (better || (it->px == best->px && it->seq < best->seq)) best = it;
                }
                if (best == resting.end()) break;
                uint64_t traded = std::min(qty, best->qty);
                qty -= traded;
                best->qty -= traded;
                if (best->qty == 0) resting.erase(best);
            }
            if (qty > 0 && type == OrderType::Limit)
                resting.push_back({id, side, px, qty, seq++});
        }

        void remove(uint64_t id)
        {
            resting.erase(std::remove_if(resting.begin(), resting.end(),
                          [id](const RefOrder& r) { return r.id == id; }), resting.end());
        }
    };
}

TEST(Randomised, matches_reference_book)
{
    std::mt19937_64 rng(12345);
    Orderbook book;
    ReferenceBook ref;
    std::vector<uint64_t> live;
    uint64_t nextId = 1;

    for (int step = 0; step < 2000; ++step)
    {
        int action = std::uniform_int_distribution<int>(0, 9)(rng);
        if (action < 2 && !ref.resting.empty())
        {
            const auto& victim = ref.resting[std::uniform_int_distribution<size_t>(0, ref.resting.size() - 1)(rng)];
            uint64_t id = victim.id;
            book.remove(id);
            ref.remove(id);
        }
        else
        {
            OrderSide side = (rng() & 1) ? Buy : Sell;
            OrderType type = action == 9 ? OrderType::Market : OrderType::Limit;
            uint64_t qty = std::uniform_int_distribution<uint64_t>(1, 50)(rng);
            int64_t px = std::uniform_int_distribution<int64_t>(95, 105)(rng);
            uint64_t id = nextId++;
            book.add(Order(id, type, side, qty, type == OrderType::Market ? 0 : px));
            ref.add(id, type, side, qty, px);
        }

        auto orders = book.getOrders();
        ASSERT_EQ(orders.size(), ref.resting.size()) << "step " << step;
        for (const auto& r : ref.resting)
        {
            auto it = orders.find(r.id);
            ASSERT_NE(it, orders.end()) << "order " << r.id << " missing at step " << step;
            ASSERT_EQ(it->second.getRemainingQuantity(), r.qty) << "order " << r.id << " at step " << step;
        }
        expectConsistent(book);
        if (::testing::Test::HasFailure()) FAIL() << "diverged at step " << step;
    }
}
