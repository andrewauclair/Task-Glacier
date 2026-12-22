#include "bugzilla.hpp"
#include "api.hpp"

#include "packets/error.hpp"
#include "packets/success_response.hpp"
#include "packets/failure_response.hpp"

#include <format>
#include <memory>
#include <stdexcept>
#include <string>

static void apply_info(BugzillaInstance& instance, const BugzillaInfoMessage& info)
{
	instance.bugzillaName = info.name;
	instance.bugzillaURL = info.URL;
	instance.bugzillaApiKey = info.apiKey;
	instance.bugzillaUsername = info.username;
	instance.bugzillaRootTaskID = info.rootTaskID;
	instance.bugzillaGroupTasksBy = info.groupTasksBy;
	instance.bugzillaLabelToField = info.labelToField;
}

static std::string fields_address(const BugzillaInstance& instance)
{
	return instance.bugzillaURL + "/rest/field/bug?api_key=" + instance.bugzillaApiKey;
}

struct BugAddresses
{
	std::string assigned;
	std::string cc;
};

static BugAddresses bug_addresses(const BugzillaInstance& info, RequestID requestID)
{
	std::string parameters = "=" + info.bugzillaUsername + "&api_key=" + info.bugzillaApiKey;

	// not the initial refresh and not an internal request. only get latest changes
	if (info.lastBugzillaRefresh.has_value() && requestID != RequestID(0))
	{
		// YYYY-MM-DDTHH24:MI:SSZ
		const auto last_refresh = std::chrono::floor<std::chrono::seconds>(std::chrono::sys_time<std::chrono::milliseconds>(info.lastBugzillaRefresh.value()));

		parameters += std::format("&last_change_time={:%Y-%m-%dT%H:%M:%SZ}", last_refresh);
	}
	else
	{
		// find all bugs that are not resolved for the initial refresh
		parameters += "&resolution=---";
	}

	const std::string address = info.bugzillaURL + "/rest/bug?";

	return { address + "assigned_to" + parameters, address + "cc" + parameters };
}

std::vector<std::string> Bugzilla::addresses(const BugzillaInfoMessage& info) const
{
	// changing the configuration also refreshes all of the bugs, see receive_info
	auto instances = m_bugzilla;

	auto& instance = instances.try_emplace(info.name, BugzillaInstance(m_nextBugzillaID)).first->second;
	apply_info(instance, info);

	std::vector<std::string> result{ fields_address(instance) };

	for (auto&& [name, other] : instances)
	{
		const auto bugs = bug_addresses(other, RequestID(0));

		result.push_back(bugs.assigned);
		result.push_back(bugs.cc);
	}
	return result;
}

std::vector<std::string> Bugzilla::addresses(const RequestMessage& refresh) const
{
	std::vector<std::string> result;

	for (auto&& [name, instance] : m_bugzilla)
	{
		const auto bugs = bug_addresses(instance, refresh.requestID);

		result.push_back(bugs.assigned);
		result.push_back(bugs.cc);
	}
	return result;
}

void Bugzilla::receive_info(const BugzillaInfoMessage& info, MicroTask& app, API& api, Database& database)
{
	BugzillaInstance* instance = nullptr;

	if (!m_bugzilla.contains(info.name))
	{
		m_bugzilla.emplace(info.name, BugzillaInstance(m_nextBugzillaID));
		++m_nextBugzillaID;

		database.write_next_bugzilla_instance_id(m_nextBugzillaID, *m_sender);
	}
	
	instance = &m_bugzilla.at(info.name);

	apply_info(*instance, info);

	database.write_bugzilla_instance(*instance, *m_sender);

	send_info();

	// get the field values from bugzilla
	try
	{
		load_fields(*instance);
	}
	catch (const std::exception& e)
	{
		// the configuration is saved. there's no point in trying a refresh if this didn't work
		m_sender->send(std::make_unique<ErrorMessage>(std::format("Failed to load fields from Bugzilla '{}'. {}", info.name, e.what())));
		return;
	}

	RequestMessage request(PacketType::BUGZILLA_REFRESH, RequestID(0));

	perform_refresh(request, app, api, database);
}

simdjson::dom::element Bugzilla::request_json(simdjson::dom::parser& parser, const std::string& address)
{
	const auto result = m_curl->execute_request(address);

	if (!result)
	{
		throw std::runtime_error("Could not connect to Bugzilla.");
	}

	simdjson::dom::element doc;

	if (parser.parse(simdjson::padded_string(result.value())).get(doc) != simdjson::SUCCESS)
	{
		throw std::runtime_error("Bugzilla did not respond with JSON. Check the URL.");
	}

	// bugzilla reports errors (such as an invalid API key) with: { "error": true, "message": "..." }
	std::string_view message;

	if (doc["error"].error() == simdjson::SUCCESS && doc["message"].get(message) == simdjson::SUCCESS)
	{
		throw std::runtime_error(std::format("Bugzilla error: {}", message));
	}
	return doc;
}

