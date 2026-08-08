#include "Tools.h"
#include "DisassemblyGraph.h"
#include "TextCodec.h"
#include "Processor/Processor.pkg"
#include <fstream>

namespace ExodusMcp {

namespace {

// A default cap on how many regions one JSON export returns inline. A full ROM analysis
// runs to tens of thousands of entries; a response that size is slow to serialize and
// useless to a model. Exporting to a file has no cap.
const unsigned int DefaultMaximumRegions = 2000;

//----------------------------------------------------------------------------------------------------------------------
// Resolves the processor and checks that it can do active disassembly at all. The Z80
// implementation in this build does not, and saying so is more useful than letting every
// subsequent call fail obscurely.
const Session::DeviceEntry* ResolveDisassemblyProcessor(Session& session, const Json& arguments, std::string& errorMessage)
{
	if (!session.RequireStopped(errorMessage))
	{
		return 0;
	}
	std::string deviceReference;
	if (!Args::RequireString(arguments, "device", deviceReference, errorMessage))
	{
		return 0;
	}
	const Session::DeviceEntry* deviceEntry = session.ResolveProcessor(deviceReference, errorMessage);
	if (deviceEntry == 0)
	{
		return 0;
	}
	if (!deviceEntry->processor->ActiveDisassemblySupported())
	{
		errorMessage = "processor \"" + deviceReference + "\" does not implement active disassembly; cpu.list reports which processors do, under \"shape.active_disassembly_supported\"";
		return 0;
	}
	return deviceEntry;
}

//----------------------------------------------------------------------------------------------------------------------
// The current configuration and progress of the pipeline, reported by every tool in the
// group so that a caller always knows where it stands.
Json DescribeDisassemblyState(const Session::DeviceEntry& deviceEntry)
{
	IProcessor& processor = *deviceEntry.processor;
	unsigned int addressCharWidth = processor.GetAddressBusCharWidth();

	Json recording = Json::MakeObject();
	recording.Set("enabled", processor.ActiveDisassemblyEnabled());
	ToolSupport::SetAddress(recording, "start", processor.GetActiveDisassemblyStartLocation(), addressCharWidth);
	ToolSupport::SetAddress(recording, "end", processor.GetActiveDisassemblyEndLocation(), addressCharWidth);
	recording.Set("recorded_items", processor.GetActiveDisassemblyRecordedItemCount());

	Json analysisRange = Json::MakeObject();
	ToolSupport::SetAddress(analysisRange, "start", processor.GetActiveDisassemblyAnalysisStartLocation(), addressCharWidth);
	ToolSupport::SetAddress(analysisRange, "end", processor.GetActiveDisassemblyAnalysisEndLocation(), addressCharWidth);

	Json options = Json::MakeObject();
	options.Set("analyze_code", processor.GetActiveDisassemblyAnalyzeCode());
	options.Set("analyze_data", processor.GetActiveDisassemblyAnalyzeData());
	options.Set("analyze_code_offsets", processor.GetActiveDisassemblyAnalyzeCodeOffsets());
	options.Set("analyze_data_offsets", processor.GetActiveDisassemblyAnalyzeDataOffsets());
	options.Set("analyze_predicted_arrays", processor.GetActiveDisassemblyAnalyzePredictedArrays());
	options.Set("analyze_predicted_jump_tables", processor.GetActiveDisassemblyAnalyzePredictedJumpTables());
	options.Set("explore_code_paths", processor.GetActiveDisassemblyExploreCodePaths());
	options.Set("label_substitution", processor.GetActiveDisassemblyPerformLabelSubstitution());
	options.Set("detect_offsets", processor.GetActiveDisassemblyDetectOffsets());
	options.Set("detect_jump_tables", processor.GetActiveDisassemblyDetectJumpTables());
	options.Set("detect_data", processor.GetActiveDisassemblyDetectData());
	options.Set("detect_data_arrays", processor.GetActiveDisassemblyDetectDataArrays());
	options.Set("detect_text_data", processor.GetActiveDisassemblyDetectTextData());
	options.Set("minimum_array_entry_count", processor.GetActiveDisassemblyMinimumArrayEntryCount());
	options.Set("offset_array_increase_tolerance", processor.GetActiveDisassemblyOffsetArrayIncreaseTolerance());
	options.Set("offset_array_distance_tolerance", processor.GetActiveDisassemblyOffsetArrayDistanceTolerance());
	options.Set("jump_table_distance_tolerance", processor.GetActiveDisassemblyJumpTableDistanceTolerance());

	Json counts = Json::MakeObject();
	counts.Set("code", processor.GetActiveDisassemblyAnalysisCodeEntryCount());
	counts.Set("predicted_code", processor.GetActiveDisassemblyAnalysisPredictedCodeEntryCount());
	counts.Set("offset", processor.GetActiveDisassemblyAnalysisOffsetEntryCount());
	counts.Set("predicted_offset", processor.GetActiveDisassemblyAnalysisPredictedOffsetEntryCount());
	counts.Set("data", processor.GetActiveDisassemblyAnalysisDataEntryCount());
	counts.Set("predicted_data", processor.GetActiveDisassemblyAnalysisPredictedDataEntryCount());
	counts.Set("label", processor.GetActiveDisassemblyAnalysisLabelEntryCount());
	counts.Set("predicted_label", processor.GetActiveDisassemblyAnalysisPredictedLabelEntryCount());

	Json state = Json::MakeObject();
	state.Set("recording", recording);
	state.Set("analysis_range", analysisRange);
	state.Set("options", options);
	state.Set("analysis_counts", counts);
	return state;
}

//----------------------------------------------------------------------------------------------------------------------
// Applies whichever configuration arguments were supplied, leaving the rest alone. Every
// one is optional, so a caller can change one setting without restating the others.
bool ApplyConfiguration(IProcessor& processor, const Json& arguments, std::string& errorMessage)
{
	unsigned int value = 0;
	double doubleValue = 0.0;

	// The recording range has to be set before active disassembly is enabled: enabling
	// sizes an array from it, and a zero or inverted range makes EnableActiveDisassembly
	// return without doing anything.
	if (arguments.Has("start"))
	{
		if (!Args::RequireUInt(arguments, "start", value, errorMessage)) { return false; }
		processor.SetActiveDisassemblyStartLocation(value);
		// The analysis range tracks the recording range unless it was set separately,
		// which is what the Windows debugger does and what a caller almost always wants.
		if (!arguments.Has("analysis_start"))
		{
			processor.SetActiveDisassemblyAnalysisStartLocation(value);
		}
	}
	if (arguments.Has("end"))
	{
		if (!Args::RequireUInt(arguments, "end", value, errorMessage)) { return false; }
		processor.SetActiveDisassemblyEndLocation(value);
		if (!arguments.Has("analysis_end"))
		{
			processor.SetActiveDisassemblyAnalysisEndLocation(value);
		}
	}
	if (arguments.Has("analysis_start"))
	{
		if (!Args::RequireUInt(arguments, "analysis_start", value, errorMessage)) { return false; }
		processor.SetActiveDisassemblyAnalysisStartLocation(value);
	}
	if (arguments.Has("analysis_end"))
	{
		if (!Args::RequireUInt(arguments, "analysis_end", value, errorMessage)) { return false; }
		processor.SetActiveDisassemblyAnalysisEndLocation(value);
	}

	if (arguments.Has("analyze_code"))                  { processor.SetActiveDisassemblyAnalyzeCode(Args::OptionalBool(arguments, "analyze_code", true)); }
	if (arguments.Has("analyze_data"))                  { processor.SetActiveDisassemblyAnalyzeData(Args::OptionalBool(arguments, "analyze_data", true)); }
	if (arguments.Has("analyze_code_offsets"))          { processor.SetActiveDisassemblyAnalyzeCodeOffsets(Args::OptionalBool(arguments, "analyze_code_offsets", true)); }
	if (arguments.Has("analyze_data_offsets"))          { processor.SetActiveDisassemblyAnalyzeDataOffsets(Args::OptionalBool(arguments, "analyze_data_offsets", true)); }
	if (arguments.Has("analyze_predicted_arrays"))      { processor.SetActiveDisassemblyAnalyzePredictedArrays(Args::OptionalBool(arguments, "analyze_predicted_arrays", true)); }
	if (arguments.Has("analyze_predicted_jump_tables")) { processor.SetActiveDisassemblyAnalyzePredictedJumpTables(Args::OptionalBool(arguments, "analyze_predicted_jump_tables", true)); }
	if (arguments.Has("explore_code_paths"))            { processor.SetActiveDisassemblyExploreCodePaths(Args::OptionalBool(arguments, "explore_code_paths", true)); }
	if (arguments.Has("label_substitution"))            { processor.SetActiveDisassemblyPerformLabelSubstitution(Args::OptionalBool(arguments, "label_substitution", true)); }
	if (arguments.Has("detect_offsets"))                { processor.SetActiveDisassemblyDetectOffsets(Args::OptionalBool(arguments, "detect_offsets", true)); }
	if (arguments.Has("detect_jump_tables"))            { processor.SetActiveDisassemblyDetectJumpTables(Args::OptionalBool(arguments, "detect_jump_tables", true)); }
	if (arguments.Has("detect_data"))                   { processor.SetActiveDisassemblyDetectData(Args::OptionalBool(arguments, "detect_data", true)); }
	if (arguments.Has("detect_data_arrays"))            { processor.SetActiveDisassemblyDetectDataArrays(Args::OptionalBool(arguments, "detect_data_arrays", true)); }
	if (arguments.Has("detect_text_data"))              { processor.SetActiveDisassemblyDetectTextData(Args::OptionalBool(arguments, "detect_text_data", true)); }

	if (arguments.Has("minimum_array_entry_count"))
	{
		if (!Args::RequireUInt(arguments, "minimum_array_entry_count", value, errorMessage)) { return false; }
		processor.SetActiveDisassemblyMinimumArrayEntryCount(value);
	}
	if (arguments.Has("offset_array_distance_tolerance"))
	{
		if (!Args::RequireUInt(arguments, "offset_array_distance_tolerance", value, errorMessage)) { return false; }
		processor.SetActiveDisassemblyOffsetArrayDistanceTolerance(value);
	}
	if (arguments.Has("jump_table_distance_tolerance"))
	{
		if (!Args::RequireUInt(arguments, "jump_table_distance_tolerance", value, errorMessage)) { return false; }
		processor.SetActiveDisassemblyJumpTableDistanceTolerance(value);
	}
	if (arguments.Has("offset_array_increase_tolerance"))
	{
		if (!Args::OptionalDouble(arguments, "offset_array_increase_tolerance", 0.0, doubleValue, errorMessage)) { return false; }
		processor.SetActiveDisassemblyOffsetArrayIncreaseTolerance(doubleValue);
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
// disasm.configure
//----------------------------------------------------------------------------------------------------------------------
Json DisasmConfigure(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	const Session::DeviceEntry* deviceEntry = ResolveDisassemblyProcessor(session, arguments, errorMessage);
	if (deviceEntry == 0)
	{
		return result;
	}
	if (!ApplyConfiguration(*deviceEntry->processor, arguments, errorMessage))
	{
		return result;
	}

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("state", DescribeDisassemblyState(*deviceEntry));
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// disasm.start
//----------------------------------------------------------------------------------------------------------------------
Json DisasmStart(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	const Session::DeviceEntry* deviceEntry = ResolveDisassemblyProcessor(session, arguments, errorMessage);
	if (deviceEntry == 0)
	{
		return result;
	}
	IProcessor& processor = *deviceEntry->processor;

	// Configuration arguments are accepted here too, so that the common case of setting a
	// range and starting to record is one call rather than two.
	if (!ApplyConfiguration(processor, arguments, errorMessage))
	{
		return result;
	}

	if (Args::OptionalBool(arguments, "clear", true))
	{
		processor.ClearActiveDisassembly();
	}

	unsigned int startLocation = processor.GetActiveDisassemblyStartLocation();
	unsigned int endLocation = processor.GetActiveDisassemblyEndLocation();
	if (endLocation <= startLocation)
	{
		// EnableActiveDisassembly returns silently on an empty or inverted range, leaving
		// recording off with no indication of why. Catching it here turns a confusing
		// no-op into an actionable error.
		errorMessage = "the recording range is empty: \"end\" (" + std::to_string(endLocation) + ") must be greater than \"start\" (" + std::to_string(startLocation) + "). Pass \"start\" and \"end\" to set it.";
		return result;
	}

	processor.EnableActiveDisassembly();
	if (!processor.ActiveDisassemblyEnabled())
	{
		errorMessage = "the processor refused to enable active disassembly over the requested range";
		ToolSupport::AttachEventLog(session, result);
		return result;
	}

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("state", DescribeDisassemblyState(*deviceEntry));
	result.Set("next", "run the emulator with run.step_frames so execution is recorded, then call disasm.analyze");
	ToolSupport::AttachEventLog(session, result);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// disasm.stop
//----------------------------------------------------------------------------------------------------------------------
Json DisasmStop(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	const Session::DeviceEntry* deviceEntry = ResolveDisassemblyProcessor(session, arguments, errorMessage);
	if (deviceEntry == 0)
	{
		return result;
	}

	deviceEntry->processor->DisableActiveDisassembly();
	// Stopping keeps what was recorded, so an analysis can still be run afterwards.
	// disasm.start with "clear" is what discards it.
	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("state", DescribeDisassemblyState(*deviceEntry));
	result.Set("note", "recording has stopped; what was recorded is retained and can still be analyzed");
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// disasm.analyze
//----------------------------------------------------------------------------------------------------------------------
Json DisasmAnalyze(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	const Session::DeviceEntry* deviceEntry = ResolveDisassemblyProcessor(session, arguments, errorMessage);
	if (deviceEntry == 0)
	{
		return result;
	}
	IProcessor& processor = *deviceEntry->processor;

	if (!ApplyConfiguration(processor, arguments, errorMessage))
	{
		return result;
	}

	unsigned int recordedItemCount = processor.GetActiveDisassemblyRecordedItemCount();
	if (recordedItemCount == 0)
	{
		// Analyzing nothing succeeds and produces an empty result, which reads like a bug
		// in the analysis rather than a missing step. Say what is actually wrong.
		errorMessage = "nothing has been recorded, so there is nothing to analyze; call disasm.start, then run the emulator with run.step_frames, then analyze";
		result.Set("state", DescribeDisassemblyState(*deviceEntry));
		return result;
	}

	if (!processor.PerformActiveDisassemblyAnalysis())
	{
		errorMessage = "the analysis failed; see the event log";
		ToolSupport::AttachEventLog(session, result);
		result.Set("state", DescribeDisassemblyState(*deviceEntry));
		return result;
	}

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("state", DescribeDisassemblyState(*deviceEntry));
	result.Set("next", "call disasm.export with format \"json\" for the analysis as a graph");
	ToolSupport::AttachEventLog(session, result);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// disasm.export
//----------------------------------------------------------------------------------------------------------------------
Json DisasmExport(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	const Session::DeviceEntry* deviceEntry = ResolveDisassemblyProcessor(session, arguments, errorMessage);
	if (deviceEntry == 0)
	{
		return result;
	}
	IProcessor& processor = *deviceEntry->processor;

	std::string format = Args::OptionalString(arguments, "format", "json");
	std::string path = Args::OptionalString(arguments, "path", std::string());

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("format", format);

	if ((format == "asm") || (format == "text") || (format == "idc"))
	{
		// The SDK's own exports write to a file and nothing else, so a path is required
		// for them. Only the JSON form can be returned inline.
		if (path.empty())
		{
			errorMessage = "format \"" + format + "\" writes to a file, so \"path\" is required. Use format \"json\" to get the analysis back in the response.";
			return result;
		}

		bool exported = false;
		if (format == "asm")       { exported = processor.ActiveDisassemblyExportAnalysisToASMFile(FromUtf8(path)); }
		else if (format == "text") { exported = processor.ActiveDisassemblyExportAnalysisToTextFile(FromUtf8(path)); }
		else                       { exported = processor.ActiveDisassemblyExportAnalysisToIDCFile(FromUtf8(path)); }

		if (!exported)
		{
			errorMessage = "the processor failed to write the " + format + " export to \"" + path + "\"; see the event log";
			ToolSupport::AttachEventLog(session, result);
			return result;
		}
		result.Set("path", path);
		result.Set("written", true);
		ToolSupport::AttachEventLog(session, result);
		return result;
	}

	if (format != "json")
	{
		errorMessage = "argument \"format\" must be one of json, asm, text, idc";
		return result;
	}

	unsigned int maximumRegions = 0;
	if (!Args::OptionalUInt(arguments, "max_regions", DefaultMaximumRegions, maximumRegions, errorMessage))
	{
		return result;
	}

	DisassemblyGraph graph;
	if (!graph.Build(processor, errorMessage))
	{
		ToolSupport::AttachEventLog(session, result);
		return result;
	}

	// Writing to a file lifts the region cap: the reason for the cap is response size, and
	// a file has no such constraint.
	if (!path.empty())
	{
		Json fullGraph = graph.ToJson(0);
		std::ofstream stream(path.c_str(), std::ios::binary | std::ios::trunc);
		if (!stream.is_open())
		{
			errorMessage = "could not open \"" + path + "\" for writing";
			return result;
		}
		stream << fullGraph.SerializePretty() << '\n';
		if (!stream.good())
		{
			errorMessage = "failed while writing \"" + path + "\"";
			return result;
		}
		result.Set("path", path);
		result.Set("written", true);
		result.Set("analysis", graph.Summary());
		result.Set("totals", fullGraph["totals"]);
		ToolSupport::AttachEventLog(session, result);
		return result;
	}

	Json graphJson = graph.ToJson(maximumRegions);
	for (const auto& member : graphJson.Members())
	{
		result.Set(member.first, member.second);
	}
	ToolSupport::AttachEventLog(session, result);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// disasm.status
//----------------------------------------------------------------------------------------------------------------------
Json DisasmStatus(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	const Session::DeviceEntry* deviceEntry = ResolveDisassemblyProcessor(session, arguments, errorMessage);
	if (deviceEntry == 0)
	{
		return result;
	}
	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	result.Set("state", DescribeDisassemblyState(*deviceEntry));
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// The configuration arguments, shared by disasm.configure, disasm.start and disasm.analyze.
//----------------------------------------------------------------------------------------------------------------------
void AddConfigurationSchema(Json& schema)
{
	Schema::Property(schema, "start", "string",
		"First address to record execution from. A number, or a string such as \"0x000000\". Setting this also "
		"moves the analysis range unless \"analysis_start\" is given.", false);
	Schema::Property(schema, "end", "string",
		"One past the last address to record. Must be greater than \"start\". For a Mega Drive ROM, \"0x400000\" "
		"covers the whole cartridge space.", false);
	Schema::Property(schema, "analysis_start", "string", "First address to analyze, if narrower than the recording range.", false);
	Schema::Property(schema, "analysis_end", "string", "One past the last address to analyze.", false);

	Schema::Property(schema, "analyze_code", "boolean", "Include recorded code in the analysis.", false);
	Schema::Property(schema, "analyze_data", "boolean", "Include recorded data reads in the analysis.", false);
	Schema::Property(schema, "analyze_code_offsets", "boolean", "Include offsets that were used to reach code.", false);
	Schema::Property(schema, "analyze_data_offsets", "boolean", "Include offsets that were used to reach data.", false);
	Schema::Property(schema, "analyze_predicted_arrays", "boolean", "Include arrays inferred rather than observed.", false);
	Schema::Property(schema, "analyze_predicted_jump_tables", "boolean", "Include jump tables inferred rather than observed.", false);
	Schema::Property(schema, "explore_code_paths", "boolean",
		"Follow branches out of observed code into code that never executed. This is what turns a trace of one "
		"playthrough into a map of the program.", false);
	Schema::Property(schema, "label_substitution", "boolean", "Generate labels and substitute them for raw addresses.", false);
	Schema::Property(schema, "detect_offsets", "boolean", "Detect offset arrays.", false);
	Schema::Property(schema, "detect_jump_tables", "boolean", "Detect jump tables.", false);
	Schema::Property(schema, "detect_data", "boolean", "Detect data regions.", false);
	Schema::Property(schema, "detect_data_arrays", "boolean", "Detect arrays of data.", false);
	Schema::Property(schema, "detect_text_data", "boolean", "Detect runs of text.", false);

	Schema::IntegerProperty(schema, "minimum_array_entry_count", "How many consecutive entries before a run is called an array.", false, 0);
	Schema::IntegerProperty(schema, "offset_array_distance_tolerance", "How far apart two offset entries may be and still belong to one array.", false, 0);
	Schema::IntegerProperty(schema, "jump_table_distance_tolerance", "How far apart two jump table entries may be and still belong to one table.", false, 0);
	Schema::Property(schema, "offset_array_increase_tolerance", "number", "How much an offset array's values may grow between entries.", false);
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
// Registration
//----------------------------------------------------------------------------------------------------------------------
void RegisterDisassemblyTools(ToolRegistry& registry)
{
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name. On the Mega Drive, \"Main 68000\".", true);
		AddConfigurationSchema(schema);
		registry.Add("disasm.configure",
			"Set the address ranges and heuristics the Active Disassembly pipeline uses, without starting it. "
			"Every argument is optional and unspecified settings are left alone. Returns the full configuration.",
			schema, &DisasmConfigure);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name.", true);
		Schema::Property(schema, "clear", "boolean", "Discard anything recorded previously. Defaults to true.", false);
		AddConfigurationSchema(schema);
		registry.Add("disasm.start",
			"Begin recording execution for Active Disassembly. Every instruction the processor executes and every "
			"data address it touches inside the range is recorded, so what gets classified as code is what actually "
			"ran rather than what a linear sweep guessed. Accepts the same configuration arguments as "
			"disasm.configure. Run the emulator afterwards, then call disasm.analyze.",
			schema, &DisasmStart);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name.", true);
		registry.Add("disasm.stop",
			"Stop recording execution. What was recorded is kept and can still be analyzed.",
			schema, &DisasmStop);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name.", true);
		AddConfigurationSchema(schema);
		registry.Add("disasm.analyze",
			"Run the analysis over what was recorded: separate code from data, detect jump tables, offset arrays, "
			"data arrays and text, optionally follow branches into code that never executed, and generate labels. "
			"Accepts the same configuration arguments as disasm.configure, applied before the analysis runs.",
			schema, &DisasmAnalyze);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name.", true);
		Schema::EnumProperty(schema, "format", {"json", "asm", "text", "idc"},
			"\"json\" returns the analysis as a graph of classified regions, resolved jump-table targets and "
			"labelled cross-references, in the response or to a file. \"asm\", \"text\" and \"idc\" are the SDK's "
			"own exports and write to a file only; \"idc\" is an IDA Pro script. Defaults to \"json\".", false);
		Schema::Property(schema, "path", "string",
			"File to write to. Required for asm, text and idc. Optional for json: with a path the whole graph is "
			"written with no region cap, without one it comes back in the response.", false);
		Schema::IntegerProperty(schema, "max_regions",
			"Cap on how many regions the inline json response carries, applied to the head of the address-sorted "
			"list. Ignored when writing to a file. 0 means no cap.", false, DefaultMaximumRegions);
		registry.Add("disasm.export",
			"Export the completed analysis. The json format is the one to use from a program: a flat, address-sorted "
			"array of classified regions each with a confidence of observed or predicted, plus reconstructed jump "
			"tables with their targets resolved out of emulator memory, plus labels with their cross-references.",
			schema, &DisasmExport);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name.", true);
		registry.Add("disasm.status",
			"Report the Active Disassembly configuration, whether recording is on, how much has been recorded, and "
			"the entry counts from the last analysis.",
			schema, &DisasmStatus);
	}
}

} // namespace ExodusMcp
