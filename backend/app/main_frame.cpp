#include "main_frame.hpp"
#include "backup_manager.hpp"
#include "bugzilla_manager.hpp"
#include "dialogs.hpp"
#include "report_rows.hpp"
#include "report_view.hpp"
#include "tab_layout.hpp"
#include "task_tree.hpp"
#include "tray.hpp"
#include "tray_popup.hpp"
#include "update_manager.hpp"
#include "ui_util.hpp"

#include <wx/aboutdlg.h>
#include <wx/aui/auibook.h>
#include <wx/button.h>
#include <wx/config.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/panel.h>
#include <wx/persist/toplevel.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>
#include <wx/utils.h>

#include <algorithm>
#include <tuple>

static wxString format_clock(std::chrono::milliseconds time)
{
	const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(time).count();
	return wxString::Format("%d:%02d:%02d", static_cast<int>(seconds / 3600), static_cast<int>(seconds / 60 % 60), static_cast<int>(seconds % 60));
}

MainFrame::MainFrame(Core& core, const std::filesystem::path& database, const std::filesystem::path& exe)
	: wxFrame(nullptr, wxID_ANY, "Task Glacier", wxDefaultPosition, wxDefaultSize),
	m_core(&core),
	m_backup(std::make_unique<BackupManager>(core, database)),
	m_bugzilla(std::make_unique<BugzillaManager>(this, core)),
	m_updates(std::make_unique<UpdateManager>(this, exe, update::current_version(), UpdateManager::Source())),
	m_timer(this)
{
	SetName("main");
	SetIcons(icons::app());
	SetSize(FromDIP(wxSize(900, 720)));

	create_menus();

	CreateStatusBar(2);
	const int widths[] = { -1, FromDIP(260) };
	SetStatusWidths(2, widths);

	m_activePanel = create_active_panel();
	m_warning = new wxInfoBar(this);
	m_updateBar = new wxInfoBar(this);
	m_updateBar->AddButton(wxID_APPLY, "Update and Restart");
	m_updateBar->AddButton(wxID_CLOSE, "Later");
	m_updateBar->Bind(wxEVT_BUTTON, [this](wxCommandEvent& event)
		{
			// the bar goes away after either button
			event.Skip();
			m_updates->prepare();
		}, wxID_APPLY);
	m_tabs = new wxAuiNotebook(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxAUI_NB_TOP | wxAUI_NB_TAB_SPLIT | wxAUI_NB_TAB_MOVE | wxAUI_NB_SCROLL_BUTTONS | wxAUI_NB_CLOSE_ON_ALL_TABS | wxAUI_NB_MIDDLE_CLICK_CLOSE | wxBORDER_NONE);

	auto* sizer = new wxBoxSizer(wxVERTICAL);
	sizer->Add(m_activePanel, wxSizerFlags().Expand());
	sizer->Add(m_warning, wxSizerFlags().Expand());
	sizer->Add(m_updateBar, wxSizerFlags().Expand());
	sizer->Add(m_tabs, wxSizerFlags(1).Expand());
	SetSizer(sizer);

	const wxString layout = wxConfig::Get()->Read("tabs", wxString());

	if (!load_tabs(*m_tabs, layout, [this](const wxString& name) { return create_tab(name); }) || !m_tasks)
	{
		reset_tabs();
	}
	m_tabs->SetPageKind(m_tabs->GetPageIndex(m_tasks), wxAuiTabKind::Locked);
	m_tasks->set_collapsed(wxConfig::Get()->Read("collapsed", wxString()));

	wxPersistentRegisterAndRestore(this, "main");

	m_popup = new TrayPopup(*this);
	m_tray = std::make_unique<TrayIcon>(*this, *m_popup);

	m_backup->on_finished = [this]() { update_backup_status(); };
	m_bugzilla->on_status = [this](const wxString& status) { SetStatusText(status, 0); };

	m_updates->on_status = [this](const wxString& status) { SetStatusText(status, 0); };
	m_updates->on_available = [this](const update::Version& version, const wxString& location) { show_update(to_wx(version.text()), location); };
	m_updates->on_ready = [this](const update::Version& version) { install_update(version.text()); };

	core.on_change = [this]() { schedule_refresh(); };

	Bind(wxEVT_TIMER, [this](wxTimerEvent&)
		{
			update_active();
			m_popup->update_time();

			// time only changes while something is active, but the date can also change
			if (++m_ticks % 60 == 0)
			{
				refresh();
			}
		}, m_timer.GetId());
	m_timer.Start(1000);

	Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& event)
		{
			// the layout is also saved here so that it isn't lost if the application is never closed normally
			save_settings();

			// keep running in the system tray
			if (!m_exiting && event.CanVeto() && m_tray->IsIconInstalled())
			{
				event.Veto();
				Hide();
				return;
			}
			m_tray->RemoveIcon();
			m_core->on_change = nullptr;
			event.Skip();
		});

	refresh();

	SetStatusText(m_backup->status(), 1);
	m_backup->start();
	m_updates->start();
}

