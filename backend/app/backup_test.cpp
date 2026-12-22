#include <catch2/catch_all.hpp>

#include "backup.hpp"
#include "core.hpp"

#include <algorithm>
#include <format>
#include <fstream>
#include <iterator>

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace
{
	struct TempFolder
	{
		fs::path path = fs::temp_directory_path() / "task-glacier-backup-test";

		TempFolder()
		{
			fs::remove_all(path);
			fs::create_directories(path);
		}
		~TempFolder()
		{
			std::error_code ignored;
			fs::remove_all(path, ignored);
		}
	};

	std::string read(const fs::path& file)
	{
		std::ifstream input(file, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(input), {});
	}

	std::size_t file_count(const fs::path& folder)
	{
		return std::distance(fs::directory_iterator(folder), fs::directory_iterator());
	}

	void create(Core& core, const std::string& name)
	{
		REQUIRE(!core.request(CreateTaskMessage(NO_PARENT, core.next_id(), name)));
	}
}

TEST_CASE("Backup and Restore", "[app][backup]")
{
	TempFolder temp;
	const fs::path database = temp.path / "test.db3";
	const fs::path local = temp.path / "backups";
	const fs::path second = temp.path / "second";
	const auto day = 2026y / 1 / 5;

	fs::path file;
	{
		Core core(database.string());
		create(core, "a");

		BugzillaInfoMessage info(BugzillaInstanceID(0), "bugs", "http://localhost", "SECRETKEY");
		info.username = "test";
		info.rootTaskID = TaskID(1);
		// there aren't any downloads, but the configuration is still saved
		CHECK(core.bugzilla_request(info, {}, core.now()));
		CHECK(core.bugzilla().at("bugs").bugzillaApiKey == "SECRETKEY");

		file = backup::write(*core.snapshot(), local, "test", day);

		CHECK(file.filename() == "test-2026-01-05.db3");
		CHECK(core.bugzilla().at("bugs").bugzillaApiKey == "SECRETKEY");

		// the backup for the same day is replaced
		create(core, "b");
		CHECK(backup::write(*core.snapshot(), local, "test", day) == file);
		CHECK(file_count(local) == 1);

		// after the backup
		create(core, "c");
	}

	SECTION("The API key is not in the backup")
	{
		CHECK(read(database).find("SECRETKEY") != std::string::npos);
		CHECK(read(file).find("SECRETKEY") == std::string::npos);
	}

	SECTION("Restore")
	{
		const auto previous = backup::restore(file, database);
		{
			Core core(database.string());
			CHECK(core.tasks().find_task(TaskID(2))->m_name == "b");
			CHECK(!core.tasks().find_task(TaskID(3)));
			CHECK(core.bugzilla().at("bugs").bugzillaUsername == "test");
		}
		// nothing is lost
		Core core(previous.string());
		CHECK(core.tasks().find_task(TaskID(3))->m_name == "c");
	}

	SECTION("Restore without a database")
	{
		fs::remove(database);
		backup::restore(file, database);
		CHECK(Core(database.string()).tasks().find_task(TaskID(2)));
	}

	SECTION("A bad backup never replaces the database")
	{
		const std::string before = read(database);

		// a page in the middle of the file
		std::string contents = read(file);
		std::fill_n(contents.begin() + 4096, 4096, 'x');
		std::ofstream(temp.path / "damaged.db3", std::ios::binary) << contents;
		std::ofstream(temp.path / "text.db3") << "This is just some text, it's not a database";
		SQLite::Database((temp.path / "other.db3").string(), SQLite::OPEN_READWRITE | SQLite::OPEN_CREATE).exec("create table other (id integer)");

		for (const char* name : { "damaged.db3", "text.db3", "other.db3", "missing.db3" })
		{
			CHECK_THROWS(backup::restore(temp.path / name, database));
			CHECK(read(database) == before);
		}
	}

	SECTION("Copy")
	{
		// it isn't created, it could be a drive that isn't connected
		CHECK_THROWS(backup::copy(file, second, "test"));
		CHECK(!fs::exists(second));

		fs::create_directory(second);
		backup::copy(file, second, "test");
		backup::copy(file, second, "test");
		CHECK(file_count(second) == 1);
		CHECK(read(second / file.filename()) == read(file));
	}
}

