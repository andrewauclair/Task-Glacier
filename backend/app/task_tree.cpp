#include "task_tree.hpp"
#include "report_rows.hpp"
#include "ui_util.hpp"

#include <wx/arrstr.h>
#include <wx/dataobj.h>
#include <wx/sizer.h>
#include <wx/srchctrl.h>

#include <algorithm>
#include <limits>
#include <map>

// The IDs of the items are the task IDs. The root of the tree is an invalid item (0), for both the entire tree and for the
// tasks below another task.
class TaskTreeModel : public wxDataViewModel
{
public:
	enum Column
	{
		NAME,
		TODAY
	};

	TaskTreeModel(Core& core, TaskID root) : m_core(&core), m_root(root) {}

	TaskID root() const { return m_root; }

	// the task that is the parent of all the children of the item
	TaskID parent_task(const wxDataViewItem& item) const { return item.IsOk() ? TaskID(id(item)) : m_root; }

	static wxDataViewItem item(int id) { return wxDataViewItem(reinterpret_cast<void*>(static_cast<std::intptr_t>(id))); }
	static int id(const wxDataViewItem& item) { return static_cast<int>(reinterpret_cast<std::intptr_t>(item.GetID())); }

	Task* task(const wxDataViewItem& item) const { return item.IsOk() ? m_core->tasks().find_task(TaskID(id(item))) : nullptr; }

	bool contains(int id) const { return m_parents.contains(id); }

	// returns true if the tree has changed, false if only the tasks in it have
	bool update(const wxString& search)
	{
		std::map<int, std::vector<const Task*>> all;
		m_core->tasks().for_each_task_sorted([&](const Task& task) { all[task.parentID()._val].push_back(&task); });

		// "finish:" also includes the finished tasks
		wxString text = search;
		const bool includeFinished = text.StartsWith("finish:", &text);
		text = text.Trim(false).Lower();

		const auto day = today();
		const auto range = range_for_date(static_cast<unsigned>(day.month()), static_cast<unsigned>(day.day()), static_cast<int>(day.year()));
		const auto now = m_core->now();

		std::map<int, std::vector<int>> children;
		std::map<int, int> parents;
		m_today.clear();
		m_activeParents.clear();

		if (const Task* active = m_core->tasks().active_task())
		{
			for (const Task* parent = find_task(*m_core, active->parentID()); parent; parent = find_task(*m_core, parent->parentID()))
			{
				m_activeParents.insert(parent->taskID()._val);
			}
		}

		// returns if the task is visible, a task is always visible when any of its children are
		const auto add = [&](const auto& self, int parentID) -> std::pair<bool, std::chrono::milliseconds>
			{
				bool anyVisible = false;
				std::chrono::milliseconds time(0);

				auto& tasks = all[parentID];
				std::stable_sort(tasks.begin(), tasks.end(), [](const Task* a, const Task* b) { return a->indexInParent < b->indexInParent; });

				for (const Task* task : tasks)
				{
					const int id = task->taskID()._val;
					const auto [childVisible, childTime] = self(self, id);
					const bool matches = (includeFinished || task->state != TaskState::FINISHED) && (text.empty() || to_wx(task->m_name).Lower().Contains(text));

					const auto taskTime = childTime + time_in_range(*task, range, now);
					m_today[id] = taskTime;
					time += taskTime;

					if (matches || childVisible)
					{
						const int parent = parentID == m_root._val ? 0 : parentID;
						children[parent].push_back(id);
						parents[id] = parent;
						anyVisible = true;
					}
				}
				return { anyVisible, time };
			};
		add(add, m_root._val);

		const bool changed = children != m_children;

		m_children = std::move(children);
		m_parents = std::move(parents);

		return changed;
	}

	void update_items()
	{
		wxDataViewItemArray items;
		for (auto&& [id, parent] : m_parents)
		{
			items.Add(item(id));
		}
		ItemsChanged(items);
	}

	const std::vector<int>& children(int id) const
	{
		static const std::vector<int> none;
		auto result = m_children.find(id);
		return result != m_children.end() ? result->second : none;
	}

	int parent(int id) const { return m_parents.at(id); }

