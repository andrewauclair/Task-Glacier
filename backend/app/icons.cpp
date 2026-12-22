#include "icons.hpp"

#include <wx/settings.h>

#include <map>

const wxBitmapBundle& icons::get(const char* svg)
{
	static std::map<const char*, wxBitmapBundle> loaded;

	auto icon = loaded.find(svg);

	if (icon == loaded.end())
	{
		wxString text = wxString::FromUTF8(svg);
		text.Replace("#000000", wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT).GetAsString(wxC2S_HTML_SYNTAX));

		icon = loaded.emplace(svg, wxBitmapBundle::FromSVG(text.utf8_str().data(), wxSize(16, 16))).first;
	}
	return icon->second;
}

const wxBitmapBundle& icons::for_state(TaskState state)
{
	switch (state)
	{
	case TaskState::ACTIVE: return get(svg::state_active);
	case TaskState::FINISHED: return get(svg::state_finished);
	default: return get(svg::state_pending);
	}
}

wxIconBundle icons::app()
{
	wxIconBundle bundle;

	for (int size : { 16, 20, 24, 32, 48, 64, 128 })
	{
		bundle.AddIcon(get(size <= 24 ? svg::app_small : svg::app).GetIcon(wxSize(size, size)));
	}
	return bundle;
}
