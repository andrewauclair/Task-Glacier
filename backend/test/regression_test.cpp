#include <catch2/catch_all.hpp>

#include "packets.hpp"
#include "database.hpp"
#include "utils.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace std::chrono_literals;

// tests for bugs that caused crashes, or lost or incorrect time

namespace
{
	const TimeCategory CATEGORY_A = TimeCategory(TimeCategoryID(1), "A");
	const TimeCategory CATEGORY_B = TimeCategory(TimeCategoryID(2), "B");
	const TimeCode CODE_1 = TimeCode(TimeCodeID(1), "Code 1");
	const TimeCode CODE_2 = TimeCode(TimeCodeID(2), "Code 2");
	const TimeCode CODE_3 = TimeCode(TimeCodeID(3), "Code 3");
	const TimeCode CODE_UNKNOWN = TimeCode(TimeCodeID(0), "Unknown");

	template<typename T>
	std::vector<const T*> find_messages(const TestPacketSender& sender)
	{
		std::vector<const T*> messages;

		for (auto&& message : sender.output)
		{
			if (auto* result = dynamic_cast<const T*>(message.get()))
			{
				messages.push_back(result);
			}
		}
		return messages;
	}

	template<typename Helper>
	void add_time_categories(Helper& helper)
	{
		auto modify = TimeEntryModifyPacket(helper.next_request_id());
		modify.categories.emplace_back(TimeCategoryModType::ADD, TimeCategoryID(0), "A");
		modify.codes.emplace_back(TimeCategoryModType::ADD, 0, TimeCodeID(0), "Code 1", false);
		modify.codes.emplace_back(TimeCategoryModType::ADD, 0, TimeCodeID(0), "Code 2", false);
		modify.categories.emplace_back(TimeCategoryModType::ADD, TimeCategoryID(0), "B");
		modify.codes.emplace_back(TimeCategoryModType::ADD, 1, TimeCodeID(0), "Code 3", false);

		helper.expect_success(modify);
	}

	// load the same database file into a new instance of the server
	struct Reloaded
	{
		TestClock clock;
		curlTest curl;
		TestPacketSender sender;
		DatabaseImpl database;
		API api;

		Reloaded(const std::string& file) : database(file, sender), api(clock, curl, database, sender) {}
	};

	struct FileDatabase
	{
		std::string file = "regression_test.db3";

		FileDatabase() { remove(); }
		~FileDatabase() { remove(); }

		void remove()
		{
			for (auto&& suffix : { "", "-wal", "-shm" })
			{
				std::error_code ignore;
				std::filesystem::remove(file + suffix, ignore);
			}
		}
	};

	struct FileTestHelper
	{
		TestClock clock;
		curlTest curl;
		TestPacketSender sender;
		DatabaseImpl database;
		API api;
		int nextRequest = 1;

		FileTestHelper(const std::string& file) : database(file, sender), api(clock, curl, database, sender) {}

		RequestID next_request_id() { return RequestID(nextRequest++); }

		void expect_success(const RequestMessage& message)
		{
			sender.output.clear();
			api.process_packet(message);
			REQUIRE(find_messages<FailureResponse>(sender).empty());
			REQUIRE(find_messages<SuccessResponse>(sender).size() == 1);
		}
	};
}

TEST_CASE("Bulk Send", "[regression]")
{
	TestPacketSender sender;

	const auto send = [&]() { sender.send(std::make_unique<BasicMessage>(PacketType::REQUEST_CONFIGURATION_COMPLETE)); };

	SECTION("Messages Are Not Sent Again by the Next Bulk Send")
	{
		sender.start_bulk();
		send();
		send();
		CHECK(sender.output.empty());
		sender.finish_bulk();
		CHECK(sender.output.size() == 2);

		sender.start_bulk();
		send();
		sender.finish_bulk();
		CHECK(sender.output.size() == 3);
	}

	SECTION("Nested - Messages Are Sent When the Outer Bulk Send Finishes")
	{
		sender.start_bulk();
		{
			BulkSend bulk(sender);
			send();
		}
		CHECK(sender.output.empty());
		sender.finish_bulk();
		CHECK(sender.output.size() == 1);
	}

	SECTION("Finish Without Start")
	{
		sender.finish_bulk();
		send();
		CHECK(sender.output.size() == 1);
	}

	SECTION("Exception")
	{
		try
		{
			BulkSend bulk(sender);
			send();
			throw std::runtime_error("");
		}
		catch (const std::runtime_error&)
		{
		}
		send();
		CHECK(sender.output.size() == 2);
	}
}

