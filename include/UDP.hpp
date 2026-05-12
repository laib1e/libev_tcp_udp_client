#pragma once
#include <vector>
#include <deque>
#include <memory>

#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/udp.h>
#include <fcntl.h>

#include <stdexcept>
#include <cstring>
#include <unistd.h>

#include <FileDescriptor.hpp>

class UDP
{
public:
	explicit UDP(const char* host, uint16_t port)
	{
		std::memset(&read_watcher_, 0, sizeof(read_watcher_));
		std::memset(&write_watcher_, 0, sizeof(write_watcher_));
		std::memset(&server_addr_, 0, sizeof(server_addr_));
		server_addr_.sin_family = AF_INET;
		server_addr_.sin_port = htons(port);
		if (inet_pton(AF_INET, host, &server_addr_.sin_addr) != 1)
		{
			throw std::runtime_error("inet_pton error: invalid IPv4 address");
		}
	}

	void start(struct ev_loop *loop) 
	{
		int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
		if (sock < 0) throw std::runtime_error("SERVER INIT ERROR");
		socket_.reset(sock);
		{
			int opt = 1;
			int flags = fcntl(socket_.get(), F_GETFL, 0);
			if (flags < 0) 
			{
				char msg[1024];
				int len = snprintf(msg, sizeof(msg), "f_getfl error: %s\n", strerror(errno));
    			throw std::runtime_error(msg);
			}
			setsockopt(socket_.get(), SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
			fcntl(socket_.get(), F_SETFL, flags | O_NONBLOCK);
		}

		ev_io_init(&read_watcher_, read_client_cb, socket_.get(), EV_READ);
		ev_io_init(&write_watcher_, write_client_cb, socket_.get(), EV_WRITE);
		read_watcher_.data = this;
		write_watcher_.data = this;
		ev_io_start(loop, &read_watcher_);
	}

	void stop(struct ev_loop *loop) noexcept 
	{
		if (not loop)
			return;

		ev_io_stop(loop, &read_watcher_);
		ev_io_stop(loop, &write_watcher_);
		socket_.reset();
		datagrams.clear();
	}

	void send(struct ev_loop *loop, const char* data, size_t size) 
	{
		if (size > MTU) 
		{
			char msg[] = "error: UDP datagram too large\n";
			::write(STDERR_FILENO, msg, sizeof(msg) - 1);
			return;
		}

		std::vector<char> datagram;
		datagram.insert(datagram.end(), data, data + size);
		datagrams.push_back(std::move(datagram));

		ev_io_start(loop, &write_watcher_);
	}

	~UDP() = default;

	UDP(const UDP&) = delete;
	UDP& operator=(const UDP&) = delete;

	UDP(UDP&&) = delete;
	UDP& operator=(UDP&&) = delete;

private:
	Fd socket_;
	sockaddr_in server_addr_;
	std::deque<std::vector<char>> datagrams;

	static constexpr int MTU = 1400;
	struct ev_io read_watcher_;
	struct ev_io write_watcher_;

	static void read_client_cb(struct ev_loop *loop, struct ev_io *watcher, int revents) noexcept
	{
		auto *client = static_cast<UDP*>(watcher->data);

		while (true)
		{
			char buffer[MTU];

			sockaddr_storage peer;
			socklen_t peer_len = sizeof(peer);

			ssize_t n = recvfrom(client->socket_.get(),
								 buffer, 
								 sizeof(buffer),
								 0,
								 (sockaddr*)&peer,
								 &peer_len);
			
			if (n >= 0) 
			{
				const char prefix[] = "Server: ";
    			::write(STDOUT_FILENO, prefix, sizeof(prefix) - 1);
				::write(STDOUT_FILENO, buffer, n);
				continue;
			}

			if (errno == EAGAIN or errno == EWOULDBLOCK)
				return;

			char msg[] = "error: UDP recvfrom failed\n";
			::write(STDERR_FILENO, msg, sizeof(msg) - 1);

			client->stop(loop);
			ev_break(loop, EVBREAK_ALL);
			return;
		}
	}

	static void write_client_cb(struct ev_loop *loop, struct ev_io *watcher, int revents) noexcept
	{
		auto *client = static_cast<UDP*>(watcher->data);

		while (not client->datagrams.empty())
		{
			std::vector<char> &datagram = client->datagrams.front();

			ssize_t n = sendto(client->socket_.get(), 
							   datagram.data(), 
							   datagram.size(), 0,
							   (const sockaddr*)&client->server_addr_,
							   sizeof(client->server_addr_));
			
			if (n >= 0) 
			{
				client->datagrams.pop_front();
				continue;
			}

			if (errno == EAGAIN or errno == EWOULDBLOCK)
				return;
			
			client->datagrams.pop_front();
		}

		ev_io_stop(loop, &client->write_watcher_);
	}
};