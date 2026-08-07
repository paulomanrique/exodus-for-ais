#ifndef __TIMESTAMP_H__
#define __TIMESTAMP_H__
#ifdef _WIN32
#include "WindowsSupport/WindowsSupport.pkg"
#else
#include <cstdint>

// Keep the constructor's existing SYSTEMTIME-based API available on non-Windows
// platforms without pulling in the Win32 headers.
struct SYSTEMTIME
{
	std::uint16_t wYear;
	std::uint16_t wMonth;
	std::uint16_t wDayOfWeek;
	std::uint16_t wDay;
	std::uint16_t wHour;
	std::uint16_t wMinute;
	std::uint16_t wSecond;
	std::uint16_t wMilliseconds;
};
#endif
#include <string>
#include <sstream>
#include <iomanip>

class Timestamp
{
public:
	// Constructors
	inline Timestamp(const SYSTEMTIME& systemTime);

	// Timestamp string functions
	inline std::wstring GetDate() const;
	inline std::wstring GetFilenameDate() const;
	inline std::wstring GetTime() const;
	inline std::wstring GetFilenameTime() const;
	inline std::wstring GetTimestamp() const;
	inline std::wstring GetFilenameTimestamp() const;

private:
	std::wstring _date;
	std::wstring _time;
};

#include "Timestamp.inl"
#endif
