#include "tray_popup.hpp"
#include "main_frame.hpp"
#include "report_rows.hpp"
#include "ui_util.hpp"

#include <wx/bmpbuttn.h>
#include <wx/button.h>
#include <wx/dcclient.h>
#include <wx/display.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/srchctrl.h>
#include <wx/statline.h>
#include <wx/stattext.h>
#include <wx/tglbtn.h>
#include <wx/vlbox.h>

#include <algorithm>

namespace
{
	constexpr int MAX_AGE_DAYS = 14;

	std::chrono::local_days local_day(std::chrono::milliseconds time)
	{
		return std::chrono::floor<std::chrono::days>(std::chrono::current_zone()->to_local(std::chrono::sys_time<std::chrono::milliseconds>(time)));
	}

	wxString format_clock_time(std::chrono::milliseconds time)
	{
		return to_wx(time).Format("%I:%M %p");
	}
}

// Two lines of text for each item, with an icon on the left and time on the right
class ActivityList : public wxVListBox
{
public:
	struct Item
	{
		TaskID task = NO_PARENT; // not every item is for a task
		const wxBitmapBundle* icon = nullptr;
		wxString name;
		wxString detail;
		wxString time;
	};

	explicit ActivityList(wxWindow* parent) : wxVListBox(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE)
	{
		SetBackgroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_LISTBOX));
	}

	void set_items(std::vector<Item> items)
	{
		const int selection = GetSelection();

		m_items = std::move(items);

		SetItemCount(m_items.size());
		SetSelection(selection < static_cast<int>(m_items.size()) ? selection : wxNOT_FOUND);
		Refresh();
	}

	const std::vector<Item>& items() const { return m_items; }

private:
	void OnDrawItem(wxDC& dc, const wxRect& rect, std::size_t index) const override
	{
		const Item& item = m_items[index];

		wxRect area = rect;
		area.Deflate(FromDIP(8), FromDIP(5));

		if (item.icon)
		{
			dc.DrawBitmap(item.icon->GetBitmapFor(this), area.x, area.y + FromDIP(1), true);
			area.x += FromDIP(24);
			area.width -= FromDIP(24);
		}

		const bool selected = IsSelected(index);
		dc.SetFont(GetFont());
		dc.SetTextForeground(wxSystemSettings::GetColour(selected ? wxSYS_COLOUR_HIGHLIGHTTEXT : wxSYS_COLOUR_LISTBOXTEXT));

		const int timeWidth = dc.GetTextExtent(item.time).x;
		dc.DrawText(item.time, area.GetRight() - timeWidth, area.y);
		dc.DrawText(wxControl::Ellipsize(item.name, dc, wxELLIPSIZE_END, area.width - timeWidth - FromDIP(8)), area.x, area.y);

		if (!selected)
		{
			dc.SetTextForeground(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
		}
		dc.DrawText(wxControl::Ellipsize(item.detail, dc, wxELLIPSIZE_END, area.width), area.x, area.y + dc.GetCharHeight() + FromDIP(2));
	}

	wxCoord OnMeasureItem(std::size_t) const override
	{
		return GetCharHeight() * 2 + FromDIP(12);
	}

	std::vector<Item> m_items;
};

