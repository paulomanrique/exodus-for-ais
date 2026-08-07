#ifndef __HEADLESSHOSTCONFIG_H__
#define __HEADLESSHOSTCONFIG_H__
#include <string>

// Configuration owned by the headless daemon.
//
// On Windows, ExodusInterface sources the equivalent settings from a settings.xml file
// sitting in the process working directory, and falls back to a set of hardcoded defaults.
// The headless build keeps the same shape, but the defaults are chosen for an analysis
// daemon rather than for an interactive emulator, and nothing is read from the registry or
// from any implicit configuration file. The daemon fills this structure in and hands it to
// the host, which is then the single source of truth for the whole process.
struct HeadlessHostConfig
{
	// Constructors
	HeadlessHostConfig();

	// Path resolution
	// Resolves every relative path preference against basePath, and optionally creates the
	// resulting directories. This mirrors what ExodusInterface does in its
	// SetGlobalPreferencePath* setters. Returns false if a directory was requested but
	// could not be created.
	bool ResolvePaths();

	// The directory relative paths below are resolved against. Defaults to the process
	// working directory, matching the Windows build, which treats the initial working
	// directory as the preference directory.
	std::wstring basePath;

	// Path preferences. These may be given as relative paths, in which case ResolvePaths
	// makes them absolute against basePath.
	std::wstring pathModules;
	std::wstring pathSavestates;
	std::wstring pathPersistentState;
	std::wstring pathWorkspaces;
	std::wstring pathCaptures;
	std::wstring pathAssemblies;

	// Startup preferences. Both are empty by default: a daemon is told what to load over
	// its control interface, and must not silently load something at startup.
	std::wstring initialSystem;
	std::wstring initialWorkspace;

	// Behaviour preferences
	bool enableThrottling;
	bool runWhenProgramModuleLoaded;
	bool enablePersistentState;
	bool loadWorkspaceWithDebugState;
	bool showDebugConsole;

	// When true, ResolvePaths creates the configured directories if they do not exist.
	// Turn this off if the daemon should never write to the filesystem on startup.
	bool createMissingDirectories;
};

#endif
