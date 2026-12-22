#include "api.hpp"
#include "simdjson.h"

#include "packets/request_daily_report.hpp"
#include "packets/request_weekly_report.hpp"
#include "packets/success_response.hpp"
#include "packets/failure_response.hpp"
#include "packets/time_entry.hpp"
#include "packets/weekly_report.hpp"
#include "packets/time_entry_data_packet.hpp"

#include <algorithm>
#include <iostream>
#include <tuple>

#include "packets/update_task_times.hpp"
#include "packets/version.hpp"

static bool is_valid_date(int month, int day, int year)
{
	return month > 0 && day > 0 && std::chrono::year_month_day(std::chrono::year(year), std::chrono::month(month), std::chrono::day(day)).ok();
}

void API::send_success(const RequestMessage& message)
{
	m_sender->send(std::make_unique<SuccessResponse>(message.origin()));
}

void API::send_failure(const RequestMessage& message, const std::string& error)
{
	m_sender->send(std::make_unique<FailureResponse>(message.origin(), error));
}

void API::process_packet(const Message& message)
{
	switch (message.packetType())
	{
	case PacketType::VERSION_REQUEST:
		m_sender->send(std::make_unique<VersionMessage>(APP_VERSION));
		break;
	case PacketType::CREATE_TASK:
		create_task(static_cast<const CreateTaskMessage&>(message));
		break;
	case PacketType::START_TASK:
	case PacketType::START_UNSPECIFIED_TASK:
		start_task(static_cast<const TaskMessage&>(message));
		break;
	case PacketType::STOP_TASK:
		stop_task(static_cast<const TaskMessage&>(message));
		break;
	case PacketType::STOP_UNSPECIFIED_TASK:
		stop_unspecified_task(static_cast<const TaskMessage&>(message));
		break;
	case PacketType::FINISH_TASK:
		finish_task(static_cast<const TaskMessage&>(message));
		break;
	case PacketType::UPDATE_TASK:
		update_task(static_cast<const UpdateTaskMessage&>(message));
		break;
	case PacketType::ADD_TASK_SESSION:
		add_task_session(static_cast<const UpdateTaskTimesMessage&>(message));
		break;
	case PacketType::EDIT_TASK_SESSION:
		edit_task_session(static_cast<const UpdateTaskTimesMessage&>(message));
		break;
	case PacketType::REMOVE_TASK_SESSION:
		remove_task_session(static_cast<const UpdateTaskTimesMessage&>(message));
		break;
	case PacketType::REQUEST_TASK:
		request_task(static_cast<const TaskMessage&>(message));
		break;
	case PacketType::REQUEST_CONFIGURATION:
	case PacketType::BULK_TASK_UPDATE_START:
	case PacketType::BULK_TASK_UPDATE_FINISH:
	case PacketType::REQUEST_TIME_ENTRY:
		handle_basic(static_cast<const BasicMessage&>(message));
		break;
	case PacketType::REQUEST_DAILY_REPORT:
	{
		const auto& request = static_cast<const RequestDailyReportMessage&>(message);

		if (!is_valid_date(request.month, request.day, request.year))
		{
			send_failure(request, "Invalid date.");
			break;
		}

		DailyReportMessage report(request.origin(), m_clock->now());
		report.report = create_daily_report(report.reportTime, request.month, request.day, request.year);

		m_sender->send(std::make_unique<DailyReportMessage>(report));

		break;
	}
	case PacketType::REQUEST_WEEKLY_REPORT:
	{
		const auto& request = static_cast<const RequestWeeklyReportMessage&>(message);

		if (!is_valid_date(request.month, request.day, request.year))
		{
			send_failure(request, "Invalid date.");
			break;
		}

		create_weekly_report(request.origin(), request.month, request.day, request.year);
		break;
	}
	case PacketType::TIME_ENTRY_MODIFY:
		time_entry_modify(static_cast<const TimeEntryModifyPacket&>(message));
		break;
	case PacketType::BUGZILLA_INFO:
	{
		const auto& info = static_cast<const BugzillaInfoMessage&>(message);

		m_bugzilla.receive_info(info, m_app, *this, *m_database);

		break;
	}
	case PacketType::BUGZILLA_REFRESH:
	{
		const auto& request = static_cast<const RequestMessage&>(message);

		m_bugzilla.perform_refresh(request, m_app, *this, *m_database);

		break;
	}
	}
}

