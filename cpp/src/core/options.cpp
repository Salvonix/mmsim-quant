#include "mmsim/core/options.hpp"

#include <cctype>

namespace mmsim {

namespace {

bool all_digits(std::string_view s) {
    for (char c : s) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    }
    return !s.empty();
}

int to_int(std::string_view s) {
    int v = 0;
    for (char c : s) v = v * 10 + (c - '0');
    return v;
}

}  // namespace

std::optional<OptionContract> parse_occ(std::string_view symbol) {
    // 6 (YYMMDD) + 1 (C/P) + 8 (strike) = 15 characters after the root.
    constexpr std::size_t kTail = 15;
    if (symbol.size() <= kTail || symbol.size() > kTail + 6) return std::nullopt;
    const std::size_t root_len = symbol.size() - kTail;
    const std::string_view root = symbol.substr(0, root_len);
    const std::string_view date = symbol.substr(root_len, 6);
    const char right = symbol[root_len + 6];
    const std::string_view strike = symbol.substr(root_len + 7, 8);
    if (!all_digits(date) || !all_digits(strike) || (right != 'C' && right != 'P')) return std::nullopt;

    using namespace std::chrono;
    const year_month_day expiry{year{2000 + to_int(date.substr(0, 2))},
                                month{static_cast<unsigned>(to_int(date.substr(2, 2)))},
                                day{static_cast<unsigned>(to_int(date.substr(4, 2)))}};
    if (!expiry.ok()) return std::nullopt;

    return OptionContract{std::string{root}, expiry, right == 'C' ? OptionRight::Call : OptionRight::Put,
                          to_int(strike) / 1000.0};
}

Timestamp expiry_close(std::chrono::year_month_day expiry) {
    using namespace std::chrono;
    const year y = expiry.year();
    const sys_days d{expiry};
    const sys_days dst_start{y / March / Sunday[2]};     // second Sunday of March
    const sys_days dst_end{y / November / Sunday[1]};    // first Sunday of November
    const hours utc_offset = (d >= dst_start && d < dst_end) ? hours{4} : hours{5};
    return Timestamp{d + hours{16} + utc_offset};
}

double years_between(Timestamp now, Timestamp until) {
    using Years = std::chrono::duration<double, std::ratio<365 * 24 * 3600>>;
    return std::chrono::duration_cast<Years>(until - now).count();
}

}  // namespace mmsim