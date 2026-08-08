#ifndef __MCP_TOOLREGISTRY_H__
#define __MCP_TOOLREGISTRY_H__
#include "Json.h"
#include <functional>
#include <string>
#include <vector>

namespace ExodusMcp {

class Session;

// A tool, as MCP describes it, plus the code that runs it.
//
// The handler returns the tool's result as JSON. On failure it returns whatever it has and
// fills errorMessage, and the server reports the call as a tool error rather than as a
// JSON-RPC error: a tool that fails because the caller asked for something impossible is a
// normal outcome that the model should see and react to, not a protocol fault.
struct Tool
{
	typedef std::function<Json(Session&, const Json& arguments, std::string& errorMessage)> Handler;

	std::string name;
	std::string description;
	// A JSON Schema object describing the arguments. Built by the helpers in
	// ToolRegistry.cpp rather than written out by hand, so that the schema and the reader
	// cannot drift apart.
	Json inputSchema;
	Handler handler;
};

// The set of tools the daemon serves. Populated once at startup.
class ToolRegistry
{
public:
	// Registration
	void Add(const std::string& name, const std::string& description, Json inputSchema, Tool::Handler handler);

	// Lookup
	const Tool* Find(const std::string& name) const;
	const std::vector<Tool>& Tools() const;

	// Serialization
	// Renders the registry as the array MCP's tools/list expects.
	Json DescribeTools() const;

private:
	std::vector<Tool> _tools;
};

// Schema construction helpers.
//
// These exist so that a tool's schema is written next to its handler in one readable line
// per argument, instead of as a wall of nested object literals. A tool whose schema is
// tedious to write ends up with a schema nobody maintains.
namespace Schema {

// An object schema with no properties.
Json Object();
// Adds a property. Required properties are listed in the schema's "required" array in the
// order they were added.
Json& Property(Json& schema, const std::string& name, const std::string& type, const std::string& description, bool required);
// Adds a property with an enumerated set of permitted string values.
Json& EnumProperty(Json& schema, const std::string& name, const std::vector<std::string>& values, const std::string& description, bool required);
// Adds an integer property with a documented default.
Json& IntegerProperty(Json& schema, const std::string& name, const std::string& description, bool required, long long defaultValue);

} // namespace Schema

// Argument reading helpers.
//
// Every one of these takes an untrusted value straight off the wire. They validate rather
// than assume, and report the argument by name so that a client gets an error it can act
// on instead of a default that silently does the wrong thing.
namespace Args {

bool RequireString(const Json& arguments, const std::string& name, std::string& value, std::string& errorMessage);
std::string OptionalString(const Json& arguments, const std::string& name, const std::string& defaultValue);
// Reads an unsigned integer. Accepts a JSON number, and also a string, so that a client
// can pass an address as "0x1000" without losing precision or guessing at the base. A
// string is parsed as hexadecimal when it carries an 0x prefix and as decimal otherwise.
bool RequireUInt(const Json& arguments, const std::string& name, unsigned int& value, std::string& errorMessage);
bool OptionalUInt(const Json& arguments, const std::string& name, unsigned int defaultValue, unsigned int& value, std::string& errorMessage);
bool OptionalBool(const Json& arguments, const std::string& name, bool defaultValue);
bool OptionalDouble(const Json& arguments, const std::string& name, double defaultValue, double& value, std::string& errorMessage);

} // namespace Args

} // namespace ExodusMcp

#endif
