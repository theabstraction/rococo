// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Self tests for rococo.audio, run by rococo.audio.test.exe -unit-tests. Most need no audio device: the concert is driven through fake voices,
// and the decoders' arithmetic is reached through the helpers in rococo.audio.internal.h

#include <rococo.types.h>
#include <rococo.os.win32.global-ns.h>
#include <rococo.audio.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.strings.h>
#include "rococo.audio.internal.h"

#include <atomic>
#include <stdio.h>
#include <string.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Audio;
using namespace Rococo::Audio::Internal;

namespace Rococo::Audio
{
	ILoaderSupervisor* CreateSingleThreadedOggVorbisLoader(IAudioInstallationSupervisor& installation, uint32 nChannels);
}

namespace AudioTests
{
	int32 failureCount = 0;
	int32 checkFailuresInTest = 0;

	void Fail(cstr file, int line, cstr expression)
	{
		printf("    CHECK FAILED %s(%d): %s\n", file, line, expression);
		fflush(stdout);
		checkFailuresInTest++;
	}

#define AUDIO_CHECK(x) if (!(x)) { AudioTests::Fail(__FILE__, __LINE__, #x); }

	typedef void (*FN_TEST)(IAudioInstallationSupervisor& installation);

	cstr testFilter = nullptr;

	void Run(cstr name, FN_TEST fn, IAudioInstallationSupervisor& installation)
	{
		if (testFilter && strstr(name, testFilter) == nullptr)
		{
			return;
		}

		checkFailuresInTest = 0;
		printf("[ RUN    ] %s\n", name);
		fflush(stdout);

		try
		{
			fn(installation);
		}
		catch (IException& ex)
		{
			printf("    EXCEPTION: %s (code %d)\n", ex.Message(), ex.ErrorCode());
			checkFailuresInTest++;
		}

		if (checkFailuresInTest > 0)
		{
			failureCount++;
			printf("[ FAILED ] %s\n", name);
		}
		else
		{
			printf("[     OK ] %s\n", name);
		}

		fflush(stdout);
	}

	template<class PREDICATE> bool WaitFor(PREDICATE predicate, uint32 timeoutMS = 3000)
	{
		for (uint32 elapsed = 0; elapsed < timeoutMS; elapsed++)
		{
			if (predicate()) return true;
			Sleep(1);
		}

		return predicate();
	}

	///////////////////////////////// Memory /////////////////////////////////

	void ReallocGrowKeepsContents(IAudioInstallationSupervisor&)
	{
		uint8* p = (uint8*)OggAlloc(16);
		AUDIO_CHECK(p != nullptr);
		if (!p) return;
		for (int i = 0; i < 16; i++) p[i] = (uint8)(i + 1);

		uint8* q = (uint8*)OggRealloc(p, 4096);
		AUDIO_CHECK(q != nullptr);
		if (!q) return;
		for (int i = 0; i < 16; i++) AUDIO_CHECK(q[i] == (uint8)(i + 1));
		OggFree(q);
	}

	void ReallocShrinkKeepsPrefix(IAudioInstallationSupervisor&)
	{
		uint8* p = (uint8*)OggAlloc(256);
		AUDIO_CHECK(p != nullptr);
		if (!p) return;
		for (int i = 0; i < 256; i++) p[i] = (uint8)i;

		uint8* q = (uint8*)OggRealloc(p, 8);
		AUDIO_CHECK(q != nullptr);
		if (!q) return;
		for (int i = 0; i < 8; i++) AUDIO_CHECK(q[i] == (uint8)i);
		OggFree(q);
	}

	void ReallocOfNullAllocates(IAudioInstallationSupervisor&)
	{
		uint8* p = (uint8*)OggRealloc(nullptr, 64);
		AUDIO_CHECK(p != nullptr);
		if (p) memset(p, 0xAB, 64);
		OggFree(p);
	}

	// No C++ objects with destructors may live in a function that uses __try
	int TryRealloc(void* existingBuffer, size_t nBytes, void** result)
	{
		__try
		{
			*result = OggRealloc(existingBuffer, nBytes);
			return 0;
		}
		__except (EXCEPTION_EXECUTE_HANDLER)
		{
			return 1;
		}
	}