void API::add_task_session(const UpdateTaskTimesMessage& message)
{
	auto* task = m_app.find_task(message.taskID);

	if (!task)
	{
		return send_failure(message, std::format("Task with ID {} does not exist.", message.taskID));
	}

	if (!message.stop.has_value())
	{
		return send_failure(message, "New session must have a stop time.");
	}

	if (message.stop <= message.start)
	{
		return send_failure(message, "Stop time cannot be before start time.");
	}

	if (const Task* overlap = m_app.find_overlap(message.start, message.stop))
	{
		return send_failure(message, std::format("Overlap detected with '{}'.", overlap->m_name));
	}

	if (message.checkForOverlaps)
	{
		return send_success(message);
	}

	TaskTimes times{ message.start, message.stop };

	// start with what the task would use and then replace any categories that were given a code
	m_app.fill_session_time_entry(*task, times);

	for (const TimeEntry& entry : message.timeEntry)
	{
		auto existing = std::find_if(times.timeEntry.begin(), times.timeEntry.end(), [&](const TimeEntry& e) { return e.category.id == entry.category.id; });

		if (existing != times.timeEntry.end())
		{
			*existing = entry;
		}
	}

	task->m_times.push_back(times);

	std::sort(task->m_times.begin(), task->m_times.end());

	m_database->write_task(*task, *m_sender);

	send_success(message);
	send_task_info(*task, false);
}

void API::edit_task_session(const UpdateTaskTimesMessage& message)
{
	auto* task = m_app.find_task(message.taskID);

	if (!task)
	{
		return send_failure(message, std::format("Task with ID {} does not exist.", message.taskID));
	}

	if (message.sessionIndex < 0 || message.sessionIndex >= static_cast<std::int32_t>(task->m_times.size()))
	{
		return send_failure(message, "Invalid session index.");
	}

	if (message.stop.has_value() && message.stop <= message.start)
	{
		return send_failure(message, "Stop time cannot be before start time.");
	}

	TaskTimes& times = task->m_times[message.sessionIndex];

	if (times.stop.has_value() && !message.stop.has_value())
	{
		return send_failure(message, "Cannot remove stop time.");
	}
	else if (!times.stop.has_value() && message.stop.has_value())
	{
		return send_failure(message, "Cannot add stop time.");
	}

	// check all the other sessions, including the ones on this task. overlapping sessions would be counted twice in the reports.
	// when only the time entry is changing there's nothing to check, sessions with an existing overlap still need to be editable
	const bool timesChanged = times.start != message.start || times.stop != message.stop;

	if (const Task* overlap = timesChanged ? m_app.find_overlap(message.start, message.stop, &times) : nullptr)
	{
		return send_failure(message, std::format("Overlap detected with '{}'.", overlap->m_name));
	}

	if (message.checkForOverlaps)
	{
		return send_success(message);
	}

	times.start = message.start;
	times.stop = message.stop;

	if (!message.timeEntry.empty())
	{
		times.timeEntry = message.timeEntry;
	}

	m_database->write_task(*task, *m_sender);

	send_success(message);
	send_task_info(*task, false);
}

void API::remove_task_session(const UpdateTaskTimesMessage& message)
{
	auto* task = m_app.find_task(message.taskID);

	if (!task)
	{
		return send_failure(message, std::format("Task with ID {} does not exist.", message.taskID));
	}

	if (message.sessionIndex < 0 || message.sessionIndex >= static_cast<std::int32_t>(task->m_times.size()))
	{
		return send_failure(message, "Invalid session index.");
	}

	const auto session = task->m_times.begin() + message.sessionIndex;

	if (!session->stop.has_value())
	{
		return send_failure(message, "Cannot remove the active session. Stop the task first.");
	}

	// the index alone isn't enough. if the client is out of date it would remove the wrong session and there's no way to get it back
	if (session->start != message.start)
	{
		return send_failure(message, "Session does not match. The sessions for the task have changed.");
	}

	task->m_times.erase(session);

	m_database->write_task(*task, *m_sender);

	send_success(message);
	send_task_info(*task, false);
}

