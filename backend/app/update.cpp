#include "update.hpp"

#include <simdjson.h>

#include <algorithm>
#include <bit>
#include <charconv>
#include <format>
#include <fstream>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;

namespace
{
	constexpr std::string_view FILE_PREFIX = "task-glacier-";
	constexpr std::string_view FILE_EXTENSION = ".exe";

	std::string lower(std::string_view text)
	{
		std::string result(text);
		std::transform(result.begin(), result.end(), result.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; });
		return result;
	}

	fs::path with_suffix(const fs::path& exe, const char* suffix)
	{
		fs::path result = exe;
		result.replace_filename(exe.stem());
		result += suffix;
		result += exe.extension();
		return result;
	}

	// https://en.wikipedia.org/wiki/SHA-2#Pseudocode
	class Sha256
	{
	public:
		void add(const unsigned char* data, std::size_t size)
		{
			m_size += size;

			while (size > 0)
			{
				const std::size_t count = std::min(size, m_block.size() - m_used);
				std::copy_n(data, count, m_block.begin() + m_used);

				m_used += count;
				data += count;
				size -= count;

				if (m_used == m_block.size())
				{
					process();
					m_used = 0;
				}
			}
		}

		std::string finish()
		{
			const std::uint64_t bits = m_size * 8;

			const unsigned char end = 0x80;
			const unsigned char zero = 0;
			add(&end, 1);

			while (m_used != m_block.size() - 8)
			{
				add(&zero, 1);
			}

			std::array<unsigned char, 8> length;
			for (int i = 0; i < 8; i++)
			{
				length[i] = static_cast<unsigned char>(bits >> (56 - i * 8));
			}
			add(length.data(), length.size());

			std::string result;
			for (std::uint32_t value : m_hash)
			{
				result += std::format("{:08x}", value);
			}
			return result;
		}

	private:
		void process()
		{
			static constexpr std::array<std::uint32_t, 64> K = {
				0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
				0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
				0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
				0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
				0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
				0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
				0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
				0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };

			std::array<std::uint32_t, 64> w;

			for (int i = 0; i < 16; i++)
			{
				w[i] = std::uint32_t(m_block[i * 4]) << 24 | std::uint32_t(m_block[i * 4 + 1]) << 16 | std::uint32_t(m_block[i * 4 + 2]) << 8 | m_block[i * 4 + 3];
			}
			for (int i = 16; i < 64; i++)
			{
				const std::uint32_t s0 = std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
				const std::uint32_t s1 = std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
				w[i] = w[i - 16] + s0 + w[i - 7] + s1;
			}

			auto [a, b, c, d, e, f, g, h] = m_hash;

			for (int i = 0; i < 64; i++)
			{
				const std::uint32_t s1 = std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25);
				const std::uint32_t t1 = h + s1 + ((e & f) ^ (~e & g)) + K[i] + w[i];
				const std::uint32_t s0 = std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22);
				const std::uint32_t t2 = s0 + ((a & b) ^ (a & c) ^ (b & c));

				h = g;
				g = f;
				f = e;
				e = d + t1;
				d = c;
				c = b;
				b = a;
				a = t1 + t2;
			}

			const std::array<std::uint32_t, 8> result = { a, b, c, d, e, f, g, h };
			for (int i = 0; i < 8; i++)
			{
				m_hash[i] += result[i];
			}
		}

		std::array<std::uint32_t, 8> m_hash = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
		std::array<unsigned char, 64> m_block{};
		std::size_t m_used = 0;
		std::uint64_t m_size = 0;
	};
}

std::string update::Version::text() const
{
	return std::format("{}.{}.{}", numbers[0], numbers[1], numbers[2]);
}

std::optional<update::Version> update::Version::parse(std::string_view text)
{
	if (text.starts_with('v'))
	{
		text.remove_prefix(1);
	}

	Version version;
	const char* position = text.data();
	const char* const end = text.data() + text.size();

	for (std::size_t i = 0; i < version.numbers.size(); i++)
	{
		if (i > 0)
		{
			if (position == end || *position != '.')
			{
				return std::nullopt;
			}
			position++;
		}

		const auto result = std::from_chars(position, end, version.numbers[i]);

		if (result.ec != std::errc() || version.numbers[i] < 0)
		{
			return std::nullopt;
		}
		position = result.ptr;
	}
	return version;
}