TEST_CASE("Update Task - All Changes in One Message Are Applied", "[regression]")
{
	TestHelper<nullDatabase> helper;
	add_time_categories(helper);

	helper.expect_success(CreateTaskMessage(NO_PARENT, helper.next_request_id(), "parent"));
	helper.expect_success(CreateTaskMessage(NO_PARENT, helper.next_request_id(), "task"));

	auto update = UpdateTaskMessage(helper.next_request_id(), TaskID(2), TaskID(1), "renamed");
	update.locked = true;
	update.indexInParent = 0;
	update.timeEntry = { TimeEntry{ CATEGORY_A, CODE_1 } };

	SECTION("Success")
	{
		helper.expect_success(update);

		const auto* task = helper.api.m_app.find_task(TaskID(2));
		CHECK(task->m_name == "renamed");
		CHECK(task->parentID() == TaskID(1));
		CHECK(task->locked);
		REQUIRE(task->timeEntry.size() == 1);
		CHECK(task->timeEntry[0].code == CODE_1);
	}

	SECTION("Failure - Nothing is Changed")
	{
		update.parentID = TaskID(100);

		helper.expect_failure(update, "Task with ID 100 does not exist.");

		const auto* task = helper.api.m_app.find_task(TaskID(2));
		CHECK(task->m_name == "task");
		CHECK(task->parentID() == NO_PARENT);
		CHECK(!task->locked);
		CHECK(task->indexInParent == 1);
		CHECK(task->timeEntry.empty());
	}

	SECTION("Reopen Finished Task and Rename")
	{
		helper.expect_success(TaskMessage(PacketType::FINISH_TASK, helper.next_request_id(), TaskID(2)));
		helper.expect_success(update);

		const auto* task = helper.api.m_app.find_task(TaskID(2));
		CHECK(task->state == TaskState::PENDING);
		CHECK(!task->m_finishTime.has_value());
		CHECK(task->m_name == "renamed");
	}
}

TEST_CASE("Session Overlap", "[regression]")
{
	TestHelper<nullDatabase> helper;
	helper.clock.auto_increment_test_time = false;

	helper.expect_success(CreateTaskMessage(NO_PARENT, helper.next_request_id(), "a"));
	helper.expect_success(CreateTaskMessage(NO_PARENT, helper.next_request_id(), "b"));

	const auto add = [&](int task, auto start, auto stop) { return UpdateTaskTimesMessage(PacketType::ADD_TASK_SESSION, helper.next_request_id(), TaskID(task), start, stop); };
	const auto edit = [&](int task, int index, auto start, std::optional<std::chrono::milliseconds> stop)
		{
			auto message = UpdateTaskTimesMessage(PacketType::EDIT_TASK_SESSION, helper.next_request_id(), TaskID(task), start, stop);
			message.sessionIndex = index;
			return message;
		};

	helper.expect_success(add(1, 9h, 10h));

	SECTION("Touching Sessions Do Not Overlap")
	{
		helper.expect_success(add(2, 10h, 11h));
		helper.expect_success(add(2, 8h, 9h));
	}

	SECTION("Inside, Around and Partial")
	{
		helper.expect_failure(add(2, 9h + 10min, 9h + 20min), "Overlap detected with 'a'.");
		helper.expect_failure(add(2, 8h, 11h), "Overlap detected with 'a'.");
		helper.expect_failure(add(2, 8h, 9h + 1ms), "Overlap detected with 'a'.");
		helper.expect_failure(add(2, 10h - 1ms, 11h), "Overlap detected with 'a'.");
		helper.expect_failure(add(2, 9h, 10h), "Overlap detected with 'a'.");
	}

	SECTION("Edit is Checked Against the Other Sessions on the Same Task")
	{
		helper.expect_success(add(1, 11h, 12h));

		helper.expect_failure(edit(1, 1, 9h + 30min, 12h), "Overlap detected with 'a'.");
		helper.expect_success(edit(1, 1, 10h, 12h));
	}

	SECTION("Active Session")
	{
		helper.clock.time = 12h;
		helper.expect_success(TaskMessage(PacketType::START_TASK, helper.next_request_id(), TaskID(2)));

		// used to throw std::bad_optional_access, which took down the server
		helper.expect_failure(edit(2, 0, 8h, std::nullopt), "Overlap detected with 'a'.");
		helper.expect_success(edit(2, 0, 10h, std::nullopt));

		helper.expect_failure(add(1, 13h, 14h), "Overlap detected with 'b'.");
	}

	SECTION("Unspecified Task")
	{
		helper.clock.time = 12h;
		helper.expect_success(TaskMessage(PacketType::START_UNSPECIFIED_TASK, helper.next_request_id(), UNSPECIFIED_TASK));

		helper.expect_failure(add(1, 13h, 14h), "Overlap detected with 'unspecified'.");
	}

	SECTION("Negative Session Index")
	{
		helper.expect_failure(edit(1, -1, 1h, 2h), "Invalid session index.");

		auto remove = UpdateTaskTimesMessage(PacketType::REMOVE_TASK_SESSION, helper.next_request_id(), TaskID(1), 9h, 10h);
		remove.sessionIndex = -1;
		helper.expect_failure(remove, "Invalid session index.");
	}
}