void API::create_task(const CreateTaskMessage& message)
{
	const auto result = m_app.create_task(message.name, message.parentID);

	if (result)
	{
		auto* task = m_app.find_task(result.value());

		m_app.configure_task_time_entry(task->taskID(), message.timeEntry); 

		m_sender->send(std::make_unique<SuccessResponse>(message.origin()));

		send_task_info(*task, true);
	}
	else
	{
		m_sender->send(std::make_unique<FailureResponse>(message.origin(), result.error()));
	}
}

void API::start_task(const TaskMessage& message)
{
	auto* currentActiveTask = m_app.active_task();

	if (currentActiveTask && currentActiveTask->taskID() == UNSPECIFIED_TASK)
	{
		std::string failure;
		if (message.taskID == UNSPECIFIED_TASK)
		{
			failure = "Unspecified task is already active.";
		}
		else
		{
			failure = std::format("Cannot start task with ID {}. Unspecified task is active.", message.taskID);
		}
		m_sender->send(std::make_unique<FailureResponse>(message.origin(), failure));

		return;
	}

	const auto result = m_app.start_task(message.taskID);

	if (result)
	{
		m_sender->send(std::make_unique<FailureResponse>(message.origin(), result.value()));
	}
	else
	{
		m_sender->send(std::make_unique<SuccessResponse>(message.origin()));

		if (currentActiveTask)
		{
			send_task_info(*currentActiveTask, false);
		}

		auto* task = m_app.find_task(message.taskID);

		// don't send the unspecified task
		if (task->taskID() != UNSPECIFIED_TASK)
		{
			send_task_info(*task, false);
		}
		else
		{
			m_sender->send(std::make_unique<BasicMessage>(PacketType::UNSPECIFIED_TASK_ACTIVE));
		}
	}
}

void API::stop_task(const TaskMessage& message)
{
	if (message.taskID == UNSPECIFIED_TASK)
	{
		m_sender->send(std::make_unique<FailureResponse>(message.origin(), "Unspecified task cannot be stopped."));

		return;
	}

	const auto result = m_app.stop_task(message.taskID);

	if (result)
	{
		m_sender->send(std::make_unique<FailureResponse>(message.origin(), result.value()));
	}
	else
	{
		m_sender->send(std::make_unique<SuccessResponse>(message.origin()));

		auto* task = m_app.find_task(message.taskID);

		send_task_info(*task, false);
	}
}

void API::stop_unspecified_task(const TaskMessage& message)
{
	if (message.packetType() == PacketType::STOP_TASK)
	{
		m_sender->send(std::make_unique<FailureResponse>(message.origin(), "Unspecified task cannot be stopped."));

		return;
	}

	auto* unspecifiedTask = m_app.active_task();

	if (!unspecifiedTask || unspecifiedTask->taskID() != UNSPECIFIED_TASK)
	{
		return send_failure(message, "Unspecified task is not active.");
	}

	// check that the task can be started before we stop the unspecified task. otherwise the time would be lost
	const auto* newTask = message.taskID != UNSPECIFIED_TASK ? m_app.find_task(message.taskID) : nullptr;

	if (!newTask)
	{
		return send_failure(message, std::format("Task with ID {} does not exist.", message.taskID));
	}

	if (newTask->state == TaskState::FINISHED)
	{
		return send_failure(message, std::format("Task with ID {} is finished.", message.taskID));
	}

	const auto* session = unspecifiedTask->open_session();
	const auto startTime = session ? session->start : m_clock->now();

	(void) m_app.stop_task(UNSPECIFIED_TASK);

	const auto result = m_app.start_task(message.taskID, startTime);

	if (result)
	{
		m_sender->send(std::make_unique<FailureResponse>(message.origin(), result.value()));
	}
	else
	{
		m_sender->send(std::make_unique<SuccessResponse>(message.origin()));

		auto* task = m_app.find_task(message.taskID);

		send_task_info(*task, false);
	}
}

