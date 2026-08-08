#ifndef __MCP_DISASSEMBLYGRAPH_H__
#define __MCP_DISASSEMBLYGRAPH_H__
#include "Json.h"
#include <string>
#include <vector>

class IProcessor;

namespace ExodusMcp {

// Builds the JSON form of an Active Disassembly analysis.
//
//
// WHY THERE IS A JSON EXPORT AT ALL
//
// Exodus already exports an analysis three ways. None of them is usable by a program.
//
// The ASM and text exports are for a person. The IDC export is a script for IDA Pro: an
// imperative sequence of MakeCode, MakeData, MakeArray and OpOffEx calls whose meaning is
// whatever IDA does when it runs them. To read an IDC file you must implement IDA's
// semantics. An agent porting a game does not want a script that reconstructs a database
// inside another tool; it wants the database. Declarative, addressable, diffable between
// two runs.
//
// So the JSON export is a fourth output, and it is the reason this project exists: it is
// the analysis as a graph of classified regions, resolved jump-table targets and labelled
// cross-references.
//
//
// HOW IT IS PRODUCED, AND THE COMPROMISE INVOLVED
//
// The analysis lives in Processor's private ActiveDisassemblyAnalysisData and there is no
// accessor for it on IProcessor. Adding one would mean changing ExodusSDK, which this work
// is not permitted to touch. So the graph is built by driving the SDK's own text export to
// a temporary file and parsing it back.
//
// That is a real compromise and it is worth being plain about what it costs:
//
// -The text export is the richest of the three. It is sectioned and tab separated, and it
//  carries every field the in-memory model has for each entry, so nothing is lost that a
//  reader of the text file could have recovered.
//
// -One thing is lost that the in-memory model does have. Exodus distinguishes OffsetCode
//  from OffsetData internally, and the text export writes both into a single "Offset"
//  section without saying which. That is the difference between a jump table and a table
//  of data pointers.
//
//  Rather than drop the distinction, it is recovered from evidence: each offset entry's
//  target is decoded out of the emulator's own memory, and a table whose targets land in
//  regions the analysis classified as code is reported as a jump table, one whose targets
//  land in data as a pointer table. The classification says which evidence it rests on, so
//  a caller can disagree with it.
//
// -Parsing a formatted file is more fragile than reading a structure. The parser is
//  tolerant by construction: an unrecognized section is skipped, a malformed line is
//  counted and ignored rather than aborting the export, and the counts are reported so a
//  caller can see that something was dropped.
//
// If ExodusSDK ever becomes editable, the right fix is an accessor returning the analysis
// data, and this file's parser is then deleted while its schema and its jump-table
// reconstruction stay exactly as they are.
//
//
// THE SCHEMA
//
// {
//   "schema": "exodus.disassembly/1",
//   "device":    { handle, instance_name, ... },
//   "processor": { byte_bit_count, pc_width, address_bus_width, ... },
//   "analysis":  { start, end, recorded_items, counts: { code, predicted_code, ... } },
//   "regions":   [ ... ],
//   "jump_tables": [ ... ],
//   "labels":    [ ... ],
//   "totals":    { regions, jump_tables, labels },
//   "parse":     { lines_skipped, sections_unknown }
// }
//
// A region is one classified span of the address space:
//
//   { "kind": "code" | "data" | "offset" | "array",
//     "start": 512, "end": 516,        end is exclusive
//     "size": 4,
//     "confidence": "observed" | "predicted",
//     "data_type": "int" | "float" | "char",       data and array only
//     "entry_size", "entry_count":                 array only
//     "relative", "base_address", "target":        offset only
//     "comment": "..." }
//
// Three decisions about that shape are worth stating, because they are the ones that make
// it usable rather than merely complete:
//
// -Regions are one flat array sorted by address, not a tree. An agent walking a ROM reads
//  linearly, and a flat sorted list is directly consumable, easy to window, and diffable
//  between two runs of the same game. The tree structure that a disassembler carries
//  internally is an artifact of how the analysis was computed, not of what the answer is.
//
// -Confidence is an enumeration, not a number. Exodus's analysis has exactly two epistemic
//  levels: an entry is observed, meaning the emulated CPU actually executed or read that
//  address during the run and it is ground truth, or it is predicted, meaning a heuristic
//  over arrays, jump tables and unexplored code paths inferred it. Attaching a float to
//  that would be invented precision. A consumer is free to map observed to 1.0 and
//  predicted to whatever it trusts.
//
// -Addresses are numbers, and every one has a "_hex" companion. Agents do arithmetic on
//  addresses, so the canonical field is numeric; people read the output too, so the hex
//  form is there beside it rather than instead of it.
//
// A jump table is reconstructed rather than reported by Exodus, which only ever emits the
// individual offset entries. It is the single most valuable thing in the file for someone
// porting a game, because it is what turns an indirect branch into a set of edges:
//
//   { "start", "end", "entry_size", "entry_count",
//     "relative", "base_address",
//     "confidence": "observed" | "predicted" | "mixed",
//     "classification": "jump_table" | "pointer_table" | "mixed" | "unknown",
//     "targets": [ { "index", "address", "target", "target_kind" } ] }
class DisassemblyGraph
{
public:
	// Constructors
	DisassemblyGraph();

