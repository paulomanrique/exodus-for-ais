#ifndef __MCP_SESSION_H__
#define __MCP_SESSION_H__
#include "HandleTable.h"
#include "Json.h"
#include <map>
#include <memory>
#include <string>
#include <vector>

class HeadlessHost;
class System;
class IDevice;
class IProcessor;
class IBreakpoint;
class IWatchpoint;

namespace ExodusMcp {

// The emulator, and everything the daemon knows about it.
//
//
// THE RUN/STOP MODEL
//
// Reading device state while the emulation core is running returns torn data: the worker
// thread is midway through a timeslice, registers are being written, and the rollback
// machinery may be about to undo what was just read. So the daemon has an explicit state
// machine, and every tool that touches device state is gated on it.
//
//   no_module  Nothing is loaded. Only session.load_module does anything.
//   stopped    A module is loaded and no emulation thread is running. Every register,
//              memory location, breakpoint and trace entry is coherent. This is the only
//              state in which state-reading and state-writing tools operate.
//   running    A free-running worker thread is inside the emulation core. Device state is
//              being mutated concurrently and is not safe to read.
//
// The state is derived from System::SystemRunning() on every query rather than cached,
// because the core can leave the running state on its own: a breakpoint calls
// FlagStopSystem, the worker thread unwinds, and nobody tells the daemon. A cached flag
// would claim the system was still running after it had stopped at exactly the moment the
// caller most wants to inspect it.
//
// Stepping and free-running are mutually exclusive control paths, and the SDK enforces it
// rather than merely preferring it: System::ExecuteSystemStep calls StopSystem() on entry.
// A step therefore always begins from a halted machine and returns to one, whatever the
// state was before. run.step_frames and run.step_device are consequently synchronous, and
// leave the session in stopped.
//
// The gate is RequireStopped. When the session is running it returns an error naming
// run.stop rather than quietly stopping the system first. That is deliberate: a hidden
// stop would perturb the timing of a cycle-accurate machine underneath a caller who was
// measuring it, and silently produce a different run from the one they asked for. The
// caller is told what happened and decides.
//
//
// THREADING
//
// The daemon dispatches one request at a time on the main thread, so this class needs no
// locking of its own. A long run.step_frames blocks the daemon for its duration; that is
// visible to the caller through the frame count they chose, and is preferable to letting
// requests interleave with a step.
class Session
{
public:
	// Enumerations
	enum class RunState
	{
		NoModule,
		Stopped,
		Running
	};

	// Structures
	// What the daemon knows about one loaded device. Built once at module load, because
	// the device list cannot change while a module is loaded.
	struct DeviceEntry
	{
		std::string handle;
		IDevice* device;
		// Null for a device that is not a processor. Obtained by a cross-cast, since
		// Processor derives from both Device and GenericAccessBase<IProcessor>, which are
		// unrelated bases.
		IProcessor* processor;
		std::wstring instanceName;
		std::wstring className;
		std::wstring displayName;
		unsigned int moduleID;
	};

public:
	// Constructors
	Session();
	~Session();

	// Lifecycle
	// Builds the host and system and registers the statically linked devices. Called once,
	// before any module is loaded.
	bool Initialize(const std::wstring& basePath, bool createMissingDirectories, std::string& errorMessage);
	// Loads a module and brings every device to its power on state. Any module already
	// loaded is unloaded first, which invalidates every outstanding handle.
	bool LoadModule(const std::wstring& modulePath, std::string& errorMessage);
	// Loads a cartridge image into the currently loaded module. The ROM loader extension
	// generates a module definition for the image and loads it into the system's cartridge
	// port, so a Mega Drive system module has to be loaded first; loading a ROM into an
	// empty session fails rather than guessing which system was meant.
	//
	// This brings the whole machine back to its power-on state, since the new cartridge is
	// what the 68000 fetches its reset vector from. Emulated time restarts at zero.
	// Existing device handles are kept for every device that is still loaded, so a handle
	// obtained before the ROM went in still resolves afterwards.
	bool LoadROM(const std::wstring& romFilePath, std::string& errorMessage);
	// Returns every device to its power on state, leaving the module loaded. Device
	// handles survive, because the devices do; breakpoint and watchpoint handles survive
	// too, because the core does not destroy them on initialize.
	bool Reset(std::string& errorMessage);
	// Unloads everything and invalidates every handle.
	void Unload();

