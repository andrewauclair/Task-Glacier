#include "report_rows.hpp"

#include <algorithm>
#include <format>
#include <map>

using std::chrono::milliseconds;

static milliseconds session_in_range(const TaskTimes& session, const DateTimeRange& range, milliseconds now)
{
	const auto start = std::max(session.start, range.start);
	const auto stop = std::min(session.stop.value_or(now), range.end);

	return std::max(stop - start, milliseconds(0));
}

milliseconds time_in_range(const Task& task, const DateTimeRange& range, milliseconds now)
{
	milliseconds total(0);

	for (const TaskTimes& session : task.m_times)
	{
		total += session_in_range(session, range, now);
	}
	return total;
}

std::chrono::year_month_day today()
{
	const auto now = std::chrono::current_zone()->to_local(std::chrono::system_clock::now());

	return std::chrono::year_month_day(std::chrono::floor<std::chrono::days>(now));
}

std::string format_duration(milliseconds duration)
{
	const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(duration).count();

	return minutes >= 60 ? std::format("{}h {:02}m", minutes / 60, minutes % 60) : std::format("{}m", minutes);
}

milliseconds ReportRow::total() const
{
	milliseconds total(0);

	for (auto&& day : days)
	{
		total += day.value_or(milliseconds(0));
	}
	return total;
}

static void sort_rows(std::list<ReportRow>& rows)
{
	rows.sort([](const ReportRow& a, const ReportRow& b)
		{
			const bool totalA = a.type == ReportRow::Type::TOTAL;
			const bool totalB = b.type == ReportRow::Type::TOTAL;

			if (totalA != totalB)
			{
				return totalB;
			}
			if (a.categoryID != b.categoryID)
			{
				return a.categoryID < b.categoryID;
			}
			return a.total() > b.total();
		});

	for (ReportRow& row : rows)
	{
		sort_rows(row.children);
	}
}

std::list<ReportRow> build_report_rows(MicroTask& tasks, const Core::Report& report)
{
	std::list<ReportRow> rows;

	const auto find_or_create = [&](std::list<ReportRow>& siblings, ReportRow* parent, ReportRow::Type type, const std::string& key, const std::string& name) -> ReportRow&
		{
			const std::string fullKey = parent ? parent->key + "/" + key : key;

			auto existing = std::find_if(siblings.begin(), siblings.end(), [&](const ReportRow& row) { return row.key == fullKey; });

			if (existing != siblings.end())
			{
				return *existing;
			}

			ReportRow& row = siblings.emplace_back();
			row.type = type;
			row.key = fullKey;
			row.name = name;
			row.parent = parent;
			row.days.resize(report.days.size());
			return row;
		};

	for (std::size_t day = 0; day < report.days.size(); day++)
	{
		const DailyReport& daily = report.days[day];
		const auto range = range_for_date(daily.month, daily.day, daily.year);

		const auto add_time = [day](ReportRow& row, milliseconds time) { row.days[day] = row.days[day].value_or(milliseconds(0)) + time; };

		for (auto&& pair : daily.times)
		{
			const Task* task = tasks.find_task(pair.taskID);

			if (!task)
			{
				continue;
			}

			const TaskTimes& session = task->m_times.at(pair.startStopIndex);
			const auto time = session_in_range(session, range, report.time);

			// highest parent first
			std::vector<const Task*> path;

			for (const Task* current = task; current; current = current->parentID() != NO_PARENT ? tasks.find_task(current->parentID()) : nullptr)
			{
				path.insert(path.begin(), current);
			}

			for (const TimeEntry& entry : session.timeEntry)
			{
				// use the current names, the names in the session are from when it was created
				const auto [category, code] = tasks.timeCategories().find(entry.category.id, entry.code.id);

				auto& total = find_or_create(rows, nullptr, ReportRow::Type::TOTAL, std::format("total {}", category.id), category.name);
				total.categoryID = category.id._val;
				add_time(total, time);

				ReportRow* row = &find_or_create(rows, nullptr, ReportRow::Type::CATEGORY, std::format("{}-{}", category.id, code.id), category.name + " - " + code.name);
				row->categoryID = category.id._val;
				add_time(*row, time);

				for (const Task* step : path)
				{
					row = &find_or_create(row->children, row, ReportRow::Type::TASK, std::format("{}", step->taskID()), step->m_name);
					add_time(*row, time);
				}
			}
		}
	}

	sort_rows(rows);

	return rows;
}
