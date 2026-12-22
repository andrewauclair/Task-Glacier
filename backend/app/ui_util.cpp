#include "ui_util.hpp"

#include <wx/dialog.h>
#include <wx/msgdlg.h>
#include <wx/settings.h>

#include <algorithm>

wxString error_message(const std::exception& error)
{
	const wxString text = wxString::FromUTF8(error.what());
	return text.empty() ? wxString(error.what(), wxConvLocal) : text;
}

bool is_dialog_open()
{
	for (wxWindow* window : wxTopLevelWindows)
	{
		// message boxes aren't in the list, but they disable everything that is
		const auto* dialog = dynamic_cast<wxDialog*>(window);

		if (dialog ? dialog->IsModal() : !window->IsEnabled())
		{
			return true;
		}
	}
	return false;
}

bool show_error(wxWindow* parent, const std::optional<std::string>& error)
{
	if (error)
	{
		wxMessageBox(to_wx(*error), "Task Glacier", wxOK | wxICON_ERROR, parent);
	}
	return !error.has_value();
}

Task* find_task(Core& core, TaskID id)
{
	return id != NO_PARENT ? core.tasks().find_task(id) : nullptr;
}

UpdateTaskMessage update_message(Core& core, const Task& task)
{
	UpdateTaskMessage message(core.next_id(), task.taskID(), task.parentID(), task.m_name);
	message.state = task.state;
	message.indexInParent = task.indexInParent;
	message.serverControlled = task.serverControlled;
	message.locked = task.locked;
	message.labels = task.labels;
	message.timeEntry = task.timeEntry;
	return message;
}

TimeCode effective_code(Core& core, const Task& task, TimeCategoryID category)
{
	for (const Task* current = &task; current; current = find_task(core, current->parentID()))
	{
		for (const TimeEntry& entry : current->timeEntry)
		{
			if (entry.category.id == category)
			{
				// use the current name
				return core.time_categories().find(category, entry.code.id).second;
			}
		}
	}
	return TimeCode(TimeCodeID(0), "Unknown");
}

wxString task_path(Core& core, const Task& task)
{
	wxString path = to_wx(task.m_name);

	for (const Task* parent = find_task(core, task.parentID()); parent; parent = find_task(core, parent->parentID()))
	{
		path = to_wx(parent->m_name) + " / " + path;
	}
	return path;
}

void fill_first_column(wxDataViewCtrl* view, int others)
{
	view->Bind(wxEVT_SIZE, [view, others, width = 0](wxSizeEvent& event) mutable
		{
			event.Skip();

			// only when the width has changed, the user can also change the size of the columns
			if (event.GetSize().x == width)
			{
				return;
			}
			width = event.GetSize().x;

			const int available = width - others - wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, view) - view->FromDIP(4);
			view->GetColumn(0)->SetWidth(std::max(available, view->FromDIP(120)));
		});
}
