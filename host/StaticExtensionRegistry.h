#ifndef __STATICEXTENSIONREGISTRY_H__
#define __STATICEXTENSIONREGISTRY_H__
#include "SystemInterface/SystemInterface.pkg"

// Extension registration for a statically linked build.
//
// This is the counterpart to StaticDeviceRegistry for the Extensions/ half of the plugin
// set, and exists for the same reason: on Windows each extension library is a plugin DLL
// exporting GetExtensionEntry, ExodusInterface discovers those DLLs and calls it, and none
// of that can happen in a build where every library is linked straight into the executable.
//
// An extension that is not registered here cannot be created, and a module which names it
// in a GlobalExtension element fails to load outright with "CreateGlobalExtension failed".
// That is not a degraded mode: the whole module is rejected. So this list is what decides
// which modules this build can open, not merely which optional features it has.
//
// Only Extensions/MDExtensions is in the build. Every other project under Extensions/ is a
// *Menus library consisting entirely of Win32 GUI code, which has nothing to contribute to
// a headless host.
//
// Returns false if any single extension failed to register, having still attempted all of
// the others.
bool RegisterStaticExtensions(ISystemGUIInterface& system);

// Finds the ROM loader instance belonging to a system, or null if there is none.
//
// The loader is registered as a persistent global extension, so an instance exists from the
// moment RegisterStaticExtensions returns and survives every module load and unload. It is
// still looked up rather than cached, because the object belongs to the system: it is
// destroyed with the system, and a stored pointer would outlive it.
//
// The return type is deliberately IExtension rather than MegaDriveROMLoader, so that callers
// which only need to know whether ROM loading is available do not have to include the
// extension's own header. LoadROMFileIntoSystem below is the operation itself.
class IExtension;
IExtension* FindMegaDriveROMLoader(ISystemGUIInterface& system);

// Loads a Mega Drive cartridge image into a running system.
//
// The system must already have a Mega Drive system module loaded, because what this does is
// generate a cartridge module for the ROM and plug it into that system's cartridge port
// connector. Loading a ROM into an empty system fails, and says so.
//
// On failure, errorMessage is filled in and the reason is also written to the system event
// log, which carries the detail.
bool LoadROMFileIntoSystem(ISystemGUIInterface& system, const std::wstring& romFilePath, std::wstring& errorMessage);

#endif
