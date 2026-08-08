#include "Tools.h"
#include "TextCodec.h"
#include "Processor/Processor.pkg"
#include <vector>

namespace ExodusMcp {

namespace {

// A cap on how many trace entries one call may return. A full trace buffer serialized in
// one response is large enough to be useless to a model, so a request is windowed and the
// response says so.
const unsigned int MaximumTraceEntries = 10000;

//----------------------------------------------------------------------------------------------------------------------
Json DescribeTraceSettings(const Session::DeviceEntry& deviceEntry)
{
	IProcessor& processor = *deviceEntry.processor;
	Json settings = Json::MakeObject();
	settings.Set("enabled", processor.GetTraceEnabled());
	settings.Set("disassemble", processor.GetTraceDisassemble());
	// The configured ring buffer capacity, not how much of it is in use.
	settings.Set("length", processor.GetTraceLength());
	// The SDK publishes no count for the trace, only the log itself, and Marshal::Ret has
	// to be materialized into a real vector before it can be measured. That copies the
	// whole trace to learn its size, which is wasteful but is the only thing the interface
	// offers.
	std::vector<IProcessor::TraceLogEntry> traceLog = processor.GetTraceLog();
	settings.Set("recorded", (unsigned int)traceLog.size());
	return settings;
}

//----------------------------------------------------------------------------------------------------------------------
// trace.enable
//----------------------------------------------------------------------------------------------------------------------
Json TraceEnable(Session& session, const Json& arguments, std::string& errorMessage)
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
	IProcessor& processor = *deviceEntry->processor;

	unsigned int length = 0;
	if (!Args::OptionalUInt(arguments, "length", processor.GetTraceLength(), length, errorMessage))
	{
		return result;
	}
	if (length == 0)
	{
		errorMessage = "argument \"length\" must be greater than zero";
		return result;
	}

	// The trace is a ring buffer of the given length: once it is full the oldest entry is
	// dropped. So the length is a decision about how far back a caller wants to see, and
	// setting it before enabling avoids resizing a buffer that is already filling.
	processor.SetTraceLength(length);
	// Disassembling each traced instruction is much more expensive than recording its
	// address, but an address-only trace is nearly unreadable, so it defaults to on and
	// can be turned off for a long run.
	processor.SetTraceDisassemble(Args::OptionalBool(arguments, "disassemble", true));
	processor.SetTraceEnabled(true);

	if (Args::OptionalBool(arguments, "clear", true))
	{
		processor.ClearTraceLog();
	}

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("trace", DescribeTraceSettings(*deviceEntry));
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// trace.disable
//----------------------------------------------------------------------------------------------------------------------
Json TraceDisable(Session& session, const Json& arguments, std::string& errorMessage)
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

	// Disabling stops recording but keeps what was recorded, so a caller can stop the
	// trace and then read it. trace.clear is what discards it.
	deviceEntry->processor->SetTraceEnabled(false);

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("trace", DescribeTraceSettings(*deviceEntry));
	result.Set("note", "recording has stopped; the entries already captured are still readable with trace.get until trace.clear");
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// trace.get
//----------------------------------------------------------------------------------------------------------------------
Json TraceGet(Session& session, const Json& arguments, std::string& errorMessage)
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
	IProcessor& processor = *deviceEntry->processor;

	unsigned int limit = 0;
	if (!Args::OptionalUInt(arguments, "limit", 100, limit, errorMessage))
	{
		return result;
	}
	if (limit == 0)
	{
		errorMessage = "argument \"limit\" must be greater than zero";
		return result;
	}
	bool truncated = false;
	if (limit > MaximumTraceEntries)
	{
		limit = MaximumTraceEntries;
		truncated = true;
	}

	// Marshal::Ret has to be materialized into a real vector before it can be indexed.
	std::vector<IProcessor::TraceLogEntry> traceLog = processor.GetTraceLog();

	// The tail is the default, because the end of a trace is what a caller wants after a
	// breakpoint or a crash. The head is available for looking at how a run began.
	bool fromEnd = Args::OptionalString(arguments, "from", "end") != "start";
	size_t startIndex = 0;
	size_t endIndex = traceLog.size();
	if (fromEnd && (traceLog.size() > limit))
	{
		startIndex = traceLog.size() - limit;
	}
	else if (!fromEnd && (traceLog.size() > limit))
	{
		endIndex = limit;
	}

