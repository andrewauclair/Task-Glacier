#pragma once

#include "background.hpp"
#include "core.hpp"

#include <wx/string.h>
#include <wx/timer.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

class wxWindow;

// ask for a backup to restore
std::optional<std::filesystem::path> pick_backup(wxWindow* parent, const std::filesystem::path& folder);

// Backs up the database when the application starts and every hour after that. Each backup is made in a folder next to the
// database and then copied to a second folder, which should be on another machine.
class BackupManager
{
public:
	BackupManager(Core& core, const std::filesystem::path& database);
	~BackupManager();

	void start();
	void run_now();

	// A backup that is never deleted. A new version could change the database in a way that the previous version can't use.
	// Finished when this returns, throws if it fails.
	void back_up_before_update(const std::string& version);

	// Modal. Changes the second folder.
	void show_settings(wxWindow* parent);

	const std::filesystem::path& folder() const { return m_folder; }

	// short description for the status bar
	wxString status() const;

	// something that the user needs to fix. not being able to use the second folder is only a problem after a day, so that
	// working without a connection to it for a few hours is fine
	std::optional<wxString> problem() const;

	std::function<void()> on_finished;

private:
	struct Result
	{
		// empty if it worked
		wxString error;
		wxString copyError;
	};

	wxString second_folder() const;

	Core* m_core;
	std::filesystem::path m_folder;
	std::string m_name;

	wxTimer m_timer;
	Background<Result> m_background;
	bool m_runAgain = false;

	Result m_last;
	std::optional<std::chrono::milliseconds> m_finished;
};
