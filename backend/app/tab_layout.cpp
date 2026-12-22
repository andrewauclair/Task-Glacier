#include "tab_layout.hpp"

#include <wx/arrstr.h>
#include <wx/aui/serializer.h>

#include <algorithm>
#include <array>
#include <map>
#include <vector>

// The text is: page names | group of tabs | group of tabs | ...
// A group is: direction layer row position proportion size active : pages in the group
// Pages are the index of the name.

namespace
{
	std::array<int*, 7> values(wxAuiTabLayoutInfo& tab)
	{
		return { &tab.dock_direction, &tab.dock_layer, &tab.dock_row, &tab.dock_pos, &tab.dock_proportion, &tab.dock_size, &tab.active };
	}

	struct Writer : wxAuiBookSerializer
	{
		wxString text;
		std::size_t pageCount = 0;

		void BeforeSaveNotebook(const wxString&) override {}

		void SaveNotebookTabControl(const wxAuiTabLayoutInfo& info) override
		{
			wxAuiTabLayoutInfo tab = info;

			// empty means that all of the pages are in this group
			for (std::size_t i = 0; info.pages.empty() && i < pageCount; i++)
			{
				tab.pages.push_back(static_cast<int>(i));
			}

			text << " |";
			for (const int* value : values(tab))
			{
				text << ' ' << *value;
			}
			text << " :";
			for (int page : tab.pages)
			{
				text << ' ' << page;
			}
		}
	};

	struct Reader : wxAuiBookDeserializer
	{
		std::vector<wxAuiTabLayoutInfo> tabs;

		std::vector<wxAuiTabLayoutInfo> LoadNotebookTabs(const wxString&) override { return tabs; }
	};

	std::vector<int> read_numbers(const wxString& text)
	{
		std::vector<int> numbers;
		for (const wxString& word : wxSplit(text, ' '))
		{
			long number;
			if (word.ToLong(&number))
			{
				numbers.push_back(static_cast<int>(number));
			}
		}
		return numbers;
	}
}

wxString save_tabs(const wxAuiNotebook& book)
{
	Writer writer;
	writer.pageCount = book.GetPageCount();

	for (std::size_t i = 0; i < book.GetPageCount(); i++)
	{
		writer.text << (i == 0 ? "" : " ") << book.GetPage(i)->GetName();
	}
	book.SaveLayout("tabs", writer);

	return writer.text;
}

bool load_tabs(wxAuiNotebook& book, const wxString& layout, const std::function<bool(const wxString&)>& create)
{
	const wxArrayString parts = wxSplit(layout, '|', '\0');

	if (parts.size() < 2)
	{
		return false;
	}

	// a page could be for a task that doesn't exist anymore, that changes the index of the other pages
	std::map<int, int> indexes;
	int saved = 0;

	for (const wxString& name : wxSplit(parts[0].Strip(wxString::both), ' '))
	{
		if (create(name))
		{
			indexes[saved] = static_cast<int>(book.GetPageCount()) - 1;
		}
		saved++;
	}

	Reader reader;
	std::size_t used = 0;

	for (std::size_t i = 1; i < parts.size(); i++)
	{
		wxAuiTabLayoutInfo tab;

		const auto numbers = read_numbers(parts[i].BeforeFirst(':'));
		const auto members = values(tab);

		if (numbers.size() != members.size())
		{
			return false;
		}
		for (std::size_t n = 0; n < members.size(); n++)
		{
			*members[n] = numbers[n];
		}

		for (int page : read_numbers(parts[i].AfterFirst(':')))
		{
			if (indexes.contains(page))
			{
				tab.pages.push_back(indexes[page]);
				used++;
			}
		}

		if (!tab.pages.empty())
		{
			tab.active = indexes.contains(tab.active) ? indexes[tab.active] : tab.pages.front();
			reader.tabs.push_back(tab);
		}
	}

	// every page has to be in a group, and the other groups are positioned around the one in the center
	const auto centers = std::count_if(reader.tabs.begin(), reader.tabs.end(), [](const auto& tab) { return tab.dock_direction == wxAUI_DOCK_CENTER; });

	if (used != book.GetPageCount() || centers != 1)
	{
		return false;
	}

	book.LoadLayout("tabs", reader);
	return true;
}
