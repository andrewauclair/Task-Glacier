#pragma once

#include "packets/message.hpp"

#include <memory>
#include <utility>
#include <vector>

// Sends messages to the client. While a bulk send is active, messages are queued and then written together when
// the outermost bulk send finishes. Bulk sends can be nested.
struct PacketSender
{
	virtual ~PacketSender() = default;

	void send(std::unique_ptr<Message> message)
	{
		if (m_bulkDepth > 0)
		{
			m_bulkMessages.push_back(std::move(message));
			return;
		}

		std::vector<std::unique_ptr<Message>> messages;
		messages.push_back(std::move(message));
		write(std::move(messages));
	}

	void start_bulk() { ++m_bulkDepth; }

	void finish_bulk()
	{
		if (m_bulkDepth == 0 || --m_bulkDepth > 0)
		{
			return;
		}

		// take the queue before writing it, so that messages can never be sent a second time by a later bulk send
		auto messages = std::exchange(m_bulkMessages, {});

		if (!messages.empty())
		{
			write(std::move(messages));
		}
	}

protected:
	virtual void write(std::vector<std::unique_ptr<Message>> messages) = 0;

private:
	int m_bulkDepth = 0;
	std::vector<std::unique_ptr<Message>> m_bulkMessages;
};

// Bulk send for the lifetime of the object, so that an exception can't leave the sender queueing messages forever
class BulkSend
{
public:
	explicit BulkSend(PacketSender& sender) : m_sender(&sender) { m_sender->start_bulk(); }
	~BulkSend() { m_sender->finish_bulk(); }

	BulkSend(const BulkSend&) = delete;
	BulkSend& operator=(const BulkSend&) = delete;

private:
	PacketSender* m_sender;
};
