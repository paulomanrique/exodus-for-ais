#include "MemoryBarrier.h"
#ifdef _WIN32
#include "WindowsSupport/WindowsSupport.pkg"
#else
#include <atomic>
#endif
//#include <intrin.h>

//----------------------------------------------------------------------------------------------------------------------
void SafeMemoryBarrierRead()
{
#ifdef _WIN32
//	_ReadBarrier();
	MemoryBarrier();
#else
	std::atomic_thread_fence(std::memory_order_acquire);
#endif
}

//----------------------------------------------------------------------------------------------------------------------
void SafeMemoryBarrierWrite()
{
#ifdef _WIN32
//	_WriteBarrier();
	MemoryBarrier();
#else
	std::atomic_thread_fence(std::memory_order_release);
#endif
}

//----------------------------------------------------------------------------------------------------------------------
void SafeMemoryBarrierReadWrite()
{
#ifdef _WIN32
//	_ReadWriteBarrier();
	MemoryBarrier();
#else
	std::atomic_thread_fence(std::memory_order_seq_cst);
#endif
}
