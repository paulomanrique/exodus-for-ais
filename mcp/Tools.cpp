#include "Tools.h"

namespace ExodusMcp {

//----------------------------------------------------------------------------------------------------------------------
// The order here is the order tools/list reports, and it is the order a caller works
// through them: get a module loaded, run it, look at the processors, set breakpoints,
// capture a trace, reach the rest of the device state, then build a disassembly.
void RegisterAllTools(ToolRegistry& registry)
{
	RegisterSessionTools(registry);
	RegisterRunTools(registry);
	RegisterCpuTools(registry);
	RegisterBreakpointTools(registry);
	RegisterTraceTools(registry);
	RegisterDeviceTools(registry);
	RegisterDisassemblyTools(registry);
}

} // namespace ExodusMcp
