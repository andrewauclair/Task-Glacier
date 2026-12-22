#include "server.hpp"
#include "api.hpp"
#include "curl.hpp"
#include "packet_sender_impl.hpp"
#include "packets/error.hpp"
#include "packets/packet_parser.hpp"

#include <iostream>
#include <cstdlib>
#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <sstream>
#include <thread>

#include <sockpp/tcp_acceptor.h>

#include <curlpp/cURLpp.hpp>
#include <curlpp/Easy.hpp>
#include <curlpp/Options.hpp>

#ifdef _MSC_VER
#include <Windows.h>
#else
#include <netinet/tcp.h>
#endif

std::ofstream logfile;

void log_message(const std::string& message)
{
	const auto text = std::format("[{:%m/%d/%y %H:%M:%S}] {}\n", std::chrono::system_clock::now(), message);

	std::cout << text;

	// always flush. the last few lines before a crash are the ones we need the most
	logfile << text << std::flush;
}

// smallest packet is the length and packet type
constexpr std::uint32_t MIN_PACKET_SIZE = 8;
// nothing we receive should come anywhere close to this. it protects against allocating a garbage length
constexpr std::uint32_t MAX_PACKET_SIZE = 16 * 1024 * 1024;

// returns false when the client has disconnected or the socket has failed
bool read_exact(sockpp::tcp_socket& socket, std::byte* data, std::size_t size)
{
	// read_n returns the number of bytes it managed to read when the client disconnects, NOT an error
	const auto result = socket.read_n(data, size);

	if (result >= 0 && static_cast<std::size_t>(result) == size)
	{
		return true;
	}

	if (result < 0)
	{
		log_message(std::format("Error with socket: {}", socket.last_error_str()));
	}
	return false;
}

inline std::uint32_t read_u32(const std::vector<std::byte>& input, std::size_t index)
{
	std::array<std::byte, 4> bytes;
	std::memcpy(bytes.data(), input.data() + index, 4);
	std::uint32_t t = {};
	std::memcpy(&t, bytes.data(), 4);
	t = std::byteswap(t);
	return t;
}

struct curlpp_ : cURL
{
	// TODO probably return a JSON object
	std::optional<std::string> execute_request(const std::string& url) override
	{
		try {
			curlpp::Easy request;

			std::ostringstream os;
			curlpp::options::WriteStream ws(&os);
			request.setOpt(ws);
			request.setOpt(new curlpp::options::Url(url));
			// requests are made on the only thread we have. never let a dead connection hang the server
			request.setOpt(new curlpp::options::ConnectTimeout(10));
			request.setOpt(new curlpp::options::Timeout(60));
			request.setOpt(new curlpp::options::NoSignal(true));

			request.perform();
			return std::optional<std::string>(os.str());
		}
		catch (const curlpp::LogicError& e)
		{
			log_message("cURL error");
			log_message(e.what());
		}
		catch (const curlpp::RuntimeError& e)
		{
			log_message("cURL error");
			log_message(e.what());
		}
		return std::nullopt;
	}
};

// handle packets until the client disconnects
void run_connection(sockpp::tcp_socket& socket, PacketSender& sender, const Clock& clock, cURL& curl, const std::string& database_file)
{
	DatabaseImpl db(database_file, sender);

	API api(clock, curl, db, sender);

	std::vector<std::byte> input;

	while (true)
	{
		input.resize(4);

		if (!read_exact(socket, input.data(), input.size()))
		{
			return;
		}

		const auto length = read_u32(input, 0);

		if (length < MIN_PACKET_SIZE || length > MAX_PACKET_SIZE)
		{
			// there's no way to find the start of the next packet after this
			throw std::runtime_error(std::format("Received packet with invalid length {}", length));
		}

		input.resize(length);

		if (!read_exact(socket, input.data() + 4, length - 4))
		{
			return;
		}

		// a packet that can't be handled should never take down the server
		try
		{
			const ParseResult result = parse_packet(input, api.m_app.timeCategories());

			if (result.packet)
			{
				std::ostringstream ss;
				ss << "[RX] " << *result.packet;

				log_message(ss.str());

				api.process_packet(*result.packet);
			}
			else
			{
				log_message(std::format("Received packet with unknown type {}", read_u32(input, 4)));
			}
		}
		catch (const std::exception& e)
		{
			log_message(std::format("Failed to process packet with type {}: {}", read_u32(input, 4), e.what()));
			sender.send(std::make_unique<ErrorMessage>(std::format("Server failed to process request: {}", e.what())));
		}
	}
}

/*
* task-glacier 127.0.0.1 5000 /var/lib/task-glacier.db3
*/
int main(int argc, char** argv)
{
	if (argc < 5)
	{
		std::cerr << "task-glacier <ip address> <port> <database> <logfile> <hidden>\n";
		return -1;
	}

	// make sure we aren't starved if the CPU is very busy and the UI sends a request
#ifdef _MSC_VER
	SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
#endif

	// keep the log from the previous run, it's the only record of what happened if the server crashed
	std::error_code ignore;
	std::filesystem::rename(argv[4], std::string(argv[4]) + ".old", ignore);

	logfile = std::ofstream(argv[4]);

	sockpp::initialize();

	curlpp::Cleanup curl_cleanup;
	curlpp_ curl;

	const std::string ip_address = argv[1];

	const int port = std::atoi(argv[2]);

	log_message(std::format("{} {} {} {}", ip_address, port, argv[3], argv[4]));

	bool hidden = argc > 5 && std::string(argv[5]) == "true";

	if (hidden)
	{
#ifdef _MSC_VER
		FreeConsole();
#endif
	}

	auto acceptor = sockpp::acceptor::create(AF_INET);

	// don't let two servers share the port, they would both be writing to the same database.
	// this is why we don't let sockpp open the acceptor, it allows sharing by default
#ifdef _WIN32
	acceptor.set_option(SOL_SOCKET, SO_EXCLUSIVEADDRUSE, 1);
#else
	acceptor.set_option(SOL_SOCKET, SO_REUSEADDR, 1); // on linux this only allows restarting right away
#endif

	if (!acceptor.bind(sockpp::inet_address(ip_address, port)) || !acceptor.listen())
	{
		log_message(std::format("Failed to listen on {}:{}. {}", ip_address, port, acceptor.last_error_str()));
		return -1;
	}

	Clock clock;

	// ctrl-c app to kill it
	while (true)
	{
		sockpp::tcp_socket socket(acceptor.accept());

		if (!socket)
		{
			log_message(std::format("Failed to accept connection. {}", acceptor.last_error_str()));
			std::this_thread::sleep_for(std::chrono::seconds(1));
			continue;
		}

		log_message("Connected");

		// send small packets right away instead of waiting on the client to acknowledge the previous one
		socket.set_option(IPPROTO_TCP, TCP_NODELAY, 1);

		PacketSenderImpl sender{ &socket };

		try
		{
			run_connection(socket, sender, clock, curl, argv[3]);
		}
		catch (const std::exception& e)
		{
			// most likely failed to open or load the database
			log_message(std::format("Connection failed: {}", e.what()));
			sender.send(std::make_unique<ErrorMessage>(std::format("Server error: {}", e.what())));
		}

		log_message("Disconnected");
	}
}
