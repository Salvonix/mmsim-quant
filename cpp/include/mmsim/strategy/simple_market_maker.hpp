#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>

#include "mmsim/sim/fair_value.hpp"
#include "mmsim/venue/venue.hpp"

namespace mmsim {

struct MarketMakerConfig {
    Symbol symbol;
    Price half_spread = 2;    // quote this many ticks below (bid) and above (ask) the theoretical value
    Qty quote_qty = 5;        // size of each quote
    Qty max_position = 50;    // stop buying at +max, stop selling at -max
    double skew_per_contract = 0.0;
};

struct MarketMakerStats {
    std::size_t orders_sent = 0;
    std::size_t modifies = 0;
    std::size_t cancels = 0;
    std::size_t rejects = 0;
    std::size_t fills = 0;
    Qty volume = 0;            // contracts traded, both sides
    Qty max_abs_position = 0;  // largest position held, long or short
    std::size_t decisions = 0;          // calls to decide()
    std::int64_t abs_position_sum = 0;  // |position| added up at each decision

    // Average |position| over the decisions: how much inventory the strategy usually holds.
    double mean_abs_position() const noexcept {
        return decisions == 0 ? 0.0 : static_cast<double>(abs_position_sum) / static_cast<double>(decisions);
    }
};

// The first strategy: keep one bid and one ask around a theoretical value.
//
// - The theoretical value ("theo") comes from a FairValueModel. In the simulator that is
//   the market's own fair value (a perfect model); later it will be optlib's price.
// - Bid at theo - half_spread, ask at theo + half_spread, quote_qty each. When theo moves,
//   both quotes move with it. A partly filled quote is left as it is until theo moves.
// - Inventory limit: no bid at +max_position, no ask at -max_position.
//
// Accounting, in ticks x contracts. With prices in $0.01 ticks and the standard 100-share
// option multiplier, one tick on one contract is $1, so these numbers read as dollars.
// - cash: money paid (buys) and received (sells).
// - edge: on every fill, how far the price was from theo in our favour. This is the
//   spread the strategy earned.
// - pnl(theo) = cash + position x theo. Whatever is not edge came from holding inventory
//   while theo moved: pnl = edge + inventory P&L.
//
// It follows the VenueListener rule: callbacks only record; it acts in decide(), which the
// session loop calls after each market event.
class SimpleMarketMaker final : public VenueListener {
public:
    // `theo`: what the strategy believes and quotes around. `mark`: what edge is measured
    // against (the market's fair value in a simulation); nullptr = theo.
    SimpleMarketMaker(MarketMakerConfig config, Venue& venue, FairValueModel& theo,
                      FairValueModel* mark = nullptr);

    // Look at theo now and place, move or pull quotes.
    void decide(Timestamp now);

    // VenueListener
    void on_accepted(const OrderAccepted&) override {}
    void on_rejected(const OrderRejected& e) override;
    void on_fill(const Fill& e) override;
    void on_cancelled(const OrderCancelled& e) override;
    void on_modified(const OrderModified& e) override;
    void on_quote(const QuoteUpdate& e) override;

    // Called with other traders' best bid and ask whenever the top of the book changes and
    // neither side is one of our own quotes (then the mid says nothing about our theo's
    // accuracy: it is partly our own price). Needs a subscription to the symbol's quotes.
    using MarketQuoteFn = std::function<void(Timestamp, Price bid, Price ask)>;
    void on_market_quote(MarketQuoteFn fn) { market_quote_ = std::move(fn); }

    // Called after each of our own fills has been booked (for analysis, e.g. markouts).
    using FillFn = std::function<void(const Fill&)>;
    void on_own_fill(FillFn fn) { own_fill_ = std::move(fn); }

    Qty position() const noexcept { return position_; }
    std::int64_t cash() const noexcept { return cash_; }
    std::int64_t edge() const noexcept { return edge_; }
    std::int64_t pnl(Price theo) const noexcept { return cash_ + position_ * theo; }
    std::optional<Price> bid_price() const;
    std::optional<Price> ask_price() const;
    Price quote_centre(Price theo) const;
    const MarketMakerStats& stats() const noexcept { return stats_; }

private:
    struct Quote {
        std::optional<ClientOrderId> id;  // empty: no quote on this side
        Price price = 0;
        Qty leaves = 0;
    };

    void manage(Side side, Price target, bool wanted);
    Quote* quote_for(ClientOrderId id);

    MarketMakerConfig config_;
    Venue& venue_;
    FairValueModel& theo_;
    FairValueModel& mark_;
    MarketQuoteFn market_quote_;
    FillFn own_fill_;
    ClientOrderId next_id_ = 1;
    Quote bid_;
    Quote ask_;
    Qty position_ = 0;
    std::int64_t cash_ = 0;
    std::int64_t edge_ = 0;
    MarketMakerStats stats_;
};

}  // namespace mmsim