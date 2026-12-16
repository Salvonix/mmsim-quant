#pragma once

#include <string>

#include "mmsim/core/types.hpp"

namespace mmsim {

// ---- Requests: strategy -> venue ------------------------------------------------

enum class TimeInForce : std::uint8_t {
    Day,  // rests in the book until filled, cancelled or the session ends
    IOC,  // immediate-or-cancel: fill what is possible now, cancel the rest
};

struct NewOrder {
    ClientOrderId id;
    Symbol symbol;
    Side side;
    Price price;
    Qty qty;
    TimeInForce tif = TimeInForce::Day;
};

// ---- Events: venue -> strategy --------------------------------------------------
// Every event says when the venue produced it, by the venue's clock.

struct OrderAccepted {
    ClientOrderId id;
    Timestamp ts;
};

enum class RejectReason : std::uint8_t {
    DuplicateId,
    UnknownOrder,
    UnknownSymbol,
    InvalidPrice,
    InvalidQty,
    RiskLimit,    // refused by a pre-trade risk check
    VenueError,   // the venue or broker refused or failed; see detail
};

struct OrderRejected {
    ClientOrderId id;
    RejectReason reason;
    std::string detail;  // free text, e.g. the broker's own message
    Timestamp ts;
};

// One execution. An order can fill in several pieces; leaves is what remains open after this one.
struct Fill {
    ClientOrderId id;
    Symbol symbol;
    Side side;
    Price price;
    Qty qty;
    Qty leaves;
    Timestamp ts;
};

struct OrderCancelled {
    ClientOrderId id;
    Qty cancelled_qty;  // the open quantity that was removed
    Timestamp ts;
};

struct OrderModified {
    ClientOrderId id;
    Price price;
    Qty qty;
    Timestamp ts;
};

// Top of book for one symbol. A side with qty 0 has no quote.
struct QuoteUpdate {
    Symbol symbol;
    Price bid;
    Qty bid_qty;
    Price ask;
    Qty ask_qty;
    Timestamp ts;
};

// A trade that happened in the market (anyone's, not only ours).
struct TradeUpdate {
    Symbol symbol;
    Price price;
    Qty qty;
    Timestamp ts;
};

}  // namespace mmsim