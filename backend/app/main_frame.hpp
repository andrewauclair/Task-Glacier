#pragma once

#include "core.hpp"

#include <wx/frame.h>
#include <wx/infobar.h>
#include <wx/timer.h>

#include <filesystem>
#include <functional>
#include <memory>

class BackupManager;
class BugzillaManager;
class TaskTree;
class TrayIcon;
class TrayPopup;
class UpdateManager;
class wxAuiNotebook;
class wxButton;
class wxPanel;
class wxStaticBitmap;
class wxStaticText;

class MainFrame : public wxFrame
{
public:
	// exe is the file to replace with an update
	MainFrame(Core& core, const std::filesystem::path& database, const std::filesystem::path& exe);
	~MainFrame() override;

	Core& core() { return *m_core; }

	// used by the menus and the tray icon
	void change_state(PacketType type, TaskID id);
	void start_unspecified();
	void stop_active();
	void show();
	void exit();

	// replace the database with a backup
	std::function<void(const std::filesystem::path&)> on_restore;

private:
	wxPanel* create_active_panel();
	void create_menus();
	void show_context_menu(Task* task, TaskID root);
	void move_task(const Task& task, int direction);

	// Tabs are identified by name: tasks, daily, weekly, or list-<task ID>. Returns false if it can't be created.
	bool create_tab(const wxString& name);
	void open_tab(const wxString& name);
	void reset_tabs();

	void save_settings();
	void restore_backup();
	void update_backup_status();

	void show_update(const wxString& version, const wxString& location);
	void install_update(const std::string& version);

	// everything that was changed since the last event is displayed at once
	void schedule_refresh();
	void refresh();
	void update_active();

	Core* m_core;
	std::unique_ptr<BackupManager> m_backup;
	std::unique_ptr<BugzillaManager> m_bugzilla;
	std::unique_ptr<UpdateManager> m_updates;
	std::unique_ptr<TrayIcon> m_tray;
	TrayPopup* m_popup;

	wxAuiNotebook* m_tabs;
	TaskTree* m_tasks = nullptr; // always open
	wxInfoBar* m_warning;
	wxInfoBar* m_updateBar;
	std::chrono::year_month_day m_warned{};

	wxPanel* m_activePanel;
	wxStaticBitmap* m_activeIcon;
	wxStaticText* m_activeName;
	wxStaticText* m_activeTime;
	wxButton* m_stop;
	wxButton* m_finish;
	wxButton* m_unspecified;

	wxTimer m_timer;
	int m_ticks = 0;
	bool m_refreshPending = false;
	bool m_exiting = false;
};