TEST_CASE("Session Time Entry", "[regression]")
{
	TestHelper<nullDatabase> helper;
	add_time_categories(helper);

	auto create = CreateTaskMessage(NO_PARENT, helper.next_request_id(), "a");
	create.timeEntry = { TimeEntry{ CATEGORY_A, CODE_1 }, TimeEntry{ CATEGORY_B, CODE_3 } };
	helper.expect_success(create);

	auto add = UpdateTaskTimesMessage(PacketType::ADD_TASK_SESSION, helper.next_request_id(), TaskID(1), 9h, 10h);

	const auto& sessions = helper.api.m_app.find_task(TaskID(1))->m_times;

	SECTION("Add - Use Task Time Entry")
	{
		helper.expect_success(add);
		CHECK(sessions[0].timeEntry == create.timeEntry);
	}

	SECTION("Add - With Time Entry, Missing Categories Come from Task")
	{
		add.timeEntry = { TimeEntry{ CATEGORY_A, CODE_2 } };
		helper.expect_success(add);
		CHECK(sessions[0].timeEntry == std::vector{ TimeEntry{ CATEGORY_A, CODE_2 }, TimeEntry{ CATEGORY_B, CODE_3 } });
	}

	SECTION("Edit")
	{
		helper.expect_success(add);

		auto edit = UpdateTaskTimesMessage(PacketType::EDIT_TASK_SESSION, helper.next_request_id(), TaskID(1), 9h, 11h);

		// not provided, leave it alone
		helper.expect_success(edit);
		CHECK(sessions[0].timeEntry == create.timeEntry);

		edit.timeEntry = { TimeEntry{ CATEGORY_A, CODE_2 }, TimeEntry{ CATEGORY_B, CODE_3 } };
		helper.expect_success(edit);
		CHECK(sessions[0].timeEntry == edit.timeEntry);
	}
}

TEST_CASE("Remove Session - Wrong Session is Never Removed", "[regression]")
{
	TestHelper<nullDatabase> helper;

	helper.expect_success(CreateTaskMessage(NO_PARENT, helper.next_request_id(), "a"));
	helper.expect_success(TaskMessage(PacketType::START_TASK, helper.next_request_id(), TaskID(1)));
	helper.expect_success(TaskMessage(PacketType::STOP_TASK, helper.next_request_id(), TaskID(1)));
	helper.expect_success(TaskMessage(PacketType::START_TASK, helper.next_request_id(), TaskID(1)));

	const auto& sessions = helper.api.m_app.find_task(TaskID(1))->m_times;
	const auto first = sessions[0];

	SECTION("Active Session")
	{
		auto remove = UpdateTaskTimesMessage(PacketType::REMOVE_TASK_SESSION, helper.next_request_id(), TaskID(1), sessions[1].start, std::nullopt);
		remove.sessionIndex = 1;

		helper.expect_failure(remove, "Cannot remove the active session. Stop the task first.");
	}

	SECTION("Start Time Does Not Match")
	{
		auto remove = UpdateTaskTimesMessage(PacketType::REMOVE_TASK_SESSION, helper.next_request_id(), TaskID(1), 1ms, 2ms);
		remove.sessionIndex = 0;

		helper.expect_failure(remove, "Session does not match. The sessions for the task have changed.");
	}

	// stopping the task only stops the active session
	helper.expect_success(TaskMessage(PacketType::STOP_TASK, helper.next_request_id(), TaskID(1)));

	REQUIRE(sessions.size() == 2);
	CHECK(sessions[0] == first);
	CHECK(sessions[1].stop.has_value());
}

