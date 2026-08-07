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
#include "System.h"
#include "DataConversion/DataConversion.pkg"
#include "WindowsSupport/WindowsSupport.pkg"
#include <chrono>
#include <cstdlib>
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
	              L"  --frames <n>       Number of frames to run after the module loads (default 10)\n"
	              L"  --frame-ns <n>     Length of one frame in emulated nanoseconds (default 16688127)\n"
	              L"  --base-path <dir>  Directory relative preference paths resolve against (default: working directory)\n"
	              L"  --throttle         Pace execution to the speed of the emulated hardware\n"
	              L"  --no-mkdir         Do not create missing preference directories\n"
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
	:frameCount(10), frameTimeInNanoseconds(DefaultFrameTimeInNanoseconds), throttle(false), createDirectories(true), showHelp(false)
	{ }

	std::wstring modulePath;
	std::wstring basePath;
	unsigned int frameCount;
	double frameTimeInNanoseconds;
	bool throttle;
	bool createDirectories;
	bool showHelp;
};

//----------------------------------------------------------------------------------------------------------------------
bool ParseOptions(int argc, char** argv, Options& options)
{
	for (int i = 1; i < argc; ++i)
	{
		std::string argument = argv[i];
		bool argumentTakesValue = (argument == "--frames") || (argument == "--frame-ns") || (argument == "--base-path");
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
		else if (argument == "--throttle")
		{
			options.throttle = true;
		}
		else if (argument == "--no-mkdir")
		{
			options.createDirectories = false;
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

	// Load the module
	if (!host.LoadModuleFromFile(options.modulePath))
	{
		std::wcerr << L"exodus-probe: failed to load module\n";
		ReportEventLog(system);
		return 1;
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
