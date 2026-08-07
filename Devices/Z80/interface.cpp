#include "DeviceInterface/DeviceInterface.pkg"
#include "Z80.h"

//----------------------------------------------------------------------------------------------------------------------
static IDevice* GetZ80(const wchar_t* implementationName, const wchar_t* instanceName, unsigned int moduleID)
{
	return static_cast<IDevice*>(new Z80::Z80(implementationName, instanceName, moduleID));
}

//----------------------------------------------------------------------------------------------------------------------
static void DeleteZ80(IDevice* device)
{
	delete static_cast<Z80::Z80*>(device);
}

#ifdef EX_DLLINTERFACE
#ifdef _WIN32
#define EX_EXPORT __declspec(dllexport)
#else
#define EX_EXPORT __attribute__((visibility("default")))
#endif
//----------------------------------------------------------------------------------------------------------------------
extern "C" EX_EXPORT unsigned int GetInterfaceVersion()
{
	return EXODUS_INTERFACEVERSION;
}

//----------------------------------------------------------------------------------------------------------------------
extern "C" EX_EXPORT bool GetDeviceEntry(unsigned int entryNo, IDeviceInfo& entry)
{
	// Retrieve any required information from the version info table for our plugin
	std::wstring copyrightText;
	std::wstring commentsText;
#ifdef _WIN32
	HMODULE moduleHandle = NULL;
	BOOL getModuleHandleExReturn = GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)GetDeviceEntry, &moduleHandle);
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
		entry.SetDeviceSettings(GetZ80, DeleteZ80, L"Processor.Z80", L"Z80", 1, copyrightText, commentsText);
		return true;
	}
	return false;
}
#undef EX_EXPORT
#endif
