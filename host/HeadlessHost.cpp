#include "HeadlessHost.h"
#include "Stream/Stream.pkg"
#include "ZIP/ZIP.pkg"
#include "WindowsSupport/WindowsSupport.pkg"
#include <iostream>
#include <list>

//----------------------------------------------------------------------------------------------------------------------
// Constructors
//----------------------------------------------------------------------------------------------------------------------
HeadlessHost::HeadlessHost()
:HeadlessHost(HeadlessHostConfig())
{ }

//----------------------------------------------------------------------------------------------------------------------
HeadlessHost::HeadlessHost(const HeadlessHostConfig& config)
:_config(config), _system(0)
{
	// Make every configured path absolute, and materialize the directories. A failure here
	// is not fatal: the daemon can still be driven with absolute paths supplied by the
	// caller, and only the features which write into the missing directory are affected.
	if (!_config.ResolvePaths())
	{
		Log(LogEntry::EventLevel::Warning, L"One or more configured directories could not be created. Features which write to them will fail.");
	}
}

//----------------------------------------------------------------------------------------------------------------------
HeadlessHost::~HeadlessHost()
{ }

//----------------------------------------------------------------------------------------------------------------------
// System binding
//----------------------------------------------------------------------------------------------------------------------
void HeadlessHost::BindToSystem(ISystemGUIInterface* system)
{
	_system = system;
}

//----------------------------------------------------------------------------------------------------------------------
void HeadlessHost::UnbindFromSystem()
{
	_system = 0;
}

//----------------------------------------------------------------------------------------------------------------------
void HeadlessHost::ApplyConfigToSystem()
{
	if (_system == 0)
	{
		return;
	}
	_system->SetThrottlingState(_config.enableThrottling);
	_system->SetRunWhenProgramModuleLoadedState(_config.runWhenProgramModuleLoaded);
	_system->SetEnablePersistentState(_config.enablePersistentState);
	_system->SetCapturePath(_config.pathCaptures);
}

//----------------------------------------------------------------------------------------------------------------------
// Interface version functions
//----------------------------------------------------------------------------------------------------------------------
unsigned int HeadlessHost::GetIGUIExtensionInterfaceVersion() const
{
	return ThisIGUIExtensionInterfaceVersion();
}

//----------------------------------------------------------------------------------------------------------------------
// View manager functions
//----------------------------------------------------------------------------------------------------------------------
IViewManager& HeadlessHost::GetViewManager() const
{
	return _viewManager;
}

//----------------------------------------------------------------------------------------------------------------------
// Window functions
//----------------------------------------------------------------------------------------------------------------------
void* HeadlessHost::GetMainWindowHandle() const
{
	// There is no main window. A null handle is the correct answer rather than a
	// placeholder, since every caller of this function is about to pass the result to a
	// windowing call which cannot work here anyway.
	return 0;
}

//----------------------------------------------------------------------------------------------------------------------
// Module functions
//----------------------------------------------------------------------------------------------------------------------
bool HeadlessHost::CanModuleBeLoaded(const Marshal::In<std::wstring>& filePath) const
{
	// A module can be loaded if every connector it imports can be matched against a free
	// connector of the right type in the currently loaded system.
	ISystemGUIInterface::ConnectorMappingList connectorMappings;
	return BuildConnectorMappings(filePath, connectorMappings, false);
}

