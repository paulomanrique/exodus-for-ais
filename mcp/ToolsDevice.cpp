#include "Tools.h"
#include "GenericAccessBridge.h"
#include "TextCodec.h"
#include "GenericAccess/GenericAccess.pkg"
#include "DeviceInterface/DeviceInterface.pkg"

namespace ExodusMcp {

namespace {

//----------------------------------------------------------------------------------------------------------------------
// Every device.* tool starts the same way: the emulator has to be stopped, the device
// reference has to resolve, and the device has to actually implement the reflection
// interface. A device that does not is not an error in the daemon; it simply publishes
// nothing, and saying so plainly is more useful than a cast failure.
IGenericAccess* ResolveGenericAccess(Session& session, const Json& arguments, const Session::DeviceEntry*& deviceEntry, std::string& errorMessage)
{
	deviceEntry = 0;
	if (!session.RequireStopped(errorMessage))
	{
		return 0;
	}

	std::string deviceReference;
	if (!Args::RequireString(arguments, "device", deviceReference, errorMessage))
	{
		return 0;
	}
	deviceEntry = session.ResolveDevice(deviceReference, errorMessage);
	if (deviceEntry == 0)
	{
		return 0;
	}

	// A cross-cast: a device derives from Device and from GenericAccessBase<ISomething>,
	// which are unrelated bases, and IGenericAccess is a virtual base of the second.
	IGenericAccess* genericAccess = dynamic_cast<IGenericAccess*>(deviceEntry->device);
	if (genericAccess == 0)
	{
		errorMessage = "device \"" + deviceReference + "\" does not publish reflection data, so its state cannot be reached generically";
		return 0;
	}
	return genericAccess;
}

//----------------------------------------------------------------------------------------------------------------------
// device.describe
//----------------------------------------------------------------------------------------------------------------------
Json DeviceDescribe(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();

	const Session::DeviceEntry* deviceEntry = 0;
	IGenericAccess* genericAccess = ResolveGenericAccess(session, arguments, deviceEntry, errorMessage);
	if (genericAccess == 0)
	{
		return result;
	}

	// Values are off by default. A description is a schema, and a caller asking what a
	// device exposes usually does not want a full state dump in the same breath; when they
	// do, one flag gets it.
	bool includeValues = Args::OptionalBool(arguments, "include_values", false);

	GenericAccessBridge bridge(*genericAccess);
	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("pages", bridge.DescribePages(includeValues));
	result.Set("note", "every entry is addressed by its \"path\", which is what device.read, device.write and device.execute_command take. Paths are exact and case sensitive.");
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// device.read
//----------------------------------------------------------------------------------------------------------------------
Json DeviceRead(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();

	const Session::DeviceEntry* deviceEntry = 0;
	IGenericAccess* genericAccess = ResolveGenericAccess(session, arguments, deviceEntry, errorMessage);
	if (genericAccess == 0)
	{
		return result;
	}

	std::string path;
	if (!Args::RequireString(arguments, "path", path, errorMessage))
	{
		return result;
	}

	GenericAccessBridge bridge(*genericAccess);
	Json value;
	if (!bridge.ReadEntry(path, value, errorMessage))
	{
		return result;
	}

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	for (const auto& member : value.Members())
	{
		result.Set(member.first, member.second);
	}
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// device.write
//----------------------------------------------------------------------------------------------------------------------
Json DeviceWrite(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();

	const Session::DeviceEntry* deviceEntry = 0;
	IGenericAccess* genericAccess = ResolveGenericAccess(session, arguments, deviceEntry, errorMessage);
	if (genericAccess == 0)
	{
		return result;
	}

	std::string path;
	if (!Args::RequireString(arguments, "path", path, errorMessage))
	{
		return result;
	}
	if (!arguments.Has("value"))
	{
		errorMessage = "argument \"value\" is required";
		return result;
	}

	GenericAccessBridge bridge(*genericAccess);

	// The value before the write is reported alongside the value after it. A device is
	// free to clamp, mask or ignore what it is given, and showing both is the only honest
	// way to say what actually happened.
	Json previousValue;
	std::string readErrorMessage;
	bool hadPreviousValue = bridge.ReadEntry(path, previousValue, readErrorMessage);

	if (!bridge.WriteEntry(path, arguments["value"], errorMessage))
	{
		return result;
	}

	Json newValue;
	bool hasNewValue = bridge.ReadEntry(path, newValue, readErrorMessage);

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("path", path);
	if (hadPreviousValue)
	{
		result.Set("previous_value", previousValue["value"]);
		result.Set("previous_display", previousValue["display"]);
	}
	if (hasNewValue)
	{
		result.Set("value", newValue["value"]);
		result.Set("display", newValue["display"]);
		// Whether the write took effect as asked. A device that clamped or ignored the
		// value shows up here rather than being reported as a plain success.
		result.Set("changed", !hadPreviousValue || (newValue["display"].AsString() != previousValue["display"].AsString()));
	}
	ToolSupport::AttachEventLog(session, result);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// device.execute_command
//----------------------------------------------------------------------------------------------------------------------
Json DeviceExecuteCommand(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();

	const Session::DeviceEntry* deviceEntry = 0;
	IGenericAccess* genericAccess = ResolveGenericAccess(session, arguments, deviceEntry, errorMessage);
	if (genericAccess == 0)
	{
		return result;
	}

	std::string path;
	if (!Args::RequireString(arguments, "path", path, errorMessage))
	{
		return result;
	}

	GenericAccessBridge bridge(*genericAccess);
	if (!bridge.ExecuteCommand(path, errorMessage))
	{
		return result;
	}

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("path", path);
	result.Set("executed", true);
	// Some commands destroy objects the daemon has handed out handles for; the processor's
	// "Delete All Breakpoints" command is the obvious one. Handles are validated against
	// the device's own list on every use, so a handle killed this way reports itself as
	// stale rather than misbehaving, but a caller is better off being told to re-list.
	result.Set("note", "a command may invalidate breakpoint or watchpoint handles; re-list them with breakpoint.list or watchpoint.list if this command could have deleted any");
	ToolSupport::AttachEventLog(session, result);
	return result;
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
// Registration
//----------------------------------------------------------------------------------------------------------------------
void RegisterDeviceTools(ToolRegistry& registry)
{
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Device handle or instance name, from session.info.", true);
		Schema::Property(schema, "include_values", "boolean", "Also read every entry's current value. Defaults to false, which returns only the schema.", false);
		registry.Add("device.describe",
			"Describe everything a device exposes about its own state, generated at runtime from the device's "
			"reflection data rather than from anything hardcoded. Returns each page's data entries and commands "
			"with their path, declared type, limits and display mode. Works for any device that publishes "
			"reflection data, including the VDP, YM2612 and PSG, not just processors.",
			schema, &DeviceDescribe);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Device handle or instance name.", true);
		Schema::Property(schema, "path", "string",
			"Entry path from device.describe, for example \"Registers/User Registers/Address Registers/A0\". "
			"Exact and case sensitive.", true);
		registry.Add("device.read",
			"Read one entry of a device's state by path. Returns the typed value and the string the device would "
			"display, which differ when the device formats in hexadecimal. Requires the emulator to be stopped.",
			schema, &DeviceRead);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Device handle or instance name.", true);
		Schema::Property(schema, "path", "string", "Entry path from device.describe.", true);
		Schema::Property(schema, "value", "string",
			"The value to write. A number or boolean is written as that type; a string is parsed by the device "
			"using its own display mode, so \"0x1234\" works on an entry displayed in hexadecimal.", true);
		registry.Add("device.write",
			"Write one entry of a device's state by path. Reports the value before and after, and whether it "
			"actually changed, because a device may clamp or ignore what it is given. Requires the emulator to be stopped.",
			schema, &DeviceWrite);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Device handle or instance name.", true);
		Schema::Property(schema, "path", "string", "Command path from device.describe.", true);
		registry.Add("device.execute_command",
			"Execute one of a device's published commands by path. Requires the emulator to be stopped.",
			schema, &DeviceExecuteCommand);
	}
}

} // namespace ExodusMcp
