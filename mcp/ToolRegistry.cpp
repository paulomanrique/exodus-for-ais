#include "ToolRegistry.h"
#include <cerrno>
#include <cstdlib>

namespace ExodusMcp {

//----------------------------------------------------------------------------------------------------------------------
// Registration
//----------------------------------------------------------------------------------------------------------------------
void ToolRegistry::Add(const std::string& name, const std::string& description, Json inputSchema, Tool::Handler handler)
{
	Tool tool;
	tool.name = name;
	tool.description = description;
	tool.inputSchema = std::move(inputSchema);
	tool.handler = std::move(handler);
	_tools.push_back(std::move(tool));
}

//----------------------------------------------------------------------------------------------------------------------
const Tool* ToolRegistry::Find(const std::string& name) const
{
	for (const Tool& tool : _tools)
	{
		if (tool.name == name)
		{
			return &tool;
		}
	}
	return 0;
}

//----------------------------------------------------------------------------------------------------------------------
const std::vector<Tool>& ToolRegistry::Tools() const
{
	return _tools;
}

//----------------------------------------------------------------------------------------------------------------------
Json ToolRegistry::DescribeTools() const
{
	Json toolArray = Json::MakeArray();
	for (const Tool& tool : _tools)
	{
		Json toolObject = Json::MakeObject();
		toolObject.Set("name", tool.name);
		toolObject.Set("description", tool.description);
		toolObject.Set("inputSchema", tool.inputSchema);
		toolArray.Push(toolObject);
	}
	return toolArray;
}

//----------------------------------------------------------------------------------------------------------------------
// Schema construction helpers
//----------------------------------------------------------------------------------------------------------------------
namespace Schema {

//----------------------------------------------------------------------------------------------------------------------
Json Object()
{
	Json schema = Json::MakeObject();
	schema.Set("type", "object");
	schema.Set("properties", Json::MakeObject());
	return schema;
}

namespace {

//----------------------------------------------------------------------------------------------------------------------
void AddProperty(Json& schema, const std::string& name, Json property, bool required)
{
	Json properties = schema["properties"];
	properties.Set(name, std::move(property));
	schema.Set("properties", properties);

	if (required)
	{
		Json requiredNames = schema.Has("required")? schema["required"]: Json::MakeArray();
		requiredNames.Push(name);
		schema.Set("required", requiredNames);
	}
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
Json& Property(Json& schema, const std::string& name, const std::string& type, const std::string& description, bool required)
{
	Json property = Json::MakeObject();
	property.Set("type", type);
	property.Set("description", description);
	AddProperty(schema, name, std::move(property), required);
	return schema;
}

//----------------------------------------------------------------------------------------------------------------------
Json& EnumProperty(Json& schema, const std::string& name, const std::vector<std::string>& values, const std::string& description, bool required)
{
	Json permittedValues = Json::MakeArray();
	for (const std::string& value : values)
	{
		permittedValues.Push(value);
	}
	Json property = Json::MakeObject();
	property.Set("type", "string");
	property.Set("description", description);
	property.Set("enum", permittedValues);
	AddProperty(schema, name, std::move(property), required);
	return schema;
}

//----------------------------------------------------------------------------------------------------------------------
Json& IntegerProperty(Json& schema, const std::string& name, const std::string& description, bool required, long long defaultValue)
{
	Json property = Json::MakeObject();
	property.Set("type", "integer");
	property.Set("description", description);
	if (!required)
	{
		property.Set("default", defaultValue);
	}
	AddProperty(schema, name, std::move(property), required);
	return schema;
}

} // namespace Schema

//----------------------------------------------------------------------------------------------------------------------
// Argument reading helpers
//----------------------------------------------------------------------------------------------------------------------
namespace Args {

namespace {

//----------------------------------------------------------------------------------------------------------------------
// Parses an unsigned integer from a string, accepting an 0x or 0X prefix for hexadecimal.
// A bare string is decimal: guessing at the base from the digits alone would make "10"
// mean sixteen in some contexts and ten in others.
bool ParseUIntText(const std::string& text, unsigned int& value)
{
	if (text.empty())
	{
		return false;
	}

	int base = 10;
	size_t digitStart = 0;
	if ((text.size() > 2) && (text[0] == '0') && ((text[1] == 'x') || (text[1] == 'X')))
	{
		base = 16;
		digitStart = 2;
	}

	errno = 0;
	char* parseEnd = 0;
	unsigned long long parsedValue = std::strtoull(text.c_str() + digitStart, &parseEnd, base);
	if ((errno == ERANGE) || (parseEnd == (text.c_str() + digitStart)) || (*parseEnd != '\0'))
	{
		return false;
	}
	if (parsedValue > 0xFFFFFFFFull)
	{
		return false;
	}
	value = (unsigned int)parsedValue;
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
bool ReadUInt(const Json& value, unsigned int& result, std::string& reason)
{
	if (value.IsNumber())
	{
		long long integerValue = value.AsInteger();
		if (integerValue < 0)
		{
			reason = "must not be negative";
			return false;
		}
		if (integerValue > 0xFFFFFFFFll)
		{
			reason = "must fit in 32 bits";
			return false;
		}
		result = (unsigned int)integerValue;
		return true;
	}
	if (value.IsString())
	{
		if (!ParseUIntText(value.AsString(), result))
		{
			reason = "must be a number, or a string such as \"4096\" or \"0x1000\"";
			return false;
		}
		return true;
	}
	reason = "must be a number, or a string such as \"4096\" or \"0x1000\"";
	return false;
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
bool RequireString(const Json& arguments, const std::string& name, std::string& value, std::string& errorMessage)
{
	const Json& argument = arguments[name];
	if (!argument.IsString() || argument.AsString().empty())
	{
		errorMessage = "argument \"" + name + "\" is required and must be a non-empty string";
		return false;
	}
	value = argument.AsString();
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
std::string OptionalString(const Json& arguments, const std::string& name, const std::string& defaultValue)
{
	const Json& argument = arguments[name];
	return argument.IsString()? argument.AsString(): defaultValue;
}

//----------------------------------------------------------------------------------------------------------------------
bool RequireUInt(const Json& arguments, const std::string& name, unsigned int& value, std::string& errorMessage)
{
	const Json& argument = arguments[name];
	if (argument.IsNull())
	{
		errorMessage = "argument \"" + name + "\" is required";
		return false;
	}
	std::string reason;
	if (!ReadUInt(argument, value, reason))
	{
		errorMessage = "argument \"" + name + "\" " + reason;
		return false;
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
bool OptionalUInt(const Json& arguments, const std::string& name, unsigned int defaultValue, unsigned int& value, std::string& errorMessage)
{
	const Json& argument = arguments[name];
	if (argument.IsNull())
	{
		value = defaultValue;
		return true;
	}
	std::string reason;
	if (!ReadUInt(argument, value, reason))
	{
		errorMessage = "argument \"" + name + "\" " + reason;
		return false;
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
bool OptionalBool(const Json& arguments, const std::string& name, bool defaultValue)
{
	const Json& argument = arguments[name];
	return argument.IsBool()? argument.AsBool(): defaultValue;
}

//----------------------------------------------------------------------------------------------------------------------
bool OptionalDouble(const Json& arguments, const std::string& name, double defaultValue, double& value, std::string& errorMessage)
{
	const Json& argument = arguments[name];
	if (argument.IsNull())
	{
		value = defaultValue;
		return true;
	}
	if (!argument.IsNumber())
	{
		errorMessage = "argument \"" + name + "\" must be a number";
		return false;
	}
	value = argument.AsReal();
	return true;
}

} // namespace Args

} // namespace ExodusMcp
