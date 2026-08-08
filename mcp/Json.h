#ifndef __MCP_JSON_H__
#define __MCP_JSON_H__
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace ExodusMcp {

// A minimal JSON value, parser and serializer.
//
// Hand rolled rather than vendored, because the requirements are narrow enough that the
// whole thing fits in a few hundred lines and can be unit tested directly, and because
// the daemon has exactly one JSON consumer and one producer.
//
// Two deliberate choices:
//
// -Integers and reals are separate. Addresses, cycle counts and sizes have to survive a
//  round trip exactly, and a double cannot hold a 64 bit cycle counter. An integer is
//  stored and printed as int64_t; only a value that was written as a real, or parsed with
//  a fractional part or exponent, becomes a double.
//
// -Object members keep insertion order. A JSON object is unordered by specification, but
//  the output of this daemon is read by people as often as by programs, and a stable,
//  meaningful field order costs nothing here. Lookup is linear, which is fine for the
//  object sizes involved.
//
// All strings held by this class are UTF-8. Conversion from the SDK's wide strings happens
// at the call site, through TextCodec, never implicitly.
class Json
{
public:
	// Enumerations
	enum class Type
	{
		Null,
		Bool,
		Integer,
		Real,
		String,
		Array,
		Object
	};

	// Typedefs
	typedef std::vector<Json> Array;
	typedef std::vector<std::pair<std::string, Json>> Object;

public:
	// Constructors
	Json();
	Json(std::nullptr_t);
	Json(bool value);
	Json(int value);
	Json(unsigned int value);
	// long and unsigned long are spelled out separately from long long so that a size_t,
	// which is unsigned long here, converts without ambiguity. Sizes and counts are passed
	// to Set constantly, and requiring a cast at every call site would be noise.
	Json(long value);
	Json(unsigned long value);
	Json(long long value);
	Json(unsigned long long value);
	Json(double value);
	Json(const char* value);
	Json(std::string value);

	// Factory functions
	static Json MakeArray();
	static Json MakeObject();

	// Type functions
	Type GetType() const;
	bool IsNull() const;
	bool IsBool() const;
	bool IsNumber() const;
	bool IsString() const;
	bool IsArray() const;
	bool IsObject() const;

	// Scalar accessors. Each returns the supplied default when the value is absent or of
	// the wrong type, so that a caller reading an untrusted request never has to check the
	// type separately.
	bool AsBool(bool defaultValue = false) const;
	long long AsInteger(long long defaultValue = 0) const;
	double AsReal(double defaultValue = 0.0) const;
	const std::string& AsString() const;
	std::string AsString(const std::string& defaultValue) const;

	// Array functions
	size_t Size() const;
	const Json& operator[](size_t index) const;
	void Push(Json value);

	// Object functions
	bool Has(const std::string& key) const;
	const Json& operator[](const std::string& key) const;
	// Sets a member, replacing any existing member with the same key in place so that the
	// original field order is preserved.
	void Set(const std::string& key, Json value);
	const Object& Members() const;

	// Serialization functions
	// Writes compact JSON with no insignificant whitespace.
	std::string Serialize() const;
	// Writes indented JSON. Used for the file form of the disassembly export, where a
	// human is a plausible reader.
	std::string SerializePretty(unsigned int indent = 0) const;

	// Parsing functions
	// Parses a complete JSON document. On failure returns false and fills errorMessage;
	// the output value is left null. Trailing whitespace is permitted, trailing content is
	// not.
	static bool Parse(const std::string& text, Json& result, std::string& errorMessage);

private:
	// Serialization helpers
	static void SerializeString(const std::string& value, std::string& output);
	void SerializeInternal(std::string& output, bool pretty, unsigned int depth) const;

private:
	Type _type;
	bool _boolValue;
	long long _integerValue;
	double _realValue;
	std::string _stringValue;
	Array _arrayValue;
	Object _objectValue;
};

} // namespace ExodusMcp

#endif
