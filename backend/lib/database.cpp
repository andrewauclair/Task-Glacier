#include "database.hpp"
#include "api.hpp"

#include <SQLiteCpp/Transaction.h>
#include <SQLiteCpp/VariadicBind.h>

#include <format>
#include <iostream>
#include <map>
#include <sstream>

#include "packets/error.hpp"

/*
* Database Versions for Reference
* 
* 1 = 0.3.3
* 2 = 0.4.0
* 3 = 0.14.1
*/
static constexpr std::int32_t CURRENT_DATABASE_VERSION = 3;

static std::vector<std::string> split(const std::string& s, char delim) {
	std::vector<std::string> result;
	std::stringstream ss(s);
	std::string item;

	while (getline(ss, item, delim)) {
		result.push_back(item);
	}

	return result;
}

// anything the user needs to know about is also sent to the client as an ErrorMessage, which ends up in the log file
static void log_database(const std::string& message)
{
	std::cerr << std::format("[{:%m/%d/%y %H:%M:%S}] [DB] {}\n", std::chrono::system_clock::now(), message);
}

template<typename... Args>
void DatabaseImpl::execute(const char* sql, const Args&... args)
{
	SQLite::Statement statement(m_database, sql);
	SQLite::bind(statement, args...);
	statement.exec();
}

template<typename Func>
bool DatabaseImpl::write(PacketSender& sender, const char* description, Func&& func)
{
	bool started = false;

	try
	{
		// a savepoint works like a transaction, but can also be used when there is already a transaction in progress
		m_database.exec("SAVEPOINT tg_write");
		started = true;

		func();

		m_database.exec("RELEASE tg_write");

		return true;
	}
	catch (const std::exception& e)
	{
		const std::string error = e.what();

		log_database(std::format("Failed to write {}: {}", description, error));

		if (started)
		{
			try
			{
				m_database.exec("ROLLBACK TO tg_write");
				m_database.exec("RELEASE tg_write");
			}
			catch (const std::exception& rollback_error)
			{
				log_database(std::format("Failed to roll back {}: {}", description, rollback_error.what()));
			}
		}

		sender.send(std::make_unique<ErrorMessage>(std::format("Failed to save {}. {}", description, error)));
	}
	return false;
}

void DatabaseImpl::add_column_if_missing(const std::string& table, const std::string& column, const std::string& definition)
{
	SQLite::Statement query(m_database, "select count(*) from pragma_table_info(?) where name = ?");
	SQLite::bind(query, table, column);
	query.executeStep();

	if (query.getColumn(0).getInt() == 0)
	{
		m_database.exec(std::format("alter table {} add column {} {}", table, column, definition));
	}
}

