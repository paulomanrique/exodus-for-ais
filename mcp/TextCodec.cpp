#include "TextCodec.h"

namespace ExodusMcp {

namespace {

const unsigned int ReplacementCharacter = 0xFFFD;

//----------------------------------------------------------------------------------------------------------------------
bool IsSurrogate(unsigned int codePoint)
{
	return (codePoint >= 0xD800) && (codePoint <= 0xDFFF);
}

//----------------------------------------------------------------------------------------------------------------------
bool IsValidCodePoint(unsigned int codePoint)
{
	return (codePoint <= 0x10FFFF) && !IsSurrogate(codePoint);
}

//----------------------------------------------------------------------------------------------------------------------
void AppendUtf8(unsigned int codePoint, std::string& output)
{
	if (!IsValidCodePoint(codePoint))
	{
		codePoint = ReplacementCharacter;
	}
	if (codePoint < 0x80)
	{
		output += (char)codePoint;
	}
	else if (codePoint < 0x800)
	{
		output += (char)(0xC0 | (codePoint >> 6));
		output += (char)(0x80 | (codePoint & 0x3F));
	}
	else if (codePoint < 0x10000)
	{
		output += (char)(0xE0 | (codePoint >> 12));
		output += (char)(0x80 | ((codePoint >> 6) & 0x3F));
		output += (char)(0x80 | (codePoint & 0x3F));
	}
	else
	{
		output += (char)(0xF0 | (codePoint >> 18));
		output += (char)(0x80 | ((codePoint >> 12) & 0x3F));
		output += (char)(0x80 | ((codePoint >> 6) & 0x3F));
		output += (char)(0x80 | (codePoint & 0x3F));
	}
}

//----------------------------------------------------------------------------------------------------------------------
void AppendWide(unsigned int codePoint, std::wstring& output)
{
	if (!IsValidCodePoint(codePoint))
	{
		codePoint = ReplacementCharacter;
	}
	if (sizeof(wchar_t) >= 4)
	{
		output += (wchar_t)codePoint;
		return;
	}
	// A 16 bit wchar_t cannot hold a supplementary code point, so it is written as a
	// surrogate pair. This branch is dead on Linux and is here so that the file stays
	// correct if it is ever compiled for a 16 bit wchar_t platform.
	if (codePoint < 0x10000)
	{
		output += (wchar_t)codePoint;
		return;
	}
	unsigned int adjustedCodePoint = codePoint - 0x10000;
	output += (wchar_t)(0xD800 + (adjustedCodePoint >> 10));
	output += (wchar_t)(0xDC00 + (adjustedCodePoint & 0x3FF));
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
std::string ToUtf8(const std::wstring& text)
{
	std::string output;
	output.reserve(text.size());

	size_t index = 0;
	while (index < text.size())
	{
		unsigned int codeUnit = (unsigned int)text[index++];

		// On a 16 bit wchar_t, recombine a well formed surrogate pair. On a 32 bit
		// wchar_t a surrogate value is never legal on its own, and falls through to
		// AppendUtf8, which replaces it.
		if ((sizeof(wchar_t) < 4) && (codeUnit >= 0xD800) && (codeUnit <= 0xDBFF) && (index < text.size()))
		{
			unsigned int lowCodeUnit = (unsigned int)text[index];
			if ((lowCodeUnit >= 0xDC00) && (lowCodeUnit <= 0xDFFF))
			{
				++index;
				codeUnit = 0x10000 + (((codeUnit - 0xD800) << 10) | (lowCodeUnit - 0xDC00));
			}
		}

		AppendUtf8(codeUnit, output);
	}
	return output;
}

//----------------------------------------------------------------------------------------------------------------------
std::wstring FromUtf8(const std::string& text)
{
	std::wstring output;
	output.reserve(text.size());

	// The recovery policy for malformed input is one replacement character per ill-formed
	// sequence, consuming the lead byte plus however many continuation bytes actually
	// followed it. That is predictable, it never emits a run of replacements for a single
	// bad character, and because the scan stops at the first byte that is not a
	// continuation byte, it can never swallow a valid character that follows.
	size_t index = 0;
	while (index < text.size())
	{
		unsigned char leadByte = (unsigned char)text[index];

		if (leadByte < 0x80)
		{
			output += (wchar_t)leadByte;
			++index;
			continue;
		}

		unsigned int codePoint;
		unsigned int expectedContinuationCount;
		unsigned int minimumCodePoint;
		if ((leadByte & 0xE0) == 0xC0)
		{
			codePoint = leadByte & 0x1Fu;
			expectedContinuationCount = 1;
			minimumCodePoint = 0x80;
		}
		else if ((leadByte & 0xF0) == 0xE0)
		{
			codePoint = leadByte & 0x0Fu;
			expectedContinuationCount = 2;
			minimumCodePoint = 0x800;
		}
		else if ((leadByte & 0xF8) == 0xF0)
		{
			codePoint = leadByte & 0x07u;
			expectedContinuationCount = 3;
			minimumCodePoint = 0x10000;
		}
		else
		{
			// A continuation byte with no lead, or a five or six byte form that has not
			// been legal UTF-8 since 2003.
			AppendWide(ReplacementCharacter, output);
			++index;
			continue;
		}

		// Consume as many continuation bytes as are actually present, stopping early at
		// anything that is not one.
		unsigned int continuationCount = 0;
		while ((continuationCount < expectedContinuationCount) && ((index + continuationCount + 1) < text.size()))
		{
			unsigned char continuationByte = (unsigned char)text[index + continuationCount + 1];
			if ((continuationByte & 0xC0) != 0x80)
			{
				break;
			}
			codePoint = (codePoint << 6) | (continuationByte & 0x3Fu);
			++continuationCount;
		}

		// The sequence is rejected if it was truncated, if it encodes a value in more
		// bytes than necessary, or if the value is not a legal code point. Overlong forms
		// are a standard way to slip a character past a filter that only inspects the
		// shortest form, and a surrogate encoded as UTF-8 is not valid UTF-8; neither has
		// any legitimate source here.
		if ((continuationCount != expectedContinuationCount) || (codePoint < minimumCodePoint) || !IsValidCodePoint(codePoint))
		{
			AppendWide(ReplacementCharacter, output);
			index += continuationCount + 1;
			continue;
		}

		AppendWide(codePoint, output);
		index += continuationCount + 1;
	}
	return output;
}

} // namespace ExodusMcp
