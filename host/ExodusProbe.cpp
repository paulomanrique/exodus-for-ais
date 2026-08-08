// exodus-probe
//
// A minimal driver for the headless emulation core. It builds the host, builds the system,
// registers the statically linked devices, loads a module, advances the machine a bounded
// number of frames, and prints what happened. It exists to prove the port end to end
// without a GUI, and to give a small, obvious place to reproduce a failure in.
//
//   exodus-probe [options] <module.xml>
//
// Exits non-zero if any stage fails, or if the emulation core logged an error while
// running.
#include "HeadlessHost.h"
#include "HeadlessHostConfig.h"
#include "StaticDeviceRegistry.h"
#include "StaticExtensionRegistry.h"
#include "System.h"
#include "DataConversion/DataConversion.pkg"
#include "WindowsSupport/WindowsSupport.pkg"
#include "Processor/Processor.pkg"
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace {

// The NTSC Mega Drive refreshes at roughly 59.92Hz. System time is measured in
// nanoseconds, so a frame is this long. This is only used to give the "frames" option a
// meaningful size; the emulation core itself has no notion of a frame at this level.
const double DefaultFrameTimeInNanoseconds = 1000000000.0 / 59.922751;

//----------------------------------------------------------------------------------------------------------------------
void PrintUsage()
{
	std::wcerr << L"Usage: exodus-probe [options] <module.xml>\n"
	              L"\n"
	              L"Options:\n"
	              L"  --rom <file>       Cartridge image to load into the module before running. Requires\n"
	              L"                     a Mega Drive system module, since the generated cartridge module\n"
	              L"                     plugs into its cartridge port\n"
	              L"  --frames <n>       Number of frames to run after the module loads (default 10)\n"
	              L"  --frame-ns <n>     Length of one frame in emulated nanoseconds (default 16688127)\n"
	              L"  --base-path <dir>  Directory relative preference paths resolve against (default: working directory)\n"
	              L"  --throttle         Pace execution to the speed of the emulated hardware\n"
	              L"  --no-mkdir         Do not create missing preference directories\n"
	              L"  --trace-dump <f>   Capture an execution trace and write it to <f>\n"
	              L"  --trace-device <n> Instance name of the processor to trace (default: the first one found)\n"
	              L"  --trace-length <n> Maximum trace entries retained (default 1000000). The log is a ring,\n"
	              L"                     so a run that overflows it loses the START of the run\n"
	              L"  --help             Show this message\n";
}

//----------------------------------------------------------------------------------------------------------------------
std::wstring ToWide(const char* text)
{
	return UTF8ToUTF16(std::string(text));
}

//----------------------------------------------------------------------------------------------------------------------
struct Options
{
	Options()
	:frameCount(10), frameTimeInNanoseconds(DefaultFrameTimeInNanoseconds), throttle(false), createDirectories(true), showHelp(false), traceLength(1000000)
	{ }

	std::wstring modulePath;
	std::wstring romPath;
	std::wstring basePath;
	unsigned int frameCount;
	double frameTimeInNanoseconds;
	bool throttle;
	bool createDirectories;
	bool showHelp;
	std::wstring traceDumpPath;
	std::wstring traceDeviceName;
	unsigned int traceLength;
};

//----------------------------------------------------------------------------------------------------------------------
// Trace capture, for the cycle-equivalence gate. See tests/equivalence/README.md for the
// dump format and for why the comparison treats each field the way it does.
//----------------------------------------------------------------------------------------------------------------------
IProcessor* FindTraceProcessor(const std::list<IDevice*>& devices, const std::wstring& requestedName, std::wstring& resolvedName)
{
	IProcessor* firstProcessor = 0;
	std::wstring firstProcessorName;
	for (IDevice* device : devices)
	{
		// Processor derives from both Device and GenericAccessBase<IProcessor>, so this is a
		// cross-cast between two unrelated bases rather than a downcast.
		IProcessor* processor = dynamic_cast<IProcessor*>(device);
		if (processor == 0)
		{
			continue;
		}
		std::wstring instanceName = device->GetDeviceInstanceName();
		if (!requestedName.empty())
		{
			if (instanceName == requestedName)
			{
				resolvedName = instanceName;
				return processor;
			}
			continue;
		}
		if (firstProcessor == 0)
		{
			firstProcessor = processor;
			firstProcessorName = instanceName;
		}
	}
	resolvedName = firstProcessorName;
	return firstProcessor;
}

//----------------------------------------------------------------------------------------------------------------------
bool WriteTraceDump(IProcessor& processor, const std::wstring& deviceName, const std::wstring& path, size_t& entriesWritten)
{
	// Marshal::Ret has to be materialized into a real vector before it can be inspected.
	std::vector<IProcessor::TraceLogEntry> traceLog = processor.GetTraceLog();
	entriesWritten = traceLog.size();

	std::ofstream stream(UTF16ToUTF8(path).c_str(), std::ios::binary | std::ios::trunc);
	if (!stream.is_open())
	{
		return false;
	}

	// The header is comment lines so the comparator ignores them, but they make a dump
	// self-describing: a file whose provenance is unknown is useless as a reference.
	stream << "# exodus trace dump\n";
	stream << "# device\t" << UTF16ToUTF8(deviceName) << "\n";
	stream << "# fields\tcycle\taddress\topcode\targs\ttime\n";
	for (const IProcessor::TraceLogEntry& entry : traceLog)
	{
		stream << entry.currentCycle << '\t'
		       << std::hex << std::uppercase << entry.address << std::dec << '\t'
		       << UTF16ToUTF8(entry.disassemblyOpcode) << '\t'
		       << UTF16ToUTF8(entry.disassemblyArgs) << '\t'
		       << std::setprecision(17) << entry.currentTime << '\n';
	}
	return stream.good();
}

//----------------------------------------------------------------------------------------------------------------------
bool ParseOptions(int argc, char** argv, Options& options)
{
	for (int i = 1; i < argc; ++i)
	{
		std::string argument = argv[i];
		bool argumentTakesValue = (argument == "--frames") || (argument == "--frame-ns") || (argument == "--base-path")
		                       || (argument == "--rom")
		                       || (argument == "--trace-dump") || (argument == "--trace-device") || (argument == "--trace-length");
		if (argumentTakesValue && ((i + 1) >= argc))
		{
			std::wcerr << L"exodus-probe: missing value for " << ToWide(argv[i]) << L"\n";
			return false;
		}

		if (argument == "--help")
		{
			options.showHelp = true;
			return true;
		}
		else if (argument == "--frames")
		{
			options.frameCount = (unsigned int)std::strtoul(argv[++i], 0, 10);
		}
		else if (argument == "--frame-ns")
		{
			options.frameTimeInNanoseconds = std::strtod(argv[++i], 0);
		}
		else if (argument == "--base-path")
		{
			options.basePath = ToWide(argv[++i]);
		}
		else if (argument == "--rom")
		{
			options.romPath = ToWide(argv[++i]);
		}
		else if (argument == "--throttle")
		{
			options.throttle = true;
		}
		else if (argument == "--no-mkdir")
		{
			options.createDirectories = false;
		}
		else if (argument == "--trace-dump")
		{
			options.traceDumpPath = UTF8ToUTF16(argv[++i]);
		}
		else if (argument == "--trace-device")
		{
			options.traceDeviceName = UTF8ToUTF16(argv[++i]);
		}
		else if (argument == "--trace-length")
		{
			options.traceLength = (unsigned int)std::strtoul(argv[++i], 0, 10);
		}
		else if (!argument.empty() && (argument[0] == '-'))
		{
			std::wcerr << L"exodus-probe: unrecognized option " << ToWide(argv[i]) << L"\n";
			return false;
		}
		else if (options.modulePath.empty())
		{
			options.modulePath = ToWide(argv[i]);
		}
		else
		{
			std::wcerr << L"exodus-probe: more than one module path was given\n";
			return false;
		}
	}

	if (options.modulePath.empty())
	{
		std::wcerr << L"exodus-probe: no module path was given\n";
		return false;
	}
	if (options.frameTimeInNanoseconds <= 0.0)
	{
		std::wcerr << L"exodus-probe: the frame length must be greater than zero\n";
		return false;
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
// Prints everything the emulation core logged, and reports whether any of it was an error.
bool ReportEventLog(const System& system)
{
	std::vector<ISystemGUIInterface::SystemLogEntry> eventLog = system.GetEventLog();
	unsigned int errorCount = 0;
	for (const ISystemGUIInterface::SystemLogEntry& entry : eventLog)
	{
		if (entry.eventLevel == ILogEntry::EventLevel::Error)
		{
			++errorCount;
		}
		std::wcout << L"  [" << entry.eventLevelString << L"] " << entry.source << L": " << entry.text << L'\n';
	}
	if (errorCount > 0)
	{
		std::wcout << L"  " << errorCount << L" error(s) were logged.\n";
	}
	return (errorCount == 0);
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
int main(int argc, char** argv)
{
	Options options;
	if (!ParseOptions(argc, argv, options))
	{
		PrintUsage();
		return 2;
	}
	if (options.showHelp)
	{
		PrintUsage();
		return 0;
	}

	// Build the host configuration. Relative preference paths resolve against the working
	// directory unless told otherwise. Note that this has no bearing on how the module
	// itself is found or on how the files it references are resolved: a module path is used
	// as given, and paths inside a module definition are resolved relative to the module
	// file's own directory by the emulation core.
	HeadlessHostConfig config;
	if (!options.basePath.empty())
	{
		config.basePath = PathIsRelativePath(options.basePath)? PathCombinePaths(PathGetCurrentWorkingDirectory(), options.basePath): options.basePath;
	}
	config.enableThrottling = options.throttle;
	config.createMissingDirectories = options.createDirectories;

	// Build the host, then the system, then introduce them to each other. The system takes
	// the host by reference in its constructor, so this order is forced.
	HeadlessHost host(config);
	System system(host);
	host.BindToSystem(&system);
	host.ApplyConfigToSystem();

	std::wcout << L"exodus-probe\n";
	std::wcout << L"  module:    " << options.modulePath << L'\n';
	std::wcout << L"  base path: " << host.GetConfig().basePath << L'\n';

	// Register the devices this executable was linked against. This replaces the plugin
	// scan the Windows build performs at startup.
	if (!RegisterStaticDevices(system))
	{
		std::wcerr << L"exodus-probe: one or more statically linked devices failed to register\n";
		ReportEventLog(system);
		return 1;
	}

	// Register the extensions, for the same reason. A module which names a global extension
	// is rejected outright if that extension is not registered, so this has to happen before
	// any module is loaded rather than only when --rom is given.
	if (!RegisterStaticExtensions(system))
	{
		std::wcerr << L"exodus-probe: one or more statically linked extensions failed to register\n";
		ReportEventLog(system);
		return 1;
	}

	// Load the module
	if (!host.LoadModuleFromFile(options.modulePath))
	{
		std::wcerr << L"exodus-probe: failed to load module\n";
		ReportEventLog(system);
		return 1;
	}

	// Load the cartridge, if one was given. This generates a module definition for the ROM
	// and loads it into the system's cartridge port, so it has to follow the system module.
	if (!options.romPath.empty())
	{
		std::wstring romErrorMessage;
		if (!LoadROMFileIntoSystem(system, options.romPath, romErrorMessage))
		{
			std::wcerr << L"exodus-probe: " << romErrorMessage << L'\n';
			ReportEventLog(system);
			return 1;
		}
		std::wcout << L"  rom:       " << options.romPath << L'\n';
	}

	std::list<unsigned int> loadedModuleIDs = system.GetLoadedModuleIDs();
	std::list<IDevice*> loadedDevices = system.GetLoadedDevices();
	std::wcout << L"  modules:   " << loadedModuleIDs.size() << L'\n';
	std::wcout << L"  devices:   " << loadedDevices.size() << L'\n';
	for (unsigned int moduleID : loadedModuleIDs)
	{
		std::wstring moduleDisplayName;
		if (system.GetModuleDisplayName(moduleID, moduleDisplayName))
		{
			std::wcout << L"    module " << moduleID << L": " << moduleDisplayName << L'\n';
		}
	}

	// Reset every device to its power on state. A module load only raises the initialize
	// flag; the flag is acted on by the system's own execution thread, which never runs
	// here, and ExecuteSystemStep below does not check it. Initializing explicitly is
	// therefore required, and is the right thing to do anyway for a run that is meant to be
	// reproducible.
	system.Initialize();

	// Arm trace capture before the first instruction executes, so the dump starts at a known
	// reset state. Note that the trace log is a bounded ring: if the run produces more entries
	// than the configured length, the START of the run is discarded and two dumps taken with
	// different lengths will not line up.
	IProcessor* traceProcessor = 0;
	std::wstring traceProcessorName;
	if (!options.traceDumpPath.empty())
	{
		traceProcessor = FindTraceProcessor(loadedDevices, options.traceDeviceName, traceProcessorName);
		if (traceProcessor == 0)
		{
			std::wcerr << L"exodus-probe: no processor device found to trace";
			if (!options.traceDeviceName.empty())
			{
				std::wcerr << L" matching \"" << options.traceDeviceName << L"\"";
			}
			std::wcerr << L'\n';
			return 1;
		}
		traceProcessor->SetTraceLength(options.traceLength);
		traceProcessor->SetTraceDisassemble(true);
		traceProcessor->SetTraceEnabled(true);
		std::wcout << L"  tracing:   " << traceProcessorName << L" (max " << options.traceLength << L" entries)\n";
	}

	// Advance the machine a bounded number of frames. ExecuteSystemStep runs the whole
	// system forward by the requested amount of emulated time and returns once it is done,
	// so this loop is the headless equivalent of letting the system run, but with a hard
	// stop and no dependency on wall clock time.
	std::chrono::steady_clock::time_point runStart = std::chrono::steady_clock::now();
	for (unsigned int frameNo = 0; frameNo < options.frameCount; ++frameNo)
	{
		system.ExecuteSystemStep(options.frameTimeInNanoseconds);
	}
	std::chrono::steady_clock::time_point runEnd = std::chrono::steady_clock::now();
	double wallTimeInSeconds = std::chrono::duration_cast<std::chrono::duration<double>>(runEnd - runStart).count();
	double emulatedTimeInSeconds = (options.frameTimeInNanoseconds * (double)options.frameCount) / 1000000000.0;

	std::wcout << L"  frames:    " << options.frameCount << L'\n';
	std::wcout << L"  emulated:  " << emulatedTimeInSeconds << L"s\n";
	std::wcout << L"  wall:      " << wallTimeInSeconds << L"s\n";
	if (wallTimeInSeconds > 0.0)
	{
		std::wcout << L"  speed:     " << (emulatedTimeInSeconds / wallTimeInSeconds) << L"x realtime\n";
	}

	// Stop tracing before reading the log back, so the dump is a consistent snapshot rather
	// than a view of a buffer that is still being appended to.
	if (traceProcessor != 0)
	{
		traceProcessor->SetTraceEnabled(false);
		size_t traceEntriesWritten = 0;
		if (!WriteTraceDump(*traceProcessor, traceProcessorName, options.traceDumpPath, traceEntriesWritten))
		{
			std::wcerr << L"exodus-probe: failed to write trace dump to " << options.traceDumpPath << L'\n';
			return 1;
		}
		std::wcout << L"  trace:     " << traceEntriesWritten << L" entries -> " << options.traceDumpPath << L'\n';
	}

	std::wcout << L"  log:\n";
	bool logWasClean = ReportEventLog(system);

	// Tear the system down explicitly rather than relying on the destructor, so that a
	// failure or a hang during unload is attributable.
	system.UnloadAllModules();
	host.UnbindFromSystem();

	if (!logWasClean)
	{
		std::wcerr << L"exodus-probe: the emulation core logged errors\n";
		return 1;
	}
	return 0;
}
