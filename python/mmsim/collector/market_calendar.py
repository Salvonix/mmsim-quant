"""NYSE trading days and session hours, from the exchange's holiday rules.

No dependency and no network: the holidays follow fixed rules (NYSE Rule 7.2), so they are
computed for any year. One-off closures (a national day of mourning, for example) are not
predictable; add them to ``SPECIAL_CLOSURES`` when the exchange announces them.

    is_trading_day(date(2026, 12, 25))  # False: Christmas
    session_close(date(2026, 11, 27))   # 13:00 New York: the day after Thanksgiving
"""
from __future__ import annotations

from datetime import date, datetime, time, timedelta
from functools import lru_cache
from zoneinfo import ZoneInfo

NY = ZoneInfo("America/New_York")
OPEN = time(9, 30)
CLOSE = time(16, 0)
EARLY_CLOSE = time(13, 0)

# Unscheduled full-day closures announced by the exchange.
SPECIAL_CLOSURES = frozenset({
    date(2025, 1, 9),   # national day of mourning for President Carter
})


def _nth_weekday(year: int, month: int, weekday: int, n: int) -> date:
    """The n-th ``weekday`` (Monday = 0) of the month; n = -1 for the last one."""
    if n > 0:
        first = date(year, month, 1)
        return first + timedelta(days=(weekday - first.weekday()) % 7 + 7 * (n - 1))
    nxt = date(year + (month == 12), month % 12 + 1, 1)
    last = nxt - timedelta(days=1)
    return last - timedelta(days=(last.weekday() - weekday) % 7)


def _easter(year: int) -> date:
    """Western Easter Sunday (anonymous Gregorian algorithm)."""
    a, b, c = year % 19, year // 100, year % 100
    d, e = b // 4, b % 4
    f = (b + 8) // 25
    g = (b - f + 1) // 3
    h = (19 * a + b - d - g + 15) % 30
    i, k = c // 4, c % 4
    l_ = (32 + 2 * e + 2 * i - h - k) % 7
    m = (a + 11 * h + 22 * l_) // 451
    month = (h + l_ - 7 * m + 114) // 31
    day = (h + l_ - 7 * m + 114) % 31 + 1
    return date(year, month, day)


def _observed(day: date) -> date:
    """A Saturday holiday is observed on Friday, a Sunday one on Monday."""
    if day.weekday() == 5:
        return day - timedelta(days=1)
    if day.weekday() == 6:
        return day + timedelta(days=1)
    return day


@lru_cache(maxsize=None)
def holidays(year: int) -> frozenset[date]:
    """Full-day NYSE closures in ``year``."""
    days = {
        _nth_weekday(year, 1, 0, 3),               # Martin Luther King Jr. Day
        _nth_weekday(year, 2, 0, 3),               # Washington's Birthday
        _easter(year) - timedelta(days=2),         # Good Friday
        _nth_weekday(year, 5, 0, -1),              # Memorial Day
        _observed(date(year, 7, 4)),               # Independence Day
        _nth_weekday(year, 9, 0, 1),               # Labor Day
        _nth_weekday(year, 11, 3, 4),              # Thanksgiving
        _observed(date(year, 12, 25)),             # Christmas
    }
    # New Year's Day: a Saturday one is not moved back into the previous year.
    new_year = date(year, 1, 1)
    if new_year.weekday() != 5:
        days.add(_observed(new_year))
    if year >= 2022:                               # Juneteenth, observed since 2022
        days.add(_observed(date(year, 6, 19)))
    days |= {d for d in SPECIAL_CLOSURES if d.year == year}
    return frozenset(days)


@lru_cache(maxsize=None)
def early_closes(year: int) -> frozenset[date]:
    """Days the market closes at 13:00 New York time."""
    days = {_nth_weekday(year, 11, 3, 4) + timedelta(days=1)}   # the day after Thanksgiving
    for candidate in (date(year, 7, 3), date(year, 12, 24)):
        days.add(candidate)
    # Only weekdays that are not themselves holidays (July 3 is the holiday when July 4 is a
    # Saturday; December 24 is when Christmas is a Saturday).
    return frozenset(d for d in days if d.weekday() < 5 and d not in holidays(year))


def is_trading_day(day: date) -> bool:
    return day.weekday() < 5 and day not in holidays(day.year)


def session_close(day: date) -> time:
    """Closing time in New York (16:00, or 13:00 on an early-close day)."""
    return EARLY_CLOSE if day in early_closes(day.year) else CLOSE


def session_bounds(day: date) -> tuple[datetime, datetime]:
    """Open and close of ``day``'s session, timezone-aware (New York)."""
    if not is_trading_day(day):
        raise ValueError(f"{day} is not a trading day")
    return (datetime.combine(day, OPEN, NY), datetime.combine(day, session_close(day), NY))


def session_minutes(day: date) -> int:
    """Number of 1-minute bars in a complete session (390, or 210 on an early close)."""
    start, end = session_bounds(day)
    return int((end - start).total_seconds() // 60)


def trading_days(start: date, end: date) -> list[date]:
    """Trading days from ``start`` to ``end``, both included."""
    out, day = [], start
    while day <= end:
        if is_trading_day(day):
            out.append(day)
        day += timedelta(days=1)
    return out
