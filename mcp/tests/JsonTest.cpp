// Unit tests for the hand rolled JSON value, parser and serializer in mcp/Json.cpp.
//
// The daemon speaks JSON-RPC on stdio, so a defect here is a defect in every tool. These
// tests cover the cases that actually bite: exact integer round trips for addresses and
// cycle counts, escape handling in both directions, insertion ordered objects, and
// rejection of malformed documents rather than silent acceptance.
//
// This has no dependency on the emulation core, and is built and run by
// mcp/tests/build_and_run.sh before anything else.
#include "Json.h"
#include <cstdio>
#include <iostream>
#include <string>

using ExodusMcp::Json;

namespace {

unsigned int TestsRun = 0;
unsigned int TestsFailed = 0;

//----------------------------------------------------------------------------------------------------------------------
void Check(bool condition, const std::string& description)
{
	++TestsRun;
	if (!condition)
	{
		++TestsFailed;
		std::cout << "  FAIL  " << description << '\n';
	}
}

//----------------------------------------------------------------------------------------------------------------------
void CheckEqual(const std::string& actual, const std::string& expected, const std::string& description)
{
	++TestsRun;
	if (actual != expected)
	{
		++TestsFailed;
		std::cout << "  FAIL  " << description << "\n          expected: " << expected << "\n          actual:   " << actual << '\n';
	}
}

//----------------------------------------------------------------------------------------------------------------------
Json MustParse(const std::string& text)
{
	Json value;
	std::string errorMessage;
	if (!Json::Parse(text, value, errorMessage))
	{
		++TestsRun;
		++TestsFailed;
		std::cout << "  FAIL  expected to parse: " << text << " (" << errorMessage << ")\n";
		return Json();
	}
	return value;
}

//----------------------------------------------------------------------------------------------------------------------
void CheckParseFails(const std::string& text, const std::string& description)
{
	++TestsRun;
	Json value;
	std::string errorMessage;
	if (Json::Parse(text, value, errorMessage))
	{
		++TestsFailed;
		std::cout << "  FAIL  " << description << " (accepted \"" << text << "\")\n";
	}
}

//----------------------------------------------------------------------------------------------------------------------
void TestScalars()
{
	CheckEqual(Json().Serialize(), "null", "null serializes");
	CheckEqual(Json(true).Serialize(), "true", "true serializes");
	CheckEqual(Json(false).Serialize(), "false", "false serializes");
	CheckEqual(Json(0).Serialize(), "0", "zero serializes");
	CheckEqual(Json(-1).Serialize(), "-1", "negative integer serializes");

	// Addresses are the whole point of this daemon's output. A 32 bit address, and a 64
	// bit cycle counter beyond the exact range of a double, both have to survive intact.
	CheckEqual(Json((unsigned int)0xFFFFFFFFu).Serialize(), "4294967295", "a full 32 bit address survives");
	CheckEqual(Json((long long)9007199254740993LL).Serialize(), "9007199254740993", "an integer past 2^53 survives");

	Json parsedCycle = MustParse("9007199254740993");
	Check(parsedCycle.AsInteger() == 9007199254740993LL, "a large integer round trips through the parser");
	Check(parsedCycle.GetType() == Json::Type::Integer, "an integer literal parses as an integer, not a real");

	Json parsedReal = MustParse("1.5");
	Check(parsedReal.GetType() == Json::Type::Real, "a fractional literal parses as a real");
	Check(parsedReal.AsReal() == 1.5, "a real round trips");
	Check(MustParse("1e3").GetType() == Json::Type::Real, "an exponent forces a real");

	// Accessors on a mismatched type return the supplied default rather than throwing, so
	// that reading an untrusted request never needs a separate type check.
	Json stringValue("text");
	Check(stringValue.AsInteger(7) == 7, "AsInteger on a string returns the default");
	Check(stringValue.AsBool(true), "AsBool on a string returns the default");
	Check(Json(42).AsString("fallback") == "fallback", "AsString on an integer returns the default");
}

//----------------------------------------------------------------------------------------------------------------------
void TestStrings()
{
	CheckEqual(Json("plain").Serialize(), "\"plain\"", "a plain string serializes");
	CheckEqual(Json("a\"b").Serialize(), "\"a\\\"b\"", "a quote is escaped");
	CheckEqual(Json("a\\b").Serialize(), "\"a\\\\b\"", "a backslash is escaped");
	CheckEqual(Json("a\nb").Serialize(), "\"a\\nb\"", "a newline is escaped");
	CheckEqual(Json("a\tb").Serialize(), "\"a\\tb\"", "a tab is escaped");
	CheckEqual(Json(std::string("a\x01""b")).Serialize(), "\"a\\u0001b\"", "an other control character is escaped as \\u");

	// A disassembly comment can contain any of these, and it goes straight into a response.
	Check(MustParse("\"a\\\"b\\\\c\\nd\"").AsString() == "a\"b\\c\nd", "escapes decode");
	Check(MustParse("\"\\u0041\"").AsString() == "A", "a BMP \\u escape decodes");
	Check(MustParse("\"\\u00E9\"").AsString() == "\xC3\xA9", "a two byte code point encodes as UTF-8");
	Check(MustParse("\"\\uD83D\\uDE00\"").AsString() == "\xF0\x9F\x98\x80", "a surrogate pair recombines into one code point");
	// A lone surrogate is replaced rather than emitted, which would produce invalid UTF-8
	// in a later response.
	Check(MustParse("\"\\uD83D\"").AsString() == "\xEF\xBF\xBD", "a lone surrogate becomes U+FFFD");

	// Raw UTF-8 passes through untouched in both directions.
	std::string utf8Text = "caf\xC3\xA9";
	CheckEqual(MustParse(Json(utf8Text).Serialize()).AsString(), utf8Text, "raw UTF-8 round trips");
}

//----------------------------------------------------------------------------------------------------------------------
void TestContainers()
{
	Json array = Json::MakeArray();
	CheckEqual(array.Serialize(), "[]", "an empty array serializes");
	array.Push(1);
	array.Push("two");
	array.Push(Json());
	CheckEqual(array.Serialize(), "[1,\"two\",null]", "a mixed array serializes");
	Check(array.Size() == 3, "array size is reported");
	Check(array[1].AsString() == "two", "array elements are addressable");
	Check(array[99].IsNull(), "an out of range index yields null rather than faulting");

	Json object = Json::MakeObject();
	CheckEqual(object.Serialize(), "{}", "an empty object serializes");

	// Field order is insertion order, and replacing a member keeps its original position.
	// The disassembly export relies on this to keep its output stable and readable.
	object.Set("zebra", 1);
	object.Set("apple", 2);
	object.Set("zebra", 3);
	CheckEqual(object.Serialize(), "{\"zebra\":3,\"apple\":2}", "object members keep insertion order across replacement");
	Check(object.Has("apple"), "Has finds a present member");
	Check(!object.Has("missing"), "Has rejects an absent member");
	Check(object["missing"].IsNull(), "an absent member reads as null rather than faulting");
	Check(object.Members().size() == 2, "member count is reported");

	Json nested = MustParse("{\"a\":{\"b\":[1,{\"c\":true}]}}");
	Check(nested["a"]["b"][1]["c"].AsBool(), "nested lookup reaches a leaf");
	Check(nested["a"]["nope"]["deeper"].IsNull(), "chained lookup through an absent member stays null");
}

//----------------------------------------------------------------------------------------------------------------------
void TestRoundTrip()
{
	// A response shaped like the ones the daemon actually produces.
	const std::string document =
		"{\"jsonrpc\":\"2.0\",\"id\":7,\"result\":{\"regions\":[{\"kind\":\"code\",\"start\":512,"
		"\"end\":516,\"confidence\":\"observed\",\"comment\":\"entry\\tpoint\"}],\"truncated\":false,"
		"\"elapsed\":0.25}}";
	Json parsed = MustParse(document);
	CheckEqual(parsed.Serialize(), document, "a representative response round trips byte for byte");

	// Pretty printing has to produce the same value back.
	Json reparsed = MustParse(parsed.SerializePretty());
	CheckEqual(reparsed.Serialize(), document, "pretty printed output re-parses to the same value");

	Check(parsed["result"]["regions"][0]["start"].AsInteger() == 512, "an address survives the round trip exactly");

	// Whitespace between tokens is insignificant.
	CheckEqual(MustParse(" {\n\t\"a\" : [ 1 , 2 ]\r\n} ").Serialize(), "{\"a\":[1,2]}", "insignificant whitespace is skipped");
}

//----------------------------------------------------------------------------------------------------------------------
void TestMalformedInput()
{
	// Every one of these can arrive on stdin from a client. Each has to be rejected with an
	// error rather than parsed into something plausible.
	CheckParseFails("", "an empty document is rejected");
	CheckParseFails("   ", "whitespace only is rejected");
	CheckParseFails("{", "an unterminated object is rejected");
	CheckParseFails("[", "an unterminated array is rejected");
	CheckParseFails("[1,]", "a trailing comma in an array is rejected");
	CheckParseFails("{\"a\":1,}", "a trailing comma in an object is rejected");
	CheckParseFails("{\"a\" 1}", "a missing colon is rejected");
	CheckParseFails("{a:1}", "an unquoted key is rejected");
	CheckParseFails("\"unterminated", "an unterminated string is rejected");
	CheckParseFails("\"a\nb\"", "a raw newline inside a string is rejected");
	CheckParseFails("\"\\q\"", "an unrecognized escape is rejected");
	CheckParseFails("\"\\u00\"", "a truncated unicode escape is rejected");
	CheckParseFails("01", "a leading zero followed by a digit is rejected");
	CheckParseFails("1.", "a decimal point with no digits is rejected");
	CheckParseFails("1e", "an exponent with no digits is rejected");
	CheckParseFails("+1", "a leading plus is rejected");
	CheckParseFails("tru", "a truncated literal is rejected");
	CheckParseFails("{} {}", "trailing content after the document is rejected");
	CheckParseFails("nul", "a truncated null is rejected");

	// A document nested past the depth bound is rejected rather than exhausting the stack.
	std::string deeplyNested(4096, '[');
	CheckParseFails(deeplyNested, "an excessively nested document is rejected");

	// A failed parse leaves the output value null rather than partially populated.
	Json value(42);
	std::string errorMessage;
	Check(!Json::Parse("{bad}", value, errorMessage), "a malformed document reports failure");
	Check(value.IsNull(), "a failed parse clears the output value");
	Check(!errorMessage.empty(), "a failed parse reports a message");
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
int main()
{
	std::cout << "mcp/Json\n";
	TestScalars();
	TestStrings();
	TestContainers();
	TestRoundTrip();
	TestMalformedInput();

	std::cout << "  " << (TestsRun - TestsFailed) << '/' << TestsRun << " checks passed\n";
	if (TestsFailed > 0)
	{
		std::cout << "  " << TestsFailed << " check(s) FAILED\n";
		return 1;
	}
	return 0;
}
