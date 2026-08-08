#ifndef __MCP_GENERICACCESSBRIDGE_H__
#define __MCP_GENERICACCESSBRIDGE_H__
#include "Json.h"
#include <string>
#include <vector>

class IGenericAccess;
class IGenericAccessGroup;
class IGenericAccessGroupEntry;

namespace ExodusMcp {

// Turns a device's IGenericAccess reflection data into JSON, and back.
//
// This is why the device.* tools are not written per device. Every major device in the
// system, M68000, Z80, 315-5313, YM2612 and SN76489, describes its own state through
// IGenericAccess: a set of pages, each holding a tree of groups, each holding named data
// entries and commands with declared types, limits and display modes. Nothing in this
// daemon knows what a 68000 register is. It walks the tree the device publishes, and a
// device added to the build later is exposed with no change here at all.
//
//
// ADDRESSING AN ENTRY
//
// A numeric data ID is not enough to identify an entry, because a device may publish many
// entries that share one ID and are told apart only by their data context: the M68000
// exposes A0 through A7 as a single RegisterA ID with a different context object per
// register. A caller given only the ID could not say which register it meant.
//
// So entries are addressed by their path through the tree, with '/' between components:
//
//   Registers/User Registers/Address Registers/A0
//
// The path is stable for as long as the device is loaded, it is meaningful to read, and it
// maps one to one onto the ID and context pair the SDK actually needs. Paths are matched
// exactly and case sensitively.
//
//
// LIFETIME
//
// The context pointers this class resolves are owned by the device and live as long as it
// does. Nothing here is cached across calls: the tree is walked afresh each time, so a
// device that rebuilds its reflection data cannot leave the daemon holding a dangling
// context.
class GenericAccessBridge
{
public:
	// Constructors
	explicit GenericAccessBridge(IGenericAccess& target);

	// Description
	// Renders every page as a tree of groups, data entries and commands, with each entry's
	// path, declared type, limits and whether it is writable. This is the schema of the
	// device's state.
	Json DescribePages(bool includeValues) const;

	// Reads every data entry in one page, flattened, with its path and value. Pass an
	// empty page name to read every page. Used by cpu.registers, which asks for the page
	// the processor calls "Registers".
	Json ReadPageValues(const std::string& pageName) const;

	// Reads one entry by path. Returns false and fills errorMessage when the path does not
	// resolve or the device refuses the read.
	bool ReadEntry(const std::string& path, Json& value, std::string& errorMessage) const;

	// Writes one entry by path. A string value is handed to the device to parse using its
	// own display mode, so "0x1234" works where the device displays in hexadecimal; a
	// number or boolean is written as that type directly.
	bool WriteEntry(const std::string& path, const Json& value, std::string& errorMessage);

	// Executes a command by path.
	bool ExecuteCommand(const std::string& path, std::string& errorMessage);

	// Lists the paths of every data entry and command, which is what a caller needs to
	// discover what device.read, device.write and device.execute_command will accept.
	Json ListPaths() const;

private:
	// One resolved entry: everything the SDK needs to act on it.
	struct ResolvedEntry
	{
		ResolvedEntry()
		:entry(0), dataID(0), commandID(0), isCommand(false), hasDataID(false)
		{ }

		const IGenericAccessGroupEntry* entry;
		unsigned int dataID;
		unsigned int commandID;
		bool isCommand;
		bool hasDataID;
		std::string path;
		std::string name;
	};

	// Tree walking
	void WalkGroup(const IGenericAccessGroup& group, const std::string& parentPath, std::vector<ResolvedEntry>& entries, unsigned int depth) const;
	std::vector<ResolvedEntry> CollectEntries() const;
	bool Resolve(const std::string& path, ResolvedEntry& resolved, std::string& errorMessage) const;

	// Value conversion
	// Reads one entry into JSON, producing both the typed value and the string the device
	// would display, because the two carry different information: the number is what a
	// program wants and the display form is how the device says it should be read.
	Json ReadEntryValue(const ResolvedEntry& resolved) const;
	// Renders the declared type, limits and display mode of a data entry.
	Json DescribeDataInfo(unsigned int dataID) const;

private:
	IGenericAccess& _target;
};

} // namespace ExodusMcp

#endif
