#include "backup.hpp"

#include <SQLiteCpp/Backup.h>
#include <sqlite3.h>

#include <algorithm>
#include <array>
#include <format>
#include <fstream>
#include <functional>
#include <stdexcept>

namespace fs = std::filesystem;

namespace
{
	constexpr std::size_t DAILY_BACKUPS = 30;

	// SQLite uses UTF-8 for file names on all platforms
	std::string to_utf8(const fs::path& path)
	{
		const auto text = path.u8string();
		return std::string(text.begin(), text.end());
	}

	fs::path with_suffix(fs::path path, const char* suffix)
	{
		path += suffix;
		return path;
	}

	void copy_database(SQLite::Database& destination, SQLite::Database& source)
	{
		SQLite::Backup backup(destination, source);

		if (backup.executeStep() != SQLITE_DONE)
		{
			throw std::runtime_error("The database is in use.");
		}
	}

	bool same_contents(const fs::path& a, const fs::path& b)
	{
		std::ifstream first(a, std::ios::binary);
		std::ifstream second(b, std::ios::binary);

		std::array<char, 65536> first_data;
		std::array<char, 65536> second_data;

		while (first && second)
		{
			first.read(first_data.data(), first_data.size());
			second.read(second_data.data(), second_data.size());

			if (first.gcount() != second.gcount() || !std::equal(first_data.begin(), first_data.begin() + first.gcount(), second_data.begin()))
			{
				return false;
			}
		}
		return first.eof() && second.eof();
	}

	void delete_expired(const fs::path& folder, const std::string& name)
	{
		std::vector<std::string> files;

		for (auto&& entry : fs::directory_iterator(folder))
		{
			files.push_back(to_utf8(entry.path().filename()));
		}

		for (const std::string& file : backup::expired(files, name))
		{
			// not being able to delete an old backup doesn't matter, it will be tried again the next time
			std::error_code ignored;
			fs::remove(folder / file, ignored);
		}
	}
}

backup::Snapshot backup::take_snapshot(SQLite::Database& database)
{
	auto snapshot = std::make_shared<SQLite::Database>(":memory:", SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
	copy_database(*snapshot, database);

	// overwrite the key, by default SQLite only marks the space as unused
	snapshot->exec("PRAGMA secure_delete=ON;");
	snapshot->exec("update bugzilla set APIKey = ''");

	return snapshot;
}

std::string backup::file_name(const std::string& name, std::chrono::year_month_day date)
{
	return std::format("{}-{:%Y-%m-%d}.db3", name, date);
}

std::vector<std::string> backup::expired(std::span<const std::string> files, const std::string& name)
{
	const std::string example = file_name(name, std::chrono::year(2026) / 1 / 1);

	std::vector<std::string> backups;

	for (const std::string& file : files)
	{
		// every digit of the date in the example has to also be a digit in the name of the file
		const bool matches = file.size() == example.size() && file.starts_with(name) && std::equal(file.begin() + name.size(), file.end(), example.begin() + name.size(), [](char a, char b)
			{
				const auto digit = [](char c) { return c >= '0' && c <= '9'; };
				return a == b || (digit(a) && digit(b));
			}) && file.ends_with(".db3");

		if (matches)
		{
			backups.push_back(file);
		}
	}

	// newest first
	std::sort(backups.begin(), backups.end(), std::greater());

	std::vector<std::string> result;
	std::string previous_month;

	for (std::size_t i = 0; i < backups.size(); i++)
	{
		const std::string month = backups[i].substr(0, name.size() + std::string("-2026-01").size());

		if (i >= DAILY_BACKUPS && month == previous_month)
		{
			result.push_back(backups[i]);
		}
		previous_month = month;
	}
	return result;
}

void backup::write_file(SQLite::Database& snapshot, const fs::path& file)
{
	fs::create_directories(file.parent_path());

	const fs::path temp = with_suffix(file, ".tmp");

	// the previous backup is only replaced once the new one is finished and has been checked
	fs::remove(temp);
	{
		SQLite::Database output(to_utf8(temp), SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE);
		copy_database(output, snapshot);

		// a single file that can be opened from a read only folder
		output.exec("PRAGMA journal_mode=DELETE;");
	}
	check(temp);
	fs::rename(temp, file);
}

fs::path backup::write(SQLite::Database& snapshot, const fs::path& folder, const std::string& name, std::chrono::year_month_day date)
{
	const fs::path file = folder / file_name(name, date);

	write_file(snapshot, file);
	delete_expired(folder, name);

	return file;
}

void backup::copy(const fs::path& file, const fs::path& folder, const std::string& name)
{
	// don't create it. if a drive isn't connected this could create a folder where the drive should be
	if (!fs::is_directory(folder))
	{
		throw std::runtime_error("The folder is not available.");
	}

	const fs::path destination = folder / file.filename();
	const fs::path temp = with_suffix(destination, ".tmp");

	fs::copy_file(file, temp, fs::copy_options::overwrite_existing);

	if (!same_contents(file, temp))
	{
		throw std::runtime_error("The copy does not match the original.");
	}
	fs::rename(temp, destination);

	delete_expired(folder, name);
}

void backup::check(const fs::path& file)
{
	SQLite::Database database(to_utf8(file), SQLite::OPEN_READONLY);

	SQLite::Statement query(database, "PRAGMA quick_check;");

	if (!query.executeStep() || query.getColumn(0).getString() != "ok")
	{
		throw std::runtime_error("The database is damaged.");
	}
	if (!database.tableExists("tasks") || !database.tableExists("timeEntrySession"))
	{
		throw std::runtime_error("This is not a Task Glacier database.");
	}
}

fs::path backup::restore(const fs::path& backup, const fs::path& database)
{
	const fs::path temp = with_suffix(database, ".restore");

	// check the copy, it's the file that will be used
	fs::copy_file(backup, temp, fs::copy_options::overwrite_existing);
	check(temp);

	const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::current_zone()->to_local(std::chrono::system_clock::now()));

	fs::path previous = database;
	previous.replace_filename(database.stem());
	previous += std::format("-replaced-{:%Y-%m-%d-%H%M%S}", now);
	previous += database.extension();

	if (fs::exists(database))
	{
		// SQLite needs these to still have the same name as the database. they only exist if it wasn't closed normally
		for (const char* suffix : { "-wal", "-shm" })
		{
			if (fs::exists(with_suffix(database, suffix)))
			{
				fs::rename(with_suffix(database, suffix), with_suffix(previous, suffix));
			}
		}
		fs::rename(database, previous);
	}
	fs::rename(temp, database);

	return previous;
}