TrayPopup::TrayPopup(MainFrame& frame)
	: wxFrame(nullptr, wxID_ANY, "Task Glacier", wxDefaultPosition, wxDefaultSize, wxFRAME_NO_TASKBAR | wxSTAY_ON_TOP | wxBORDER_SIMPLE),
	m_frame(&frame),
	m_core(&frame.core())
{
	auto* panel = new wxPanel(this);

	m_search = new wxSearchCtrl(panel, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER);
	m_search->SetDescriptiveText("Search");
	m_search->ShowCancelButton(true);

	m_report = new wxBitmapToggleButton(panel, wxID_ANY, icons::get(icons::svg::report));
	auto* unspecified = new wxBitmapButton(panel, wxID_ANY, icons::get(icons::svg::unspecified));
	auto* openMain = new wxBitmapButton(panel, wxID_ANY, icons::get(icons::svg::open));
	m_report->SetToolTip("Daily report");
	unspecified->SetToolTip("Start tracking time now and pick the task later");
	openMain->SetToolTip("Open Task Glacier");

	m_active = new wxStaticText(panel, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_START);
	m_active->SetFont(m_active->GetFont().Bold());
	m_time = new wxStaticText(panel, wxID_ANY, "");
	m_stop = new wxButton(panel, wxID_ANY, "Stop");
	m_title = new wxStaticText(panel, wxID_ANY, "");
	m_list = new ActivityList(panel);
	m_list->SetToolTip("Double click to start a task");

	auto* top = new wxBoxSizer(wxHORIZONTAL);
	top->Add(m_search, wxSizerFlags(1).CenterVertical());
	for (wxWindow* button : std::initializer_list<wxWindow*>{ m_report, unspecified, openMain })
	{
		button->SetMinSize(m_report->GetBestSize());
		top->Add(button, wxSizerFlags().CenterVertical().Border(wxLEFT, 4));
	}

	auto* active = new wxBoxSizer(wxHORIZONTAL);
	active->Add(m_active, wxSizerFlags(1).CenterVertical());
	active->Add(m_time, wxSizerFlags().CenterVertical().Border(wxLEFT | wxRIGHT, 8));
	active->Add(m_stop, wxSizerFlags().CenterVertical());

	auto* sizer = new wxBoxSizer(wxVERTICAL);
	sizer->Add(top, wxSizerFlags().Expand().Border(wxALL, 8));
	sizer->Add(active, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT | wxBOTTOM, 8));
	sizer->Add(new wxStaticLine(panel), wxSizerFlags().Expand());
	sizer->Add(m_title, wxSizerFlags().Expand().Border(wxALL, 8));
	sizer->Add(m_list, wxSizerFlags(1).Expand());
	panel->SetSizer(sizer);

	Bind(wxEVT_ACTIVATE, [this](wxActivateEvent& event)
		{
			if (!event.GetActive())
			{
				close();
			}
			event.Skip();
		});
	Bind(wxEVT_CLOSE_WINDOW, [this](wxCloseEvent& event)
		{
			// Alt+F4. the main window deletes this
			if (event.CanVeto())
			{
				event.Veto();
				close();
				return;
			}
			event.Skip();
		});
	Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent& event)
		{
			const int count = static_cast<int>(m_list->GetItemCount());
			const int selection = m_list->GetSelection();

			switch (event.GetKeyCode())
			{
			case WXK_ESCAPE:
				close();
				break;
			case WXK_DOWN:
			case WXK_UP:
				// without having to leave the search field
				if (count > 0)
				{
					m_list->SetSelection(std::clamp(selection + (event.GetKeyCode() == WXK_DOWN ? 1 : -1), 0, count - 1));
				}
				break;
			case WXK_RETURN:
			case WXK_NUMPAD_ENTER:
				if (m_search->HasFocus() || m_list->HasFocus() || m_search->IsDescendant(FindFocus()))
				{
					start_selected();
					break;
				}
				event.Skip();
				break;
			default:
				event.Skip();
			}
		});

	m_search->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { refresh(); });
	m_search->Bind(wxEVT_SEARCH_CANCEL, [this](wxCommandEvent&) { m_search->Clear(); });
	m_report->Bind(wxEVT_TOGGLEBUTTON, [this](wxCommandEvent&) { refresh(); });
	unspecified->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
		{
			const Task* task = m_core->tasks().active_task();

			if (!task || task->taskID() != UNSPECIFIED_TASK)
			{
				m_frame->start_unspecified();
			}
			close();
		});
	openMain->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
		{
			close();
			m_frame->show();
		});
	m_stop->Bind(wxEVT_BUTTON, [this](wxCommandEvent&)
		{
			// this shows a dialog for an unspecified task
			const Task* task = m_core->tasks().active_task();

			if (task && task->taskID() == UNSPECIFIED_TASK)
			{
				close();
			}
			m_frame->stop_active();
		});
	m_list->Bind(wxEVT_LISTBOX_DCLICK, [this](wxCommandEvent&) { start_selected(); });
}

void TrayPopup::toggle()
{
	// clicking on the tray icon also makes this window inactive, which has already closed it
	if (IsShown() || wxGetLocalTimeMillis() - m_closed < 300)
	{
		close();
		return;
	}
	open();
}

void TrayPopup::open()
{
	// always start with the recent activity
	m_search->ChangeValue("");
	m_report->SetValue(false);
	m_list->SetSelection(wxNOT_FOUND);

	// above the taskbar on the display that was clicked
	const int display = wxDisplay::GetFromPoint(wxGetMousePosition());
	const wxRect area = wxDisplay(display == wxNOT_FOUND ? 0 : display).GetClientArea();
	const int margin = FromDIP(8);

	wxSize size = FromDIP(wxSize(400, 600));
	size.DecTo(area.GetSize() - wxSize(margin * 2, margin * 2));

	SetSize(wxRect(wxPoint(area.GetRight() - size.x - margin, area.GetBottom() - size.y - margin), size));

	Show();
	refresh();
	Raise();
	m_search->SetFocus();
}

void TrayPopup::close()
{
	if (IsShown())
	{
		Hide();
		m_closed = wxGetLocalTimeMillis();
	}
}

void TrayPopup::start_selected()
{
	const auto& items = m_list->items();
	const int selection = m_list->GetSelection();

	// enter after a search starts the first result
	const int index = selection == wxNOT_FOUND && !m_search->IsEmpty() ? 0 : selection;

	if (index < 0 || index >= static_cast<int>(items.size()))
	{
		return;
	}

	const Task* task = find_task(*m_core, items[index].task);

	if (task && task->state == TaskState::PENDING)
	{
		const TaskID id = task->taskID();
		close();
		m_frame->change_state(PacketType::START_TASK, id);
	}
}

