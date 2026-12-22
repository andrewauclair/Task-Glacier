#pragma once

#include <SQLiteCpp/SQLiteCpp.h>

#include <chrono>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

/**
 * Backups are regular database files, one for each day. The backup for today is replaced each time.
 *
 * Doesn't depend on the UI. Everything except for take_snapshot is run on another thread, because a network drive that isn't
 * available can take a long time to respond. All of these throw when something goes wrong.
 */
namespace backup
{
	using Snapshot = std::shared_ptr<SQLite::Database>;

	// Copies the database into memory. The Bugzilla API keys are removed, backups usually end up in a shared location.
	Snapshot take_snapshot(SQLite::Database& database);

	// "task-glacier-2026-01-05.db3"
	std::string file_name(const std::string& name, std::chrono::year_month_day date);

	// Keeps the newest 30 and the last one from each month. Ignores any files that weren't created by file_name.
	std::vector<std::string> expired(std::span<const std::string> files, const std::string& name);

	// Write a snapshot to a file. If the file already exists then it's only replaced when the new one is good.
	void write_file(SQLite::Database& snapshot, const std::filesystem::path& file);

	// Create the backup for today and delete the expired ones. Returns the file.
	std::filesystem::path write(SQLite::Database& snapshot, const std::filesystem::path& folder, const std::string& name, std::chrono::year_month_day date);

	// Copy a backup into another folder, which has to exist, and delete the expired ones.
	void copy(const std::filesystem::path& file, const std::filesystem::path& folder, const std::string& name);

	// Throws if the file isn't one of our databases or if it's damaged
	void check(const std::filesystem::path& file);

	// Replace the database, which can't be open. The old database is renamed, not deleted. Returns the new name of the old database.
	std::filesystem::path restore(const std::filesystem::path& backup, const std::filesystem::path& database);
}