void Bugzilla::load_fields(BugzillaInstance& instance)
{
	simdjson::dom::parser parser;
	const auto doc = request_json(parser, fields_address(instance));

	std::map<std::string, std::vector<std::string>> fields;

	for (auto field : doc["fields"])
	{
		auto name = std::string(std::string_view(field["name"]));

		std::vector<std::string> values;

		if (field.at_key("values").error() != simdjson::error_code::NO_SUCH_FIELD)
		{
			for (auto value : field["values"])
			{
				try
				{
					values.emplace_back(std::string_view(value["name"]));
				}
				catch (const simdjson::simdjson_error&)
				{
				}
			}
		}

		fields[name] = values;
	}

	instance.fields = std::move(fields);
}

Task* Bugzilla::parent_task_for_bug(MicroTask& app, const simdjson::dom::element& bug, TaskID currentParent, std::span<const std::string> groupTaskBy, std::vector<Task*>& new_tasks)
{
	auto field = groupTaskBy[0];
	groupTaskBy = groupTaskBy.subspan(1);

	if (bug.at_key(field).error() == simdjson::error_code::NO_SUCH_FIELD)
	{
		return nullptr;
	}
	simdjson::dom::element temp = bug[field];

	std::string groupBy;

	if (temp.is_array() && temp.get_array().size() > 0)
	{
		groupBy = temp.get_array().at(0);
	}
	else if (!temp.is_array())
	{
		groupBy = std::string(std::string_view(temp));
	}
	
	Task* task = app.find_task_with_parent_and_name(groupBy, currentParent);

	if (!task)
	{
		// make sure the parent task isn't finished
		if (auto* parent = app.find_task(currentParent))
		{
			app.reopen_task(*parent);
		}

		const auto result = app.create_task(groupBy, currentParent, true);

		if (!result)
		{
			throw std::runtime_error(result.error());
		}

		task = app.find_task(result.value());

		new_tasks.push_back(task);
	}

	if (groupTaskBy.empty())
	{
		return task;
	}
	return parent_task_for_bug(app, bug, task->taskID(), groupTaskBy, new_tasks);
}

void Bugzilla::send_info()
{
	for (auto&& [name, info] : m_bugzilla)
	{
		auto bugzilla = BugzillaInfoMessage(info.instanceID, info.bugzillaName, info.bugzillaURL, info.bugzillaApiKey);
		bugzilla.username = info.bugzillaUsername;
		bugzilla.rootTaskID = info.bugzillaRootTaskID;
		bugzilla.groupTasksBy = info.bugzillaGroupTasksBy;
		bugzilla.labelToField = info.bugzillaLabelToField;

		m_sender->send(std::make_unique<BugzillaInfoMessage>(bugzilla));
	}
}

void Bugzilla::perform_refresh(const RequestMessage& request, MicroTask& app, API& api, Database& database)
{
	TaskChanges changes;
	std::string error;

	// a refresh can change a lot of tasks, it's much faster to save them all together
	const bool using_transaction = !database.transaction_in_progress();

	if (using_transaction)
	{
		database.start_transaction(*m_sender);
	}

	try
	{
		refresh(request, app, database, changes);
	}
	catch (const std::exception& e)
	{
		error = e.what();
	}

	if (using_transaction)
	{
		database.finish_transaction(*m_sender);
	}

	if (!error.empty())
	{
		m_sender->send(std::make_unique<FailureResponse>(request.origin(), error));
	}
	else if (request.requestID != RequestID(0))
	{
		m_sender->send(std::make_unique<SuccessResponse>(request.origin()));
	}

	// always send the changes, even if the refresh failed part way through. otherwise the client wouldn't know about them
	if (!changes.added.empty() || !changes.updated.empty())
	{
		BulkSend bulk(*m_sender);

		m_sender->send(std::make_unique<BasicMessage>(PacketType::BULK_TASK_INFO_START));

		for (Task* task : changes.added)
		{
			api.send_task_info(*task, true);
		}

		for (Task* task : changes.updated)
		{
			api.send_task_info(*task, false);
		}

		m_sender->send(std::make_unique<BasicMessage>(PacketType::BULK_TASK_INFO_FINISH));
	}
}

