#pragma once

#include <chrono>

struct DateTimeRange
{
	std::chrono::milliseconds start;
	std::chrono::milliseconds end;
};

// start and end of the given day in local time
inline DateTimeRange range_for_date(int month, int day, int year)
{
	const auto ymd = std::chrono::year_month_day(std::chrono::year(year), std::chrono::month(month), std::chrono::day(day));
	const auto local_day = static_cast<std::chrono::local_days>(ymd);
	const auto* zone = std::chrono::current_zone();

	// convert each end using the offset for that day, not the offset for today. days aren't always 24 hours long
	const auto to_ms = [zone](std::chrono::local_days days)
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(zone->to_sys(days, std::chrono::choose::earliest).time_since_epoch());
		};

	return DateTimeRange{ to_ms(local_day), to_ms(local_day + std::chrono::days(1)) };
}

struct Clock
{
	virtual ~Clock() = default;

	virtual std::chrono::milliseconds now() const
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch());
	}

	virtual std::chrono::milliseconds midnight() const
	{
		auto point = std::chrono::system_clock::now();
		auto days = std::chrono::floor<std::chrono::days>(point).time_since_epoch();
		return std::chrono::duration_cast<std::chrono::milliseconds>(days);
	}

	std::chrono::milliseconds midnight(std::chrono::system_clock::time_point point) const
	{
		auto days = std::chrono::floor<std::chrono::days>(point).time_since_epoch();
		return std::chrono::duration_cast<std::chrono::milliseconds>(days);
	}
};