	void ReallocGrowDoesNotReadPastTheOldBlock(IAudioInstallationSupervisor&)
	{
		// Growing a 16 byte block to 256MB must copy 16 bytes, not 256MB. Copying the new size runs off the end of the heap and faults
		uint8* p = (uint8*)OggAlloc(16);
		AUDIO_CHECK(p != nullptr);
		if (!p) return;
		memset(p, 0x5A, 16);

		void* q = nullptr;
		int faulted = TryRealloc(p, 256 * 1024 * 1024, &q);
		AUDIO_CHECK(faulted == 0);
		if (faulted == 0 && q)
		{
			AUDIO_CHECK(((uint8*)q)[15] == 0x5A);
			OggFree(q);
		}
	}

	void CallocOverflowReturnsNull(IAudioInstallationSupervisor&)
	{
		// (2^63 + 1) * 2 wraps to 2 bytes in 64-bit size_t arithmetic
		void* p = OggCalloc(0x8000000000000001ULL, 2);
		AUDIO_CHECK(p == nullptr);
		if (p) OggFree(p);

		uint8* q = (uint8*)OggCalloc(16, 4);
		AUDIO_CHECK(q != nullptr);
		if (q)
		{
			bool allZero = true;
			for (int i = 0; i < 64; i++) if (q[i] != 0) allZero = false;
			AUDIO_CHECK(allZero);
			OggFree(q);
		}
	}

	///////////////////////////////// Ogg PCM expansion /////////////////////////////////

	struct ScriptedChunkSource : IPCMChunkSource
	{
		std::vector<int16> samples; // samples handed out in order
		size_t readPos = 0;
		int maxBytesPerChunk = 100; // smaller than the decoder's 512 byte chunk, so several reads are needed
		int errorAfterReads = -1; // if >= 0, return errorCode on that read
		int errorCode = 0;
		int reads = 0;

		int ReadChunk(char* buffer, int capacity) override
		{
			if (errorAfterReads >= 0 && reads == errorAfterReads)
			{
				reads++;
				return errorCode;
			}

			reads++;

			int nBytes = capacity < maxBytesPerChunk ? capacity : maxBytesPerChunk;
			nBytes &= ~1;
			size_t samplesLeft = samples.size() - readPos;
			size_t nSamples = nBytes / 2;
			if (nSamples > samplesLeft) nSamples = samplesLeft;
			memcpy(buffer, samples.data() + readPos, nSamples * 2);
			readPos += nSamples;
			return (int)(nSamples * 2);
		}
	};

	void ExpandCheck(size_t scaleFactor)
	{
		ScriptedChunkSource src;
		for (int i = 0; i < 1000; i++) src.samples.push_back((int16)(i * 7 - 3000));

		std::vector<uint8> scratch;
		int32 resizeCount = 0;
		uint32 nBytes = DecodeAndExpandPCM16(src, scaleFactor, scratch, OUT resizeCount);

		AUDIO_CHECK(nBytes == 1000 * 2 * scaleFactor);
		AUDIO_CHECK(scratch.size() >= nBytes);
		if (nBytes != 1000 * 2 * scaleFactor || scratch.size() < nBytes) return;

		const int16* out = (const int16*)scratch.data();
		bool match = true;
		for (size_t i = 0; i < 1000 * scaleFactor; i++)
		{
			if (out[i] != (int16)((i / scaleFactor) * 7 - 3000))
			{
				match = false;
				printf("    first mismatch at output sample %llu\n", (unsigned long long) i);
				break;
			}
		}
		AUDIO_CHECK(match);
	}

	void ExpandScale1CopiesEverySample(IAudioInstallationSupervisor&)
	{
		ExpandCheck(1);
	}

	void ExpandScale2DoublesEverySample(IAudioInstallationSupervisor&)
	{
		ExpandCheck(2);
	}

	void ExpandScale4QuadruplesEverySample(IAudioInstallationSupervisor&)
	{
		ExpandCheck(4);
	}

	void ExpandThrowsOnDecoderError(IAudioInstallationSupervisor&)
	{
		for (size_t scale : { (size_t)1, (size_t)4 })
		{
			ScriptedChunkSource src;
			for (int i = 0; i < 1000; i++) src.samples.push_back((int16)i);
			src.errorAfterReads = 3;
			src.errorCode = -128; // OV_EREAD: even, so it passes the odd byte count check

			std::vector<uint8> scratch;
			int32 resizeCount = 0;
			bool threw = false;
			uint32 nBytes = 0;
			try
			{
				nBytes = DecodeAndExpandPCM16(src, scale, scratch, OUT resizeCount);
			}
			catch (IException&)
			{
				threw = true;
			}

			AUDIO_CHECK(threw);
			if (!threw) printf("    scale %llu: returned %u bytes\n", (unsigned long long) scale, nBytes);
		}
	}

