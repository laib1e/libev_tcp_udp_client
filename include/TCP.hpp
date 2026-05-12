#pragma once
#include <vector>
#include <unordered_map>
#include <memory>

#include <sys/socket.h>
#include <arpa/inet.h>
#include <netinet/tcp.h>
#include <fcntl.h>

#include <stdexcept>
#include <cstring>
#include <unistd.h>

#include <FileDescriptor.hpp>

class TCP
{
public:
	explicit TCP(const char* host, uint16_t port) 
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
		int sock = socket(AF_INET, SOCK_STREAM, 0);
		if (sock < 0) throw std::runtime_error("CLIENT INIT ERROR");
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
		
		int connect_result = connect(socket_.get(), (struct sockaddr*)&server_addr_, sizeof(server_addr_));
		if (connect_result == 0) 
		{
			connected_ = true;

			ev_io_init(&read_watcher_, read_server_cb, socket_.get(), EV_READ);
			ev_io_init(&write_watcher_, write_client_cb, socket_.get(), EV_WRITE);
			read_watcher_.data = this;
			write_watcher_.data = this;

			if (out_buffer_offset_ < out_buffer_.size()) 
				ev_io_start(loop, &write_watcher_);

			ev_io_start(loop, &read_watcher_);
			return;
		} 
		
		if (connect_result < 0 and errno == EINPROGRESS) 
		{
			connecting_ = true;
			
			ev_io_init(&read_watcher_, read_server_cb, socket_.get(), EV_READ);
			ev_io_init(&write_watcher_, write_client_cb, socket_.get(), EV_WRITE);
			read_watcher_.data = this;
			write_watcher_.data = this;

			ev_io_start(loop, &write_watcher_);

			return;
		}

		char msg[1024];
		int len = snprintf(msg, sizeof(msg), "error: %s\n", strerror(errno));
		throw std::runtime_error(msg);
	}

	void send(struct ev_loop *loop, const char* data, std::size_t size) 
	{
		out_buffer_.insert(out_buffer_.end(), data, data + size);
		if (connected_ or connecting_)
			ev_io_start(loop, &write_watcher_);
	}

	void stop(struct ev_loop *loop) noexcept 
	{
		if (not loop)
			return;

		ev_io_stop(loop, &read_watcher_);
		ev_io_stop(loop, &write_watcher_);

		out_buffer_.clear();
		out_buffer_offset_ = 0;
		socket_.reset();

		connecting_ = false;
		connected_  = false;
	}

	~TCP() = default;

	TCP(const TCP&) = delete;
	TCP& operator=(const TCP&) = delete;

	TCP(TCP&&) = delete;
	TCP& operator=(TCP&&) = delete;

private:
	Fd socket_;
	sockaddr_in server_addr_;

	ev_io read_watcher_;
	ev_io write_watcher_;

	bool connecting_ = false;
	bool connected_  = false;

	std::vector<char> out_buffer_;
	size_t out_buffer_offset_ = 0;

	static constexpr int MTU = 1400;

	static void read_server_cb(struct ev_loop *loop, struct ev_io *watcher, int revents) noexcept
	{
		auto* client = static_cast<TCP*>(watcher->data);

		while(true) 
		{
			char buffer[MTU];
			ssize_t n = read(client->socket_.get(), buffer, sizeof(buffer));

			if (n > 0) 
			{    
				const char prefix[] = "Server: ";
    			::write(STDOUT_FILENO, prefix, sizeof(prefix) - 1);
				::write(STDOUT_FILENO, buffer, n);
				continue;
			}

			if (n == 0) 
			{
				char msg[] = "Server connection close\n";
    			::write(STDERR_FILENO, msg, sizeof(msg) - 1);

				client->stop(loop);
				ev_break(loop, EVBREAK_ALL);
				return;
			}

			if (errno == EAGAIN or errno == EWOULDBLOCK) 
			{
				return;
			}
			
			client->stop(loop);
			ev_break(loop, EVBREAK_ALL);
			return;
		}
	}

	static void write_client_cb(struct ev_loop *loop, struct ev_io *watcher, int revents) noexcept
	{
		auto* client = static_cast<TCP*>(watcher->data);

		if (client->connecting_) 
		{
			int error = 0;
			socklen_t len = sizeof(error);
			if (getsockopt(client->socket_.get(), SOL_SOCKET, SO_ERROR, &error, &len) < 0) 
			{
				client->stop(loop);
				ev_break(loop, EVBREAK_ALL);
				return;
			}

			if (error != 0) 
			{
				char msg[1024];
				int len = snprintf(msg, sizeof(msg), "error connection: %s\n", strerror(error));
    			::write(STDERR_FILENO, msg, len);

				client->stop(loop);
				ev_break(loop, EVBREAK_ALL);
				return;
			}

			client->connecting_ = false;
			client->connected_ = true;

			ev_io_start(loop, &client->read_watcher_);
		}

		while (client->out_buffer_offset_ < client->out_buffer_.size()) 
		{
			const char* data = client->out_buffer_.data() + client->out_buffer_offset_;
			size_t size = client->out_buffer_.size() - client->out_buffer_offset_;

			ssize_t n = ::send(client->socket_.get(), data, size, MSG_NOSIGNAL);
		
			if (n > 0) 
			{
				client->out_buffer_offset_ += n;
				continue; 
			}

			if (n < 0 and (errno == EAGAIN or errno == EWOULDBLOCK)) 
			{
				return;
			}

			client->stop(loop);
			return;
		}

		client->out_buffer_.clear();
		client->out_buffer_offset_ = 0;
		ev_io_stop(loop, &client->write_watcher_);
	}
};