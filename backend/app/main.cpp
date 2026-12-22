#include "backup_manager.hpp"
#include "core.hpp"
#include "main_frame.hpp"
#include "ui_util.hpp"

#include <wx/app.h>
#include <wx/cmdline.h>
#include <wx/config.h>
#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/snglinst.h>
#include <wx/stdpaths.h>

#include <filesystem>
#include <memory>

class App : public wxApp
{
public:
	void OnInitCmdLine(wxCmdLineParser& parser) override
	{
		wxApp::OnInitCmdLine(parser);
		parser.AddParam("database file", wxCMD_LINE_VAL_STRING, wxCMD_LINE_PARAM_OPTIONAL);
	}

	bool OnCmdLineParsed(wxCmdLineParser& parser) override
	{
		if (parser.GetParamCount() > 0)
		{
			m_database = parser.GetParam(0);
		}
		return wxApp::OnCmdLineParsed(parser);
	}

	bool OnInit() override
	{
		SetAppName("task-glacier-app");
		SetAppDisplayName("Task Glacier");

		if (!wxApp::OnInit())
		{
			return false;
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
		m_instance = std::make_unique<wxSingleInstanceChecker>();
		if (m_instance->Create(wxString::Format("task-glacier-%s-%zu", wxGetUserId(), std::hash<std::string>()(from_wx(m_database)))) && m_instance->IsAnotherRunning())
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
			wxMessageBox(to_wx(e.what()), "Unexpected Error", wxOK | wxICON_ERROR);
		}
		// every change is already saved, there's no reason to exit
		return true;
	}

private:
	std::filesystem::path database_path() const
	{
		const auto utf8 = from_wx(m_database);
		return std::u8string(utf8.begin(), utf8.end());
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

		m_frame = new MainFrame(*m_core, database_path());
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

	MainFrame* m_frame = nullptr;
	wxString m_database;
	std::unique_ptr<wxSingleInstanceChecker> m_instance;
	std::unique_ptr<Core> m_core;
};

wxIMPLEMENT_APP(App);
