#include "backup_manager.hpp"
#include "report_rows.hpp"
#include "ui_util.hpp"

#include <wx/config.h>
#include <wx/dialog.h>
#include <wx/filedlg.h>
#include <wx/filepicker.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/utils.h>

#include <utility>

namespace
{
	constexpr auto FOLDER_KEY = "backup/folder";
	constexpr auto LAST_COPY_KEY = "backup/last-copy";

	std::filesystem::path to_path(const wxString& text)
	{
		const auto utf8 = from_wx(text);
		return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
	}

	wxString to_wx_path(const std::filesystem::path& path)
	{
		const auto utf8 = path.u8string();
		return to_wx(std::string(utf8.begin(), utf8.end()));
	}

	std::optional<std::chrono::milliseconds> last_copy()
	{
		long long time = 0;
		return wxConfig::Get()->Read(LAST_COPY_KEY, &time) ? std::optional(std::chrono::milliseconds(time)) : std::nullopt;
	}
}

std::optional<std::filesystem::path> pick_backup(wxWindow* parent, const std::filesystem::path& folder)
{
	wxFileDialog dialog(parent, "Select a Backup", to_wx_path(folder), "", "Backups (*.db3)|*.db3", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
	return dialog.ShowModal() == wxID_OK ? std::optional(to_path(dialog.GetPath())) : std::nullopt;
}

BackupManager::BackupManager(Core& core, const std::filesystem::path& database)
	: m_core(&core),
	m_folder(database.parent_path() / "backups"),
	// the second folder could be shared by several machines
	m_name(from_wx(to_wx_path(database.stem()) + "-" + wxGetHostName()))
{
	m_timer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { run_now(); });
}

BackupManager::~BackupManager()
{
	m_background.wait(std::chrono::seconds(5));
}

void BackupManager::start()
{
	m_timer.Start(60 * 60 * 1000);
	run_now();
}

void BackupManager::run_now()
{
	if (m_background.running())
	{
		// the folder might have changed since it was started
		m_runAgain = true;
		return;
	}

	const auto finished = [this](Result result)
		{
			m_last = result;
			m_finished = m_core->now();

			if (result.error.empty() && result.copyError.empty() && !second_folder().empty() && !m_runAgain)
			{
				wxConfig::Get()->Write(LAST_COPY_KEY, static_cast<long long>(m_finished->count()));
				wxConfig::Get()->Flush();
			}

			if (std::exchange(m_runAgain, false))
			{
				run_now();
			}
			else if (on_finished)
			{
				on_finished();
			}
		};

	backup::Snapshot snapshot;

	try
	{
		snapshot = m_core->snapshot();
	}
	catch (const std::exception& e)
	{
		finished(Result{ error_message(e), {} });
		return;
	}

	m_background.run([snapshot, folder = m_folder, second = to_path(second_folder()), name = m_name, date = today()]()
		{
			Result result;
			std::filesystem::path file;

			try
			{
				file = backup::write(*snapshot, folder, name, date);
			}
			catch (const std::exception& e)
			{
				result.error = error_message(e);
				return result;
			}

			if (!second.empty())
			{
				try
				{
					backup::copy(file, second, name);
				}
				catch (const std::exception& e)
				{
					result.copyError = error_message(e);
				}
			}
			return result;
		},
		[finished](std::future<Result> result) { finished(result.get()); });
}

wxString BackupManager::second_folder() const
{
	return wxConfig::Get()->Read(FOLDER_KEY, wxString());
}

wxString BackupManager::status() const
{
	if (!m_finished || m_background.running())
	{
		return "Backing up...";
	}
	if (!m_last.error.empty())
	{
		return "Backup failed";
	}

	const wxString time = to_wx(*m_finished).Format("%I:%M %p");

	if (second_folder().empty())
	{
		return "Backed up " + time + " (this PC only)";
	}
	return m_last.copyError.empty() ? "Backed up " + time : wxString("Second backup failed");
}

std::optional<wxString> BackupManager::problem() const
{
	if (!m_finished)
	{
		return std::nullopt;
	}
	if (!m_last.error.empty())
	{
		return "The database could not be backed up. " + m_last.error;
	}
	if (!m_last.copyError.empty())
	{
		const auto copied = last_copy();

		if (!copied || m_core->now() - *copied > std::chrono::hours(24))
		{
			return "The backup could not be copied to " + second_folder() + ". " + (copied ? "The last copy was on " + to_wx(*copied).Format("%m/%d/%Y") + ". " : wxString()) + m_last.copyError;
		}
	}
	return std::nullopt;
}

void BackupManager::show_settings(wxWindow* parent)
{
	wxDialog dialog(parent, wxID_ANY, "Backup Settings", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);

	auto* description = new wxStaticText(&dialog, wxID_ANY,
		"The database is backed up every hour. There is one file for each of the last 30 days that you used Task Glacier, "
		"and one for each month before that.\n\n"
		"Bugzilla API keys are not included. You will need to enter them again after restoring a backup.");
	description->Wrap(dialog.FromDIP(480));

	auto* local = new wxTextCtrl(&dialog, wxID_ANY, to_wx_path(m_folder), wxDefaultPosition, wxDefaultSize, wxTE_READONLY);
	auto* second = new wxDirPickerCtrl(&dialog, wxID_ANY, second_folder(), "Select a folder for a second copy of the backups", wxDefaultPosition, wxDefaultSize, wxDIRP_USE_TEXTCTRL | wxDIRP_SMALL);
	second->SetToolTip("A folder on another machine, such as a network drive. Leave this empty to only back up to this PC.");

	auto* grid = new wxFlexGridSizer(2, wxSize(dialog.FromDIP(8), dialog.FromDIP(8)));
	grid->AddGrowableCol(1);
	grid->Add(new wxStaticText(&dialog, wxID_ANY, "This PC"), wxSizerFlags().CenterVertical());
	grid->Add(local, wxSizerFlags().Expand());
	grid->Add(new wxStaticText(&dialog, wxID_ANY, "Second folder"), wxSizerFlags().CenterVertical());
	grid->Add(second, wxSizerFlags().Expand());

	auto* sizer = new wxBoxSizer(wxVERTICAL);
	sizer->Add(description, wxSizerFlags().Expand().Border(wxALL, 12));
	sizer->Add(grid, wxSizerFlags(1).Expand().Border(wxLEFT | wxRIGHT | wxBOTTOM, 12));
	sizer->Add(dialog.CreateSeparatedButtonSizer(wxOK | wxCANCEL), wxSizerFlags().Expand().Border(wxALL, 8));
	dialog.SetSizerAndFit(sizer);
	dialog.CenterOnParent();

	if (dialog.ShowModal() != wxID_OK)
	{
		return;
	}

	const wxString folder = second->GetPath();

	if (folder != second_folder())
	{
		wxConfig::Get()->Write(FOLDER_KEY, folder);
		wxConfig::Get()->DeleteEntry(LAST_COPY_KEY, false);
		wxConfig::Get()->Flush();
	}
	// find out now if the folder doesn't work
	run_now();
}