MainFrame::~MainFrame()
{
	m_core->on_change = nullptr;
	delete m_popup;
}

void MainFrame::show_update(const wxString& version, const wxString& location)
{
	m_updateBar->ShowMessage("Task Glacier " + version + " is available " + location + ".", wxICON_INFORMATION);
}

void MainFrame::install_update(const std::string& version)
{
	// the dialog could have changes that aren't saved yet
	if (is_dialog_open())
	{
		SetStatusText("Close the open dialog, and then update again", 0);
		m_updates->check(false);
		return;
	}

	try
	{
		m_backup->back_up_before_update(version);
	}
	catch (const std::exception& e)
	{
		wxMessageBox("The update was not installed because the database could not be backed up.\n\n" + error_message(e), "Updates", wxOK | wxICON_ERROR, this);
		return;
	}

	if (m_updates->install_and_restart())
	{
		exit();
	}
}

bool MainFrame::create_tab(const wxString& name)
{
	wxWindow* page = nullptr;
	wxString title;
	const char* icon = icons::svg::report;
	long id = 0;
	wxString text;

	const auto create_list = [this](TaskID root)
		{
			auto* list = new TaskTree(m_tabs, *m_core, false, root);
			list->on_activate = [this](Task& task) { show_task(this, *m_core, task.taskID()); };
			list->on_context_menu = [this, root](Task* task) { show_context_menu(task, root); };
			return list;
		};

	if (name == "tasks" && !m_tasks)
	{
		page = m_tasks = create_list(NO_PARENT);
		title = "Tasks";
		icon = icons::svg::tasks;
	}
	else if (name == "daily" || name == "weekly")
	{
		page = new ReportView(m_tabs, *m_core, name == "daily" ? ReportView::Type::DAILY : ReportView::Type::WEEKLY);
		title = name == "daily" ? "Daily Report" : "Weekly Report";
	}
	else if (name.StartsWith("list-", &text) && text.ToLong(&id))
	{
		const Task* task = find_task(*m_core, TaskID(static_cast<int>(id)));

		if (!task || task->state == TaskState::FINISHED)
		{
			return false;
		}
		page = create_list(task->taskID());
		title = to_wx(task->m_name);
		icon = icons::svg::tasks;
	}
	else
	{
		return false;
	}

	page->SetName(name);
	return m_tabs->AddPage(page, title, false, icons::get(icon));
}

void MainFrame::open_tab(const wxString& name)
{
	for (std::size_t i = 0; i < m_tabs->GetPageCount(); i++)
	{
		if (m_tabs->GetPage(i)->GetName() == name)
		{
			m_tabs->SetSelection(i);
			return;
		}
	}
	if (create_tab(name))
	{
		m_tabs->SetSelection(m_tabs->GetPageCount() - 1);
	}
}

void MainFrame::reset_tabs()
{
	m_tabs->Freeze();
	m_tabs->DeleteAllPages();
	m_tasks = nullptr;

	// the tasks with the reports below them. the size is only for the center, the reports get the rest
	const int height = GetClientSize().y * 2 / 5;
	load_tabs(*m_tabs, wxString::Format("tasks daily weekly | %d 0 0 0 0 0 0 : 0 | %d 0 0 0 100000 %d 1 : 1 2", wxAUI_DOCK_CENTER, wxAUI_DOCK_BOTTOM, height), [this](const wxString& name) { return create_tab(name); });

	m_tabs->SetPageKind(m_tabs->GetPageIndex(m_tasks), wxAuiTabKind::Locked);
	m_tabs->Thaw();
}

void MainFrame::save_settings()
{
	wxConfig::Get()->Write("tabs", save_tabs(*m_tabs));
	wxConfig::Get()->Write("collapsed", m_tasks->collapsed());
	wxConfig::Get()->Flush();
}

void MainFrame::restore_backup()
{
	const auto backup = pick_backup(this, m_backup->folder());

	if (!backup || !on_restore)
	{
		return;
	}
	if (wxMessageBox("Replace all of the tasks and time with this backup?\n\nThe current database is renamed, not deleted.", "Restore Backup", wxYES_NO | wxNO_DEFAULT | wxICON_WARNING, this) == wxYES)
	{
		save_settings();
		on_restore(*backup);
	}
}