	///////////////////////////////// Loading content /////////////////////////////////

	struct FakeSample : IAudioSample
	{
		IdSample id;
		cstr name = "fake";
		std::atomic<bool> loaded = false;
		uint32 nSamples = 0;
		std::atomic<uint32> lastStartAt = 0xFFFFFFFF;
		std::atomic<uint32> readCount = 0;

		FakeSample(IdSample _id, uint32 _nSamples, bool isLoaded): id(_id), nSamples(_nSamples)
		{
			loaded = isLoaded;
		}

		IdSample Id() const override { return id; }
		cstr Name() const override { return name; }
		bool IsLoaded() const override { return loaded; }

		uint32 ReadSamples(int16* outputBuffer, uint32 capacity, uint32 startAt) override
		{
			lastStartAt = startAt;
			readCount++;
			if (startAt >= nSamples) return 0;
			uint32 n = nSamples - startAt;
			if (n > capacity) n = capacity;
			for (uint32 i = 0; i < n; i++) outputBuffer[i] = (int16)(startAt + i);
			return n;
		}
	};

	struct RecordingEvents : IAudioSampleEvents
	{
		std::atomic<int32> loadedCount = 0;
		std::atomic<int32> badCount = 0;
		char lastReason[512] = { 0 };

		void OnSampleLoaded(IAudioSample&) override
		{
			loadedCount++;
		}

		void MarkBadSample(IAudioSample&, cstr reason) override
		{
			Strings::CopyString(lastReason, sizeof(lastReason), reason);
			badCount++;
		}
	};

	struct BufferManager : IPCMAudioBufferManager
	{
		AutoFree<IExpandingBuffer> buffer;
		AudioBufferDescriptor descriptor = { 0,0 };

		BufferManager() : buffer(CreateExpandingBuffer(0))
		{
		}

		bool Accept(const AudioBufferDescriptor& d) override
		{
			descriptor = d;
			return d.bitsPerChannel == 16 && (d.nChannels == 1 || d.nChannels == 2);
		}

		IExpandingBuffer& PCMBuffer() override
		{
			return *buffer;
		}

		void Finalize(const PCMAudioLoadingMetrics&) override
		{
		}
	};

	void OggGlockDecodesToItsFullLength(IAudioInstallationSupervisor& installation)
	{
		// glock.ogg is 11025 Hz mono with 17280 samples (ffprobe), so at 44.1 kHz it has 4 x 17280 samples of 2 bytes
		AutoFree<ILoaderSupervisor> loader = CreateSingleThreadedOggVorbisLoader(installation, 1);
		FakeSample sample(IdSample(1), 0, false);
		RecordingEvents events;
		BufferManager manager;

		uint32 nBytes = loader->DecodeAudio("!sounds/glock.ogg", sample, events, manager);
		printf("    decoded %u bytes, expected %u\n", nBytes, 17280 * 4 * 2);
		AUDIO_CHECK(events.badCount == 0);
		AUDIO_CHECK(nBytes == 17280 * 4 * 2);
		AUDIO_CHECK(manager.buffer->Length() == nBytes);

		if (nBytes == 17280 * 4 * 2)
		{
			// every source sample appears four times in a row
			const int16* pcm = (const int16*)manager.buffer->GetData();
			bool quads = true;
			for (uint32 i = 0; i < 17280 * 4; i += 4)
			{
				if (pcm[i] != pcm[i + 1] || pcm[i] != pcm[i + 2] || pcm[i] != pcm[i + 3])
				{
					quads = false;
					break;
				}
			}
			AUDIO_CHECK(quads);

			int32 peak = 0;
			for (uint32 i = 0; i < 17280 * 4; i++) { int32 v = pcm[i] < 0 ? -pcm[i] : pcm[i]; if (v > peak) peak = v; }
			AUDIO_CHECK(peak > 1000); // not silence
		}
	}

