#pragma once

#include <wx/aui/auibook.h>

#include <functional>

// Saves which tabs are open and how they're split as a single line of text.
// The name of each page (wxWindow::GetName) is used to create the page again.
wxString save_tabs(const wxAuiNotebook& book);

// Create gets the name of a page and adds it to the end of the book, or returns false if it no longer exists.
// The book has to be empty. Returns false if nothing could be loaded.
bool load_tabs(wxAuiNotebook& book, const wxString& layout, const std::function<bool(const wxString&)>& create);
