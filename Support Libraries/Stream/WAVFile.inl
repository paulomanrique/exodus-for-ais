namespace Stream {

#ifndef _WIN32
//----------------------------------------------------------------------------------------------------------------------
// Portable RIFF helpers
//----------------------------------------------------------------------------------------------------------------------
inline FOURCC WAVFileFourCC(char byte0, char byte1, char byte2, char byte3)
{
	return (FOURCC)(unsigned char)byte0 |
		((FOURCC)(unsigned char)byte1 << 8) |
		((FOURCC)(unsigned char)byte2 << 16) |
		((FOURCC)(unsigned char)byte3 << 24);
}

//----------------------------------------------------------------------------------------------------------------------
inline bool WAVFileReadBytes(File& file, void* data, File::SizeType byteCount)
{
	return file.ReadData((unsigned char*)data, byteCount);
}

//----------------------------------------------------------------------------------------------------------------------
inline bool WAVFileWriteBytes(File& file, const void* data, File::SizeType byteCount)
{
	return file.WriteData((const unsigned char*)data, byteCount);
}

//----------------------------------------------------------------------------------------------------------------------
inline bool WAVFileReadWORD(File& file, WORD& data)
{
	unsigned char bytes[2];
	if (!WAVFileReadBytes(file, bytes, sizeof(bytes)))
	{
		return false;
	}
	data = (WORD)bytes[0] | ((WORD)bytes[1] << 8);
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
inline bool WAVFileReadDWORD(File& file, DWORD& data)
{
	unsigned char bytes[4];
	if (!WAVFileReadBytes(file, bytes, sizeof(bytes)))
	{
		return false;
	}
	data = (DWORD)bytes[0] |
		((DWORD)bytes[1] << 8) |
		((DWORD)bytes[2] << 16) |
		((DWORD)bytes[3] << 24);
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
inline bool WAVFileWriteWORD(File& file, WORD data)
{
	const unsigned char bytes[2] = {
		(unsigned char)data,
		(unsigned char)(data >> 8)
	};
	return WAVFileWriteBytes(file, bytes, sizeof(bytes));
}

//----------------------------------------------------------------------------------------------------------------------
inline bool WAVFileWriteDWORD(File& file, DWORD data)
{
	const unsigned char bytes[4] = {
		(unsigned char)data,
		(unsigned char)(data >> 8),
		(unsigned char)(data >> 16),
		(unsigned char)(data >> 24)
	};
	return WAVFileWriteBytes(file, bytes, sizeof(bytes));
}
#endif

//----------------------------------------------------------------------------------------------------------------------
// Enumerations
//----------------------------------------------------------------------------------------------------------------------
enum class WAVFile::OpenMode
{
	ReadOnly,
	WriteOnly,
	ReadAndWrite
};

//----------------------------------------------------------------------------------------------------------------------
enum class WAVFile::CreateMode
{
	Open,       // Open an existing file. Fails if the file doesn't exist.
	Create,     // Create a new file. Truncates the file if it exists.
	CreateNew,  // Create a new file. Fails if the file already exists.
	Overwrite   // The file must exist, and will be truncated.
};

//----------------------------------------------------------------------------------------------------------------------
// Constructors
//----------------------------------------------------------------------------------------------------------------------
WAVFile::WAVFile()
:
_fileOpen(false),
#ifndef _WIN32
_dataBytesRemaining(0), _updateChunkSizesOnClose(false),
#endif
_waveHeaderLoaded(false), _savedSampleCount(0), _fileBuffer(0), _bufferSize(0)
{
	SetByteOrder(ByteOrder::LittleEndian);
}

//----------------------------------------------------------------------------------------------------------------------
// Data format
//----------------------------------------------------------------------------------------------------------------------
bool WAVFile::GetDataFormat(unsigned int& channelCount, unsigned int& bitsPerSample, unsigned int& samplesPerSec) const
{
	// Ensure that the wave header has been populated
	if (!_waveHeaderLoaded)
	{
		return false;
	}

	// Read the WAVEFORMATEX header structure
	channelCount = (unsigned int)_waveHeader.nChannels;
	samplesPerSec = (unsigned int)_waveHeader.nSamplesPerSec;
	bitsPerSample = (unsigned int)_waveHeader.wBitsPerSample;

	return true;
}

//----------------------------------------------------------------------------------------------------------------------
void WAVFile::SetDataFormat(unsigned int channelCount, unsigned int bitsPerSample, unsigned int samplesPerSec)
{
	// Build the WAVEFORMATEX header structure
	_waveHeader.wFormatTag = WAVE_FORMAT_PCM;
	_waveHeader.nChannels = (WORD)channelCount;
	_waveHeader.nSamplesPerSec = (DWORD)samplesPerSec;
	_waveHeader.nBlockAlign = (WORD)((channelCount * bitsPerSample) / 8);
	_waveHeader.nAvgBytesPerSec = (DWORD)(samplesPerSec * _waveHeader.nBlockAlign);
	_waveHeader.wBitsPerSample = (WORD)bitsPerSample;
	_waveHeader.cbSize = 0;

	// Flag that the wave header has been populated
	_waveHeaderLoaded = true;
}

//----------------------------------------------------------------------------------------------------------------------
WAVFile::SizeType WAVFile::GetSavedSampleCount() const
{
	return _savedSampleCount;
}

//----------------------------------------------------------------------------------------------------------------------
// File binding
//----------------------------------------------------------------------------------------------------------------------
bool WAVFile::Open(const std::wstring& filename, OpenMode openMode, CreateMode createMode, SizeType bufferSize)
{
	// If a file handle is currently open, close it.
	if (IsOpen())
	{
		Close();
	}
	_savedSampleCount = 0;

#ifdef _WIN32
	// Build our parameters for CreateFile
	DWORD shareMode;
	DWORD desiredAccess;
	DWORD creationDisposition;

	// Process the openMode parameter
	switch (openMode)
	{
	case OpenMode::ReadOnly:
		desiredAccess = GENERIC_READ;
		shareMode = FILE_SHARE_READ;
		break;
	case OpenMode::WriteOnly:
		desiredAccess = GENERIC_WRITE;
		shareMode = 0;
		break;
	case OpenMode::ReadAndWrite:
		desiredAccess = GENERIC_READ | GENERIC_WRITE;
		shareMode = 0;
		break;
	default:
		return false;
	}

	// Process the createMode parameter
	bool openExistingFile = false;
	switch (createMode)
	{
	case CreateMode::Open: // Open an existing file. Fails if the file doesn't exist.
		openExistingFile = true;
		creationDisposition = OPEN_EXISTING;
		break;
	case CreateMode::Create: // Create a new file. Truncates the file if it exists.
		creationDisposition = CREATE_ALWAYS;
		break;
	case CreateMode::CreateNew: // Create a new file. Fails if the file already exists.
		creationDisposition = CREATE_NEW;
		break;
	case CreateMode::Overwrite: // The file must exist, and will be truncated.
		creationDisposition = TRUNCATE_EXISTING;
		break;
	default:
		return false;
	}

	// Open the target file directly using CreateFile. We do this because the mmioOpen
	// method can only handle paths up to 128 characters, and breaks if any element of the
	// path contains a plus ('+') character, due to the possibility of extra parameters
	// being encoded into the file path.
	HANDLE fileHandle = CreateFile(filename.c_str(), desiredAccess, shareMode, NULL, creationDisposition, 0, NULL);
	if (fileHandle == INVALID_HANDLE_VALUE)
	{
		return false;
	}

	// Create and initialize the MMIOINFO structure, passing in the already open native
	// file handle for the target.
	MMIOINFO mmioInfo;
	std::memset(&mmioInfo, 0, sizeof(mmioInfo));
	mmioInfo.fccIOProc = FOURCC_DOS;
	mmioInfo.adwInfo[0] = (DWORD)HandleToLong(fileHandle);

	// Open an MMIO file handle for the target file we've already loaded
	_mmioHandle = mmioOpen(NULL, &mmioInfo, 0);
	if (_mmioHandle == NULL)
	{
		return false;
	}

	// Either read or write the management structures in the target file, depending on
	// whether we're opening an existing file or creating a new file.
	if (openExistingFile)
	{
		// Attempt to load the RIFF chunk as a WAVE type
		std::memset(&_riffChunk, 0, sizeof(_riffChunk));
		_riffChunk.fccType = mmioFOURCC('W', 'A', 'V', 'E');
		MMRESULT mmioDescendReturn = mmioDescend(_mmioHandle, &_riffChunk, NULL, MMIO_FINDRIFF);
		if (mmioDescendReturn != MMSYSERR_NOERROR)
		{
			mmioClose(_mmioHandle, 0);
			return false;
		}

		// Attempt to locate the format chunk
		std::memset(&_fmtChunk, 0, sizeof(_fmtChunk));
		_fmtChunk.ckid = mmioFOURCC('f', 'm', 't', ' ');
		mmioDescendReturn = mmioDescend(_mmioHandle, &_fmtChunk, &_riffChunk, MMIO_FINDCHUNK);
		if (mmioDescendReturn != MMSYSERR_NOERROR)
		{
			mmioClose(_mmioHandle, 0);
			return false;
		}

		// Ensure the format chunk is large enough to hold our required parameters
		unsigned int waveHeaderSize = sizeof(_waveHeader.wFormatTag) + sizeof(_waveHeader.nChannels) + sizeof(_waveHeader.nSamplesPerSec) + sizeof(_waveHeader.nBlockAlign) + sizeof(_waveHeader.nAvgBytesPerSec) + sizeof(_waveHeader.wBitsPerSample);
		if (_fmtChunk.cksize < (DWORD)waveHeaderSize)
		{
			mmioClose(_mmioHandle, 0);
			return false;
		}

		// Read the parameters from the format chunk
		LONG mmioReadReturn;
		bool mmioReadSucceeded = true;
		mmioReadReturn = mmioRead(_mmioHandle, (char*)&_waveHeader.wFormatTag, sizeof(_waveHeader.wFormatTag));
		mmioReadSucceeded &= (mmioReadReturn != -1);
		mmioReadReturn = mmioRead(_mmioHandle, (char*)&_waveHeader.nChannels, sizeof(_waveHeader.nChannels));
		mmioReadSucceeded &= (mmioReadReturn != -1);
		mmioReadReturn = mmioRead(_mmioHandle, (char*)&_waveHeader.nSamplesPerSec, sizeof(_waveHeader.nSamplesPerSec));
		mmioReadSucceeded &= (mmioReadReturn != -1);
		mmioReadReturn = mmioRead(_mmioHandle, (char*)&_waveHeader.nAvgBytesPerSec, sizeof(_waveHeader.nAvgBytesPerSec));
		mmioReadSucceeded &= (mmioReadReturn != -1);
		mmioReadReturn = mmioRead(_mmioHandle, (char*)&_waveHeader.nBlockAlign, sizeof(_waveHeader.nBlockAlign));
		mmioReadSucceeded &= (mmioReadReturn != -1);
		mmioReadReturn = mmioRead(_mmioHandle, (char*)&_waveHeader.wBitsPerSample, sizeof(_waveHeader.wBitsPerSample));
		mmioReadSucceeded &= (mmioReadReturn != -1);
		_waveHeader.cbSize = 0;
		if (!mmioReadSucceeded)
		{
			mmioClose(_mmioHandle, 0);
			return false;
		}

		// Since we've now read the contents of the wave header, flag that the wave header
		// has been loaded.
		_waveHeaderLoaded = true;

		// Ascend out of the format chunk
		MMRESULT mmioAscendReturn;
		mmioAscendReturn = mmioAscend(_mmioHandle, &_fmtChunk, 0);
		if (mmioAscendReturn != MMSYSERR_NOERROR)
		{
			mmioClose(_mmioHandle, 0);
			return false;
		}

		// Attempt to locate the data chunk
		std::memset(&_dataChunk, 0, sizeof(_dataChunk));
		_dataChunk.ckid = mmioFOURCC('d', 'a', 't', 'a');
		mmioDescendReturn = mmioDescend(_mmioHandle, &_dataChunk, &_riffChunk, MMIO_FINDCHUNK);
		if (mmioDescendReturn != MMSYSERR_NOERROR)
		{
			mmioClose(_mmioHandle, 0);
			return false;
		}

		// Calculate the number of whole samples which are recorded as present in the data
		// segment
		_savedSampleCount = (_dataChunk.cksize / _waveHeader.nBlockAlign);
	}
	else
	{
		// Ensure that the wave header has been loaded
		if (!_waveHeaderLoaded)
		{
			mmioClose(_mmioHandle, 0);
			return false;
		}

		// Write the WAVE chunk header
		std::memset(&_riffChunk, 0, sizeof(_riffChunk));
		_riffChunk.fccType = mmioFOURCC('W', 'A', 'V', 'E');
		MMRESULT mmioCreateChunkReturn;
		mmioCreateChunkReturn = mmioCreateChunk(_mmioHandle, &_riffChunk, MMIO_CREATERIFF);
		if (mmioCreateChunkReturn != MMSYSERR_NOERROR)
		{
			mmioClose(_mmioHandle, 0);
			return false;
		}

		// Write the format chunk header
		std::memset(&_fmtChunk, 0, sizeof(_fmtChunk));
		_fmtChunk.ckid = mmioFOURCC('f', 'm', 't', ' ');
		mmioCreateChunkReturn = mmioCreateChunk(_mmioHandle, &_fmtChunk, 0);
		if (mmioCreateChunkReturn != MMSYSERR_NOERROR)
		{
			mmioClose(_mmioHandle, 0);
			return false;
		}

		// Write the WAVEFORMATEX header to the format chunk data. Note that we have to
		// write out the members of the structure separately, since the cbSize member is
		// actually not part of the standard WAV file format chunk, but the WAVEFORMATEX
		// structure seems to be the most suitable structure to represent a WAV file format
		// chunk which has been provided in the API. We strip cbSize off here when writing
		// the members of this structure in order to output the correct format chunk.
		// Writing out the members separately also saves us having to worry about alignment
		// padding issues.
		LONG mmioWriteReturn;
		bool mmioWriteSucceeded = true;
		mmioWriteReturn = mmioWrite(_mmioHandle, (const char*)&_waveHeader.wFormatTag, sizeof(_waveHeader.wFormatTag));
		mmioWriteSucceeded &= (mmioWriteReturn != -1);
		mmioWriteReturn = mmioWrite(_mmioHandle, (const char*)&_waveHeader.nChannels, sizeof(_waveHeader.nChannels));
		mmioWriteSucceeded &= (mmioWriteReturn != -1);
		mmioWriteReturn = mmioWrite(_mmioHandle, (const char*)&_waveHeader.nSamplesPerSec, sizeof(_waveHeader.nSamplesPerSec));
		mmioWriteSucceeded &= (mmioWriteReturn != -1);
		mmioWriteReturn = mmioWrite(_mmioHandle, (const char*)&_waveHeader.nAvgBytesPerSec, sizeof(_waveHeader.nAvgBytesPerSec));
		mmioWriteSucceeded &= (mmioWriteReturn != -1);
		mmioWriteReturn = mmioWrite(_mmioHandle, (const char*)&_waveHeader.nBlockAlign, sizeof(_waveHeader.nBlockAlign));
		mmioWriteSucceeded &= (mmioWriteReturn != -1);
		mmioWriteReturn = mmioWrite(_mmioHandle, (const char*)&_waveHeader.wBitsPerSample, sizeof(_waveHeader.wBitsPerSample));
		mmioWriteSucceeded &= (mmioWriteReturn != -1);
		if (!mmioWriteSucceeded)
		{
			mmioClose(_mmioHandle, 0);
			return false;
		}

		// Ascend out of the format chunk
		MMRESULT mmioAscendReturn;
		mmioAscendReturn = mmioAscend(_mmioHandle, &_fmtChunk, 0);
		if (mmioAscendReturn != MMSYSERR_NOERROR)
		{
			mmioClose(_mmioHandle, 0);
			return false;
		}

		// Write the data chunk header
		std::memset(&_dataChunk, 0, sizeof(_dataChunk));
		_dataChunk.ckid = mmioFOURCC('d', 'a', 't', 'a');
		mmioCreateChunkReturn = mmioCreateChunk(_mmioHandle, &_dataChunk, 0);
		if (mmioCreateChunkReturn != MMSYSERR_NOERROR)
		{
			mmioClose(_mmioHandle, 0);
			return false;
		}
	}
#else
	File::OpenMode fileOpenMode;
	switch (openMode)
	{
	case OpenMode::ReadOnly:
		fileOpenMode = File::OpenMode::ReadOnly;
		break;
	case OpenMode::WriteOnly:
		fileOpenMode = File::OpenMode::WriteOnly;
		break;
	case OpenMode::ReadAndWrite:
		fileOpenMode = File::OpenMode::ReadAndWrite;
		break;
	default:
		return false;
	}

	bool openExistingFile = false;
	File::CreateMode fileCreateMode;
	switch (createMode)
	{
	case CreateMode::Open:
		openExistingFile = true;
		fileCreateMode = File::CreateMode::Open;
		break;
	case CreateMode::Create:
		fileCreateMode = File::CreateMode::Create;
		break;
	case CreateMode::CreateNew:
		fileCreateMode = File::CreateMode::CreateNew;
		break;
	case CreateMode::Overwrite:
		fileCreateMode = File::CreateMode::Overwrite;
		break;
	default:
		return false;
	}

	// WAVFile maintains its own data buffer, so keep the underlying File unbuffered.
	if (!_file.Open(filename, fileOpenMode, fileCreateMode, 0))
	{
		return false;
	}

	const FOURCC riffID = WAVFileFourCC('R', 'I', 'F', 'F');
	const FOURCC waveID = WAVFileFourCC('W', 'A', 'V', 'E');
	const FOURCC fmtID = WAVFileFourCC('f', 'm', 't', ' ');
	const FOURCC dataID = WAVFileFourCC('d', 'a', 't', 'a');

	if (openExistingFile)
	{
		FOURCC fileID;
		DWORD riffSize;
		FOURCC fileType;
		if (!WAVFileReadDWORD(_file, fileID) || !WAVFileReadDWORD(_file, riffSize) ||
			!WAVFileReadDWORD(_file, fileType) || (fileID != riffID) || (fileType != waveID))
		{
			_file.Close();
			return false;
		}

		_riffChunk = {};
		_riffChunk.ckid = fileID;
		_riffChunk.cksize = riffSize;
		_riffChunk.fccType = fileType;
		_riffChunk.dwDataOffset = 12;

		const SizeType fileSize = _file.Size();
		SizeType riffEnd = (SizeType)riffSize + 8;
		if (riffEnd > fileSize)
		{
			riffEnd = fileSize;
		}

		bool formatChunkFound = false;
		bool dataChunkFound = false;
		while (_file.GetStreamPos() + 8 <= riffEnd)
		{
			FOURCC chunkID;
			DWORD chunkSize;
			if (!WAVFileReadDWORD(_file, chunkID) || !WAVFileReadDWORD(_file, chunkSize))
			{
				break;
			}

			const SizeType chunkDataOffset = _file.GetStreamPos();
			if ((chunkDataOffset > riffEnd) || ((SizeType)chunkSize > (riffEnd - chunkDataOffset)))
			{
				break;
			}

			if ((chunkID == fmtID) && !formatChunkFound)
			{
				const unsigned int waveHeaderSize = sizeof(_waveHeader.wFormatTag) +
					sizeof(_waveHeader.nChannels) + sizeof(_waveHeader.nSamplesPerSec) +
					sizeof(_waveHeader.nAvgBytesPerSec) + sizeof(_waveHeader.nBlockAlign) +
					sizeof(_waveHeader.wBitsPerSample);
				if ((chunkSize < waveHeaderSize) ||
					!WAVFileReadWORD(_file, _waveHeader.wFormatTag) ||
					!WAVFileReadWORD(_file, _waveHeader.nChannels) ||
					!WAVFileReadDWORD(_file, _waveHeader.nSamplesPerSec) ||
					!WAVFileReadDWORD(_file, _waveHeader.nAvgBytesPerSec) ||
					!WAVFileReadWORD(_file, _waveHeader.nBlockAlign) ||
					!WAVFileReadWORD(_file, _waveHeader.wBitsPerSample))
				{
					break;
				}
				_waveHeader.cbSize = 0;
				_fmtChunk = {};
				_fmtChunk.ckid = chunkID;
				_fmtChunk.cksize = chunkSize;
				_fmtChunk.dwDataOffset = (DWORD)chunkDataOffset;
				formatChunkFound = true;
			}
			else if ((chunkID == dataID) && !dataChunkFound)
			{
				_dataChunk = {};
				_dataChunk.ckid = chunkID;
				_dataChunk.cksize = chunkSize;
				_dataChunk.dwDataOffset = (DWORD)chunkDataOffset;
				dataChunkFound = true;
			}

			if (formatChunkFound && dataChunkFound)
			{
				break;
			}

			_file.SetStreamPos(chunkDataOffset + chunkSize + (chunkSize & 1));
		}

		if (!formatChunkFound || !dataChunkFound || (_waveHeader.nBlockAlign == 0))
		{
			_file.Close();
			return false;
		}

		_waveHeaderLoaded = true;
		_savedSampleCount = (_dataChunk.cksize / _waveHeader.nBlockAlign);
		_dataBytesRemaining = _dataChunk.cksize;
		_file.SetStreamPos(_dataChunk.dwDataOffset);
		_updateChunkSizesOnClose = false;
	}
	else
	{
		if (!_waveHeaderLoaded)
		{
			_file.Close();
			return false;
		}

		_riffChunk = {};
		_riffChunk.ckid = riffID;
		_riffChunk.fccType = waveID;
		_riffChunk.dwDataOffset = 12;
		_fmtChunk = {};
		_fmtChunk.ckid = fmtID;
		_fmtChunk.cksize = 16;
		_fmtChunk.dwDataOffset = 20;
		_dataChunk = {};
		_dataChunk.ckid = dataID;

		bool writeSucceeded = true;
		writeSucceeded &= WAVFileWriteDWORD(_file, riffID);
		writeSucceeded &= WAVFileWriteDWORD(_file, 0);
		writeSucceeded &= WAVFileWriteDWORD(_file, waveID);
		writeSucceeded &= WAVFileWriteDWORD(_file, fmtID);
		writeSucceeded &= WAVFileWriteDWORD(_file, _fmtChunk.cksize);
		writeSucceeded &= WAVFileWriteWORD(_file, _waveHeader.wFormatTag);
		writeSucceeded &= WAVFileWriteWORD(_file, _waveHeader.nChannels);
		writeSucceeded &= WAVFileWriteDWORD(_file, _waveHeader.nSamplesPerSec);
		writeSucceeded &= WAVFileWriteDWORD(_file, _waveHeader.nAvgBytesPerSec);
		writeSucceeded &= WAVFileWriteWORD(_file, _waveHeader.nBlockAlign);
		writeSucceeded &= WAVFileWriteWORD(_file, _waveHeader.wBitsPerSample);
		writeSucceeded &= WAVFileWriteDWORD(_file, dataID);
		writeSucceeded &= WAVFileWriteDWORD(_file, 0);
		if (!writeSucceeded)
		{
			_file.Close();
			return false;
		}

		_dataChunk.dwDataOffset = (DWORD)_file.GetStreamPos();
		_dataBytesRemaining = 0;
		_updateChunkSizesOnClose = true;
	}
#endif

	// Initialize the buffer for the file
	if (_bufferSize != bufferSize)
	{
		_bufferSize = bufferSize;
		delete[] _fileBuffer;
		_fileBuffer = new unsigned char[(size_t)_bufferSize];
	}
	_bufferPosOffset = 0;
	__bytesRemainingInBuffer = _bufferSize;

	// Flag that a file is open, and return true.
	_fileOpen = true;
	return true;
}

//----------------------------------------------------------------------------------------------------------------------
void WAVFile::Close()
{
	if (_fileOpen)
	{
		// Write any buffered contents to the file
		EmptyDataBuffer();

		// Flag that a file is no longer open
		_fileOpen = false;

#ifdef _WIN32
		// Ascend out of the data chunk
		mmioAscend(_mmioHandle, &_dataChunk, 0);

		// Ascend out of the WAVE chunk
		mmioAscend(_mmioHandle, &_riffChunk, 0);

		// Close the MMIO file handle
		mmioClose(_mmioHandle, 0);
#else
		if (_updateChunkSizesOnClose)
		{
			const SizeType dataSize = _file.GetStreamPos() - _dataChunk.dwDataOffset;
			if ((dataSize & 1) != 0)
			{
				const unsigned char paddingByte = 0;
				WAVFileWriteBytes(_file, &paddingByte, sizeof(paddingByte));
			}

			const SizeType fileSize = _file.GetStreamPos();
			_dataChunk.cksize = (DWORD)dataSize;
			_riffChunk.cksize = (DWORD)(fileSize - 8);
			_file.SetStreamPos(_dataChunk.dwDataOffset - sizeof(DWORD));
			WAVFileWriteDWORD(_file, _dataChunk.cksize);
			_file.SetStreamPos(sizeof(FOURCC));
			WAVFileWriteDWORD(_file, _riffChunk.cksize);
		}
		_file.Close();
		_updateChunkSizesOnClose = false;
#endif
	}
}

//----------------------------------------------------------------------------------------------------------------------
bool WAVFile::IsOpen() const
{
	return _fileOpen;
}

//----------------------------------------------------------------------------------------------------------------------
// Internal read/write functions
//----------------------------------------------------------------------------------------------------------------------
bool WAVFile::ReadBinary(void* rawData, SizeType bytesToRead)
{
	if (!_fileOpen)
	{
		return false;
	}

	// Write any buffered contents to the file
	bool result = true;
	result &= EmptyDataBuffer();

	// Perform the read
#ifdef _WIN32
	LONG mmioReadReturn = mmioRead(_mmioHandle, (char*)rawData, (LONG)bytesToRead);

	// Flag that the read operation was successful if no error was returned, and we read
	// the same number of bytes that were requested.
	result &= (mmioReadReturn != -1) && (mmioReadReturn == (LONG)bytesToRead);
#else
	if (bytesToRead > _dataBytesRemaining)
	{
		return false;
	}
	result &= WAVFileReadBytes(_file, rawData, bytesToRead);
	if (result)
	{
		_dataBytesRemaining -= bytesToRead;
	}
#endif

	// Return the result of the operation
	return result;
}

//----------------------------------------------------------------------------------------------------------------------
bool WAVFile::WriteBinary(const void* rawData, SizeType bytesToWrite)
{
	// Ensure that a file is currently open
	if (!_fileOpen)
	{
		return false;
	}

	// Perform the write operation to the file
	bool result = true;
	if (bytesToWrite > _bufferSize)
	{
		// If the size of the operation exceeds the maximum data buffer size for the file,
		// empty any current contents from the buffer, and perform the operation
		// unbuffered.
		result &= EmptyDataBuffer();
		result &= WriteBinaryUnbuffered(rawData, bytesToWrite);
	}
	else
	{
		// If the size of the operation can fit within the data buffer, perform the
		// operation using the data buffer.
		const unsigned char* rawDataAsCharArray = (const unsigned char*)rawData;

		// Write data to the buffer
		SizeType bytesToWriteToBuffer = 0;
		bytesToWriteToBuffer = (bytesToWrite <= __bytesRemainingInBuffer)? bytesToWrite: __bytesRemainingInBuffer;
		memcpy((void*)(_fileBuffer + _bufferPosOffset), (const void*)rawDataAsCharArray, (size_t)bytesToWriteToBuffer);
		_bufferPosOffset += bytesToWriteToBuffer;
		__bytesRemainingInBuffer -= bytesToWriteToBuffer;

		// Reload the data buffer if necessary, and write any remaining data to be written
		// to the buffer.
		SizeType bytesRemainingToWrite = bytesToWrite - bytesToWriteToBuffer;
		if (bytesRemainingToWrite > 0)
		{
			// Set the data buffer to write mode
			result &= EmptyDataBuffer();

			// Write the data to the buffer
			memcpy((void*)(_fileBuffer + _bufferPosOffset), (const void*)(rawDataAsCharArray + bytesToWriteToBuffer), (size_t)bytesRemainingToWrite);
			_bufferPosOffset += bytesRemainingToWrite;
			__bytesRemainingInBuffer -= bytesRemainingToWrite;
		}
	}

	return result;
}

//----------------------------------------------------------------------------------------------------------------------
bool WAVFile::WriteBinaryUnbuffered(const void* rawData, SizeType bytesToWrite)
{
	if (!_fileOpen)
	{
		return false;
	}

	// Perform the write
#ifdef _WIN32
	LONG mmioWriteReturn = mmioWrite(_mmioHandle, (const char*)rawData, (LONG)bytesToWrite);

	// Return true if the write was successful, and we wrote the same number of bytes that
	// were supplied.
	return (mmioWriteReturn != -1) && (mmioWriteReturn == (LONG)bytesToWrite);
#else
	return WAVFileWriteBytes(_file, rawData, bytesToWrite);
#endif
}

//----------------------------------------------------------------------------------------------------------------------
// Data buffer functions
//----------------------------------------------------------------------------------------------------------------------
bool WAVFile::EmptyDataBuffer()
{
	bool result = true;

	// If the buffer contains written data, write the buffer contents to the file.
	if (_bufferPosOffset > 0)
	{
		result &= WriteBinaryUnbuffered((void*)_fileBuffer, _bufferPosOffset);
	}

	// Reset the buffer position back to the start
	_bufferPosOffset = 0;
	__bytesRemainingInBuffer = _bufferSize;

	return result;
}

} // Close namespace Stream