	void LoadFile(IAudioInstallationSupervisor& installation, cstr pingPath, std::vector<uint8>& data)
	{
		struct OnLoad : IO::ILoadEventsCallback
		{
			std::vector<uint8>& data;
			OnLoad(std::vector<uint8>& _data) : data(_data) {}

			void OnFileOpen(int64 fileLength) override
			{
				data.resize((size_t)fileLength);
			}

			void OnDataAvailable(IO::ILoadEventReader& reader) override
			{
				uint32 bytesRead = 0;
				reader.ReadData(data.data(), (uint32)data.size(), OUT bytesRead);
			}
		} cb(data);

		ErrorCode errorCode;
		if (!installation.TryLoadResource(pingPath, cb, OUT errorCode))
		{
			Throw(0, "Could not load %s", pingPath);
		}
	}

	///////////////////////////////// MP3 /////////////////////////////////

	void DecoderOutputAtEndOfStreamIsSilenceAndFinished(IAudioInstallationSupervisor&)
	{
		// The decoder buffer still holds the previous block when ProcessOutput reports MF_E_TRANSFORM_NEED_MORE_INPUT
		StereoSample_INT16 stale[64];
		for (int i = 0; i < 64; i++) stale[i] = { 1000, -1000 };

		StereoSample_INT16 output[64];
		STREAM_STATE state = STREAM_STATE_CONTINUE;
		uint32 n = CopyDecoderOutput(true, true, (const uint8*)stale, sizeof(stale), output, 64, OUT state);

		AUDIO_CHECK(n == 0);
		AUDIO_CHECK(state == STREAM_STATE_FINISHED);
		bool silent = true;
		for (int i = 0; i < 64; i++) if (output[i].left != 0 || output[i].right != 0) silent = false;
		AUDIO_CHECK(silent);
	}

	void DecoderOutputFailureIsSilenceAndError(IAudioInstallationSupervisor&)
	{
		StereoSample_INT16 stale[64];
		for (int i = 0; i < 64; i++) stale[i] = { 1000, -1000 };

		StereoSample_INT16 output[64];
		STREAM_STATE state = STREAM_STATE_CONTINUE;
		uint32 n = CopyDecoderOutput(true, false, (const uint8*)stale, sizeof(stale), output, 64, OUT state);

		AUDIO_CHECK(n == 0);
		AUDIO_CHECK(state == STREAM_STATE_ERROR);
		bool silent = true;
		for (int i = 0; i < 64; i++) if (output[i].left != 0 || output[i].right != 0) silent = false;
		AUDIO_CHECK(silent);
	}

	void DecoderOutputCopiesAndPadsAndClamps(IAudioInstallationSupervisor&)
	{
		StereoSample_INT16 pcm[100];
		for (int i = 0; i < 100; i++) pcm[i] = { (int16)i, (int16)-i };

		StereoSample_INT16 output[64];
		STREAM_STATE state = STREAM_STATE_ERROR;

		// A short block: 40 real samples then silence
		uint32 n = CopyDecoderOutput(false, false, (const uint8*)pcm, 40 * sizeof(StereoSample_INT16), output, 64, OUT state);
		AUDIO_CHECK(n == 40);
		AUDIO_CHECK(state == STREAM_STATE_CONTINUE);
		AUDIO_CHECK(output[39].left == 39 && output[40].left == 0 && output[63].right == 0);

		// More decoded than asked for: never report more than the buffer holds
		n = CopyDecoderOutput(false, false, (const uint8*)pcm, sizeof(pcm), output, 64, OUT state);
		AUDIO_CHECK(n == 64);
		AUDIO_CHECK(state == STREAM_STATE_CONTINUE);
		AUDIO_CHECK(output[63].left == 63);

		// Nothing decoded and no error: finished
		n = CopyDecoderOutput(false, false, (const uint8*)pcm, 0, output, 64, OUT state);
		AUDIO_CHECK(n == 0);
		AUDIO_CHECK(state == STREAM_STATE_FINISHED);
	}

