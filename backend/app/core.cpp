#include "core.hpp"

#include "packets/error.hpp"
#include "packets/request_daily_report.hpp"
#include "packets/request_weekly_report.hpp"
#include "packets/weekly_report.hpp"

#include <iterator>
#include <utility>

void Core::Collector::write(std::vector<std::unique_ptr<Message>> messages)
{
	received.insert(received.end(), std::make_move_iterator(messages.begin()), std::make_move_iterator(messages.end()));
}

Core::Core(const std::string& database_file)
	: m_database(database_file, m_sender),
	m_api(m_clock, m_downloads, m_database, m_sender)
{
}

std::optional<std::string> Core::Downloads::execute_request(const std::string& url)
{
	auto response = responses.find(url);
	return response != responses.end() ? std::optional(response->second) : std::nullopt;
}

std::vector<std::unique_ptr<Message>> Core::process(const Message& message)
{
	m_sender.received.clear();

	try
	{
		m_api.process_packet(message);
	}
	catch (const std::exception& e)
	{
		m_sender.received.push_back(std::make_unique<ErrorMessage>(e.what()));
	}

	return std::exchange(m_sender.received, {});
}

static std::optional<std::string> find_error(const std::vector<std::unique_ptr<Message>>& messages)
{
	for (auto&& message : messages)
	{
		if (auto* failure = dynamic_cast<const FailureResponse*>(message.get()))
		{
			return failure->message;
		}
		if (auto* error = dynamic_cast<const ErrorMessage*>(message.get()))
		{
			return error->message;
		}
	}
	return std::nullopt;
}

std::optional<std::string> Core::request(const Message& message)
{
	const auto error = find_error(process(message));

	// an error could be from the database after the task was already changed, always update
	if (on_change)
	{
		on_change();
	}
	return error;
}

std::optional<std::string> Core::request_all(const std::vector<std::unique_ptr<Message>>& messages)
{
	process(BasicMessage(PacketType::BULK_TASK_UPDATE_START));

	std::optional<std::string> error;

	for (auto&& message : messages)
	{
		// responses are held until the bulk update is finished, this only finds exceptions
		if (const auto result = find_error(process(*message)); result && !error)
		{
			error = result;
		}
	}

	const auto result = request(BasicMessage(PacketType::BULK_TASK_UPDATE_FINISH));

	return error ? error : result;
}

std::vector<std::string> Core::bugzilla_addresses(const Message& message)
{
	if (auto* info = dynamic_cast<const BugzillaInfoMessage*>(&message))
	{
		return m_api.m_bugzilla.addresses(*info);
	}
	if (auto* refresh = dynamic_cast<const RequestMessage*>(&message))
	{
		return m_api.m_bugzilla.addresses(*refresh);
	}
	return {};
}

std::optional<std::string> Core::bugzilla_request(const Message& message, std::map<std::string, std::string> downloads, std::chrono::milliseconds started)
{
	// The next refresh only gets the bugs that have changed since this one. That has to be the time before the downloads were
	// started, or anything that changed during the downloads would be missed.
	m_downloads.responses = std::move(downloads);
	m_clock.time = started;

	const auto error = request(message);

	m_clock.time.reset();
	m_downloads.responses.clear();

	return error;
}

Core::Report Core::daily_report(std::chrono::year_month_day date)
{
	Report report;

	for (auto&& message : process(RequestDailyReportMessage(next_id(), static_cast<unsigned>(date.month()), static_cast<unsigned>(date.day()), static_cast<int>(date.year()))))
	{
		if (auto* result = dynamic_cast<const DailyReportMessage*>(message.get()))
		{
			report.days = { result->report };
			report.time = result->reportTime;
		}
	}
	return report;
}

Core::Report Core::weekly_report(std::chrono::year_month_day first_day)
{
	Report report;

	for (auto&& message : process(RequestWeeklyReportMessage(next_id(), static_cast<unsigned>(first_day.month()), static_cast<unsigned>(first_day.day()), static_cast<int>(first_day.year()))))
	{
		if (auto* result = dynamic_cast<const WeeklyReportMessage*>(message.get()))
		{
			report.days.assign(result->dailyReports.begin(), result->dailyReports.end());
			report.time = result->reportTime;
		}
	}
	return report;
}