void MainFrame::update_backup_status()
{
	SetStatusText(m_backup->status(), 1);

	const auto problem = m_backup->problem();

	if (!problem)
	{
		m_warned = {};
		m_warning->Dismiss();
	}
	else if (m_warned != today())
	{
		// it can be closed, don't bring it back every hour
		m_warned = today();
		m_warning->ShowMessage(*problem, wxICON_WARNING);
	}
}

wxPanel* MainFrame::create_active_panel()
{
	auto* panel = new wxPanel(this);

	m_activeIcon = new wxStaticBitmap(panel, wxID_ANY, icons::get(icons::svg::state_pending));
	m_activeName = new wxStaticText(panel, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_START);
	m_activeTime = new wxStaticText(panel, wxID_ANY, "0:00:00");
	m_activeName->SetFont(m_activeName->GetFont().Bold().Larger());
	m_activeTime->SetFont(m_activeTime->GetFont().Larger());
	m_stop = new wxButton(panel, wxID_ANY, "Stop");
	m_finish = new wxButton(panel, wxID_ANY, "Finish");
	m_unspecified = new wxButton(panel, wxID_ANY, "Start Unspecified");
	m_stop->SetBitmap(icons::get(icons::svg::stop));
	m_finish->SetBitmap(icons::get(icons::svg::finish));
	m_unspecified->SetBitmap(icons::get(icons::svg::unspecified));
	m_unspecified->SetToolTip("Start tracking time now and pick the task later");

	auto* sizer = new wxBoxSizer(wxHORIZONTAL);
	sizer->Add(m_activeIcon, wxSizerFlags().CenterVertical().Border(wxALL, 8));
	sizer->Add(m_activeName, wxSizerFlags(1).CenterVertical());
	sizer->Add(m_activeTime, wxSizerFlags().CenterVertical().Border(wxLEFT | wxRIGHT, 12));
	sizer->Add(m_stop, wxSizerFlags().CenterVertical().Border(wxTOP | wxBOTTOM, 6));
	sizer->Add(m_finish, wxSizerFlags().CenterVertical().Border(wxLEFT, 4));
	sizer->Add(m_unspecified, wxSizerFlags().CenterVertical().Border(wxLEFT | wxRIGHT, 4));
	panel->SetSizerAndFit(sizer);

	m_stop->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { stop_active(); });
	m_finish->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
		{
			if (const Task* active = m_core->tasks().active_task())
			{
				change_state(PacketType::FINISH_TASK, active->taskID());
			}
		});
	m_unspecified->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { start_unspecified(); });

	return panel;
}

void MainFrame::create_menus()
{
	const auto add = [this](wxMenu* menu, const wxString& name, const char* icon, auto action, int id = wxID_ANY)
		{
			auto* item = new wxMenuItem(menu, id, name);
			if (icon)
			{
				item->SetBitmap(icons::get(icon));
			}
			menu->Append(item);
			Bind(wxEVT_MENU, [action](wxCommandEvent&) { action(); }, item->GetId());
		};

	auto* file = new wxMenu;
	add(file, "&Back Up Now", icons::svg::backup, [this]()
		{
			// display the problem again, even if it was already closed today
			m_warned = {};
			SetStatusText("Backing up...", 1);
			m_backup->run_now();
		});
	add(file, "&Restore Backup...", nullptr, [this]() { restore_backup(); });
	add(file, "Backup &Settings...", nullptr, [this]() { m_warned = {}; m_backup->show_settings(this); SetStatusText(m_backup->status(), 1); });
	file->AppendSeparator();
	add(file, "&Hide", nullptr, [this]() { Close(); });
	add(file, "E&xit", nullptr, [this]() { exit(); }, wxID_EXIT);

	auto* task = new wxMenu;
	add(task, "&Add...\tCtrl+N", icons::svg::add, [this]() { show_add_tasks(this, *m_core, NO_PARENT); });
	add(task, "&Search\tCtrl+F", nullptr, [this]() { open_tab("tasks"); m_tasks->focus_search(); });
	task->AppendSeparator();
	add(task, "&Time Codes...", icons::svg::time_codes, [this]() { show_time_codes(this, *m_core); });

	auto* bugzilla = new wxMenu;
	add(bugzilla, "&Refresh\tF5", icons::svg::refresh, [this]() { m_bugzilla->refresh(); });
	add(bugzilla, "&Configure...", nullptr, [this]() { m_bugzilla->configure(); });

	auto* window = new wxMenu;
	add(window, "&Tasks", icons::svg::tasks, [this]() { open_tab("tasks"); });
	add(window, "&Daily Report", icons::svg::report, [this]() { open_tab("daily"); });
	add(window, "&Weekly Report", icons::svg::report, [this]() { open_tab("weekly"); });
	window->AppendSeparator();
	add(window, "&Reset Layout", nullptr, [this]() { reset_tabs(); });

	auto* help = new wxMenu;
	add(help, "Check for &Updates", icons::svg::refresh, [this]() { m_updates->check(true); });
	add(help, "Update &Settings...", nullptr, [this]() { m_updates->show_settings(this); });
	help->AppendSeparator();
	add(help, "&About", nullptr, [this]()
		{
			wxAboutDialogInfo info;
			info.SetName("Task Glacier");
			info.SetVersion(APP_VERSION);
			info.SetIcon(icons::get(icons::svg::app).GetIcon(FromDIP(wxSize(64, 64))));
			wxAboutBox(info, this);
		}, wxID_ABOUT);

	auto* bar = new wxMenuBar;
	bar->Append(file, "&File");
	bar->Append(task, "&Task");
	bar->Append(bugzilla, "&Bugzilla");
	bar->Append(window, "&Window");
	bar->Append(help, "&Help");
	SetMenuBar(bar);
}

