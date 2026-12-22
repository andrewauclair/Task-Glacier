#pragma once

#include "background.hpp"
#include "core.hpp"

#include <functional>
#include <map>
#include <memory>
#include <string>

class wxWindow;

// Downloads from Bugzilla on another thread and gives the results to the core
class BugzillaManager
{
public:
	BugzillaManager(wxWindow* parent, Core& core);

	bool busy() const { return m_background.running(); }

	// opens the configuration if there isn't one
	void refresh();
	void configure();

	// The bug that a task was created for. Empty if it wasn't created for a bug.
	struct Bug
	{
		int id;
		wxString url;
	};
	std::optional<Bug> find_bug(TaskID task) const;

	// for the status bar
	std::function<void(const wxString&)> on_status;

private:
	struct Downloads
	{
		std::map<std::string, std::string> responses;
		wxString error;
	};

	void run(std::shared_ptr<Message> message);

	wxWindow* m_parent;
	Core* m_core;
	Background<Downloads> m_background;
};
