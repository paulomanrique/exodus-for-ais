#include "DisassemblyGraph.h"
#include "TextCodec.h"
#include "Processor/Processor.pkg"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <unistd.h>

namespace ExodusMcp {

namespace {

//----------------------------------------------------------------------------------------------------------------------
std::string HexText(unsigned int value, unsigned int charWidth)
{
	if (charWidth == 0) { charWidth = 1; }
	if (charWidth > 8)  { charWidth = 8; }
	char formatText[16];
	std::snprintf(formatText, sizeof(formatText), "0x%%0%uX", charWidth);
	char valueText[24];
	std::snprintf(valueText, sizeof(valueText), formatText, value);
	return valueText;
}

//----------------------------------------------------------------------------------------------------------------------
void SetAddressField(Json& object, const std::string& name, unsigned int value, unsigned int charWidth)
{
	object.Set(name, value);
	object.Set(name + "_hex", HexText(value, charWidth));
}

//----------------------------------------------------------------------------------------------------------------------
// Splits a line on tabs. The final field is whatever remains, so a comment containing a tab
// is preserved intact rather than being chopped into extra fields.
std::vector<std::string> SplitFields(const std::string& line, size_t maximumFields)
{
	std::vector<std::string> fields;
	size_t fieldStart = 0;
	while (fields.size() + 1 < maximumFields)
	{
		size_t tabPos = line.find('\t', fieldStart);
		if (tabPos == std::string::npos)
		{
			break;
		}
		fields.push_back(line.substr(fieldStart, tabPos - fieldStart));
		fieldStart = tabPos + 1;
	}
	fields.push_back(line.substr(fieldStart));
	return fields;
}

//----------------------------------------------------------------------------------------------------------------------
// Parses a value the SDK wrote. Everything numeric in the text export is written as "0x"
// followed by uppercase hexadecimal, except the relative-offset flag, which is 0 or 1.
bool ParseHexField(const std::string& text, unsigned int& value)
{
	if (text.empty())
	{
		return false;
	}
	size_t digitStart = 0;
	int base = 10;
	if ((text.size() > 2) && (text[0] == '0') && ((text[1] == 'x') || (text[1] == 'X')))
	{
		digitStart = 2;
		base = 16;
	}
	errno = 0;
	char* parseEnd = 0;
	unsigned long long parsedValue = std::strtoull(text.c_str() + digitStart, &parseEnd, base);
	if ((errno == ERANGE) || (parseEnd == (text.c_str() + digitStart)))
	{
		return false;
	}
	value = (unsigned int)parsedValue;
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
// Maps the SDK's data type labels onto the schema's names.
std::string NormalizeDataType(const std::string& label)
{
	if (label == "Int")   { return "int"; }
	if (label == "Float") { return "float"; }
	if (label == "Char")  { return "char"; }
	return "unknown";
}

//----------------------------------------------------------------------------------------------------------------------
// Recognizes a section header. The SDK writes these verbatim, so they are matched exactly.
bool IsSectionHeader(const std::string& line, std::string& section)
{
	static const char* sectionNames[] = {
		"Code:", "Predicted code:", "Offset:", "Predicted Offset:",
		"Data:", "Predicted Data:", "Arrays:", "Label usage:", "Label placement:"
	};
	for (const char* sectionName : sectionNames)
	{
		if (line == sectionName)
		{
			section = line;
			return true;
		}
	}
	// Any other line ending in a colon with no tab is a section this parser does not know
	// about, most likely because the SDK gained one. It is counted and skipped.
	if (!line.empty() && (line.back() == ':') && (line.find('\t') == std::string::npos))
	{
		section = line;
		return true;
	}
	return false;
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
// Constructors
//----------------------------------------------------------------------------------------------------------------------
DisassemblyGraph::DisassemblyGraph()
:_addressCharWidth(6), _byteBitCount(8), _pcWidth(32), _pcMask(0xFFFFFFFFu), _addressBusMask(0xFFFFFFFFu),
 _recordedItemCount(0), _analysisStart(0), _analysisEnd(0),
 _countCode(0), _countOffset(0), _countData(0), _countLabel(0),
 _countPredictedCode(0), _countPredictedOffset(0), _countPredictedData(0), _countPredictedLabel(0),
 _linesSkipped(0), _sectionsUnknown(0)
{ }

//----------------------------------------------------------------------------------------------------------------------
// Build
//----------------------------------------------------------------------------------------------------------------------
bool DisassemblyGraph::Build(IProcessor& processor, std::string& errorMessage)
{
	_regions.clear();
	_labels.clear();
	_jumpTables.clear();
	_linesSkipped = 0;
	_sectionsUnknown = 0;

	// Capture the processor's shape now, so that rendering later needs no live processor
	// and cannot observe a machine that has moved on.
	_addressCharWidth = processor.GetAddressBusCharWidth();
	_byteBitCount = processor.GetByteBitCount();
	_pcWidth = processor.GetPCWidth();
	_pcMask = processor.GetPCMask();
	// A zero PC mask cannot be meant literally: it would say the program counter has no
	// bits at all, and every resolved jump table target would be reported as address zero.
	// It is what the 68000 returns, because Processor::GetPCMask computes
	// (1 << GetPCWidth()) - 1, and a 32-bit PC shifts a 32-bit int by its own width. Only
	// the mask is wrong, not the width, so a full width mask is substituted here.
	//
	// This is deliberately not fixed at its source. That is ExodusSDK/Processor, which this
	// work is not permitted to change, and every processor with a PC narrower than an int -
	// the Z80 among them - gets a correct mask from it today.
	if (_pcMask == 0)
	{
		_pcMask = 0xFFFFFFFFu;
	}
	_addressBusMask = processor.GetAddressBusMask();

	_recordedItemCount = processor.GetActiveDisassemblyRecordedItemCount();
	_analysisStart = processor.GetActiveDisassemblyAnalysisStartLocation();
	_analysisEnd = processor.GetActiveDisassemblyAnalysisEndLocation();
	_countCode = processor.GetActiveDisassemblyAnalysisCodeEntryCount();
	_countOffset = processor.GetActiveDisassemblyAnalysisOffsetEntryCount();
	_countData = processor.GetActiveDisassemblyAnalysisDataEntryCount();
	_countLabel = processor.GetActiveDisassemblyAnalysisLabelEntryCount();
	_countPredictedCode = processor.GetActiveDisassemblyAnalysisPredictedCodeEntryCount();
	_countPredictedOffset = processor.GetActiveDisassemblyAnalysisPredictedOffsetEntryCount();
	_countPredictedData = processor.GetActiveDisassemblyAnalysisPredictedDataEntryCount();
	_countPredictedLabel = processor.GetActiveDisassemblyAnalysisPredictedLabelEntryCount();

	// A temporary file created with mkstemp rather than a predictable name, so that two
	// daemons, or a daemon and anything else on the machine, cannot collide or be induced
	// to overwrite something through the path.
	const char* temporaryDirectory = std::getenv("TMPDIR");
	std::string pathTemplate = std::string((temporaryDirectory != 0)? temporaryDirectory: "/tmp") + "/exodus-mcpd-disasm-XXXXXX";
	std::vector<char> pathBuffer(pathTemplate.begin(), pathTemplate.end());
	pathBuffer.push_back('\0');
	int temporaryFileDescriptor = mkstemp(pathBuffer.data());
	if (temporaryFileDescriptor < 0)
	{
		errorMessage = "could not create a temporary file for the analysis export";
		return false;
	}
	// The SDK reopens the path itself, so the descriptor is only needed to reserve the
	// name.
	close(temporaryFileDescriptor);
	std::string exportPath(pathBuffer.data());

	bool exported = processor.ActiveDisassemblyExportAnalysisToTextFile(FromUtf8(exportPath));
	if (!exported)
	{
		std::remove(exportPath.c_str());
		errorMessage = "the processor failed to export its analysis; check that disasm.analyze has been run and see the event log";
		return false;
	}

	bool parsed = ParseExportFile(exportPath, errorMessage);
	std::remove(exportPath.c_str());
	if (!parsed)
	{
		return false;
	}

	ResolveOffsetTargets(processor);

	// Sorting by address is what makes the region list walkable. A stable sort keeps
	// entries that share an address in the order the analysis emitted them.
	std::stable_sort(_regions.begin(), _regions.end(),
		[](const Region& left, const Region& right) { return left.start < right.start; });

	BuildJumpTables();
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
// Parsing
//----------------------------------------------------------------------------------------------------------------------
bool DisassemblyGraph::ParseExportFile(const std::string& filePath, std::string& errorMessage)
{
	std::ifstream stream(filePath.c_str(), std::ios::binary);
	if (!stream.is_open())
	{
		errorMessage = "could not read back the exported analysis file";
		return false;
	}

	std::string currentSection;
	std::string line;
	bool firstLine = true;
	while (std::getline(stream, line))
	{
		// The SDK writes with the platform newline, which is a bare newline here, but a
		// carriage return is stripped anyway so that a file produced on Windows and copied
		// over still parses.
		if (!line.empty() && (line.back() == '\r'))
		{
			line.pop_back();
		}
		// Stream::File defaults to UTF-8 and writes no byte order mark, but one is
		// tolerated rather than being allowed to corrupt the first section header.
		if (firstLine && (line.size() >= 3) && ((unsigned char)line[0] == 0xEF) && ((unsigned char)line[1] == 0xBB) && ((unsigned char)line[2] == 0xBF))
		{
			line.erase(0, 3);
		}
		firstLine = false;

		if (line.empty())
		{
			continue;
		}

		std::string section;
		if (IsSectionHeader(line, section))
		{
			currentSection = section;
			continue;
		}
		if (currentSection.empty())
		{
			++_linesSkipped;
			continue;
		}
		ParseLine(currentSection, line);
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
void DisassemblyGraph::ParseLine(const std::string& section, const std::string& line)
{
	// Every section is tab separated with a fixed field count, and the last field is free
	// text. A line that does not have the fields its section requires is counted and
	// dropped rather than aborting the whole export.
	if ((section == "Code:") || (section == "Predicted code:"))
	{
		std::vector<std::string> fields = SplitFields(line, 2);
		Region region;
		if (!ParseHexField(fields[0], region.start))
		{
			++_linesSkipped;
			return;
		}
		region.kind = "code";
		region.predicted = (section == "Predicted code:");
		// The text export does not carry an instruction length for a code entry. The size
		// is left at zero and the region reports start only, rather than inventing a span
		// that the analysis never asserted.
		region.size = 0;
		region.comment = (fields.size() > 1)? fields[1]: std::string();
		_regions.push_back(region);
		return;
	}

	if ((section == "Offset:") || (section == "Predicted Offset:"))
	{
		std::vector<std::string> fields = SplitFields(line, 5);
		if (fields.size() < 4)
		{
			++_linesSkipped;
			return;
		}
		Region region;
		if (!ParseHexField(fields[0], region.start) || !ParseHexField(fields[1], region.size) || !ParseHexField(fields[3], region.baseAddress))
		{
			++_linesSkipped;
			return;
		}
		region.kind = "offset";
		region.isOffset = true;
		region.predicted = (section == "Predicted Offset:");
		// The relative flag is written by ViewText's bool overload as a bare 1 or 0, not
		// as hexadecimal like everything else on the line.
		region.relative = (fields[2] == "1");
		region.comment = (fields.size() > 4)? fields[4]: std::string();
		_regions.push_back(region);
		return;
	}

	if ((section == "Data:") || (section == "Predicted Data:"))
	{
		std::vector<std::string> fields = SplitFields(line, 4);
		if (fields.size() < 3)
		{
			++_linesSkipped;
			return;
		}
		Region region;
		if (!ParseHexField(fields[0], region.start) || !ParseHexField(fields[2], region.size))
		{
			++_linesSkipped;
			return;
		}
		region.kind = "data";
		region.predicted = (section == "Predicted Data:");
		region.dataType = NormalizeDataType(fields[1]);
		region.comment = (fields.size() > 3)? fields[3]: std::string();
		_regions.push_back(region);
		return;
	}

	if (section == "Arrays:")
	{
		std::vector<std::string> fields = SplitFields(line, 4);
		if (fields.size() < 4)
		{
			++_linesSkipped;
			return;
		}
		Region region;
		if (!ParseHexField(fields[0], region.start) || !ParseHexField(fields[2], region.entrySize) || !ParseHexField(fields[3], region.entryCount))
		{
			++_linesSkipped;
			return;
		}
		region.kind = "array";
		region.isArray = true;
		region.dataType = NormalizeDataType(fields[1]);
		// An array's span is its element size times its element count, which is the one
		// place the text export lets a real end address be computed.
		region.size = region.entrySize * region.entryCount;
		// The Arrays section carries no predicted flag: the SDK writes observed and
		// predicted arrays into the same map. They are reported as observed, and the
		// schema documentation says so.
		region.predicted = false;
		_regions.push_back(region);
		return;
	}

	if (section == "Label usage:")
	{
		std::vector<std::string> fields = SplitFields(line, 3);
		if (fields.size() < 3)
		{
			++_linesSkipped;
			return;
		}
		unsigned int targetAddress = 0;
		unsigned int labelLocation = 0;
		if (!ParseHexField(fields[0], targetAddress) || !ParseHexField(fields[1], labelLocation))
		{
			++_linesSkipped;
			return;
		}
		// A usage says "the instruction at labelLocation refers to targetAddress". It is
		// attached to the label for the target, which turns the label table into a
		// cross-reference graph.
		LabelReference reference;
		reference.fromAddress = labelLocation;
		reference.usageLabel = fields[2];
		for (Label& label : _labels)
		{
			if (label.address == targetAddress)
			{
				label.references.push_back(reference);
				return;
			}
		}
		Label label;
		label.address = targetAddress;
		label.references.push_back(reference);
		_labels.push_back(label);
		return;
	}

	if (section == "Label placement:")
	{
		std::vector<std::string> fields = SplitFields(line, 2);
		if (fields.size() < 2)
		{
			++_linesSkipped;
			return;
		}
		unsigned int location = 0;
		if (!ParseHexField(fields[0], location))
		{
			++_linesSkipped;
			return;
		}
		for (Label& label : _labels)
		{
			if (label.address == location)
			{
				label.name = fields[1];
				return;
			}
		}
		Label label;
		label.address = location;
		label.name = fields[1];
		_labels.push_back(label);
		return;
	}

	// A section this parser does not recognize.
	++_sectionsUnknown;
}

//----------------------------------------------------------------------------------------------------------------------
// Enrichment
//----------------------------------------------------------------------------------------------------------------------
void DisassemblyGraph::ResolveOffsetTargets(IProcessor& processor)
{
	for (Region& region : _regions)
	{
		if (!region.isOffset || (region.size == 0))
		{
			continue;
		}

		// The stored value is assembled big-endian, one processor byte at a time, exactly
		// as the SDK's own IDC exporter assembles it. Reading it from the emulator's
		// memory space rather than from a file means the value is whatever the machine
		// actually holds, including anything the running program wrote there.
		unsigned long long storedValue = 0;
		for (unsigned int byteNo = 0; byteNo < region.size; ++byteNo)
		{
			storedValue <<= _byteBitCount;
			storedValue |= processor.GetMemorySpaceByte((region.start + byteNo) & _addressBusMask);
		}

		unsigned int entrySizeInBits = region.size * _byteBitCount;
		if (region.relative)
		{
			// A relative offset is signed and narrower than the PC, so it has to be sign
			// extended before it is added to the base. IDA has the same problem and the
			// SDK's IDC exporter works around it with REF_LOW8 and REF_LOW16; here the
			// arithmetic can simply be done correctly.
			long long signedValue = (long long)storedValue;
			if ((entrySizeInBits > 0) && (entrySizeInBits < 64))
			{
				unsigned long long signBit = 1ull << (entrySizeInBits - 1);
				if ((storedValue & signBit) != 0)
				{
					signedValue = (long long)(storedValue | ~((1ull << entrySizeInBits) - 1ull));
				}
			}
			region.target = (unsigned int)((unsigned long long)((long long)region.baseAddress + signedValue) & _pcMask);
		}
		else
		{
			region.target = (unsigned int)(storedValue & _pcMask);
		}
		region.targetResolved = true;
	}
}

//----------------------------------------------------------------------------------------------------------------------
std::string DisassemblyGraph::ClassifyAddress(unsigned int address) const
{
	// The regions are address sorted by the time this is called, so the first region
	// starting after the address bounds the search. A code entry has no recorded length,
	// so an exact start match is the only sound test for it; a data or array entry has a
	// real span and is tested as a range.
	for (const Region& region : _regions)
	{
		if (region.start > address)
		{
			break;
		}
		if (region.kind == "code")
		{
			if (region.start == address)
			{
				return "code";
			}
			continue;
		}
		if ((region.size > 0) && (address >= region.start) && (address < (region.start + region.size)))
		{
			return (region.kind == "array")? "data": region.kind;
		}
	}
	return "unknown";
}

//----------------------------------------------------------------------------------------------------------------------
void DisassemblyGraph::BuildJumpTables()
{
	// Collect the offset entries in address order. They are already sorted, because the
	// whole region list is.
	std::vector<const Region*> offsetRegions;
	for (const Region& region : _regions)
	{
		if (region.isOffset)
		{
			offsetRegions.push_back(&region);
		}
	}

	// A table is a run of offset entries that are contiguous in memory and agree on entry
	// size, relative-ness and base address. Those four conditions are what the analysis
	// itself used to decide the entries belonged together, so grouping on them recovers
	// the table the analysis found without needing its internal jump table map.
	size_t entryNo = 0;
	while (entryNo < offsetRegions.size())
	{
		const Region& firstEntry = *offsetRegions[entryNo];
		JumpTable table;
		table.start = firstEntry.start;
		table.entrySize = firstEntry.size;
		table.relative = firstEntry.relative;
		table.baseAddress = firstEntry.baseAddress;

		size_t nextEntryNo = entryNo;
		unsigned int expectedAddress = firstEntry.start;
		while (nextEntryNo < offsetRegions.size())
		{
			const Region& entry = *offsetRegions[nextEntryNo];
			if ((entry.start != expectedAddress) || (entry.size != table.entrySize) ||
			    (entry.relative != table.relative) || (entry.baseAddress != table.baseAddress))
			{
				break;
			}
			table.entries.push_back(entry);
			if (entry.predicted) { table.anyPredicted = true; } else { table.anyObserved = true; }
			expectedAddress += entry.size;
			++nextEntryNo;
		}

		table.end = expectedAddress;
		// A single isolated offset is a pointer, not a table. It stays in the regions list
		// either way; only runs of two or more are reported as tables.
		if (table.entries.size() >= 2)
		{
			_jumpTables.push_back(table);
		}
		entryNo = (nextEntryNo > entryNo)? nextEntryNo: (entryNo + 1);
	}
}

//----------------------------------------------------------------------------------------------------------------------
// Rendering
//----------------------------------------------------------------------------------------------------------------------
Json DisassemblyGraph::RegionToJson(const Region& region) const
{
	Json object = Json::MakeObject();
	object.Set("kind", region.kind);
	SetAddressField(object, "start", region.start, _addressCharWidth);
	if (region.size > 0)
	{
		object.Set("size", region.size);
		SetAddressField(object, "end", region.start + region.size, _addressCharWidth);
	}
	object.Set("confidence", region.predicted? "predicted": "observed");

	if (!region.dataType.empty())
	{
		object.Set("data_type", region.dataType);
	}
	if (region.isArray)
	{
		object.Set("entry_size", region.entrySize);
		object.Set("entry_count", region.entryCount);
	}
	if (region.isOffset)
	{
		object.Set("relative", region.relative);
		SetAddressField(object, "base_address", region.baseAddress, _addressCharWidth);
		if (region.targetResolved)
		{
			SetAddressField(object, "target", region.target, _addressCharWidth);
			object.Set("target_kind", ClassifyAddress(region.target));
		}
	}
	if (!region.comment.empty())
	{
		object.Set("comment", region.comment);
	}
	return object;
}

//----------------------------------------------------------------------------------------------------------------------
Json DisassemblyGraph::Summary() const
{
	Json counts = Json::MakeObject();
	counts.Set("code", _countCode);
	counts.Set("predicted_code", _countPredictedCode);
	counts.Set("offset", _countOffset);
	counts.Set("predicted_offset", _countPredictedOffset);
	counts.Set("data", _countData);
	counts.Set("predicted_data", _countPredictedData);
	counts.Set("label", _countLabel);
	counts.Set("predicted_label", _countPredictedLabel);

	Json analysis = Json::MakeObject();
	SetAddressField(analysis, "start", _analysisStart, _addressCharWidth);
	SetAddressField(analysis, "end", _analysisEnd, _addressCharWidth);
	analysis.Set("recorded_items", _recordedItemCount);
	analysis.Set("counts", counts);
	return analysis;
}

//----------------------------------------------------------------------------------------------------------------------
Json DisassemblyGraph::ToJson(unsigned int maximumRegions) const
{
	Json result = Json::MakeObject();
	result.Set("schema", "exodus.disassembly/1");

	Json processorShape = Json::MakeObject();
	processorShape.Set("byte_bit_count", _byteBitCount);
	processorShape.Set("pc_width", _pcWidth);
	processorShape.Set("address_char_width", _addressCharWidth);
	processorShape.Set("pc_mask", _pcMask);
	processorShape.Set("address_bus_mask", _addressBusMask);
	result.Set("processor", processorShape);

	result.Set("analysis", Summary());

	// Regions, capped. The cap is applied to the head of the address-sorted list rather
	// than sampled, so a truncated export is still a contiguous, usable map of the low end
	// of the range, and the response says exactly where it stops.
	Json regions = Json::MakeArray();
	size_t regionLimit = (maximumRegions == 0)? _regions.size(): std::min((size_t)maximumRegions, _regions.size());
	for (size_t regionNo = 0; regionNo < regionLimit; ++regionNo)
	{
		regions.Push(RegionToJson(_regions[regionNo]));
	}
	result.Set("regions", regions);

	Json jumpTables = Json::MakeArray();
	for (const JumpTable& table : _jumpTables)
	{
		Json tableObject = Json::MakeObject();
		SetAddressField(tableObject, "start", table.start, _addressCharWidth);
		SetAddressField(tableObject, "end", table.end, _addressCharWidth);
		tableObject.Set("entry_size", table.entrySize);
		tableObject.Set("entry_count", (unsigned int)table.entries.size());
		tableObject.Set("relative", table.relative);
		SetAddressField(tableObject, "base_address", table.baseAddress, _addressCharWidth);
		tableObject.Set("confidence", (table.anyObserved && table.anyPredicted)? "mixed": (table.anyObserved? "observed": "predicted"));

		// Classification by where the targets land. The text export does not say whether
		// an offset was recorded as a code offset or a data offset, so it is inferred from
		// the targets rather than guessed at or dropped.
		unsigned int codeTargets = 0;
		unsigned int dataTargets = 0;
		Json targets = Json::MakeArray();
		unsigned int targetIndex = 0;
		for (const Region& entry : table.entries)
		{
			Json target = Json::MakeObject();
			target.Set("index", targetIndex++);
			SetAddressField(target, "address", entry.start, _addressCharWidth);
			if (entry.targetResolved)
			{
				SetAddressField(target, "target", entry.target, _addressCharWidth);
				std::string targetKind = ClassifyAddress(entry.target);
				target.Set("target_kind", targetKind);
				if (targetKind == "code") { ++codeTargets; }
				else if (targetKind == "data") { ++dataTargets; }
			}
			target.Set("confidence", entry.predicted? "predicted": "observed");
			targets.Push(target);
		}

		std::string classification = "unknown";
		if ((codeTargets > 0) && (dataTargets == 0))      { classification = "jump_table"; }
		else if ((dataTargets > 0) && (codeTargets == 0)) { classification = "pointer_table"; }
		else if ((codeTargets > 0) && (dataTargets > 0))  { classification = "mixed"; }
		tableObject.Set("classification", classification);
		tableObject.Set("targets_in_code", codeTargets);
		tableObject.Set("targets_in_data", dataTargets);
		tableObject.Set("targets", targets);
		jumpTables.Push(tableObject);
	}
	result.Set("jump_tables", jumpTables);

	Json labels = Json::MakeArray();
	for (const Label& label : _labels)
	{
		Json labelObject = Json::MakeObject();
		SetAddressField(labelObject, "address", label.address, _addressCharWidth);
		if (!label.name.empty())
		{
			labelObject.Set("name", label.name);
		}
		Json references = Json::MakeArray();
		for (const LabelReference& reference : label.references)
		{
			Json referenceObject = Json::MakeObject();
			SetAddressField(referenceObject, "from", reference.fromAddress, _addressCharWidth);
			referenceObject.Set("as", reference.usageLabel);
			references.Push(referenceObject);
		}
		labelObject.Set("reference_count", references.Size());
		labelObject.Set("references", references);
		labels.Push(labelObject);
	}
	result.Set("labels", labels);

	Json totals = Json::MakeObject();
	totals.Set("regions", (unsigned int)_regions.size());
	totals.Set("regions_returned", regions.Size());
	totals.Set("jump_tables", (unsigned int)_jumpTables.size());
	totals.Set("labels", (unsigned int)_labels.size());
	result.Set("totals", totals);
	if (regions.Size() < _regions.size())
	{
		result.Set("truncated", true);
		result.Set("truncated_note", "the regions array was capped; raise max_regions, narrow the analysis range with disasm.configure, or export to a file with \"path\"");
	}

	// Parser diagnostics, always present. A caller comparing "regions" against the counts
	// in "analysis" can tell an analysis that found nothing from a parse that dropped
	// something.
	Json parseInfo = Json::MakeObject();
	parseInfo.Set("lines_skipped", _linesSkipped);
	parseInfo.Set("sections_unknown", _sectionsUnknown);
	parseInfo.Set("source", "parsed from the SDK's own text export; ExodusSDK exposes no in-memory accessor for the analysis");
	result.Set("parse", parseInfo);
	return result;
}

} // namespace ExodusMcp
