#include "Server.h"
#include <vector>
#include <algorithm>

namespace ExodusMcp {

namespace {

// JSON-RPC 2.0 error codes.
const int ErrorParse = -32700;
const int ErrorInvalidRequest = -32600;
const int ErrorMethodNotFound = -32601;
const int ErrorInvalidParams = -32602;
const int ErrorInternal = -32603;

// The MCP revision this server implements. The specification says to echo the client's
// requested version when it is supported and to answer with our own when it is not, at
// which point the client decides whether to continue.
const char* ProtocolVersion = "2025-06-18";
const char* ServerName = "exodus-mcpd";
const char* ServerVersion = "0.1.0";

// Levenshtein distance, capped: only used to decide whether a rejected argument name is
// close enough to a real one to be worth suggesting.
size_t EditDistance(const std::string& a, const std::string& b)
{
	std::vector<size_t> previous(b.size() + 1);
	std::vector<size_t> current(b.size() + 1);
	for (size_t j = 0; j <= b.size(); ++j) { previous[j] = j; }
	for (size_t i = 1; i <= a.size(); ++i)
	{
		current[0] = i;
		for (size_t j = 1; j <= b.size(); ++j)
		{
			size_t substitution = previous[j - 1] + ((a[i - 1] == b[j - 1])? 0: 1);
			size_t deletion = previous[j] + 1;
			size_t insertion = current[j - 1] + 1;
			current[j] = std::min(substitution, std::min(deletion, insertion));
		}
		previous = current;
	}
	return previous[b.size()];
}

// Checks that every supplied argument is one the tool declares. Returns false and fills in
// an actionable message otherwise.
bool ValidateArgumentNames(const Tool& tool, const Json& arguments, std::string& errorMessage)
{
	const Json& properties = tool.inputSchema["properties"];
	if (!properties.IsObject())
	{
		// A tool with no declared properties accepts nothing, but treat a missing schema as
		// "unvalidatable" rather than "reject everything", so a schema bug cannot take a
		// working tool offline.
		return true;
	}

	std::vector<std::string> accepted;
	for (const std::pair<std::string, Json>& property : properties.Members())
	{
		accepted.push_back(property.first);
	}

	for (const std::pair<std::string, Json>& argument : arguments.Members())
	{
		if (properties.Has(argument.first))
		{
			continue;
		}

		// Suggest the nearest declared name when one is close. "size" for "length" is not
		// close by edit distance, so the list of accepted names carries that case.
		std::string suggestion;
		size_t bestDistance = 0;
		for (const std::string& candidate : accepted)
		{
			size_t distance = EditDistance(argument.first, candidate);
			if (suggestion.empty() || (distance < bestDistance))
			{
				suggestion = candidate;
				bestDistance = distance;
			}
		}

		errorMessage = "unknown argument \"" + argument.first + "\" for " + tool.name;
		if (!suggestion.empty() && (bestDistance <= 2))
		{
			errorMessage += "; did you mean \"" + suggestion + "\"?";
		}
		errorMessage += ". Accepted: ";
		for (size_t i = 0; i < accepted.size(); ++i)
		{
			errorMessage += (i > 0? ", ": "") + accepted[i];
		}
		errorMessage += ".";
		return false;
	}
	return true;
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
// Constructors
//----------------------------------------------------------------------------------------------------------------------
Server::Server(Transport& transport, Session& session, const ToolRegistry& registry)
:_transport(transport), _session(session), _registry(registry), _initialized(false), _shutdownRequested(false)
{ }

//----------------------------------------------------------------------------------------------------------------------
// Request loop
//----------------------------------------------------------------------------------------------------------------------
int Server::Run()
{
	std::string message;
	while (!_shutdownRequested && _transport.ReadMessage(message))
	{
		Json request;
		std::string parseErrorMessage;
		if (!Json::Parse(message, request, parseErrorMessage))
		{
			// A document that does not parse has no id to answer against, so the reply
			// carries a null id, as the specification requires.
			_transport.WriteMessage(MakeError(Json(), ErrorParse, "could not parse the request: " + parseErrorMessage).Serialize());
			continue;
		}

		// A batch is an array of requests. Supporting it costs a loop and avoids a client
		// that batches by default failing in a confusing way.
		if (request.IsArray())
		{
			if (request.Size() == 0)
			{
				_transport.WriteMessage(MakeError(Json(), ErrorInvalidRequest, "an empty batch is not a valid request").Serialize());
				continue;
			}
			Json responses = Json::MakeArray();
			for (size_t requestNo = 0; requestNo < request.Size(); ++requestNo)
			{
				Json response;
				if (HandleRequest(request[requestNo], response))
				{
					responses.Push(response);
				}
			}
			// A batch consisting only of notifications gets no reply at all.
			if (responses.Size() > 0)
			{
				_transport.WriteMessage(responses.Serialize());
			}
			continue;
		}

		Json response;
		if (HandleRequest(request, response))
		{
			if (!_transport.WriteMessage(response.Serialize()))
			{
				// The client has gone. Stop rather than spinning on a dead pipe.
				break;
			}
		}
	}

	// Whatever ends the loop, the emulation core must not be left with a worker thread
	// running while the process tears itself down.
	_session.Unload();
	return 0;
}

//----------------------------------------------------------------------------------------------------------------------
bool Server::HandleRequest(const Json& request, Json& response)
{
	if (!request.IsObject())
	{
		response = MakeError(Json(), ErrorInvalidRequest, "a request must be a JSON object");
		return true;
	}

	const Json& id = request["id"];
	// A request without an id is a notification: it is handled, but never answered, even
	// if it fails.
	bool isNotification = !request.Has("id") || id.IsNull();

	if (request["jsonrpc"].AsString() != "2.0")
	{
		if (isNotification) { return false; }
		response = MakeError(id, ErrorInvalidRequest, "\"jsonrpc\" must be \"2.0\"");
		return true;
	}

	const Json& methodValue = request["method"];
	if (!methodValue.IsString())
	{
		if (isNotification) { return false; }
		response = MakeError(id, ErrorInvalidRequest, "\"method\" is required and must be a string");
		return true;
	}
	std::string method = methodValue.AsString();
	const Json& params = request["params"];

	if (method == "initialize")
	{
		if (isNotification) { return false; }
		response = MakeResponse(id, HandleInitialize(params));
		return true;
	}
	if (method == "notifications/initialized")
	{
		_initialized = true;
		return false;
	}
	if ((method == "notifications/cancelled") || (method == "notifications/progress"))
	{
		// The daemon handles one request at a time, so there is never an in-flight request
		// to cancel by the time a cancellation arrives. Accepting and ignoring it is
		// correct and keeps a well behaved client from seeing a spurious error.
		return false;
	}
	if (method == "ping")
	{
		if (isNotification) { return false; }
		response = MakeResponse(id, Json::MakeObject());
		return true;
	}
	if (method == "shutdown")
	{
		_shutdownRequested = true;
		if (isNotification) { return false; }
		Json result = Json::MakeObject();
		result.Set("ok", true);
		response = MakeResponse(id, result);
		return true;
	}
	if (method == "tools/list")
	{
		if (isNotification) { return false; }
		response = MakeResponse(id, HandleToolsList(params));
		return true;
	}
	if (method == "tools/call")
	{
		if (isNotification) { return false; }
		Json result;
		Json error;
		if (!HandleToolsCall(params, result, error))
		{
			response = MakeError(id, (int)error["code"].AsInteger(ErrorInternal), error["message"].AsString());
			return true;
		}
		response = MakeResponse(id, result);
		return true;
	}

	if (isNotification)
	{
		// An unrecognized notification is ignored rather than answered, since a
		// notification has no reply channel.
		return false;
	}
	response = MakeError(id, ErrorMethodNotFound, "unknown method \"" + method + "\"");
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
// Method handlers
//----------------------------------------------------------------------------------------------------------------------
Json Server::HandleInitialize(const Json& params)
{
	// Echo the client's protocol version when it names one, so that a client speaking an
	// older revision is not forced to reconnect. When it names one we do not recognize we
	// answer with ours and let it decide.
	std::string requestedVersion = params["protocolVersion"].AsString();
	std::string negotiatedVersion = requestedVersion.empty()? ProtocolVersion: requestedVersion;

	Json capabilities = Json::MakeObject();
	Json toolsCapability = Json::MakeObject();
	// The tool list is fixed at startup, so there is never a list-changed notification.
	toolsCapability.Set("listChanged", false);
	capabilities.Set("tools", toolsCapability);

	Json serverInfo = Json::MakeObject();
	serverInfo.Set("name", ServerName);
	serverInfo.Set("version", ServerVersion);

	Json result = Json::MakeObject();
	result.Set("protocolVersion", negotiatedVersion);
	result.Set("capabilities", capabilities);
	result.Set("serverInfo", serverInfo);
	result.Set("instructions",
		"Drives the Exodus cycle-accurate Sega Mega Drive emulator for analysis. "
		"Call session.load_module first; everything else needs a loaded module. That loads a machine, not a game: "
		"to run a cartridge, follow it with session.load_rom, which returns the whole system to power-on, so do it "
		"before setting breakpoints or writing memory. "
		"The emulator is either stopped or free-running, and every tool that reads device state requires stopped, "
		"because reading while it runs returns torn data. run.step_frames and run.step_device are synchronous and "
		"always leave it stopped; run.start free-runs until run.stop or a breakpoint. "
		"Devices are addressed by handle or by instance name from session.info. "
		"For a code/data map of a ROM, record execution with disasm.start, run, then disasm.analyze and "
		"disasm.export with format \"json\".");
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
Json Server::HandleToolsList(const Json& params)
{
	// The tool list is small and fixed, so it is returned whole. Pagination is part of the
	// specification, and a client that sends a cursor gets an empty page rather than the
	// list a second time.
	Json result = Json::MakeObject();
	if (params.Has("cursor") && params["cursor"].IsString() && !params["cursor"].AsString().empty())
	{
		result.Set("tools", Json::MakeArray());
		return result;
	}
	result.Set("tools", _registry.DescribeTools());
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
bool Server::HandleToolsCall(const Json& params, Json& result, Json& error)
{
	const Json& nameValue = params["name"];
	if (!nameValue.IsString() || nameValue.AsString().empty())
	{
		error = Json::MakeObject();
		error.Set("code", ErrorInvalidParams);
		error.Set("message", "\"name\" is required and must be a non-empty string");
		return false;
	}
	std::string toolName = nameValue.AsString();

	const Tool* tool = _registry.Find(toolName);
	if (tool == 0)
	{
		error = Json::MakeObject();
		error.Set("code", ErrorMethodNotFound);
		error.Set("message", "unknown tool \"" + toolName + "\"");
		return false;
	}

	// Absent arguments are an empty object, so that a tool with only optional arguments can
	// be called with no arguments at all.
	Json arguments = params.Has("arguments")? params["arguments"]: Json::MakeObject();
	if (!arguments.IsObject())
	{
		error = Json::MakeObject();
		error.Set("code", ErrorInvalidParams);
		error.Set("message", "\"arguments\" must be an object");
		return false;
	}

	// Reject arguments the tool does not declare, rather than ignoring them.
	//
	// This matters more than it looks. Every argument reader here is "use it if present,
	// otherwise take the default", so an argument named wrongly -- "size" where the schema
	// says "length", or a plain typo -- used to be dropped silently and the tool ran with
	// its default. The caller got a successful response containing the wrong thing, and
	// found out much later somewhere unrelated. A caller that misnames an argument has a
	// bug, and the only useful moment to say so is now.
	// Reported as a tool error rather than a JSON-RPC one, matching how every other
	// caller-fixable mistake here is reported -- an unresolvable device name, for instance.
	// A protocol-level error reads to a client as a broken connection; this is a bad call,
	// and the caller can fix it from the message.
	std::string errorMessage;
	Json toolResult;
	if (ValidateArgumentNames(*tool, arguments, errorMessage))
	{
		toolResult = tool->handler(_session, arguments, errorMessage);
	}
	bool toolFailed = !errorMessage.empty();

	// The structured payload is the real answer. The text block carries the same value
	// serialized, because the specification requires content and because a client that
	// does not read structuredContent still gets everything.
	Json payload;
	if (toolFailed)
	{
		payload = Json::MakeObject();
		payload.Set("error", errorMessage);
		payload.Set("tool", toolName);
		// A failing tool often still has something useful to say, most often the emulation
		// core's event log, so whatever it produced is kept alongside the error.
		if (toolResult.IsObject() && (toolResult.Size() > 0))
		{
			payload.Set("details", toolResult);
		}
	}
	else
	{
		payload = std::move(toolResult);
	}

	Json textBlock = Json::MakeObject();
	textBlock.Set("type", "text");
	textBlock.Set("text", payload.SerializePretty());
	Json content = Json::MakeArray();
	content.Push(textBlock);

	result = Json::MakeObject();
	result.Set("content", content);
	if (payload.IsObject())
	{
		result.Set("structuredContent", payload);
	}
	result.Set("isError", toolFailed);
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
// Response construction
//----------------------------------------------------------------------------------------------------------------------
Json Server::MakeResponse(const Json& id, Json result)
{
	Json response = Json::MakeObject();
	response.Set("jsonrpc", "2.0");
	response.Set("id", id);
	response.Set("result", std::move(result));
	return response;
}

//----------------------------------------------------------------------------------------------------------------------
Json Server::MakeError(const Json& id, int code, const std::string& message)
{
	Json errorObject = Json::MakeObject();
	errorObject.Set("code", code);
	errorObject.Set("message", message);

	Json response = Json::MakeObject();
	response.Set("jsonrpc", "2.0");
	response.Set("id", id);
	response.Set("error", errorObject);
	return response;
}

} // namespace ExodusMcp
