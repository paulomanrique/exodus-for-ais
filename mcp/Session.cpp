#include "Session.h"
#include "TextCodec.h"
#include "HeadlessHost.h"
#include "HeadlessHostConfig.h"
#include "StaticDeviceRegistry.h"
#include "StaticExtensionRegistry.h"
#include "System.h"
#include "Processor/Processor.pkg"
#include "WindowsSupport/WindowsSupport.pkg"
#include <list>

namespace ExodusMcp {

namespace {

// The NTSC Mega Drive refreshes at roughly 59.92Hz, and system time is in nanoseconds.
// This matches the figure exodus-probe uses, so that a frame means the same thing in both
// tools. The emulation core itself has no notion of a frame at this level.
const double FrameTimeInNanoseconds = 1000000000.0 / 59.922751;

// A bound on a single step request. A step is synchronous, so an unbounded frame count
// would wedge the daemon with no way for the client to intervene. The limit is generous
// enough for any realistic analysis run and small enough to stay interruptible in
// practice.
const unsigned int MaximumStepFrames = 100000;
const unsigned int MaximumDeviceSteps = 1000000;

} // namespace

//----------------------------------------------------------------------------------------------------------------------
// Constructors
//----------------------------------------------------------------------------------------------------------------------
Session::Session()
:_initialized(false),
 _moduleLoaded(false),
 _emulatedTimeInNanoseconds(0.0),
 _deviceHandles("dev"),
 _breakpointHandles("bp"),
 _watchpointHandles("wp")
{ }

//----------------------------------------------------------------------------------------------------------------------
Session::~Session()
{
	// Stop before anything is destroyed. A detached worker thread still inside the
	// emulation core while the system is being torn down is a use after free.
	if (_system)
	{
		_system->StopSystem();
	}
	Unload();
	if (_host)
	{
		_host->UnbindFromSystem();
	}
}

//----------------------------------------------------------------------------------------------------------------------
// Lifecycle
//----------------------------------------------------------------------------------------------------------------------
bool Session::Initialize(const std::wstring& basePath, bool createMissingDirectories, std::string& errorMessage)
{
	if (_initialized)
	{
		errorMessage = "the session is already initialized";
		return false;
	}

	// This is the startup sequence from host/ExodusProbe.cpp, and the order is forced:
	// System takes the host by reference in its constructor, so the host has to exist
	// first, and BindToSystem closes the loop afterwards.
	HeadlessHostConfig config;
	if (!basePath.empty())
	{
		config.basePath = PathIsRelativePath(basePath)? PathCombinePaths(PathGetCurrentWorkingDirectory(), basePath): basePath;
	}
	config.enableThrottling = false;
	config.createMissingDirectories = createMissingDirectories;
	// A daemon must never start emulating because a module happened to be a program
	// module. Execution begins when a client asks for it and not before.
	config.runWhenProgramModuleLoaded = false;

	_host.reset(new HeadlessHost(config));
	_system.reset(new System(*_host));
	_host->BindToSystem(_system.get());
	_host->ApplyConfigToSystem();

	// Replaces the plugin scan the Windows build performs at startup.
	if (!RegisterStaticDevices(*_system))
	{
		errorMessage = "one or more statically linked devices failed to register";
		return false;
	}

	// The extension half of the same plugin scan. This has to happen before any module is
	// loaded, not lazily when a ROM is first requested: a module which names a global
	// extension is rejected outright if that extension is not registered.
	if (!RegisterStaticExtensions(*_system))
	{
		errorMessage = "one or more statically linked extensions failed to register";
		return false;
	}

	_initialized = true;
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
bool Session::LoadModule(const std::wstring& modulePath, std::string& errorMessage)
{
	if (!_initialized)
	{
		errorMessage = "the session is not initialized";
		return false;
	}

	// Unload anything already present first. This invalidates every handle, which is why
	// it happens before the new module is touched rather than being left to the caller.
	if (_moduleLoaded)
	{
		Unload();
	}

	if (!_host->LoadModuleFromFile(modulePath))
	{
		errorMessage = "failed to load module \"" + ToUtf8(modulePath) + "\"; see the event log for the reason";
		return false;
	}

	_moduleLoaded = true;
	_modulePath = modulePath;
	_emulatedTimeInNanoseconds = 0.0;
	BuildDeviceIndex();

	// A module load only raises the initialize flag, and the flag is acted on by the
	// system's own execution thread, which never runs here. ExecuteSystemStep does not
	// check it either, so initializing explicitly is required rather than merely tidy.
	_system->Initialize();

	// Now disarm the pending initialize flag, which System::Initialize does not clear.
	//
	// This matters, and it is not tidiness. The flag is raised by the module load and is
	// cleared in exactly one place: the top of System::ExecuteDeviceStep, which reacts to
	// it by running a full InitializeInternal over every device before it steps. So a
	// client that loads a module, writes a register or a block of memory, and then calls
	// run.step_device has all of that silently reverted to power-on state by the step, with
	// nothing reported. exodus-probe never meets this because it only ever calls
	// ExecuteSystemStep, which does not test the flag.
	//
	// The flag is private to System and this work may not change System, so it is consumed
	// here instead: one device step burns it, and the Initialize that follows puts every
	// device back to the power-on state that step disturbed. What the client gets is a
	// freshly initialized machine with no armed trap in it.
	if (!_devices.empty())
	{
		_system->ExecuteDeviceStep(_devices.front().device);
		_system->Initialize();
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
bool Session::LoadROM(const std::wstring& romFilePath, std::string& errorMessage)
{
	if (!_moduleLoaded)
	{
		errorMessage = "no module is loaded; call session.load_module with a Mega Drive system module such as \"Data/Modules/Sega Mega Drive 1600.xml\" before loading a cartridge into it";
		return false;
	}
	// Loading a cartridge tears the machine down and brings it back up, so it is gated on
	// the same stopped state as everything else that touches device state, rather than
	// silently stopping a run the caller was in the middle of measuring.
	if (!RequireStopped(errorMessage))
	{
		return false;
	}

	std::wstring romErrorMessage;
	if (!LoadROMFileIntoSystem(*_system, romFilePath, romErrorMessage))
	{
		errorMessage = ToUtf8(romErrorMessage);
		return false;
	}

	// The cartridge brought new devices with it, and may have displaced an older cartridge.
	// Reindex before touching a device pointer, since a displaced module's devices are gone.
	RefreshDeviceIndex();

	// Same reasoning as the tail of LoadModule, and for the same flag: the ROM loader calls
	// FlagInitialize before loading the generated module, and nothing in this process ever
	// consumes that flag except the top of ExecuteDeviceStep, which would silently revert a
	// client's first write. Initialize explicitly, burn the flag with one device step, then
	// initialize again to undo what that step disturbed.
	_system->Initialize();
	if (!_devices.empty())
	{
		_system->ExecuteDeviceStep(_devices.front().device);
		_system->Initialize();
	}

	// The 68000 fetches its reset vector out of the cartridge, so the machine that exists
	// now is a different one from a clock's point of view. Time restarts.
	_emulatedTimeInNanoseconds = 0.0;
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
bool Session::Reset(std::string& errorMessage)
{
	if (!_moduleLoaded)
	{
		errorMessage = "no module is loaded";
		return false;
	}
	Stop();
	_system->Initialize();
	_emulatedTimeInNanoseconds = 0.0;
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
void Session::Unload()
{
	if (!_initialized)
	{
		return;
	}
	Stop();
	if (_moduleLoaded)
	{
		_system->UnloadAllModules();
	}
	// Every handle refers into objects that have just ceased to exist. Clearing them means
	// a handle held by a client fails to resolve rather than dereferencing freed memory.
	ClearHandles();
	_devices.clear();
	_moduleLoaded = false;
	_modulePath.clear();
	_emulatedTimeInNanoseconds = 0.0;
}

//----------------------------------------------------------------------------------------------------------------------
// Run state
//----------------------------------------------------------------------------------------------------------------------
Session::RunState Session::GetRunState() const
{
	if (!_moduleLoaded)
	{
		return RunState::NoModule;
	}
	// Derived, never cached. A breakpoint stops the system by calling FlagStopSystem from
	// inside the emulation core, and nothing notifies the daemon; a cached flag would go
	// on claiming the system was running after it had halted at a breakpoint, which is
	// precisely the moment a caller wants to read state.
	return _system->SystemRunning()? RunState::Running: RunState::Stopped;
}

//----------------------------------------------------------------------------------------------------------------------
std::string Session::RunStateName(RunState runState)
{
	switch (runState)
	{
	case RunState::NoModule: return "no_module";
	case RunState::Stopped:  return "stopped";
	case RunState::Running:  return "running";
	}
	return "unknown";
}

//----------------------------------------------------------------------------------------------------------------------
bool Session::RequireStopped(std::string& errorMessage) const
{
	switch (GetRunState())
	{
	case RunState::NoModule:
		errorMessage = "no module is loaded; call session.load_module first";
		return false;
	case RunState::Running:
		errorMessage = "the emulation core is running, so device state would be read mid-timeslice and torn; call run.stop first";
		return false;
	case RunState::Stopped:
		return true;
	}
	errorMessage = "the session is in an unknown run state";
	return false;
}

//----------------------------------------------------------------------------------------------------------------------
bool Session::StepFrames(unsigned int frameCount, std::string& errorMessage)
{
	if (!_moduleLoaded)
	{
		errorMessage = "no module is loaded; call session.load_module first";
		return false;
	}
	if (frameCount > MaximumStepFrames)
	{
		errorMessage = "frame count exceeds the per-request limit of " + std::to_string(MaximumStepFrames);
		return false;
	}

	// ExecuteSystemStep calls StopSystem() on entry, so this is safe to call from the
	// running state as well, and returns with the machine halted either way.
	for (unsigned int frameNo = 0; frameNo < frameCount; ++frameNo)
	{
		_system->ExecuteSystemStep(FrameTimeInNanoseconds);
		_emulatedTimeInNanoseconds += FrameTimeInNanoseconds;
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
bool Session::StepDevice(const DeviceEntry& deviceEntry, unsigned int stepCount, std::string& errorMessage)
{
	if (!_moduleLoaded)
	{
		errorMessage = "no module is loaded; call session.load_module first";
		return false;
	}
	if (stepCount > MaximumDeviceSteps)
	{
		errorMessage = "step count exceeds the per-request limit of " + std::to_string(MaximumDeviceSteps);
		return false;
	}

	// ExecuteDeviceStep does not stop the system itself, unlike ExecuteSystemStep, so the
	// stop has to happen here.
	Stop();
	for (unsigned int stepNo = 0; stepNo < stepCount; ++stepNo)
	{
		_system->ExecuteDeviceStep(deviceEntry.device);
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
bool Session::Start(std::string& errorMessage)
{
	if (!_moduleLoaded)
	{
		errorMessage = "no module is loaded; call session.load_module first";
		return false;
	}
	if (_system->SystemRunning())
	{
		return true;
	}
	_system->RunSystem();
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
void Session::Stop()
{
	if (!_moduleLoaded)
	{
		return;
	}
	// StopSystem is a no-op when the system is already halted, including when it halted
	// itself at a breakpoint, so this needs no guard of its own.
	_system->StopSystem();
}

//----------------------------------------------------------------------------------------------------------------------
// Accessors
//----------------------------------------------------------------------------------------------------------------------
bool Session::IsModuleLoaded() const                    { return _moduleLoaded; }
const std::wstring& Session::GetModulePath() const      { return _modulePath; }
double Session::GetEmulatedTimeInNanoseconds() const    { return _emulatedTimeInNanoseconds; }
const std::vector<Session::DeviceEntry>& Session::GetDevices() const { return _devices; }
System* Session::GetSystem() const                      { return _system.get(); }

//----------------------------------------------------------------------------------------------------------------------
// Device index
//----------------------------------------------------------------------------------------------------------------------
void Session::BuildDeviceIndex()
{
	_devices.clear();

	// Marshal::Ret has to be materialized into a real container before it can be walked.
	std::list<IDevice*> loadedDevices = _system->GetLoadedDevices();
	for (IDevice* device : loadedDevices)
	{
		DeviceEntry entry;
		entry.handle = _deviceHandles.Add(device);
		entry.device = device;
		// Processor derives from both Device and GenericAccessBase<IProcessor>, so this is
		// a cross-cast between two unrelated bases rather than a downcast. It yields null
		// for every device that is not a processor, which is how cpu.list is built.
		entry.processor = dynamic_cast<IProcessor*>(device);
		entry.instanceName = device->GetDeviceInstanceName();
		entry.className = device->GetDeviceClassName();
		entry.moduleID = device->GetDeviceModuleID();

		std::wstring displayName;
		if (!_system->GetFullyQualifiedDeviceDisplayName(device, displayName))
		{
			displayName = entry.instanceName;
		}
		entry.displayName = displayName;

		_devices.push_back(entry);
	}
}

//----------------------------------------------------------------------------------------------------------------------
void Session::RefreshDeviceIndex()
{
	// Note which devices were known before, so that handles can be kept for the ones which
	// are still here and released for the ones which are not. This is what makes loading a
	// cartridge into a live session non-destructive to a client's handles, unlike loading a
	// module, which replaces the whole machine.
	std::vector<DeviceEntry> previousDevices = _devices;

	_devices.clear();
	std::list<IDevice*> loadedDevices = _system->GetLoadedDevices();
	for (IDevice* device : loadedDevices)
	{
		DeviceEntry entry;
		// FindHandle returns the handle already issued for this pointer, if there is one.
		// Only a genuinely new device gets a new handle.
		entry.handle = _deviceHandles.FindHandle(device);
		if (entry.handle.empty())
		{
			entry.handle = _deviceHandles.Add(device);
		}
		entry.device = device;
		entry.processor = dynamic_cast<IProcessor*>(device);
		entry.instanceName = device->GetDeviceInstanceName();
		entry.className = device->GetDeviceClassName();
		entry.moduleID = device->GetDeviceModuleID();

		std::wstring displayName;
		if (!_system->GetFullyQualifiedDeviceDisplayName(device, displayName))
		{
			displayName = entry.instanceName;
		}
		entry.displayName = displayName;

		_devices.push_back(entry);
	}

	// Release the handles of devices which are no longer loaded. Their objects have been
	// destroyed, so a handle that still resolved would hand a client a dangling pointer.
	for (const DeviceEntry& previousEntry : previousDevices)
	{
		bool stillLoaded = false;
		for (const DeviceEntry& currentEntry : _devices)
		{
			if (currentEntry.handle == previousEntry.handle)
			{
				stillLoaded = true;
				break;
			}
		}
		if (!stillLoaded)
		{
			_deviceHandles.Release(previousEntry.handle);
		}
	}
}

//----------------------------------------------------------------------------------------------------------------------
void Session::ClearHandles()
{
	_deviceHandles.Clear();
	_breakpointHandles.Clear();
	_watchpointHandles.Clear();
	_breakpointOwners.clear();
	_watchpointOwners.clear();
}

//----------------------------------------------------------------------------------------------------------------------
// Device lookup
//----------------------------------------------------------------------------------------------------------------------
const Session::DeviceEntry* Session::ResolveDevice(const std::string& reference, std::string& errorMessage) const
{
	if (reference.empty())
	{
		errorMessage = "a device handle or name is required";
		return 0;
	}
	if (!_moduleLoaded)
	{
		errorMessage = "no module is loaded; call session.load_module first";
		return 0;
	}

	for (const DeviceEntry& entry : _devices)
	{
		if (entry.handle == reference)
		{
			return &entry;
		}
	}
	// Instance name before class name, because an instance name is unique within a loaded
	// system and a class name is not. In the Mega Drive module the 68000's instance name is
	// "Main 68000" and its class name is "M68000"; a client that has only seen the class
	// name still resolves, but if two devices share a class the first one wins and that is
	// reported below.
	std::wstring wideReference = FromUtf8(reference);
	for (const DeviceEntry& entry : _devices)
	{
		if (entry.instanceName == wideReference)
		{
			return &entry;
		}
	}
	const DeviceEntry* classNameMatch = 0;
	unsigned int classNameMatchCount = 0;
	for (const DeviceEntry& entry : _devices)
	{
		if (entry.className == wideReference)
		{
			if (classNameMatch == 0)
			{
				classNameMatch = &entry;
			}
			++classNameMatchCount;
		}
	}
	if (classNameMatchCount == 1)
	{
		return classNameMatch;
	}
	if (classNameMatchCount > 1)
	{
		errorMessage = "\"" + reference + "\" is a device class name shared by " + std::to_string(classNameMatchCount) + " loaded devices; use an instance name or a handle from session.info";
		return 0;
	}

	errorMessage = "no device matches \"" + reference + "\"; use a handle or an instance name from session.info";
	return 0;
}

//----------------------------------------------------------------------------------------------------------------------
const Session::DeviceEntry* Session::ResolveProcessor(const std::string& reference, std::string& errorMessage) const
{
	const DeviceEntry* entry = ResolveDevice(reference, errorMessage);
	if (entry == 0)
	{
		return 0;
	}
	if (entry->processor == 0)
	{
		errorMessage = "device \"" + reference + "\" is not a processor; use cpu.list to see which devices are";
		return 0;
	}
	return entry;
}

//----------------------------------------------------------------------------------------------------------------------
// Breakpoint and watchpoint handles
//----------------------------------------------------------------------------------------------------------------------
std::string Session::RegisterBreakpoint(const DeviceEntry& deviceEntry, IBreakpoint* breakpoint)
{
	std::string handle = _breakpointHandles.Add(breakpoint);
	BreakpointEntry owner;
	owner.deviceHandle = deviceEntry.handle;
	owner.breakpoint = breakpoint;
	_breakpointOwners[handle] = owner;
	return handle;
}

//----------------------------------------------------------------------------------------------------------------------
std::string Session::RegisterWatchpoint(const DeviceEntry& deviceEntry, IWatchpoint* watchpoint)
{
	std::string handle = _watchpointHandles.Add(watchpoint);
	WatchpointEntry owner;
	owner.deviceHandle = deviceEntry.handle;
	owner.watchpoint = watchpoint;
	_watchpointOwners[handle] = owner;
	return handle;
}

//----------------------------------------------------------------------------------------------------------------------
std::string Session::HandleForBreakpoint(const DeviceEntry& deviceEntry, IBreakpoint* breakpoint)
{
	std::string existingHandle = _breakpointHandles.FindHandle(breakpoint);
	if (!existingHandle.empty())
	{
		return existingHandle;
	}
	return RegisterBreakpoint(deviceEntry, breakpoint);
}

//----------------------------------------------------------------------------------------------------------------------
std::string Session::HandleForWatchpoint(const DeviceEntry& deviceEntry, IWatchpoint* watchpoint)
{
	std::string existingHandle = _watchpointHandles.FindHandle(watchpoint);
	if (!existingHandle.empty())
	{
		return existingHandle;
	}
	return RegisterWatchpoint(deviceEntry, watchpoint);
}

//----------------------------------------------------------------------------------------------------------------------
IBreakpoint* Session::ResolveBreakpoint(const std::string& handle, const DeviceEntry*& deviceEntry, std::string& errorMessage)
{
	deviceEntry = 0;
	IBreakpoint* breakpoint = _breakpointHandles.Resolve(handle);
	std::map<std::string, BreakpointEntry>::const_iterator owner = _breakpointOwners.find(handle);
	if ((breakpoint == 0) || (owner == _breakpointOwners.end()))
	{
		errorMessage = "unknown breakpoint handle \"" + handle + "\"";
		return 0;
	}

	std::string ownerErrorMessage;
	const DeviceEntry* ownerDevice = ResolveDevice(owner->second.deviceHandle, ownerErrorMessage);
	if ((ownerDevice == 0) || (ownerDevice->processor == 0))
	{
		_breakpointHandles.Release(handle);
		_breakpointOwners.erase(handle);
		errorMessage = "breakpoint handle \"" + handle + "\" refers to a device that is no longer loaded";
		return 0;
	}

	// Liveness is re-verified against the processor's own list on every dereference. The
	// core can destroy a breakpoint without telling the daemon; BreakpointDeleteAll is a
	// generic command and is reachable from device.execute_command. Without this check a
	// stale handle would dereference freed memory.
	std::list<IBreakpoint*> breakpointList = ownerDevice->processor->GetBreakpointList();
	bool stillPresent = false;
	for (IBreakpoint* candidate : breakpointList)
	{
		if (candidate == breakpoint)
		{
			stillPresent = true;
			break;
		}
	}
	if (!stillPresent)
	{
		_breakpointHandles.Release(handle);
		_breakpointOwners.erase(handle);
		errorMessage = "breakpoint handle \"" + handle + "\" is stale; the breakpoint was deleted by the emulation core";
		return 0;
	}

	deviceEntry = ownerDevice;
	return breakpoint;
}

//----------------------------------------------------------------------------------------------------------------------
IWatchpoint* Session::ResolveWatchpoint(const std::string& handle, const DeviceEntry*& deviceEntry, std::string& errorMessage)
{
	deviceEntry = 0;
	IWatchpoint* watchpoint = _watchpointHandles.Resolve(handle);
	std::map<std::string, WatchpointEntry>::const_iterator owner = _watchpointOwners.find(handle);
	if ((watchpoint == 0) || (owner == _watchpointOwners.end()))
	{
		errorMessage = "unknown watchpoint handle \"" + handle + "\"";
		return 0;
	}

	std::string ownerErrorMessage;
	const DeviceEntry* ownerDevice = ResolveDevice(owner->second.deviceHandle, ownerErrorMessage);
	if ((ownerDevice == 0) || (ownerDevice->processor == 0))
	{
		_watchpointHandles.Release(handle);
		_watchpointOwners.erase(handle);
		errorMessage = "watchpoint handle \"" + handle + "\" refers to a device that is no longer loaded";
		return 0;
	}

	std::list<IWatchpoint*> watchpointList = ownerDevice->processor->GetWatchpointList();
	bool stillPresent = false;
	for (IWatchpoint* candidate : watchpointList)
	{
		if (candidate == watchpoint)
		{
			stillPresent = true;
			break;
		}
	}
	if (!stillPresent)
	{
		_watchpointHandles.Release(handle);
		_watchpointOwners.erase(handle);
		errorMessage = "watchpoint handle \"" + handle + "\" is stale; the watchpoint was deleted by the emulation core";
		return 0;
	}

	deviceEntry = ownerDevice;
	return watchpoint;
}

//----------------------------------------------------------------------------------------------------------------------
void Session::ReleaseBreakpoint(const std::string& handle)
{
	_breakpointHandles.Release(handle);
	_breakpointOwners.erase(handle);
}

//----------------------------------------------------------------------------------------------------------------------
void Session::ReleaseWatchpoint(const std::string& handle)
{
	_watchpointHandles.Release(handle);
	_watchpointOwners.erase(handle);
}

//----------------------------------------------------------------------------------------------------------------------
// Event log
//----------------------------------------------------------------------------------------------------------------------
Json Session::DrainEventLog()
{
	Json entries = Json::MakeArray();
	if (!_initialized)
	{
		return entries;
	}

	std::vector<ISystemGUIInterface::SystemLogEntry> eventLog = _system->GetEventLog();
	for (const ISystemGUIInterface::SystemLogEntry& logEntry : eventLog)
	{
		Json entry = Json::MakeObject();
		entry.Set("level", ToUtf8(logEntry.eventLevelString));
		entry.Set("source", ToUtf8(logEntry.source));
		entry.Set("text", ToUtf8(logEntry.text));
		entry.Set("is_error", logEntry.eventLevel == ILogEntry::EventLevel::Error);
		entries.Push(entry);
	}
	_system->ClearEventLog();
	return entries;
}

} // namespace ExodusMcp
