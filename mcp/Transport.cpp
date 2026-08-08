#include "Transport.h"
#include <cerrno>
#include <cstdio>
#include <unistd.h>

namespace ExodusMcp {

namespace {

//----------------------------------------------------------------------------------------------------------------------
// Writes a whole buffer, retrying on a partial write and on an interrupted call. A plain
// write() may write fewer bytes than asked for on a pipe, which would truncate a response.
bool WriteAll(int fileDescriptor, const char* data, size_t size)
{
	size_t totalWritten = 0;
	while (totalWritten < size)
	{
		ssize_t bytesWritten = write(fileDescriptor, data + totalWritten, size - totalWritten);
		if (bytesWritten < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			return false;
		}
		if (bytesWritten == 0)
		{
			return false;
		}
		totalWritten += (size_t)bytesWritten;
	}
	return true;
}

} // namespace

//----------------------------------------------------------------------------------------------------------------------
// Constructors
//----------------------------------------------------------------------------------------------------------------------
Transport::Transport()
:_protocolFileDescriptor(-1), _readBufferPos(0), _inputAtEnd(false)
{
	// Take a private duplicate of the real stdout before anything else can write to it.
	_protocolFileDescriptor = dup(STDOUT_FILENO);

	// Point the process's stdout at stderr, so that the emulation core's std::wcout
	// diagnostics cannot reach the protocol channel. If this fails the daemon still works
	// for a well behaved run, so it is not fatal, but it is worth saying so.
	if (_protocolFileDescriptor < 0)
	{
		Log("exodus-mcpd: could not duplicate stdout; protocol output may be corrupted by emulation core diagnostics");
		_protocolFileDescriptor = STDOUT_FILENO;
	}
	else if (dup2(STDERR_FILENO, STDOUT_FILENO) < 0)
	{
		Log("exodus-mcpd: could not redirect stdout to stderr; emulation core diagnostics may corrupt the protocol stream");
	}
}

//----------------------------------------------------------------------------------------------------------------------
Transport::~Transport()
{
	if ((_protocolFileDescriptor >= 0) && (_protocolFileDescriptor != STDOUT_FILENO))
	{
		close(_protocolFileDescriptor);
	}
}

//----------------------------------------------------------------------------------------------------------------------
// Message functions
//----------------------------------------------------------------------------------------------------------------------
bool Transport::ReadMessage(std::string& message)
{
	// Reading is done directly on the input descriptor with an explicit buffer rather than
	// through std::cin, so that the transport owns its own framing and there is no
	// interaction with anything else that might touch the standard streams.
	while (true)
	{
		// Take a complete line out of the buffer if there is one.
		size_t newlinePos = _readBuffer.find('\n', _readBufferPos);
		if (newlinePos != std::string::npos)
		{
			std::string line = _readBuffer.substr(_readBufferPos, newlinePos - _readBufferPos);
			_readBufferPos = newlinePos + 1;

			// Discard the consumed prefix once it grows, so the buffer does not grow
			// without bound over a long session.
			if (_readBufferPos > 65536)
			{
				_readBuffer.erase(0, _readBufferPos);
				_readBufferPos = 0;
			}

			// Tolerate a client that writes CRLF.
			if (!line.empty() && (line.back() == '\r'))
			{
				line.pop_back();
			}
			// A blank line carries no message. Skip it rather than reporting a parse error.
			if (line.find_first_not_of(" \t") == std::string::npos)
			{
				continue;
			}
			message = line;
			return true;
		}

		if (_inputAtEnd)
		{
			// Whatever is left without a terminating newline is still a message, so that a
			// client which does not newline-terminate its last line is not penalized.
			std::string line = _readBuffer.substr(_readBufferPos);
			_readBuffer.clear();
			_readBufferPos = 0;
			if (!line.empty() && (line.back() == '\r'))
			{
				line.pop_back();
			}
			if (line.find_first_not_of(" \t") == std::string::npos)
			{
				return false;
			}
			message = line;
			return true;
		}

		char readChunk[8192];
		ssize_t bytesRead = read(STDIN_FILENO, readChunk, sizeof(readChunk));
		if (bytesRead < 0)
		{
			if (errno == EINTR)
			{
				continue;
			}
			_inputAtEnd = true;
			continue;
		}
		if (bytesRead == 0)
		{
			_inputAtEnd = true;
			continue;
		}
		_readBuffer.append(readChunk, (size_t)bytesRead);
	}
}

//----------------------------------------------------------------------------------------------------------------------
bool Transport::WriteMessage(const std::string& message)
{
	// The message and its delimiter go out in one write, so that a response can never be
	// split across two writes and interleaved with anything else.
	std::string framedMessage = message;
	framedMessage += '\n';
	return WriteAll(_protocolFileDescriptor, framedMessage.data(), framedMessage.size());
}

//----------------------------------------------------------------------------------------------------------------------
// Diagnostics
//----------------------------------------------------------------------------------------------------------------------
void Transport::Log(const std::string& message)
{
	std::string logLine = message;
	logLine += '\n';
	WriteAll(STDERR_FILENO, logLine.data(), logLine.size());
}

} // namespace ExodusMcp
