#include "Tools.h"
#include "GenericAccessBridge.h"
#include "TextCodec.h"
#include "System.h"
#include "Processor/Processor.pkg"
#include <vector>

namespace ExodusMcp {

namespace {

// A cap on how much memory one read may return. A caller asking for a whole ROM in one
// call would produce a response large enough to be useless to a model and slow to
// serialize; the limit forces a windowed read and is reported in the response.
const unsigned int MaximumReadLength = 65536;
// A cap on how many instructions one disassembly request may return, for the same reason.
const unsigned int MaximumDisassemblyCount = 4096;

//----------------------------------------------------------------------------------------------------------------------
// Describes the shape of a processor: bus widths, masks, and the character widths the SDK
// uses to format each. A caller needs these to interpret every address and value the other
// tools return.
Json DescribeProcessorShape(IProcessor& processor)
{
	Json shape = Json::MakeObject();
	shape.Set("byte_bit_count", processor.GetByteBitCount());
	shape.Set("pc_width", processor.GetPCWidth());
	shape.Set("address_bus_width", processor.GetAddressBusWidth());
	shape.Set("data_bus_width", processor.GetDataBusWidth());
	shape.Set("minimum_opcode_byte_size", processor.GetMinimumOpcodeByteSize());
	shape.Set("minimum_data_byte_size", processor.GetMinimumDataByteSize());
	shape.Set("pc_mask", processor.GetPCMask());
	shape.Set("address_bus_mask", processor.GetAddressBusMask());
	shape.Set("data_bus_mask", processor.GetDataBusMask());
	shape.Set("clock_speed_hz", processor.GetClockSpeed());
	shape.Set("active_disassembly_supported", processor.ActiveDisassemblySupported());
	return shape;
}

//----------------------------------------------------------------------------------------------------------------------
// cpu.list
//----------------------------------------------------------------------------------------------------------------------
Json CpuList(Session& session, const Json& arguments, std::string& errorMessage)
{
	Json result = Json::MakeObject();
	if (!session.RequireStopped(errorMessage))
	{
		return result;
	}

	Json processors = Json::MakeArray();
	for (const Session::DeviceEntry& deviceEntry : session.GetDevices())
	{
		if (deviceEntry.processor == 0)
		{
			continue;
		}
		Json processor = ToolSupport::DescribeDevice(deviceEntry);
		ToolSupport::SetAddress(processor, "pc", deviceEntry.processor->GetCurrentPC(), deviceEntry.processor->GetPCCharWidth());
		processor.Set("shape", DescribeProcessorShape(*deviceEntry.processor));
		processors.Push(processor);
	}
	result.Set("processors", processors);
	result.Set("count", processors.Size());
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// cpu.registers
//----------------------------------------------------------------------------------------------------------------------
Json CpuRegisters(Session& session, const Json& arguments, std::string& errorMessage)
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

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	ToolSupport::SetAddress(result, "pc", deviceEntry->processor->GetCurrentPC(), deviceEntry->processor->GetPCCharWidth());

	// The register set is not hardcoded anywhere in this daemon. It is read out of the
	// device's own IGenericAccess reflection data: the M68000 publishes a page called
	// "Registers" containing address registers, data registers, CCR flags and the
	// supervisor registers, and the Z80 publishes its own. Reading the named page keeps
	// this tool correct for any processor that implements the interface, including ones
	// added later.
	//
	// The page name is an argument rather than a constant so that a caller can reach a
	// processor whose register page is named differently, and so that omitting it can fall
	// back to every page rather than silently returning nothing.
	std::string pageName = Args::OptionalString(arguments, "page", "Registers");
	bool includeAllPages = Args::OptionalBool(arguments, "all_pages", false);

	GenericAccessBridge bridge(*deviceEntry->processor);
	Json registers = bridge.ReadPageValues(includeAllPages? std::string(): pageName);
	if ((registers.Size() == 0) && !includeAllPages)
	{
		// A processor without the expected page is not an error; fall back to everything
		// it publishes rather than returning an empty set that looks like a failure.
		registers = bridge.ReadPageValues(std::string());
		result.Set("page_fallback", true);
	}
	result.Set("registers", registers);
	result.Set("count", registers.Size());
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// cpu.read_memory
//----------------------------------------------------------------------------------------------------------------------
Json CpuReadMemory(Session& session, const Json& arguments, std::string& errorMessage)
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
	unsigned int address = 0;
	if (!Args::RequireUInt(arguments, "address", address, errorMessage))
	{
		return result;
	}
	unsigned int length = 0;
	if (!Args::OptionalUInt(arguments, "length", 16, length, errorMessage))
	{
		return result;
	}

	const Session::DeviceEntry* deviceEntry = session.ResolveProcessor(deviceReference, errorMessage);
	if (deviceEntry == 0)
	{
		return result;
	}
	IProcessor& processor = *deviceEntry->processor;

	if (length == 0)
	{
		errorMessage = "argument \"length\" must be greater than zero";
		return result;
	}
	bool truncated = false;
	if (length > MaximumReadLength)
	{
		length = MaximumReadLength;
		truncated = true;
	}

	// Reads go through the processor's own memory space, so they see the bus exactly as
	// the processor does: mapped devices, mirrors and all. The address is masked the same
	// way the processor masks it, so a wrapped address reads what the hardware would read
	// rather than failing.
	unsigned int addressBusMask = processor.GetAddressBusMask();
	unsigned int byteCharWidth = processor.GetByteCharWidth();
	unsigned int addressCharWidth = processor.GetAddressBusCharWidth();

	Json bytes = Json::MakeArray();
	std::string hexText;
	hexText.reserve((size_t)length * 2);
	static const char* hexDigits = "0123456789ABCDEF";
	for (unsigned int offset = 0; offset < length; ++offset)
	{
		unsigned int byteValue = processor.GetMemorySpaceByte((address + offset) & addressBusMask);
		bytes.Push(byteValue);
		// The hex string is a convenience for a reader; the byte array is the data. A
		// processor whose byte is wider than 8 bits still renders correctly because the
		// width comes from the processor.
		for (unsigned int digitNo = byteCharWidth; digitNo > 0; --digitNo)
		{
			hexText += hexDigits[(byteValue >> ((digitNo - 1) * 4)) & 0x0F];
		}
	}

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	ToolSupport::SetAddress(result, "address", address, addressCharWidth);
	result.Set("length", length);
	result.Set("byte_bit_count", processor.GetByteBitCount());
	result.Set("bytes", bytes);
	result.Set("hex", hexText);
	if (truncated)
	{
		result.Set("truncated", true);
		result.Set("truncated_note", "length was capped at " + std::to_string(MaximumReadLength) + " bytes; issue further reads to cover the rest");
	}
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// cpu.write_memory
//----------------------------------------------------------------------------------------------------------------------
Json CpuWriteMemory(Session& session, const Json& arguments, std::string& errorMessage)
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
	unsigned int address = 0;
	if (!Args::RequireUInt(arguments, "address", address, errorMessage))
	{
		return result;
	}

	const Session::DeviceEntry* deviceEntry = session.ResolveProcessor(deviceReference, errorMessage);
	if (deviceEntry == 0)
	{
		return result;
	}
	IProcessor& processor = *deviceEntry->processor;

	// Data may be given either as an array of byte values or as a hex string. The string
	// form is there because it is what a caller reading cpu.read_memory's "hex" field
	// already has in hand.
	std::vector<unsigned int> dataBytes;
	const Json& bytesArgument = arguments["bytes"];
	const Json& hexArgument = arguments["hex"];
	if (bytesArgument.IsArray())
	{
		for (size_t byteNo = 0; byteNo < bytesArgument.Size(); ++byteNo)
		{
			const Json& byteValue = bytesArgument[byteNo];
			if (!byteValue.IsNumber())
			{
				errorMessage = "every element of \"bytes\" must be a number";
				return result;
			}
			dataBytes.push_back((unsigned int)byteValue.AsInteger());
		}
	}
	else if (hexArgument.IsString())
	{
		const std::string& hexText = hexArgument.AsString();
		unsigned int byteCharWidth = processor.GetByteCharWidth();
		if ((byteCharWidth == 0) || ((hexText.size() % byteCharWidth) != 0))
		{
			errorMessage = "\"hex\" must contain a whole number of bytes, at " + std::to_string(byteCharWidth) + " hex digits per byte for this processor";
			return result;
		}
		for (size_t charNo = 0; charNo < hexText.size(); charNo += byteCharWidth)
		{
			unsigned int byteValue = 0;
			for (unsigned int digitNo = 0; digitNo < byteCharWidth; ++digitNo)
			{
				char digitChar = hexText[charNo + digitNo];
				unsigned int digit;
				if ((digitChar >= '0') && (digitChar <= '9')) { digit = (unsigned int)(digitChar - '0'); }
				else if ((digitChar >= 'a') && (digitChar <= 'f')) { digit = (unsigned int)(digitChar - 'a') + 10; }
				else if ((digitChar >= 'A') && (digitChar <= 'F')) { digit = (unsigned int)(digitChar - 'A') + 10; }
				else
				{
					errorMessage = "\"hex\" contains a character that is not a hexadecimal digit";
					return result;
				}
				byteValue = (byteValue << 4) | digit;
			}
			dataBytes.push_back(byteValue);
		}
	}
	else
	{
		errorMessage = "either \"bytes\" (an array of byte values) or \"hex\" (a hex string) is required";
		return result;
	}

	if (dataBytes.empty())
	{
		errorMessage = "no data was supplied to write";
		return result;
	}
	if (dataBytes.size() > MaximumReadLength)
	{
		errorMessage = "at most " + std::to_string(MaximumReadLength) + " bytes may be written in one call";
		return result;
	}

	unsigned int dataBusMask = processor.GetDataBusMask();
	unsigned int byteBitCount = processor.GetByteBitCount();
	unsigned int byteValueMask = (byteBitCount >= 32)? 0xFFFFFFFFu: ((1u << byteBitCount) - 1u);
	unsigned int addressBusMask = processor.GetAddressBusMask();
	(void)dataBusMask;

	for (size_t byteNo = 0; byteNo < dataBytes.size(); ++byteNo)
	{
		// Each value is masked to the processor's byte width rather than rejected, so that
		// a caller passing a signed value or an over-wide value writes the low bits, which
		// is what the hardware would store.
		processor.SetMemorySpaceByte((unsigned int)(address + byteNo) & addressBusMask, dataBytes[byteNo] & byteValueMask);
	}

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	ToolSupport::SetAddress(result, "address", address, processor.GetAddressBusCharWidth());
	result.Set("length", (unsigned int)dataBytes.size());
	// A write into ROM is silently dropped by the memory device rather than reported, so
	// the response says what was written back rather than claiming success.
	result.Set("note", "writes go through the processor's memory space; a write to a read-only region is discarded by the target device without an error. Read the range back to confirm.");
	ToolSupport::AttachEventLog(session, result);
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
// cpu.disassemble
//----------------------------------------------------------------------------------------------------------------------
Json CpuDisassemble(Session& session, const Json& arguments, std::string& errorMessage)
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

	// Defaulting the address to the current PC makes "disassemble where we are" a one
	// argument call, which is the overwhelmingly common case after a step or a breakpoint.
	unsigned int address = 0;
	if (!Args::OptionalUInt(arguments, "address", processor.GetCurrentPC(), address, errorMessage))
	{
		return result;
	}
	unsigned int count = 0;
	if (!Args::OptionalUInt(arguments, "count", 16, count, errorMessage))
	{
		return result;
	}
	if (count == 0)
	{
		errorMessage = "argument \"count\" must be greater than zero";
		return result;
	}
	bool truncated = false;
	if (count > MaximumDisassemblyCount)
	{
		count = MaximumDisassemblyCount;
		truncated = true;
	}

	unsigned int addressBusMask = processor.GetAddressBusMask();
	unsigned int addressCharWidth = processor.GetAddressBusCharWidth();
	unsigned int byteCharWidth = processor.GetByteCharWidth();
	static const char* hexDigits = "0123456789ABCDEF";

	Json instructions = Json::MakeArray();
	unsigned int currentAddress = address;
	for (unsigned int instructionNo = 0; instructionNo < count; ++instructionNo)
	{
		OpcodeInfo opcodeInfo;
		bool decoded = processor.GetOpcodeInfo(currentAddress, opcodeInfo);

		Json instruction = Json::MakeObject();
		ToolSupport::SetAddress(instruction, "address", currentAddress, addressCharWidth);

		// An undecodable word is reported as invalid and skipped by the processor's
		// minimum opcode size, rather than aborting the run. Data embedded in a code
		// stream is normal, and a caller wants to see the rest of the block.
		unsigned int opcodeSize = decoded? opcodeInfo.GetOpcodeSize(): 0;
		if (!decoded || !opcodeInfo.GetIsValidOpcode() || (opcodeSize == 0))
		{
			opcodeSize = processor.GetMinimumOpcodeByteSize();
			if (opcodeSize == 0)
			{
				opcodeSize = 1;
			}
			instruction.Set("valid", false);
			instruction.Set("size", opcodeSize);
		}
		else
		{
			instruction.Set("valid", true);
			instruction.Set("size", opcodeSize);
			instruction.Set("mnemonic", ToUtf8(opcodeInfo.GetOpcodeNameDisassembly()));
			instruction.Set("operands", ToUtf8(opcodeInfo.GetOpcodeArgumentsDisassembly()));

			std::wstring comment = opcodeInfo.GetDisassemblyComment();
			if (!comment.empty())
			{
				instruction.Set("comment", ToUtf8(comment));
			}

			// Where control can go next. This is what makes the output a graph rather than
			// a listing: an agent following code paths needs the successors, and needs to
			// know when the processor could not determine them.
			std::set<unsigned int> resultantPCLocations = opcodeInfo.GetResultantPCLocations();
			if (!resultantPCLocations.empty())
			{
				Json successors = Json::MakeArray();
				for (unsigned int successorAddress : resultantPCLocations)
				{
					successors.Push(successorAddress);
				}
				instruction.Set("successors", successors);
			}
			if (opcodeInfo.GetHasUndeterminedResultantPCLocation())
			{
				// An indirect jump, a computed branch, or a return. The successor set is
				// incomplete and a caller must not treat it as exhaustive.
				instruction.Set("has_undetermined_successor", true);
			}

			std::set<unsigned int> labelTargetLocations = opcodeInfo.GetLabelTargetLocations();
			if (!labelTargetLocations.empty())
			{
				Json labelTargets = Json::MakeArray();
				for (unsigned int labelTarget : labelTargetLocations)
				{
					labelTargets.Push(labelTarget);
				}
				instruction.Set("label_targets", labelTargets);
			}
			if (opcodeInfo.GetOpcodeIsCountedLoop())
			{
				instruction.Set("is_counted_loop", true);
				ToolSupport::SetAddress(instruction, "counted_loop_end", opcodeInfo.GetOpcodeCountedLoopEndLocation(), addressCharWidth);
			}
		}

		// The raw bytes, so that a caller can re-encode or compare without a second read.
		std::string opcodeHex;
		for (unsigned int byteNo = 0; byteNo < opcodeSize; ++byteNo)
		{
			unsigned int byteValue = processor.GetMemorySpaceByte((currentAddress + byteNo) & addressBusMask);
			for (unsigned int digitNo = byteCharWidth; digitNo > 0; --digitNo)
			{
				opcodeHex += hexDigits[(byteValue >> ((digitNo - 1) * 4)) & 0x0F];
			}
		}
		instruction.Set("bytes_hex", opcodeHex);

		instructions.Push(instruction);
		currentAddress = (currentAddress + opcodeSize) & addressBusMask;
	}

	result.Set("device", ToolSupport::DescribeDevice(*deviceEntry));
	ToolSupport::SetAddress(result, "address", address, addressCharWidth);
	ToolSupport::SetAddress(result, "end_address", currentAddress, addressCharWidth);
	result.Set("count", instructions.Size());
	result.Set("instructions", instructions);
	if (truncated)
	{
		result.Set("truncated", true);
		result.Set("truncated_note", "count was capped at " + std::to_string(MaximumDisassemblyCount));
	}
	return result;
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
// Registration
//----------------------------------------------------------------------------------------------------------------------
void RegisterCpuTools(ToolRegistry& registry)
{
	{
		registry.Add("cpu.list",
			"List the loaded devices that are processors, with each one's current PC and its bus widths, masks "
			"and clock speed. Requires the emulator to be stopped.",
			Schema::Object(), &CpuList);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name, from cpu.list. For the Mega Drive's main CPU this is \"Main 68000\".", true);
		Schema::Property(schema, "page", "string",
			"Name of the reflection page to read, defaulting to \"Registers\". The register set is not hardcoded: "
			"it is read from the device's own IGenericAccess reflection data.", false);
		Schema::Property(schema, "all_pages", "boolean", "Read every page the device publishes rather than one. Defaults to false.", false);
		registry.Add("cpu.registers",
			"Read a processor's registers, discovered from the device's own reflection data rather than from a "
			"hardcoded table. Values are returned both as the device formats them and, where the type allows, as "
			"numbers. Requires the emulator to be stopped.",
			schema, &CpuRegisters);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name.", true);
		Schema::Property(schema, "address", "string", "Start address. A number, or a string such as \"0x1000\".", true);
		Schema::IntegerProperty(schema, "length", "Number of bytes to read. Capped at 65536 per call.", false, 16);
		registry.Add("cpu.read_memory",
			"Read bytes from a processor's memory space, seeing the bus exactly as that processor does, including "
			"mapped devices and mirrors. Returns both a byte array and a hex string. Requires the emulator to be stopped.",
			schema, &CpuReadMemory);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name.", true);
		Schema::Property(schema, "address", "string", "Start address. A number, or a string such as \"0x1000\".", true);
		Schema::Property(schema, "bytes", "array", "Byte values to write. Either this or \"hex\" is required.", false);
		Schema::Property(schema, "hex", "string", "Bytes to write as a hex string, in the form cpu.read_memory returns. Either this or \"bytes\" is required.", false);
		registry.Add("cpu.write_memory",
			"Write bytes into a processor's memory space. A write to a read-only region is discarded by the target "
			"device without reporting an error, so read the range back to confirm. Requires the emulator to be stopped.",
			schema, &CpuWriteMemory);
	}
	{
		Json schema = Schema::Object();
		Schema::Property(schema, "device", "string", "Processor handle or instance name.", true);
		Schema::Property(schema, "address", "string", "Address to start at. A number, or a string such as \"0x1000\". Defaults to the current PC.", false);
		Schema::IntegerProperty(schema, "count", "Number of instructions to decode. Capped at 4096 per call.", false, 16);
		registry.Add("cpu.disassemble",
			"Disassemble instructions starting at an address, using the processor's own decoder. Each instruction "
			"reports its mnemonic, operands, size, raw bytes, and where control can go next, including whether the "
			"successor set is incomplete because the target is computed. Requires the emulator to be stopped.",
			schema, &CpuDisassemble);
	}
}

} // namespace ExodusMcp
