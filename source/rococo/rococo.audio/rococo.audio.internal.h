// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Internal to rococo.audio: helpers that are split out of the decoders so that rococo.audio.tests.cpp can exercise them without an audio device

#include <rococo.types.h>
#include <rococo.audio.h>
#include <stddef.h>
#include <vector>

namespace Rococo::Audio::Internal
{
	// The allocator family handed to libogg/libvorbis by OggSetAllocators. Blocks from one family must only be passed to the same family
	void* OggAlloc(size_t nBytes);
	void* OggCalloc(size_t nItems, size_t sizeofEachItem);
	void* OggRealloc(void* existingBuffer, size_t nBytes);
	void OggFree(void* buffer);

	// A source of decoded 16-bit PCM, such as ov_read. Returns the number of bytes written to [buffer], 0 at the end of the stream, or a negative error code
	ROCOCO_INTERFACE IPCMChunkSource
	{
		virtual int ReadChunk(char* buffer, int capacity) = 0;
	};

	// Reads [source] to its end into [scratchBuffer], repeating each 16-bit sample [scaleFactor] times (1, 2 or 4) to bring 22.05 kHz or 11.025 kHz up to 44.1 kHz.
	// Returns the number of bytes written to the scratch buffer. Throws on a decoder error
	uint32 DecodeAndExpandPCM16(IPCMChunkSource& source, size_t scaleFactor, std::vector<uint8>& scratchBuffer, OUT int32& resizeCount);

	// Decides what the music decoder hands the streamer after IMFTransform::ProcessOutput. [outputFailed] is FAILED(hr) and [endOfStream] is (hr == MF_E_TRANSFORM_NEED_MORE_INPUT).
	// [pcm]/[pcmBytes] is the decoder's output buffer, only valid when [outputFailed] is false. Fills [output] with nSamples samples and returns the number of real samples.
	uint32 CopyDecoderOutput(bool outputFailed, bool endOfStream, const uint8* pcm, uint32 pcmBytes, StereoSample_INT16* output, uint32 nSamples, OUT STREAM_STATE& state);

	struct MP3StreamFormat
	{
		uint32 sampleRate;
		uint32 nChannels;
	};

	// Finds the first MPEG audio frame in [data] (skipping an ID3v2 tag) and reads its sample rate and channel count
	[[nodiscard]] bool TryGetMP3Format(const uint8* data, size_t length, OUT MP3StreamFormat& format);

	// Throws a readable error if the MP3 in [data] is not [requiredSampleRate] Hz with [requiredChannels] channels. [user] names the decoder in the message
	void ValidateMP3Format(cstr path, const uint8* data, size_t length, uint32 requiredSampleRate, uint32 requiredChannels, cstr user);
}
