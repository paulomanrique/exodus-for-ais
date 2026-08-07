#include "StaticDeviceRegistry.h"
#include "DeviceInterface/DeviceInterface.pkg"
#include "DeviceInfo.h"

#include "M68000/M68000.h"
#include "Z80/Z80.h"
#include "315-5313/S315_5313.h"
#include "YM2612/YM2612.h"
#include "SN76489/SN76489.h"
#include "MD1600IO/A10000.h"
#include "MD1600IO/MDBusArbiter.h"
#include "MD1600IO/MDControl3.h"
#include "MD1600IO/MDControl6.h"
#include "Memory/ROM8.h"
#include "Memory/ROM16.h"
#include "Memory/ROM32.h"
#include "Memory/ROM8Variable.h"
#include "Memory/ROM16Variable.h"
#include "Memory/ROM32Variable.h"
#include "Memory/RAM8.h"
#include "Memory/RAM16.h"
#include "Memory/RAM32.h"
#include "Memory/RAM8Variable.h"
#include "Memory/RAM16Variable.h"
#include "Memory/RAM32Variable.h"
#include "Memory/SharedRAM.h"
#include "Memory/TimedBufferIntDevice.h"

//----------------------------------------------------------------------------------------------------------------------
// Allocators and destructors
//----------------------------------------------------------------------------------------------------------------------
// These mirror the ones in each device library's interface.cpp, which are file static and
// therefore not reachable from here. The device libraries are left untouched deliberately:
// the plugin entry points in them are the Windows build's contract, and this file is the
// statically linked build's equivalent rather than a replacement for them.
namespace {

template<class DeviceType>
IDevice* AllocateDevice(const wchar_t* implementationName, const wchar_t* instanceName, unsigned int moduleID)
{
	return static_cast<IDevice*>(new DeviceType(implementationName, instanceName, moduleID));
}

template<class DeviceType>
void DestroyDevice(IDevice* device)
{
	delete static_cast<DeviceType*>(device);
}

// A handle standing in for the plugin assembly a device came from. The system stores it so
// that it can unregister everything a given assembly contributed. Everything here comes
// from the executable itself, so a single non-null sentinel identifies the lot.
int StaticAssemblyToken = 0;

template<class DeviceType>
bool RegisterDevice(ISystemGUIInterface& system, const std::wstring& deviceClassName, const std::wstring& deviceImplementationName)
{
	DeviceInfo entry;
	entry.SetDeviceSettings(&AllocateDevice<DeviceType>, &DestroyDevice<DeviceType>, deviceClassName, deviceImplementationName, 1, L"", L"");
	return system.RegisterDevice(entry, static_cast<AssemblyHandle>(&StaticAssemblyToken));
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
bool RegisterStaticDevices(ISystemGUIInterface& system)
{
	bool result = true;

	// Processors
	result &= RegisterDevice<M68000::M68000>(system, L"Processor.68000", L"M68000");
	result &= RegisterDevice<Z80::Z80>(system, L"Processor.Z80", L"Z80");

	// Video and audio
	result &= RegisterDevice<S315_5313>(system, L"Video.315-5313", L"S315-5313");
	result &= RegisterDevice<YM2612>(system, L"Audio.YM2612", L"YM2612");
	result &= RegisterDevice<SN76489>(system, L"Audio.SN76489", L"SN76489");

	// Mega Drive IO and bus
	result &= RegisterDevice<A10000>(system, L"System.Bus.MegaDriveBusArbiter", L"A10000");
	result &= RegisterDevice<MDBusArbiter>(system, L"System.Bus.MegaDriveBusArbiter", L"MDBusArbiter");
	result &= RegisterDevice<MDControl3>(system, L"Peripheral.Control.MegaDrive", L"MDControl3");
	result &= RegisterDevice<MDControl6>(system, L"Peripheral.Control.MegaDrive", L"MDControl6");

	// Memory
	result &= RegisterDevice<ROM8>(system, L"Memory.ROM", L"ROM8");
	result &= RegisterDevice<ROM16>(system, L"Memory.ROM", L"ROM16");
	result &= RegisterDevice<ROM32>(system, L"Memory.ROM", L"ROM32");
	result &= RegisterDevice<ROM8Variable>(system, L"Memory.ROM", L"ROM8Variable");
	result &= RegisterDevice<ROM16Variable>(system, L"Memory.ROM", L"ROM16Variable");
	result &= RegisterDevice<ROM32Variable>(system, L"Memory.ROM", L"ROM32Variable");
	result &= RegisterDevice<RAM8>(system, L"Memory.RAM", L"RAM8");
	result &= RegisterDevice<RAM16>(system, L"Memory.RAM", L"RAM16");
	result &= RegisterDevice<RAM32>(system, L"Memory.RAM", L"RAM32");
	result &= RegisterDevice<RAM8Variable>(system, L"Memory.RAM", L"RAM8Variable");
	result &= RegisterDevice<RAM16Variable>(system, L"Memory.RAM", L"RAM16Variable");
	result &= RegisterDevice<RAM32Variable>(system, L"Memory.RAM", L"RAM32Variable");
	result &= RegisterDevice<SharedRAM>(system, L"Memory.RAM", L"SharedRAM");
	result &= RegisterDevice<TimedBufferIntDevice>(system, L"Memory.RAM", L"TimedBufferIntDevice");

	return result;
}