DatabaseImpl::DatabaseImpl(const std::string& file, PacketSender& sender)
	: m_database(file, SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE, 5000)
{
	m_database.exec("PRAGMA journal_mode=WAL;");
	m_database.exec("PRAGMA synchronous=NORMAL;");

	// create and upgrade as a single unit, so that a failure can't leave us with a half upgraded database.
	// errors are not caught here. it isn't safe to continue with a database that doesn't have the tables we expect
	SQLite::Transaction transaction(m_database);

	m_database.exec("create table if not exists tasks (TaskID integer PRIMARY KEY, Name text, ParentID integer, State integer, CreateTime bigint, FinishTime bigint, Locked integer, ServerControlled integer, IndexInParent integer)");
	m_database.exec("create table if not exists timeEntryCategory (TimeCategoryID integer PRIMARY KEY, TimeCategoryName text)");
	m_database.exec("create table if not exists timeEntryCode (TimeCategoryID integer, TimeCodeID integer, TimeCodeName text, Archived integer, PRIMARY KEY (TimeCategoryID, TimeCodeID))");
	m_database.exec("create table if not exists timeEntryTask (TaskID integer, TimeCategoryID integer, TimeCodeID integer, PRIMARY KEY (TaskID, TimeCategoryID))");
	m_database.exec("create table if not exists timeEntrySession (TaskID integer, SessionIndex integer, TimeCategoryID integer, TimeCodeID integer, StartTime bigint, StopTime bigint, PRIMARY KEY (TaskID, SessionIndex, TimeCategoryID))");
	m_database.exec("create table if not exists bugzilla (BugzillaInstanceID integer PRIMARY KEY, Name text, URL text, APIKey text, UserName text, RootTaskID integer, LastRefresh bigint)");
	m_database.exec("create table if not exists bugzillaGroupBy (BugzillaInstanceID integer PRIMARY KEY, Field text)");
	m_database.exec("create table if not exists bugzillaBugToTask (BugzillaInstanceID integer, BugID integer, TaskID integer, PRIMARY KEY (BugzillaInstanceID, BugID))");
	m_database.exec("create table if not exists nextIDs (Name text PRIMARY KEY, ID integer)");

	SQLite::Statement get_version(m_database, "PRAGMA user_version;");
	get_version.executeStep();

	const int version = get_version.getColumn(0);

	// each upgrade builds on the previous one, so a database needs every upgrade since its version
	if (version < 2) // before 0.4.0
	{
		// introduced a IndexInParent column to the tasks table. the values will be corrected when reordering in the UI
		add_column_if_missing("tasks", "IndexInParent", "integer");

		std::map<int, int> nextIndex;
		std::vector<std::pair<int, int>> indexes;

		SQLite::Statement query(m_database, "select TaskID, ParentID from tasks where IndexInParent is null order by TaskID");

		while (query.executeStep())
		{
			indexes.emplace_back(query.getColumn(0).getInt(), nextIndex[query.getColumn(1).getInt()]++);
		}

		for (auto&& [taskID, index] : indexes)
		{
			execute("update tasks set IndexInParent = ? where TaskID = ?", index, taskID);
		}
	}

	if (version < 3) // before 0.14.0
	{
		// introduced an Archived column to the time entry code table
		add_column_if_missing("timeEntryCode", "Archived", "integer default 0");
	}

	if (version < CURRENT_DATABASE_VERSION)
	{
		m_database.exec(std::format("PRAGMA user_version={};", CURRENT_DATABASE_VERSION));
	}

	transaction.commit();
}

void DatabaseImpl::load(Bugzilla& bugzilla, MicroTask& app, API& api)
{
	load_time_entry(app);
	load_tasks(app);
	load_bugzilla_instances(bugzilla, app);
	load_next_ids(bugzilla, app);
}

void DatabaseImpl::write_task(const Task& task, PacketSender& sender)
{
	write(sender, "task", [&]() { write_task_rows(task); });
}

void DatabaseImpl::write_task_rows(const Task& task)
{
	const int taskID = task.taskID()._val;

	execute("insert or replace into tasks (TaskID, Name, ParentID, State, CreateTime, FinishTime, Locked, ServerControlled, IndexInParent) values(?, ?, ?, ?, ?, ?, ?, ?, ?)",
		taskID,
		task.m_name,
		task.parentID()._val,
		static_cast<int>(task.state),
		static_cast<std::int64_t>(task.createTime().count()),
		static_cast<std::int64_t>(task.m_finishTime.value_or(std::chrono::milliseconds(0)).count()),
		static_cast<int>(task.locked),
		static_cast<int>(task.serverControlled),
		task.indexInParent);

	// replace all the time entry and sessions, otherwise anything that was removed would come back on the next load
	execute("delete from timeEntryTask where TaskID = ?", taskID);
	execute("delete from timeEntrySession where TaskID = ?", taskID);

	SQLite::Statement insert_entry(m_database, "insert or replace into timeEntryTask (TaskID, TimeCategoryID, TimeCodeID) values(?, ?, ?)");

	for (const TimeEntry& entry : task.timeEntry)
	{
		SQLite::bind(insert_entry, taskID, entry.category.id._val, entry.code.id._val);
		insert_entry.exec();
		insert_entry.reset();
	}

	SQLite::Statement insert_session(m_database, "insert or replace into timeEntrySession (TaskID, SessionIndex, TimeCategoryID, TimeCodeID, StartTime, StopTime) values(?, ?, ?, ?, ?, ?)");

	std::int32_t index = 0;

	for (const TaskTimes& times : task.m_times)
	{
		const std::int64_t start = times.start.count();
		const std::int64_t stop = times.stop.value_or(std::chrono::milliseconds(0)).count();

		const auto insert = [&](int categoryID, int codeID)
			{
				SQLite::bind(insert_session, taskID, index, categoryID, codeID, start, stop);
				insert_session.exec();
				insert_session.reset();
			};

		if (times.timeEntry.empty())
		{
			insert(0, 0);
		}

		for (const TimeEntry& entry : times.timeEntry)
		{
			insert(entry.category.id._val, entry.code.id._val);
		}

		index++;
	}
}