TEST_CASE("Stop Task - Active Session is Not Last", "[regression]")
{
	TestHelper<nullDatabase> helper;
	helper.clock.auto_increment_test_time = false;
	helper.clock.time = 100h;

	helper.expect_success(CreateTaskMessage(NO_PARENT, helper.next_request_id(), "PTO"));

	// add a session in the future, start the task and then add another session. sessions are sorted when adding
	helper.expect_success(UpdateTaskTimesMessage(PacketType::ADD_TASK_SESSION, helper.next_request_id(), TaskID(1), 200h, 208h));
	helper.expect_success(TaskMessage(PacketType::START_TASK, helper.next_request_id(), TaskID(1)));
	helper.expect_success(UpdateTaskTimesMessage(PacketType::ADD_TASK_SESSION, helper.next_request_id(), TaskID(1), 50h, 58h));

	helper.clock.time = 101h;

	SECTION("Stop") { helper.expect_success(TaskMessage(PacketType::STOP_TASK, helper.next_request_id(), TaskID(1))); }
	SECTION("Finish") { helper.expect_success(TaskMessage(PacketType::FINISH_TASK, helper.next_request_id(), TaskID(1))); }

	const auto& sessions = helper.api.m_app.find_task(TaskID(1))->m_times;
	REQUIRE(sessions.size() == 3);
	CHECK(sessions[1].start == 100h);
	CHECK(sessions[1].stop == 101h);
	CHECK(sessions[2].stop == 208h);
}

TEST_CASE("Stop Unspecified Task - Time is Not Lost", "[regression]")
{
	TestHelper<nullDatabase> helper;

	helper.expect_success(CreateTaskMessage(NO_PARENT, helper.next_request_id(), "a"));

	SECTION("Unspecified Task Not Active")
	{
		helper.expect_success(TaskMessage(PacketType::START_TASK, helper.next_request_id(), TaskID(1)));
		helper.expect_failure(TaskMessage(PacketType::STOP_UNSPECIFIED_TASK, helper.next_request_id(), TaskID(1)), "Unspecified task is not active.");
	}

	SECTION("Task is Finished")
	{
		helper.expect_success(TaskMessage(PacketType::FINISH_TASK, helper.next_request_id(), TaskID(1)));
		helper.expect_success(TaskMessage(PacketType::START_UNSPECIFIED_TASK, helper.next_request_id(), UNSPECIFIED_TASK));
		helper.expect_failure(TaskMessage(PacketType::STOP_UNSPECIFIED_TASK, helper.next_request_id(), TaskID(1)), "Task with ID 1 is finished.");

		// still active, the user can pick another task
		REQUIRE(helper.api.m_app.active_task());
		CHECK(helper.api.m_app.active_task()->taskID() == UNSPECIFIED_TASK);
	}
}

TEST_CASE("Reports - Sessions Are Split at Midnight", "[regression]")
{
	TestHelper<nullDatabase> helper;
	helper.clock.auto_increment_test_time = false;

	const auto midnight = range_for_date(2, 4, 2025).start;

	helper.expect_success(CreateTaskMessage(NO_PARENT, helper.next_request_id(), "a"));

	const auto daily = [&](int month, int day, int year)
		{
			helper.sender.output.clear();
			helper.api.process_packet(RequestDailyReportMessage(helper.next_request_id(), month, day, year));
			auto messages = find_messages<DailyReportMessage>(helper.sender);
			REQUIRE(messages.size() == 1);
			return messages[0]->report;
		};

	SECTION("Stopped Session")
	{
		helper.expect_success(UpdateTaskTimesMessage(PacketType::ADD_TASK_SESSION, helper.next_request_id(), TaskID(1), midnight - 2h, midnight + 1h));

		CHECK(daily(2, 3, 2025).totalTime == 2h);
		CHECK(daily(2, 3, 2025).endTime == midnight);
		CHECK(daily(2, 4, 2025).totalTime == 1h);
		CHECK(daily(2, 4, 2025).startTime == midnight);
		CHECK(!daily(2, 5, 2025).found);

		// february 2nd was a sunday
		helper.sender.output.clear();
		helper.api.process_packet(RequestWeeklyReportMessage(helper.next_request_id(), 2, 2, 2025));

		auto weekly = find_messages<WeeklyReportMessage>(helper.sender);
		REQUIRE(weekly.size() == 1);

		std::chrono::milliseconds total = 0ms;
		for (auto&& report : weekly[0]->dailyReports) total += report.totalTime;

		CHECK(total == 3h);
	}

	SECTION("Session Covers an Entire Day")
	{
		helper.expect_success(UpdateTaskTimesMessage(PacketType::ADD_TASK_SESSION, helper.next_request_id(), TaskID(1), midnight - 1h, midnight + 25h));

		CHECK(daily(2, 4, 2025).totalTime == 24h);
		CHECK(daily(2, 5, 2025).totalTime == 1h);
	}

	SECTION("Active Session From Yesterday")
	{
		helper.clock.time = midnight - 1h;
		helper.expect_success(TaskMessage(PacketType::START_TASK, helper.next_request_id(), TaskID(1)));
		helper.clock.time = midnight + 2h;

		CHECK(daily(2, 3, 2025).totalTime == 1h);
		CHECK(daily(2, 4, 2025).totalTime == 2h);
		CHECK(!daily(2, 5, 2025).found);
	}

	SECTION("Invalid Date")
	{
		helper.expect_failure(RequestDailyReportMessage(helper.next_request_id(), 2, 30, 2025), "Invalid date.");
		helper.expect_failure(RequestDailyReportMessage(helper.next_request_id(), 0, 0, 2025), "Invalid date.");
	}
}