std::optional<update::Version> update::current_version()
{
	return Version::parse(APP_VERSION);
}

std::optional<update::Release> update::parse_release(const std::string& json)
{
	simdjson::dom::parser parser;
	simdjson::dom::element doc;

	if (parser.parse(simdjson::padded_string(json)).get(doc) != simdjson::SUCCESS)
	{
		throw std::runtime_error("GitHub did not respond with JSON. It might be blocked.");
	}

	std::string_view tag;

	if (doc["tag_name"].get(tag) != simdjson::SUCCESS)
	{
		// { "message": "API rate limit exceeded..." }
		std::string_view message;
		throw std::runtime_error(doc["message"].get(message) == simdjson::SUCCESS ? std::string(message) : "GitHub did not return a release.");
	}

	const auto version = Version::parse(tag);
	simdjson::dom::array assets;

	if (!version || doc["assets"].get(assets) != simdjson::SUCCESS)
	{
		return std::nullopt;
	}

	for (simdjson::dom::element asset : assets)
	{
		std::string_view name;
		std::string_view url;

		if (asset["name"].get(name) == simdjson::SUCCESS && asset["browser_download_url"].get(url) == simdjson::SUCCESS && version_from_file_name(name) == version)
		{
			Release release{ *version, std::string(url), {}, 0 };

			std::string_view digest;
			if (asset["digest"].get(digest) == simdjson::SUCCESS && digest.starts_with("sha256:"))
			{
				release.sha256 = lower(digest.substr(std::string_view("sha256:").size()));
			}
			if (asset["size"].get(release.size) != simdjson::SUCCESS)
			{
				release.size = 0;
			}
			return release;
		}
	}
	return std::nullopt;
}

std::optional<update::Version> update::version_from_file_name(std::string_view name)
{
	const std::string file = lower(name);

	if (!file.starts_with(FILE_PREFIX) || !file.ends_with(FILE_EXTENSION))
	{
		return std::nullopt;
	}
	return Version::parse(std::string_view(file).substr(FILE_PREFIX.size()));
}

std::optional<update::File> update::find_in_folder(const fs::path& folder)
{
	std::optional<File> newest;

	for (auto&& entry : fs::directory_iterator(folder))
	{
		const auto name = entry.path().filename().u8string();
		const auto version = version_from_file_name(std::string(name.begin(), name.end()));

		std::error_code ignored;
		if (version && (!newest || *version > newest->version) && entry.is_regular_file(ignored))
		{
			newest = File{ *version, entry.path(), {} };
		}
	}
	return newest;
}

std::string update::sha256(const fs::path& file)
{
	std::ifstream input(file, std::ios::binary);

	if (!input)
	{
		throw std::runtime_error("The file could not be opened.");
	}

	Sha256 hash;
	std::vector<char> data(65536);

	while (input)
	{
		input.read(data.data(), data.size());
		hash.add(reinterpret_cast<const unsigned char*>(data.data()), static_cast<std::size_t>(input.gcount()));
	}
	return hash.finish();
}

fs::path update::new_file(const fs::path& exe)
{
	return with_suffix(exe, ".new");
}

fs::path update::old_file(const fs::path& exe)
{
	return with_suffix(exe, ".old");
}

void update::install(const fs::path& exe)
{
	// replaces the one from the last update if it's still there
	fs::rename(exe, old_file(exe));

	try
	{
		fs::rename(new_file(exe), exe);
	}
	catch (...)
	{
		fs::rename(old_file(exe), exe);
		throw;
	}
}

void update::undo(const fs::path& exe)
{
	// the current exe is the new one, it was never started
	fs::rename(exe, new_file(exe));
	fs::rename(old_file(exe), exe);
}
