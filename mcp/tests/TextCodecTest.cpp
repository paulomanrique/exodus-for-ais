// Unit tests for the deliberate wide-string/UTF-8 conversion in mcp/TextCodec.cpp.
//
// Every string the daemon reports comes out of the SDK as a std::wstring and every string
// a client sends goes back in as one, so this pair of functions sits on the boundary of
// literally every tool. The cases that matter are the ones DataConversion's UTF16ToUTF8
// gets right only by accident on Linux: supplementary code points, lone surrogates, and
// malformed byte sequences.
#include "TextCodec.h"
#include <iostream>
#include <string>

using ExodusMcp::FromUtf8;
using ExodusMcp::ToUtf8;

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
std::string Describe(const std::string& text)
{
	static const char* hexDigits = "0123456789ABCDEF";
	std::string output;
	for (char rawChar : text)
	{
		unsigned char nextChar = (unsigned char)rawChar;
		output += hexDigits[(nextChar >> 4) & 0x0F];
		output += hexDigits[nextChar & 0x0F];
		output += ' ';
	}
	return output;
}

//----------------------------------------------------------------------------------------------------------------------
void CheckUtf8(const std::wstring& input, const std::string& expected, const std::string& description)
{
	++TestsRun;
	std::string actual = ToUtf8(input);
	if (actual != expected)
	{
		++TestsFailed;
		std::cout << "  FAIL  " << description << "\n          expected: " << Describe(expected) << "\n          actual:   " << Describe(actual) << '\n';
	}
}

//----------------------------------------------------------------------------------------------------------------------
void TestEncoding()
{
	CheckUtf8(L"", "", "an empty string encodes to nothing");
	CheckUtf8(L"M68000", "M68000", "ASCII encodes unchanged");
	CheckUtf8(L"Main 68000", "Main 68000", "a device instance name with a space encodes unchanged");

	// One representative from each UTF-8 length class.
	CheckUtf8(std::wstring(1, (wchar_t)0x7F), "\x7F", "U+007F encodes as one byte");
	CheckUtf8(std::wstring(1, (wchar_t)0x80), "\xC2\x80", "U+0080 encodes as two bytes");
	CheckUtf8(std::wstring(1, (wchar_t)0xE9), "\xC3\xA9", "U+00E9 encodes as two bytes");
	CheckUtf8(std::wstring(1, (wchar_t)0x7FF), "\xDF\xBF", "U+07FF encodes as two bytes");
	CheckUtf8(std::wstring(1, (wchar_t)0x800), "\xE0\xA0\x80", "U+0800 encodes as three bytes");
	CheckUtf8(std::wstring(1, (wchar_t)0xFFFD), "\xEF\xBF\xBD", "U+FFFD encodes as three bytes");

	// This is the case DataConversion's 16 bit oriented routine cannot reach on Linux. A
	// supplementary code point sits in a single 32 bit wchar_t and must become four bytes.
	if (sizeof(wchar_t) >= 4)
	{
		CheckUtf8(std::wstring(1, (wchar_t)0x1F600), "\xF0\x9F\x98\x80", "a supplementary code point encodes as four bytes");
		CheckUtf8(std::wstring(1, (wchar_t)0x10FFFF), "\xF4\x8F\xBF\xBF", "the highest code point encodes as four bytes");

		// A value that is not a legal code point must be replaced, never emitted. Both of
		// these are reachable from a wchar_t and neither is valid Unicode.
		CheckUtf8(std::wstring(1, (wchar_t)0xD800), "\xEF\xBF\xBD", "a lone high surrogate is replaced");
		CheckUtf8(std::wstring(1, (wchar_t)0xDFFF), "\xEF\xBF\xBD", "a lone low surrogate is replaced");
		CheckUtf8(std::wstring(1, (wchar_t)0x110000), "\xEF\xBF\xBD", "a code point past the Unicode range is replaced");
	}

	// Replacement must not eat the characters around it.
	if (sizeof(wchar_t) >= 4)
	{
		std::wstring mixed;
		mixed += L'A';
		mixed += (wchar_t)0xD800;
		mixed += L'B';
		CheckUtf8(mixed, "A\xEF\xBF\xBD" "B", "text on both sides of a replaced character survives");
	}
}

