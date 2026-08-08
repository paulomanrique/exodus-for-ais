#ifndef __MCP_SERVER_H__
#define __MCP_SERVER_H__
#include "Json.h"
#include "Session.h"
#include "ToolRegistry.h"
#include "Transport.h"
#include <string>

namespace ExodusMcp {

// The MCP endpoint: JSON-RPC 2.0 over the stdio transport.
//
// Implements the three methods a tool server has to implement, plus the two lifecycle
// notifications and ping:
//
//   initialize                 negotiate the protocol version and announce capabilities
//   notifications/initialized  the client is ready; no response
//   tools/list                 the tool surface, generated from the registry
//   tools/call                 run one tool
//   ping                       liveness
//   notifications/cancelled    accepted and ignored; the daemon runs one request at a time
//
// Errors are split deliberately. A malformed request, an unknown method or an unparseable
// document is a JSON-RPC error, because the client got the protocol wrong. A tool that
// runs and fails, because the address was out of range or no module was loaded, returns a
// normal result with isError set, because that is an outcome the model should see and
// respond to rather than a transport fault.
class Server
{
public:
	// Constructors
	Server(Transport& transport, Session& session, const ToolRegistry& registry);

	// Runs the request loop until the client closes stdin or calls shutdown. Returns the
	// process exit code.
	int Run();

private:
	// Dispatches one parsed request. Returns false when the response should be suppressed,
	// which is the case for every notification.
	bool HandleRequest(const Json& request, Json& response);

	// Method handlers
	Json HandleInitialize(const Json& params);
	Json HandleToolsList(const Json& params);
	// Fills either result or error. Returns false when the failure is a protocol level
	// one, such as an unknown tool name.
	bool HandleToolsCall(const Json& params, Json& result, Json& error);

	// Response construction
	static Json MakeResponse(const Json& id, Json result);
	static Json MakeError(const Json& id, int code, const std::string& message);

private:
	Transport& _transport;
	Session& _session;
	const ToolRegistry& _registry;
	bool _initialized;
	bool _shutdownRequested;
};

} // namespace ExodusMcp

#endif
