#include "dialogs.hpp"
#include "report_rows.hpp"
#include "task_tree.hpp"
#include "ui_util.hpp"

#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/choicdlg.h>
#include <wx/choice.h>
#include <wx/dataview.h>
#include <wx/datectrl.h>
#include <wx/dialog.h>
#include <wx/listbox.h>
#include <wx/msgdlg.h>
#include <wx/notebook.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/textdlg.h>
#include <wx/timectrl.h>
#include <wx/tokenzr.h>

#include <algorithm>
#include <map>

namespace
{
	constexpr int DIALOG_STYLE = wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER;

	wxString format_time(std::chrono::milliseconds time)
	{
		return to_wx(time).Format("%m/%d/%Y %I:%M:%S %p");
	}

	// Selects a time code for a category. The first choice is always "no code", with a name that depends on what that means
	class CodeChoice : public wxChoice
	{
	public:
		CodeChoice(wxWindow* parent, const TimeCategory& category, const wxString& none, TimeCodeID selected)
			: wxChoice(parent, wxID_ANY)
		{
			add(none, TimeCodeID(0));
			SetSelection(0);

			for (const TimeCode& code : category.codes)
			{
				// archived codes can't be selected, but it might already be using one
				if (code.archived && code.id != selected)
				{
					continue;
				}
				add(to_wx(code.name), code.id);

				if (code.id == selected)
				{
					SetSelection(static_cast<int>(m_codes.size()) - 1);
				}
			}
		}

		TimeCodeID code() const { return m_codes.at(GetSelection()); }

	private:
		void add(const wxString& name, TimeCodeID code)
		{
			Append(name);
			m_codes.push_back(code);
		}

		std::vector<TimeCodeID> m_codes;
	};

	struct CategoryCode
	{
		TimeCategoryID category;
		CodeChoice* choice;
	};

	class DateTimePicker : public wxPanel
	{
	public:
		DateTimePicker(wxWindow* parent, std::chrono::milliseconds time)
			: wxPanel(parent),
			m_original(time)
		{
			m_date = new wxDatePickerCtrl(this, wxID_ANY, to_wx(time), wxDefaultPosition, wxDefaultSize, wxDP_DROPDOWN | wxDP_SHOWCENTURY);
			m_time = new wxTimePickerCtrl(this, wxID_ANY, to_wx(time));

			auto* sizer = new wxBoxSizer(wxHORIZONTAL);
			sizer->Add(m_date, wxSizerFlags().Border(wxRIGHT, 4));
			sizer->Add(m_time);
			SetSizer(sizer);
		}

		std::chrono::milliseconds value() const
		{
			int hour, minute, second;
			m_time->GetTime(&hour, &minute, &second);

			const wxDateTime date = m_date->GetValue();

			// the picker doesn't have milliseconds, don't lose them if nothing changed
			const auto time = from_wx(wxDateTime(date.GetDay(), date.GetMonth(), date.GetYear(), hour, minute, second));
			return std::chrono::floor<std::chrono::seconds>(m_original) == time ? m_original : time;
		}

	private:
		std::chrono::milliseconds m_original;
		wxDatePickerCtrl* m_date;
		wxTimePickerCtrl* m_time;
	};

