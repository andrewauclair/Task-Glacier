#pragma once

#include <wx/timer.h>

#include <chrono>
#include <functional>
#include <future>
#include <thread>
#include <utility>

/**
 * Runs one function at a time on another thread. The result is given to a function on the UI thread.
 *
 * The thread never uses this class and can outlive it. If it's stuck waiting on a network drive then the application can
 * still exit.
 */
template<typename Result>
class Background
{
public:
	Background()
	{
		m_timer.Bind(wxEVT_TIMER, [this](wxTimerEvent&) { check(); });
	}

	bool running() const { return m_result.valid(); }

	// work can't use anything that belongs to the UI thread. it can throw, finished will get the exception from the future
	void run(std::function<Result()> work, std::function<void(std::future<Result>)> finished)
	{
		std::packaged_task<Result()> task(std::move(work));

		m_result = task.get_future();
		m_finished = std::move(finished);

		std::thread(std::move(task)).detach();

		m_timer.Start(100);
	}

	// give it a chance to finish before exiting
	void wait(std::chrono::seconds timeout)
	{
		if (running())
		{
			m_result.wait_for(timeout);
		}
	}

private:
	void check()
	{
		if (running() && m_result.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
		{
			m_timer.Stop();
			// this is ready for more work before the function is called
			std::exchange(m_finished, {})(std::exchange(m_result, {}));
		}
	}

	wxTimer m_timer;
	std::future<Result> m_result;
	std::function<void(std::future<Result>)> m_finished;
};
