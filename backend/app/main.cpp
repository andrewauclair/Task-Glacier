#include "backup_manager.hpp"
#include "core.hpp"
#include "main_frame.hpp"
#include "ui_util.hpp"
#include "update_manager.hpp"

#include <wx/app.h>
#include <wx/cmdline.h>
#include <wx/config.h>
#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/snglinst.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>

#include <filesystem>
#include <memory>
#include <optional>

class App : public wxApp
{
public:
	void OnInitCmdLine(wxCmdLineParser& parser) override
	{
		wxApp::OnInitCmdLine(parser);
		parser.AddParam("database file", wxCMD_LINE_VAL_STRING, wxCMD_LINE_PARAM_OPTIONAL);
		// used when installing an update, see UpdateManager
		parser.AddLongOption("check-version", "", wxCMD_LINE_VAL_STRING, wxCMD_LINE_HIDDEN);
		parser.AddLongSwitch("updated", "", wxCMD_LINE_HIDDEN);
	}

	bool OnCmdLineParsed(wxCmdLineParser& parser) override
	{
		wxString version;
		if (parser.Found("check-version", &version))
		{
			m_checkVersion = from_wx(version);
		}
		m_updated = parser.Found("updated");

		if (parser.GetParamCount() > 0)
		{
			m_database = parser.GetParam(0);
		}
		return wxApp::OnCmdLineParsed(parser);
	}

	bool OnInit() override
	{
		m_exe = to_path(wxStandardPaths::Get().GetExecutablePath());

		SetAppName("task-glacier-app");
		SetAppDisplayName("Task Glacier");

		if (!wxApp::OnInit())
		{
			return false;
		}

		// getting this far is what is being checked. see OnRun
		if (m_checkVersion)
		{
			return true;
		}

		// follow the system for light or dark mode
		SetAppearance(Appearance::System);

		bool usingDefault = false;

		if (m_database.empty())
		{
			usingDefault = true;
			m_database = wxFileName(wxStandardPaths::Get().GetUserLocalDataDir(), "task-glacier.db3").GetFullPath();
		}

		wxFileName file(m_database);
		file.MakeAbsolute();
		m_database = file.GetFullPath();

		// Two applications with the same database would overwrite each other's changes. The name is for each database, so
		// that a development version can be used at the same time as the real one.
		if (is_another_running())
		{
			wxMessageBox("Task Glacier is already running, check the system tray.", "Task Glacier", wxOK | wxICON_INFORMATION);
			return false;
		}

		// The settings contain task IDs and where to put the backups. A test database should never replace the real backups.
		if (!usingDefault)
		{
			wxConfig::Get()->SetPath(wxString::Format("/databases/%zu", std::hash<std::string>()(from_wx(m_database))));
		}

		file.Mkdir(wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);

		return open();
	}

	int OnRun() override
	{
		if (m_checkVersion)
		{
			const auto current = update::current_version();
			return current && current == update::Version::parse(*m_checkVersion) ? VERSION_CONFIRMED : 1;
		}
		return wxApp::OnRun();
	}

	int OnExit() override
	{
		m_core.reset();
		return wxApp::OnExit();
	}

	bool OnExceptionInMainLoop() override
	{
		try
		{
			throw;
		}
		catch (const std::exception& e)
		{
			wxMessageBox(error_message(e), "Unexpected Error", wxOK | wxICON_ERROR);
		}
		// every change is already saved, there's no reason to exit
		return true;
	}

private:
	bool is_another_running()
	{
		// the previous version is still exiting after an update
		for (int attempts = m_updated ? 100 : 1; attempts > 0; attempts--)
		{
			// this has to be created again to check again
			m_instance = std::make_unique<wxSingleInstanceChecker>();

			if (!m_instance->Create(wxString::Format("task-glacier-%s-%zu", wxGetUserId(), std::hash<std::string>()(from_wx(m_database)))) || !m_instance->IsAnotherRunning())
			{
				return false;
			}
			m_instance.reset();

			if (attempts > 1)
			{
				wxMilliSleep(200);
			}
		}
		return true;
	}

	std::filesystem::path database_path() const
	{
		return to_path(m_database);
	}

	// keeps asking for a backup until there's a database that works. returns false if the user gives up
	bool open()
	{
		while (true)
		{
			try
			{
				m_core = std::make_unique<Core>(from_wx(m_database));
				break;
			}
			catch (const std::exception& e)
			{
				wxMessageDialog dialog(nullptr, "Failed to open the database.\n\n" + m_database + "\n\n" + error_message(e), "Task Glacier", wxYES_NO | wxICON_ERROR);
				dialog.SetYesNoLabels("Restore Backup...", "Exit");

				if (dialog.ShowModal() != wxID_YES)
				{
					return false;
				}

				const auto backup = pick_backup(nullptr, database_path().parent_path() / "backups");

				if (backup)
				{
					restore(*backup);
				}
			}
		}

		m_frame = new MainFrame(*m_core, database_path(), m_exe);
		m_frame->on_restore = [this](const std::filesystem::path& backup)
			{
				// after the menu event is finished, because this deletes the window that it's from
				CallAfter([this, backup]()
					{
						// the application would exit without any windows
						SetExitOnFrameDelete(false);

						delete m_frame;
						m_core.reset();

						restore(backup);

						// if it failed then this is still the same database
						if (!open())
						{
							ExitMainLoop();
						}
						SetExitOnFrameDelete(true);
					});
			};
		m_frame->Show();

		return true;
	}

	void restore(const std::filesystem::path& backup)
	{
		try
		{
			backup::restore(backup, database_path());
		}
		catch (const std::exception& e)
		{
			wxMessageBox("The backup could not be restored. Nothing was changed.\n\n" + error_message(e), "Task Glacier", wxOK | wxICON_ERROR);
		}
	}

	// before an update is installed, because then the name of the file for this process is different
	std::filesystem::path m_exe;

	std::optional<std::string> m_checkVersion;
	bool m_updated = false;

	MainFrame* m_frame = nullptr;
	wxString m_database;
	std::unique_ptr<wxSingleInstanceChecker> m_instance;
	std::unique_ptr<Core> m_core;
};

wxIMPLEMENT_APP(App);