void DatabaseImpl::write_next_task_id(TaskID nextID, PacketSender& sender)
{
	write(sender, "next task ID", [&]() { execute("insert or replace into nextIDs values ('task', ?)", nextID._val); });
}

void DatabaseImpl::write_bugzilla_instance(const BugzillaInstance& instance, PacketSender& sender)
{
	write(sender, "Bugzilla instance", [&]()
		{
			const int instanceID = instance.instanceID._val;

			execute("insert or replace into bugzilla values(?, ?, ?, ?, ?, ?, ?)",
				instanceID,
				instance.bugzillaName,
				instance.bugzillaURL,
				instance.bugzillaApiKey,
				instance.bugzillaUsername,
				instance.bugzillaRootTaskID._val,
				static_cast<std::int64_t>(instance.lastBugzillaRefresh.value_or(std::chrono::milliseconds(0)).count()));

			std::string group_by_full;

			for (const std::string& group_by : instance.bugzillaGroupTasksBy)
			{
				if (!group_by_full.empty())
				{
					group_by_full += ',';
				}
				group_by_full += group_by;
			}

			execute("insert or replace into bugzillaGroupBy values(?, ?)", instanceID, group_by_full);

			SQLite::Statement insert(m_database, "insert or replace into bugzillaBugToTask values(?, ?, ?)");

			for (auto&& [bug, task] : instance.bugToTaskID)
			{
				SQLite::bind(insert, instanceID, bug, task._val);
				insert.exec();
				insert.reset();
			}
		});
}

void DatabaseImpl::write_next_bugzilla_instance_id(BugzillaInstanceID nextID, PacketSender& sender)
{
	write(sender, "next Bugzilla instance ID", [&]() { execute("insert or replace into nextIDs values ('bugzilla', ?)", nextID._val); });
}

void DatabaseImpl::load_time_entry(MicroTask& app)
{
	SQLite::Statement query_category(m_database, "SELECT * FROM timeEntryCategory");
	SQLite::Statement query_code(m_database, "SELECT * FROM timeEntryCode");

	std::map<TimeCategoryID, TimeCategory> categories;

	query_category.executeStep();

	while (query_category.hasRow())
	{
		int id = query_category.getColumn(0);
		auto cat = TimeCategory{ TimeCategoryID(id) };
		cat.name = query_category.getColumn(1).getString();

		categories.emplace(cat.id, cat);

		query_category.executeStep();
	}

	query_code.executeStep();

	while (query_code.hasRow())
	{
		int catID = query_code.getColumn(0);
		int codeID = query_code.getColumn(1);
		std::string code_name = query_code.getColumn(2);
		int archived = query_code.getColumn(3);

		auto category = categories.find(TimeCategoryID(catID));

		if (category != categories.end())
		{
			category->second.codes.emplace_back(TimeCodeID(codeID), code_name, archived != 0);
		}
		else
		{
			log_database(std::format("Ignoring time code {} ({}). Time category {} does not exist", code_name, codeID, catID));
		}

		query_code.executeStep();
	}

	std::vector<TimeCategory> timeCategories;

	for (auto&& [id, cat] : categories)
	{
		timeCategories.push_back(cat);
	}

	app.load_time_entry(timeCategories);
}

