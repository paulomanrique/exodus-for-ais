#include "Tools.h"
#include "TextCodec.h"
#include "Processor/Processor.pkg"
#include <list>

namespace ExodusMcp {

namespace {

//----------------------------------------------------------------------------------------------------------------------
// Condition naming. The SDK's condition enumeration is shared by breakpoints and
// watchpoints and describes how the one or two location operands are compared:
//
//   equal            location == data1
//   greater          location >  data1
//   less             location <  data1
//   greater_and_less data1 < location < data2, which is how a range is expressed
//
// The names are spelled out in the tool schema so that a caller never has to guess which
// operand a condition uses.
IBreakpoint::Condition ParseCondition(const std::string& name, bool& recognized)
{
	recognized = true;
	if (name == "equal")            { return IBreakpoint::Condition::Equal; }
	if (name == "greater")          { return IBreakpoint::Condition::Greater; }
	if (name == "less")             { return IBreakpoint::Condition::Less; }
	if (name == "greater_and_less") { return IBreakpoint::Condition::GreaterAndLess; }
	recognized = false;
	return IBreakpoint::Condition::Equal;
}

//----------------------------------------------------------------------------------------------------------------------
std::string ConditionName(IBreakpoint::Condition condition)
{
	switch (condition)
	{
	case IBreakpoint::Condition::Equal:          return "equal";
	case IBreakpoint::Condition::Greater:        return "greater";
	case IBreakpoint::Condition::Less:           return "less";
	case IBreakpoint::Condition::GreaterAndLess: return "greater_and_less";
	}
	return "unknown";
}

//----------------------------------------------------------------------------------------------------------------------
std::string WatchpointConditionName(IWatchpoint::Condition condition)
{
	switch (condition)
	{
	case IWatchpoint::Condition::Equal:          return "equal";
	case IWatchpoint::Condition::Greater:        return "greater";
	case IWatchpoint::Condition::Less:           return "less";
	case IWatchpoint::Condition::GreaterAndLess: return "greater_and_less";
	}
	return "unknown";
}

//----------------------------------------------------------------------------------------------------------------------
Json DescribeBreakpoint(const std::string& handle, const Session::DeviceEntry& deviceEntry, IBreakpoint& breakpoint)
{
	unsigned int addressCharWidth = deviceEntry.processor->GetAddressBusCharWidth();

	Json result = Json::MakeObject();
	result.Set("handle", handle);
	result.Set("device", deviceEntry.handle);
	result.Set("device_instance_name", ToUtf8(deviceEntry.instanceName));
	result.Set("name", ToUtf8(breakpoint.GetName()));
	result.Set("enabled", breakpoint.GetEnabled());
	result.Set("break", breakpoint.GetBreakEvent());
	result.Set("log", breakpoint.GetLogEvent());
	result.Set("condition", ConditionName(breakpoint.GetLocationCondition()));
	result.Set("condition_negated", breakpoint.GetLocationConditionNot());
	ToolSupport::SetAddress(result, "address", breakpoint.GetLocationConditionData1(), addressCharWidth);
	if (breakpoint.GetLocationCondition() == IBreakpoint::Condition::GreaterAndLess)
	{
		ToolSupport::SetAddress(result, "address_end", breakpoint.GetLocationConditionData2(), addressCharWidth);
	}
	ToolSupport::SetAddress(result, "address_mask", breakpoint.GetLocationMask(), addressCharWidth);
	// The hit counter is the reason to set a breakpoint that does not break: it counts how
	// often a location is reached over a run.
	result.Set("hit_count", breakpoint.GetHitCounter());
	result.Set("break_on_counter", breakpoint.GetBreakOnCounter());
	result.Set("break_counter", breakpoint.GetBreakCounter());
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
Json DescribeWatchpoint(const std::string& handle, const Session::DeviceEntry& deviceEntry, IWatchpoint& watchpoint)
{
	unsigned int addressCharWidth = deviceEntry.processor->GetAddressBusCharWidth();

	Json result = Json::MakeObject();
	result.Set("handle", handle);
	result.Set("device", deviceEntry.handle);
	result.Set("device_instance_name", ToUtf8(deviceEntry.instanceName));
	result.Set("name", ToUtf8(watchpoint.GetName()));
	result.Set("enabled", watchpoint.GetEnabled());
	result.Set("break", watchpoint.GetBreakEvent());
	result.Set("log", watchpoint.GetLogEvent());
	result.Set("on_read", watchpoint.GetOnRead());
	result.Set("on_write", watchpoint.GetOnWrite());
	result.Set("condition", WatchpointConditionName(watchpoint.GetLocationCondition()));
	result.Set("condition_negated", watchpoint.GetLocationConditionNot());
	ToolSupport::SetAddress(result, "address", watchpoint.GetLocationConditionData1(), addressCharWidth);
	if (watchpoint.GetLocationCondition() == IWatchpoint::Condition::GreaterAndLess)
	{
		ToolSupport::SetAddress(result, "address_end", watchpoint.GetLocationConditionData2(), addressCharWidth);
	}
	ToolSupport::SetAddress(result, "address_mask", watchpoint.GetLocationMask(), addressCharWidth);
	result.Set("hit_count", watchpoint.GetHitCounter());
	result.Set("break_on_counter", watchpoint.GetBreakOnCounter());
	result.Set("break_counter", watchpoint.GetBreakCounter());
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// Reads the location condition arguments shared by breakpoint.create and watchpoint.create.
// Returns false with errorMessage set on anything invalid.
bool ReadLocationArguments(const Json& arguments, IBreakpoint::Condition& condition, unsigned int& address, unsigned int& addressEnd, unsigned int& addressMask, std::string& errorMessage)
{
	std::string conditionName = Args::OptionalString(arguments, "condition", "equal");
	bool recognized = false;
	condition = ParseCondition(conditionName, recognized);
	if (!recognized)
	{
		errorMessage = "argument \"condition\" must be one of equal, greater, less, greater_and_less";
		return false;
	}

	if (!Args::RequireUInt(arguments, "address", address, errorMessage))
	{
		return false;
	}
	if (!Args::OptionalUInt(arguments, "address_end", 0, addressEnd, errorMessage))
	{
		return false;
	}
	// A mask of zero would match nothing, so an absent mask means "compare every bit"
	// rather than the literal zero the SDK would otherwise store.
	if (!Args::OptionalUInt(arguments, "address_mask", 0xFFFFFFFFu, addressMask, errorMessage))
	{
		return false;
	}

	if ((condition == IBreakpoint::Condition::GreaterAndLess) && !arguments.Has("address_end"))
	{
		errorMessage = "condition \"greater_and_less\" needs \"address_end\" as well as \"address\"";
		return false;
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
// breakpoint.create
//----------------------------------------------------------------------------------------------------------------------
Json BreakpointCreate(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	if (!session.RequireStopped(errorMessage))
	{
		return result;
	}

	std::string deviceReference;
	if (!Args::RequireString(arguments, "device", deviceReference, errorMessage))
	{
		return result;
	}
	const Session::DeviceEntry* deviceEntry = session.ResolveProcessor(deviceReference, errorMessage);
	if (deviceEntry == 0)
	{
		return result;
	}

	IBreakpoint::Condition condition;
	unsigned int address = 0;
	unsigned int addressEnd = 0;
	unsigned int addressMask = 0;
	if (!ReadLocationArguments(arguments, condition, address, addressEnd, addressMask, errorMessage))
	{
		return result;
	}

	IProcessor& processor = *deviceEntry->processor;
	IBreakpoint* breakpoint = processor.CreateBreakpoint();
	if (breakpoint == 0)
	{
		errorMessage = "the processor refused to create a breakpoint";
		return result;
	}

	breakpoint->SetLocationCondition(condition);
	breakpoint->SetLocationConditionData1(address);
	breakpoint->SetLocationConditionData2(addressEnd);
	breakpoint->SetLocationMask(addressMask);
	breakpoint->SetLocationConditionNot(Args::OptionalBool(arguments, "negate", false));
	breakpoint->SetEnabled(Args::OptionalBool(arguments, "enabled", true));
	// Breaking is the default, but a breakpoint that only counts hits or only logs is a
	// legitimate and useful configuration, so both are separately controllable.
	breakpoint->SetBreakEvent(Args::OptionalBool(arguments, "break", true));
	breakpoint->SetLogEvent(Args::OptionalBool(arguments, "log", false));

	unsigned int breakCounter = 0;
	if (!Args::OptionalUInt(arguments, "break_after_hits", 0, breakCounter, errorMessage))
	{
		processor.DeleteBreakpoint(breakpoint);
		return result;
	}
	if (breakCounter > 0)
	{
		breakpoint->SetBreakOnCounter(true);
		breakpoint->SetBreakCounter(breakCounter);
	}

	std::string name = Args::OptionalString(arguments, "name", std::string());
	if (name.empty())
	{
		// The SDK can name a breakpoint after its own condition, which produces something
		// more informative than an empty string in later listings.
		breakpoint->SetName(breakpoint->GenerateName());
	}
	else
	{
		breakpoint->SetName(FromUtf8(name));
	}

	std::string handle = session.RegisterBreakpoint(*deviceEntry, breakpoint);
	result = DescribeBreakpoint(handle, *deviceEntry, *breakpoint);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// breakpoint.list
//----------------------------------------------------------------------------------------------------------------------
Json BreakpointList(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	if (!session.RequireStopped(errorMessage))
	{
		return result;
	}

	// With no device named, every processor is listed. That is the useful default: a
	// caller wanting to know what is set does not usually want to ask per processor.
	std::string deviceReference = Args::OptionalString(arguments, "device", std::string());

	Json breakpoints = Json::MakeArray();
	for (const Session::DeviceEntry& deviceEntry : session.GetDevices())
	{
		if (deviceEntry.processor == 0)
		{
			continue;
		}
		if (!deviceReference.empty())
		{
			const Session::DeviceEntry* requested = session.ResolveDevice(deviceReference, errorMessage);
			if (requested == 0)
			{
				return result;
			}
			if (requested->handle != deviceEntry.handle)
			{
				continue;
			}
		}

		std::list<IBreakpoint*> breakpointList = deviceEntry.processor->GetBreakpointList();
		for (IBreakpoint* breakpoint : breakpointList)
		{
			if (breakpoint == 0)
			{
				continue;
			}
			// A breakpoint the daemon has not seen before still gets a handle here, so
			// that anything created through another path is addressable.
			std::string handle = session.HandleForBreakpoint(deviceEntry, breakpoint);
			breakpoints.Push(DescribeBreakpoint(handle, deviceEntry, *breakpoint));
		}
	}

	result.Set("breakpoints", breakpoints);
	result.Set("count", breakpoints.Size());
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// breakpoint.delete
//----------------------------------------------------------------------------------------------------------------------
Json BreakpointDelete(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	if (!session.RequireStopped(errorMessage))
	{
		return result;
	}

	std::string handle;
	if (!Args::RequireString(arguments, "handle", handle, errorMessage))
	{
		return result;
	}

	const Session::DeviceEntry* deviceEntry = 0;
	IBreakpoint* breakpoint = session.ResolveBreakpoint(handle, deviceEntry, errorMessage);
	if (breakpoint == 0)
	{
		return result;
	}

	deviceEntry->processor->DeleteBreakpoint(breakpoint);
	// The handle is dropped only after the object is gone, so there is no window in which
	// it resolves to freed memory.
	session.ReleaseBreakpoint(handle);

	result.Set("handle", handle);
	result.Set("deleted", true);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// watchpoint.create
//----------------------------------------------------------------------------------------------------------------------
Json WatchpointCreate(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	if (!session.RequireStopped(errorMessage))
	{
		return result;
	}

	std::string deviceReference;
	if (!Args::RequireString(arguments, "device", deviceReference, errorMessage))
	{
		return result;
	}
	const Session::DeviceEntry* deviceEntry = session.ResolveProcessor(deviceReference, errorMessage);
	if (deviceEntry == 0)
	{
		return result;
	}

	IBreakpoint::Condition condition;
	unsigned int address = 0;
	unsigned int addressEnd = 0;
	unsigned int addressMask = 0;
	if (!ReadLocationArguments(arguments, condition, address, addressEnd, addressMask, errorMessage))
	{
		return result;
	}

	bool onRead = Args::OptionalBool(arguments, "on_read", true);
	bool onWrite = Args::OptionalBool(arguments, "on_write", true);
	if (!onRead && !onWrite)
	{
		errorMessage = "a watchpoint with both \"on_read\" and \"on_write\" false would never fire";
		return result;
	}

	IProcessor& processor = *deviceEntry->processor;
	IWatchpoint* watchpoint = processor.CreateWatchpoint();
	if (watchpoint == 0)
	{
		errorMessage = "the processor refused to create a watchpoint";
		return result;
	}

	// The condition enumerations are distinct types but share their enumerators, so the
	// value is mapped across explicitly rather than cast.
	IWatchpoint::Condition watchpointCondition = IWatchpoint::Condition::Equal;
	switch (condition)
	{
	case IBreakpoint::Condition::Equal:          watchpointCondition = IWatchpoint::Condition::Equal; break;
	case IBreakpoint::Condition::Greater:        watchpointCondition = IWatchpoint::Condition::Greater; break;
	case IBreakpoint::Condition::Less:           watchpointCondition = IWatchpoint::Condition::Less; break;
	case IBreakpoint::Condition::GreaterAndLess: watchpointCondition = IWatchpoint::Condition::GreaterAndLess; break;
	}

	watchpoint->SetLocationCondition(watchpointCondition);
	watchpoint->SetLocationConditionData1(address);
	watchpoint->SetLocationConditionData2(addressEnd);
	watchpoint->SetLocationMask(addressMask);
	watchpoint->SetLocationConditionNot(Args::OptionalBool(arguments, "negate", false));
	watchpoint->SetEnabled(Args::OptionalBool(arguments, "enabled", true));
	watchpoint->SetBreakEvent(Args::OptionalBool(arguments, "break", true));
	watchpoint->SetLogEvent(Args::OptionalBool(arguments, "log", false));
	watchpoint->SetOnRead(onRead);
	watchpoint->SetOnWrite(onWrite);

	unsigned int breakCounter = 0;
	if (!Args::OptionalUInt(arguments, "break_after_hits", 0, breakCounter, errorMessage))
	{
		processor.DeleteWatchpoint(watchpoint);
		return result;
	}
	if (breakCounter > 0)
	{
		watchpoint->SetBreakOnCounter(true);
		watchpoint->SetBreakCounter(breakCounter);
	}

	std::string name = Args::OptionalString(arguments, "name", std::string());
	if (name.empty())
	{
		watchpoint->SetName(watchpoint->GenerateName());
	}
	else
	{
		watchpoint->SetName(FromUtf8(name));
	}

	std::string handle = session.RegisterWatchpoint(*deviceEntry, watchpoint);
	result = DescribeWatchpoint(handle, *deviceEntry, *watchpoint);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// watchpoint.list
//----------------------------------------------------------------------------------------------------------------------
Json WatchpointList(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	if (!session.RequireStopped(errorMessage))
	{
		return result;
	}

	std::string deviceReference = Args::OptionalString(arguments, "device", std::string());

	Json watchpoints = Json::MakeArray();
	for (const Session::DeviceEntry& deviceEntry : session.GetDevices())
	{
		if (deviceEntry.processor == 0)
		{
			continue;
		}
		if (!deviceReference.empty())
		{
			const Session::DeviceEntry* requested = session.ResolveDevice(deviceReference, errorMessage);
			if (requested == 0)
			{
				return result;
			}
			if (requested->handle != deviceEntry.handle)
			{
				continue;
			}
		}

		std::list<IWatchpoint*> watchpointList = deviceEntry.processor->GetWatchpointList();
		for (IWatchpoint* watchpoint : watchpointList)
		{
			if (watchpoint == 0)
			{
				continue;
			}
			std::string handle = session.HandleForWatchpoint(deviceEntry, watchpoint);
			watchpoints.Push(DescribeWatchpoint(handle, deviceEntry, *watchpoint));
		}
	}

	result.Set("watchpoints", watchpoints);
	result.Set("count", watchpoints.Size());
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// watchpoint.delete
//----------------------------------------------------------------------------------------------------------------------
Json WatchpointDelete(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	if (!session.RequireStopped(errorMessage))
	{
		return result;
	}

	std::string handle;
	if (!Args::RequireString(arguments, "handle", handle, errorMessage))
	{
		return result;
	}

	const Session::DeviceEntry* deviceEntry = 0;
	IWatchpoint* watchpoint = session.ResolveWatchpoint(handle, deviceEntry, errorMessage);
	if (watchpoint == 0)
	{
		return result;
	}

	deviceEntry->processor->DeleteWatchpoint(watchpoint);
	session.ReleaseWatchpoint(handle);

	result.Set("handle", handle);
	result.Set("deleted", true);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// Schema shared by breakpoint.create and watchpoint.create
//----------------------------------------------------------------------------------------------------------------------
void AddLocationSchema(Json& schema)
{
	Schema::Property(schema, "address", "string", "Address to match. A number, or a string such as \"0x1000\".", true);
	Schema::EnumProperty(schema, "condition", {"equal", "greater", "less", "greater_and_less"},
		"How the address is compared. \"equal\" matches one address; \"greater\" and \"less\" match everything "
		"above or below it; \"greater_and_less\" matches the open range between \"address\" and \"address_end\". "
		"Defaults to \"equal\".", false);
	Schema::Property(schema, "address_end", "string", "Upper bound, required only for condition \"greater_and_less\".", false);
	Schema::Property(schema, "address_mask", "string",
		"Bits of the address to compare. Defaults to all bits. Use this to match a mirrored region.", false);
	Schema::Property(schema, "negate", "boolean", "Invert the condition, matching every address it would otherwise reject. Defaults to false.", false);
	Schema::Property(schema, "enabled", "boolean", "Whether it is active. Defaults to true.", false);
	Schema::Property(schema, "break", "boolean", "Halt the emulator when it fires. Defaults to true. Set false to count or log hits without stopping.", false);
	Schema::Property(schema, "log", "boolean", "Write an entry to the system event log when it fires. Defaults to false.", false);
	Schema::IntegerProperty(schema, "break_after_hits", "Fire only after this many hits, rather than on the first. Defaults to 0, meaning break on every hit.", false, 0);
	Schema::Property(schema, "name", "string", "A label for later listings. Defaults to a name generated from the condition.", false);
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
// Registration
//----------------------------------------------------------------------------------------------------------------------
void RegisterBreakpointTools(ToolRegistry& registry)
{
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name, from cpu.list.", true);
		AddLocationSchema(schema);
		registry.Add("breakpoint.create",
			"Set an execution breakpoint on a processor. Returns an opaque handle for later use. A breakpoint that "
			"fires while the emulator is free-running halts it, which run.status then reports. Requires the "
			"emulator to be stopped.",
			schema, &BreakpointCreate);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Restrict the listing to one processor. Defaults to every processor.", false);
		registry.Add("breakpoint.list",
			"List the breakpoints currently set, with each one's handle, condition and hit count. Requires the "
			"emulator to be stopped.",
			schema, &BreakpointList);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "handle", "string", "Breakpoint handle, from breakpoint.create or breakpoint.list.", true);
		registry.Add("breakpoint.delete",
			"Delete a breakpoint by handle. The handle becomes invalid. Requires the emulator to be stopped.",
			schema, &BreakpointDelete);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name, from cpu.list.", true);
		AddLocationSchema(schema);
		Schema::Property(schema, "on_read", "boolean", "Fire on reads. Defaults to true.", false);
		Schema::Property(schema, "on_write", "boolean", "Fire on writes. Defaults to true.", false);
		registry.Add("watchpoint.create",
			"Set a memory watchpoint on a processor, firing on reads, writes, or both. Returns an opaque handle. "
			"Requires the emulator to be stopped.",
			schema, &WatchpointCreate);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Restrict the listing to one processor. Defaults to every processor.", false);
		registry.Add("watchpoint.list",
			"List the watchpoints currently set, with each one's handle, condition and hit count. Requires the "
			"emulator to be stopped.",
			schema, &WatchpointList);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "handle", "string", "Watchpoint handle, from watchpoint.create or watchpoint.list.", true);
		registry.Add("watchpoint.delete",
			"Delete a watchpoint by handle. The handle becomes invalid. Requires the emulator to be stopped.",
			schema, &WatchpointDelete);
	}
}

} // namespace ExodusMcp
