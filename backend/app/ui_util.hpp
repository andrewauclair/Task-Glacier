#pragma once

#include "core.hpp"
#include "icons.hpp"

#include <wx/dataview.h>
#include <wx/datetime.h>
#include <wx/string.h>
#include <wx/window.h>

#include <chrono>
#include <exception>
#include <filesystem>
#include <optional>
#include <string>

// the core uses UTF-8 for all strings
inline wxString to_wx(const std::string& text) { return wxString::FromUTF8(text); }
inline std::string from_wx(const wxString& text) { return text.utf8_string(); }

inline std::filesystem::path to_path(const wxString& text)
{
	const auto utf8 = from_wx(text);
	return std::u8string(utf8.begin(), utf8.end());
}
inline wxString to_wx(const std::filesystem::path& path)
{
	const auto utf8 = path.u8string();
	return to_wx(std::string(utf8.begin(), utf8.end()));
}

inline wxDateTime to_wx(std::chrono::milliseconds time) { return wxDateTime(wxLongLong(time.count())); }
inline std::chrono::milliseconds from_wx(const wxDateTime& time) { return std::chrono::milliseconds(time.GetValue().GetValue()); }

// Messages from the system aren't always UTF-8
wxString error_message(const std::exception& error);

// display the error if there is one. returns true on success
bool show_error(wxWindow* parent, const std::optional<std::string>& error);

// a message that changes nothing. start with this and set what needs to change, everything in the message is applied to the task
UpdateTaskMessage update_message(Core& core, const Task& task);

// the code that new sessions use for the category. from the task or the closest parent that has one
TimeCode effective_code(Core& core, const Task& task, TimeCategoryID category);

// a dialog is open that has to be closed first. the tray icon still works while a dialog is open
bool is_dialog_open();

// Null for NO_PARENT. MicroTask::find_task can't be used for this, NO_PARENT is the same ID as the unspecified task.
Task* find_task(Core& core, TaskID id);

// Make the first column use all of the space that the other columns don't need, so that they aren't cut off in a small tab.
// Needs the width of the other columns because they don't have their real size until the control is displayed.
void fill_first_column(wxDataViewCtrl* view, int others);

// "Project / Feature / Task"
wxString task_path(Core& core, const Task& task);
