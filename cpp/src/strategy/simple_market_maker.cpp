#include "mmsim/strategy/simple_market_maker.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace mmsim {

SimpleMarketMaker::SimpleMarketMaker(MarketMakerConfig config, Venue& venue, FairValueModel& theo,
                                     FairValueModel* mark)
    : config_(std::move(config)), venue_(venue), theo_(theo), mark_(mark != nullptr ? *mark : theo) {
    if (config_.half_spread < 0) throw std::invalid_argument("half_spread must not be negative");
    if (config_.quote_qty <= 0) throw std::invalid_argument("quote_qty must be positive");
    if (config_.max_position < 0) throw std::invalid_argument("max_position must not be negative");
    if (config_.skew_per_contract < 0.0) throw std::invalid_argument("skew_per_contract must not be negative");
}

Price SimpleMarketMaker::quote_centre(Price theo) const {
    const double shift = config_.skew_per_contract * static_cast<double>(position_);
    return theo - static_cast<Price>(std::llround(shift));
}

void SimpleMarketMaker::decide(Timestamp now) {
    ++stats_.decisions;
    stats_.abs_position_sum += std::abs(position_);

    const Price centre = quote_centre(theo_.fair_value(now));
    const Price bid_target = centre - config_.half_spread;
    const Price ask_target = centre + config_.half_spread;
    const bool want_bid = position_ < config_.max_position;
    const bool want_ask = position_ > -config_.max_position;

    // Never trade with ourselves: if the new bid would reach our current ask (theo jumped
    // up), move the ask out of the way first. Otherwise the bid goes first, which also
    // covers a jump down (the bid moves away before the ask comes down).
    if (ask_.id && bid_target >= ask_.price) {
        manage(Side::Sell, ask_target, want_ask);
        manage(Side::Buy, bid_target, want_bid);
    } else {
        manage(Side::Buy, bid_target, want_bid);
        manage(Side::Sell, ask_target, want_ask);
    }
}

void SimpleMarketMaker::manage(Side side, Price target, bool wanted) {
    Quote& q = (side == Side::Buy) ? bid_ : ask_;
    target = std::max<Price>(target, 1);

    if (!wanted) {
        if (q.id) {
            ++stats_.cancels;
            venue_.cancel(*q.id);  // on_cancelled clears the quote
        }
        return;
    }
    if (!q.id) {
        // Record the quote before sending: a simulated venue may fill it during send().
        const ClientOrderId id = next_id_++;
        q = Quote{id, target, config_.quote_qty};
        ++stats_.orders_sent;
        venue_.send({id, config_.symbol, side, target, config_.quote_qty});
        return;
    }
    if (q.price != target) {
        ++stats_.modifies;
        venue_.modify(*q.id, target, config_.quote_qty);  // on_modified updates the quote
    }
}

SimpleMarketMaker::Quote* SimpleMarketMaker::quote_for(ClientOrderId id) {
    if (bid_.id == id) return &bid_;
    if (ask_.id == id) return &ask_;
    return nullptr;
}

void SimpleMarketMaker::on_rejected(const OrderRejected& e) {
    ++stats_.rejects;
    if (Quote* q = quote_for(e.id)) *q = Quote{};
}

void SimpleMarketMaker::on_fill(const Fill& e) {
    const Qty sign = (e.side == Side::Buy) ? 1 : -1;
    position_ += sign * e.qty;
    cash_ -= sign * e.price * e.qty;

    // Edge: bought below fair value or sold above it is good, measured at the time of the fill.
    const Price fair = mark_.fair_value(e.ts);
    edge_ += sign * (fair - e.price) * e.qty;

    ++stats_.fills;
    stats_.volume += e.qty;
    stats_.max_abs_position = std::max(stats_.max_abs_position, std::abs(position_));

    if (Quote* q = quote_for(e.id)) {
        q->leaves = e.leaves;
        if (e.leaves == 0) *q = Quote{};
    }
    if (own_fill_) own_fill_(e);
}

void SimpleMarketMaker::on_cancelled(const OrderCancelled& e) {
    if (Quote* q = quote_for(e.id)) *q = Quote{};
}

void SimpleMarketMaker::on_modified(const OrderModified& e) {
    if (Quote* q = quote_for(e.id)) {
        q->price = e.price;
        q->leaves = e.qty;
    }
}

void SimpleMarketMaker::on_quote(const QuoteUpdate& e) {
    if (!market_quote_ || e.symbol != config_.symbol) return;
    if (e.bid_qty <= 0 || e.ask_qty <= 0) return;  // one side empty: no mid
    // Our own quote at the top of either side: the mid is partly our own price. (Another
    // trader at the same price is possible too; skipping that reading costs little.)
    if (bid_.id && e.bid == bid_.price) return;
    if (ask_.id && e.ask == ask_.price) return;
    market_quote_(e.ts, e.bid, e.ask);
}

std::optional<Price> SimpleMarketMaker::bid_price() const {
    return bid_.id ? std::optional<Price>{bid_.price} : std::nullopt;
}

std::optional<Price> SimpleMarketMaker::ask_price() const {
    return ask_.id ? std::optional<Price>{ask_.price} : std::nullopt;
}

}  // namespace mmsim