#include <cstring>
#include "Stream.h"
#ifndef __WAVFILE_H__
#define __WAVFILE_H__
#include <string>
#ifdef _WIN32
#include "WindowsSupport/WindowsSupport.pkg"
#else
#include <cstdint>
#include "File.h"

// The Stream library reads and writes the RIFF/WAVE format, and uses the Win32 structures
// for it. These structures are not really Windows API types though - they describe the
// standardised layout and metadata of RIFF/WAVE files. On Windows they come from the
// multimedia headers; everywhere else we define them here, so WAV support keeps working
// rather than being amputated from the Linux build.
//
// The layouts below must match the file format byte for byte. Do not reorder or resize the
// members, and do not remove the packing directives.
typedef uint32_t DWORD;
typedef uint16_t WORD;
typedef uint32_t FOURCC;

#pragma pack(push, 1)

struct MMCKINFO
{
	FOURCC ckid;
	DWORD cksize;
	FOURCC fccType;
	DWORD dwDataOffset;
	DWORD dwFlags;
};

struct WAVEFORMATEX
{
	WORD wFormatTag;
	WORD nChannels;
	DWORD nSamplesPerSec;
	DWORD nAvgBytesPerSec;
	WORD nBlockAlign;
	WORD wBitsPerSample;
	WORD cbSize;
};

#pragma pack(pop)

// Format identifier stored in WAVEFORMATEX::wFormatTag.
#define WAVE_FORMAT_PCM 1
#endif
namespace Stream {

class WAVFile :public Stream<IStreamNonSeekable>
{
public:
	// Enumerations
	enum class OpenMode;
	enum class CreateMode;

	// Make sure the WAVFile object is non-copyable
	protected: WAVFile(const WAVFile& object) { } public:

	// Constructors
	inline WAVFile();
	virtual ~WAVFile();

	// Data format
	inline bool GetDataFormat(unsigned int& channelCount, unsigned int& bitsPerSample, unsigned int& samplesPerSec) const;
	inline void SetDataFormat(unsigned int channelCount, unsigned int bitsPerSample, unsigned int samplesPerSec);
	inline SizeType GetSavedSampleCount() const;

	// File binding
	inline bool Open(const std::wstring& filename, OpenMode openMode, CreateMode createMode, SizeType bufferSize = 8192);
	inline void Close();
	inline bool IsOpen() const;

	// File position
	virtual bool IsAtEnd() const;
	virtual bool SkipBytes(SizeType byteCount);

protected:
	using Stream::ReadBinaryNativeByteOrder;
	using Stream::WriteBinaryNativeByteOrder;

	// Native byte order read functions
	virtual bool ReadBinaryNativeByteOrder(char& data);
	virtual bool ReadBinaryNativeByteOrder(signed char& data);
	virtual bool ReadBinaryNativeByteOrder(unsigned char& data);
	virtual bool ReadBinaryNativeByteOrder(wchar_t& data);
	virtual bool ReadBinaryNativeByteOrder(short& data);
	virtual bool ReadBinaryNativeByteOrder(unsigned short& data);
	virtual bool ReadBinaryNativeByteOrder(int& data);
	virtual bool ReadBinaryNativeByteOrder(unsigned int& data);
	virtual bool ReadBinaryNativeByteOrder(long& data);
	virtual bool ReadBinaryNativeByteOrder(unsigned long& data);
	virtual bool ReadBinaryNativeByteOrder(long long& data);
	virtual bool ReadBinaryNativeByteOrder(unsigned long long& data);
	virtual bool ReadBinaryNativeByteOrder(float& data);
	virtual bool ReadBinaryNativeByteOrder(double& data);
	virtual bool ReadBinaryNativeByteOrder(long double& data);

	// Native byte order array read functions
	virtual bool ReadBinaryNativeByteOrder(char* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(signed char* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(unsigned char* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(wchar_t* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(short* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(unsigned short* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(int* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(unsigned int* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(long* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(unsigned long* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(long long* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(unsigned long long* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(float* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(double* data, SizeType length);
	virtual bool ReadBinaryNativeByteOrder(long double* data, SizeType length);

	// Native byte order write functions
	virtual bool WriteBinaryNativeByteOrder(char data);
	virtual bool WriteBinaryNativeByteOrder(signed char data);
	virtual bool WriteBinaryNativeByteOrder(unsigned char data);
	virtual bool WriteBinaryNativeByteOrder(wchar_t data);
	virtual bool WriteBinaryNativeByteOrder(short data);
	virtual bool WriteBinaryNativeByteOrder(unsigned short data);
	virtual bool WriteBinaryNativeByteOrder(int data);
	virtual bool WriteBinaryNativeByteOrder(unsigned int data);
	virtual bool WriteBinaryNativeByteOrder(long data);
	virtual bool WriteBinaryNativeByteOrder(unsigned long data);
	virtual bool WriteBinaryNativeByteOrder(long long data);
	virtual bool WriteBinaryNativeByteOrder(unsigned long long data);
	virtual bool WriteBinaryNativeByteOrder(float data);
	virtual bool WriteBinaryNativeByteOrder(double data);
	virtual bool WriteBinaryNativeByteOrder(long double data);

	// Native byte order array write functions
	virtual bool WriteBinaryNativeByteOrder(const char* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const signed char* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const unsigned char* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const wchar_t* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const short* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const unsigned short* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const int* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const unsigned int* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const long* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const unsigned long* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const long long* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const unsigned long long* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const float* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const double* data, SizeType length);
	virtual bool WriteBinaryNativeByteOrder(const long double* data, SizeType length);

private:
	// Internal read/write functions
	inline bool ReadBinary(void* rawData, SizeType bytesToRead);
	inline bool WriteBinary(const void* rawData, SizeType bytesToWrite);
	inline bool WriteBinaryUnbuffered(const void* rawData, SizeType bytesToWrite);

	// Data buffer functions
	inline bool EmptyDataBuffer();

private:
	// File handling
	bool _fileOpen;
#ifdef _WIN32
	HMMIO _mmioHandle;
#else
	File _file;
	SizeType _dataBytesRemaining;
	bool _updateChunkSizesOnClose;
#endif
	MMCKINFO _riffChunk;
	MMCKINFO _fmtChunk;
	MMCKINFO _dataChunk;
	WAVEFORMATEX _waveHeader;
	bool _waveHeaderLoaded;
	SizeType _savedSampleCount;

	// Data buffering
	unsigned char* _fileBuffer;
	SizeType _bufferSize;
	SizeType _bufferPosOffset;
	SizeType __bytesRemainingInBuffer;
};

} // Close namespace Stream
#include "WAVFile.inl"
#endif
