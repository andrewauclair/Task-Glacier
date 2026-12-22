#pragma once

#include "core.hpp"

#include <wx/frame.h>

class ActivityList;
class MainFrame;
class wxBitmapToggleButton;
class wxButton;
class wxSearchCtrl;
class wxStaticText;

// Small window above the system tray with the recent activity, search, and the report for today.
// It goes away when anything else is clicked.
class TrayPopup : public wxFrame
{
public:
	explicit TrayPopup(MainFrame& frame);

	// for a click on the tray icon
	void toggle();

	// the main window owns this. it isn't the parent, because then this would be hidden while it's minimized
	bool ShouldPreventAppExit() const override { return false; }

	void refresh();

	// called every second
	void update_time();

private:
	void open();
	void close();
	void start_selected();

	void add_activity();
	void add_search(const wxString& text);
	void add_report();

	MainFrame* m_frame;
	Core* m_core;

	wxSearchCtrl* m_search;
	wxBitmapToggleButton* m_report;
	wxStaticText* m_active;
	wxStaticText* m_time;
	wxButton* m_stop;
	wxStaticText* m_title;
	ActivityList* m_list;

	wxLongLong m_closed = 0;
};