void MainFrame::show_context_menu(Task* task, TaskID root)
{
	wxMenu menu;

	const auto add = [&menu](const wxString& name, const char* icon, bool enabled, auto action)
		{
			auto* item = new wxMenuItem(&menu, wxID_ANY, name);
			if (icon)
			{
				item->SetBitmap(icons::get(icon));
			}
			menu.Append(item);
			item->Enable(enabled);
			menu.Bind(wxEVT_MENU, [action](wxCommandEvent&) { action(); }, item->GetId());
		};

	if (!task)
	{
		add("Add Task...", icons::svg::add, true, [this, root]() { show_add_tasks(this, *m_core, root); });
		PopupMenu(&menu);
		return;
	}

	const TaskID id = task->taskID();
	const Task* active = m_core->tasks().active_task();
	const bool pending = task->state == TaskState::PENDING;

	const auto can_finish = [this](const Task& task)
		{
			for (const Task* child : m_core->tasks().find_tasks_with_parent(task.taskID()))
			{
				if (child->state != TaskState::FINISHED)
				{
					return false;
				}
			}
			return task.taskID() != UNSPECIFIED_TASK && task.state != TaskState::FINISHED && !task.locked && !task.serverControlled;
		};

	add("Start", icons::svg::start, pending, [this, id]() { change_state(PacketType::START_TASK, id); });

	if (active && active != task && can_finish(*active))
	{
		const TaskID activeID = active->taskID();
		add(wxControl::EscapeMnemonics("Start and Finish \"" + to_wx(active->m_name) + "\""), nullptr, pending, [this, id, activeID]()
			{
				change_state(PacketType::FINISH_TASK, activeID);
				change_state(PacketType::START_TASK, id);
			});
	}

	add("Stop", icons::svg::stop, task->state == TaskState::ACTIVE, [this]() { stop_active(); });
	add("Finish", icons::svg::finish, can_finish(*task), [this, id]() { change_state(PacketType::FINISH_TASK, id); });
	menu.AppendSeparator();
	add("Add Sub-Task...", icons::svg::add, task->state != TaskState::FINISHED, [this, id]() { show_add_tasks(this, *m_core, id); });
	add("Move Up", icons::svg::up, !task->locked, [this, task]() { move_task(*task, -1); });
	add("Move Down", icons::svg::down, !task->locked, [this, task]() { move_task(*task, 1); });
	menu.AppendSeparator();
	add("Edit...", icons::svg::edit, true, [this, id]() { show_task(this, *m_core, id); });
	add("Open in New Tab", icons::svg::tab, task->state != TaskState::FINISHED, [this, id]() { open_tab(wxString::Format("list-%d", id._val)); });

	if (const auto bug = m_bugzilla->find_bug(id))
	{
		add(wxString::Format("Open Bug %d", bug->id), icons::svg::bug, true, [url = bug->url]() { wxLaunchDefaultBrowser(url); });
	}

	PopupMenu(&menu);
}