void DatabaseImpl::load_tasks(MicroTask& app)
{
	SQLite::Statement query(m_database, "SELECT TaskID, Name, ParentID, State, CreateTime, FinishTime, Locked, ServerControlled, IndexInParent FROM tasks");
	query.executeStep();

	SQLite::Statement query_time_entry(m_database, "SELECT * FROM timeEntryTask WHERE TaskID == ? ORDER BY TimeCategoryID ASC");
	SQLite::Statement query_sessions(m_database, "SELECT * FROM timeEntrySession WHERE TaskID == ? ORDER BY SessionIndex ASC, TimeCategoryID ASC");

	while (query.hasRow())
	{
		int taskID = query.getColumn(0);
		std::string name = query.getColumn(1);
		int parentID = query.getColumn(2);
		int state = query.getColumn(3);
		std::int64_t create_time = query.getColumn(4);
		std::int64_t finish_time = query.getColumn(5);
		int locked = query.getColumn(6);
		int serverControlled = query.getColumn(7);
		int indexInParent = query.getColumn(8);

		Task task = Task(std::move(name), TaskID(taskID), TaskID(parentID), std::chrono::milliseconds(create_time));
		task.state = static_cast<TaskState>(state);
		task.m_finishTime = finish_time == 0 ? std::nullopt : std::optional(std::chrono::milliseconds(finish_time));
		task.indexInParent = indexInParent;
		task.locked = locked;
		task.serverControlled = serverControlled;

		query_time_entry.reset();
		query_time_entry.bind(1, taskID);
		query_time_entry.executeStep();

		while (query_time_entry.hasRow())
		{
			int catID = query_time_entry.getColumn(1);
			int codeID = query_time_entry.getColumn(2);

			auto pair = app.timeCategories().find(TimeCategoryID(catID), TimeCodeID(codeID));
			task.timeEntry.emplace_back(pair.first, pair.second);

			query_time_entry.executeStep();
		}

		// the session index in the database might have gaps, rows with the same index are the same session
		int current_index = -1;

		query_sessions.reset();
		query_sessions.bind(1, taskID);
		query_sessions.executeStep();

		while (query_sessions.hasRow())
		{
			int index = query_sessions.getColumn(1);
			int catID = query_sessions.getColumn(2);
			int codeID = query_sessions.getColumn(3);
			std::int64_t start_time = query_sessions.getColumn(4);
			std::int64_t stop_time = query_sessions.getColumn(5);

			auto pair = app.timeCategories().find(TimeCategoryID(catID), TimeCodeID(codeID));

			if (index == current_index)
			{
				task.m_times.back().timeEntry.emplace_back(pair.first, pair.second);
			}
			else
			{
				TaskTimes times{ std::chrono::milliseconds(start_time) };
				times.stop = stop_time == 0 ? std::nullopt : std::optional(std::chrono::milliseconds(stop_time));
				times.timeEntry.emplace_back(pair.first, pair.second);

				task.m_times.push_back(times);
				current_index = index;
			}

			query_sessions.executeStep();
		}

		app.load_task(task);

		query.executeStep();
	}
}

void DatabaseImpl::load_bugzilla_instances(Bugzilla& bugzilla, MicroTask& app)
{
	SQLite::Statement query_instances(m_database, "SELECT * FROM bugzilla");
	query_instances.executeStep();

	while (query_instances.hasRow())
	{
		int instanceID = query_instances.getColumn(0);
		std::string name = query_instances.getColumn(1);
		std::string url = query_instances.getColumn(2);
		std::string apiKey = query_instances.getColumn(3);
		std::string userName = query_instances.getColumn(4);
		int rootTaskID = query_instances.getColumn(5);
		std::int64_t last_refresh = query_instances.getColumn(6);

		query_instances.executeStep();

		BugzillaInstance instance = BugzillaInstance(BugzillaInstanceID(instanceID));
		instance.bugzillaName = name;
		instance.bugzillaURL = url;
		instance.bugzillaApiKey = apiKey;
		instance.bugzillaUsername = userName;
		instance.bugzillaRootTaskID = TaskID(rootTaskID);
		instance.lastBugzillaRefresh = last_refresh == 0 ? std::nullopt : std::optional(std::chrono::milliseconds(last_refresh));

		SQLite::Statement query_group_by(m_database, "SELECT * FROM bugzillaGroupBy WHERE BugzillaInstanceID == ?");
		query_group_by.bind(1, instanceID);

		if (query_group_by.executeStep())
		{
			instance.bugzillaGroupTasksBy = split(query_group_by.getColumn(1).getString(), ',');
		}

		SQLite::Statement query_bug_to_task(m_database, "SELECT * FROM bugzillaBugToTask WHERE BugzillaInstanceID == ?");
		query_bug_to_task.bind(1, instanceID);
		query_bug_to_task.executeStep();

		while (query_bug_to_task.hasRow())
		{
			int bug = query_bug_to_task.getColumn(1);
			int task = query_bug_to_task.getColumn(2);

			instance.bugToTaskID.emplace(bug, TaskID(task));

			query_bug_to_task.executeStep();
		}

		bugzilla.load_instance(instance);
	}
}

