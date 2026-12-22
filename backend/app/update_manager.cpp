#include "update_manager.hpp"
#include "ui_util.hpp"

#include <wx/app.h>
#include <wx/checkbox.h>
#include <wx/config.h>
#include <wx/dialog.h>
#include <wx/filepicker.h>
#include <wx/msgdlg.h>
#include <wx/process.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/stdpaths.h>
#include <wx/stream.h>
#include <wx/utils.h>
#include <wx/webrequest.h>

#include <fstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace
{
	// these are absolute, they're for the application and not for one database
	constexpr auto GITHUB_KEY = "/update/github";
	constexpr auto FOLDER_KEY = "/update/folder";

	bool use_github()
	{
		return wxConfig::Get()->ReadBool(GITHUB_KEY, true);
	}

	// where the browser puts it, so that nothing has to be moved
	wxString update_folder()
	{
		return wxConfig::Get()->Read(FOLDER_KEY, wxStandardPaths::Get().GetUserDir(wxStandardPaths::Dir_Downloads));
	}

	// throws if there isn't a response or if it's an error
	wxWebResponse download(wxWebRequestSync& request)
	{
		request.SetTimeouts(10 * 1000, 60 * 1000);

		const auto result = request.Execute();

		if (result.state != wxWebRequest::State_Completed)
		{
			throw std::runtime_error(from_wx(result.error.empty() ? wxString("The download failed.") : result.error));
		}
		return request.GetResponse();
	}

	long execute(const std::vector<wxString>& command, wxProcess* process)
	{
		std::vector<const wchar_t*> arguments;
		for (const wxString& argument : command)
		{
			arguments.push_back(argument.wc_str());
		}
		arguments.push_back(nullptr);

		return wxExecute(arguments.data(), wxEXEC_ASYNC, process);
	}
}

class CheckProcess : public wxProcess
{
public:
	explicit CheckProcess(std::function<void(int)> finished) : m_finished(std::move(finished)) {}

	void ignore_result() { m_finished = nullptr; }

	void OnTerminate(int, int status) override
	{
		if (m_finished)
		{
			m_finished(status);
		}
		delete this;
	}

private:
	std::function<void(int)> m_finished;
};

UpdateManager::UpdateManager(wxWindow* parent, const std::filesystem::path& exe, std::optional<update::Version> current, Source source)
	: m_parent(parent),
	m_exe(exe),
	m_current(current),
	m_source(std::move(source))
{
	m_timer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { check(false); });

	m_cleanup.Bind(wxEVT_TIMER, [this](wxTimerEvent&)
		{
			// The previous version is kept until this one has been running for a little while. A download that never finished is
			// also deleted, but not if it's in use.
			std::error_code ignored;
			std::filesystem::remove(update::old_file(m_exe), ignored);

			if (!m_prepare.running() && !m_process)
			{
				std::filesystem::remove(update::new_file(m_exe), ignored);
			}
		});

	m_timeout.Bind(wxEVT_TIMER, [this](wxTimerEvent&)
		{
			if (m_process)
			{
				// this ends in OnTerminate with a status that isn't the one we want
				wxProcess::Kill(static_cast<int>(m_process->GetPid()), wxSIGKILL);
			}
		});
}

UpdateManager::~UpdateManager()
{
	if (m_process)
	{
		// it deletes itself when the process exits
		m_process->ignore_result();
	}
}

void UpdateManager::start()
{
	m_timer.Start(24 * 60 * 60 * 1000);
	m_cleanup.StartOnce(30 * 1000);

	check(false);
}

void UpdateManager::check(bool manual)
{
	if (m_check.running() || m_prepare.running() || m_process)
	{
		return;
	}

	if (!m_current)
	{
		if (manual)
		{
			wxMessageBox("This is a development build without a version, there's nothing to compare an update to.", "Updates", wxOK | wxICON_INFORMATION, m_parent);
		}
		return;
	}

	if (manual)
	{
		set_status("Checking for updates...");
	}

	// the session has to be created on this thread
	m_check.run([session = wxWebSessionSync::GetDefault(), github = use_github(), latest = m_source.latest, folder = to_path(update_folder())]() mutable
		{
			Available available;

			if (github)
			{
				try
				{
					auto request = session.CreateRequest(to_wx(latest));
					request.SetHeader("Accept", "application/vnd.github+json");

					available.release = update::parse_release(from_wx(download(request).AsString()));
				}
				catch (const std::exception& e)
				{
					available.releaseError = error_message(e);
				}
			}

			if (!folder.empty())
			{
				try
				{
					available.file = update::find_in_folder(folder);
				}
				catch (const std::exception& e)
				{
					available.folderError = error_message(e);
				}
			}
			return available;
		},
		[this, manual](std::future<Available> result) { found(result.get(), manual); });
}

