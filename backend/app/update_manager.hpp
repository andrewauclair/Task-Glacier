#pragma once

#include "background.hpp"
#include "update.hpp"

#include <wx/string.h>
#include <wx/timer.h>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

class CheckProcess;
class wxWindow;

// Looks for a newer version on GitHub and in a folder, for when GitHub is blocked. Checks when the application starts and then
// once a day.
class UpdateManager
{
public:
	struct Source
	{
		std::string latest = "https://api.github.com/repos/andrewauclair/Task-Glacier/releases/latest";
		// only download from here, no matter what the response has in it
		std::string downloads = "https://github.com/andrewauclair/Task-Glacier/releases/download/";
		std::string page = "https://github.com/andrewauclair/Task-Glacier/releases/latest";
	};

	UpdateManager(wxWindow* parent, const std::filesystem::path& exe, std::optional<update::Version> current, Source source);
	~UpdateManager();

	void start();

	// a manual check also displays the reason when there isn't an update
	void check(bool manual);

	// Get the new version and make sure that it works. Nothing has been replaced when on_ready is called.
	void prepare();

	// Replace the exe and start it. Returns false if it failed, and then this version is still the one that's installed.
	bool install_and_restart();

	// Modal
	void show_settings(wxWindow* parent);

	std::function<void(const update::Version& version, const wxString& location)> on_available;
	std::function<void(const update::Version& version)> on_ready;
	// for the status bar
	std::function<void(const wxString&)> on_status;

private:
	struct Available
	{
		std::optional<update::Release> release;
		std::optional<update::File> file;
		// why they couldn't be checked
		wxString releaseError;
		wxString folderError;
	};

	struct Prepared
	{
		wxString error;
	};

	void found(const Available& available, bool manual);
	void run_check();
	void finished(const wxString& error);

	void set_status(const wxString& status);

	wxWindow* m_parent;
	std::filesystem::path m_exe;
	std::optional<update::Version> m_current;
	Source m_source;

	wxTimer m_timer;
	wxTimer m_cleanup;
	wxTimer m_timeout;

	Background<Available> m_check;
	Background<Prepared> m_prepare;
	Available m_available;

	CheckProcess* m_process = nullptr;
};

// The exit code of an exe that was started with --check-version and has that version. Anything else could also be the exit code
// of an exe that failed to start.
inline constexpr int VERSION_CONFIRMED = 42;
