extern "C" 
{
	#include <ev.h>
}

#include <TCP.hpp>
#include <UDP.hpp>

#include <algorithm>

template<typename Protocol>
class Event
{
public:
	explicit Event(const char* host, uint16_t port) : loop_(EV_DEFAULT), proto_(host, port)
	{
		{
			int opt = 1;
			int flags = fcntl(STDIN_FILENO, F_GETFL, 0);
			if (flags < 0) 
			{
				char msg[1024];
				int len = snprintf(msg, sizeof(msg), "f_getfl error: %s\n", strerror(errno));
    			throw std::runtime_error(msg);
			}
			fcntl(STDIN_FILENO, F_SETFL, flags | O_NONBLOCK);
		}
		
		std::memset(&stdin_watcher_, 0, sizeof(stdin_watcher_));
		ev_io_init(&stdin_watcher_, &stdin_cb, STDIN_FILENO, EV_READ);
		stdin_watcher_.data = this;
		ev_io_start(loop_, &stdin_watcher_);
		proto_.start(loop_);
	}

	void run() 
	{
		ev_run(loop_, 0);
	}

	void stop() noexcept
	{
		if (not loop_) 
			return;
		
		ev_io_stop(loop_, &stdin_watcher_);
		proto_.stop(loop_);

		ev_break(loop_, EVBREAK_ALL);
		loop_ = nullptr;
	}

	~Event() 
	{
		stop();
	}

	Event(const Event&) = delete;
	Event& operator=(const Event&) = delete;

	Event(Event&&) = delete;
	Event& operator=(Event&&) = delete;

private:
	struct ev_loop* loop_ = nullptr;
	ev_io stdin_watcher_;
	std::vector<char> line_buffer_;

	Protocol proto_;

	static void stdin_cb(struct ev_loop* loop, struct ev_io* watcher, int revents) noexcept 
	{
		auto* client = static_cast<Event*>(watcher->data);

		char buffer[1024];

		while(true) 
		{
			ssize_t n = read(STDIN_FILENO, buffer, sizeof(buffer));

			if (n > 0) 
			{
				client->line_buffer_.insert(client->line_buffer_.end(), buffer, buffer + n);
				while (true) 
				{
					auto it = std::find(client->line_buffer_.begin(), client->line_buffer_.end(), '\n');

					if (it == client->line_buffer_.end())
						break;
					
					auto line_end = it + 1;

					client->proto_.send(loop, client->line_buffer_.data(), line_end - client->line_buffer_.begin());
					client->line_buffer_.erase(client->line_buffer_.begin(), line_end);
				}
				continue;
			}

			if (n == 0) 
			{
				ev_io_stop(loop, &client->stdin_watcher_);
				return;
			}

			if (errno == EAGAIN or errno == EWOULDBLOCK)
				return;
			
			ev_io_stop(loop, &client->stdin_watcher_);
			return;
		}
	}
};

int main() 
{
	auto client = std::unique_ptr<Event<UDP>>(new Event<UDP>("192.168.0.175", 60002));
	
	client->run();
}