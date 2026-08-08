#include "Tools.h"
#include "TextCodec.h"
#include "System.h"
#include "Processor/Processor.pkg"
#include <algorithm>
#include <cstdio>

namespace ExodusMcp {

//----------------------------------------------------------------------------------------------------------------------
// Shared helpers
//----------------------------------------------------------------------------------------------------------------------
namespace ToolSupport {

//----------------------------------------------------------------------------------------------------------------------
Json DescribeDevice(const Session::DeviceEntry& deviceEntry)
{
	Json device = Json::MakeObject();
	device.Set("handle", deviceEntry.handle);
	device.Set("instance_name", ToUtf8(deviceEntry.instanceName));
	device.Set("class_name", ToUtf8(deviceEntry.className));
	device.Set("display_name", ToUtf8(deviceEntry.displayName));
	device.Set("module_id", deviceEntry.moduleID);
	device.Set("is_processor", deviceEntry.processor != 0);
	return device;
}

//----------------------------------------------------------------------------------------------------------------------
std::string HexString(unsigned int value, unsigned int charWidth)
{
	if (charWidth == 0)
	{
		charWidth = 1;
	}
	if (charWidth > 8)
	{
		charWidth = 8;
	}
	char formatText[16];
	std::snprintf(formatText, sizeof(formatText), "0x%%0%uX", charWidth);
	char valueText[24];
	std::snprintf(valueText, sizeof(valueText), formatText, value);
	return valueText;
}

//----------------------------------------------------------------------------------------------------------------------
void SetAddress(Json& object, const std::string& name, unsigned int value, unsigned int charWidth)
{
	object.Set(name, value);
	object.Set(name + "_hex", HexString(value, charWidth));
}

//----------------------------------------------------------------------------------------------------------------------
void AttachEventLog(Session& session, Json& result)
{
	Json eventLog = session.DrainEventLog();
	if (eventLog.Size() > 0)
	{
		result.Set("event_log", eventLog);
	}
}

} // namespace ToolSupport

namespace {

//----------------------------------------------------------------------------------------------------------------------
// Builds the block that describes where the session currently stands. Returned by
// session.info, run.status and several other tools, so that a caller never has to guess
// whether the machine is safe to read.
Json DescribeRunState(Session& session)
{
	Json state = Json::MakeObject();
	Session::RunState runState = session.GetRunState();
	state.Set("state", Session::RunStateName(runState));
	state.Set("module_loaded", session.IsModuleLoaded());
	state.Set("state_readable", runState == Session::RunState::Stopped);
	state.Set("emulated_time_ns", session.GetEmulatedTimeInNanoseconds());
	state.Set("emulated_time_s", session.GetEmulatedTimeInNanoseconds() / 1000000000.0);
	return state;
}

//----------------------------------------------------------------------------------------------------------------------
// session.load_module
//----------------------------------------------------------------------------------------------------------------------
Json LoadModule(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();

	std::string modulePath;
	if (!Args::RequireString(arguments, "path", modulePath, errorMessage))
	{
		return result;
	}

	if (!session.LoadModule(FromUtf8(modulePath), errorMessage))
	{
		// The load path reports its reason only through the event log, so it is attached
		// here rather than being lost.
		ToolSupport::AttachEventLog(session, result);
		return result;
	}

	result.Set("path", modulePath);

	Json devices = Json::MakeArray();
	unsigned int processorCount = 0;
	for (const Session::DeviceEntry& deviceEntry : session.GetDevices())
	{
		devices.Push(ToolSupport::DescribeDevice(deviceEntry));
		if (deviceEntry.processor != 0)
		{
			++processorCount;
		}
	}
	result.Set("device_count", (unsigned int)session.GetDevices().size());
	result.Set("processor_count", processorCount);
	result.Set("devices", devices);
	result.Set("run", DescribeRunState(session));
	ToolSupport::AttachEventLog(session, result);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// session.load_rom
//----------------------------------------------------------------------------------------------------------------------
Json LoadROM(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();

	std::string romPath;
	if (!Args::RequireString(arguments, "path", romPath, errorMessage))
	{
		return result;
	}

	// The devices present before the load, so the response can name the ones the cartridge
	// brought with it rather than making the caller diff two device lists by hand.
	std::vector<std::string> previousHandles;
	for (const Session::DeviceEntry& deviceEntry : session.GetDevices())
	{
		previousHandles.push_back(deviceEntry.handle);
	}

	if (!session.LoadROM(FromUtf8(romPath), errorMessage))
	{
		// The loader reports the specifics only through the event log, so it is attached here
		// rather than being lost. This is where a bad header or an unreadable file is named.
		ToolSupport::AttachEventLog(session, result);
		return result;
	}

	result.Set("path", romPath);

	Json devices = Json::MakeArray();
	Json addedDevices = Json::MakeArray();
	for (const Session::DeviceEntry& deviceEntry : session.GetDevices())
	{
		Json device = ToolSupport::DescribeDevice(deviceEntry);
		devices.Push(device);
		if (std::find(previousHandles.begin(), previousHandles.end(), deviceEntry.handle) == previousHandles.end())
		{
			addedDevices.Push(device);
		}
	}
	result.Set("device_count", (unsigned int)session.GetDevices().size());
	result.Set("devices", devices);
	result.Set("added_devices", addedDevices);
	// Handles issued before the cartridge went in still refer to devices which are still
	// loaded, so they keep working. Saying so saves a caller a defensive session.info.
	result.Set("handles_invalidated", false);
	// The 68000 takes its reset vector from the cartridge, so the machine has been returned
	// to power-on and the clock restarted. A caller who had already stepped needs to know.
	result.Set("system_reinitialized", true);
	result.Set("run", DescribeRunState(session));
	ToolSupport::AttachEventLog(session, result);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// session.info
//----------------------------------------------------------------------------------------------------------------------
Json SessionInfo(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	result.Set("run", DescribeRunState(session));

	if (!session.IsModuleLoaded())
	{
		result.Set("modules", Json::MakeArray());
		result.Set("devices", Json::MakeArray());
		return result;
	}

	result.Set("path", ToUtf8(session.GetModulePath()));

	System* system = session.GetSystem();
	Json modules = Json::MakeArray();
	std::list<unsigned int> loadedModuleIDs = system->GetLoadedModuleIDs();
	for (unsigned int moduleID : loadedModuleIDs)
	{
		Json module = Json::MakeObject();
		module.Set("module_id", moduleID);
		std::wstring displayName;
		if (system->GetModuleDisplayName(moduleID, displayName))
		{
			module.Set("display_name", ToUtf8(displayName));
		}
		std::wstring instanceName;
		if (system->GetModuleInstanceName(moduleID, instanceName))
		{
			module.Set("instance_name", ToUtf8(instanceName));
		}
		modules.Push(module);
	}
	result.Set("modules", modules);

	Json devices = Json::MakeArray();
	for (const Session::DeviceEntry& deviceEntry : session.GetDevices())
	{
		devices.Push(ToolSupport::DescribeDevice(deviceEntry));
	}
	result.Set("devices", devices);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// session.reset
//----------------------------------------------------------------------------------------------------------------------
Json SessionReset(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	if (!session.Reset(errorMessage))
	{
		return result;
	}
	// Device, breakpoint and watchpoint handles all survive a reset, because none of the
	// objects they refer to are destroyed by it. Saying so explicitly saves a caller from
	// defensively re-reading session.info.
	result.Set("handles_invalidated", false);
	result.Set("run", DescribeRunState(session));
	ToolSupport::AttachEventLog(session, result);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// session.shutdown
//----------------------------------------------------------------------------------------------------------------------
Json SessionShutdown(Session& session, const Json& arguments, std::string& errorMessage)
{
	session.Unload();
	Json result = Json::MakeObject();
	result.Set("unloaded", true);
	// Everything issued during the session refers into objects that have just been
	// destroyed, so every handle is dead.
	result.Set("handles_invalidated", true);
	result.Set("run", DescribeRunState(session));
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// run.step_frames
//----------------------------------------------------------------------------------------------------------------------
Json RunStepFrames(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();

	unsigned int frameCount = 0;
	if (!Args::OptionalUInt(arguments, "frames", 1, frameCount, errorMessage))
	{
		return result;
	}

	double startTime = session.GetEmulatedTimeInNanoseconds();
	if (!session.StepFrames(frameCount, errorMessage))
	{
		return result;
	}

	result.Set("frames", frameCount);
	result.Set("advanced_ns", session.GetEmulatedTimeInNanoseconds() - startTime);
	result.Set("run", DescribeRunState(session));
	ToolSupport::AttachEventLog(session, result);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// run.step_device
//----------------------------------------------------------------------------------------------------------------------
Json RunStepDevice(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();

	std::string deviceReference;
	if (!Args::RequireString(arguments, "device", deviceReference, errorMessage))
	{
		return result;
	}
	unsigned int stepCount = 0;
	if (!Args::OptionalUInt(arguments, "steps", 1, stepCount, errorMessage))
	{
		return result;
	}

	const Session::DeviceEntry* deviceEntry = session.ResolveDevice(deviceReference, errorMessage);
	if (deviceEntry == 0)
	{
		return result;
	}

	// The PC before and after makes a device step self-describing: for a processor it says
	// exactly how far the step went, which a step count alone does not.
	bool isProcessor = deviceEntry->processor != 0;
	unsigned int startPC = isProcessor? deviceEntry->processor->GetCurrentPC(): 0;

	if (!session.StepDevice(*deviceEntry, stepCount, errorMessage))
	{
		return result;
	}

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("steps", stepCount);
	if (isProcessor)
	{
		unsigned int pcCharWidth = deviceEntry->processor->GetPCCharWidth();
		ToolSupport::SetAddress(result, "pc_before", startPC, pcCharWidth);
		ToolSupport::SetAddress(result, "pc_after", deviceEntry->processor->GetCurrentPC(), pcCharWidth);
	}
	result.Set("run", DescribeRunState(session));
	ToolSupport::AttachEventLog(session, result);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// run.start
//----------------------------------------------------------------------------------------------------------------------
Json RunStart(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	if (!session.Start(errorMessage))
	{
		return result;
	}
	result.Set("run", DescribeRunState(session));
	result.Set("note", "the emulator is free-running; device state cannot be read until run.stop, or until a breakpoint halts it on its own");
	ToolSupport::AttachEventLog(session, result);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// run.stop
//----------------------------------------------------------------------------------------------------------------------
Json RunStop(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	bool wasRunning = session.GetRunState() == Session::RunState::Running;
	session.Stop();
	result.Set("was_running", wasRunning);
	result.Set("run", DescribeRunState(session));
	ToolSupport::AttachEventLog(session, result);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// run.status
//----------------------------------------------------------------------------------------------------------------------
Json RunStatus(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = DescribeRunState(session);

	// A processor's PC is the single most useful thing to see alongside the run state, and
	// it is only meaningful when the machine is halted.
	if (session.GetRunState() == Session::RunState::Stopped)
	{
		Json processors = Json::MakeArray();
		for (const Session::DeviceEntry& deviceEntry : session.GetDevices())
		{
			if (deviceEntry.processor == 0)
			{
				continue;
			}
			Json processor = Json::MakeObject();
			processor.Set("handle", deviceEntry.handle);
			processor.Set("instance_name", ToUtf8(deviceEntry.instanceName));
			ToolSupport::SetAddress(processor, "pc", deviceEntry.processor->GetCurrentPC(), deviceEntry.processor->GetPCCharWidth());
			processors.Push(processor);
		}
		result.Set("processors", processors);
	}
	return result;
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
// Registration
//----------------------------------------------------------------------------------------------------------------------
void RegisterSessionTools(ToolRegistry& registry)
{
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "path", "string",
			"Path to the module XML to load, for example \"Data/Modules/Sega Mega Drive 1600.xml\". "
			"Relative paths resolve against the daemon's working directory.", true);
		registry.Add("session.load_module",
			"Load a system module and bring every device to its power-on state. Unloads anything already "
			"loaded first, which invalidates every previously issued handle. Returns the devices that came up. "
			"This loads a machine, not a game: use session.load_rom to put a cartridge in it.",
			schema, &LoadModule);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "path", "string",
			"Path to the cartridge image, for example \"/path/to/game.bin\". A raw Mega Drive ROM dump, "
			"with the standard header at 0x100; .bin, .gen and .md dumps are all the same format. Relative "
			"paths resolve against the daemon's working directory, and a file inside a ZIP archive can be "
			"named as \"archive.zip|game.bin\". The file must be at least 0x200 bytes, since the header "
			"occupies 0x100 to 0x200.", true);
		registry.Add("session.load_rom",
			"Load a cartridge into the currently loaded system, the way inserting one would. A system module "
			"must already be loaded with session.load_module, because the cartridge is plugged into that "
			"system's cartridge port; loading a ROM into an empty session fails. The ROM's header is read to "
			"size the cartridge, detect backup RAM and select the system region, and the resulting cartridge "
			"is added to the machine. "
			"This returns the whole system to its power-on state and restarts emulated time, because the 68000 "
			"fetches its reset vector out of the cartridge - so load the ROM before setting breakpoints or "
			"writing memory, not after. Device handles issued earlier stay valid. Requires the emulator to be "
			"stopped; call run.stop first if it is running.",
			schema, &LoadROM);
	}
	{
		registry.Add("session.info",
			"Report the loaded module, its sub-modules, every loaded device with its handle and instance name, "
			"and the current run state. Call this to discover the handles and names every other tool takes.",
			Schema::Object(), &SessionInfo);
	}
	{
		registry.Add("session.reset",
			"Return every device to its power-on state, leaving the module loaded. Stops the emulator first. "
			"Device, breakpoint and watchpoint handles all remain valid.",
			Schema::Object(), &SessionReset);
	}
	{
		registry.Add("session.shutdown",
			"Unload the module and release the emulator. Every handle issued during the session becomes invalid. "
			"The daemon stays up and a new module can be loaded afterwards.",
			Schema::Object(), &SessionShutdown);
	}
}

//----------------------------------------------------------------------------------------------------------------------
void RegisterRunTools(ToolRegistry& registry)
{
	{
		Json schema = Schema::Object();
		Schema::IntegerProperty(schema, "frames",
			"Number of frames to advance. One frame is 1/59.922751s of emulated time, the NTSC Mega Drive "
			"refresh interval.", false, 1);
		registry.Add("run.step_frames",
			"Advance the whole system by a number of frames and stop. Synchronous: it returns only when the "
			"step is complete, and always leaves the emulator stopped and safe to read.",
			schema, &RunStepFrames);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Device handle or instance name, from session.info.", true);
		Schema::IntegerProperty(schema, "steps",
			"Number of device steps to execute. For a processor, one step is one instruction.", false, 1);
		registry.Add("run.step_device",
			"Step a single device forward, advancing the rest of the system only as far as that device requires. "
			"Synchronous, and leaves the emulator stopped. For a processor, reports the PC before and after.",
			schema, &RunStepDevice);
	}
	{
		registry.Add("run.start",
			"Begin free-running execution and return immediately. While running, device state cannot be read: "
			"call run.stop first. A breakpoint that fires halts the emulator on its own, which run.status reports.",
			Schema::Object(), &RunStart);
	}
	{
		registry.Add("run.stop",
			"Halt free-running execution and wait for the emulator to come to rest. Safe and idempotent in any "
			"state. After this returns, device state is coherent and can be read.",
			Schema::Object(), &RunStop);
	}
	{
		registry.Add("run.status",
			"Report whether the emulator is stopped, running, or has no module loaded, how much emulated time has "
			"elapsed, and whether device state is currently safe to read. Lists each processor's PC when stopped.",
			Schema::Object(), &RunStatus);
	}
}

} // namespace ExodusMcp
