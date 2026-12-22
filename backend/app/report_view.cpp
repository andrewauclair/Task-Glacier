#include "report_view.hpp"
#include "report_rows.hpp"
#include "ui_util.hpp"

#include <wx/bmpbuttn.h>
#include <wx/button.h>
#include <wx/settings.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

class ReportModel : public wxDataViewModel
{
public:
	std::list<ReportRow> rows;

	static ReportRow* row(const wxDataViewItem& item) { return static_cast<ReportRow*>(item.GetID()); }
	static wxDataViewItem item(ReportRow* row) { return wxDataViewItem(row); }

	void GetValue(wxVariant& variant, const wxDataViewItem& item, unsigned int column) const override
	{
		const ReportRow& row = *ReportModel::row(item);

		if (column == 0)
		{
			variant = to_wx(row.name);
			return;
		}

		// only the weekly report has a column for the total
		const auto time = column <= row.days.size() ? row.days[column - 1] : std::optional(row.total());

		variant = time ? to_wx(format_duration(*time)) : wxString();
	}

	bool GetAttr(const wxDataViewItem& item, unsigned int, wxDataViewItemAttr& attr) const override
	{
		if (row(item)->type != ReportRow::Type::TOTAL)
		{
			return false;
		}
		attr.SetBold(true);
		return true;
	}

	bool SetValue(const wxVariant&, const wxDataViewItem&, unsigned int) override { return false; }

	wxDataViewItem GetParent(const wxDataViewItem& item) const override { return ReportModel::item(row(item)->parent); }
	bool IsContainer(const wxDataViewItem& item) const override { return !item.IsOk() || !row(item)->children.empty(); }
	bool HasContainerColumns(const wxDataViewItem&) const override { return true; }

	unsigned int GetChildren(const wxDataViewItem& parent, wxDataViewItemArray& result) const override
	{
		for (const ReportRow& row : parent.IsOk() ? ReportModel::row(parent)->children : rows)
		{
			result.Add(item(const_cast<ReportRow*>(&row)));
		}
		return result.size();
	}
};

ReportView::ReportView(wxWindow* parent, Core& core, Type type)
	: wxPanel(parent),
	m_core(&core),
	m_type(type),
	m_model(new ReportModel)
{
	auto* previous = new wxBitmapButton(this, wxID_ANY, icons::get(icons::svg::back));
	auto* next = new wxBitmapButton(this, wxID_ANY, icons::get(icons::svg::forward));
	auto* current = new wxButton(this, wxID_ANY, type == Type::DAILY ? "Today" : "This Week");
	previous->SetToolTip("Previous");
	next->SetToolTip("Next");
	m_title = new wxStaticText(this, wxID_ANY, "");
	m_title->SetFont(m_title->GetFont().Bold());

	m_view = new wxDataViewCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxDV_SINGLE | wxBORDER_NONE);
	m_view->AssociateModel(m_model.get());
	m_view->AppendTextColumn("Description", 0, wxDATAVIEW_CELL_INERT, FromDIP(type == Type::DAILY ? 420 : 200));

	const int columns = type == Type::DAILY ? 1 : 8;

	for (int i = 1; i <= columns; i++)
	{
		m_view->AppendTextColumn(i == columns ? (type == Type::DAILY ? "Time" : "Total") : "", i, wxDATAVIEW_CELL_INERT, FromDIP(type == Type::DAILY ? 80 : 74), wxALIGN_RIGHT);
	}

	fill_first_column(m_view, columns * FromDIP(type == Type::DAILY ? 80 : 74));

	auto* top = new wxBoxSizer(wxHORIZONTAL);
	top->Add(previous, wxSizerFlags().CenterVertical());
	top->Add(current, wxSizerFlags().CenterVertical().Border(wxLEFT | wxRIGHT, 4));
	top->Add(next, wxSizerFlags().CenterVertical());
	top->Add(m_title, wxSizerFlags(1).CenterVertical().Border(wxLEFT, 12));

	auto* sizer = new wxBoxSizer(wxVERTICAL);
	sizer->Add(top, wxSizerFlags().Expand().Border(wxALL, 4));
	sizer->Add(m_view, wxSizerFlags(1).Expand());
	SetSizer(sizer);

	previous->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { move(-1); });
	next->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { move(1); });
	current->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { move(0); });

	m_view->Bind(wxEVT_DATAVIEW_ITEM_EXPANDED, [this](wxDataViewEvent& event) { if (!m_refreshing) m_expanded.insert(ReportModel::row(event.GetItem())->key); });
	m_view->Bind(wxEVT_DATAVIEW_ITEM_COLLAPSED, [this](wxDataViewEvent& event) { if (!m_refreshing) m_expanded.erase(ReportModel::row(event.GetItem())->key); });

	refresh();
}

void ReportView::move(int direction)
{
	m_offset = direction == 0 ? 0 : m_offset + direction;
	refresh();
}

std::chrono::local_days ReportView::current_date() const
{
	const auto day = static_cast<std::chrono::local_days>(today());

	if (m_type == Type::DAILY)
	{
		return day + std::chrono::days(m_offset);
	}
	// weeks start on sunday
	return day - (std::chrono::weekday(day) - std::chrono::Sunday) + std::chrono::weeks(m_offset);
}

void ReportView::refresh()
{
	const auto date = current_date();
	const auto ymd = std::chrono::year_month_day(date);
	const auto report = m_type == Type::DAILY ? m_core->daily_report(ymd) : m_core->weekly_report(ymd);

	auto rows = build_report_rows(m_core->tasks(), report);

	std::chrono::milliseconds total(0);
	for (const DailyReport& day : report.days)
	{
		total += day.totalTime;
	}

	const auto title = m_type == Type::DAILY ? std::format("{:%A, %B %d, %Y}", date) : std::format("{:%B %d} - {:%B %d, %Y}", date, date + std::chrono::days(6));
	m_title->SetLabel(to_wx(std::format("{}    Total: {}", title, format_duration(total))));

	if (m_type == Type::WEEKLY)
	{
		for (int i = 0; i < 7; i++)
		{
			m_view->GetColumn(i + 1)->SetTitle(to_wx(std::format("{:%a %m/%d}", date + std::chrono::days(i))));
		}
	}

	m_refreshing = true;
	m_view->Freeze();

	// the view can still use the old rows until it's cleared, keep them until then
	std::swap(m_model->rows, rows);
	m_model->Cleared();

	const auto expand = [this](const auto& self, std::list<ReportRow>& rows) -> void
		{
			for (ReportRow& row : rows)
			{
				if (!row.children.empty() && m_expanded.contains(row.key))
				{
					m_view->Expand(ReportModel::item(&row));
					self(self, row.children);
				}
			}
		};
	expand(expand, m_model->rows);

	m_view->Thaw();
	m_refreshing = false;
}