void TrayPopup::refresh()
{
	if (!IsShown())
	{
		return;
	}

	const Task* active = m_core->tasks().active_task();
	const bool unspecified = active && active->taskID() == UNSPECIFIED_TASK;

	m_active->SetLabel(!active ? wxString("Not tracking time") : unspecified ? wxString("Unspecified task") : wxControl::EscapeMnemonics(task_path(*m_core, *active)));
	m_active->SetToolTip(active ? task_path(*m_core, *active) : wxString());
	m_stop->SetLabel(unspecified ? "Assign..." : "Stop");
	m_stop->Show(active);

	const wxString search = m_search->GetValue().Strip(wxString::both);

	if (!search.empty())
	{
		add_search(search);
	}
	else if (m_report->GetValue())
	{
		add_report();
	}
	else
	{
		add_activity();
	}
	update_time();
	m_list->GetParent()->Layout();
}

void TrayPopup::update_time()
{
	if (!IsShown())
	{
		return;
	}

	Task* active = m_core->tasks().active_task();
	const auto* session = active ? active->open_session() : nullptr;
	const wxString time = session ? to_wx(format_duration(m_core->now() - session->start)) : wxString();

	if (m_time->GetLabel() != time)
	{
		m_time->SetLabel(time);
		m_time->GetParent()->Layout();
	}
}

void TrayPopup::add_activity()
{
	const auto now = m_core->now();
	const auto today = local_day(now);

	struct Session
	{
		const Task* task;
		const TaskTimes* times;
	};
	std::vector<Session> sessions;

	m_core->tasks().for_each_task_sorted([&](const Task& task)
		{
			for (const TaskTimes& times : task.m_times)
			{
				if (now - times.start < std::chrono::days(MAX_AGE_DAYS))
				{
					sessions.push_back({ &task, &times });
				}
			}
		});
	std::stable_sort(sessions.begin(), sessions.end(), [](const Session& a, const Session& b) { return a.times->start > b.times->start; });

	std::vector<ActivityList::Item> items;

	for (auto&& [task, times] : sessions)
	{
		const auto days = (today - local_day(times->start)).count();

		wxString when;
		if (days <= 0)
		{
			when = format_clock_time(times->start) + (times->stop ? " - " + format_clock_time(*times->stop) : wxString());
		}
		else
		{
			when = days == 1 ? wxString("Yesterday") : wxString::Format("%d days ago", static_cast<int>(days));
		}

		const Task* parent = find_task(*m_core, task->parentID());

		// only the open session is active, not every session that the task had
		const auto state = task->state == TaskState::ACTIVE && times->stop ? TaskState::PENDING : task->state;

		items.push_back({ task->taskID(), &icons::for_state(state), to_wx(task->m_name),
			parent ? when + "  |  " + to_wx(parent->m_name) : when,
			to_wx(format_duration(times->stop.value_or(now) - times->start)) });
	}

	m_title->SetLabel("Recent activity");
	m_list->set_items(std::move(items));
}

void TrayPopup::add_search(const wxString& text)
{
	std::vector<std::pair<std::chrono::milliseconds, const Task*>> found;

	m_core->tasks().for_each_task_sorted([&](const Task& task)
		{
			if (task.state != TaskState::FINISHED && task.taskID() != UNSPECIFIED_TASK && to_wx(task.m_name).Lower().Contains(text.Lower()))
			{
				std::chrono::milliseconds last(0);
				for (const TaskTimes& times : task.m_times)
				{
					last = std::max(last, times.start);
				}
				found.emplace_back(last, &task);
			}
		});

	// the tasks that were worked on last are first
	std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

	std::vector<ActivityList::Item> items;

	for (auto&& [last, task] : found)
	{
		const Task* parent = find_task(*m_core, task->parentID());
		items.push_back({ task->taskID(), &icons::for_state(task->state), to_wx(task->m_name), parent ? task_path(*m_core, *parent) : wxString(), "" });
	}

	m_title->SetLabel(items.empty() ? "No results" : "Search results");
	m_list->set_items(std::move(items));
}

void TrayPopup::add_report()
{
	const auto report = m_core->daily_report(today());

	std::vector<ActivityList::Item> items;
	std::chrono::milliseconds total(0);

	for (const DailyReport& day : report.days)
	{
		total += day.totalTime;
	}

	for (const ReportRow& row : build_report_rows(m_core->tasks(), report))
	{
		if (row.type != ReportRow::Type::TOTAL)
		{
			wxString tasks;
			for (const ReportRow& task : row.children)
			{
				tasks += (tasks.empty() ? "" : ", ") + to_wx(task.name);
			}
			items.push_back({ NO_PARENT, nullptr, to_wx(row.name), tasks, to_wx(format_duration(row.total())) });
		}
	}

	m_title->SetLabel("Today    Total: " + to_wx(format_duration(total)));
	m_list->set_items(std::move(items));
}