void DatabaseImpl::load_next_ids(Bugzilla& bugzilla, MicroTask& app)
{
	SQLite::Statement query(m_database, "SELECT * FROM nextIDs");
	query.executeStep();

	while (query.hasRow())
	{
		if (query.getColumn(0).getString() == "bugzilla")
		{
			bugzilla.next_instance_id(BugzillaInstanceID(query.getColumn(1).getInt()));
		}
		else if (query.getColumn(0).getString() == "task")
		{
			app.m_nextTaskID = TaskID(query.getColumn(1).getInt());
		}
		else if (query.getColumn(0).getString() == "category")
		{
			app.m_nextTimeCategoryID = TimeCategoryID(query.getColumn(1).getInt());
		}
		else if (query.getColumn(0).getString() == "code")
		{
			app.m_nextTimeCodeID = TimeCodeID(query.getColumn(1).getInt());
		}

		query.executeStep();
	}
}

void DatabaseImpl::remove_sessions(TaskID task, PacketSender& sender)
{
	write(sender, "removed sessions", [&]() { execute("delete from timeEntrySession where TaskID == ?", task._val); });
}

void DatabaseImpl::write_time_entry_config(const TimeCategory& entry, PacketSender& sender)
{
	write(sender, "time entry configuration", [&]()
		{
			execute("insert or replace into timeEntryCategory values (?, ?)", entry.id._val, entry.name);

			for (const TimeCode& code : entry.codes)
			{
				execute("insert or replace into timeEntryCode (TimeCategoryID, TimeCodeID, TimeCodeName, Archived) values (?, ?, ?, ?)", entry.id._val, code.id._val, code.name, static_cast<int>(code.archived));
			}
		});
}

void DatabaseImpl::write_next_time_category_id(TimeCategoryID nextID, PacketSender& sender)
{
	write(sender, "next time category ID", [&]() { execute("insert or replace into nextIDs values ('category', ?)", nextID._val); });
}

void DatabaseImpl::write_next_time_code_id(TimeCodeID nextID, PacketSender& sender)
{
	write(sender, "next time code ID", [&]() { execute("insert or replace into nextIDs values ('code', ?)", nextID._val); });
}

void DatabaseImpl::remove_time_category(const TimeCategory& entry, PacketSender& sender)
{
	write(sender, "removed time category", [&]()
		{
			execute("delete from timeEntryCategory where TimeCategoryID == ?", entry.id._val);
			execute("delete from timeEntryCode where TimeCategoryID == ?", entry.id._val);
		});
}

void DatabaseImpl::remove_time_code(const TimeCategory& entry, const TimeCode& code, PacketSender& sender)
{
	write(sender, "removed time code", [&]() { execute("delete from timeEntryCode where TimeCodeID == ?", code.id._val); });
}

void DatabaseImpl::start_transaction(PacketSender& sender)
{
	if (m_transaction_in_progress)
	{
		return;
	}

	try
	{
		m_database.exec("BEGIN TRANSACTION;");
		m_transaction_in_progress = true;
	}
	catch (const std::exception& e)
	{
		// not fatal, each write will be saved on its own instead
		log_database(std::format("Failed to start transaction: {}", e.what()));
	}
}

void DatabaseImpl::finish_transaction(PacketSender& sender)
{
	if (!m_transaction_in_progress)
	{
		return;
	}

	m_transaction_in_progress = false;

	try
	{
		m_database.exec("COMMIT;");
	}
	catch (const std::exception& e)
	{
		const std::string error = e.what();

		log_database(std::format("Failed to commit transaction: {}", error));

		// never leave the transaction open. everything we write from now on would become part of it and never be saved
		try
		{
			m_database.exec("ROLLBACK;");
		}
		catch (const std::exception& rollback_error)
		{
			log_database(std::format("Failed to roll back transaction: {}", rollback_error.what()));
		}

		sender.send(std::make_unique<ErrorMessage>(std::format("Failed to save changes. {}", error)));
	}
}

bool DatabaseImpl::transaction_in_progress() const
{
	return m_transaction_in_progress;
}