TEST_CASE("Expired Backups", "[app][backup]")
{
	std::vector<std::string> files;

	// every day of 2026
	for (std::chrono::sys_days day = 2026y / 1 / 1; day < std::chrono::sys_days(2027y / 1 / 1); day += std::chrono::days(1))
	{
		files.push_back(backup::file_name("test-PC", day));
	}

	const auto expired = backup::expired(files, "test-PC");
	std::erase_if(files, [&](const std::string& file) { return std::ranges::find(expired, file) != expired.end(); });

	// december 2nd to december 31st, and the last day of all the other months
	CHECK(files.size() == 30 + 11);
	CHECK(files.front() == "test-PC-2026-01-31.db3");
	CHECK(std::ranges::find(files, "test-PC-2026-11-30.db3") != files.end());
	CHECK(std::ranges::find(files, "test-PC-2026-12-02.db3") != files.end());
	CHECK(std::ranges::find(files, "test-PC-2026-12-01.db3") == files.end());

	// never touches anything else, including the backups from another machine
	std::vector<std::string> others;
	for (int i = 0; i < 100; i++)
	{
		others.push_back(std::format("test-OTHER-2025-01-{:02}.db3", i));
		others.push_back(std::format("test-PC-2-2025-01-{:02}.db3", i));
		others.push_back(std::format("test-PC-2025-01-{:02}.txt", i));
		others.push_back(std::format("test-PC-copy{:06}.db3", i));
	}
	CHECK(backup::expired(others, "test-PC").empty());
}

TEST_CASE("Bugzilla Downloads", "[app][bugzilla]")
{
	Core core(":memory:");
	create(core, "root");

	BugzillaInfoMessage info(BugzillaInstanceID(0), "bugs", "http://localhost", "key");
	info.username = "test";
	info.rootTaskID = TaskID(1);

	const auto addresses = core.bugzilla_addresses(info);
	REQUIRE(addresses.size() == 3);
	// finding the addresses doesn't change anything
	CHECK(core.bugzilla().empty());

	const std::string none = R"({ "bugs": [] })";
	const auto bug_response = [](const std::string& summary, const std::string& status) { return R"({ "bugs": [ { "id": 50, "assigned_to": "test", "summary": ")" + summary + R"(", "status": ")" + status + R"(" } ] })"; };

	const auto started = std::chrono::milliseconds(std::chrono::sys_days(2026y / 1 / 5).time_since_epoch()) + 8h;

	// everything that was requested was in the addresses, or this would fail
	CHECK(!core.bugzilla_request(info, { { addresses[0], R"({ "fields": [] })" }, { addresses[1], bug_response("first", "NEW") }, { addresses[2], none } }, started));
	REQUIRE(core.tasks().find_task(TaskID(2)));
	CHECK(core.tasks().find_task(TaskID(2))->m_name == "50 - first");

	const RequestMessage refresh(PacketType::BUGZILLA_REFRESH, core.next_id());
	const auto refresh_addresses = core.bugzilla_addresses(refresh);
	REQUIRE(refresh_addresses.size() == 2);
	// from when the downloads were started, not from when they were finished
	CHECK(refresh_addresses[0].ends_with("&last_change_time=2026-01-05T08:00:00Z"));

	CHECK(core.bugzilla_request(refresh, {}, core.now()) == "Could not connect to Bugzilla.");
	// it tries the same time again
	CHECK(core.bugzilla_addresses(refresh) == refresh_addresses);

	CHECK(!core.bugzilla_request(refresh, { { refresh_addresses[0], bug_response("second", "RESOLVED") }, { refresh_addresses[1], none } }, core.now()));
	CHECK(core.tasks().find_task(TaskID(2))->m_name == "50 - second");
	CHECK(core.tasks().find_task(TaskID(2))->state == TaskState::FINISHED);

	// the clock is only changed during the request
	CHECK(core.now() > started + 24h);
}
