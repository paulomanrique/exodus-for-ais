// Round-trip test for the HierarchicalStorage XML layer.
//
// This exists to prove that the migration of the XML layer off expat's wide character mode
// and onto the system expat in its default UTF8 mode is lossless. The failure mode being
// guarded against is silent: nothing here would fail to compile if the encoding handling were
// wrong, it would simply produce mangled names, truncated attribute values and corrupted
// paths at runtime. So the test builds a tree containing content that no ASCII-only or
// UTF16-assuming code path can survive, serializes it, parses it back, and compares.
//
// Deliberately included in the test content:
//   - Non-ASCII element and attribute names (BMP letters).
//   - Attribute values and text content containing characters outside the basic multilingual
//     plane, which occupy a surrogate pair in UTF16 and a single code unit in UTF32. These
//     are the characters that a naive "cast wchar_t to unsigned short" conversion destroys.
//   - Characters at each UTF8 encoded length: one, two, three and four bytes.
//   - XML-reserved characters inside attribute values and text, so the escaping and
//     unescaping paths are exercised alongside the encoding paths.
//   - Binary data, both inline and as a separately named buffer, so the byte-oriented paths
//     are shown to be unaffected by the text encoding change.
//
// Deliberately NOT covered, see REPORT.md for the reasoning:
//   - Characters outside the basic multilingual plane in element or attribute NAMES.
//   - Round-tripping of tab, newline and carriage return inside text content.
//   - Reading of pre-existing files from disk.

#include "HierarchicalStorage/HierarchicalStorageTree.h"
#include "Stream/Buffer.h"
#include <iostream>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>
#include <list>

