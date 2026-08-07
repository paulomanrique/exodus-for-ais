#ifndef __HIERARCHICALSTORAGEATTRIBUTE_H__
#define __HIERARCHICALSTORAGEATTRIBUTE_H__
#include "HierarchicalStorageInterface/HierarchicalStorageInterface.pkg"
// Note that this deliberately includes just the part of the stream package which is actually
// needed here, rather than Stream/Stream.pkg. The package header additionally pulls in the
// WindowsSupport and Debug packages, neither of which this library uses and neither of which
// exists outside Windows. Consumers of this library still receive the full stream package
// through HierarchicalStorage.pkg, which lists it as a public dependency.
#include "Stream/Buffer.h"

class HierarchicalStorageAttribute :public IHierarchicalStorageAttribute
{
public:
	// Constructors
	HierarchicalStorageAttribute();
	explicit HierarchicalStorageAttribute(const std::wstring& name);

	// Name functions
	virtual Marshal::Ret<std::wstring> GetName() const;
	virtual void SetName(const Marshal::In<std::wstring>& name);

protected:
	// Stream functions
	virtual void ResetInternalStreamPosition() const;
	virtual void EmptyInternalStream();
	virtual Stream::IStream& GetInternalStream() const;

private:
	std::wstring _name;
	mutable Stream::Buffer _buffer;
};

#endif