//----------------------------------------------------------------------------------------------------------------------
bool HeadlessHost::LoadModuleFromFile(const Marshal::In<std::wstring>& filePath)
{
	if (_system == 0)
	{
		Log(LogEntry::EventLevel::Error, L"Cannot load a module before the host has been bound to a system.");
		return false;
	}

	// Map all imported connectors to available connectors in the system
	ISystemGUIInterface::ConnectorMappingList connectorMappings;
	if (!BuildConnectorMappings(filePath, connectorMappings, true))
	{
		return false;
	}

	// Perform the module load. Note that unlike the Windows build, which kicks the load off
	// on a worker thread and pumps a modal progress dialog while polling
	// LoadModuleSynchronousComplete, the load is performed inline here. There is no message
	// loop to keep alive, so the extra thread would only add a polling loop and a source of
	// nondeterminism.
	bool result = _system->LoadModule(filePath, connectorMappings);
	if (!result)
	{
		Log(LogEntry::EventLevel::Error, L"Failed to load module \"" + filePath.Get() + L"\". Check the system event log for details.");
	}
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
void HeadlessHost::UnloadModule(unsigned int moduleID)
{
	if (_system == 0)
	{
		return;
	}

	// Unload the module inline, for the same reason the load above is performed inline.
	_system->UnloadModule(moduleID);
}

//----------------------------------------------------------------------------------------------------------------------
void HeadlessHost::UnloadAllModules()
{
	if (_system == 0)
	{
		return;
	}
	_system->UnloadAllModules();
}

//----------------------------------------------------------------------------------------------------------------------
bool HeadlessHost::BuildConnectorMappings(const std::wstring& filePath, ISystemGUIInterface::ConnectorMappingList& connectorMappings, bool reportFailures) const
{
	if (_system == 0)
	{
		return false;
	}

	// Read the connector info for the module
	ISystemGUIInterface::ConnectorImportList connectorsImported;
	ISystemGUIInterface::ConnectorExportList connectorsExported;
	std::wstring systemClassName;
	if (!_system->ReadModuleConnectorInfo(filePath, systemClassName, connectorsImported, connectorsExported))
	{
		if (reportFailures)
		{
			Log(LogEntry::EventLevel::Error, L"Could not read connector info for module \"" + filePath + L"\".");
		}
		return false;
	}

	// Match each imported connector against the free connectors in the loaded system
	std::list<unsigned int> loadedConnectorIDList = _system->GetConnectorIDs();
	for (ISystemGUIInterface::ConnectorImportList::const_iterator i = connectorsImported.begin(); i != connectorsImported.end(); ++i)
	{
		// Build a list of all available, loaded connectors which match the desired type
		std::list<ConnectorInfo> availableConnectors;
		for (std::list<unsigned int>::const_iterator loadedConnectorID = loadedConnectorIDList.begin(); loadedConnectorID != loadedConnectorIDList.end(); ++loadedConnectorID)
		{
			ConnectorInfo connectorInfo;
			if (_system->GetConnectorInfo(*loadedConnectorID, connectorInfo))
			{
				// If this connector matches the connector type the module wants to import,
				// and the connector is free, add it to the available connector list.
				if (!connectorInfo.GetIsConnectorUsed() && (connectorInfo.GetSystemClassName() == systemClassName) && (i->className == connectorInfo.GetConnectorClassName()))
				{
					availableConnectors.push_back(connectorInfo);
				}
			}
		}

		// Ensure that at least one compatible connector was found
		if (availableConnectors.empty())
		{
			if (reportFailures)
			{
				Log(LogEntry::EventLevel::Error, L"No available connector of type " + systemClassName + L"." + i->className + L" could be found!");
			}
			return false;
		}

		// Select a connector. The Windows build opens a dialog when the choice is ambiguous.
		// There is no user to ask here, so the first free compatible connector is taken, and
		// the fact that a choice was made without being asked for is recorded in the log so
		// that a surprising system topology can be traced back to this decision.
		ConnectorInfo connector = *availableConnectors.begin();
		if (availableConnectors.size() > 1)
		{
			Log(LogEntry::EventLevel::Info, L"Multiple free connectors of type " + systemClassName + L"." + i->className + L" were available for imported connector " + i->instanceName + L". The first one was selected automatically.");
		}

		ISystemGUIInterface::ConnectorMapping connectorMapping;
		connectorMapping.connectorID = connector.GetConnectorID();
		connectorMapping.importingModuleConnectorInstanceName = i->instanceName;
		connectorMappings.push_back(connectorMapping);
	}

	return true;
}

//----------------------------------------------------------------------------------------------------------------------
// Global preference functions
//----------------------------------------------------------------------------------------------------------------------
bool HeadlessHost::GetGlobalPreference(const Marshal::In<std::wstring>& name, IHierarchicalStorageNode& node) const
{
	// Attempt to locate the target preference
	std::lock_guard<std::mutex> lock(_globalPreferencesMutex);
	std::map<std::wstring, std::wstring>::const_iterator preferencesIterator = _globalPreferences.find(name);
	if (preferencesIterator == _globalPreferences.end())
	{
		return false;
	}

	// Return the current preference value to the caller
	node.SetName(name);
	node.SetData(preferencesIterator->second);
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
void HeadlessHost::SetGlobalPreference(const Marshal::In<std::wstring>& name, const IHierarchicalStorageNode& node)
{
	// Note that these preferences live for the lifetime of the process only. The Windows
	// build writes them back out to settings.xml on every change; a daemon is configured by
	// whatever started it, and silently rewriting a configuration file underneath its owner
	// would be a surprise.
	//##TODO## Store the full embedded XML content rather than just the data string, which
	// is a limitation inherited from the Windows implementation.
	std::lock_guard<std::mutex> lock(_globalPreferencesMutex);
	_globalPreferences[name] = node.GetData();
}

//----------------------------------------------------------------------------------------------------------------------
void HeadlessHost::ClearGlobalPreference(const Marshal::In<std::wstring>& name)
{
	std::lock_guard<std::mutex> lock(_globalPreferencesMutex);
	_globalPreferences.erase(name);
}

//----------------------------------------------------------------------------------------------------------------------
Marshal::Ret<std::wstring> HeadlessHost::GetGlobalPreferencePathModules() const
{
	return _config.pathModules;
}

//----------------------------------------------------------------------------------------------------------------------
Marshal::Ret<std::wstring> HeadlessHost::GetGlobalPreferencePathSavestates() const
{
	return _config.pathSavestates;
}

//----------------------------------------------------------------------------------------------------------------------
Marshal::Ret<std::wstring> HeadlessHost::GetGlobalPreferencePathPersistentState() const
{
	return _config.pathPersistentState;
}

//----------------------------------------------------------------------------------------------------------------------
Marshal::Ret<std::wstring> HeadlessHost::GetGlobalPreferencePathWorkspaces() const
{
	return _config.pathWorkspaces;
}

//----------------------------------------------------------------------------------------------------------------------
Marshal::Ret<std::wstring> HeadlessHost::GetGlobalPreferencePathCaptures() const
{
	return _config.pathCaptures;
}

//----------------------------------------------------------------------------------------------------------------------
Marshal::Ret<std::wstring> HeadlessHost::GetGlobalPreferencePathAssemblies() const
{
	return _config.pathAssemblies;
}

//----------------------------------------------------------------------------------------------------------------------
Marshal::Ret<std::wstring> HeadlessHost::GetGlobalPreferenceInitialSystem() const
{
	return _config.initialSystem;
}

//----------------------------------------------------------------------------------------------------------------------
Marshal::Ret<std::wstring> HeadlessHost::GetGlobalPreferenceInitialWorkspace() const
{
	return _config.initialWorkspace;
}

//----------------------------------------------------------------------------------------------------------------------
bool HeadlessHost::GetGlobalPreferenceEnableThrottling() const
{
	return _config.enableThrottling;
}

//----------------------------------------------------------------------------------------------------------------------
bool HeadlessHost::GetGlobalPreferenceRunWhenProgramModuleLoaded() const
{
	return _config.runWhenProgramModuleLoaded;
}

//----------------------------------------------------------------------------------------------------------------------
bool HeadlessHost::GetGlobalPreferenceEnablePersistentState() const
{
	return _config.enablePersistentState;
}

//----------------------------------------------------------------------------------------------------------------------
bool HeadlessHost::GetGlobalPreferenceLoadWorkspaceWithDebugState() const
{
	return _config.loadWorkspaceWithDebugState;
}

//----------------------------------------------------------------------------------------------------------------------
bool HeadlessHost::GetGlobalPreferenceShowDebugConsole() const
{
	return _config.showDebugConsole;
}

//----------------------------------------------------------------------------------------------------------------------
// Assembly functions
//----------------------------------------------------------------------------------------------------------------------
bool HeadlessHost::LoadAssembly(const Marshal::In<std::wstring>& filePath)
{
	// Assemblies are the dynamically loaded plugin modules of the Windows build. Every
	// device and extension in this build is statically linked into the executable and
	// registered at startup, so there is no loader here to hand a shared object to. Rather
	// than half-loading something and failing later during device instantiation, this fails
	// immediately and says why.
	Log(LogEntry::EventLevel::Error, L"Refusing to load assembly \"" + filePath.Get() + L"\": this build does not support dynamically loaded plugins. All devices and extensions are statically linked and registered at startup.");
	return false;
}

//----------------------------------------------------------------------------------------------------------------------
// File selection functions
//----------------------------------------------------------------------------------------------------------------------
bool HeadlessHost::SelectExistingFile(const Marshal::In<std::wstring>& selectionTypeString, const Marshal::In<std::wstring>& defaultExtension, const Marshal::In<std::wstring>& initialFilePath, const Marshal::In<std::wstring>& initialDirectory, bool scanIntoArchives, const Marshal::Out<std::wstring>& selectedFilePath) const
{
	// This is an interactive open file dialog. There is no user to present it to, and
	// inventing a path would silently give the caller a file it never asked for, so the
	// operation reports that nothing was selected. The output parameter is left untouched.
	return false;
}

//----------------------------------------------------------------------------------------------------------------------
bool HeadlessHost::SelectNewFile(const Marshal::In<std::wstring>& selectionTypeString, const Marshal::In<std::wstring>& defaultExtension, const Marshal::In<std::wstring>& initialFilePath, const Marshal::In<std::wstring>& initialDirectory, const Marshal::Out<std::wstring>& selectedFilePath) const
{
	// As above. Note that this one would create or overwrite a file at the returned path,
	// which makes guessing an answer worse than useless.
	return false;
}

//----------------------------------------------------------------------------------------------------------------------
Marshal::Ret<std::vector<std::wstring>> HeadlessHost::PathSplitElements(const Marshal::In<std::wstring>& path) const
{
	// A path in this platform's extended form may address a file nested inside one or more
	// archives, with each level separated by a vertical bar, as in
	// "/path/to/archive.zip|inner.bin". Split the path into those elements. Note that this
	// separator is unrelated to the directory separator, so this function is identical on
	// every platform.
	std::wstring pathTemp = path;
	const std::wstring elementSeparators = L"|";
	std::vector<std::wstring> pathElements;
	std::wstring::size_type currentPos = 0;
	while (currentPos != std::wstring::npos)
	{
		std::wstring::size_type separatorPos = pathTemp.find_first_of(elementSeparators, currentPos);
		std::wstring::size_type pathElementEndPos = (separatorPos != std::wstring::npos)? separatorPos - currentPos: std::wstring::npos;
		std::wstring pathElement = pathTemp.substr(currentPos, pathElementEndPos);
		pathElements.push_back(pathElement);
		currentPos = (separatorPos != std::wstring::npos)? (separatorPos + 1): std::wstring::npos;
	}
	return pathElements;
}

//----------------------------------------------------------------------------------------------------------------------
Stream::IStream* HeadlessHost::OpenExistingFileForRead(const Marshal::In<std::wstring>& path) const
{
	// Open the first path element as a file on disk, then descend through any remaining
	// elements, treating each level as a ZIP archive and decompressing the named entry into
	// a memory buffer. The caller owns the returned stream, and must hand it back to
	// DeleteFileStream.
	std::vector<std::wstring> pathElements = PathSplitElements(path);
	Stream::IStream* tempStream = 0;
	for (unsigned int i = 0; i < pathElements.size(); ++i)
	{
		if (tempStream == 0)
		{
			// Open the target file
			Stream::File* file = new Stream::File();
			tempStream = file;
			if (!file->Open(pathElements[i], Stream::File::OpenMode::ReadOnly, Stream::File::CreateMode::Open))
			{
				delete tempStream;
				return 0;
			}
		}
		else
		{
			// Load the ZIP header structure
			ZIPArchive archive;
			if (!archive.LoadFromStream(*tempStream))
			{
				delete tempStream;
				return 0;
			}

			// Retrieve the target file entry from the archive
			ZIPFileEntry* entry = archive.GetFileEntry(pathElements[i]);
			if (entry == 0)
			{
				delete tempStream;
				return 0;
			}

			// Decompress the target file
			Stream::Buffer* buffer = new Stream::Buffer(0);
			if (!entry->Decompress(*buffer))
			{
				delete buffer;
				delete tempStream;
				return 0;
			}
			buffer->SetStreamPos(0);

			// Replace the current stream with the decompressed target file stream
			delete tempStream;
			tempStream = buffer;
		}
	}

	return tempStream;
}

//----------------------------------------------------------------------------------------------------------------------
void HeadlessHost::DeleteFileStream(Stream::IStream* stream) const
{
	// Streams handed out by OpenExistingFileForRead are deleted here, in the same module
	// that allocated them.
	delete stream;
}

//----------------------------------------------------------------------------------------------------------------------
// Logging
//----------------------------------------------------------------------------------------------------------------------
void HeadlessHost::Log(LogEntry::EventLevel eventLevel, const std::wstring& message) const
{
	if (_system != 0)
	{
		_system->WriteLogEvent(LogEntry(eventLevel, L"Host", message));
		return;
	}

	// Before a system exists there is nowhere structured to put this, so it goes to the
	// standard error stream rather than being dropped.
	std::wcerr << L"Exodus host: " << message << L'\n';
}