	// Run state
	RunState GetRunState() const;
	static std::string RunStateName(RunState runState);
	// The gate every state-touching tool calls first. Returns false and fills errorMessage
	// when the session has no module, or when the emulation core is running.
	bool RequireStopped(std::string& errorMessage) const;
	// Steps the whole system forward by the given number of frames. Synchronous.
	bool StepFrames(unsigned int frameCount, std::string& errorMessage);
	// Steps a single device forward by the given number of device steps. Synchronous.
	bool StepDevice(const DeviceEntry& deviceEntry, unsigned int stepCount, std::string& errorMessage);
	// Starts free-running execution and returns immediately.
	bool Start(std::string& errorMessage);
	// Stops free-running execution and waits for the worker thread to unwind. Idempotent,
	// and safe to call in any state.
	void Stop();

	// Accessors
	bool IsModuleLoaded() const;
	const std::wstring& GetModulePath() const;
	double GetEmulatedTimeInNanoseconds() const;
	const std::vector<DeviceEntry>& GetDevices() const;
	System* GetSystem() const;

	// Device lookup
	// Resolves a device by handle, or by instance name, or by class name, in that order.
	// Accepting a name as well as a handle is a deliberate ergonomic concession: an agent
	// that has just read session.info should not have to thread a handle through every
	// call. Names are matched exactly and case sensitively; the Mega Drive module's 68000
	// has instance name "Main 68000" and class name "M68000", and both resolve.
	const DeviceEntry* ResolveDevice(const std::string& reference, std::string& errorMessage) const;
	// As above, but additionally requires that the device be a processor.
	const DeviceEntry* ResolveProcessor(const std::string& reference, std::string& errorMessage) const;

	// Breakpoint and watchpoint handles
	// Registers a newly created breakpoint and returns its handle.
	std::string RegisterBreakpoint(const DeviceEntry& deviceEntry, IBreakpoint* breakpoint);
	std::string RegisterWatchpoint(const DeviceEntry& deviceEntry, IWatchpoint* watchpoint);
	// Resolves a breakpoint handle. As well as looking the handle up, this re-verifies
	// that the pointer is still present in the processor's own breakpoint list, because
	// the core can delete a breakpoint without telling the daemon: the BreakpointDeleteAll
	// generic command does exactly that, and is reachable from device.execute_command. A
	// handle that fails the check is released and reported as stale rather than
	// dereferenced.
	IBreakpoint* ResolveBreakpoint(const std::string& handle, const DeviceEntry*& deviceEntry, std::string& errorMessage);
	IWatchpoint* ResolveWatchpoint(const std::string& handle, const DeviceEntry*& deviceEntry, std::string& errorMessage);
	// Returns the handle for a breakpoint, registering it if it is not already known. Used
	// when listing, so that a breakpoint created through some other path still gets a
	// stable handle.
	std::string HandleForBreakpoint(const DeviceEntry& deviceEntry, IBreakpoint* breakpoint);
	std::string HandleForWatchpoint(const DeviceEntry& deviceEntry, IWatchpoint* watchpoint);
	// Drops a handle after the underlying object has been deleted.
	void ReleaseBreakpoint(const std::string& handle);
	void ReleaseWatchpoint(const std::string& handle);

	// Event log
	// Returns the emulation core's event log as JSON, and clears it. The log is the only
	// place the core reports a failure that is not signalled by a return value, so tools
	// that can fail inside the core attach it to their response.
	Json DrainEventLog();

private:
	// Builds the device index after a module load.
	void BuildDeviceIndex();
	// Rebuilds the device index in place, after a module has been added to or removed from
	// an already loaded system. Unlike BuildDeviceIndex this reuses the handle already
	// issued for any device that is still present, and releases the handles of devices that
	// have gone, so a client's existing handles survive an operation that only adds devices.
	void RefreshDeviceIndex();
	// Invalidates every handle table. Called whenever the objects the handles refer to
	// cease to exist.
	void ClearHandles();

private:
	struct BreakpointEntry
	{
		std::string deviceHandle;
		IBreakpoint* breakpoint;
	};
	struct WatchpointEntry
	{
		std::string deviceHandle;
		IWatchpoint* watchpoint;
	};

	std::unique_ptr<HeadlessHost> _host;
	std::unique_ptr<System> _system;
	bool _initialized;
	bool _moduleLoaded;
	std::wstring _modulePath;
	double _emulatedTimeInNanoseconds;

	std::vector<DeviceEntry> _devices;
	HandleTable<IDevice> _deviceHandles;
	HandleTable<IBreakpoint> _breakpointHandles;
	HandleTable<IWatchpoint> _watchpointHandles;
	std::map<std::string, BreakpointEntry> _breakpointOwners;
	std::map<std::string, WatchpointEntry> _watchpointOwners;
};

} // namespace ExodusMcp

#endif