void UpdateManager::found(const Available& available, bool manual)
{
	m_available = available;

	auto& release = m_available.release;
	auto& file = m_available.file;

	// GitHub knows what the file should be when it's the same version
	if (release && file && release->version == file->version)
	{
		// the file is already here, and if it's here then the download probably didn't work
		file->sha256 = release->sha256;
		release.reset();
	}

	if (release && file)
	{
		if (release->version > file->version)
		{
			file.reset();
		}
		else
		{
			release.reset();
		}
	}

	if (release && release->version <= *m_current)
	{
		release.reset();
	}
	if (file && file->version <= *m_current)
	{
		file.reset();
	}

	if (release || file)
	{
		const auto version = release ? release->version : file->version;

		if (manual)
		{
			set_status("");
		}
		if (on_available)
		{
			on_available(version, release ? wxString("on GitHub") : "in " + to_wx(file->path.parent_path()));
		}
		return;
	}

	if (manual)
	{
		set_status("");

		// don't claim that this is the latest version without being able to look
		wxString message = m_available.releaseError.empty() ? "Task Glacier " + to_wx(m_current->text()) + " is the latest version." : "Could not check GitHub for updates. " + m_available.releaseError;

		if (!m_available.folderError.empty())
		{
			message += "\n\nCould not look in " + update_folder() + ". " + m_available.folderError;
		}
		wxMessageBox(message, "Updates", wxOK | (m_available.releaseError.empty() && m_available.folderError.empty() ? wxICON_INFORMATION : wxICON_WARNING), m_parent);
	}
}

void UpdateManager::prepare()
{
	const auto& release = m_available.release;
	const auto& file = m_available.file;

	if ((!release && !file) || m_prepare.running() || m_process)
	{
		return;
	}

	set_status(release ? "Downloading the update..." : "Copying the update...");

	m_prepare.run([session = wxWebSessionSync::GetDefault(), release, file, downloads = m_source.downloads, destination = update::new_file(m_exe)]() mutable
		{
			Prepared prepared;

			try
			{
				if (release)
				{
					if (!release->url.starts_with(downloads))
					{
						throw std::runtime_error("The address of the download is not for Task Glacier.");
					}

					auto request = session.CreateRequest(to_wx(release->url));
					auto response = download(request);

					std::ofstream output(destination, std::ios::binary | std::ios::trunc);
					std::vector<char> data(65536);

					wxInputStream& input = *response.GetStream();

					while (input.Read(data.data(), data.size()).LastRead() > 0)
					{
						output.write(data.data(), static_cast<std::streamsize>(input.LastRead()));
					}
					output.close();

					if (!output)
					{
						throw std::runtime_error("The update could not be written to " + from_wx(to_wx(destination)));
					}
					if (release->size != 0 && std::filesystem::file_size(destination) != release->size)
					{
						throw std::runtime_error("The download is not the right size. It might have been blocked by your network.");
					}
				}
				else
				{
					std::filesystem::copy_file(file->path, destination, std::filesystem::copy_options::overwrite_existing);
				}

				const std::string& expected = release ? release->sha256 : file->sha256;

				if (!expected.empty() && update::sha256(destination) != expected)
				{
					throw std::runtime_error(release ? std::string("The download is not the file from the release. It might have been changed by your network.") :
						from_wx(to_wx(file->path)) + " is not the file from the release. Delete it to download the update from GitHub instead.");
				}

				// does nothing on Windows
				std::filesystem::permissions(destination, std::filesystem::perms::owner_exec, std::filesystem::perm_options::add);
			}
			catch (const std::exception& e)
			{
				prepared.error = error_message(e);
			}
			return prepared;
		},
		[this](std::future<Prepared> result)
		{
			const auto prepared = result.get();

			if (!prepared.error.empty())
			{
				finished(prepared.error);
				return;
			}
			run_check();
		});
}

