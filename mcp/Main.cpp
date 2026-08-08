// exodus-mcpd
//
// Serves the Exodus emulation core's analysis tooling over the Model Context Protocol on
// stdio, so that an agent porting or converting a Mega Drive game can drive the emulator
// directly: load a module, step it, set breakpoints and watchpoints, read registers and
// memory, capture an execution trace, and run the Active Disassembly pipeline that
// separates code from data.
//
//   exodus-mcpd [options]
//
// The daemon speaks JSON-RPC 2.0 framed as newline delimited JSON on stdin and stdout. It
// loads nothing at startup: a client calls session.load_module and says what it wants.
//
// Note that stdout belongs to the protocol and nothing else. The emulation core writes
// diagnostics to std::wcout from device code, so Transport takes a private duplicate of
// stdout and points file descriptor 1 at stderr before the core is constructed. Every
// diagnostic, from the daemon and from the core alike, goes to stderr.
#include "Server.h"
#include "Session.h"
#include "TextCodec.h"
#include "ToolRegistry.h"
#include "Tools.h"
#include "Transport.h"
#include <cstdlib>
#include <string>

namespace {

//----------------------------------------------------------------------------------------------------------------------
void PrintUsage()
{
	ExodusMcp::Transport::Log(
		"Usage: exodus-mcpd [options]\n"
		"\n"
		"Serves the Exodus emulation core over the Model Context Protocol on stdio.\n"
		"\n"
		"Options:\n"
		"  --base-path <dir>  Directory relative preference paths resolve against\n"
		"                     (default: the working directory)\n"
		"  --module <path>    Load this module at startup instead of waiting for\n"
		"                     session.load_module. Intended for testing.\n"
		"  --mkdir            Create missing preference directories (default: do not)\n"
		"  --list-tools       Print the tool surface as JSON and exit\n"
		"  --help             Show this message");
}

struct Options
{
	Options()
	:createDirectories(false), showHelp(false), listTools(false)
	{ }

	std::wstring basePath;
	std::wstring modulePath;
	bool createDirectories;
	bool showHelp;
	bool listTools;
};

//----------------------------------------------------------------------------------------------------------------------
bool ParseOptions(int argc, char** argv, Options& options)
{
	for (int i = 1; i < argc; ++i)
	{
		std::string argument = argv[i];
		bool argumentTakesValue = (argument == "--base-path") || (argument == "--module");
		if (argumentTakesValue && ((i + 1) >= argc))
		{
			ExodusMcp::Transport::Log("exodus-mcpd: missing value for " + argument);
			return false;
		}

		if (argument == "--help")
		{
			options.showHelp = true;
			return true;
		}
		else if (argument == "--list-tools")
		{
			options.listTools = true;
		}
		else if (argument == "--base-path")
		{
			options.basePath = ExodusMcp::FromUtf8(argv[++i]);
		}
		else if (argument == "--module")
		{
			options.modulePath = ExodusMcp::FromUtf8(argv[++i]);
		}
		else if (argument == "--mkdir")
		{
			options.createDirectories = true;
		}
		else
		{
			ExodusMcp::Transport::Log("exodus-mcpd: unrecognized option " + argument);
			return false;
		}
	}
	return true;
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
int main(int argc, char** argv)
{
	Options options;
	if (!ParseOptions(argc, argv, options))
	{
		PrintUsage();
		return 2;
	}
	if (options.showHelp)
	{
		PrintUsage();
		return 0;
	}

	ExodusMcp::ToolRegistry registry;
	ExodusMcp::RegisterAllTools(registry);

	// --list-tools is a build-time sanity check: it renders the surface without
	// constructing the emulator, so a malformed schema shows up without a module load.
	if (options.listTools)
	{
		ExodusMcp::Json result = ExodusMcp::Json::MakeObject();
		result.Set("tools", registry.DescribeTools());
		ExodusMcp::Transport transport;
		transport.WriteMessage(result.SerializePretty());
		return 0;
	}

	// Claim the protocol channel before the emulation core exists, so that no core
	// diagnostic can ever reach it.
	ExodusMcp::Transport transport;

	ExodusMcp::Session session;
	std::string errorMessage;
	if (!session.Initialize(options.basePath, options.createDirectories, errorMessage))
	{
		ExodusMcp::Transport::Log("exodus-mcpd: " + errorMessage);
		return 1;
	}

	if (!options.modulePath.empty())
	{
		if (!session.LoadModule(options.modulePath, errorMessage))
		{
			ExodusMcp::Transport::Log("exodus-mcpd: " + errorMessage);
			return 1;
		}
		ExodusMcp::Transport::Log("exodus-mcpd: loaded " + ExodusMcp::ToUtf8(options.modulePath));
	}

	ExodusMcp::Server server(transport, session, registry);
	return server.Run();
}
