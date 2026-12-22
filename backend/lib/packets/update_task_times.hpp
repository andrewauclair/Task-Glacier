#pragma once

#include "request.hpp"
#include "task_id.hpp"
#include "task_times.hpp"
#include "time_category.hpp"
#include "time_entry.hpp"

#include <cassert>

using namespace std::chrono_literals;

struct UpdateTaskTimesMessage : RequestMessage
{
	TaskID taskID;
	std::int32_t sessionIndex = 0; // used for edit/remove
	std::chrono::milliseconds start = std::chrono::milliseconds(0);
	std::optional<std::chrono::milliseconds> stop;

	bool checkForOverlaps = false; // tells the server to check for overlaps and not apply the change

	// time entry for the session, used for add/edit. when empty, a new session is filled in from the task and an edited session is left alone
	std::vector<TimeEntry> timeEntry;

	UpdateTaskTimesMessage(PacketType type, RequestID requestID, TaskID taskID, std::chrono::milliseconds start, std::optional<std::chrono::milliseconds> stop) : RequestMessage(type, requestID), taskID(taskID), start(start), stop(stop)
	{
		assert(type == PacketType::ADD_TASK_SESSION || type == PacketType::EDIT_TASK_SESSION || type == PacketType::REMOVE_TASK_SESSION);
	}

	std::vector<std::byte> pack() const;
	static std::expected<UpdateTaskTimesMessage, UnpackError> unpack(std::span<const std::byte> data, const TimeCategories& time_categories);

	std::ostream& print(std::ostream& out) const override
	{
		out << "UpdateTaskTimesMessage { ";
		RequestMessage::print(out);
		out << ", taskID: " << taskID._val << ", sessionIndex: " << sessionIndex << ", start: " << format_time(start);
		out << ", stop: " << (stop.has_value() ? format_time(stop.value()) : "nullopt") << ", checkForOverlaps: " << checkForOverlaps << ", timeEntry: [ ";
		for (auto&& entry : timeEntry)
		{
			out << entry << ", ";
		}
		out << "] }";
		return out;
	}
};
