#ifndef __HIERARCHICALSTORAGETREE_H__
#define __HIERARCHICALSTORAGETREE_H__
// Expat can be built in two mutually incompatible modes. In its default mode XML_Char is
// char and all strings handed to the callback handlers are UTF8. In its "wide" mode, which
// is selected with XML_UNICODE_WCHAR_T, XML_Char is wchar_t and all strings handed to the
// callback handlers are UTF16 stored in wchar_t code units. The wide mode is only valid
// where wchar_t is 16 bits wide, which rules it out on every platform other than Windows.
//
// The Windows build links the bundled libexpatw, which is compiled with
// XML_UNICODE_WCHAR_T (see Third/expat/CompileSettings.props), so the define has to be
// repeated here to keep the header in agreement with the library. Everywhere else the
// system expat is used, which is built in the default UTF8 mode. Note that the character
// data fed to the parser is raw undecoded bytes in both cases, so the mode only affects the
// type of the strings coming back out through the handlers. The single conversion point for
// that difference is ConvertXMLCharToWString below.
#ifdef _WIN32
#define XML_STATIC
#define XML_UNICODE_WCHAR_T
#endif
#include <expat.h>
#include "HierarchicalStorageInterface/HierarchicalStorageInterface.pkg"
#include "HierarchicalStorageNode.h"
#include <vector>
#include <string>

// If this fires, expat has been built in a different character mode than the one this header
// selected above, and every string coming out of the parser would be silently misinterpreted
// at runtime. Fail the build instead.
#ifdef XML_UNICODE_WCHAR_T
static_assert(sizeof(XML_Char) == sizeof(wchar_t), "Expat is not built in wide (wchar_t) mode, but XML_UNICODE_WCHAR_T is defined.");
#else
static_assert(sizeof(XML_Char) == sizeof(char), "Expat is built in wide mode, but XML_UNICODE_WCHAR_T is not defined.");
#endif

class HierarchicalStorageTree :public IHierarchicalStorageTree
{
public:
	// Constructors
	HierarchicalStorageTree();
	~HierarchicalStorageTree();
	void Initialize();

	// Save/Load functions
	//##TODO## Take the storage mode into account when saving and loading
	virtual bool SaveTree(Stream::IStream& target);
	virtual bool LoadTree(Stream::IStream& source);

	// Storage mode functions
	virtual StorageMode GetStorageMode() const;
	virtual void SetStorageMode(StorageMode astorageMode);
	virtual bool GetSeparateBinaryDataEnabled() const;
	virtual void SetSeparateBinaryDataEnabled(bool state);

	// Error handling functions
	virtual Marshal::Ret<std::wstring> GetErrorString() const;

	// Node access functions
	virtual IHierarchicalStorageNode& GetRootNode() const;
	virtual Marshal::Ret<std::list<IHierarchicalStorageNode*>> GetBinaryDataNodeList();

private:
	// Save/Load functions
	bool SaveNode(IHierarchicalStorageNode& node, Stream::IStream& stream, const std::wstring& indentPrefix) const;
	static void XMLCALL LoadStartElement(void *userData, const XML_Char *aname, const XML_Char **aatts);
	static void XMLCALL LoadEndElement(void *userData, const XML_Char *aname);
	static void XMLCALL LoadData(void *userData, const XML_Char *s, int len);

	// Reserved character substitution functions
	bool IsCharacterReserved(wchar_t character) const;
	std::wstring GetNumericCharacterReference(wchar_t character) const;

	// Text conversion functions
	// These convert a string as supplied by expat into the in-memory string representation
	// used throughout this library. This is the only place in this file which has to care
	// about which character mode expat was built in.
	static std::wstring ConvertXMLCharToWString(const XML_Char* data, size_t length);
	static std::wstring ConvertXMLCharToWString(const XML_Char* data);

private:
	StorageMode _storageMode;
	HierarchicalStorageNode* _root;
	IHierarchicalStorageNode* _currentNodeDuringLoad;
	mutable std::wstring _errorString;
	bool _allowSeparateBinaryData;
};

#endif
