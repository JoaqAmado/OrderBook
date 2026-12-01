#include <benchmark/benchmark.h>
#include "Orderbook.h"

#include <algorithm>
#include <random>
#include <vector>

// All order streams are generated before timing starts, so the benchmarks
// measure the book itself rather than random number generation.

namespace
{
    constexpr int64_t kMid = 10'000;

    struct Op
    {
        enum Kind { AddLimit, AddMarket, Cancel } kind;
        uint64_t id;
        OrderSide side;
        uint64_t qty;
        int64_t px;
    };

    // Non-crossing book: bids below mid, asks above, spread across `levels` prices.
    void fillPassive(Orderbook& book, int n, int levels, uint64_t firstId = 1)
    {
        for (int i = 0; i < n; ++i)
        {
            bool buy = i % 2 == 0;
            int64_t offset = 1 + (i / 2) % levels;
            book.add(Order(firstId + i, OrderType::Limit, buy ? OrderSide::Buy : OrderSide::Sell,
                           100, buy ? kMid - offset : kMid + offset));
        }
    }

    // Realistic-ish flow: mostly passive limits near the touch, some cancels,
    // some aggressive limits and market orders.
    std::vector<Op> mixedFlow(int n, uint64_t seed)
    {
        std::mt19937_64 rng(seed);
        std::uniform_int_distribution<int> pct(0, 99);
        std::uniform_int_distribution<uint64_t> qty(1, 200);
        std::geometric_distribution<int> depth(0.3);   // prices cluster near the mid

        std::vector<Op> ops;
        std::vector<uint64_t> live;
        ops.reserve(n);
        uint64_t nextId = 1;

        for (int i = 0; i < n; ++i)
        {
            int roll = pct(rng);
            OrderSide side = (rng() & 1) ? OrderSide::Buy : OrderSide::Sell;
            bool buy = side == OrderSide::Buy;

            if (roll < 25 && !live.empty())
            {
                size_t k = std::uniform_int_distribution<size_t>(0, live.size() - 1)(rng);
                ops.push_back({Op::Cancel, live[k], side, 0, 0});
                live[k] = live.back();
                live.pop_back();
            }
            else if (roll < 30)
            {
                ops.push_back({Op::AddMarket, nextId++, side, qty(rng), 0});
            }
            else
            {
                // ~15% of limits cross the spread, the rest rest passively.
                int64_t off = 1 + depth(rng);
                bool aggressive = roll >= 85;
                int64_t px = (buy != aggressive) ? kMid - off : kMid + off;
                uint64_t id = nextId++;
                ops.push_back({Op::AddLimit, id, side, qty(rng), px});
                live.push_back(id);
            }
        }
        return ops;
    }
}

// Adding passive limit orders that rest without matching.
static void BM_AddRestingLimit(benchmark::State& state)
{
    const int n = static_cast<int>(state.range(0));
    for (auto _ : state)
    {
        Orderbook book;
        fillPassive(book, n, 100);
        benchmark::DoNotOptimize(book);
    }
    state.SetItemsProcessed(state.iterations() * n);
}
BENCHMARK(BM_AddRestingLimit)->RangeMultiplier(8)->Range(1 << 9, 1 << 18);

// Cancelling resting orders from a full book (in random order).
static void BM_CancelOrder(benchmark::State& state)
{
    const int n = static_cast<int>(state.range(0));
    std::vector<uint64_t> ids(n);
    for (int i = 0; i < n; ++i) ids[i] = i + 1;
    std::shuffle(ids.begin(), ids.end(), std::mt19937_64(7));

    for (auto _ : state)
    {
        state.PauseTiming();
        Orderbook book;
        fillPassive(book, n, 100);
        state.ResumeTiming();

        for (uint64_t id : ids) book.remove(id);
        benchmark::DoNotOptimize(book);
    }
    state.SetItemsProcessed(state.iterations() * n);
}
BENCHMARK(BM_CancelOrder)->RangeMultiplier(8)->Range(1 << 9, 1 << 18);

// One market order sweeping `levels` price levels (10 orders per level).
static void BM_MarketSweep(benchmark::State& state)
{
    const int levels = static_cast<int>(state.range(0));
    constexpr int perLevel = 10;

    for (auto _ : state)
    {
        state.PauseTiming();
        Orderbook book;
        uint64_t id = 1;
        for (int l = 0; l < levels; ++l)
            for (int k = 0; k < perLevel; ++k)
                book.add(Order(id++, OrderType::Limit, OrderSide::Sell, 100, kMid + l));
        Order sweep(id, OrderType::Market, OrderSide::Buy, 100ULL * perLevel * levels);
        state.ResumeTiming();

        book.add(sweep);
        benchmark::DoNotOptimize(book);
    }
    state.SetItemsProcessed(state.iterations() * levels * perLevel);   // fills per sweep
}
BENCHMARK(BM_MarketSweep)->RangeMultiplier(4)->Range(1, 1 << 10);

// Steady state at the touch: each aggressive order fully fills one resting order,
// which is immediately replenished.
static void BM_MatchAtTouch(benchmark::State& state)
{
    Orderbook book;
    fillPassive(book, 10'000, 50);
    uint64_t id = 1'000'000;

    for (auto _ : state)
    {
        book.add(Order(id++, OrderType::Limit, OrderSide::Buy, 100, kMid + 1));   // takes best ask
        book.add(Order(id++, OrderType::Limit, OrderSide::Sell, 100, kMid + 1));  // puts it back
    }
    state.SetItemsProcessed(state.iterations() * 2);
}
BENCHMARK(BM_MatchAtTouch);

// Mixed flow: 70% limit adds (some crossing), 25% cancels, 5% market orders.
static void BM_MixedWorkload(benchmark::State& state)
{
    const int n = static_cast<int>(state.range(0));
    const auto ops = mixedFlow(n, 42);

    for (auto _ : state)
    {
        Orderbook book;
        for (const Op& op : ops)
        {
            switch (op.kind)
            {
            case Op::AddLimit:
                book.add(Order(op.id, OrderType::Limit, op.side, op.qty, op.px));
                break;
            case Op::AddMarket:
                book.add(Order(op.id, OrderType::Market, op.side, op.qty));
                break;
            case Op::Cancel:
                // The order may already have been filled; only cancel if still resting.
                if (!book.contains(op.id)) break;
                book.remove(op.id);
                break;
            }
        }
        benchmark::DoNotOptimize(book);
    }
    state.SetItemsProcessed(state.iterations() * n);
}
BENCHMARK(BM_MixedWorkload)->RangeMultiplier(8)->Range(1 << 12, 1 << 18);