	void MP3HeaderParsing(IAudioInstallationSupervisor&)
	{
		MP3StreamFormat f;

		// MPEG-1 Layer III, 128 kbps, 44.1 kHz, no padding, joint stereo: FF FB 90 40. Frame length = 144 * 128000 / 44100 = 417 bytes
		std::vector<uint8> stereo(417 * 3, 0);
		for (size_t i = 0; i < 3; i++) { uint8* h = stereo.data() + 417 * i; h[0] = 0xFF; h[1] = 0xFB; h[2] = 0x90; h[3] = 0x40; }
		AUDIO_CHECK(TryGetMP3Format(stereo.data(), stereo.size(), OUT f));
		AUDIO_CHECK(f.sampleRate == 44100 && f.nChannels == 2);

		// The same with channel mode 3 (mono): FF FB 90 C0
		std::vector<uint8> mono = stereo;
		for (size_t i = 0; i < 3; i++) mono[417 * i + 3] = 0xC0;
		AUDIO_CHECK(TryGetMP3Format(mono.data(), mono.size(), OUT f));
		AUDIO_CHECK(f.sampleRate == 44100 && f.nChannels == 1);

		// MPEG-2 Layer III, 64 kbps, 22.05 kHz, mono: FF F3 80 C0. Frame length = 72 * 64000 / 22050 = 208 bytes
		std::vector<uint8> mpeg2(208 * 3, 0);
		for (size_t i = 0; i < 3; i++) { uint8* h = mpeg2.data() + 208 * i; h[0] = 0xFF; h[1] = 0xF3; h[2] = 0x80; h[3] = 0xC0; }
		AUDIO_CHECK(TryGetMP3Format(mpeg2.data(), mpeg2.size(), OUT f));
		AUDIO_CHECK(f.sampleRate == 22050 && f.nChannels == 1);

		// An ID3v2 tag of 100 bytes (syncsafe size) in front, containing a fake sync word that must be skipped
		std::vector<uint8> tagged(10 + 100, 0);
		tagged[0] = 'I'; tagged[1] = 'D'; tagged[2] = '3'; tagged[3] = 4; tagged[9] = 100;
		tagged[20] = 0xFF; tagged[21] = 0xFB; tagged[22] = 0x50; tagged[23] = 0xC0; // would read as mono 32 kHz
		tagged.insert(tagged.end(), stereo.begin(), stereo.end());
		AUDIO_CHECK(TryGetMP3Format(tagged.data(), tagged.size(), OUT f));
		AUDIO_CHECK(f.sampleRate == 44100 && f.nChannels == 2);

		// No frame at all
		std::vector<uint8> junk(2000, 0x11);
		AUDIO_CHECK(!TryGetMP3Format(junk.data(), junk.size(), OUT f));
		AUDIO_CHECK(!TryGetMP3Format(nullptr, 0, OUT f));

		// Validation gives a readable error that names the file and both formats
		bool threw = false;
		try
		{
			ValidateMP3Format("!sounds/test.mp3", mono.data(), mono.size(), 44100, 2, "music decoder");
		}
		catch (IException& ex)
		{
			threw = true;
			printf("    message: %s\n", ex.Message());
			AUDIO_CHECK(strstr(ex.Message(), "!sounds/test.mp3") != nullptr);
		}
		AUDIO_CHECK(threw);

		threw = false;
		try
		{
			ValidateMP3Format("!sounds/test.mp3", stereo.data(), stereo.size(), 44100, 2, "music decoder");
		}
		catch (IException&)
		{
			threw = true;
		}
		AUDIO_CHECK(!threw);
	}

	void MP3FormatOfContentFiles(IAudioInstallationSupervisor& installation)
	{
		struct Expected { cstr path; uint32 rate; uint32 channels; };
		// Values from ffprobe
		Expected files[] = { { "!sounds/cat.mp3", 44100, 1 }, { "!music/intro.mp3", 44100, 2 }, { "!music/credits.mp3", 44100, 2 }, { "!sounds/glock.mp3", 11025, 1 }, { "!sounds/jungle.mp3", 44100, 1 } };

		for (auto& e : files)
		{
			std::vector<uint8> data;
			LoadFile(installation, e.path, data);
			MP3StreamFormat f = { 0,0 };
			bool ok = TryGetMP3Format(data.data(), data.size(), OUT f);
			printf("    %s: %s %u Hz %u channels\n", e.path, ok ? "found" : "not found", f.sampleRate, f.nChannels);
			AUDIO_CHECK(ok && f.sampleRate == e.rate && f.nChannels == e.channels);
		}
	}

	///////////////////////////////// Concert /////////////////////////////////

