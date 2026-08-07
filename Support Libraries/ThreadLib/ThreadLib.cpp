#include "ThreadLib.h"
#ifdef _WIN32
#include "WindowsSupport/WindowsSupport.pkg"
#else
#include <chrono>
#include <ctime>
#include <pthread.h>
#include <sched.h>
#include <sys/resource.h>
#endif

//----------------------------------------------------------------------------------------------------------------------
void SetCurrentThreadPriority(ThreadPriority priority)
{
#ifdef _WIN32
	int threadPriority = THREAD_PRIORITY_NORMAL;
	switch (priority)
	{
	case THREADPRIORITY_IDLE:
		threadPriority = THREAD_PRIORITY_IDLE;
		break;
	case THREADPRIORITY_LOWEST:
		threadPriority = THREAD_PRIORITY_LOWEST;
		break;
	case THREADPRIORITY_LOW:
		threadPriority = THREAD_PRIORITY_BELOW_NORMAL;
		break;
	case THREADPRIORITY_NORMAL:
		threadPriority = THREAD_PRIORITY_NORMAL;
		break;
	case THREADPRIORITY_HIGH:
		threadPriority = THREAD_PRIORITY_ABOVE_NORMAL;
		break;
	case THREADPRIORITY_HIGHEST:
		threadPriority = THREAD_PRIORITY_HIGHEST;
		break;
	case THREADPRIORITY_CRITICAL:
		threadPriority = THREAD_PRIORITY_TIME_CRITICAL;
		break;
	}
	SetThreadPriority(GetCurrentThread(), threadPriority);
#else
	// SCHED_OTHER, Linux's normal scheduling policy, does not expose a useful
	// sched_priority range. Map non-realtime priorities onto per-thread nice values.
	// Raising priority is best effort and commonly requires CAP_SYS_NICE.
	static const int niceValues[] = { 19, 10, 5, 0, -5, -10, -20 };
	if ((priority >= THREADPRIORITY_IDLE) && (priority <= THREADPRIORITY_CRITICAL))
	{
		(void)setpriority(PRIO_PROCESS, 0, niceValues[priority]);
	}

	// Preserve the current policy while asking pthreads to apply its (typically fixed)
	// priority. Failure is intentionally ignored: this API has no error return and
	// scheduling changes are advisory on Windows as well.
	int policy = SCHED_OTHER;
	sched_param parameters = {};
	if (pthread_getschedparam(pthread_self(), &policy, &parameters) == 0)
	{
		const int minimum = sched_get_priority_min(policy);
		const int maximum = sched_get_priority_max(policy);
		if ((minimum >= 0) && (maximum >= minimum) && (maximum > minimum))
		{
			parameters.sched_priority = minimum +
				((maximum - minimum) * static_cast<int>(priority)) /
				static_cast<int>(THREADPRIORITY_CRITICAL);
			(void)pthread_setschedparam(pthread_self(), policy, &parameters);
		}
	}
#endif
}

//----------------------------------------------------------------------------------------------------------------------
Timestamp GetTimestamp()
{
#ifdef _WIN32
	SYSTEMTIME systemTime;
	GetLocalTime(&systemTime);
	return Timestamp(systemTime);
#else
	const std::chrono::system_clock::time_point now = std::chrono::system_clock::now();
	const std::time_t nowTime = std::chrono::system_clock::to_time_t(now);
	std::tm localTime = {};
	localtime_r(&nowTime, &localTime);

	SYSTEMTIME systemTime = {};
	systemTime.wYear = static_cast<std::uint16_t>(localTime.tm_year + 1900);
	systemTime.wMonth = static_cast<std::uint16_t>(localTime.tm_mon + 1);
	systemTime.wDayOfWeek = static_cast<std::uint16_t>(localTime.tm_wday);
	systemTime.wDay = static_cast<std::uint16_t>(localTime.tm_mday);
	systemTime.wHour = static_cast<std::uint16_t>(localTime.tm_hour);
	systemTime.wMinute = static_cast<std::uint16_t>(localTime.tm_min);
	systemTime.wSecond = static_cast<std::uint16_t>(localTime.tm_sec);
	systemTime.wMilliseconds = static_cast<std::uint16_t>(
		std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000);
	return Timestamp(systemTime);
#endif
}
