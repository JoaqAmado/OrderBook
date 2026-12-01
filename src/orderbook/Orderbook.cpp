#include "Orderbook.h"

#include <algorithm>
#include <iterator>

uint64_t Order::countId = 0;
//Order
//Constructor
Order::Order(OrderType type_, OrderSide side_, uint64_t initialQuantity_, int64_t price_, Order* nextOrder_, Order* prevOrder_) :
    type(type_), side(side_), price(price_), initialQuantity(initialQuantity_), nextOrder(nextOrder_), prevOrder(prevOrder_)
{
    ID = countId;
    remainingQuantity = initialQuantity;
    ++countId;
}
Order::Order(uint64_t ID_, OrderType type_, OrderSide side_, uint64_t initialQuantity_, int64_t price_, Order* nextOrder_, Order* prevOrder_) : 
    ID(ID_), type(type_), side(side_), price(price_), initialQuantity(initialQuantity_), nextOrder(nextOrder_), prevOrder(prevOrder_)
{
    remainingQuantity = initialQuantity;
}

//Order Getters
uint64_t Order::getID() const {return ID;}
OrderType Order::getType() const {return type;}
OrderSide Order::getSide() const {return side;}
int64_t Order::getPrice() const {return price;}
uint64_t Order::getInitialQuantity() const {return initialQuantity;}
uint64_t Order::getRemainingQuantity() const {return remainingQuantity;}
uint64_t Order::getFillQuantity() const {return Order::getInitialQuantity() - Order::getRemainingQuantity();}
void Order::fill(uint64_t quantity) {remainingQuantity -= quantity;}
Order* Order::getNextOrder() const {return nextOrder;}
Order* Order::getPrevOrder() const {return prevOrder; }

//Orderbook Getters
const std::map<int64_t, priceLevel>& Orderbook::getBidPriceLevels () const {return bidPriceLevels;}
const std::map<int64_t, priceLevel>& Orderbook::getAskPriceLevels () const {return askPriceLevels;}
const std::unordered_map<uint64_t, Order>& Orderbook::getOrders () const {return orders;}
bool Orderbook::contains(uint64_t orderId) const {return orders.count(orderId) != 0;}


//Setters
void Order::setNextOrder(Order* order) { nextOrder = order; }
void Order::setPrevOrder(Order* order) { prevOrder = order; }

// Orderbook
Orderbook::Orderbook(){}
Orderbook::Orderbook(std::unordered_map<uint64_t, Order> orders_, std::map<int64_t, priceLevel> bidPriceLevels_, std::map<int64_t, priceLevel> askPriceLevels_) :
    orders(orders_), bidPriceLevels(bidPriceLevels_), askPriceLevels(askPriceLevels_)
{}

void Orderbook::add(Order order)
{
    if (order.getRemainingQuantity() == 0 || orders.count(order.getID()))
        return;

    order.setNextOrder(nullptr);
    order.setPrevOrder(nullptr);
    match(order);

    if (order.getType() == OrderType::Market || order.getRemainingQuantity() == 0)
        return;

    // unordered_map nodes never move, so pointers into it stay valid until erase.
    Order* stored = &orders.try_emplace(order.getID(), order).first->second;
    auto& levels = stored->getSide() == OrderSide::Buy ? bidPriceLevels : askPriceLevels;

    auto [lvlIt, created] = levels.try_emplace(stored->getPrice());
    priceLevel& level = lvlIt->second;
    if (created)
    {
        level.price = stored->getPrice();
        level.head = stored;
        level.tail = stored;
        level.quantity = 0;
    }
    else
    {
        level.tail->setNextOrder(stored);
        stored->setPrevOrder(level.tail);
        level.tail = stored;
    }
    level.quantity += stored->getRemainingQuantity();
}

void Orderbook::remove(uint64_t orderId)
{
    Order& order = orders.at(orderId);
    auto& levels = order.getSide() == OrderSide::Buy ? bidPriceLevels : askPriceLevels;
    auto lvlIt = levels.find(order.getPrice());
    priceLevel& level = lvlIt->second;

    Order* prev = order.getPrevOrder();
    Order* next = order.getNextOrder();
    if (prev) prev->setNextOrder(next); else level.head = next;
    if (next) next->setPrevOrder(prev); else level.tail = prev;

    level.quantity -= order.getRemainingQuantity();
    if (!level.head)
        levels.erase(lvlIt);
    orders.erase(orderId);
}

void Orderbook::clearPriceLevel(priceLevel& level)
{
    Order* order = level.head;
    while (order)
    {
        Order* next = order->getNextOrder();   // read before erase frees the node
        orders.erase(order->getID());
        order = next;
    }
    level.head = nullptr;
    level.tail = nullptr;
    level.quantity = 0;
}

bool Orderbook::match(Order& order)
{
    const bool isBuy = order.getSide() == OrderSide::Buy;
    auto& levels = isBuy ? askPriceLevels : bidPriceLevels;
    bool matched = false;

    while (order.getRemainingQuantity() > 0 && !levels.empty())
    {
        // Best ask is the lowest price, best bid is the highest.
        auto best = isBuy ? levels.begin() : std::prev(levels.end());
        priceLevel& level = best->second;

        if (order.getType() == OrderType::Limit &&
            (isBuy ? level.price > order.getPrice() : level.price < order.getPrice()))
            break;

        // Fill resting orders at this level in time priority.
        while (order.getRemainingQuantity() > 0 && level.head)
        {
            Order* resting = level.head;
            uint64_t qty = std::min(order.getRemainingQuantity(), resting->getRemainingQuantity());
            order.fill(qty);
            resting->fill(qty);
            level.quantity -= qty;
            matched = true;

            if (resting->getRemainingQuantity() == 0)
            {
                level.head = resting->getNextOrder();
                if (level.head) level.head->setPrevOrder(nullptr);
                else level.tail = nullptr;
                orders.erase(resting->getID());
            }
        }

        if (!level.head)
            levels.erase(best);
    }
    return matched;
}
