#include "StaticExtensionRegistry.h"
#include "ExtensionInterface/ExtensionInterface.pkg"
#include "ExtensionInfo.h"

#include "MDExtensions/MegaDriveROMLoader.h"

#include <list>

//----------------------------------------------------------------------------------------------------------------------
// Allocators and destructors
//----------------------------------------------------------------------------------------------------------------------
// These mirror the ones in Extensions/MDExtensions/interface.cpp. That file is still built,
// because it is the Windows plugin entry point and this port does not modify it, but its
// allocators are reached through GetExtensionEntry, which only exists in a DLL build. This
// file is the statically linked build's equivalent of that entry point rather than a
// replacement for it.
namespace {

template<class ExtensionType>
IExtension* AllocateExtension(const wchar_t* implementationName, const wchar_t* instanceName, unsigned int moduleID)
{
	return static_cast<IExtension*>(new ExtensionType(implementationName, instanceName, moduleID));
}

template<class ExtensionType>
void DestroyExtension(IExtension* extension)
{
	delete static_cast<ExtensionType*>(extension);
}

// A handle standing in for the plugin assembly an extension came from, for the same reason
// StaticDeviceRegistry has one: the system stores it so it can unregister everything a given
// assembly contributed, and everything here comes from the executable itself.
int StaticAssemblyToken = 0;

template<class ExtensionType>
bool RegisterExtension(ISystemGUIInterface& system, const std::wstring& extensionClassName, const std::wstring& extensionImplementationName, bool persistentGlobalExtension)
{
	ExtensionInfo entry;
	entry.SetExtensionSettings(&AllocateExtension<ExtensionType>, &DestroyExtension<ExtensionType>, extensionClassName, extensionImplementationName, 1, L"", L"", persistentGlobalExtension);
	return system.RegisterExtension(entry, static_cast<AssemblyHandle>(&StaticAssemblyToken));
}

const std::wstring MegaDriveROMLoaderName = L"MegaDriveROMLoader";

} // namespace

//----------------------------------------------------------------------------------------------------------------------
bool RegisterStaticExtensions(ISystemGUIInterface& system)
{
	bool result = true;

	// Registered as a PERSISTENT global extension, which the Windows build does not do, and
	// which is the one deliberate behavioural difference in this file.
	//
	// On Windows the loader is reached through the File menu, and the menu only exists once
	// some loaded module names the extension in a GlobalExtension element - which is what
	// "Sega Mega Drive ROM Loader.xml" is for. That indirection does not survive here. A
	// headless client loads exactly one system module, "Sega Mega Drive 1600.xml", and that
	// module does not name the extension; there is no second module load to slot the ROM
	// Loader module in alongside it, because loading a module replaces the session's system.
	// Registering the loader as persistent creates one instance at startup which outlives
	// every module load and unload, so a cartridge can be loaded into whatever system module
	// the client chose.
	//
	// This does not change what the ROM Loader module does: System::LoadModule_GlobalExtension
	// finds the already-created instance by name and simply records the referencing module, so
	// that module still loads, and still loads without error.
	result &= RegisterExtension<MegaDriveROMLoader>(system, L"Loaders.MegaDriveROM", MegaDriveROMLoaderName, true);

	return result;
}

//----------------------------------------------------------------------------------------------------------------------
IExtension* FindMegaDriveROMLoader(ISystemGUIInterface& system)
{
	// GetLoadedExtensions returns global extensions first, followed by module-scoped ones.
	// Matching on the class name rather than the instance name means a loader instantiated
	// under some other name still answers.
	std::list<IExtension*> loadedExtensions = system.GetLoadedExtensions();
	for (IExtension* extension : loadedExtensions)
	{
		if (dynamic_cast<MegaDriveROMLoader*>(extension) != 0)
		{
			return extension;
		}
	}
	return 0;
}

//----------------------------------------------------------------------------------------------------------------------
bool LoadROMFileIntoSystem(ISystemGUIInterface& system, const std::wstring& romFilePath, std::wstring& errorMessage)
{
	MegaDriveROMLoader* romLoader = dynamic_cast<MegaDriveROMLoader*>(FindMegaDriveROMLoader(system));
	if (romLoader == 0)
	{
		errorMessage = L"No MegaDriveROMLoader extension is loaded. It is registered as a persistent global extension at startup, so this means RegisterStaticExtensions was never called on this system.";
		return false;
	}

	if (!romLoader->LoadROMFileFromPath(romFilePath))
	{
		errorMessage = L"The ROM loader could not load \"" + romFilePath + L"\". See the system event log for the reason.";
		return false;
	}
	return true;
}
