#pragma once

#include "core.hpp"

#include <wx/taskbar.h>

class MainFrame;
class TrayPopup;

class TrayIcon : public wxTaskBarIcon
{
public:
	TrayIcon(MainFrame& frame, TrayPopup& popup);

	void update(bool active, const wxString& tooltip);

private:
	wxMenu* CreatePopupMenu() override;

	MainFrame* m_frame;
	TrayPopup* m_popup;
	bool m_doubleClick = false;
	std::optional<bool> m_active;
	wxString m_tooltip;
};
