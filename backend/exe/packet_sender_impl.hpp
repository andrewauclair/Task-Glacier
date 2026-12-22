#pragma once

#include "packet_sender.hpp"

#include <sockpp/tcp_acceptor.h>

#include <chrono>
#include <fstream>
#include <iostream>
#include <span>
#include <sstream>

extern std::ofstream logfile;

struct PacketSenderImpl : PacketSender
{
	sockpp::tcp_socket* socket;

	PacketSenderImpl(sockpp::tcp_socket* socket) : socket(socket) {}

protected:
	void write(std::vector<std::unique_ptr<Message>> messages) override
	{
		static constexpr std::size_t CHUNK_SIZE = 64 * 1024;

		const auto time = std::format("[{:%m/%d/%y %H:%M:%S}]", std::chrono::system_clock::now());

		std::vector<std::byte> output;
		std::ostringstream log;

		for (auto&& message : messages)
		{
			log << time << " [TX] " << *message << '\n';

			const auto packed = message->pack();
			output.insert(output.end(), packed.begin(), packed.end());

			if (output.size() >= CHUNK_SIZE)
			{
				socket->write_n(output.data(), output.size());
				output.clear();
			}
		}

		if (!output.empty())
		{
			socket->write_n(output.data(), output.size());
		}

		// log after sending. the client shouldn't have to wait on the console or the disk
		std::cout << log.view();
		logfile << log.view() << std::flush;
	}
};
