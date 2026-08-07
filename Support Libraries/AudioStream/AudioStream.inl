//----------------------------------------------------------------------------------------------------------------------
// Structures
//----------------------------------------------------------------------------------------------------------------------
struct AudioStream::AudioBuffer
{
	AudioBuffer(unsigned int asampleCount)
	:buffer(asampleCount), playBuffer(false), bufferSentToAudioDevice(false)
	{ }

	std::vector<short> buffer;
#ifdef _WIN32
	WAVEHDR header;
#endif
	bool playBuffer;
	bool bufferSentToAudioDevice;
};