	// Add a session, or edit the one with the given index. The dialog doesn't close until the core accepts the session.
	class SessionDialog : public wxDialog
	{
	public:
		SessionDialog(wxWindow* parent, Core& core, const Task& task, std::optional<int> index)
			: wxDialog(parent, wxID_ANY, index ? "Edit Session" : "Add Session"),
			m_core(&core),
			m_task(task.taskID()),
			m_index(index)
		{
			const auto hour_start = std::chrono::floor<std::chrono::hours>(core.now());

			const TaskTimes session = index ? task.m_times.at(*index) : TaskTimes{ hour_start - std::chrono::hours(1), hour_start, {} };

			auto* grid = new wxFlexGridSizer(2, FromDIP(wxSize(12, 8)));

			grid->Add(new wxStaticText(this, wxID_ANY, "Start"), wxSizerFlags().CenterVertical());
			m_start = new DateTimePicker(this, session.start);
			grid->Add(m_start);

			grid->Add(new wxStaticText(this, wxID_ANY, "Stop"), wxSizerFlags().CenterVertical());
			if (session.stop)
			{
				m_stop = new DateTimePicker(this, *session.stop);
				grid->Add(m_stop);
			}
			else
			{
				grid->Add(new wxStaticText(this, wxID_ANY, "Active now"));
			}

			for (const TimeCategory& category : core.time_categories().categories)
			{
				TimeCodeID selected = effective_code(core, task, category.id).id;

				if (index)
				{
					auto entry = std::find_if(session.timeEntry.begin(), session.timeEntry.end(), [&](const TimeEntry& e) { return e.category.id == category.id; });
					selected = entry != session.timeEntry.end() ? entry->code.id : TimeCodeID(0);
				}

				grid->Add(new wxStaticText(this, wxID_ANY, to_wx(category.name)), wxSizerFlags().CenterVertical());
				auto* choice = new CodeChoice(this, category, "Unknown", selected);
				grid->Add(choice, wxSizerFlags().Expand());
				m_codes.push_back({ category.id, choice });
			}

			auto* sizer = new wxBoxSizer(wxVERTICAL);
			sizer->Add(grid, wxSizerFlags(1).Expand().Border(wxALL, 12));
			sizer->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), wxSizerFlags().Expand().Border(wxALL, 12));
			SetSizerAndFit(sizer);
			CentreOnParent();

			Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
				{
					if (save())
					{
						EndModal(wxID_OK);
					}
				}, wxID_OK);
		}

	private:
		bool save()
		{
			UpdateTaskTimesMessage message(m_index ? PacketType::EDIT_TASK_SESSION : PacketType::ADD_TASK_SESSION, m_core->next_id(), m_task,
				m_start->value(), m_stop ? std::optional(m_stop->value()) : std::nullopt);
			message.sessionIndex = m_index.value_or(0);

			for (const CategoryCode& code : m_codes)
			{
				const auto entry = m_core->time_categories().find(code.category, code.choice->code());
				message.timeEntry.push_back(TimeEntry{ entry.first, entry.second });
			}
			return show_error(this, m_core->request(message));
		}

		Core* m_core;
		TaskID m_task;
		std::optional<int> m_index;
		DateTimePicker* m_start;
		DateTimePicker* m_stop = nullptr; // null for the active session
		std::vector<CategoryCode> m_codes;
	};

	// Sessions are saved right away. There's nothing to apply, so what's displayed is always what the core has
	class SessionsPage : public wxPanel
	{
	public:
		SessionsPage(wxWindow* parent, Core& core, TaskID task)
			: wxPanel(parent),
			m_core(&core),
			m_task(task)
		{
			m_list = new wxDataViewListCtrl(this, wxID_ANY);
			m_list->AppendTextColumn("Start", wxDATAVIEW_CELL_INERT, FromDIP(170));
			m_list->AppendTextColumn("Stop", wxDATAVIEW_CELL_INERT, FromDIP(170));
			m_list->AppendTextColumn("Time", wxDATAVIEW_CELL_INERT, FromDIP(70), wxALIGN_RIGHT);
			for (const TimeCategory& category : core.time_categories().categories)
			{
				m_list->AppendTextColumn(to_wx(category.name), wxDATAVIEW_CELL_INERT, FromDIP(110));
			}

			auto* add = new wxButton(this, wxID_ADD);
			m_edit = new wxButton(this, wxID_EDIT);
			m_remove = new wxButton(this, wxID_REMOVE);

			auto* buttons = new wxBoxSizer(wxHORIZONTAL);
			buttons->Add(add);
			buttons->Add(m_edit, wxSizerFlags().Border(wxLEFT, 4));
			buttons->Add(m_remove, wxSizerFlags().Border(wxLEFT, 4));
			buttons->Add(new wxStaticText(this, wxID_ANY, "Session changes are saved right away"), wxSizerFlags().CenterVertical().Border(wxLEFT, 12));

			auto* sizer = new wxBoxSizer(wxVERTICAL);
			sizer->Add(m_list, wxSizerFlags(1).Expand().Border(wxALL, 8));
			sizer->Add(buttons, wxSizerFlags().Border(wxLEFT | wxRIGHT | wxBOTTOM, 8));
			SetSizer(sizer);

			add->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { edit(std::nullopt); });
			m_edit->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { edit(selected()); });
			m_remove->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { remove(); });
			m_list->Bind(wxEVT_DATAVIEW_ITEM_ACTIVATED, [this](wxDataViewEvent&) { edit(selected()); });
			m_list->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED, [this](wxDataViewEvent&) { update_buttons(); });

			refresh();
		}

		void refresh()
		{
			const Task* task = m_core->tasks().find_task(m_task);

			m_list->DeleteAllItems();
			m_indexes.clear();

			// newest first
			for (int i = static_cast<int>(task->m_times.size()) - 1; i >= 0; i--)
			{
				const TaskTimes& session = task->m_times[i];

				wxVector<wxVariant> row;
				row.push_back(format_time(session.start));
				row.push_back(session.stop ? format_time(*session.stop) : wxString("Active"));
				row.push_back(to_wx(format_duration(session.stop.value_or(m_core->now()) - session.start)));

				for (const TimeCategory& category : m_core->time_categories().categories)
				{
					auto entry = std::find_if(session.timeEntry.begin(), session.timeEntry.end(), [&](const TimeEntry& e) { return e.category.id == category.id; });
					const auto code = entry != session.timeEntry.end() ? entry->code.id : TimeCodeID(0);
					row.push_back(to_wx(m_core->time_categories().find(category.id, code).second.name));
				}
				m_list->AppendItem(row);
				m_indexes.push_back(i);
			}
			update_buttons();
		}

	private:
		std::optional<int> selected() const
		{
			const int row = m_list->GetSelectedRow();
			return row != wxNOT_FOUND ? std::optional(m_indexes.at(row)) : std::nullopt;
		}

		void update_buttons()
		{
			m_edit->Enable(selected().has_value());
			m_remove->Enable(selected().has_value());
		}

		void edit(std::optional<int> index)
		{
			SessionDialog(this, *m_core, *m_core->tasks().find_task(m_task), index).ShowModal();
			refresh();
		}

		void remove()
		{
			const auto index = selected();

			if (!index)
			{
				return;
			}

			const TaskTimes session = m_core->tasks().find_task(m_task)->m_times.at(*index);

			if (wxMessageBox("Remove the session from " + format_time(session.start) + "?", "Remove Session", wxYES_NO | wxICON_QUESTION, this) != wxYES)
			{
				return;
			}

			UpdateTaskTimesMessage message(PacketType::REMOVE_TASK_SESSION, m_core->next_id(), m_task, session.start, session.stop);
			message.sessionIndex = *index;
			show_error(this, m_core->request(message));
			refresh();
		}

		Core* m_core;
		TaskID m_task;
		wxDataViewListCtrl* m_list;
		std::vector<int> m_indexes; // index of the session for each row
		wxButton* m_edit;
		wxButton* m_remove;
	};

	class TaskDialog : public wxDialog
	{
	public:
		TaskDialog(wxWindow* parent, Core& core, const Task& task)
			: wxDialog(parent, wxID_ANY, to_wx(task.m_name), wxDefaultPosition, wxDefaultSize, DIALOG_STYLE),
			m_core(&core),
			m_task(task.taskID()),
			m_parentID(task.parentID())
		{
			auto* notebook = new wxNotebook(this, wxID_ANY);
			notebook->AddPage(create_general(notebook, task), "General");
			notebook->AddPage(new SessionsPage(notebook, core, task.taskID()), "Sessions");

			auto* sizer = new wxBoxSizer(wxVERTICAL);
			sizer->Add(notebook, wxSizerFlags(1).Expand().Border(wxALL, 8));
			sizer->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), wxSizerFlags().Expand().Border(wxALL, 8));
			SetSizer(sizer);
			SetSize(FromDIP(wxSize(640, 460)));
			CentreOnParent();

			Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
				{
					if (save())
					{
						EndModal(wxID_OK);
					}
				}, wxID_OK);
		}

	private:
		wxPanel* create_general(wxWindow* parent, const Task& task)
		{
			auto* panel = new wxPanel(parent);
			const bool editable = !task.serverControlled;

			m_name = new wxTextCtrl(panel, wxID_ANY, to_wx(task.m_name), wxDefaultPosition, FromDIP(wxSize(-1, 60)), wxTE_MULTILINE | wxTE_NO_VSCROLL);
			m_name->Enable(editable);

			m_parentName = new wxStaticText(panel, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_START);
			auto* change = new wxButton(panel, wxID_ANY, "Change...");
			change->Enable(editable && !task.locked);
			auto* parentSizer = new wxBoxSizer(wxHORIZONTAL);
			parentSizer->Add(m_parentName, wxSizerFlags(1).CenterVertical());
			parentSizer->Add(change, wxSizerFlags().Border(wxLEFT, 8));
			update_parent();

			m_locked = new wxCheckBox(panel, wxID_ANY, "Locked");
			m_locked->SetValue(task.locked);
			m_locked->SetToolTip("Locked tasks can't be finished or moved");
			m_locked->Enable(editable);

			m_finished = new wxCheckBox(panel, wxID_ANY, "Finished");
			m_finished->SetValue(task.state == TaskState::FINISHED);
			// tasks are finished from the main window, this is to undo it
			m_finished->Enable(task.state == TaskState::FINISHED);

			auto* checks = new wxBoxSizer(wxHORIZONTAL);
			checks->Add(m_locked);
			checks->Add(m_finished, wxSizerFlags().Border(wxLEFT, 16));

			auto* grid = new wxFlexGridSizer(2, FromDIP(wxSize(12, 10)));
			grid->AddGrowableCol(1);

			const auto add_row = [&](const wxString& label, auto* item)
				{
					grid->Add(new wxStaticText(panel, wxID_ANY, label), wxSizerFlags().CenterVertical());
					grid->Add(item, wxSizerFlags().Expand());
				};

			add_row("Name", m_name);
			add_row("Parent", parentSizer);
			add_row("", checks);

			const Task* parentTask = task.parentID() != NO_PARENT ? m_core->tasks().find_task(task.parentID()) : nullptr;

			for (const TimeCategory& category : m_core->time_categories().categories)
			{
				auto entry = std::find_if(task.timeEntry.begin(), task.timeEntry.end(), [&](const TimeEntry& e) { return e.category.id == category.id; });

				const wxString inherited = parentTask ? "Same as parent (" + to_wx(effective_code(*m_core, *parentTask, category.id).name) + ")" : wxString("Unknown");

				auto* choice = new CodeChoice(panel, category, inherited, entry != task.timeEntry.end() ? entry->code.id : TimeCodeID(0));
				add_row(to_wx(category.name), choice);
				m_codes.push_back({ category.id, choice });
			}

			auto* sizer = new wxBoxSizer(wxVERTICAL);
			sizer->Add(grid, wxSizerFlags(1).Expand().Border(wxALL, 12));
			panel->SetSizer(sizer);

			change->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
				{
					if (const auto picked = pick_task(this, *m_core, "Select Parent", true))
					{
						m_parentID = *picked;
						update_parent();
					}
				});

			return panel;
		}

		void update_parent()
		{
			const Task* parent = m_parentID != NO_PARENT ? m_core->tasks().find_task(m_parentID) : nullptr;
			m_parentName->SetLabel(parent ? task_path(*m_core, *parent) : wxString("None"));
		}

		bool save()
		{
			const Task& task = *m_core->tasks().find_task(m_task);

			std::map<TimeCategoryID, TimeCodeID> previous;
			for (const CategoryCode& code : m_codes)
			{
				previous.emplace(code.category, effective_code(*m_core, task, code.category).id);
			}

			auto update = update_message(*m_core, task);
			update.name = from_wx(m_name->GetValue().Trim().Trim(false));
			update.parentID = m_parentID;
			update.locked = m_locked->GetValue();
			update.timeEntry.clear();

			if (update.name.empty())
			{
				return show_error(this, "The task needs a name.");
			}

			// the task could have been started while the dialog is open, only change the state to reopen it
			if (task.state == TaskState::FINISHED && !m_finished->GetValue())
			{
				update.state = TaskState::PENDING;
			}

			for (const CategoryCode& code : m_codes)
			{
				if (code.choice->code() != TimeCodeID(0))
				{
					const auto entry = m_core->time_categories().find(code.category, code.choice->code());
					update.timeEntry.push_back(TimeEntry{ entry.first, entry.second });
				}
			}

			if (!show_error(this, m_core->request(update)))
			{
				return false;
			}

			for (const CategoryCode& code : m_codes)
			{
				const TimeCode current = effective_code(*m_core, task, code.category);

				if (current.id != previous.at(code.category))
				{
					update_sessions(task, code.category, current);
				}
			}
			return true;
		}

		// ask which of the existing sessions should use the new time code
		void update_sessions(const Task& task, TimeCategoryID category, const TimeCode& newCode)
		{
			wxArrayString names;
			std::vector<int> indexes;

			for (int i = static_cast<int>(task.m_times.size()) - 1; i >= 0; i--)
			{
				const TaskTimes& session = task.m_times[i];
				auto entry = std::find_if(session.timeEntry.begin(), session.timeEntry.end(), [&](const TimeEntry& e) { return e.category.id == category; });
				const auto code = m_core->time_categories().find(category, entry != session.timeEntry.end() ? entry->code.id : TimeCodeID(0)).second;

				if (code.id != newCode.id)
				{
					names.Add(format_time(session.start) + "    " + to_wx(format_duration(session.stop.value_or(m_core->now()) - session.start)) + "    " + to_wx(code.name));
					indexes.push_back(i);
				}
			}

			if (names.empty())
			{
				return;
			}

			const auto name = to_wx(m_core->time_categories().find(category, newCode.id).first.name);

			wxMultiChoiceDialog dialog(this, wxString::Format("New sessions will use %s for %s.\n\nWhich of the existing sessions should be changed to %s?", to_wx(newCode.name), name, to_wx(newCode.name)), "Update Sessions", names);

			if (dialog.ShowModal() != wxID_OK)
			{
				return;
			}

			std::vector<std::unique_ptr<Message>> messages;

			for (int selection : dialog.GetSelections())
			{
				const TaskTimes& session = task.m_times[indexes[selection]];

				auto message = std::make_unique<UpdateTaskTimesMessage>(PacketType::EDIT_TASK_SESSION, m_core->next_id(), m_task, session.start, session.stop);
				message->sessionIndex = indexes[selection];
				message->timeEntry = session.timeEntry;
				std::erase_if(message->timeEntry, [&](const TimeEntry& e) { return e.category.id == category || e.category.id == TimeCategoryID(0); });

				const auto entry = m_core->time_categories().find(category, newCode.id);
				message->timeEntry.push_back(TimeEntry{ entry.first, entry.second });
				messages.push_back(std::move(message));
			}
			if (!messages.empty())
			{
				show_error(this, m_core->request_all(messages));
			}
		}

		Core* m_core;
		TaskID m_task;
		TaskID m_parentID;
		wxTextCtrl* m_name;
		wxStaticText* m_parentName;
		wxCheckBox* m_locked;
		wxCheckBox* m_finished;
		std::vector<CategoryCode> m_codes;
	};

	class PickTaskDialog : public wxDialog
	{
	public:
		PickTaskDialog(wxWindow* parent, Core& core, const wxString& title, bool allow_none)
			: wxDialog(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize, DIALOG_STYLE)
		{
			m_tree = new TaskTree(this, core, true);

			auto* buttons = CreateStdDialogButtonSizer(wxOK | wxCANCEL);
			auto* bottom = new wxBoxSizer(wxHORIZONTAL);

			if (allow_none)
			{
				auto* none = new wxButton(this, wxID_ANY, "No Parent");
				bottom->Add(none, wxSizerFlags().CenterVertical());
				none->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { result = NO_PARENT; EndModal(wxID_OK); });
			}
			bottom->AddStretchSpacer();
			bottom->Add(buttons);

			auto* sizer = new wxBoxSizer(wxVERTICAL);
			sizer->Add(m_tree, wxSizerFlags(1).Expand().Border(wxALL, 8));
			sizer->Add(bottom, wxSizerFlags().Expand().Border(wxALL, 8));
			SetSizer(sizer);
			SetSize(FromDIP(wxSize(560, 440)));
			CentreOnParent();

			auto* ok = FindWindow(wxID_OK);
			ok->Disable();

			m_tree->on_select = [this, ok]() { ok->Enable(m_tree->selected() != nullptr); };
			m_tree->on_activate = [this](Task& task) { result = task.taskID(); EndModal(wxID_OK); };
			m_tree->focus_search();

			Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
				{
					if (const Task* task = m_tree->selected())
					{
						result = task->taskID();
						EndModal(wxID_OK);
					}
				}, wxID_OK);
		}

		std::optional<TaskID> result;

	private:
		TaskTree* m_tree;
	};

	// changes are saved right away
	class TimeCodesDialog : public wxDialog
	{
	public:
		TimeCodesDialog(wxWindow* parent, Core& core)
			: wxDialog(parent, wxID_ANY, "Time Codes", wxDefaultPosition, wxDefaultSize, DIALOG_STYLE),
			m_core(&core)
		{
			m_categories = new wxListBox(this, wxID_ANY);
			m_codes = new wxDataViewListCtrl(this, wxID_ANY);
			m_codes->AppendTextColumn("Code", wxDATAVIEW_CELL_INERT, FromDIP(240));
			m_codes->AppendTextColumn("", wxDATAVIEW_CELL_INERT, FromDIP(80));

			auto* addCategory = new wxButton(this, wxID_ANY, "Add...");
			m_renameCategory = new wxButton(this, wxID_ANY, "Rename...");
			m_addCode = new wxButton(this, wxID_ANY, "Add...");
			m_renameCode = new wxButton(this, wxID_ANY, "Rename...");
			m_archiveCode = new wxButton(this, wxID_ANY, "Archive");

			const auto column = [&](const wxString& title, wxWindow* list, std::initializer_list<wxButton*> buttons)
				{
					auto* row = new wxBoxSizer(wxHORIZONTAL);
					for (wxButton* button : buttons)
					{
						row->Add(button, wxSizerFlags().Border(wxRIGHT, 4));
					}
					auto* sizer = new wxBoxSizer(wxVERTICAL);
					sizer->Add(new wxStaticText(this, wxID_ANY, title), wxSizerFlags().Border(wxBOTTOM, 4));
					sizer->Add(list, wxSizerFlags(1).Expand().Border(wxBOTTOM, 4));
					sizer->Add(row);
					return sizer;
				};

			auto* columns = new wxBoxSizer(wxHORIZONTAL);
			columns->Add(column("Categories", m_categories, { addCategory, m_renameCategory }), wxSizerFlags(2).Expand().Border(wxRIGHT, 12));
			columns->Add(column("Codes", m_codes, { m_addCode, m_renameCode, m_archiveCode }), wxSizerFlags(3).Expand());

			auto* sizer = new wxBoxSizer(wxVERTICAL);
			sizer->Add(columns, wxSizerFlags(1).Expand().Border(wxALL, 12));
			sizer->Add(CreateStdDialogButtonSizer(wxCLOSE), wxSizerFlags().Expand().Border(wxALL, 12));
			SetSizer(sizer);
			SetSize(FromDIP(wxSize(620, 420)));
			SetEscapeId(wxID_CLOSE);
			CentreOnParent();

			m_categories->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) { refresh_codes(); });
			m_codes->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED, [this](wxDataViewEvent&) { update_buttons(); });

			addCategory->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
				{
					if (const auto name = ask_name("New Category", ""))
					{
						save([&](TimeEntryModifyPacket& message) { message.categories.emplace_back(TimeCategoryModType::ADD, TimeCategoryID(0), *name); });
						m_categories->SetSelection(static_cast<int>(m_categories->GetCount()) - 1);
						refresh_codes();
					}
				});
			m_renameCategory->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
				{
					if (const auto name = ask_name("Rename Category", category()->name))
					{
						save([&](TimeEntryModifyPacket& message) { message.categories.emplace_back(TimeCategoryModType::UPDATE, category()->id, *name); });
					}
				});
			m_addCode->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
				{
					if (const auto name = ask_name("New Code", ""))
					{
						save_code(TimeCategoryModType::ADD, TimeCode(TimeCodeID(0), *name));
					}
				});
			m_renameCode->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
				{
					if (const auto name = ask_name("Rename Code", code()->name))
					{
						save_code(TimeCategoryModType::UPDATE, TimeCode(code()->id, *name, code()->archived));
					}
				});
			m_archiveCode->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { save_code(TimeCategoryModType::UPDATE, TimeCode(code()->id, code()->name, !code()->archived)); });

			refresh();

			if (!m_categories->IsEmpty())
			{
				m_categories->SetSelection(0);
			}
			refresh_codes();
		}

	private:
		const TimeCategory* category() const
		{
			const int index = m_categories->GetSelection();
			return index != wxNOT_FOUND ? &m_core->time_categories().categories.at(index) : nullptr;
		}

		const TimeCode* code() const
		{
			const int index = m_codes->GetSelectedRow();
			return category() && index != wxNOT_FOUND ? &category()->codes.at(index) : nullptr;
		}

		std::optional<std::string> ask_name(const wxString& title, const std::string& current)
		{
			wxTextEntryDialog dialog(this, "Name", title, to_wx(current));

			if (dialog.ShowModal() != wxID_OK)
			{
				return std::nullopt;
			}
			const auto name = from_wx(dialog.GetValue().Trim().Trim(false));
			return name.empty() || name == current ? std::nullopt : std::optional(name);
		}

		template<typename Func>
		void save(Func&& change)
		{
			TimeEntryModifyPacket message(m_core->next_id());
			change(message);
			show_error(this, m_core->request(message));
			refresh();
		}

		void save_code(TimeCategoryModType type, const TimeCode& code)
		{
			save([&](TimeEntryModifyPacket& message)
				{
					message.categories.emplace_back(TimeCategoryModType::UPDATE, category()->id, category()->name);
					message.codes.emplace_back(type, 0, code.id, code.name, code.archived);
				});
		}

		void refresh()
		{
			const int selected = m_categories->GetSelection();

			m_categories->Clear();
			for (const TimeCategory& category : m_core->time_categories().categories)
			{
				m_categories->Append(to_wx(category.name));
			}
			if (selected != wxNOT_FOUND)
			{
				m_categories->SetSelection(selected);
			}
			refresh_codes();
		}

		void refresh_codes()
		{
			m_codes->DeleteAllItems();

			if (category())
			{
				for (const TimeCode& code : category()->codes)
				{
					wxVector<wxVariant> row;
					row.push_back(to_wx(code.name));
					row.push_back(wxString(code.archived ? "Archived" : ""));
					m_codes->AppendItem(row);
				}
			}
			update_buttons();
		}

		void update_buttons()
		{
			m_renameCategory->Enable(category());
			m_addCode->Enable(category());
			m_renameCode->Enable(code());
			m_archiveCode->Enable(code());
			m_archiveCode->SetLabel(code() && code()->archived ? "Restore" : "Archive");
		}

		Core* m_core;
		wxListBox* m_categories;
		wxDataViewListCtrl* m_codes;
		wxButton* m_renameCategory;
		wxButton* m_addCode;
		wxButton* m_renameCode;
		wxButton* m_archiveCode;
	};
}

