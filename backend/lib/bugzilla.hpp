#pragma once

#include "clock.hpp"
#include "curl.hpp"

#include "packets/bugzilla_info.hpp"
#include "packets/bugzilla_instance_id.hpp"
#include "packets/task_id.hpp"
#include "packets/request.hpp"

#include <simdjson.h>

#include <chrono>
#include <string>
#include <map>
#include <optional>

#include "packet_sender.hpp"

class MicroTask;
class API;
struct Database;
class Task;

struct BugzillaInstance
{
	BugzillaInstanceID instanceID;
	std::string bugzillaName;
	std::string bugzillaURL;
	std::string bugzillaApiKey;
	std::string bugzillaUsername;
	TaskID bugzillaRootTaskID = NO_PARENT;
	std::vector<std::string> bugzillaGroupTasksBy;
	std::map<std::string, std::string> bugzillaLabelToField;
	std::optional<std::chrono::milliseconds> lastBugzillaRefresh;

	std::map<int, TaskID> bugToTaskID;

	std::map<std::string, std::vector<std::string>> fields;

	BugzillaInstance(BugzillaInstanceID instanceID) : instanceID(instanceID) {}
};

class Bugzilla
{
public:
	Bugzilla(const Clock& clock, cURL& curl, PacketSender& sender)
		: m_clock(&clock),
		m_curl(&curl),
		m_sender(&sender)
	{
	}

	void receive_info(const BugzillaInfoMessage& info, MicroTask& app, API& api, Database& database);
	void send_info();

	void perform_refresh(const RequestMessage& request, MicroTask& app, API& api, Database& database);

	// The addresses that will be requested for a message. These allow everything to be downloaded before the message is
	// processed, so that nothing has to wait on the network.
	std::vector<std::string> addresses(const BugzillaInfoMessage& info) const;
	std::vector<std::string> addresses(const RequestMessage& refresh) const;

	const std::map<std::string, BugzillaInstance>& instances() const { return m_bugzilla; }

private:
	struct TaskChanges
	{
		std::vector<Task*> added;
		std::vector<Task*> updated;
	};

	// changes contains everything that was changed, even if the refresh fails with an exception
	void refresh(const RequestMessage& request, MicroTask& app, Database& database, TaskChanges& changes);
	void process_bugs(const simdjson::dom::element& doc, BugzillaInstance& info, MicroTask& app, TaskChanges& changes);
	void load_fields(BugzillaInstance& instance);

	// the element is only valid for as long as the parser. throws with a message for the user on any failure
	simdjson::dom::element request_json(simdjson::dom::parser& parser, const std::string& address);

public:
	void load_instance(const BugzillaInstance& instance);
	void next_instance_id(BugzillaInstanceID next);

private:
	class Task* parent_task_for_bug(MicroTask& app, const simdjson::dom::element& bug, TaskID currentParent, std::span<const std::string> groupTaskBy, std::vector<Task*>& new_tasks);

	const Clock* m_clock;
	cURL* m_curl;
	PacketSender* m_sender;

	BugzillaInstanceID m_nextBugzillaID = BugzillaInstanceID(1);
	std::map<std::string, BugzillaInstance> m_bugzilla;
};
