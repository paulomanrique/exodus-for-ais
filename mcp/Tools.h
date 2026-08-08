#ifndef __MCP_TOOLS_H__
#define __MCP_TOOLS_H__
#include "Json.h"
#include "Session.h"
#include "ToolRegistry.h"
#include <string>

namespace ExodusMcp {

// Registration entry points, one per tool group. Each is called once at startup and adds
// its tools to the registry. They are split by file so that a group can be read on its own.
void RegisterSessionTools(ToolRegistry& registry);
void RegisterRunTools(ToolRegistry& registry);
void RegisterCpuTools(ToolRegistry& registry);
void RegisterBreakpointTools(ToolRegistry& registry);
void RegisterTraceTools(ToolRegistry& registry);
void RegisterDeviceTools(ToolRegistry& registry);
void RegisterDisassemblyTools(ToolRegistry& registry);

// Registers every group, in the order they appear in tools/list.
void RegisterAllTools(ToolRegistry& registry);

// Helpers shared between tool groups.
namespace ToolSupport {

// Renders one device as JSON. Both the handle and the instance name are reported, and the
// field names say which is which, because the two are easy to confuse: in the Mega Drive
// module the 68000's instance name is "Main 68000" while its class name is "M68000".
Json DescribeDevice(const Session::DeviceEntry& deviceEntry);

// Formats an address as an 0x-prefixed uppercase hex string of the given character width.
// Numeric fields in a response stay numeric; this is only for the "_hex" companions, which
// exist so that a response can be read by a person without mental arithmetic.
std::string HexString(unsigned int value, unsigned int charWidth);

// Adds "<name>" as a number and "<name>_hex" as a string, in that order.
void SetAddress(Json& object, const std::string& name, unsigned int value, unsigned int charWidth);

// Attaches the emulation core's event log to a response if anything was logged. Several
// operations report failure only through the log, so a tool that can trip one of them
// calls this before returning.
void AttachEventLog(Session& session, Json& result);

} // namespace ToolSupport

} // namespace ExodusMcp

#endif
