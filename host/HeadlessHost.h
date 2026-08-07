#ifndef __HEADLESSHOST_H__
#define __HEADLESSHOST_H__
#include "DeviceInterface/DeviceInterface.pkg"
#include "ExtensionInterface/ExtensionInterface.pkg"
#include "SystemInterface/SystemInterface.pkg"
#include "HeadlessHostConfig.h"
#include "HeadlessViewManager.h"
#include <map>
#include <mutex>
#include <string>
#include <vector>

// The environment the emulation core talks to in a headless build.
//
// This is the counterpart of ExodusInterface in the Windows build, with everything that
// needs a window, a dialog, or a user removed. The module loading and preference handling
// behaviour is a port of the logic in Exodus/ExodusInterface.cpp; the Win32 parts of that
// file have no equivalent here and are not reproduced.
//
// Construction order note: System takes an IGUIExtensionInterface reference in its
// constructor, so the host has to exist before the system does. Build the host, construct
// the system with it, then call BindToSystem.
class HeadlessHost :public IGUIExtensionInterface
{
public:
	// Constructors
	HeadlessHost();
	explicit HeadlessHost(const HeadlessHostConfig& config);
	virtual ~HeadlessHost();

	// System binding
	void BindToSystem(ISystemGUIInterface* system);
	void UnbindFromSystem();

	// Configuration
	inline const HeadlessHostConfig& GetConfig() const { return _config; }

	// Applies the throttling, run on load, and persistent state preferences to the bound
	// system. Call this once after BindToSystem. This is what ExodusInterface does through
	// its preference setters, which push each new value straight into the system object.
	void ApplyConfigToSystem();

	// Interface version functions
	virtual unsigned int GetIGUIExtensionInterfaceVersion() const;

	// View manager functions
	virtual IViewManager& GetViewManager() const;

	// Window functions
	virtual void* GetMainWindowHandle() const;

	// Module functions
	virtual bool CanModuleBeLoaded(const Marshal::In<std::wstring>& filePath) const;
	virtual bool LoadModuleFromFile(const Marshal::In<std::wstring>& filePath);
	virtual void UnloadModule(unsigned int moduleID);
	virtual void UnloadAllModules();

	// Global preference functions
	virtual bool GetGlobalPreference(const Marshal::In<std::wstring>& name, IHierarchicalStorageNode& node) const;
	virtual void SetGlobalPreference(const Marshal::In<std::wstring>& name, const IHierarchicalStorageNode& node);
	virtual void ClearGlobalPreference(const Marshal::In<std::wstring>& name);
	virtual Marshal::Ret<std::wstring> GetGlobalPreferencePathModules() const;
	virtual Marshal::Ret<std::wstring> GetGlobalPreferencePathSavestates() const;
	virtual Marshal::Ret<std::wstring> GetGlobalPreferencePathPersistentState() const;
	virtual Marshal::Ret<std::wstring> GetGlobalPreferencePathWorkspaces() const;
	virtual Marshal::Ret<std::wstring> GetGlobalPreferencePathCaptures() const;
	virtual Marshal::Ret<std::wstring> GetGlobalPreferencePathAssemblies() const;
	virtual Marshal::Ret<std::wstring> GetGlobalPreferenceInitialSystem() const;
	virtual Marshal::Ret<std::wstring> GetGlobalPreferenceInitialWorkspace() const;
	virtual bool GetGlobalPreferenceEnableThrottling() const;
	virtual bool GetGlobalPreferenceRunWhenProgramModuleLoaded() const;
	virtual bool GetGlobalPreferenceEnablePersistentState() const;
	virtual bool GetGlobalPreferenceLoadWorkspaceWithDebugState() const;
	virtual bool GetGlobalPreferenceShowDebugConsole() const;

	// Assembly functions
	virtual bool LoadAssembly(const Marshal::In<std::wstring>& filePath);

	// File selection functions
	virtual bool SelectExistingFile(const Marshal::In<std::wstring>& selectionTypeString, const Marshal::In<std::wstring>& defaultExtension, const Marshal::In<std::wstring>& initialFilePath, const Marshal::In<std::wstring>& initialDirectory, bool scanIntoArchives, const Marshal::Out<std::wstring>& selectedFilePath) const;
	virtual bool SelectNewFile(const Marshal::In<std::wstring>& selectionTypeString, const Marshal::In<std::wstring>& defaultExtension, const Marshal::In<std::wstring>& initialFilePath, const Marshal::In<std::wstring>& initialDirectory, const Marshal::Out<std::wstring>& selectedFilePath) const;
	virtual Marshal::Ret<std::vector<std::wstring>> PathSplitElements(const Marshal::In<std::wstring>& path) const;
	virtual Stream::IStream* OpenExistingFileForRead(const Marshal::In<std::wstring>& path) const;
	virtual void DeleteFileStream(Stream::IStream* stream) const;

private:
	// Module helper functions
	// Builds the mapping between the connectors a module wants to import and the free
	// connectors currently present in the system. On Windows an ambiguous mapping opens a
	// dialog asking the user to choose. There is nobody to ask here, so the first
	// compatible free connector wins, and the choice is reported through the system event
	// log.
	bool BuildConnectorMappings(const std::wstring& filePath, ISystemGUIInterface::ConnectorMappingList& connectorMappings, bool reportFailures) const;

	// Logging
	// Writes to the system event log when a system is bound, so that the message shows up
	// alongside the emulation core's own diagnostics, and falls back to the standard error
	// stream when it is not.
	void Log(LogEntry::EventLevel eventLevel, const std::wstring& message) const;

private:
	HeadlessHostConfig _config;
	ISystemGUIInterface* _system;
	mutable HeadlessViewManager _viewManager;

	mutable std::mutex _globalPreferencesMutex;
	std::map<std::wstring, std::wstring> _globalPreferences;
};

#endif
