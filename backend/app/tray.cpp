#include "tray.hpp"
#include "main_frame.hpp"
#include "tray_popup.hpp"
#include "ui_util.hpp"

#include <wx/menu.h>

#include <algorithm>
#include <utility>

TrayIcon::TrayIcon(MainFrame& frame, TrayPopup& popup) : m_frame(&frame), m_popup(&popup)
{
	// a double click is: down, up, double click, up
	Bind(wxEVT_TASKBAR_LEFT_UP, [this](wxTaskBarIconEvent&)
		{
			if (std::exchange(m_doubleClick, false))
			{
				return;
			}
			if (is_dialog_open())
			{
				m_frame->show();
				return;
			}
			m_popup->toggle();
		});
	Bind(wxEVT_TASKBAR_LEFT_DCLICK, [this](wxTaskBarIconEvent&)
		{
			m_doubleClick = true;
			// this also closes the popup from the first click
			m_frame->show();
		});
}

void TrayIcon::update(bool active, const wxString& tooltip)
{
	if (!IsAvailable() || (m_active == active && m_tooltip == tooltip))
	{
		return;
	}
	m_active = active;
	m_tooltip = tooltip;
	SetIcon(icons::get(active ? icons::svg::app_active : icons::svg::app_small), tooltip);
}

wxMenu* TrayIcon::CreatePopupMenu()
{
	// the menu could change what the dialog is using
	if (is_dialog_open())
	{
		m_frame->show();
		return nullptr;
	}

	auto* menu = new wxMenu;
	Core& core = m_frame->core();

	const auto add = [menu](const wxString& name, auto action)
		{
			const auto* item = menu->Append(wxID_ANY, wxControl::EscapeMnemonics(name));
			menu->Bind(wxEVT_MENU, [action](wxCommandEvent&) { action(); }, item->GetId());
		};

	const Task* active = core.tasks().active_task();

	if (active)
	{
		const bool unspecified = active->taskID() == UNSPECIFIED_TASK;
		add(unspecified ? wxString("Assign Unspecified Task...") : "Stop " + to_wx(active->m_name), [this]() { m_frame->stop_active(); });
	}
	else
	{
		add("Start Unspecified", [this]() { m_frame->start_unspecified(); });
	}

	// tasks that were worked on last
	std::vector<std::pair<std::chrono::milliseconds, const Task*>> recent;

	core.tasks().for_each_task_sorted([&](const Task& task)
		{
			if (task.state == TaskState::PENDING && !task.m_times.empty())
			{
				auto last = std::max_element(task.m_times.begin(), task.m_times.end(), [](const TaskTimes& a, const TaskTimes& b) { return a.start < b.start; });
				recent.emplace_back(last->start, &task);
			}
		});
	std::sort(recent.begin(), recent.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
	recent.resize(std::min<std::size_t>(recent.size(), 8));

	if (!recent.empty())
	{
		menu->AppendSeparator();
		for (auto&& [start, task] : recent)
		{
			add("Start " + to_wx(task->m_name), [this, id = task->taskID()]() { m_frame->change_state(PacketType::START_TASK, id); });
		}
	}

	menu->AppendSeparator();
	add("Open", [this]() { m_frame->show(); });
	add("Exit", [this]() { m_frame->exit(); });

	return menu;
}