	void GetValue(wxVariant& variant, const wxDataViewItem& item, unsigned int column) const override
	{
		const Task* task = this->task(item);

		if (!task)
		{
			return;
		}

		if (column == NAME)
		{
			variant << wxDataViewIconText(to_wx(task->m_name), m_activeParents.contains(task->taskID()._val) ? icons::get(icons::svg::state_active_child) : icons::for_state(task->state));
		}
		else
		{
			auto time = m_today.find(task->taskID()._val);
			variant = time != m_today.end() && time->second.count() != 0 ? to_wx(format_duration(time->second)) : wxString();
		}
	}

	bool GetAttr(const wxDataViewItem& item, unsigned int, wxDataViewItemAttr& attr) const override
	{
		const Task* task = this->task(item);

		if (task && task->state == TaskState::ACTIVE)
		{
			attr.SetBold(true);
			return true;
		}
		return false;
	}

	bool SetValue(const wxVariant&, const wxDataViewItem&, unsigned int) override { return false; }

	wxDataViewItem GetParent(const wxDataViewItem& child) const override
	{
		auto result = m_parents.find(id(child));
		return result != m_parents.end() ? item(result->second) : wxDataViewItem();
	}

	bool IsContainer(const wxDataViewItem& parent) const override { return !parent.IsOk() || !children(id(parent)).empty(); }
	bool HasContainerColumns(const wxDataViewItem&) const override { return true; }

	unsigned int GetChildren(const wxDataViewItem& parent, wxDataViewItemArray& result) const override
	{
		for (int child : children(id(parent)))
		{
			result.Add(item(child));
		}
		return result.size();
	}

private:
	Core* m_core;
	TaskID m_root;
	// only contains the tasks that are displayed
	std::map<int, std::vector<int>> m_children;
	std::map<int, int> m_parents;
	std::map<int, std::chrono::milliseconds> m_today;
	std::set<int> m_activeParents;
};

TaskTree::TaskTree(wxWindow* parent, Core& core, bool read_only, TaskID root)
	: wxPanel(parent),
	m_core(&core),
	m_model(new TaskTreeModel(core, root))
{
	m_search = new wxSearchCtrl(this, wxID_ANY);
	m_search->SetDescriptiveText("Search");
	m_search->ShowCancelButton(true);

	m_view = new wxDataViewCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxDV_SINGLE | wxBORDER_NONE);
	m_view->AssociateModel(m_model.get());

	m_view->AppendIconTextColumn("Task", TaskTreeModel::NAME, wxDATAVIEW_CELL_INERT, FromDIP(420));
	m_view->AppendTextColumn("Today", TaskTreeModel::TODAY, wxDATAVIEW_CELL_INERT, FromDIP(80), wxALIGN_RIGHT);
	fill_first_column(m_view, FromDIP(80));

	auto* sizer = new wxBoxSizer(wxVERTICAL);
	sizer->Add(m_search, wxSizerFlags().Expand().Border(wxALL, 4));
	sizer->Add(m_view, wxSizerFlags(1).Expand());
	SetSizer(sizer);

	m_search->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { refresh(); });
	m_search->Bind(wxEVT_SEARCH_CANCEL, [this](wxCommandEvent&) { m_search->Clear(); });

	m_view->Bind(wxEVT_DATAVIEW_ITEM_COLLAPSED, [this](wxDataViewEvent& event) { if (!m_refreshing) m_collapsed.insert(TaskTreeModel::id(event.GetItem())); });
	m_view->Bind(wxEVT_DATAVIEW_ITEM_EXPANDED, [this](wxDataViewEvent& event) { if (!m_refreshing) m_collapsed.erase(TaskTreeModel::id(event.GetItem())); });
	m_view->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED, [this](wxDataViewEvent&) { if (on_select && !m_refreshing) on_select(); });
	m_view->Bind(wxEVT_DATAVIEW_ITEM_ACTIVATED, [this](wxDataViewEvent& event)
		{
			Task* task = m_model->task(event.GetItem());

			if (task && on_activate)
			{
				on_activate(*task);
			}
		});
	m_view->Bind(wxEVT_DATAVIEW_ITEM_CONTEXT_MENU, [this](wxDataViewEvent& event)
		{
			if (on_context_menu)
			{
				on_context_menu(m_model->task(event.GetItem()));
			}
		});

	if (!read_only)
	{
		bind_drag_and_drop();
	}

	refresh();
}