	unsigned int addressCharWidth = processor.GetAddressBusCharWidth();
	Json entries = Json::MakeArray();
	for (size_t entryNo = startIndex; entryNo < endIndex; ++entryNo)
	{
		const IProcessor::TraceLogEntry& traceEntry = traceLog[entryNo];
		Json entry = Json::MakeObject();
		// The index is the position in the whole buffer, not in this window, so that two
		// overlapping reads can be stitched together.
		entry.Set("index", (unsigned long long)entryNo);
		ToolSupport::SetAddress(entry, "address", traceEntry.address, addressCharWidth);
		if (!traceEntry.disassemblyOpcode.empty())
		{
			entry.Set("mnemonic", ToUtf8(traceEntry.disassemblyOpcode));
		}
		if (!traceEntry.disassemblyArgs.empty())
		{
			entry.Set("operands", ToUtf8(traceEntry.disassemblyArgs));
		}
		if (!traceEntry.disassemblyComment.empty())
		{
			entry.Set("comment", ToUtf8(traceEntry.disassemblyComment));
		}
		// The cycle count and the timestamp are what make a trace comparable between two
		// runs, which is the whole point of a cycle-accurate emulator.
		entry.Set("cycle", (unsigned long long)traceEntry.currentCycle);
		entry.Set("time_ns", traceEntry.currentTime);
		entries.Push(entry);
	}

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("trace", DescribeTraceSettings(*deviceEntry));
	result.Set("total", (unsigned long long)traceLog.size());
	result.Set("returned", entries.Size());
	result.Set("from", fromEnd? "end": "start");
	result.Set("entries", entries);
	if (traceLog.size() > (endIndex - startIndex))
	{
		result.Set("windowed", true);
	}
	if (truncated)
	{
		result.Set("truncated_note", "limit was capped at " + std::to_string(MaximumTraceEntries));
	}
	if (traceLog.empty() && !processor.GetTraceEnabled())
	{
		result.Set("hint", "the trace is empty and recording is off; call trace.enable, then run.step_frames, then read it back");
	}
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// trace.clear
//----------------------------------------------------------------------------------------------------------------------
Json TraceClear(Session& session, const Json& arguments, std::string& errorMessage)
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

	std::vector<IProcessor::TraceLogEntry> traceLog = deviceEntry->processor->GetTraceLog();
	unsigned int clearedCount = (unsigned int)traceLog.size();
	deviceEntry->processor->ClearTraceLog();

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("cleared", clearedCount);
	result.Set("trace", DescribeTraceSettings(*deviceEntry));
	return result;
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
// Registration
//----------------------------------------------------------------------------------------------------------------------
void RegisterTraceTools(ToolRegistry& registry)
{
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name, from cpu.list.", true);
		Schema::IntegerProperty(schema, "length",
			"How many instructions the ring buffer holds. Once full, the oldest entry is dropped. Defaults to the "
			"processor's current setting.", false, 0);
		Schema::Property(schema, "disassemble", "boolean",
			"Disassemble each traced instruction as it is recorded. Much more expensive, but an address-only trace "
			"is hard to read. Defaults to true.", false);
		Schema::Property(schema, "clear", "boolean", "Discard any existing entries first. Defaults to true.", false);
		registry.Add("trace.enable",
			"Start recording an instruction trace on a processor. The trace is a ring buffer, so \"length\" decides "
			"how far back it reaches. Run the emulator afterwards, then read it with trace.get. Requires the "
			"emulator to be stopped.",
			schema, &TraceEnable);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name.", true);
		registry.Add("trace.disable",
			"Stop recording an instruction trace. Entries already captured stay readable until trace.clear. "
			"Requires the emulator to be stopped.",
			schema, &TraceDisable);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name.", true);
		Schema::IntegerProperty(schema, "limit", "Maximum number of entries to return. Capped at 10000 per call.", false, 100);
		Schema::EnumProperty(schema, "from", {"end", "start"},
			"Which end of the buffer to read. \"end\" returns the most recent entries, which is what you want after "
			"a breakpoint; \"start\" returns the oldest. Defaults to \"end\".", false);
		registry.Add("trace.get",
			"Read recorded trace entries, each with its address, disassembly, cycle count and timestamp. Entry "
			"indices are positions in the whole buffer, so overlapping reads can be stitched together. Requires "
			"the emulator to be stopped.",
			schema, &TraceGet);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name.", true);
		registry.Add("trace.clear",
			"Discard every recorded trace entry, leaving recording enabled or disabled as it was. Requires the "
			"emulator to be stopped.",
			schema, &TraceClear);
	}
}

} // namespace ExodusMcp