void Bugzilla::process_bugs(const simdjson::dom::element& doc, BugzillaInstance& info, MicroTask& app, TaskChanges& changes)
{
	const auto bug_tasks = [&info]()
		{
			std::vector<TaskID> tasks;

			for (auto&& [bug, task] : info.bugToTaskID)
			{
				tasks.push_back(task);
			}
			return tasks;
		};

	// remember the state of all the non-bug children of the root task. the ones we created will be finished if they don't have active bugs
	std::map<TaskID, TaskState> helperTasks;
	app.find_bugzilla_helper_tasks(info.bugzillaRootTaskID, bug_tasks(), helperTasks);

	for (auto bug : doc["bugs"])
	{
		// find the parent for this task
		Task* parent = app.find_task(info.bugzillaRootTaskID);

		if (!info.bugzillaGroupTasksBy.empty())
		{
			parent = parent_task_for_bug(app, bug, info.bugzillaRootTaskID, info.bugzillaGroupTasksBy, changes.added);
		}

		// tasks can't be added to finished tasks. only touch the ones that are finished, one of these could be the active task
		for (Task* next = parent; next; next = app.find_task(next->parentID()))
		{
			// changes to helper tasks are sent below
			if (app.reopen_task(*next) && !helperTasks.contains(next->taskID()))
			{
				changes.updated.push_back(next);
			}
		}

		const int bug_id = static_cast<int>(bug["id"].get_int64().value());

		const bool cc_only = std::string_view(bug["assigned_to"]) != info.bugzillaUsername;

		const auto name = std::format("{} - {}{}", bug_id, cc_only ? "(cc) " : "", std::string_view(bug["summary"]));

		// check if we already have a task ID for this bug
		auto iter = info.bugToTaskID.find(bug_id);

		if (iter != info.bugToTaskID.end())
		{
			Task* task = app.find_task(iter->second);

			if (!task)
			{
				continue;
			}

			bool sendInfo = false;

			if (name != task->m_name)
			{
				app.rename_task(iter->second, name);

				sendInfo = true;
			}

			if (parent && parent->taskID() != task->parentID())
			{
				app.reparent_task(task->taskID(), parent->taskID());

				sendInfo = true;
			}

			if (std::string_view(bug["status"]) == "RESOLVED")
			{
				app.finish_task(task->taskID());

				sendInfo = true;
			}

			if (sendInfo)
			{
				changes.updated.push_back(task);
			}
		}
		else if (parent)
		{
			const auto result = app.create_task(name, parent->taskID(), true);

			if (!result)
			{
				throw std::runtime_error(result.error());
			}

			auto* task = app.find_task(result.value());

			changes.added.push_back(task);

			info.bugToTaskID.emplace(bug_id, task->taskID());
		}
	}

	const auto bugTasks = bug_tasks();

	for (auto&& [taskID, state] : helperTasks)
	{
		Task* task = app.find_task(taskID);

		if (!task)
		{
			continue;
		}

		// never finish tasks that the user created or a task that is being worked on
		if (task->serverControlled && task->state == TaskState::PENDING && !app.task_has_active_bug_tasks(taskID, bugTasks))
		{
			app.finish_task(taskID);
		}

		if (task->state != state)
		{
			changes.updated.push_back(task);
		}
	}
}

void Bugzilla::refresh(const RequestMessage& request, MicroTask& app, Database& database, TaskChanges& changes)
{
	const auto now = m_clock->now();

	for (auto&& [name, info] : m_bugzilla)
	{
		if (app.find_task(info.bugzillaRootTaskID) == nullptr)
		{
			throw std::runtime_error(std::format("Root task {} does not exist", info.bugzillaRootTaskID));
		}
	}

	for (auto&& [instanceName, info] : m_bugzilla)
	{
		const auto addresses = bug_addresses(info, request.requestID);

		// make both of the requests before making any changes
		simdjson::dom::parser assignedParser;
		simdjson::dom::parser ccParser;

		const auto assigned = request_json(assignedParser, addresses.assigned);
		const auto cc = request_json(ccParser, addresses.cc);

		try
		{
			process_bugs(assigned, info, app, changes);
			process_bugs(cc, info, app, changes);

			info.lastBugzillaRefresh = now;
		}
		catch (...)
		{
			// save the bugs that we did create tasks for. otherwise they would all be created again the next time the server starts
			database.write_bugzilla_instance(info, *m_sender);
			throw;
		}

		database.write_bugzilla_instance(info, *m_sender);
	}
}

void Bugzilla::load_instance(const BugzillaInstance& instance)
{
	m_bugzilla.emplace(instance.bugzillaName, instance);
}

void Bugzilla::next_instance_id(BugzillaInstanceID next)
{
	m_nextBugzillaID = next;
}
