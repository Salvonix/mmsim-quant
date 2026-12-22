#include "mmsim/backtest/recorder.hpp"

#include <iomanip>

namespace mmsim {

namespace {

// An empty cell for a missing quote.
void put(std::ostream& out, const std::optional<Price>& p) {
    if (p) out << *p;
}

}  // namespace

void write_samples_csv(std::ostream& out, const std::vector<SessionSample>& samples, Timestamp start) {
    out << "seconds,spot,fair,mm_theo,mm_vol,bid,ask,position,hedge_shares,fills,"
           "pnl,edge,delta,gamma,theta,other,ticks,hedge_move,hedge_cost\n";
    out << std::fixed;
    for (const SessionSample& s : samples) {
        out << std::setprecision(3) << seconds_since(start, s.t) << ',' << std::setprecision(4) << s.spot << ','
            << s.fair << ',' << s.mm_theo << ',' << std::setprecision(6) << s.mm_vol << ',';
        put(out, s.bid);
        out << ',';
        put(out, s.ask);
        out << ',' << s.position << ',' << std::setprecision(0) << s.hedge_shares << ',' << s.fills << ','
            << std::setprecision(2) << s.pnl << ',' << s.edge << ',' << s.delta << ',' << s.gamma << ','
            << s.theta << ',' << s.other << ',' << s.ticks << ',' << s.hedge_move << ',' << s.hedge_cost << '\n';
    }
}

void write_fills_csv(std::ostream& out, const std::vector<FillRecord>& fills, Timestamp start) {
    out << "seconds,side,price,qty,fair,position\n";
    out << std::fixed << std::setprecision(6);
    for (const FillRecord& f : fills) {
        out << seconds_since(start, f.t) << ',' << (f.side == Side::Buy ? "buy" : "sell") << ',' << f.price << ','
            << f.qty << ',' << f.fair << ',' << f.position << '\n';
    }
}

}  // namespace mmsim
