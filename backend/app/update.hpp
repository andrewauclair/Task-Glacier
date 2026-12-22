#pragma once

#include <array>
#include <compare>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

/**
 * An update is a new exe that replaces the one that's running. Windows doesn't allow a running exe to be changed or deleted,
 * but it can be renamed.
 *
 * Doesn't depend on the UI. The functions that use files throw when something goes wrong.
 */
namespace update
{
	struct Version
	{
		std::array<int, 3> numbers{};

		auto operator<=>(const Version&) const = default;

		std::string text() const;

		// Reads "0.16.0" and "v0.16.0". Anything after the numbers is ignored, development builds are "0.16.0-12-g1234567".
		static std::optional<Version> parse(std::string_view text);
	};

	// the version of this application, empty if it was built without any tags
	std::optional<Version> current_version();

	struct Release
	{
		Version version;
		std::string url; // of the exe
		std::string sha256; // empty if it isn't known
		std::uint64_t size = 0;
	};

	// Reads the latest release from GitHub. Empty if it doesn't have an exe, it might still be building.
	std::optional<Release> parse_release(const std::string& json);

	// "task-glacier-0.16.0.exe", also if a browser has added something to the end of the name
	std::optional<Version> version_from_file_name(std::string_view name);

	struct File
	{
		Version version;
		std::filesystem::path path;
		std::string sha256; // empty if it isn't known
	};

	// the newest version in the folder
	std::optional<File> find_in_folder(const std::filesystem::path& folder);

	std::string sha256(const std::filesystem::path& file);

	// Where the new exe goes while it's being checked, and where the current one goes when it's replaced. Next to the current
	// exe, because a file can only be renamed on the same drive.
	std::filesystem::path new_file(const std::filesystem::path& exe);
	std::filesystem::path old_file(const std::filesystem::path& exe);

	// Replace the exe with the new file. Nothing has changed if it throws.
	void install(const std::filesystem::path& exe);

	// put the previous exe back
	void undo(const std::filesystem::path& exe);
}
