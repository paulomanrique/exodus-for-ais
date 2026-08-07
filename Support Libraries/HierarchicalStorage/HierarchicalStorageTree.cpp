#include "HierarchicalStorageTree.h"
#include <sstream>

//----------------------------------------------------------------------------------------------------------------------
// Constructors
//----------------------------------------------------------------------------------------------------------------------
HierarchicalStorageTree::HierarchicalStorageTree()
:_allowSeparateBinaryData(true), _storageMode(StorageMode::XML)
{
	_root = new HierarchicalStorageNode();
}

//----------------------------------------------------------------------------------------------------------------------
HierarchicalStorageTree::~HierarchicalStorageTree()
{
	delete _root;
}

//----------------------------------------------------------------------------------------------------------------------
void HierarchicalStorageTree::Initialize()
{
	_root->Initialize();
}

//----------------------------------------------------------------------------------------------------------------------
// Save/Load functions
//----------------------------------------------------------------------------------------------------------------------
bool HierarchicalStorageTree::SaveTree(Stream::IStream& target)
{
	return SaveNode(*_root, target, L"");
}

//----------------------------------------------------------------------------------------------------------------------
bool HierarchicalStorageTree::LoadTree(Stream::IStream& source)
{
	// Load the raw, undecoded contents of the source stream into a byte buffer. Note that we
	// deliberately do not perform any text decoding of our own here. Determining the encoding
	// of an XML document is the parser's job, and expat does it properly. It handles byte
	// order marks, the encoding attribute of the XML declaration, and detection of UTF16
	// input from the leading bytes of the document. Decoding the document ourselves and
	// re-encoding it into something to hand to the parser would achieve nothing except adding
	// a second place for characters to be lost.
	Stream::IStream::SizeType streamPos = source.GetStreamPos();
	Stream::IStream::SizeType streamSize = source.Size();
	if (streamSize <= streamPos)
	{
		return false;
	}
	std::vector<unsigned char> buffer((size_t)(streamSize - streamPos));
	if (!source.ReadData(&buffer[0], (Stream::IStream::SizeType)buffer.size()))
	{
		return false;
	}

	// Create a new expat XML parser
	XML_Parser parser = XML_ParserCreate(NULL);
	if (parser == 0)
	{
		return false;
	}

	// Set our callback handlers for the parser
	XML_SetUserData(parser, this);
	XML_SetElementHandler(parser, LoadStartElement, LoadEndElement);
	XML_SetCharacterDataHandler(parser, LoadData);

	// Parse the XML data
	_currentNodeDuringLoad = 0;
	if (XML_Parse(parser, (const char*)&buffer[0], (int)buffer.size(), 1) != XML_STATUS_OK)
	{
		// If XML parsing failed, set the error string, and return false.
		std::wstringstream errorStream;
		errorStream << ConvertXMLCharToWString(XML_ErrorString(XML_GetErrorCode(parser))) << L" at line " << XML_GetCurrentLineNumber(parser);
		_errorString = errorStream.str();
		XML_ParserFree(parser);
		return false;
	}

	// Free the XML parser
	XML_ParserFree(parser);

	return true;
}