namespace {

int g_failureCount = 0;
int g_checkCount = 0;

//----------------------------------------------------------------------------------------------------------------------
// Diagnostics
//----------------------------------------------------------------------------------------------------------------------
// Renders a wide string as a list of code point values. Printing the string itself would tell
// us nothing useful if the terminal encoding is wrong, and the whole point of this test is to
// be precise about individual code points.
std::string DescribeString(const std::wstring& value)
{
	std::ostringstream stream;
	stream << "\"";
	for (size_t i = 0; i < value.size(); ++i)
	{
		unsigned int character = (unsigned int)value[i];
		if ((character >= 0x20) && (character < 0x7F))
		{
			stream << (char)character;
		}
		else
		{
			stream << "<U+" << std::hex << std::uppercase << character << std::dec << ">";
		}
	}
	stream << "\" [";
	for (size_t i = 0; i < value.size(); ++i)
	{
		if (i != 0)
		{
			stream << " ";
		}
		stream << std::hex << std::uppercase << (unsigned int)value[i] << std::dec;
	}
	stream << "]";
	return stream.str();
}

//----------------------------------------------------------------------------------------------------------------------
// Renders the bytes surrounding a given offset, so that a mismatch between two serializations
// can be located without reaching for a hex editor.
std::string DescribeBytesAround(const std::vector<unsigned char>& data, size_t offset)
{
	const size_t contextSize = 40;
	size_t start = (offset > contextSize) ? (offset - contextSize) : 0;
	size_t end = ((offset + contextSize) < data.size()) ? (offset + contextSize) : data.size();
	std::ostringstream stream;
	for (size_t i = start; i < end; ++i)
	{
		if (i == offset)
		{
			stream << "|>";
		}
		if ((data[i] >= 0x20) && (data[i] < 0x7F))
		{
			stream << (char)data[i];
		}
		else
		{
			stream << "<" << std::hex << std::uppercase << (unsigned int)data[i] << std::dec << ">";
		}
	}
	return stream.str();
}

//----------------------------------------------------------------------------------------------------------------------
void Check(bool condition, const std::string& description)
{
	++g_checkCount;
	if (!condition)
	{
		++g_failureCount;
		std::cout << "FAIL: " << description << std::endl;
	}
}

//----------------------------------------------------------------------------------------------------------------------
void CheckStringsEqual(const std::wstring& actual, const std::wstring& expected, const std::string& description)
{
	++g_checkCount;
	if (actual != expected)
	{
		++g_failureCount;
		std::cout << "FAIL: " << description << std::endl;
		std::cout << "        expected " << DescribeString(expected) << std::endl;
		std::cout << "        actual   " << DescribeString(actual) << std::endl;
	}
}

//----------------------------------------------------------------------------------------------------------------------
// Test content
//----------------------------------------------------------------------------------------------------------------------
// Characters outside the basic multilingual plane. These are written using explicit code
// point values rather than string literals so that the test does not depend on how the
// compiler encodes wide string literals in the source file.
//   U+1F600 GRINNING FACE
//   U+10348 GOTHIC LETTER HWAIR
//   U+2A6B2 CJK UNIFIED IDEOGRAPH-2A6B2
//   U+10FFFF the last valid code point
const wchar_t AstralGrinningFace = (wchar_t)0x1F600;
const wchar_t AstralHwair = (wchar_t)0x10348;
const wchar_t AstralIdeograph = (wchar_t)0x2A6B2;
const wchar_t AstralLastCodePoint = (wchar_t)0x10FFFF;

//----------------------------------------------------------------------------------------------------------------------
// A string exercising every UTF8 encoded length, both surrogate-requiring and not.
std::wstring MakeMixedString()
{
	std::wstring value;
	value += L"ascii ";           // 1 byte each
	value += (wchar_t)0x00E9;     // e acute, 2 bytes
	value += (wchar_t)0x03A9;     // greek capital omega, 2 bytes
	value += (wchar_t)0x20AC;     // euro sign, 3 bytes
	value += (wchar_t)0x65E5;     // CJK, 3 bytes
	value += (wchar_t)0xFFFD;     // replacement character, 3 bytes, top of the BMP range
	value += AstralGrinningFace;  // 4 bytes, surrogate pair in UTF16
	value += AstralHwair;         // 4 bytes
	value += AstralIdeograph;     // 4 bytes
	value += AstralLastCodePoint; // 4 bytes, the very last valid code point
	value += L" tail";
	return value;
}

//----------------------------------------------------------------------------------------------------------------------
// A file-path-shaped string, since mangled ROM paths are the concrete symptom this whole
// change is meant to prevent.
std::wstring MakePathString()
{
	std::wstring value = L"/home/";
	value += (wchar_t)0x00FC; // u umlaut
	value += L"ser/ROMs/";
	value += (wchar_t)0x30BD; // katakana SO
	value += (wchar_t)0x30CB; // katakana NI
	value += (wchar_t)0x30C3; // katakana small TU
	value += (wchar_t)0x30AF; // katakana KU
	value += L"/game ";
	value += AstralGrinningFace;
	value += L".bin";
	return value;
}

//----------------------------------------------------------------------------------------------------------------------
// Every XML-reserved character the save path substitutes, mixed in with non-ASCII content so
// that escaping and encoding are exercised together rather than in isolation.
std::wstring MakeReservedCharacterString()
{
	std::wstring value = L"a<b>c&d\"e'f%g";
	value += AstralHwair;
	value += L"<&>";
	value += (wchar_t)0x00E9;
	return value;
}

//----------------------------------------------------------------------------------------------------------------------
// Non-ASCII element and attribute names. These stay within the basic multilingual plane on
// purpose, see REPORT.md.
std::wstring MakeNonAsciiElementName()
{
	std::wstring value = L"M";
	value += (wchar_t)0x00F3; // o acute
	value += L"dulo";
	value += (wchar_t)0x65E5; // CJK
	value += (wchar_t)0x672C;
	return value;
}

//----------------------------------------------------------------------------------------------------------------------
std::wstring MakeNonAsciiAttributeName()
{
	std::wstring value = L"nombre";
	value += (wchar_t)0x03B1; // greek small alpha
	value += (wchar_t)0x0439; // cyrillic short i
	return value;
}

//----------------------------------------------------------------------------------------------------------------------
// Tree construction and verification
//----------------------------------------------------------------------------------------------------------------------
void BuildTree(HierarchicalStorageTree& tree)
{
	IHierarchicalStorageNode& rootNode = tree.GetRootNode();
	rootNode.SetName(L"Module");
	rootNode.CreateAttribute(L"asciiAttribute", L"plain");
	rootNode.CreateAttribute(MakeNonAsciiAttributeName(), MakeMixedString());
	rootNode.CreateAttribute(L"path", MakePathString());
	rootNode.CreateAttribute(L"reserved", MakeReservedCharacterString());

	// A child with a non-ASCII element name, non-ASCII attributes and non-ASCII text content
	IHierarchicalStorageNode& namedChild = rootNode.CreateChild(MakeNonAsciiElementName());
	namedChild.CreateAttribute(MakeNonAsciiAttributeName(), MakePathString());
	namedChild.SetData(MakeMixedString());

	// A child whose text content is nothing but characters outside the basic multilingual
	// plane, so that a surrogate handling error cannot hide behind neighbouring ASCII.
	IHierarchicalStorageNode& astralChild = rootNode.CreateChild(L"AstralOnly");
	std::wstring astralOnly;
	astralOnly += AstralGrinningFace;
	astralOnly += AstralHwair;
	astralOnly += AstralIdeograph;
	astralOnly += AstralLastCodePoint;
	astralChild.SetData(astralOnly);

	// A child with reserved characters in its text content
	IHierarchicalStorageNode& reservedChild = rootNode.CreateChild(L"Reserved");
	reservedChild.SetData(MakeReservedCharacterString());

	// A child with inline binary data, covering every byte value
	IHierarchicalStorageNode& inlineBinaryChild = rootNode.CreateChild(L"InlineBinary");
	std::vector<unsigned char> binaryData;
	for (unsigned int i = 0; i < 256; ++i)
	{
		binaryData.push_back((unsigned char)i);
	}
	inlineBinaryChild.InsertBinaryData(binaryData, L"InlineBinaryBuffer", true);

	// A child with separately stored binary data, whose buffer name is non-ASCII
	IHierarchicalStorageNode& separateBinaryChild = rootNode.CreateChild(L"SeparateBinary");
	std::wstring bufferName = L"buffer";
	bufferName += (wchar_t)0x00E9;
	bufferName += AstralHwair;
	std::vector<unsigned char> otherBinaryData;
	otherBinaryData.push_back(0xDE);
	otherBinaryData.push_back(0xAD);
	otherBinaryData.push_back(0xBE);
	otherBinaryData.push_back(0xEF);
	separateBinaryChild.InsertBinaryData(otherBinaryData, bufferName, false);

	// A deeply nested chain, so that the indentation whitespace the save path emits is
	// actually present in the document and has to be filtered back out on load.
	IHierarchicalStorageNode* currentNode = &rootNode.CreateChild(L"Nested");
	for (unsigned int i = 0; i < 4; ++i)
	{
		std::wstring levelName = L"Level";
		levelName += (wchar_t)(L'0' + i);
		levelName += (wchar_t)0x00E9;
		currentNode = &currentNode->CreateChild(levelName);
		currentNode->CreateAttribute(L"depth", MakeMixedString());
	}
	currentNode->SetData(MakePathString());
}

//----------------------------------------------------------------------------------------------------------------------
IHierarchicalStorageNode* FindChild(IHierarchicalStorageNode& node, const std::wstring& name)
{
	return node.GetChild(name);
}

//----------------------------------------------------------------------------------------------------------------------
std::wstring GetAttributeValue(IHierarchicalStorageNode& node, const std::wstring& name)
{
	IHierarchicalStorageAttribute* attribute = node.GetAttribute(name);
	if (attribute == 0)
	{
		return L"<<missing attribute>>";
	}
	return attribute->GetValue();
}

//----------------------------------------------------------------------------------------------------------------------
void VerifyTree(HierarchicalStorageTree& tree)
{
	IHierarchicalStorageNode& rootNode = tree.GetRootNode();
	CheckStringsEqual(rootNode.GetName(), L"Module", "Root element name");
	CheckStringsEqual(GetAttributeValue(rootNode, L"asciiAttribute"), L"plain", "Root ASCII attribute value");
	CheckStringsEqual(GetAttributeValue(rootNode, MakeNonAsciiAttributeName()), MakeMixedString(), "Root non-ASCII attribute name and mixed-width value");
	CheckStringsEqual(GetAttributeValue(rootNode, L"path"), MakePathString(), "Root path attribute value");
	CheckStringsEqual(GetAttributeValue(rootNode, L"reserved"), MakeReservedCharacterString(), "Root reserved character attribute value");

	IHierarchicalStorageNode* namedChild = FindChild(rootNode, MakeNonAsciiElementName());
	Check(namedChild != 0, "Child with a non-ASCII element name is present");
	if (namedChild != 0)
	{
		CheckStringsEqual(namedChild->GetName(), MakeNonAsciiElementName(), "Non-ASCII element name");
		CheckStringsEqual(GetAttributeValue(*namedChild, MakeNonAsciiAttributeName()), MakePathString(), "Non-ASCII attribute on non-ASCII element");
		CheckStringsEqual(namedChild->GetData(), MakeMixedString(), "Mixed-width text content");
	}

	IHierarchicalStorageNode* astralChild = FindChild(rootNode, L"AstralOnly");
	Check(astralChild != 0, "AstralOnly child is present");
	if (astralChild != 0)
	{
		std::wstring astralOnly;
		astralOnly += AstralGrinningFace;
		astralOnly += AstralHwair;
		astralOnly += AstralIdeograph;
		astralOnly += AstralLastCodePoint;
		CheckStringsEqual(astralChild->GetData(), astralOnly, "Text content consisting only of characters outside the BMP");
	}

	IHierarchicalStorageNode* reservedChild = FindChild(rootNode, L"Reserved");
	Check(reservedChild != 0, "Reserved child is present");
	if (reservedChild != 0)
	{
		CheckStringsEqual(reservedChild->GetData(), MakeReservedCharacterString(), "Reserved character text content");
	}

	IHierarchicalStorageNode* inlineBinaryChild = FindChild(rootNode, L"InlineBinary");
	Check(inlineBinaryChild != 0, "InlineBinary child is present");
	if (inlineBinaryChild != 0)
	{
		Check(inlineBinaryChild->GetBinaryDataPresent(), "Inline binary data is flagged as present");
		std::vector<unsigned char> binaryData((size_t)inlineBinaryChild->GetBinaryDataBufferStream().Size());
		inlineBinaryChild->ExtractBinaryData(binaryData);
		bool binaryDataCorrect = (binaryData.size() == 256);
		for (size_t i = 0; binaryDataCorrect && (i < binaryData.size()); ++i)
		{
			binaryDataCorrect = (binaryData[i] == (unsigned char)i);
		}
		Check(binaryDataCorrect, "Inline binary data covering every byte value round-trips");
	}

	IHierarchicalStorageNode* separateBinaryChild = FindChild(rootNode, L"SeparateBinary");
	Check(separateBinaryChild != 0, "SeparateBinary child is present");
	if (separateBinaryChild != 0)
	{
		std::wstring bufferName = L"buffer";
		bufferName += (wchar_t)0x00E9;
		bufferName += AstralHwair;
		CheckStringsEqual(separateBinaryChild->GetBinaryDataBufferName(), bufferName, "Non-ASCII separate binary buffer name");
	}

	IHierarchicalStorageNode* currentNode = FindChild(rootNode, L"Nested");
	Check(currentNode != 0, "Nested child is present");
	for (unsigned int i = 0; (currentNode != 0) && (i < 4); ++i)
	{
		std::wstring levelName = L"Level";
		levelName += (wchar_t)(L'0' + i);
		levelName += (wchar_t)0x00E9;
		currentNode = FindChild(*currentNode, levelName);
		std::ostringstream description;
		description << "Nested level " << i << " is present";
		Check(currentNode != 0, description.str());
		if (currentNode != 0)
		{
			std::ostringstream attributeDescription;
			attributeDescription << "Nested level " << i << " attribute value";
			CheckStringsEqual(GetAttributeValue(*currentNode, L"depth"), MakeMixedString(), attributeDescription.str());
		}
	}
	if (currentNode != 0)
	{
		CheckStringsEqual(currentNode->GetData(), MakePathString(), "Deeply nested text content");
	}
}

//----------------------------------------------------------------------------------------------------------------------
// Serialization helpers
//----------------------------------------------------------------------------------------------------------------------
// Mirrors what System::SaveState and ExodusInterface::SaveWorkspace do when they write an XML
// tree, so that this test exercises the real on-disk configuration rather than an invented
// one: a UTF8 stream carrying a UTF8 byte order mark.
bool SerializeTree(HierarchicalStorageTree& tree, std::vector<unsigned char>& target)
{
	Stream::Buffer buffer(Stream::IStream::TextEncoding::UTF8, 0);
	buffer.InsertByteOrderMark();
	if (!tree.SaveTree(buffer))
	{
		return false;
	}
	target.resize((size_t)buffer.Size());
	if (!target.empty())
	{
		const unsigned char* rawBuffer = buffer.GetRawBuffer();
		for (size_t i = 0; i < target.size(); ++i)
		{
			target[i] = rawBuffer[i];
		}
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
// Mirrors the load side: a UTF8 stream whose byte order mark has already been consumed by the
// caller before the tree is asked to parse it.
bool ParseTree(const std::vector<unsigned char>& source, HierarchicalStorageTree& tree)
{
	Stream::Buffer buffer(Stream::IStream::TextEncoding::UTF8, (Stream::IStream::SizeType)source.size());
	unsigned char* rawBuffer = buffer.GetRawBuffer();
	for (size_t i = 0; i < source.size(); ++i)
	{
		rawBuffer[i] = source[i];
	}
	buffer.SetStreamPos(0);
	buffer.ProcessByteOrderMark();
	if (!tree.LoadTree(buffer))
	{
		std::wstring errorString = tree.GetErrorString();
		std::cout << "        parser error: " << DescribeString(errorString) << std::endl;
		return false;
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
// Confirms that what was written really is UTF8, independently of anything the stream library
// believes. A hand-written validator is appropriate here precisely because it is the check on
// the library, not a reuse of it.
bool ValidateUTF8(const std::vector<unsigned char>& data, size_t& invalidOffset)
{
	size_t position = 0;
	while (position < data.size())
	{
		unsigned char leadByte = data[position];
		size_t continuationBytes = 0;
		unsigned int codePoint = 0;
		unsigned int minimumCodePoint = 0;
		if ((leadByte & 0x80) == 0x00)
		{
			continuationBytes = 0;
			codePoint = leadByte;
			minimumCodePoint = 0x00;
		}
		else if ((leadByte & 0xE0) == 0xC0)
		{
			continuationBytes = 1;
			codePoint = leadByte & 0x1F;
			minimumCodePoint = 0x80;
		}
		else if ((leadByte & 0xF0) == 0xE0)
		{
			continuationBytes = 2;
			codePoint = leadByte & 0x0F;
			minimumCodePoint = 0x800;
		}
		else if ((leadByte & 0xF8) == 0xF0)
		{
			continuationBytes = 3;
			codePoint = leadByte & 0x07;
			minimumCodePoint = 0x10000;
		}
		else
		{
			invalidOffset = position;
			return false;
		}
		if ((position + continuationBytes) >= data.size() + 0)
		{
			if ((position + continuationBytes) > (data.size() - 1))
			{
				invalidOffset = position;
				return false;
			}
		}
		for (size_t i = 0; i < continuationBytes; ++i)
		{
			unsigned char continuationByte = data[position + 1 + i];
			if ((continuationByte & 0xC0) != 0x80)
			{
				invalidOffset = position;
				return false;
			}
			codePoint = (codePoint << 6) | (continuationByte & 0x3F);
		}
		// Reject overlong encodings, surrogate code points encoded as UTF8, and anything past
		// the last code plane. Any of these would indicate a broken encoder.
		if ((codePoint < minimumCodePoint) || ((codePoint & 0xFFFFF800) == 0xD800) || (codePoint > 0x10FFFF))
		{
			invalidOffset = position;
			return false;
		}
		position += 1 + continuationBytes;
	}
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
// Confirms that a specific code point is actually present in the serialized output as a
// correctly formed UTF8 sequence. Without this, a round trip that lost the same character in
// both directions could still compare equal.
bool ContainsUTF8EncodedCodePoint(const std::vector<unsigned char>& data, unsigned int codePoint)
{
	std::vector<unsigned char> encoded;
	if (codePoint < 0x80)
	{
		encoded.push_back((unsigned char)codePoint);
	}
	else if (codePoint < 0x800)
	{
		encoded.push_back((unsigned char)(0xC0 | (codePoint >> 6)));
		encoded.push_back((unsigned char)(0x80 | (codePoint & 0x3F)));
	}
	else if (codePoint < 0x10000)
	{
		encoded.push_back((unsigned char)(0xE0 | (codePoint >> 12)));
		encoded.push_back((unsigned char)(0x80 | ((codePoint >> 6) & 0x3F)));
		encoded.push_back((unsigned char)(0x80 | (codePoint & 0x3F)));
	}
	else
	{
		encoded.push_back((unsigned char)(0xF0 | (codePoint >> 18)));
		encoded.push_back((unsigned char)(0x80 | ((codePoint >> 12) & 0x3F)));
		encoded.push_back((unsigned char)(0x80 | ((codePoint >> 6) & 0x3F)));
		encoded.push_back((unsigned char)(0x80 | (codePoint & 0x3F)));
	}
	if (data.size() < encoded.size())
	{
		return false;
	}
	for (size_t i = 0; i <= (data.size() - encoded.size()); ++i)
	{
		bool match = true;
		for (size_t j = 0; match && (j < encoded.size()); ++j)
		{
			match = (data[i + j] == encoded[j]);
		}
		if (match)
		{
			return true;
		}
	}
	return false;
}

//----------------------------------------------------------------------------------------------------------------------
// Existing data file compatibility
//----------------------------------------------------------------------------------------------------------------------
// Loads one of the XML files which ships with the emulator and confirms it still parses. The
// existing files are UTF8 with a byte order mark, which is the format this change is required
// not to break, so this is the check that the on-disk compatibility conclusion actually holds
// rather than merely being argued for.
void CheckExistingFileLoads(const std::string& filePath, const std::wstring& expectedRootName)
{
	std::ifstream file(filePath.c_str(), std::ios::binary);
	if (!file.is_open())
	{
		++g_checkCount;
		++g_failureCount;
		std::cout << "FAIL: could not open " << filePath << std::endl;
		return;
	}
	std::vector<unsigned char> fileData((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	file.close();

	Check(!fileData.empty(), filePath + " is non-empty");
	if (fileData.empty())
	{
		return;
	}

	HierarchicalStorageTree tree;
	bool parsed = ParseTree(fileData, tree);
	Check(parsed, filePath + " parses");
	if (parsed)
	{
		CheckStringsEqual(tree.GetRootNode().GetName(), expectedRootName, filePath + " root element name");
	}
}

} // Close anonymous namespace

//----------------------------------------------------------------------------------------------------------------------
int main(int argc, char** argv)
{
	std::cout << "HierarchicalStorage XML round-trip test" << std::endl;
	std::cout << "  sizeof(wchar_t) = " << sizeof(wchar_t) << std::endl;
	std::cout << "  sizeof(XML_Char) = " << sizeof(XML_Char) << std::endl;
	std::cout << "  expat version = " << XML_ExpatVersion() << std::endl;

	// Build the source tree and serialize it
	HierarchicalStorageTree sourceTree;
	BuildTree(sourceTree);
	std::vector<unsigned char> serializedData;
	Check(SerializeTree(sourceTree, serializedData), "Tree serializes successfully");
	Check(!serializedData.empty(), "Serialized output is non-empty");

	// The serialized form must be valid UTF8. This is what actually lands on disk, and it is
	// the half of the round trip that a symmetric bug could otherwise hide.
	size_t invalidOffset = 0;
	bool validUTF8 = ValidateUTF8(serializedData, invalidOffset);
	if (!validUTF8)
	{
		std::cout << "        first invalid byte at offset " << invalidOffset << std::endl;
	}
	Check(validUTF8, "Serialized output is well formed UTF8");

	// Each of the characters outside the basic multilingual plane must appear in the output as
	// a real four byte UTF8 sequence, not as a pair of encoded surrogates and not as a
	// replacement character.
	Check(ContainsUTF8EncodedCodePoint(serializedData, 0x1F600), "U+1F600 present in output as a four byte UTF8 sequence");
	Check(ContainsUTF8EncodedCodePoint(serializedData, 0x10348), "U+10348 present in output as a four byte UTF8 sequence");
	Check(ContainsUTF8EncodedCodePoint(serializedData, 0x2A6B2), "U+2A6B2 present in output as a four byte UTF8 sequence");
	Check(ContainsUTF8EncodedCodePoint(serializedData, 0x10FFFF), "U+10FFFF present in output as a four byte UTF8 sequence");
	Check(ContainsUTF8EncodedCodePoint(serializedData, 0x00E9), "U+00E9 present in output as a two byte UTF8 sequence");
	Check(ContainsUTF8EncodedCodePoint(serializedData, 0x20AC), "U+20AC present in output as a three byte UTF8 sequence");

	// The output must start with a UTF8 byte order mark, matching what the emulator writes
	// today and what its existing data files contain.
	bool hasByteOrderMark = (serializedData.size() >= 3) && (serializedData[0] == 0xEF) && (serializedData[1] == 0xBB) && (serializedData[2] == 0xBF);
	Check(hasByteOrderMark, "Serialized output starts with a UTF8 byte order mark");

	// Parse it back and compare
	HierarchicalStorageTree loadedTree;
	bool parsed = ParseTree(serializedData, loadedTree);
	Check(parsed, "Serialized output parses successfully");
	if (parsed)
	{
		VerifyTree(loadedTree);
	}

	// A second round trip must produce byte identical output. If the first pass had lost or
	// altered anything in a way the comparisons above missed, the two serializations would
	// disagree.
	if (parsed)
	{
		std::vector<unsigned char> reserializedData;
		Check(SerializeTree(loadedTree, reserializedData), "Reloaded tree serializes successfully");
		if (reserializedData != serializedData)
		{
			size_t differenceOffset = 0;
			while ((differenceOffset < reserializedData.size()) && (differenceOffset < serializedData.size()) && (reserializedData[differenceOffset] == serializedData[differenceOffset]))
			{
				++differenceOffset;
			}
			std::cout << "        first difference at byte offset " << differenceOffset << std::endl;
			std::cout << "        first pass  " << DescribeBytesAround(serializedData, differenceOffset) << std::endl;
			std::cout << "        second pass " << DescribeBytesAround(reserializedData, differenceOffset) << std::endl;
		}
		Check(reserializedData == serializedData, "Second serialization is byte identical to the first");
	}

	// Finally, confirm that the XML files which already ship with the emulator still load. The
	// repository root is passed in by the build script.
	if (argc > 1)
	{
		std::string repositoryRoot = argv[1];
		CheckExistingFileLoads(repositoryRoot + "/settings.xml", L"Settings");
		CheckExistingFileLoads(repositoryRoot + "/Data/Modules/Sega Mega Drive 1600.xml", L"Module");
		CheckExistingFileLoads(repositoryRoot + "/Data/Modules/MegaDriveTestSystem.xml", L"System");
		CheckExistingFileLoads(repositoryRoot + "/Data/Workspaces/Mega Drive Clean.xml", L"Workspace");
	}
	else
	{
		std::cout << "WARNING: no repository root supplied, skipping existing data file checks" << std::endl;
	}

	std::cout << std::endl;
	std::cout << g_checkCount << " checks, " << g_failureCount << " failures" << std::endl;
	if (g_failureCount != 0)
	{
		std::cout << "RESULT: FAILED" << std::endl;
		return 1;
	}
	std::cout << "RESULT: PASSED" << std::endl;
	return 0;
}
