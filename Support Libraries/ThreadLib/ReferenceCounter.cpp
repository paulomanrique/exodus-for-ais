#include "ReferenceCounter.h"
#ifndef _WIN32
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <thread>

namespace {
	struct ReferenceCounterLock
	{
		std::atomic_flag value = ATOMIC_FLAG_INIT;
	};

	static const std::size_t ReferenceCounterLockCount = 64;
	ReferenceCounterLock referenceCounterLocks[ReferenceCounterLockCount];

	class ReferenceCounterLockGuard
	{
	public:
		explicit ReferenceCounterLockGuard(volatile ReferenceCounterType& counter)
		:_lock(referenceCounterLocks[(reinterpret_cast<std::uintptr_t>(&counter) / sizeof(counter)) %
			ReferenceCounterLockCount].value)
		{
			while (_lock.test_and_set(std::memory_order_acquire))
			{
				std::this_thread::yield();
			}
		}

		~ReferenceCounterLockGuard()
		{
			_lock.clear(std::memory_order_release);
		}

	private:
		std::atomic_flag& _lock;
	};
}
#endif

//----------------------------------------------------------------------------------------------------------------------
ReferenceCounterType ReferenceCounterIncrement(volatile ReferenceCounterType& referenceCounter)
{
#ifdef _WIN32
	ReferenceCounterType referenceCounterOriginal;
	ReferenceCounterType referenceCounterModified;
	do
	{
		referenceCounterOriginal = referenceCounter;
		referenceCounterModified = referenceCounterOriginal + 1;
	}
	while (InterlockedCompareExchange(&referenceCounter, referenceCounterModified, referenceCounterOriginal) != referenceCounterOriginal);
	return referenceCounterModified;
#else
	ReferenceCounterLockGuard lock(referenceCounter);
	return ++referenceCounter;
#endif
}

//----------------------------------------------------------------------------------------------------------------------
ReferenceCounterType ReferenceCounterDecrement(volatile ReferenceCounterType& referenceCounter)
{
#ifdef _WIN32
	ReferenceCounterType referenceCounterOriginal;
	ReferenceCounterType referenceCounterModified;
	do
	{
		referenceCounterOriginal = referenceCounter;
		referenceCounterModified = referenceCounterOriginal - 1;
	}
	while (InterlockedCompareExchange(&referenceCounter, referenceCounterModified, referenceCounterOriginal) != referenceCounterOriginal);
	return referenceCounterModified;
#else
	ReferenceCounterLockGuard lock(referenceCounter);
	return --referenceCounter;
#endif
}