//----------------------------------------------------------------------------------------------------------------------
bool HierarchicalStorageTree::SaveNode(IHierarchicalStorageNode& node, Stream::IStream& stream, const std::wstring& indentPrefix) const
{
	Stream::ViewText streamView(stream);

	// Open key
	streamView << indentPrefix << L'<' << node.GetName();

	// Write attributes
	std::list<IHierarchicalStorageAttribute*> attributeList = node.GetAttributeList();
	for (std::list<IHierarchicalStorageAttribute*>::const_iterator i = attributeList.begin(); i != attributeList.end(); ++i)
	{
		std::wstring name = (*i)->GetName();

		// Skip the two attributes which are generated from the node state further below. The
		// load process records them as ordinary attributes as well as acting on them, so a
		// node which came from a file already carries them in its attribute list. Without this
		// they would be written out twice, producing a document with duplicate attribute names
		// which is not well formed XML and which the parser refuses to load back.
		if ((name == L"BinaryDataPresent") || (name == L"SeparateBinaryData"))
		{
			continue;
		}

		std::wstring value = (*i)->GetValue();
		std::wstring finalValue;
		for (unsigned int valuePos = 0; valuePos < value.length(); ++valuePos)
		{
			if (IsCharacterReserved(value[valuePos]))
			{
				finalValue += GetNumericCharacterReference(value[valuePos]);
			}
			else
			{
				finalValue.push_back(value[valuePos]);
			}
		}
		streamView << L' ' << name << L"=\"" << finalValue << L"\"";
	}
	if (node.GetBinaryDataPresent())
	{
		streamView << L" BinaryDataPresent=\"1\"";
		if (GetSeparateBinaryDataEnabled() && !node.GetInlineBinaryDataEnabled())
		{
			streamView << L" SeparateBinaryData=\"1\"";
		}
	}

	std::list<IHierarchicalStorageNode*> childList = node.GetChildList();
	if (childList.empty() && !node.GetBinaryDataPresent() && node.GetData().empty())
	{
		// If this entity contains no children and no data, shortcut the rest of the save
		// process and use an empty element tag.
		streamView << L" />";
	}
	else
	{
		// If we need to output a full open/close key pair, close the opening value, and
		// continue with the save process.
		streamView << L'>';

		// Write data
		if (!node.GetBinaryDataPresent())
		{
			std::wstring data = node.GetData();
			std::wstring finalData;
			for (unsigned int i = 0; i < data.length(); ++i)
			{
				if (IsCharacterReserved(data[i]))
				{
					finalData += GetNumericCharacterReference(data[i]);
				}
				else
				{
					finalData.push_back(data[i]);
				}
			}
			streamView << finalData;
		}
		else
		{
			// Check whether the binary data should be saved in a separate file, or saved
			// within the XML tree in inline form.
			if (GetSeparateBinaryDataEnabled() && !node.GetInlineBinaryDataEnabled())
			{
				// Output the name of the separate binary storage buffer
				streamView << node.GetBinaryDataBufferName();
			}
			else
			{
				// Save binary data in the XML structure
				Stream::IStream::SizeType readCount = (node.GetBinaryDataBufferStream().Size() / (Stream::IStream::SizeType)sizeof(unsigned char));
				std::vector<unsigned char> buffer((size_t)readCount);
				node.ExtractBinaryData(buffer);
				for (unsigned int i = 0; i < buffer.size(); ++i)
				{
					streamView << Stream::Hex(2) << buffer[i];
				}
			}
		}

		// Write child elements
		if (!childList.empty())
		{
			streamView << L"\n";
			for (std::list<IHierarchicalStorageNode*>::const_iterator i = childList.begin(); i != childList.end(); ++i)
			{
				//##TODO## Add error handling
				SaveNode(*(*i), stream, indentPrefix + L'\t');
			}
			streamView << indentPrefix;
		}

		// Close key
		streamView << L"</" << node.GetName() << L'>';
	}

	// Move to a new line in preparation for the next entity
	streamView << L"\n";
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
void XMLCALL HierarchicalStorageTree::LoadStartElement(void *userData, const XML_Char *aname, const XML_Char **aatts)
{
	HierarchicalStorageTree* tree = (HierarchicalStorageTree*)userData;
	HierarchicalStorageNode* node = 0;
	if (tree->_currentNodeDuringLoad == 0)
	{
		node = tree->_root;
		tree->_currentNodeDuringLoad = node;
	}
	else
	{
		node = (HierarchicalStorageNode*)(&tree->_currentNodeDuringLoad->CreateChild());
		tree->_currentNodeDuringLoad = node;
	}

	node->SetName(ConvertXMLCharToWString(aname));
	while (*aatts != 0)
	{
		std::wstring name = ConvertXMLCharToWString(*(aatts++));
		if (*aatts != 0)
		{
			std::wstring value = ConvertXMLCharToWString(*(aatts++));
			node->CreateAttribute(name, value);
		}
	}
}

//----------------------------------------------------------------------------------------------------------------------
void XMLCALL HierarchicalStorageTree::LoadEndElement(void *userData, const XML_Char *aname)
{
	HierarchicalStorageTree* tree = (HierarchicalStorageTree*)userData;
	if (tree->_currentNodeDuringLoad != 0)
	{
		tree->_currentNodeDuringLoad = &tree->_currentNodeDuringLoad->GetParent();
	}
}

//----------------------------------------------------------------------------------------------------------------------
void XMLCALL HierarchicalStorageTree::LoadData(void *userData, const XML_Char *s, int len)
{
	HierarchicalStorageTree* tree = (HierarchicalStorageTree*)userData;
	if (tree->_currentNodeDuringLoad == 0)
	{
		return;
	}

	// Convert the character data supplied by the parser into the in-memory string
	// representation before doing anything else with it. Filtering has to happen on decoded
	// characters, never on raw encoded bytes, since a multi-byte UTF8 sequence would
	// otherwise be torn apart one byte at a time.
	std::wstring chunk = ConvertXMLCharToWString(s, (size_t)len);

	// Append all printable characters to the data stream
	std::wstring data;
	if (!tree->_currentNodeDuringLoad->GetBinaryDataPresent())
	{
		data = tree->_currentNodeDuringLoad->GetData();
	}
	for (size_t i = 0; i < chunk.size(); ++i)
	{
		// Exclude the control characters, which is what the layout whitespace inserted by the
		// save process is made up of. Everything else is kept.
		//
		// Note that this test used to be written in terms of iswprint and iswspace. Those
		// functions are locale dependent, and under the default "C" locale they report every
		// character outside the ASCII range as neither printable nor whitespace, which would
		// silently delete all non-ASCII text content on load. The explicit test below is
		// locale independent and behaves identically to the old one over the ASCII range.
		unsigned int character = (unsigned int)chunk[i];
		if ((character >= 0x20) && (character != 0x7F))
		{
			data.push_back(chunk[i]);
		}
	}
	if (tree->_currentNodeDuringLoad->IsAttributePresent(L"BinaryDataPresent"))
	{
		tree->_currentNodeDuringLoad->SetBinaryDataPresent(true);
		if (tree->_currentNodeDuringLoad->IsAttributePresent(L"SeparateBinaryData"))
		{
			tree->_currentNodeDuringLoad->SetInlineBinaryDataEnabled(false);
			// Load the name of the separate binary storage buffer
			tree->_currentNodeDuringLoad->SetBinaryDataBufferName(tree->_currentNodeDuringLoad->GetBinaryDataBufferName() + data);
		}
		else
		{
			tree->_currentNodeDuringLoad->SetInlineBinaryDataEnabled(true);
			// Load inline binary data from the XML structure
			size_t charPos = 0;
			while ((data.length() - charPos) >= 2)
			{
				std::wstringstream dataStream;
				dataStream << data[charPos + 0] << data[charPos + 1];
				unsigned int byte;
				dataStream >> std::hex >> byte;

				Stream::IStream& bufferStream = tree->_currentNodeDuringLoad->GetBinaryDataBufferStream();
				bufferStream.WriteData((unsigned char)byte);

				charPos += 2;
			}
		}
	}
	else
	{
		tree->_currentNodeDuringLoad->SetData(data);
	}
}

//----------------------------------------------------------------------------------------------------------------------
// Storage mode functions
//----------------------------------------------------------------------------------------------------------------------
HierarchicalStorageTree::StorageMode HierarchicalStorageTree::GetStorageMode() const
{
	return _storageMode;
}

//----------------------------------------------------------------------------------------------------------------------
void HierarchicalStorageTree::SetStorageMode(StorageMode astorageMode)
{
	_storageMode = astorageMode;
}

//----------------------------------------------------------------------------------------------------------------------
bool HierarchicalStorageTree::GetSeparateBinaryDataEnabled() const
{
	return _allowSeparateBinaryData;
}

//----------------------------------------------------------------------------------------------------------------------
void HierarchicalStorageTree::SetSeparateBinaryDataEnabled(bool state)
{
	_allowSeparateBinaryData = state;
}

//----------------------------------------------------------------------------------------------------------------------
// Node access functions
//----------------------------------------------------------------------------------------------------------------------
IHierarchicalStorageNode& HierarchicalStorageTree::GetRootNode() const
{
	return *_root;
}

//----------------------------------------------------------------------------------------------------------------------
// Error handling functions
//----------------------------------------------------------------------------------------------------------------------
Marshal::Ret<std::wstring> HierarchicalStorageTree::GetErrorString() const
{
	return _errorString;
}

//----------------------------------------------------------------------------------------------------------------------
// Node access functions
//----------------------------------------------------------------------------------------------------------------------
Marshal::Ret<std::list<IHierarchicalStorageNode*>> HierarchicalStorageTree::GetBinaryDataNodeList()
{
	std::list<IHierarchicalStorageNode*> binaryEntityList;
	_root->AddBinaryDataEntitiesToList(binaryEntityList);
	return binaryEntityList;
}

//----------------------------------------------------------------------------------------------------------------------
// Reserved character substitution functions
//----------------------------------------------------------------------------------------------------------------------
bool HierarchicalStorageTree::IsCharacterReserved(wchar_t character) const
{
	switch (character)
	{
	case L'\t':
	case L'\n':
	case L'\"':
	case L'\'':
	case L'>':
	case L'<':
	case L'&':
	case L'%':
		return true;
	}
	return false;
}

//----------------------------------------------------------------------------------------------------------------------
std::wstring HierarchicalStorageTree::GetNumericCharacterReference(wchar_t character) const
{
	std::wstringstream substitution;
	substitution << L"&#" << (unsigned int)character << L';';
	return substitution.str();
}

//----------------------------------------------------------------------------------------------------------------------
// Text conversion functions
//----------------------------------------------------------------------------------------------------------------------
std::wstring HierarchicalStorageTree::ConvertXMLCharToWString(const XML_Char* data, size_t length)
{
#ifdef XML_UNICODE_WCHAR_T
	// Expat is operating in its wide character mode, which means XML_Char is wchar_t and the
	// strings it hands us are already in the in-memory representation used throughout this
	// library. No conversion is required or wanted.
	return std::wstring(data, data + length);
#else
	// Expat is operating in its default mode, so the supplied string is UTF8. Decode it using
	// the stream library rather than hand-rolling the conversion here. The stream library
	// already implements UTF8 decoding with the notion of a platform native wchar_t encoding,
	// including recombining or splitting surrogate pairs as the platform requires, and
	// duplicating that logic is exactly how encoding bugs get introduced.
	if (length == 0)
	{
		return std::wstring();
	}
	Stream::Buffer buffer(Stream::IStream::TextEncoding::UTF8, Stream::IStream::NewLineEncoding::Unix, Stream::IStream::ByteOrder::LittleEndian, 0);
	if (!buffer.WriteData((const unsigned char*)data, (Stream::IStream::SizeType)length))
	{
		return std::wstring();
	}
	buffer.SetStreamPos(0);
	std::wstring result;
	Stream::ViewText view(buffer);
	view.ReadTextString(result, false);
	return result;
#endif
}

//----------------------------------------------------------------------------------------------------------------------
std::wstring HierarchicalStorageTree::ConvertXMLCharToWString(const XML_Char* data)
{
	if (data == 0)
	{
		return std::wstring();
	}
	size_t length = 0;
	while (data[length] != (XML_Char)0)
	{
		++length;
	}
	return ConvertXMLCharToWString(data, length);
}
