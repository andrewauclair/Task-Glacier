#pragma once

#include "core.hpp"
#include "refreshable.hpp"

#include <wx/dataview.h>
#include <wx/panel.h>

#include <chrono>
#include <set>

class ReportModel;
class wxStaticText;

// Daily or weekly report, with buttons to go to other days
class ReportView : public wxPanel, public Refreshable
{
public:
	enum class Type
	{
		DAILY,
		WEEKLY
	};

	ReportView(wxWindow* parent, Core& core, Type type);

	void refresh() override;

private:
	std::chrono::local_days current_date() const;
	void move(int direction);

	Core* m_core;
	Type m_type;
	wxStaticText* m_title;
	wxDataViewCtrl* m_view;
	wxObjectDataPtr<ReportModel> m_model;

	// number of days or weeks from the current one. today is always today, even after midnight
	int m_offset = 0;

	std::set<std::string> m_expanded;
	bool m_refreshing = false;
};
