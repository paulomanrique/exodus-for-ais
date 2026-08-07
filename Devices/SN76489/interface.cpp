#include "DeviceInterface/DeviceInterface.pkg"
#include "SN76489.h"

//----------------------------------------------------------------------------------------------------------------------
static IDevice* GetSN76489(const wchar_t* implementationName, const wchar_t* instanceName, unsigned int moduleID)
{
	return static_cast<IDevice*>(new SN76489(implementationName, instanceName, moduleID));
}

//----------------------------------------------------------------------------------------------------------------------
static void DeleteSN76489(IDevice* device)
{
	delete static_cast<SN76489*>(device);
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
		entry.SetDeviceSettings(GetSN76489, DeleteSN76489, L"Audio.SN76489", L"SN76489", 1, copyrightText, commentsText);
		return true;
	}
	return false;
}
#undef EX_EXPORT
#endif