TEST_CASE("Range for Date Uses the Offset of That Day", "[regression]")
{
	const auto* zone = std::chrono::current_zone();

	// a day in winter and summer, one of these is always different than today in time zones with DST
	for (const auto ymd : { std::chrono::year_month_day{ std::chrono::year(2026), std::chrono::January, std::chrono::day(15) },
		std::chrono::year_month_day{ std::chrono::year(2026), std::chrono::July, std::chrono::day(15) },
		// days that DST starts and stops in the US
		std::chrono::year_month_day{ std::chrono::year(2026), std::chrono::March, std::chrono::day(8) },
		std::chrono::year_month_day{ std::chrono::year(2026), std::chrono::November, std::chrono::day(1) } })
	{
		const auto range = range_for_date(static_cast<unsigned>(ymd.month()), static_cast<unsigned>(ymd.day()), static_cast<int>(ymd.year()));

		const auto start = zone->to_local(std::chrono::sys_time<std::chrono::milliseconds>(range.start));
		const auto end = zone->to_local(std::chrono::sys_time<std::chrono::milliseconds>(range.end));

		CHECK(start == static_cast<std::chrono::local_days>(ymd));
		CHECK(end == static_cast<std::chrono::local_days>(ymd) + std::chrono::days(1));
	}
}

TEST_CASE("Database - Removed Data Does Not Come Back", "[regression][database]")
{
	FileDatabase file;

	{
		FileTestHelper helper(file.file);
		add_time_categories(helper);

		auto create = CreateTaskMessage(NO_PARENT, helper.next_request_id(), "a");
		create.timeEntry = { TimeEntry{ CATEGORY_A, CODE_1 }, TimeEntry{ CATEGORY_B, CODE_3 } };
		helper.expect_success(create);

		for (int i = 0; i < 12; i++)
		{
			helper.expect_success(UpdateTaskTimesMessage(PacketType::ADD_TASK_SESSION, helper.next_request_id(), TaskID(1), std::chrono::hours(i * 2), std::chrono::hours(i * 2 + 1)));
		}

		auto update = UpdateTaskMessage(helper.next_request_id(), TaskID(1), NO_PARENT, "a");
		update.timeEntry = { TimeEntry{ CATEGORY_B, CODE_3 } };
		helper.expect_success(update);

		auto remove = UpdateTaskTimesMessage(PacketType::REMOVE_TASK_SESSION, helper.next_request_id(), TaskID(1), 22h, 23h);
		remove.sessionIndex = 11;
		helper.expect_success(remove);
	}

	Reloaded reloaded(file.file);

	const auto* task = reloaded.api.m_app.find_task(TaskID(1));
	REQUIRE(task);
	CHECK(task->timeEntry == std::vector{ TimeEntry{ CATEGORY_B, CODE_3 } });
	REQUIRE(task->m_times.size() == 11);

	for (int i = 0; i < 11; i++)
	{
		CHECK(task->m_times[i].start == std::chrono::hours(i * 2));
		CHECK(task->m_times[i].timeEntry.size() == 2);
	}
}

