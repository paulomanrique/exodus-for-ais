#ifndef __PERFORMANCETIMER_H__
#define __PERFORMANCETIMER_H__
#ifdef _WIN32
#include "WindowsSupport/WindowsSupport.pkg"
#else
#include <chrono>
#include <cstdint>
#endif

class PerformanceTimer
{
public:
	// Constructors
	inline PerformanceTimer();

	// Synchronization functions
	inline void Reset();
	inline void Sync(double targetExecutionTime, bool enableSync = true, bool outputTimerDebug = false, double executeAheadTolerance = 0.001);

private:
#ifdef _WIN32
	LARGE_INTEGER _counterFrequency;
	LARGE_INTEGER _executionTimeStart;
	LONGLONG _executionTimeAhead;
#else
	std::chrono::steady_clock::time_point _executionTimeStart;
	std::int64_t _executionTimeAhead;
#endif
};

#include "PerformanceTimer.inl"
#endif