//----------------------------------------------------------------------------------------------------------------------
void TestDecoding()
{
	Check(FromUtf8("").empty(), "an empty string decodes to nothing");
	Check(FromUtf8("M68000") == L"M68000", "ASCII decodes unchanged");
	Check(FromUtf8("\xC3\xA9") == std::wstring(1, (wchar_t)0xE9), "a two byte sequence decodes");
	Check(FromUtf8("\xEF\xBF\xBD") == std::wstring(1, (wchar_t)0xFFFD), "a three byte sequence decodes");

	if (sizeof(wchar_t) >= 4)
	{
		Check(FromUtf8("\xF0\x9F\x98\x80") == std::wstring(1, (wchar_t)0x1F600), "a four byte sequence decodes to one wide character");
	}

	// Malformed input arrives from clients. Each of these has to become a replacement
	// character rather than a fault, a dropped character, or a swallowed remainder.
	const std::wstring replacement(1, (wchar_t)0xFFFD);
	Check(FromUtf8("\x80") == replacement, "a stray continuation byte is replaced");
	Check(FromUtf8("\xFE") == replacement, "an invalid lead byte is replaced");
	Check(FromUtf8("\xC3") == replacement, "a truncated two byte sequence is replaced");
	Check(FromUtf8("\xE2\x82") == replacement, "a truncated three byte sequence is replaced");
	Check(FromUtf8("\xC3\x28") == (replacement + L"("), "a bad continuation byte is replaced and the next character survives");

	// Overlong forms encode a small code point in more bytes than needed. They are a
	// standard filter-evasion trick and are rejected rather than decoded.
	Check(FromUtf8("\xC0\x80") == replacement, "an overlong encoding of NUL is replaced");
	Check(FromUtf8("\xC1\xBF") == replacement, "an overlong encoding of U+007F is replaced");
	Check(FromUtf8("\xE0\x80\x80") == replacement, "an overlong three byte encoding is replaced");

	// A surrogate encoded in UTF-8 (CESU-8) is not valid UTF-8 and must not become a
	// surrogate in the wide string.
	Check(FromUtf8("\xED\xA0\x80") == replacement, "an encoded surrogate is replaced");
	// Past U+10FFFF.
	Check(FromUtf8("\xF4\x90\x80\x80") == replacement, "a sequence past the Unicode range is replaced");

	// A truncated sequence must not swallow what follows it.
	Check(FromUtf8("\xC3" "A") == (replacement + L"A"), "a character after a truncated sequence survives");
	Check(FromUtf8("A\x80" "B") == (L"A" + replacement + L"B"), "text on both sides of a bad byte survives");
}

//----------------------------------------------------------------------------------------------------------------------
void TestRoundTrip()
{
	// Anything well formed has to survive a full round trip in both directions. These are
	// the shapes that actually appear: device names, disassembly text, and comments.
	const wchar_t* wideSamples[] = {
		L"",
		L"Main 68000",
		L"MOVE.L  (A0)+,D0",
		L"; vector table entry 4 -- bus error",
		L"Z80\tSN76489\nYM2612",
		L"café naïve",
	};
	for (const wchar_t* sample : wideSamples)
	{
		++TestsRun;
		std::wstring original(sample);
		std::wstring result = FromUtf8(ToUtf8(original));
		if (result != original)
		{
			++TestsFailed;
			std::cout << "  FAIL  wide round trip changed the value\n";
		}
	}

	if (sizeof(wchar_t) >= 4)
	{
		++TestsRun;
		std::wstring original;
		original += L'A';
		original += (wchar_t)0x1F600;
		original += (wchar_t)0x10FFFF;
		original += L'B';
		if (FromUtf8(ToUtf8(original)) != original)
		{
			++TestsFailed;
			std::cout << "  FAIL  supplementary code points did not survive a wide round trip\n";
		}
	}

	const char* utf8Samples[] = {
		"",
		"Main 68000",
		"\xC3\xA9\xC3\xA8\xC3\xAA",
		"\xE2\x82\xAC",
		"\xF0\x9F\x98\x80",
	};
	for (const char* sample : utf8Samples)
	{
		++TestsRun;
		std::string original(sample);
		std::string result = ToUtf8(FromUtf8(original));
		if (result != original)
		{
			++TestsFailed;
			std::cout << "  FAIL  UTF-8 round trip changed the value\n          expected: " << Describe(original) << "\n          actual:   " << Describe(result) << '\n';
		}
	}

	// Decoding then re-encoding malformed input must produce well formed UTF-8, and must
	// then be stable. This is the property that keeps a bad request from ever producing a
	// response a client cannot parse.
	++TestsRun;
	std::string malformed = "A\x80\xC3" "B\xED\xA0\x80";
	std::string normalized = ToUtf8(FromUtf8(malformed));
	if (ToUtf8(FromUtf8(normalized)) != normalized)
	{
		++TestsFailed;
		std::cout << "  FAIL  normalizing malformed input is not idempotent\n";
	}
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
int main()
{
	std::cout << "mcp/TextCodec  (sizeof(wchar_t) == " << sizeof(wchar_t) << ")\n";
	TestEncoding();
	TestDecoding();
	TestRoundTrip();

	std::cout << "  " << (TestsRun - TestsFailed) << '/' << TestsRun << " checks passed\n";
	if (TestsFailed > 0)
	{
		std::cout << "  " << TestsFailed << " check(s) FAILED\n";
		return 1;
	}
	return 0;
}