TEST_CASE("Database - Failed Write Does Not Lose Sessions", "[regression][database]")
{
	FileDatabase file;

	{
		FileTestHelper helper(file.file);

		helper.expect_success(CreateTaskMessage(NO_PARENT, helper.next_request_id(), "a"));
		helper.expect_success(UpdateTaskTimesMessage(PacketType::ADD_TASK_SESSION, helper.next_request_id(), TaskID(1), 1h, 2h));

		// make inserting sessions fail
		helper.database.database().exec("create trigger fail before insert on timeEntrySession begin select raise(abort, 'test failure'); end");

		helper.sender.output.clear();

		SECTION("Single Write")
		{
			helper.api.process_packet(UpdateTaskTimesMessage(PacketType::ADD_TASK_SESSION, helper.next_request_id(), TaskID(1), 3h, 4h));
		}

		SECTION("Inside of a Bulk Update")
		{
			helper.api.process_packet(BasicMessage(PacketType::BULK_TASK_UPDATE_START));
			helper.api.process_packet(UpdateTaskTimesMessage(PacketType::ADD_TASK_SESSION, helper.next_request_id(), TaskID(1), 3h, 4h));
			helper.api.process_packet(BasicMessage(PacketType::BULK_TASK_UPDATE_FINISH));
		}

		CHECK(find_messages<ErrorMessage>(helper.sender).size() == 1);
		CHECK(!helper.database.transaction_in_progress());

		helper.database.database().exec("drop trigger fail");
	}

	Reloaded reloaded(file.file);

	const auto* task = reloaded.api.m_app.find_task(TaskID(1));
	REQUIRE(task);
	REQUIRE(task->m_times.size() == 1);
	CHECK(task->m_times[0].start == 1h);
}

TEST_CASE("Database - Bulk Update is Saved", "[regression][database]")
{
	FileDatabase file;

	{
		FileTestHelper helper(file.file);

		helper.api.process_packet(BasicMessage(PacketType::BULK_TASK_UPDATE_START));
		helper.api.process_packet(CreateTaskMessage(NO_PARENT, RequestID(1), "a"));
		helper.api.process_packet(CreateTaskMessage(NO_PARENT, RequestID(2), "b"));
		CHECK(helper.sender.output.empty());
		helper.api.process_packet(BasicMessage(PacketType::BULK_TASK_UPDATE_FINISH));
		CHECK(find_messages<SuccessResponse>(helper.sender).size() == 2);
	}

	Reloaded reloaded(file.file);
	CHECK(reloaded.api.m_app.find_task(TaskID(1)));
	CHECK(reloaded.api.m_app.find_task(TaskID(2)));
	CHECK(reloaded.api.m_app.m_nextTaskID == TaskID(3));
}