	struct FakeVoice final : IOSAudioVoiceSupervisor
	{
		IOSAudioVoiceCompletionHandler& handler;
		IAudioVoiceContext& context;
		std::atomic<int32> queueCount = 0;
		std::atomic<int32> set3DCount = 0;
		std::atomic<int32> startCount = 0;
		std::atomic<int32> stopCount = 0;

		FakeVoice(IOSAudioVoiceCompletionHandler& h, IAudioVoiceContext& c): handler(h), context(c) {}

		void Set3DParameters(const EmitterDSP&) override { set3DCount++; }
		void QueueSample(const uint8*, uint32, uint32, uint32) override { queueCount++; }
		void StartPulling() override { startCount++; }
		void Stop() override { stopCount++; }
		void Free() override { delete this; }

		// What XAudio2 does when a queued buffer has played
		void Complete()
		{
			handler.OnSampleComplete(*this, context);
		}
	};

	struct FakeEmitter final : IAudio3DEmitterSupervisor
	{
		EmitterSoundMatrix matrix = {};
		EmitterSoundMatrix delays = {};
		EmitterDSP dsp = {};

		FakeEmitter()
		{
			dsp.pMatrixCoefficients = &matrix;
			dsp.pDelayTimes = &delays;
			dsp.SrcChannelCount = 1;
			dsp.DstChannelCount = 2;
			dsp.DopplerFactor = 1.0f;
		}

		const EmitterDSP& Dsp() const override { return dsp; }
		void SetFrame(const Audio3DObjectFrame&) override {}
		void Free() override { delete this; }
	};

	struct Fake3D : IAudio3D
	{
		void ComputeDSP(IAudio3DEmitter&) override {}
		IAudio3DEmitterSupervisor* CreateEmitter() override { return new FakeEmitter(); }
		void UpdateSpeakerConfig(float) override {}
	};

	struct FakeOSAudio : IOSAudioAPI
	{
		std::vector<FakeVoice*> voices; // in creation order, so voices[k] belongs to instrument index k + 1

		void TranslateErrorCode(int, char* msg, size_t capacity) override { Strings::CopyString(msg, capacity, "fake"); }

		IOSAudioVoiceSupervisor* Create16bitVoice(uint32, uint32, IOSAudioVoiceCompletionHandler& handler, IAudioVoiceContext& context) override
		{
			auto* v = new FakeVoice(handler, context);
			voices.push_back(v);
			return v;
		}

		IAudio3DSupervisor* Create3DAPI(float) override { return nullptr; }

		FakeVoice& VoiceOf(IdInstrument id) { return *voices[id.Index() - 1]; }
	};

	struct FakeDatabase : IAudioSampleDatabase
	{
		std::vector<IAudioSample*> samples; // id n is samples[n-1]

		IAudioSample& Bind(cstr) override { Throw(0, "Not used by the tests"); }
		IAudioSample* Find(IdSample id) const override { return id.value >= 1 && id.value <= samples.size() ? samples[id.value - 1] : nullptr; }
		cstr GetLastError(int& errorCode) const override { errorCode = 0; return nullptr; }
		uint32 NumberOfChannels() const override { return 1; }
		void Clear() override {}
	};

	AudioSource3D MakeSource(int32 priority)
	{
		AudioSource3D source;
		source.priority = priority;
		source.volume = 1.0f;
		source.position = Vec3{ 1.0f, 2.0f, 3.0f };
		source.dopplerVelocity = Vec3{ 0, 0, 0 };
		source.msDelay = 0;
		return source;
	}

	enum { BLOCK = 192 }; // InstrumentDescriptor::SAMPLES_PER_BLOCK

