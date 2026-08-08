#ifndef __MCP_TEXTCODEC_H__
#define __MCP_TEXTCODEC_H__
#include <string>

namespace ExodusMcp {

// Conversion between the SDK's wide strings and the UTF-8 the JSON layer speaks.
//
// This exists rather than reusing DataConversion's UTF16ToUTF8 because that function is
// named for, and written against, a 16 bit wchar_t. On Linux wchar_t is 32 bits, so every
// wide character it sees is already a whole code point and its surrogate handling never
// fires: it produces correct output here by accident, and would produce silently wrong
// output for any character outside the BMP if that accident ever stopped holding.
//
// These functions branch on sizeof(wchar_t) at compile time instead, so the same source is
// correct for a 32 bit wchar_t and for a 16 bit one. Malformed input is replaced with
// U+FFFD rather than dropped or passed through, so that no response can carry invalid
// UTF-8 out to a client and no request can smuggle a lone surrogate into the emulator.
//
// Every crossing of the JSON boundary goes through one of these two functions. There is no
// implicit conversion anywhere in the daemon.
std::string ToUtf8(const std::wstring& text);
std::wstring FromUtf8(const std::string& text);

} // namespace ExodusMcp

#endif