void API::finish_task(const TaskMessage& message)
{
	if (message.taskID == UNSPECIFIED_TASK && message.packetType() == PacketType::FINISH_TASK)
	{
		m_sender->send(std::make_unique<FailureResponse>(message.origin(), "Unspecified task cannot be finished."));

		return;
	}

	const auto result = m_app.finish_task(message.taskID);

	if (result)
	{
		m_sender->send(std::make_unique<FailureResponse>(message.origin(), result.value()));
	}
	else
	{
		m_sender->send(std::make_unique<SuccessResponse>(message.origin()));

		auto* task = m_app.find_task(message.taskID);

		send_task_info(*task, false);
	}
}

void API::update_task(const UpdateTaskMessage& message)
{
	auto* task = m_app.find_task(message.taskID);

	if (!task)
	{
		m_sender->send(std::make_unique<FailureResponse>(message.origin(), std::format("Task with ID {} does not exist.", message.taskID)));

		return;
	}

	const bool indexChanged = task->indexInParent != message.indexInParent;
	const bool parentChanged = task->parentID() != message.parentID;
	const bool stateChanged = task->state != message.state;

	// check everything before making any changes, so that the task is never partially updated
	if (parentChanged)
	{
		if (const auto error = m_app.validate_reparent(message.taskID, message.parentID))
		{
			return send_failure(message, error.value());
		}
	}

	// tasks are started, stopped and finished with their own messages
	if (stateChanged && !(task->state == TaskState::FINISHED && message.state == TaskState::PENDING))
	{
		return send_failure(message, "Illegal task state change");
	}

	task->m_name = message.name;
	task->locked = message.locked;
	task->indexInParent = message.indexInParent;
	task->timeEntry = message.timeEntry;

	if (stateChanged)
	{
		task->state = message.state;
		task->m_finishTime = std::nullopt;
	}

	if (parentChanged)
	{
		// also writes the task
		(void) m_app.reparent_task(message.taskID, message.parentID);
	}
	else
	{
		m_database->write_task(*task, *m_sender);
	}

	send_success(message);

	if (indexChanged || parentChanged)
	{
		fix_child_indexes(*task);
	}

	if (!m_app.is_bulk_update())
	{
		send_task_info(*task, false);
	}
	else
	{
		m_app.add_update_task(task->taskID());
	}
}

// give the moved task and its siblings the indexes 0 to N - 1. the task that was moved goes before the task that had its index
void API::fix_child_indexes(const Task& moved)
{
	std::vector<Task*> children = m_app.find_tasks_with_parent(moved.parentID());

	std::sort(children.begin(), children.end(), [moved = &moved](const Task* a, const Task* b)
		{
			if (a->indexInParent != b->indexInParent)
			{
				return a->indexInParent < b->indexInParent;
			}
			if (a == moved || b == moved)
			{
				return a == moved && b != moved;
			}
			return a->taskID() < b->taskID();
		});

	std::int32_t expectedIndex = 0;

	for (Task* child : children)
	{
		if (child->indexInParent != expectedIndex)
		{
			child->indexInParent = expectedIndex;

			if (!m_app.is_bulk_update())
			{
				send_task_info(*child, false);
			}
			else
			{
				m_app.add_update_task(child->taskID());
			}
			m_database->write_task(*child, *m_sender);
		}
		++expectedIndex;
	}
}

void API::request_task(const TaskMessage& message)
{
	const auto* task = m_app.find_task(message.taskID);

	if (task)
	{
		m_sender->send(std::make_unique<SuccessResponse>(message.origin()));

		send_task_info(*task, false);
	}
	else
	{
		m_sender->send(std::make_unique<FailureResponse>(message.origin(), std::format("Task with ID {} does not exist.", message.taskID)));
	}
}

