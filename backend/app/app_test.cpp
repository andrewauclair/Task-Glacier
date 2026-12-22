#include <catch2/catch_all.hpp>

#include "core.hpp"
#include "report_rows.hpp"

using namespace std::chrono_literals;

namespace
{
	const ReportRow& find_row(const std::list<ReportRow>& rows, const std::string& name)
	{
		auto result = std::find_if(rows.begin(), rows.end(), [&](const ReportRow& row) { return row.name == name; });
		REQUIRE(result != rows.end());
		return *result;
	}

	void create(Core& core, TaskID parent, const std::string& name)
	{
		REQUIRE(!core.request(CreateTaskMessage(parent, core.next_id(), name)));
	}

	void add_session(Core& core, int task, std::chrono::milliseconds start, std::chrono::milliseconds stop)
	{
		REQUIRE(!core.request(UpdateTaskTimesMessage(PacketType::ADD_TASK_SESSION, core.next_id(), TaskID(task), start, stop)));
	}
}

TEST_CASE("Core", "[app]")
{
	Core core(":memory:");
	int changes = 0;
	core.on_change = [&]() { changes++; };

	SECTION("Success and Failure")
	{
		create(core, NO_PARENT, "a");
		CHECK(changes == 1);
		CHECK(core.tasks().find_task(TaskID(1))->m_name == "a");
		CHECK(core.request(CreateTaskMessage(TaskID(9), core.next_id(), "b")) == "Task with ID 9 does not exist.");
	}

	SECTION("Several Changes")
	{
		std::vector<std::unique_ptr<Message>> messages;
		messages.push_back(std::make_unique<CreateTaskMessage>(NO_PARENT, core.next_id(), "a"));
		messages.push_back(std::make_unique<CreateTaskMessage>(TaskID(9), core.next_id(), "b"));
		messages.push_back(std::make_unique<CreateTaskMessage>(NO_PARENT, core.next_id(), "c"));

		CHECK(core.request_all(messages) == "Task with ID 9 does not exist.");
		CHECK(changes == 1);
		CHECK(core.tasks().find_task(TaskID(1))->m_name == "a");
		CHECK(core.tasks().find_task(TaskID(2))->m_name == "c");

		// not stuck in the bulk update
		CHECK(core.request(CreateTaskMessage(TaskID(9), core.next_id(), "d")).has_value());
	}
}

TEST_CASE("Report Rows", "[app]")
{
	Core core(":memory:");

	TimeEntryModifyPacket modify(core.next_id());
	modify.categories.emplace_back(TimeCategoryModType::ADD, TimeCategoryID(0), "Project");
	REQUIRE(!core.request(modify));

	create(core, NO_PARENT, "parent");
	create(core, TaskID(1), "child");
	create(core, TaskID(2), "grandchild");

	const auto monday = std::chrono::year_month_day{ std::chrono::year(2026), std::chrono::January, std::chrono::day(5) };
	const auto midnight = range_for_date(1, 6, 2026).start;

	add_session(core, 1, midnight - 10h, midnight - 9h);
	add_session(core, 3, midnight - 8h, midnight - 7h);
	add_session(core, 3, midnight - 30min, midnight + 15min);

	SECTION("Daily")
	{
		const auto rows = build_report_rows(core.tasks(), core.daily_report(monday));

		REQUIRE(rows.size() == 2);
		CHECK(rows.back().type == ReportRow::Type::TOTAL);
		CHECK(rows.back().total() == 2h + 30min);

		const auto& category = find_row(rows, "Project - Unknown");
		const auto& parent = find_row(category.children, "parent");
		const auto& child = find_row(parent.children, "child");
		const auto& grandchild = find_row(child.children, "grandchild");

		CHECK(category.total() == 2h + 30min);
		CHECK(parent.total() == 2h + 30min);
		CHECK(child.total() == 1h + 30min);
		CHECK(grandchild.total() == 1h + 30min);
		CHECK(grandchild.parent == &child);
	}

	SECTION("Weekly")
	{
		const auto rows = build_report_rows(core.tasks(), core.weekly_report(std::chrono::year_month_day{ std::chrono::year(2026), std::chrono::January, std::chrono::day(4) }));

		const auto& total = find_row(rows, "Project");
		REQUIRE(total.days.size() == 7);
		CHECK(!total.days[0].has_value());
		CHECK(total.days[1] == 2h + 30min);
		CHECK(total.days[2] == 15min);
		CHECK(total.total() == 2h + 45min);
	}
}

TEST_CASE("Format Duration", "[app]")
{
	CHECK(format_duration(0ms) == "0m");
	CHECK(format_duration(59min + 59s) == "59m");
	CHECK(format_duration(1h + 5min) == "1h 05m");
	CHECK(format_duration(27h) == "27h 00m");
}
