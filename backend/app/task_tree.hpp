#pragma once

#include "core.hpp"
#include "refreshable.hpp"

#include <wx/dataview.h>
#include <wx/panel.h>

#include <functional>
#include <set>

class TaskTreeModel;
class wxSearchCtrl;

// Tree of all the tasks, or of the tasks below another task, with a search box. Reads the tasks directly from the core.
class TaskTree : public wxPanel, public Refreshable
{
public:
	TaskTree(wxWindow* parent, Core& core, bool read_only, TaskID root = NO_PARENT);

	TaskID root() const;

	void refresh() override;

	Task* selected() const;
	void select(TaskID id);
	void focus_search();

	// the IDs of the tasks that the user collapsed, to save them
	wxString collapsed() const;
	void set_collapsed(const wxString& ids);

	std::function<void(Task&)> on_activate;
	// null when nothing is selected
	std::function<void(Task*)> on_context_menu;
	std::function<void()> on_select;

private:
	void bind_drag_and_drop();
	void expand(const wxDataViewItem& parent);

	Core* m_core;
	wxSearchCtrl* m_search;
	wxDataViewCtrl* m_view;
	wxObjectDataPtr<TaskTreeModel> m_model;

	// tasks are expanded unless the user collapsed them
	std::set<int> m_collapsed;
	bool m_refreshing = false;
};
