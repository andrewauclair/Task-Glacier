#pragma once

#include "core.hpp"

#include <wx/window.h>

#include <optional>

// All of these are modal and return when the dialog is closed

// one task per line
void show_add_tasks(wxWindow* parent, Core& core, TaskID parentID);

void show_task(wxWindow* parent, Core& core, TaskID id);

void show_time_codes(wxWindow* parent, Core& core);

// 0 (NO_PARENT) is only returned when allow_none is true and the user picked none
std::optional<TaskID> pick_task(wxWindow* parent, Core& core, const wxString& title, bool allow_none);
