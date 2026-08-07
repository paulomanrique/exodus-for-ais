#include "HeadlessHostConfig.h"
#include "WindowsSupport/WindowsSupport.pkg"

//----------------------------------------------------------------------------------------------------------------------
HeadlessHostConfig::HeadlessHostConfig()
{
	// Resolve relative paths against the working directory the process was started in, the
	// same way the Windows build treats its working directory as the preference directory.
	basePath = PathGetCurrentWorkingDirectory();

	// The default directory layout matches the one the Windows build creates, so that an
	// existing Exodus installation directory can be pointed at directly.
	pathModules = L"Modules";
	pathSavestates = L"Savestates";
	pathPersistentState = L"PersistentState";
	pathWorkspaces = L"Workspaces";
	pathCaptures = L"Captures";
	pathAssemblies = L"Plugins";

	// Nothing is loaded implicitly at startup
	initialSystem = L"";
	initialWorkspace = L"";

	// Throttling paces execution to the speed of the emulated hardware. An analysis daemon
	// wants its results as fast as the host can produce them, so throttling is off by
	// default. A caller which is capturing audio or driving the machine interactively can
	// turn it back on.
	enableThrottling = false;

	// The daemon decides when the machine runs. Starting execution as a side effect of
	// loading a module would race with a caller that wants to install breakpoints or take
	// a baseline reading before the first instruction executes.
	runWhenProgramModuleLoaded = false;

	// Persistent state causes battery backed memory to be written out to, and read back
	// from, the persistent state directory around module load and unload. That makes a run
	// depend on the results of previous runs, which is the opposite of what an analysis
	// tool wants, so it is off by default and must be asked for explicitly.
	enablePersistentState = false;

	// Workspaces describe window layouts, which do not exist here. The flag is retained so
	// that the preference can be round tripped, but it has no effect in this build.
	loadWorkspaceWithDebugState = false;

	// There is no debug console to show. Note that this preference is also read by the
	// system execution loop to decide whether to print timing information, which would
	// otherwise pollute the daemon's own output.
	showDebugConsole = false;

	// Directories are created on demand by default, so a fresh checkout works without any
	// setup step.
	createMissingDirectories = true;
}

//----------------------------------------------------------------------------------------------------------------------
bool HeadlessHostConfig::ResolvePaths()
{
	// Make each configured directory absolute, and create it if requested. Note that the
	// initial system and workspace paths are resolved against the module and workspace
	// directories respectively rather than against the base path, matching the Windows
	// build.
	std::wstring* directoryPreferences[] =
	{
		&pathModules,
		&pathSavestates,
		&pathPersistentState,
		&pathWorkspaces,
		&pathCaptures,
		&pathAssemblies
	};

	bool result = true;
	for (std::wstring* preference : directoryPreferences)
	{
		if (PathIsRelativePath(*preference))
		{
			*preference = PathCombinePaths(basePath, *preference);
		}
		if (createMissingDirectories && !CreateDirectory(*preference, true))
		{
			result = false;
		}
	}

	if (!initialSystem.empty() && PathIsRelativePath(initialSystem))
	{
		initialSystem = PathCombinePaths(pathModules, initialSystem);
	}
	if (!initialWorkspace.empty() && PathIsRelativePath(initialWorkspace))
	{
		initialWorkspace = PathCombinePaths(pathWorkspaces, initialWorkspace);
	}

	return result;
}
