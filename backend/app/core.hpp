#pragma once

#include "api.hpp"
#include "backup.hpp"
#include "database.hpp"
#include "packet_sender.hpp"
#include "packets/failure_response.hpp"

#include <array>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

/**
 * The entire server, without the server.
 *
 * Uses the same API class and messages as the socket server, but the messages are never packed and there's nothing to wait on.
 * Every request is finished by the time the function returns. The UI doesn't need a copy of the tasks, it reads them from here.
 */
class Core
{
public:
	explicit Core(const std::string& database_file);

	// Make a change. Returns the error to display if it failed.
	std::optional<std::string> request(const Message& message);

	// Make several changes that are saved together. Every change is attempted, returns the first error.
	std::optional<std::string> request_all(const std::vector<std::unique_ptr<Message>>& messages);

	struct Report
	{
		std::vector<DailyReport> days;
		std::chrono::milliseconds time{ 0 }; // when the report was created, used as the stop time of the active session
	};

	Report daily_report(std::chrono::year_month_day date);
	Report weekly_report(std::chrono::year_month_day first_day);

	MicroTask& tasks() { return m_api.m_app; }
	const TimeCategories& time_categories() { return m_api.m_app.timeCategories(); }

	const std::map<std::string, BugzillaInstance>& bugzilla() { return m_api.m_bugzilla.instances(); }

	// The Bugzilla messages need responses from Bugzilla. They have to be downloaded before the request, so that it doesn't wait
	// on the network. An address that isn't in the downloads is handled the same way as not being able to connect.
	std::vector<std::string> bugzilla_addresses(const Message& message);
	std::optional<std::string> bugzilla_request(const Message& message, std::map<std::string, std::string> downloads, std::chrono::milliseconds started);

	backup::Snapshot snapshot() { return backup::take_snapshot(m_database.database()); }

	RequestID next_id() { return m_nextRequestID++; }

	std::chrono::milliseconds now() const { return m_clock.now(); }

	// called after anything has changed
	std::function<void()> on_change;

private:
	// collects the messages that would have been sent to the client
	struct Collector : PacketSender
	{
		std::vector<std::unique_ptr<Message>> received;

	protected:
		void write(std::vector<std::unique_ptr<Message>> messages) override;
	};

	struct Downloads : cURL
	{
		std::map<std::string, std::string> responses;

		std::optional<std::string> execute_request(const std::string& url) override;
	};

	struct AdjustableClock : Clock
	{
		std::optional<std::chrono::milliseconds> time;

		std::chrono::milliseconds now() const override { return time ? *time : Clock::now(); }
	};

	std::vector<std::unique_ptr<Message>> process(const Message& message);

	RequestID m_nextRequestID = RequestID(1);
	AdjustableClock m_clock;
	Downloads m_downloads;
	Collector m_sender;
	DatabaseImpl m_database;
	API m_api;
};
