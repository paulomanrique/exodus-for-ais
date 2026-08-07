#include "SystemInterface/SystemInterface.pkg"
#include "System.h"

ISystemGUIInterface* GetSystem(IGUIExtensionInterface& guiInterface)
{
	return static_cast<ISystemGUIInterface*>(new System(guiInterface));
}

void DeleteSystem(ISystemGUIInterface* system)
{
	delete static_cast<System*>(system);
}

#ifdef EX_DLLINTERFACE
#ifdef _WIN32
#define EX_EXPORT __declspec(dllexport)
#else
#define EX_EXPORT __attribute__((visibility("default")))
#endif
extern "C" EX_EXPORT unsigned int GetInterfaceVersion()
{
	return EXODUS_INTERFACEVERSION;
}

extern "C" EX_EXPORT bool GetSystemEntry(unsigned int entryNo, ISystemInfo& entry)
{
	// Retrieve any required information from the version info table for our assembly
	std::wstring copyrightText;
	std::wstring commentsText;
#ifdef _WIN32
	HMODULE moduleHandle = NULL;
	BOOL getModuleHandleExReturn = GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)GetSystemEntry, &moduleHandle);
	if (getModuleHandleExReturn != 0)
	{
		std::wstring modulePath = GetModuleFilePath(moduleHandle);
		GetModuleVersionInfoString(modulePath, VERSIONINFOPROPERTY_LEGALCOPYRIGHT, copyrightText);
		GetModuleVersionInfoString(modulePath, VERSIONINFOPROPERTY_COMMENTS, commentsText);
	}
#endif

	switch (entryNo)
	{
	case 0:
		entry.SetSystemSettings(GetSystem, DeleteSystem, 1, copyrightText, commentsText);
		return true;
	}
	return false;
}
#undef EX_EXPORT
#endif