void show_add_tasks(wxWindow* parent, Core& core, TaskID parentID)
{
	const Task* parentTask = parentID != NO_PARENT ? core.tasks().find_task(parentID) : nullptr;

	wxTextEntryDialog dialog(parent, (parentTask ? "Add to " + task_path(core, *parentTask) : wxString("Add tasks")) + "\nOne task per line", "Add Tasks", "", wxOK | wxCANCEL | wxTE_MULTILINE);
	dialog.SetSize(dialog.FromDIP(wxSize(460, 260)));

	// don't lose what was typed if there's an error
	while (dialog.ShowModal() == wxID_OK)
	{
		std::vector<std::unique_ptr<Message>> messages;

		for (wxString name : wxStringTokenize(dialog.GetValue(), "\r\n"))
		{
			name.Trim().Trim(false);

			if (!name.empty())
			{
				messages.push_back(std::make_unique<CreateTaskMessage>(parentID, core.next_id(), from_wx(name)));
			}
		}

		if (messages.empty() || show_error(parent, core.request_all(messages)))
		{
			return;
		}
	}
}

void show_task(wxWindow* parent, Core& core, TaskID id)
{
	if (const Task* task = core.tasks().find_task(id))
	{
		TaskDialog(parent, core, *task).ShowModal();
	}
}

void show_time_codes(wxWindow* parent, Core& core)
{
	TimeCodesDialog(parent, core).ShowModal();
}

std::optional<TaskID> pick_task(wxWindow* parent, Core& core, const wxString& title, bool allow_none)
{
	PickTaskDialog dialog(parent, core, title, allow_none);
	return dialog.ShowModal() == wxID_OK ? dialog.result : std::nullopt;
}