	void ConcertAssignmentAndReuse(IAudioInstallationSupervisor&)
	{
		FakeOSAudio os;
		Fake3D fx;
		FakeDatabase db;
		FakeSample shortSample(IdSample(1), 2 * BLOCK, true);
		db.samples.push_back(&shortSample);

		AutoFree<IConcert3DSupervisor> concert = CreateConcert(db, os, fx);

		IdInstrument id1 = concert->AssignFreeInstrument(IdSample(1), MakeSource(5));
		AUDIO_CHECK(id1);
		if (!id1) return;

		int priority = -1;
		AUDIO_CHECK(concert->GetPriority(id1, OUT priority));
		printf("    priority after assignment: %d (source priority 5)\n", priority);
		AUDIO_CHECK(priority == 5);

		FakeVoice& v = os.VoiceOf(id1);
		AUDIO_CHECK(WaitFor([&v]() { return v.queueCount >= 1; }));

		// Play the sample to its end: the second completion reads past the end, so the instrument stops and its slot goes back to the pool
		v.Complete();
		v.Complete();
		AUDIO_CHECK(shortSample.lastStartAt == 2 * BLOCK);

		int32 queuedBefore = v.queueCount;
		IdInstrument id2 = concert->AssignFreeInstrument(IdSample(1), MakeSource(7));
		AUDIO_CHECK(id2);
		if (!id2) return;
		printf("    first id {%u,%u}, reused id {%u,%u}\n", id1.Index(), id1.Salt(), id2.Index(), id2.Salt());
		AUDIO_CHECK(id2.Index() == id1.Index());
		AUDIO_CHECK(id2.Salt() != id1.Salt());

		// The old handle must no longer reach the slot
		AUDIO_CHECK(!concert->GetPriority(id1, OUT priority));
		AUDIO_CHECK(concert->GetPriority(id2, OUT priority) && priority == 7);

		// The reused instrument starts from the beginning of its sample
		AUDIO_CHECK(WaitFor([&v, queuedBefore]() { return v.queueCount > queuedBefore; }, 1000));
		printf("    reused instrument first read at sample %u\n", (uint32)shortSample.lastStartAt);
		AUDIO_CHECK(shortSample.lastStartAt == 0);
	}

	void ConcertStealRecomputes3D(IAudioInstallationSupervisor&)
	{
		FakeOSAudio os;
		Fake3D fx;
		FakeDatabase db;
		FakeSample unloaded(IdSample(1), 1000, false);
		FakeSample loaded(IdSample(2), 1000, true);
		db.samples.push_back(&unloaded);
		db.samples.push_back(&loaded);

		AutoFree<IConcert3DSupervisor> concert = CreateConcert(db, os, fx);

		int32 assigned = 0;
		while (concert->AssignFreeInstrument(IdSample(1), MakeSource(5)))
		{
			assigned++;
			if (assigned > 1000) break;
		}
		printf("    %d instruments assigned before the pool ran dry\n", assigned);
		AUDIO_CHECK(assigned == 255);

		std::vector<int32> set3DBefore;
		for (auto* v : os.voices) set3DBefore.push_back(v->set3DCount);

		IdInstrument stolen = concert->AssignInstrumentAlways(IdSample(2), MakeSource(1));
		AUDIO_CHECK(stolen);
		if (!stolen) return;

		AUDIO_CHECK(os.VoiceOf(stolen).set3DCount > set3DBefore[stolen.Index() - 1]);

		int priority = -1;
		AUDIO_CHECK(concert->GetPriority(stolen, OUT priority) && priority == 1);
	}

	void ConcertFailedSampleFreesWaitingInstruments(IAudioInstallationSupervisor&)
	{
		FakeOSAudio os;
		Fake3D fx;
		FakeDatabase db;
		FakeSample neverLoads(IdSample(1), 1000, false);
		FakeSample loaded(IdSample(2), 1000, true);
		db.samples.push_back(&neverLoads);
		db.samples.push_back(&loaded);

		AutoFree<IConcert3DSupervisor> concert = CreateConcert(db, os, fx);

		int32 assigned = 0;
		while (concert->AssignFreeInstrument(IdSample(1), MakeSource(5)))
		{
			assigned++;
			if (assigned > 1000) break;
		}
		AUDIO_CHECK(assigned == 255);

		// The database reports the sample as bad (the player forwards MarkBadSample). Every instrument waiting on it must return to the pool
		concert->OnSampleFailed(neverLoads);

		int32 reassigned = 0;
		while (concert->AssignFreeInstrument(IdSample(2), MakeSource(5)))
		{
			reassigned++;
			if (reassigned > 1000) break;
		}
		printf("    %d instruments free after the sample failed\n", reassigned);
		AUDIO_CHECK(reassigned == 255);
	}

	///////////////////////////////// Sample database /////////////////////////////////

