# Linux support-library portability report

## 1. ThreadLib

Changed files:

- `Support Libraries/ThreadLib/ThreadLib.cpp`
  - Preserved the Win32 implementation under `_WIN32`.
  - Implemented `GetTimestamp()` with `std::chrono::system_clock` and `localtime_r`.
  - Implemented best-effort current-thread priority changes with per-thread nice values and `pthread_setschedparam`. Normal Linux `SCHED_OTHER` has no adjustable scheduler-priority range, and negative nice values generally require `CAP_SYS_NICE`; failures are intentionally ignored because the public function has no error return.
- `Support Libraries/ThreadLib/Timestamp.h`
  - The checked-out header was not platform-neutral as described: its public constructor used Win32 `SYSTEMTIME`. Added a layout-compatible non-Windows `SYSTEMTIME` definition while leaving the constructor signature unchanged.
- `Support Libraries/ThreadLib/MemoryBarrier.cpp`
  - Preserved Win32 `MemoryBarrier()` calls and added acquire, release, and sequentially-consistent `std::atomic_thread_fence` calls for read, write, and read/write barriers respectively.
- `Support Libraries/ThreadLib/ReadWriteLock.h`
- `Support Libraries/ThreadLib/ReadWriteLock.cpp`
  - Replaced Win32 thread IDs with `std::thread::id`.
  - Uses `std::shared_mutex` and `std::condition_variable_any` for portable synchronization while retaining the class's documented recursive read/write locks, read-to-write upgrade behavior, and writer priority. A plain `std::shared_mutex` alone cannot provide those semantics.
  - Initialized the write recursion count and corrected availability checking so a new writer does not overlap active readers.
- `Support Libraries/ThreadLib/ReferenceCounter.h`
- `Support Libraries/ThreadLib/ReferenceCounter.cpp`
  - Preserved `LONG` and `InterlockedCompareExchange` on Windows.
  - Uses fixed-width `std::int32_t` on non-Windows, matching Win32 `LONG` width.
  - Uses a small striped array of `std::atomic_flag` locks on non-Windows so increments/decrements remain atomic without changing the existing `volatile ReferenceCounterType&` public signatures. C++17 has no `std::atomic_ref`; casting an existing non-atomic object to `std::atomic<T>` would be undefined behavior.
- `Support Libraries/ThreadLib/PerformanceTimer.h`
- `Support Libraries/ThreadLib/PerformanceTimer.inl`
  - Preserved the Win32 performance-counter implementation.
  - Added a `std::chrono::steady_clock` timer with `sleep_until` plus a short yield phase on non-Windows, keeping nanosecond input and execute-ahead accounting.
- `Support Libraries/ThreadLib/InterlockedTypes.h`
  - Preserved MSVC intrinsics on Windows and added Clang/GCC atomic builtins on non-Windows for this legacy internal helper API.
- `Support Libraries/ThreadLib/PerformanceMutexReentrant.h`
  - Preserved the Win32 interlocked implementation and uses `std::recursive_mutex` on non-Windows.

Inspected and unchanged because they were already platform-neutral or contain no active implementation: `ThreadLib.h`, `MemoryBarrier.h`, `Timestamp.inl`, `PerformanceLock.h`, `PerformanceMutex.h`, and `PerformanceLockReentrant.h`.

## 2. Stream/File

Changed files:

- `Support Libraries/Stream/File.h`
  - Preserved `HANDLE` on Windows and uses an `int` file descriptor on non-Windows. No public signature changed.
- `Support Libraries/Stream/File.inl`
  - This file contains the inline implementations of `Open`, `Close`, buffering, and unbuffered reads/writes, so it also required changes even though the task named `File.cpp`.
  - Added POSIX `open`, `read`, `write`, `lseek`, `close`, and `ftruncate` paths with `EINTR` handling and UTF-8 conversion for wide filenames.
  - Preserved all Win32 paths under `_WIN32`.
- `Support Libraries/Stream/File.cpp`
  - Added POSIX `fstat` sizing and `lseek` position/seek operations while preserving Win32 behavior.
  - Buffered-but-not-yet-written bytes are included in `Size()` and `GetStreamPos()`.

## 3. AudioStream

Changed files:

- `Support Libraries/AudioStream/AudioStream.h`
- `Support Libraries/AudioStream/AudioStream.inl`
- `Support Libraries/AudioStream/AudioStream.cpp`
  - Preserved the complete Win32 `waveOut` backend under `_WIN32`.
  - Added a silent non-Windows null backend using `std::mutex`.
  - `Open` validates and records the format, `CreateAudioBuffer` returns normal writable buffers, and `PlayBuffer` immediately consumes and deletes submitted buffers. Pending/playing sample counts stay at zero, so callers neither block nor accumulate a playback backlog.
  - ALSA was not implemented, as requested.

## 4. Export shims

Changed files:

- `Devices/M68000/interface.cpp`
- `Devices/Z80/interface.cpp`
- `Devices/315-5313/interface.cpp`
- `Devices/YM2612/interface.cpp`
- `Devices/SN76489/interface.cpp`
- `Devices/Memory/interface.cpp`
- `Devices/MD1600IO/interface.cpp`
- `System/interface.cpp`

Each `EX_DLLINTERFACE` block now uses `EX_EXPORT`, expanding to `__declspec(dllexport)` on Windows and `__attribute__((visibility("default")))` elsewhere. Win32 DLL version-resource lookup remains guarded by `_WIN32`; non-Windows builds pass empty copyright and comments strings.

## Validation

- `clang++ -std=c++17 -pthread -fsyntax-only` passed for all changed ThreadLib `.cpp` files, `AudioStream.cpp`, and `File.cpp` using `-I"Support Libraries"`.
- A focused executable test passed for timestamp formatting, recursive read/write locks, blocking a writer behind a reader, an eight-thread reference-counter stress run, recursive mutexes, null-audio buffer ownership, and buffered POSIX file creation/read/write/seek/size/truncation with a Unicode filename.
- Direct syntax-checking of the eight complete device/system translation units with `EX_DLLINTERFACE` reaches the unported `Support Libraries/WindowsSupport/WindowFunctions.h`, which includes `Windows.h`. That directory is explicitly outside this task and was not modified. The changed export blocks themselves contain no unguarded Win32 types or calls.
- No full-project build was attempted.

## Stubs and unresolved items

- Non-Windows audio output is intentionally the requested silent null backend.
- Linux thread-priority elevation is best effort and may be a no-op when the process lacks permission or the active scheduler exposes no priority range.
- No files under `Support Libraries/WindowsSupport/`, `ExodusSDK/`, `Exodus/`, `Extensions/`, or `Support Libraries/HierarchicalStorage/` were changed. No build files were changed.
