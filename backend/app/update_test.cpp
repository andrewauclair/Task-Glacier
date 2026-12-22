#include <catch2/catch_all.hpp>

#include "update.hpp"

#include <fstream>
#include <iterator>

namespace fs = std::filesystem;
using update::Version;

namespace
{
	struct TempFolder
	{
		fs::path path = fs::temp_directory_path() / "task-glacier-update-test";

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

	fs::path write(const fs::path& file, const std::string& text)
	{
		std::ofstream(file, std::ios::binary) << text;
		return file;
	}

	std::string read(const fs::path& file)
	{
		std::ifstream input(file, std::ios::binary);
		return std::string(std::istreambuf_iterator<char>(input), {});
	}
}

TEST_CASE("Versions", "[app][update]")
{
	CHECK(Version::parse("0.16.0")->text() == "0.16.0");
	CHECK(Version::parse("v1.2.3")->text() == "1.2.3");
	CHECK(Version::parse("0.15.0-12-g2fa712d")->text() == "0.15.0");

	// these are compared as numbers
	CHECK(*Version::parse("0.10.0") > *Version::parse("0.9.0"));
	CHECK(*Version::parse("1.0.0") > *Version::parse("0.99.99"));
	CHECK(*Version::parse("0.15.0-12-g2fa712d") < *Version::parse("0.16.0"));

	// a build without tags only has the hash of the commit, and that can be made of numbers
	for (const char* text : { "", "487a1fc", "4871234", "unknown", "0.16", "1.-2.3", "a.b.c", "0.16." })
	{
		CHECK(!Version::parse(text));
	}
}

TEST_CASE("Release from GitHub", "[app][update]")
{
	const std::string json = R"({ "tag_name": "0.16.0", "assets": [
		{ "name": "Task Glacier.zip", "size": 5, "browser_download_url": "https://a/other", "digest": "sha256:00" },
		{ "name": "task-glacier-0.16.0.exe", "size": 1024, "browser_download_url": "https://a/exe", "digest": "sha256:ABCD" } ] })";

	const auto release = update::parse_release(json);
	REQUIRE(release);
	CHECK(release->version.text() == "0.16.0");
	CHECK(release->url == "https://a/exe");
	CHECK(release->sha256 == "abcd");
	CHECK(release->size == 1024);

	// older releases, and new ones that are still building
	CHECK(!update::parse_release(R"({ "tag_name": "0.15.0", "assets": [] })"));
	// GitHub returns null for files that were uploaded before it had digests
	CHECK(update::parse_release(R"({ "tag_name": "0.16.0", "assets": [ { "name": "task-glacier-0.16.0.exe", "browser_download_url": "https://a", "digest": null } ] })")->sha256.empty());

	CHECK_THROWS_WITH(update::parse_release("<html>This site is blocked</html>"), Catch::Matchers::ContainsSubstring("blocked"));
	CHECK_THROWS_WITH(update::parse_release(R"({ "message": "API rate limit exceeded" })"), "API rate limit exceeded");
	CHECK_THROWS(update::parse_release("[]"));
	CHECK_THROWS(update::parse_release(""));
}

TEST_CASE("Update files", "[app][update]")
{
	TempFolder temp;

	SECTION("SHA-256")
	{
		CHECK(update::sha256(write(temp.path / "a", "")) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
		CHECK(update::sha256(write(temp.path / "a", "abc")) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
		// the length doesn't fit in the first block
		CHECK(update::sha256(write(temp.path / "a", "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq")) == "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
		// larger than the buffer
		CHECK(update::sha256(write(temp.path / "a", std::string(1000000, 'a'))) == "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
		CHECK_THROWS(update::sha256(temp.path / "missing"));
	}

	SECTION("Find in folder")
	{
		CHECK(!update::find_in_folder(temp.path));

		for (const char* name : { "task-glacier-0.9.0.exe", "Task-Glacier-0.16.0 (1).EXE", "task-glacier-0.10.0.exe", "task-glacier-9.0.0.zip", "task-glacier-9.0.0.exe.crdownload", "task-glacier-app.exe", "other-9.0.0.exe" })
		{
			write(temp.path / name, name);
		}
		fs::create_directory(temp.path / "task-glacier-9.0.0.exe");

		const auto file = update::find_in_folder(temp.path);
		REQUIRE(file);
		CHECK(file->version.text() == "0.16.0");
		CHECK(read(file->path) == "Task-Glacier-0.16.0 (1).EXE");

		CHECK_THROWS(update::find_in_folder(temp.path / "missing"));
	}

	SECTION("Install")
	{
		const auto exe = write(temp.path / "app.exe", "current");

		CHECK(update::new_file(exe).filename() == "app.new.exe");
		CHECK(update::old_file(exe).filename() == "app.old.exe");

		// there isn't a new file
		CHECK_THROWS(update::install(exe));
		CHECK(read(exe) == "current");

		write(update::new_file(exe), "new");
		write(update::old_file(exe), "from the last update");

		update::install(exe);
		CHECK(read(exe) == "new");
		CHECK(read(update::old_file(exe)) == "current");
		CHECK(!fs::exists(update::new_file(exe)));

		update::undo(exe);
		CHECK(read(exe) == "current");
	}
}
