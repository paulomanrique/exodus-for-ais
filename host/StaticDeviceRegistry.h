#ifndef __STATICDEVICEREGISTRY_H__
#define __STATICDEVICEREGISTRY_H__
#include "SystemInterface/SystemInterface.pkg"

// Device registration for a statically linked build.
//
// On Windows, each device library is built as a plugin DLL exporting a GetDeviceEntry
// function, and ExodusInterface discovers those DLLs in the plugins folder and calls it.
// That mechanism cannot be used here: every device library is linked straight into the
// executable, so there is exactly one address space, one copy of each symbol, and nothing
// to discover. This function takes the place of the plugin scan and registers the devices
// this build was linked against.
//
// The set registered here is derived from the GetDeviceEntry implementations in
// Devices/*/interface.cpp, which remain the authoritative list of class and implementation
// names. Adding a device library to the build means adding it here as well.
//
// Returns false if any single device failed to register, having still attempted all of the
// others.
bool RegisterStaticDevices(ISystemGUIInterface& system);

#endif
