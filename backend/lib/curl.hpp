#pragma once

#include <optional>
#include <string>

struct cURL
{
	virtual ~cURL() = default;

	virtual std::optional<std::string> execute_request(const std::string& url) = 0;
};