void MainFrame::move_task(const Task& task, int direction)
{
	auto siblings = m_core->tasks().find_tasks_with_parent(task.parentID());
	std::erase_if(siblings, [&](const Task* sibling) { return sibling != &task && sibling->state == TaskState::FINISHED; });
	std::sort(siblings.begin(), siblings.end(), [](const Task* a, const Task* b) { return std::tuple(a->indexInParent, a->taskID()._val) < std::tuple(b->indexInParent, b->taskID()._val); });

	const auto position = std::find(siblings.begin(), siblings.end(), &task) - siblings.begin();
	const auto other = position + direction;

	if (other < 0 || other >= static_cast<std::ptrdiff_t>(siblings.size()))
	{
		return;
	}

	// a task is placed before the task that has the index. to move down, move the task below it up
	const Task& moving = direction < 0 ? task : *siblings[other];
	const Task& before = direction < 0 ? *siblings[other] : task;

	auto update = update_message(*m_core, moving);
	update.indexInParent = before.indexInParent;
	show_error(this, m_core->request(update));
}

void MainFrame::change_state(PacketType type, TaskID id)
{
	// can't start another task until the time on the unspecified task has a task
	const Task* active = m_core->tasks().active_task();

	if (type == PacketType::START_TASK && active && active->taskID() == UNSPECIFIED_TASK)
	{
		stop_active();

		if (m_core->tasks().active_task() && m_core->tasks().active_task()->taskID() == UNSPECIFIED_TASK)
		{
			return;
		}
	}
	show_error(this, m_core->request(TaskMessage(type, m_core->next_id(), id)));
}

void MainFrame::start_unspecified()
{
	show_error(this, m_core->request(TaskMessage(PacketType::START_UNSPECIFIED_TASK, m_core->next_id(), UNSPECIFIED_TASK)));
}

void MainFrame::stop_active()
{
	const Task* active = m_core->tasks().active_task();

	if (!active)
	{
		return;
	}

	if (active->taskID() != UNSPECIFIED_TASK)
	{
		show_error(this, m_core->request(TaskMessage(PacketType::STOP_TASK, m_core->next_id(), active->taskID())));
		return;
	}

	show();

	// the task that gets the time also becomes the active task
	if (const auto task = pick_task(this, *m_core, "What were you working on?", false))
	{
		show_error(this, m_core->request(TaskMessage(PacketType::STOP_UNSPECIFIED_TASK, m_core->next_id(), *task)));
	}
}

void MainFrame::show()
{
	Show();
	Iconize(false);
	Raise();
}

void MainFrame::exit()
{
	m_exiting = true;
	Close();
}

void MainFrame::schedule_refresh()
{
	if (!m_refreshPending)
	{
		m_refreshPending = true;
		CallAfter([this]()
			{
				m_refreshPending = false;
				refresh();
			});
	}
}

void MainFrame::refresh()
{
	for (std::size_t i = 0; i < m_tabs->GetPageCount(); i++)
	{
		wxWindow* page = m_tabs->GetPage(i);

		if (auto* refreshable = dynamic_cast<Refreshable*>(page))
		{
			refreshable->refresh();
		}

		// the task could have been renamed
		const auto* list = dynamic_cast<TaskTree*>(page);
		const Task* root = list ? find_task(*m_core, list->root()) : nullptr;

		if (root && m_tabs->GetPageText(i) != to_wx(root->m_name))
		{
			m_tabs->SetPageText(i, to_wx(root->m_name));
		}
	}
	update_active();
	m_popup->refresh();
}

void MainFrame::update_active()
{
	Task* active = m_core->tasks().active_task();
	const bool unspecified = active && active->taskID() == UNSPECIFIED_TASK;

	const wxString name = !active ? wxString("Not tracking time") : unspecified ? wxString("Unspecified task") : task_path(*m_core, *active);
	const auto* session = active ? active->open_session() : nullptr;
	const wxString time = session ? format_clock(m_core->now() - session->start) : wxString();

	// this is called every second, only touch what has changed
	if (m_activeName->GetLabelText() != name)
	{
		m_activeName->SetLabel(wxControl::EscapeMnemonics(name));
		m_activeName->SetToolTip(name);
		m_activeIcon->SetBitmap(icons::get(active ? icons::svg::state_active : icons::svg::state_pending));
		m_stop->SetLabel(unspecified ? "Assign to Task..." : "Stop");
		m_stop->SetMinSize(wxDefaultSize);
		m_stop->InvalidateBestSize();
		m_stop->Show(active);
		m_finish->Show(active && !unspecified);
		m_unspecified->Show(!active);
		m_activePanel->Layout();
		SetTitle(active ? name + " - Task Glacier" : wxString("Task Glacier"));
	}
	if (m_activeTime->GetLabel() != time)
	{
		m_activeTime->SetLabel(time);
		m_activePanel->Layout();
	}
	m_tray->update(active, name + (session ? "\n" + to_wx(format_duration(m_core->now() - session->start)) : wxString()));
}