void UpdateManager::run_check()
{
	const auto version = m_available.release ? m_available.release->version : m_available.file->version;

	set_status("Checking the update...");

	m_process = new CheckProcess([this, version](int status)
		{
			m_process = nullptr;
			m_timeout.Stop();

			if (status != VERSION_CONFIRMED)
			{
				finished("The new version did not start. It might be damaged, or blocked by your antivirus or company policy.");
				return;
			}
			set_status("");

			if (on_ready)
			{
				on_ready(version);
			}
		});

	if (execute({ to_wx(update::new_file(m_exe)), "--check-version=" + to_wx(version.text()) }, m_process) == 0)
	{
		delete std::exchange(m_process, nullptr);
		finished("The new version could not be started. It might be blocked by your antivirus or company policy.");
		return;
	}
	// antivirus can take a while to check a new exe
	m_timeout.StartOnce(60 * 1000);
}

void UpdateManager::finished(const wxString& error)
{
	std::error_code ignored;
	std::filesystem::remove(update::new_file(m_exe), ignored);

	set_status("Update failed");

	const wxString folder = update_folder();

	wxString message = "The update could not be installed. This version was not changed.\n\n" + error;

	if (m_available.release && !folder.empty())
	{
		message += "\n\nYou can also download it with a browser. It will be found if it's in " + folder;
	}

	wxMessageDialog dialog(m_parent, message, "Updates", wxYES_NO | wxNO_DEFAULT | wxICON_ERROR);
	dialog.SetYesNoLabels("Open Download Page", "Close");

	if (dialog.ShowModal() == wxID_YES)
	{
		wxLaunchDefaultBrowser(to_wx(m_source.page));
	}
}

bool UpdateManager::install_and_restart()
{
	try
	{
		update::install(m_exe);
	}
	catch (const std::exception& e)
	{
		finished(error_message(e));
		return false;
	}

	// the same database as this one
	std::vector<wxString> command{ to_wx(m_exe), "--updated" };

	for (int i = 1; i < wxTheApp->argc; i++)
	{
		const wxString argument = wxTheApp->argv[i];

		if (argument != "--updated")
		{
			command.push_back(argument);
		}
	}

	// it waits for this one to exit
	if (execute(command, nullptr) != 0)
	{
		return true;
	}

	try
	{
		update::undo(m_exe);
	}
	catch (const std::exception& e)
	{
		finished("The new version could not be started, and the previous version could not be put back. It's in " + to_wx(update::old_file(m_exe)) + ". " + error_message(e));
		return false;
	}
	finished("The new version could not be started.");
	return false;
}

void UpdateManager::set_status(const wxString& status)
{
	if (on_status)
	{
		on_status(status);
	}
}

void UpdateManager::show_settings(wxWindow* parent)
{
	wxDialog dialog(parent, wxID_ANY, "Update Settings", wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);

	auto* github = new wxCheckBox(&dialog, wxID_ANY, "Look for new versions on GitHub");
	github->SetValue(use_github());

	auto* description = new wxStaticText(&dialog, wxID_ANY, "Also look for a file named task-glacier-<version>.exe in this folder. Leave it empty to not look in a folder.");
	description->Wrap(dialog.FromDIP(460));

	auto* folder = new wxDirPickerCtrl(&dialog, wxID_ANY, update_folder(), "Select a folder to look for updates", wxDefaultPosition, wxDefaultSize, wxDIRP_USE_TEXTCTRL | wxDIRP_SMALL);

	auto* sizer = new wxBoxSizer(wxVERTICAL);
	sizer->Add(github, wxSizerFlags().Expand().Border(wxALL, 12));
	sizer->Add(description, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT, 12));
	sizer->Add(folder, wxSizerFlags().Expand().Border(wxALL, 12));
	sizer->Add(dialog.CreateSeparatedButtonSizer(wxOK | wxCANCEL), wxSizerFlags().Expand().Border(wxALL, 8));
	dialog.SetSizerAndFit(sizer);
	dialog.CenterOnParent();

	if (dialog.ShowModal() == wxID_OK)
	{
		wxConfig::Get()->Write(GITHUB_KEY, github->GetValue());
		wxConfig::Get()->Write(FOLDER_KEY, folder->GetPath());
		wxConfig::Get()->Flush();

		check(true);
	}
}