	// Builds the graph by exporting the processor's current analysis to a temporary file
	// and parsing it back. Returns false and fills errorMessage if the export itself
	// failed, which the SDK reports only through its return value and the event log.
	bool Build(IProcessor& processor, std::string& errorMessage);

	// Renders the parsed graph as JSON. maximumRegions caps the regions array, because a
	// full ROM analysis can run to hundreds of thousands of entries and a response that
	// large is useless to a model; pass 0 for no cap.
	Json ToJson(unsigned int maximumRegions) const;

	// Counts, available without rendering the whole graph. Used by disasm.status and by
	// the export tool's summary.
	Json Summary() const;

private:
	// One classified span, as parsed and then enriched.
	struct Region
	{
		Region()
		:start(0), size(0), predicted(false), isOffset(false), isArray(false),
		 relative(false), baseAddress(0), target(0), targetResolved(false),
		 entrySize(0), entryCount(0)
		{ }

		std::string kind;
		unsigned int start;
		unsigned int size;
		bool predicted;
		std::string dataType;
		std::string comment;

		bool isOffset;
		bool isArray;
		bool relative;
		unsigned int baseAddress;
		unsigned int target;
		bool targetResolved;

		unsigned int entrySize;
		unsigned int entryCount;
	};

	struct LabelReference
	{
		unsigned int fromAddress;
		std::string usageLabel;
	};

	struct Label
	{
		Label()
		:address(0)
		{ }

		unsigned int address;
		std::string name;
		std::vector<LabelReference> references;
	};

	struct JumpTable
	{
		JumpTable()
		:start(0), end(0), entrySize(0), relative(false), baseAddress(0),
		 anyObserved(false), anyPredicted(false)
		{ }

		unsigned int start;
		unsigned int end;
		unsigned int entrySize;
		bool relative;
		unsigned int baseAddress;
		bool anyObserved;
		bool anyPredicted;
		std::vector<Region> entries;
	};

	// Parsing
	bool ParseExportFile(const std::string& filePath, std::string& errorMessage);
	void ParseLine(const std::string& section, const std::string& line);

	// Enrichment
	// Decodes each offset entry's stored value out of the processor's memory space and
	// computes the address it points at, the same way the SDK's own IDC exporter does.
	void ResolveOffsetTargets(IProcessor& processor);
	// Groups contiguous offset entries of matching shape into tables, then classifies each
	// by where its targets land.
	void BuildJumpTables();
	// Returns "code", "data" or "unknown" for an address, by looking it up in the parsed
	// regions.
	std::string ClassifyAddress(unsigned int address) const;

	// Rendering
	Json RegionToJson(const Region& region) const;

private:
	std::vector<Region> _regions;
	std::vector<Label> _labels;
	std::vector<JumpTable> _jumpTables;

	// Processor shape, captured at build time so that rendering needs no live processor.
	unsigned int _addressCharWidth;
	unsigned int _byteBitCount;
	unsigned int _pcWidth;
	unsigned int _pcMask;
	unsigned int _addressBusMask;

	// Counts taken from the processor rather than from the file, so that a caller can tell
	// a parse that dropped entries from an analysis that genuinely found none.
	unsigned int _recordedItemCount;
	unsigned int _analysisStart;
	unsigned int _analysisEnd;
	unsigned int _countCode;
	unsigned int _countOffset;
	unsigned int _countData;
	unsigned int _countLabel;
	unsigned int _countPredictedCode;
	unsigned int _countPredictedOffset;
	unsigned int _countPredictedData;
	unsigned int _countPredictedLabel;

	// Parser diagnostics.
	unsigned int _linesSkipped;
	unsigned int _sectionsUnknown;
};

} // namespace ExodusMcp

#endif
