from datetime import date

import pytest

from mmsim.collector.market_calendar import (
    early_closes, holidays, is_trading_day, session_bounds, session_close, session_minutes,
    trading_days,
)

# Published NYSE calendars.
NYSE_HOLIDAYS = {
    2025: {date(2025, 1, 1), date(2025, 1, 9), date(2025, 1, 20), date(2025, 2, 17),
           date(2025, 4, 18), date(2025, 5, 26), date(2025, 6, 19), date(2025, 7, 4),
           date(2025, 9, 1), date(2025, 11, 27), date(2025, 12, 25)},
    2026: {date(2026, 1, 1), date(2026, 1, 19), date(2026, 2, 16), date(2026, 4, 3),
           date(2026, 5, 25), date(2026, 6, 19), date(2026, 7, 3), date(2026, 9, 7),
           date(2026, 11, 26), date(2026, 12, 25)},
    2027: {date(2027, 1, 1), date(2027, 1, 18), date(2027, 2, 15), date(2027, 3, 26),
           date(2027, 5, 31), date(2027, 6, 18), date(2027, 7, 5), date(2027, 9, 6),
           date(2027, 11, 25), date(2027, 12, 24)},
}
NYSE_EARLY_CLOSES = {
    2025: {date(2025, 7, 3), date(2025, 11, 28), date(2025, 12, 24)},
    2026: {date(2026, 11, 27), date(2026, 12, 24)},
    2027: {date(2027, 11, 26)},
}


@pytest.mark.parametrize("year", sorted(NYSE_HOLIDAYS))
def test_holidays_match_the_published_calendar(year):
    assert holidays(year) == NYSE_HOLIDAYS[year]


@pytest.mark.parametrize("year", sorted(NYSE_EARLY_CLOSES))
def test_early_closes_match_the_published_calendar(year):
    assert early_closes(year) == NYSE_EARLY_CLOSES[year]


def test_new_year_on_a_saturday_is_not_observed_the_friday_before():
    # 2028-01-01 is a Saturday: the market is open on Friday 2027-12-31.
    assert date(2027, 12, 31) not in holidays(2027)
    assert date(2027, 12, 31) not in holidays(2028)
    assert is_trading_day(date(2027, 12, 31))


def test_trading_days_skip_weekends_and_holidays():
    # Christmas week 2026: Monday-Thursday trade, Friday the 25th is Christmas.
    assert trading_days(date(2026, 12, 21), date(2026, 12, 27)) == [
        date(2026, 12, 21), date(2026, 12, 22), date(2026, 12, 23), date(2026, 12, 24)]


def test_session_hours():
    assert session_close(date(2026, 12, 23)).hour == 16
    assert session_close(date(2026, 12, 24)).hour == 13
    assert session_minutes(date(2026, 12, 23)) == 390
    assert session_minutes(date(2026, 12, 24)) == 210
    start, end = session_bounds(date(2026, 7, 13))
    assert (start.hour, start.minute, end.hour) == (9, 30, 16)
    with pytest.raises(ValueError):
        session_bounds(date(2026, 12, 25))