void API::handle_basic(const BasicMessage& message)
{
	if (message.packetType() == PacketType::REQUEST_CONFIGURATION)
	{
		TimeEntryDataPacket data({});

		auto& time_categories = m_app.timeCategories();
		
		for (auto&& category : time_categories.categories)
		{
			TimeCategory packet = TimeCategory(category.id, category.name);

			for (auto&& code : category.codes)
			{
				TimeCode codePacket = TimeCode(code.id, code.name, code.archived);

				packet.codes.push_back(codePacket);
			}
			data.timeCategories.push_back(packet);
		}
		m_sender->send(std::make_unique<TimeEntryDataPacket>(data));

		m_app.send_all_tasks();

		m_bugzilla.send_info();

		m_sender->send(std::make_unique<BasicMessage>(PacketType::REQUEST_CONFIGURATION_COMPLETE));
	}
	else if (message.packetType() == PacketType::BULK_TASK_UPDATE_START)
	{
		// pause any task updates until we receive the finish
		// this message will be followed by the task updates, all using the same request ID
		if (!m_app.is_bulk_update())
		{
			m_app.start_bulk_update();
			m_sender->start_bulk();
			m_database->start_transaction(*m_sender);
		}
	}
	else if (message.packetType() == PacketType::BULK_TASK_UPDATE_FINISH)
	{
		// now send the task update for any tasks that changed
		if (m_app.is_bulk_update())
		{
			// make sure everything is saved before we tell the client that it is
			m_database->finish_transaction(*m_sender);
			m_app.finish_bulk_update();
			m_sender->finish_bulk();
		}
	}
}

void API::send_task_info(const Task& task, bool newTask)
{
	auto info = std::make_unique<TaskInfoMessage>(task.taskID(), task.parentID(), task.m_name);

	info->state = task.state;
	info->createTime = task.createTime();
	info->finishTime = task.m_finishTime;
	info->newTask = newTask;
	info->indexInParent = task.indexInParent;
	info->serverControlled = task.serverControlled;
	info->locked = task.locked;
	info->times = task.m_times;
	info->timeEntry = task.timeEntry;
	info->labels = task.labels;

	m_sender->send(std::move(info));
}

void API::time_entry_modify(const TimeEntryModifyPacket& message)
{
	std::int32_t categoryIndex = -1;

	for (auto&& category : message.categories)
	{
		categoryIndex++;

		TimeCategory* timeCategory = nullptr;

		if (category.id == TimeCategoryID(0) && category.type == TimeCategoryModType::ADD)
		{
			// creating new time category
			auto result = std::find_if(m_app.timeCategories().categories.begin(), m_app.timeCategories().categories.end(), [&](auto&& cat) { return cat.name == category.name; });

			if (result != m_app.timeCategories().categories.end())
			{
				m_sender->send(std::make_unique<FailureResponse>(message.origin(), std::format("Time Category with name '{}' already exists", category.name)));
				return;
			}

			TimeCategory newCategory{ m_app.m_nextTimeCategoryID, category.name };

			m_app.m_nextTimeCategoryID++;

			m_database->write_next_time_category_id(m_app.m_nextTimeCategoryID, *m_sender);

			m_app.timeCategories().categories.push_back(newCategory);

			timeCategory = &m_app.timeCategories().categories.back();
		}
		else
		{
			auto result = std::find_if(m_app.timeCategories().categories.begin(), m_app.timeCategories().categories.end(), [&](auto&& cat) { return cat.id == category.id;});

			if (result != m_app.timeCategories().categories.end())
			{
				timeCategory = &*result;
			}
			else
			{
				// failed to find a time category with the given ID
				m_sender->send(std::make_unique<FailureResponse>(message.origin(), std::format("Time Category with ID {} does not exist", category.id)));
				return;
			}
		}

		if (timeCategory == nullptr)
		{
			return;
		}

		const auto add_code_to_category = [request = message.origin(), app = &m_app, database = m_database, sender = m_sender](TimeCategory& category, const TimeEntryModifyPacket::Code& code)
			{
				const bool newCode = code.codeID == TimeCodeID(0);

				if (newCode)
				{
					const auto existing = std::find_if(category.codes.begin(), category.codes.end(), [&](auto&& c) { return c.name == code.name; });

					if (existing != category.codes.end())
					{
						sender->send(std::make_unique<FailureResponse>(request, std::format("Time Code with name '{}' already exists on Time Category '{}'", code.name, category.name)));
						return true;
					}
					else
					{
						TimeCode timeCode{ app->m_nextTimeCodeID, code.name, code.archived };

						app->m_nextTimeCodeID++;

						category.codes.push_back(timeCode);

						database->write_next_time_code_id(app->m_nextTimeCodeID, *sender);
					}
				}
				return false;
			};

		if (category.type == TimeCategoryModType::UPDATE)
		{
			// update names
			timeCategory->name = category.name;

			for (auto&& code : message.codes)
			{
				if (code.categoryIndex != categoryIndex)
				{
					continue;
				}

				if (code.type == TimeCategoryModType::ADD)
				{
					if (add_code_to_category(*timeCategory, code))
					{
						return;
					}
				}
				else
				{
					auto result = std::find_if(timeCategory->codes.begin(), timeCategory->codes.end(), [&](auto&& c) { return c.id == code.codeID; });

					if (result != timeCategory->codes.end())
					{
						result->name = code.name;
						result->archived = code.archived;
					}
					else
					{
						m_sender->send(std::make_unique<FailureResponse>(message.origin(), std::format("Time Code with ID {} does not exist", code.codeID)));
						return;
					}
				}
			}

			m_database->write_time_entry_config(*timeCategory, *m_sender);
		}
		else
		{
			for (auto&& code : message.codes)
			{
				if (code.categoryIndex != categoryIndex)
				{
					continue;
				}

				if (add_code_to_category(*timeCategory, code))
				{
					return;
				}
			}

			m_database->write_time_entry_config(*timeCategory, *m_sender);
		}
		
	}
	m_sender->send(std::make_unique<SuccessResponse>(message.origin()));

	TimeEntryDataPacket data({});

	for (auto&& category : m_app.timeCategories().categories)
	{
		TimeCategory packet = TimeCategory(category.id, category.name);

		for (auto&& code : category.codes)
		{
			TimeCode codePacket = TimeCode(code.id, code.name, code.archived);

			packet.codes.push_back(codePacket);
		}
		data.timeCategories.push_back(packet);
	}
	m_sender->send(std::make_unique<TimeEntryDataPacket>(data));
}

