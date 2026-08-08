#ifndef __MCP_TRANSPORT_H__
#define __MCP_TRANSPORT_H__
#include <string>

namespace ExodusMcp {

// The stdio side of the MCP transport.
//
// MCP over stdio frames messages as newline delimited JSON: one complete JSON value per
// line, with no embedded newlines. The serializer in Json.cpp escapes every control
// character, so a serialized message is always a single line by construction.
//
// The reason this is a class rather than two calls to std::getline and std::cout is that
// the emulation core cannot be trusted with the process's stdout. Device code in
// Devices/315-5313, Devices/MD1600IO and System/System.cpp writes diagnostics straight to
// std::wcout, from emulation threads, with no way to turn it off short of editing those
// files. A single such line lands in the middle of the protocol stream and desynchronizes
// the client.
//
// So on construction this class takes a private duplicate of the real stdout, then points
// file descriptor 1 at stderr. After that, anything the core prints to stdout or wcout is
// harmlessly interleaved with the daemon's own logging on stderr, and the only writer to
// the protocol channel is this class. Responses are written with a single write() to the
// duplicated descriptor rather than through a C++ stream, so no buffering sits between a
// response and the client.
class Transport
{
public:
	// Constructors
	// Claims the protocol channel. Must be constructed before the emulation core is
	// touched, and only once.
	Transport();
	~Transport();

	// Message functions
	// Reads one message. Returns false at end of input. Blank lines are skipped, and a
	// trailing carriage return is stripped so that a client writing CRLF still works.
	bool ReadMessage(std::string& message);
	// Writes one message, appending the newline delimiter. Returns false if the client has
	// gone away.
	bool WriteMessage(const std::string& message);

	// Diagnostics
	// Writes a line to stderr. This is the only logging channel the daemon has; stdout
	// belongs to the protocol.
	static void Log(const std::string& message);

private:
	int _protocolFileDescriptor;
	std::string _readBuffer;
	size_t _readBufferPos;
	bool _inputAtEnd;
};

} // namespace ExodusMcp

#endif