TEST_CASE("Database - Upgrade From First Version", "[regression][database]")
{
	FileDatabase file;

	{
		SQLite::Database database(file.file, SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
		database.exec("create table tasks (TaskID integer PRIMARY KEY, Name text, ParentID integer, State integer, CreateTime bigint, FinishTime bigint, Locked integer, ServerControlled integer)");
		database.exec("create table timeEntryCategory (TimeCategoryID integer PRIMARY KEY, TimeCategoryName text)");
		database.exec("create table timeEntryCode (TimeCategoryID integer, TimeCodeID integer, TimeCodeName text, PRIMARY KEY (TimeCategoryID, TimeCodeID))");
		database.exec("insert into tasks values (1, 'a', 0, 0, 1000, 0, 0, 0), (2, 'b', 0, 0, 1000, 0, 0, 0), (3, 'c', 1, 0, 1000, 0, 0, 0)");
		database.exec("insert into timeEntryCategory values (1, 'A')");
		// the second one doesn't have a category, loading it used to throw
		database.exec("insert into timeEntryCode values (1, 1, 'Code 1'), (5, 2, 'Orphan')");
		database.exec("PRAGMA user_version=1");
	}

	// the second load makes sure that upgrading an upgraded database does nothing
	for (int i = 0; i < 2; i++)
	{
		Reloaded reloaded(file.file);

		CHECK(find_messages<ErrorMessage>(reloaded.sender).empty());
		CHECK(reloaded.api.m_app.find_task(TaskID(1))->indexInParent == 0);
		CHECK(reloaded.api.m_app.find_task(TaskID(2))->indexInParent == 1);
		CHECK(reloaded.api.m_app.find_task(TaskID(3))->indexInParent == 0);

		REQUIRE(reloaded.api.m_app.timeCategories().categories.size() == 1);
		CHECK(reloaded.api.m_app.timeCategories().categories[0].codes.size() == 1);
	}
}

TEST_CASE("Bugzilla Failures", "[regression][bugzilla]")
{
	TestHelper<nullDatabase> helper;

	const std::string bugs = R"({ "bugs": [ { "id": 50, "assigned_to": "test", "summary": "bug 1", "status": "Assigned", "priority": "P2" } ] })";

	helper.expect_success(CreateTaskMessage(NO_PARENT, helper.next_request_id(), "bugs"));

	auto configure = BugzillaInfoMessage(BugzillaInstanceID(0), "bugzilla", "bugzilla.com", "key");
	configure.username = "test";
	configure.rootTaskID = TaskID(1);
	configure.groupTasksBy = { "priority" };

	const auto run = [&](const Message& message, std::vector<curlRequestResponse> responses)
		{
			helper.curl.clear();
			helper.curl.requestResponse = std::move(responses);
			helper.sender.output.clear();
			helper.api.process_packet(message);
		};

	const auto refresh = RequestMessage(PacketType::BUGZILLA_REFRESH, RequestID(100));

	SECTION("Configure - Invalid Responses Are Reported and Do Not Throw")
	{
		const auto [response, expected] = GENERATE(table<curlRequestResponse, std::string>({
			{ { "<html>proxy error</html>" }, "Failed to load fields from Bugzilla 'bugzilla'. Bugzilla did not respond with JSON. Check the URL." },
			{ { R"({ "error": true, "message": "The API key is invalid" })" }, "Failed to load fields from Bugzilla 'bugzilla'. Bugzilla error: The API key is invalid" },
			{ { "", "", true }, "Failed to load fields from Bugzilla 'bugzilla'. Could not connect to Bugzilla." } }));

		run(configure, { response });

		auto errors = find_messages<ErrorMessage>(helper.sender);
		REQUIRE(errors.size() == 1);
		CHECK(errors[0]->message == expected);
	}

	run(configure, { { R"({ "fields": [] })" }, { bugs }, { R"({ "bugs": [] })" } });
	REQUIRE(find_messages<ErrorMessage>(helper.sender).empty());
	REQUIRE(find_messages<FailureResponse>(helper.sender).empty());

	SECTION("Refresh - Failure is Reported Instead of Success")
	{
		run(refresh, { { "", "", true } });

		auto failures = find_messages<FailureResponse>(helper.sender);
		REQUIRE(failures.size() == 1);
		CHECK(failures[0]->message == "Could not connect to Bugzilla.");
		CHECK(find_messages<SuccessResponse>(helper.sender).empty());
	}

	SECTION("Refresh - Changes Made Before a Failure Are Still Sent")
	{
		// the second bug is missing its summary
		run(refresh, { { R"({ "bugs": [ { "id": 60, "assigned_to": "test", "summary": "bug 2", "status": "Assigned", "priority": "P2" }, { "id": 61, "priority": "P2" } ] })" }, { R"({ "bugs": [] })" } });

		CHECK(find_messages<FailureResponse>(helper.sender).size() == 1);
		auto tasks = find_messages<TaskInfoMessage>(helper.sender);
		REQUIRE(tasks.size() == 1);
		CHECK(tasks[0]->name == "60 - bug 2");
	}

	SECTION("Refresh - Does Not Stop the Active Task")
	{
		// parent of the bug
		helper.expect_success(TaskMessage(PacketType::START_TASK, helper.next_request_id(), TaskID(2)));

		run(refresh, { { bugs }, { bugs } });

		REQUIRE(helper.api.m_app.active_task());
		CHECK(helper.api.m_app.active_task()->taskID() == TaskID(2));
		CHECK(helper.api.m_app.active_task()->state == TaskState::ACTIVE);
	}

	SECTION("Refresh - Does Not Finish Tasks Created by the User")
	{
		helper.expect_success(CreateTaskMessage(TaskID(1), helper.next_request_id(), "my task"));
		const auto id = find_messages<TaskInfoMessage>(helper.sender).at(0)->taskID;

		run(refresh, { { bugs }, { bugs } });

		CHECK(helper.api.m_app.find_task(id)->state == TaskState::PENDING);
	}
}