DailyReport API::create_daily_report(std::chrono::milliseconds now, int month, int day, int year)
{
	DailyReport report;

	const auto range = range_for_date(month, day, year);

	std::vector<MicroTask::FindTasksOnDay> tasks = m_app.find_tasks_on_day(range, now);

	report.found = !tasks.empty();
	report.month = month;
	report.day = day;
	report.year = year;

	std::sort(tasks.begin(), tasks.end(), [](const MicroTask::FindTasksOnDay& a, const MicroTask::FindTasksOnDay& b)
		{
			return std::tuple(a.time.taskID, a.time.startStopIndex) < std::tuple(b.time.taskID, b.time.startStopIndex);
		});

	bool first = true;

	for (auto&& task : tasks)
	{
		report.times.push_back(task.time);

		const TaskTimes& times = task.task->m_times[task.time.startStopIndex];

		// only count the part of the session that is on this day. the rest of it is counted on the other days
		const auto start = std::max(times.start, range.start);
		const auto stop = std::min(times.stop.value_or(now), range.end);
		const auto timeForTask = std::max(stop - start, std::chrono::milliseconds(0));

		report.startTime = first ? start : std::min(report.startTime, start);

		if (times.stop.has_value())
		{
			report.endTime = std::max(report.endTime, stop);
		}

		report.totalTime += timeForTask;

		for (auto&& timeCode : times.timeEntry)
		{
			report.timePerTimeEntry[timeCode] += timeForTask;
		}
		first = false;
	}

	return report;
}

void API::create_weekly_report(RequestOrigin request, int month, int day, int year)
{
	WeeklyReportMessage report(request, m_clock->now());

	auto days = static_cast<std::chrono::local_days>(std::chrono::year_month_day(std::chrono::year(year), std::chrono::month(month), std::chrono::day(day)));

	for (DailyReport& dailyReport : report.dailyReports)
	{
		const auto ymd = std::chrono::year_month_day(days);

		dailyReport = create_daily_report(report.reportTime, static_cast<unsigned int>(ymd.month()), static_cast<unsigned int>(ymd.day()), static_cast<int>(ymd.year()));

		days += std::chrono::days(1);
	}

	m_sender->send(std::make_unique<WeeklyReportMessage>(report));
}