void TaskTree::bind_drag_and_drop()
{
	m_view->EnableDragSource(wxDF_UNICODETEXT);
	m_view->EnableDropTarget(wxDF_UNICODETEXT);

	m_view->Bind(wxEVT_DATAVIEW_ITEM_BEGIN_DRAG, [this](wxDataViewEvent& event)
		{
			const Task* task = m_model->task(event.GetItem());

			if (!task || task->locked || task->serverControlled)
			{
				event.Veto();
				return;
			}
			event.SetDataObject(new wxTextDataObject(wxString::Format("task:%d", task->taskID()._val)));
			event.SetDragFlags(wxDrag_AllowMove);
		});

	m_view->Bind(wxEVT_DATAVIEW_ITEM_DROP_POSSIBLE, [](wxDataViewEvent& event) { event.SetDropEffect(wxDragMove); });

	m_view->Bind(wxEVT_DATAVIEW_ITEM_DROP, [this](wxDataViewEvent& event)
		{
			wxTextDataObject data;
			data.SetData(wxDF_UNICODETEXT, event.GetDataSize(), event.GetDataBuffer());

			wxString text;
			long id = 0;
			const Task* task = data.GetText().StartsWith("task:", &text) && text.ToLong(&id) ? m_core->tasks().find_task(TaskID(static_cast<int>(id))) : nullptr;

			if (!task)
			{
				event.Veto();
				return;
			}

			const int parentID = TaskTreeModel::id(event.GetItem());

			auto update = update_message(*m_core, *task);
			update.parentID = m_model->parent_task(event.GetItem());
			update.indexInParent = std::numeric_limits<std::int32_t>::max(); // last, the core corrects the index

			// dropped between two tasks, it goes before the second one
			const auto& siblings = m_model->children(parentID);
			const int index = event.GetProposedDropIndex();

			if (index != wxNOT_FOUND && index < static_cast<int>(siblings.size()))
			{
				update.indexInParent = m_core->tasks().find_task(TaskID(siblings[index]))->indexInParent;
			}

			// let the drag finish before changing the tree
			CallAfter([this, update]() { show_error(this, m_core->request(update)); });
		});
}

void TaskTree::refresh()
{
	if (!m_model->update(m_search->GetValue()))
	{
		m_model->update_items();
		return;
	}

	// everything is cleared when the tree changes, put the selection back after
	const int selected = TaskTreeModel::id(m_view->GetSelection());

	m_refreshing = true;
	m_view->Freeze();

	m_model->Cleared();
	expand(wxDataViewItem());

	if (selected != 0 && m_model->contains(selected))
	{
		const auto item = TaskTreeModel::item(selected);
		m_view->Select(item);
		m_view->EnsureVisible(item);
	}

	m_view->Thaw();
	m_refreshing = false;

	if (on_select)
	{
		on_select();
	}
}

void TaskTree::expand(const wxDataViewItem& parent)
{
	for (int child : m_model->children(TaskTreeModel::id(parent)))
	{
		const auto item = TaskTreeModel::item(child);

		// always display the results of a search
		if (m_model->IsContainer(item) && (!m_collapsed.contains(child) || !m_search->IsEmpty()))
		{
			m_view->Expand(item);
			expand(item);
		}
	}
}

Task* TaskTree::selected() const
{
	return m_model->task(m_view->GetSelection());
}

void TaskTree::select(TaskID id)
{
	if (!m_model->contains(id._val))
	{
		return;
	}

	const auto item = TaskTreeModel::item(id._val);
	m_view->Select(item);
	m_view->EnsureVisible(item);

	if (on_select)
	{
		on_select();
	}
}

TaskID TaskTree::root() const
{
	return m_model->root();
}

wxString TaskTree::collapsed() const
{
	wxString ids;
	for (int id : m_collapsed)
	{
		ids << id << ' ';
	}
	return ids;
}

void TaskTree::set_collapsed(const wxString& ids)
{
	for (const wxString& text : wxSplit(ids, ' '))
	{
		long id;
		if (text.ToLong(&id))
		{
			m_collapsed.insert(static_cast<int>(id));
			m_view->Collapse(TaskTreeModel::item(static_cast<int>(id)));
		}
	}
}

void TaskTree::focus_search()
{
	m_search->SetFocus();
}
