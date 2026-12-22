#pragma once

#include "core.hpp"

#include <chrono>
#include <list>
#include <optional>
#include <string>
#include <vector>

// A row of the daily or weekly report. Doesn't depend on the UI, so that it can be tested.
struct ReportRow
{
	enum class Type
	{
		CATEGORY, // time category and code
		TASK,
		TOTAL // time category
	};

	Type type;
	std::string name;
	// the same row will have the same key the next time the report is built
	std::string key;

	int categoryID = 0;

	// for each day of the report, empty if there isn't any time. includes the time from all of the children
	std::vector<std::optional<std::chrono::milliseconds>> days;

	ReportRow* parent = nullptr;
	std::list<ReportRow> children; // list, so that pointers to the rows stay valid

	std::chrono::milliseconds total() const;
};

std::list<ReportRow> build_report_rows(MicroTask& tasks, const Core::Report& report);

// "1h 05m"
std::string format_duration(std::chrono::milliseconds duration);

// time spent today on the task, not including its children
std::chrono::milliseconds time_in_range(const Task& task, const DateTimeRange& range, std::chrono::milliseconds now);

std::chrono::year_month_day today();