	void DatabaseClearForgetsSampleIds(IAudioInstallationSupervisor& installation)
	{
		RecordingEvents events;
		AutoFree<IAudioSampleDatabaseSupervisor> db = CreateAudioSampleDatabase(installation, 1, events);
		IdSample id = db->Bind("!sounds/glock.ogg").Id();
		AUDIO_CHECK(db->Find(id) != nullptr);
		AUDIO_CHECK(WaitFor([&events]() { return events.loadedCount + events.badCount > 0; }));

		db->Clear();
		AUDIO_CHECK(db->Find(id) == nullptr);
	}

	void DatabaseSurvivesABadMP3(IAudioInstallationSupervisor& installation)
	{
		RecordingEvents events;
		AutoFree<IAudioSampleDatabaseSupervisor> db = CreateAudioSampleDatabase(installation, 1, events);

		db->Bind("!sounds/no-such-sound.mp3");
		AUDIO_CHECK(WaitFor([&events]() { return events.badCount > 0; }));
		printf("    reason: %s\n", events.lastReason);

		int errorCode = 0;
		cstr threadError = db->GetLastError(OUT errorCode);
		if (threadError) printf("    loader thread died: %s\n", threadError);
		AUDIO_CHECK(threadError == nullptr);

		// The loader thread still serves later samples
		IAudioSample& glock = db->Bind("!sounds/glock.ogg");
		AUDIO_CHECK(WaitFor([&glock]() { return glock.IsLoaded(); }));
	}

	///////////////////////////////// Player (needs XAudio2) /////////////////////////////////

	void PlayerPlaysAnOggSampleAndShutsDown(IAudioInstallationSupervisor& installation)
	{
		AutoFree<IOSAudioAPISupervisor> osAudio;
		try
		{
			osAudio = CreateOSAudio();
		}
		catch (IException& ex)
		{
			printf("    SKIPPED: no XAudio2 device: %s\n", ex.Message());
			return;
		}

		AudioConfig config{};
		AutoFree<IAudioSupervisor> player = CreateAudioSupervisor(installation, *osAudio, config);
		IdSample id = player->Bind3DSample(to_fstring("!sounds/glock.ogg"));
		AUDIO_CHECK(id);
		IdInstrument instrument = player->Play3DSound(id, MakeSource(1), 0);
		AUDIO_CHECK(instrument);
		Sleep(500);
		player->ThrowOnThreadError();
		player = nullptr; // destruction with a sound playing must not crash
	}
}

namespace Rococo::Audio
{
	ROCOCO_AUDIO_API int32 RunAudioUnitTests(IAudioInstallationSupervisor& installation, cstr filter)
	{
		using namespace AudioTests;
		failureCount = 0;
		testFilter = (filter && *filter) ? filter : nullptr;

#define AUDIO_TEST(fn) Run(#fn, fn, installation)
		AUDIO_TEST(ReallocGrowKeepsContents);
		AUDIO_TEST(ReallocShrinkKeepsPrefix);
		AUDIO_TEST(ReallocOfNullAllocates);
		AUDIO_TEST(ReallocGrowDoesNotReadPastTheOldBlock);
		AUDIO_TEST(CallocOverflowReturnsNull);
		AUDIO_TEST(ExpandScale1CopiesEverySample);
		AUDIO_TEST(ExpandScale2DoublesEverySample);
		AUDIO_TEST(ExpandScale4QuadruplesEverySample);
		AUDIO_TEST(ExpandThrowsOnDecoderError);
		AUDIO_TEST(OggGlockDecodesToItsFullLength);
		AUDIO_TEST(DecoderOutputAtEndOfStreamIsSilenceAndFinished);
		AUDIO_TEST(DecoderOutputFailureIsSilenceAndError);
		AUDIO_TEST(DecoderOutputCopiesAndPadsAndClamps);
		AUDIO_TEST(MP3HeaderParsing);
		AUDIO_TEST(MP3FormatOfContentFiles);
		AUDIO_TEST(ConcertAssignmentAndReuse);
		AUDIO_TEST(ConcertStealRecomputes3D);
		AUDIO_TEST(ConcertFailedSampleFreesWaitingInstruments);
		AUDIO_TEST(DatabaseClearForgetsSampleIds);
		AUDIO_TEST(DatabaseSurvivesABadMP3);
		AUDIO_TEST(PlayerPlaysAnOggSampleAndShutsDown);
#undef AUDIO_TEST

		printf("%d audio test(s) failed\n", failureCount);
		fflush(stdout);
		return failureCount;
	}
}
