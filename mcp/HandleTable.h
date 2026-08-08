#ifndef __MCP_HANDLETABLE_H__
#define __MCP_HANDLETABLE_H__
#include <cstdio>
#include <map>
#include <string>
#include <vector>

namespace ExodusMcp {

// An opaque handle table.
//
// The SDK hands out raw pointers: IDevice*, IBreakpoint*, IWatchpoint*. None of them may
// ever reach a client. A pointer is an address in this process; serializing one leaks the
// memory layout, invites a client to send back a forged value, and offers no way at all to
// tell a live object from a freed one.
//
// So every SDK pointer the daemon exposes is registered here and referred to by a string
// handle of the form "<prefix>-<number>", where the number comes from a counter that never
// repeats within a session. A stale handle therefore fails to resolve rather than
// resolving to whatever object happens to occupy the address now.
//
// Identity is what this table owns. Liveness is not: an object can be destroyed by the
// emulation core without the daemon being told, most obviously by the BreakpointDeleteAll
// generic command, which a client can invoke through device.execute_command. Callers that
// hand out pointers to objects with that property re-verify the pointer against the SDK's
// own list on every dereference, and call Release when the check fails. See
// Session::ResolveBreakpoint.
template<class T>
class HandleTable
{
public:
	// Constructors
	explicit HandleTable(const std::string& prefix)
	:_prefix(prefix), _nextId(0)
	{ }

	// Registers a pointer and returns its handle. The same pointer registered twice gets
	// two distinct handles; callers that need stable identity look the pointer up first.
	std::string Add(T* pointer)
	{
		char handleText[64];
		std::snprintf(handleText, sizeof(handleText), "%s-%llu", _prefix.c_str(), (unsigned long long)_nextId++);
		std::string handle = handleText;
		_entries[handle] = pointer;
		_handlesByPointer[pointer] = handle;
		return handle;
	}

	// Returns the pointer for a handle, or null if the handle is unknown. A malformed or
	// forged handle takes this path, so callers must always check the result.
	T* Resolve(const std::string& handle) const
	{
		typename std::map<std::string, T*>::const_iterator entry = _entries.find(handle);
		return (entry != _entries.end())? entry->second: 0;
	}

	// Returns the handle previously issued for a pointer, or an empty string.
	std::string FindHandle(T* pointer) const
	{
		typename std::map<T*, std::string>::const_iterator entry = _handlesByPointer.find(pointer);
		return (entry != _handlesByPointer.end())? entry->second: std::string();
	}

	bool Contains(const std::string& handle) const
	{
		return _entries.find(handle) != _entries.end();
	}

	// Forgets a handle. The pointed-to object is not touched: this table never owns what
	// it points at, the emulation core does.
	void Release(const std::string& handle)
	{
		typename std::map<std::string, T*>::iterator entry = _entries.find(handle);
		if (entry == _entries.end())
		{
			return;
		}
		typename std::map<T*, std::string>::iterator pointerEntry = _handlesByPointer.find(entry->second);
		if ((pointerEntry != _handlesByPointer.end()) && (pointerEntry->second == handle))
		{
			_handlesByPointer.erase(pointerEntry);
		}
		_entries.erase(entry);
	}

	// Invalidates every handle. Called when the thing the handles refer into goes away, so
	// that a handle from a previous module can never resolve against the current one. The
	// id counter deliberately keeps going, so handles are not reused across a reload.
	void Clear()
	{
		_entries.clear();
		_handlesByPointer.clear();
	}

	std::vector<std::string> Handles() const
	{
		std::vector<std::string> handles;
		handles.reserve(_entries.size());
		for (const auto& entry : _entries)
		{
			handles.push_back(entry.first);
		}
		return handles;
	}

	size_t Size() const
	{
		return _entries.size();
	}

private:
	std::string _prefix;
	unsigned long long _nextId;
	std::map<std::string, T*> _entries;
	std::map<T*, std::string> _handlesByPointer;
};

} // namespace ExodusMcp

#endif
