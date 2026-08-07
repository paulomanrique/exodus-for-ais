#include "DeviceInterface/DeviceInterface.pkg"
#include "M68000.h"

//----------------------------------------------------------------------------------------------------------------------
static IDevice* GetM68000(const wchar_t* implementationName, const wchar_t* instanceName, unsigned int moduleID)
{
	return static_cast<IDevice*>(new M68000::M68000(implementationName, instanceName, moduleID));
}

//----------------------------------------------------------------------------------------------------------------------
static void DeleteM68000(IDevice* device)
{
	delete static_cast<M68000::M68000*>(device);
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
		entry.SetDeviceSettings(GetM68000, DeleteM68000, L"Processor.68000", L"M68000", 1, copyrightText, commentsText);
		return true;
	}
	return false;
}
#undef EX_EXPORT
#endif
