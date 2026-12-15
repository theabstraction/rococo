#include <rococo.audio.h>
#include <rococo.os.h>
#include <rococo.io.h>
#include <initguid.h>
#include <rococo.os.win32.global-ns.h>
#include <Wmcodecdsp.h>
#include <mftransform.h>
#include <mfobjects.h>
#include <mfapi.h>
#include <mferror.h>

#include <rococo.release.h>
#include <rococo.strings.h>
#include <rococo.time.h>

#include <atomic>
#include <string.h>
#include <vector>

#include "rococo.audio.internal.h"

using namespace Rococo;
using namespace Rococo::IO;
using namespace Rococo::Audio;
using namespace Rococo::Strings;


#define VALIDATE(x)\
{ \
	if FAILED(x) \
		Throw(hr, "%s: %s", __ROCOCO_FUNCTION__, #x); \
}

namespace AudioAnon
{
	void WriteSilence(Audio::StereoSample_INT16* samples, const uint32 sampleCount)
	{
		memset(samples, 0, sizeof(StereoSample_INT16) * sampleCount);
	}

	void CopyData(StereoSample_INT16* __restrict output, const LPBYTE __restrict input, uint32 nSamples)
	{
		memcpy(output, input, nSamples * sizeof(StereoSample_INT16));
	}

	// https://docs.microsoft.com/en-us/windows/win32/medfound/uncompressed-audio-media-types
	void CreatePCMAudioType(
		UINT32 sampleRate,        // Samples per second
		UINT32 bitsPerSample,     // Bits per sample
		UINT32 cChannels,         // Number of channels
		IMFMediaType** ppType     // Receives a pointer to the media type.
	)
	{
		HRESULT hr = S_OK;
		AutoRelease<IMFMediaType> pType;

		// Calculate derived values.
		UINT32 blockAlign = cChannels * (bitsPerSample / 8);
		UINT32 bytesPerSecond = blockAlign * sampleRate;

		// Create the empty media type.
		VALIDATE(hr = MFCreateMediaType(&pType));

		// Set attributes on the type.
		hr = pType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)", __ROCOCO_FUNCTION__);
		}

		hr = pType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM)", __ROCOCO_FUNCTION__);
		}

		hr = pType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, cChannels);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, cChannels)", __ROCOCO_FUNCTION__);
		}

		hr = pType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, sampleRate);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, sampleRate)", __ROCOCO_FUNCTION__);
		}

		hr = pType->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, blockAlign);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, blockAlign)", __ROCOCO_FUNCTION__);
		}

		hr = pType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, bytesPerSecond);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, bytesPerSecond)", __ROCOCO_FUNCTION__);
		}

		hr = pType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, bitsPerSample);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, bitsPerSample)", __ROCOCO_FUNCTION__);
		}

		hr = pType->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE)", __ROCOCO_FUNCTION__);
		}

		// Return the type to the caller.
		*ppType = pType;
		(*ppType)->AddRef();
	}

	void CreateMP3AudioType(
		UINT32 sampleRate, //44100 or 48000
		UINT32 cChannels,         // Number of channels
		IMFMediaType** ppType     // Receives a pointer to the media type.
	)
	{
		HRESULT hr = S_OK;
		AutoRelease<IMFMediaType> pType;

		// Create the empty media type.
		hr = MFCreateMediaType(&pType);
		if (FAILED(hr))
		{
			Throw(hr, "%s: MFCreateMediaType", __ROCOCO_FUNCTION__);
		}

		// Set attributes on the type.
		hr = pType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio)", __ROCOCO_FUNCTION__);
		}

		hr = pType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_MP3);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetGUID(MF_MT_SUBTYPE, MFAudioFormat_MP3)", __ROCOCO_FUNCTION__);
		}

		hr = pType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, cChannels);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, cChannels)", __ROCOCO_FUNCTION__);
		}

		hr = pType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, sampleRate);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, sampleRate)", __ROCOCO_FUNCTION__);
		}

		/*
		hr = pType->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, blockAlign);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, blockAlign)", __ROCOCO_FUNCTION__);
		}

		hr = pType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, bytesPerSecond);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, bytesPerSecond)", __ROCOCO_FUNCTION__);
		}

		hr = pType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, bitsPerSample);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, bitsPerSample)", __ROCOCO_FUNCTION__);
		}

		hr = pType->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
		if (FAILED(hr))
		{
			Throw(hr, "%s: SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE)", __ROCOCO_FUNCTION__);
		}

		*/

		// Return the type to the caller.
		* ppType = pType;
		(*ppType)->AddRef();
	}

	// The music decoder takes whole tracks; the sample loader's buffer is smaller, as samples are decoded whole into memory
	enum { MAX_MP3_MUSIC_FILE_BYTES = 128_megabytes, MAX_MP3_SAMPLE_FILE_BYTES = 4_megabytes };

	// Loads the file into [buffer], which must have been created with a capacity of [maxBytes]. [user] names the decoder in the error message.
	// The decoder's input type is fixed at [requiredSampleRate] and [requiredChannels], so the file's first frame must match (review #24)
	void PopulateMediaBufferWithFileData(IAudioInstallationSupervisor& installation, cstr utf8Path, IMFMediaBuffer& buffer, DWORD maxBytes, cstr user, uint32 requiredSampleRate, uint32 requiredChannels)
	{
		struct OnLoad : IO::ILoadEventsCallback
		{
			IMFMediaBuffer& buffer;
			DWORD maxLength = 0;
			DWORD currentLength = 0;
			BYTE* data = NULL;
			int64 fileLength = -1;
			bool isLocked = false;
			DWORD maxBytes;
			cstr utf8Path;
			cstr user;

			OnLoad(IMFMediaBuffer& _buffer, DWORD _maxBytes, cstr _utf8Path, cstr _user): buffer(_buffer), maxBytes(_maxBytes), utf8Path(_utf8Path), user(_user)
			{

			}

			~OnLoad()
			{
				if (isLocked) buffer.Unlock();
			}

			void OnFileOpen(int64 fileLength) override
			{
				if (fileLength > (int64) maxBytes)
				{
					Throw(0, "%s is %lld bytes. The %s takes MP3 files of up to %u bytes (%u MB)", utf8Path, fileLength, user, maxBytes, maxBytes / (1024 * 1024));
				}

				this->fileLength = fileLength;

				HRESULT hr;
				VALIDATE(hr = buffer.SetCurrentLength((DWORD)fileLength));
				VALIDATE(hr = buffer.Lock(&data, &maxLength, &currentLength));
				isLocked = true;
			}

			void OnDataAvailable(ILoadEventReader& reader) override
			{
				uint32 bytesRead = 0;
				reader.ReadData(data, currentLength, OUT bytesRead);
				
				if (bytesRead != currentLength)
				{
					Throw(0, "reader.ReadData(...) did not read the expected buffer size");
				}
			}
		} cb(buffer, maxBytes, utf8Path, user);

		ErrorCode errorCode;
		if (!installation.TryLoadResource(utf8Path, cb, OUT errorCode))
		{
			ThrowMissingResourceFile(errorCode, "Could not load MP3 file", utf8Path);
		}

		if (!cb.isLocked)
		{
			Throw(0, "%s: %s was not opened", __ROCOCO_FUNCTION__, utf8Path);
		}

		Internal::ValidateMP3Format(utf8Path, cb.data, cb.currentLength, requiredSampleRate, requiredChannels, user);
	}

	bool IsPCMWithSpecifiedChannelCount(IMFMediaType& type, uint32 matchSampleRate, int channelCount)
	{
		// Set attributes on the type.
		GUID majorType;
		HRESULT hr = type.GetGUID(MF_MT_MAJOR_TYPE, &majorType);
		if (FAILED(hr))
		{
			Throw(hr, "%s: GetGUID(MF_MT_MAJOR_TYPE)", __ROCOCO_FUNCTION__);
		}

		if (MFMediaType_Audio != majorType)
		{
			return false;
		}

		GUID subType;
		hr = type.GetGUID(MF_MT_SUBTYPE, &subType);
		if (FAILED(hr))
		{
			Throw(hr, "%s: GetGUID(MF_MT_SUBTYPE)", __ROCOCO_FUNCTION__);
		}

		if (MFAudioFormat_PCM != subType)
		{
			return false;
		}

		UINT32 nChannels = 0;
		hr = type.GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &nChannels);
		if (FAILED(hr))
		{
			Throw(hr, "%s: type.GetUINT32(MF_MT_AUDIO_NUM_CHANNELS)", __ROCOCO_FUNCTION__);
		}

		if (nChannels != (UINT32) channelCount)
		{
			return false;
		}

		UINT bitsPerSample;
		hr = type.GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, &bitsPerSample);
		if (FAILED(hr))
		{
			Throw(hr, "%s: GetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, bitsPerSample)", __ROCOCO_FUNCTION__);
		}

		if (bitsPerSample != 16)
		{
			return false;
		}

		UINT32 sampleRate;
		hr = type.GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sampleRate);
		if (hr == MF_E_ATTRIBUTENOTFOUND)
		{
			sampleRate = 0;
		}
		else if (FAILED(hr))
		{
			Throw(hr, "%s: type.GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &sampleRate)", __ROCOCO_FUNCTION__);
		}

		if (sampleRate != 0 && sampleRate != matchSampleRate)
		{
			return false;
		}

		return true;
	}

	IMFTransform* CreateMP32TransformerWith1InputAnd1OutputStream()
	{
		HRESULT hr;

		IMFTransform* transform = nullptr;

		VALIDATE(hr = CoCreateInstance(
			CLSID_CMP3DecMediaObject,
			NULL,
			CLSCTX_INPROC_SERVER,
			IID_IMFTransform,
			(LPVOID*)&transform
		));

		DWORD inputStreamCount, outputStreamCount;
		VALIDATE(hr = transform->GetStreamCount(&inputStreamCount, &outputStreamCount));

		if (inputStreamCount != 1 || outputStreamCount != 1)
		{
			transform->Release();
			Throw(hr, "%s: IMFTransform->GetStreamCount() expected {1,1} result ", __ROCOCO_FUNCTION__);
		}

		return transform;
	}

	struct AudioDecoder : IAudioDecoder, OS::IThreadJob
	{
		IAudioInstallationSupervisor& installation;
		AutoRelease<IMFMediaBuffer> mp3Buffer;
		AutoRelease<IMFSample> mp3Sample;
		AutoRelease<IMFSample> outputSample;
		AutoRelease<IMFMediaBuffer> pcmBuffer;
		AutoRelease<IMFTransform> transform;

		DWORD inputStreamCount = 0;
		DWORD outputStreamCount = 0;

		DWORD inputId = 0;
		DWORD outputId = 0;

		// Shared between the decoder thread and the XAudio2 thread (GetOutput). Sequentially consistent atomics make the
		// isStreaming/blockLock handshake in RunThread and GetOutput sound: a plain volatile store then load may be reordered
		std::atomic<bool> isStreaming = false;

		double lastLoadCostMS = 0;

		AutoFree<OS::IThreadSupervisor> thread;

		// Written by the caller of StreamInputFile, read by the decoder thread, under nextMusicFileSync
		U8FilePath nextMusicFile;
		AutoFree<OS::ICriticalSection> nextMusicFileSync;
		std::atomic<int64> currentIndex = 0;
		std::atomic<int64> nextIndex = 0;

		std::atomic<int64> blockLock = 0;

		AudioDecoder(IAudioInstallationSupervisor& _installation, uint32 outputSampleDelta): installation(_installation), nextMusicFileSync(OS::CreateCriticalSection())
		{
			transform = CreateMP32TransformerWith1InputAnd1OutputStream();
			
			HRESULT hr = transform->GetStreamIDs(1, &inputId, 1, &outputId);
			if (hr == E_NOTIMPL)
			{
				inputId = 0;
				outputId = 0;
			}
			else if FAILED(hr)
			{
				Throw(hr, "%s: transform->GetStreamIDs(1, &inputId, 1, &outputId);", __ROCOCO_FUNCTION__);
			}

			VALIDATE(hr = MFCreateMemoryBuffer(MAX_MP3_MUSIC_FILE_BYTES, &mp3Buffer));
			VALIDATE(hr = MFCreateSample(&mp3Sample));
			VALIDATE(hr = mp3Sample->AddBuffer(mp3Buffer));
			VALIDATE(hr = MFCreateMemoryBuffer(outputSampleDelta * sizeof(StereoSample_INT16), &pcmBuffer));
			VALIDATE(hr = MFCreateSample(&outputSample));
			VALIDATE(hr = outputSample->AddBuffer(pcmBuffer));

			AutoRelease<IMFMediaType> outputType;
			CreatePCMAudioType(44100, 16, 2, &outputType);

			AutoRelease<IMFMediaType> inputType;
			CreateMP3AudioType(44100, 2, &inputType);

			VALIDATE(hr = transform->SetInputType(inputId, inputType, 0));

			for (UINT typeIndex = 0; ; ++typeIndex)
			{
				AutoRelease<IMFMediaType> optType;
				hr = transform->GetOutputAvailableType(outputId, typeIndex, &optType);
				if FAILED(hr)
				{
					Throw(hr, "%s: (MP3 to PCM) transform->GetOutputAvailableType(outputId, typeIndex, optType) failed", __ROCOCO_FUNCTION__);
				}

				if (IsPCMWithSpecifiedChannelCount(*optType, 44100, 2))
				{
					hr = transform->SetOutputType(outputId, optType, 0);
					if FAILED(hr)
					{
						Throw(hr, "%s: (MP3 to PCM) transform->SetOutputType(0, outputType, 0)", __ROCOCO_FUNCTION__);
					}

					break;
				}
			}

			MFT_INPUT_STREAM_INFO inputInfo;
			VALIDATE(hr = transform->GetInputStreamInfo(inputId, &inputInfo));

			MFT_OUTPUT_STREAM_INFO outputInfo;
			VALIDATE(hr = transform->GetOutputStreamInfo(outputId, &outputInfo));

			thread = OS::CreateRococoThread(this, 0);
			thread->Resume();
		}

		void StreamInputFile(cstr path) override
		{
			nextMusicFileSync->Lock();
			CopyString(nextMusicFile.buf, U8FilePath::CAPACITY, path);
			nextIndex++;
			nextMusicFileSync->Unlock();

			OS::WakeUp(*thread);
		}

		void StreamInputFile_DecoderThread(cstr utf8Path)
		{
			try
			{
				Time::ticks start = Time::TickCount();
				StreamInputFileProtected(utf8Path);
				Time::ticks duration = Time::TickCount() - start;
				double dt = duration / (double)Time::TickHz();
				lastLoadCostMS =  1000.0 * dt;
			}
			catch (IException& ex)
			{
				// Report through the thread error list (OS::ThrowOnThreadError, polled by the app each frame) and keep the decoder thread alive for the next SetMP3Music.
				// Previously the exception escaped RunThread, which ended the thread, and nothing read its error
				OS::AddThreadError(ex.ErrorCode(), "AudioDecoder(MP3).StreamInputFile(%s) failed:\n %s", utf8Path, ex.Message());
			}
			catch (...)
			{
				OS::AddThreadError(0, "AudioDecoder(MP3).StreamInputFile(%s) failed with an unknown exception", utf8Path);
			}
		}
		
		void StreamInputFileProtected(cstr utf8Path)
		{
			try
			{
				PopulateMediaBufferWithFileData(installation, utf8Path, *mp3Buffer, MAX_MP3_MUSIC_FILE_BYTES, "MP3 music decoder", 44100, 2);
			}
			catch (IException& ex)
			{
				// Previously an exception without stack frames (a missing file) was swallowed here, leaving silence and no error
				Throw(ex.ErrorCode(), "%s:\n%s: %s", __ROCOCO_FUNCTION__, utf8Path, ex.Message());
			}

			HRESULT hr;
			VALIDATE(hr = transform->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0));
			VALIDATE(hr = transform->ProcessInput(inputId, mp3Sample, 0));

			isStreaming = true;
		}

		virtual ~AudioDecoder()
		{
			thread = nullptr;
		}

		uint32 RunThread(OS::IThreadControl& tc) override
		{
			tc.SetRealTimePriority();

			while (tc.IsRunning())
			{
				U8FilePath currentPath;
				U8FilePath nextPath;

				if (nextIndex > currentIndex)
				{
					// The lock stops StreamInputFile changing the path and index while they are copied
					nextMusicFileSync->Lock();
					nextPath = this->nextMusicFile;
					currentIndex = nextIndex.load();
					nextMusicFileSync->Unlock();

					if (!Eq(currentPath, nextPath))
					{
						// We have a new file
						currentPath = nextPath;

						if (isStreaming)
						{
							isStreaming = false;

							while ((blockLock.load() % 2) == 1)
							{
								// GetOutput is processing. It holds no locks and finishes within one block, so yield rather than spin at time critical priority
								Sleep(1);
							}
						}
						StreamInputFile_DecoderThread(currentPath);
					}
				}

				tc.SleepUntilAysncEvent(1000);
			}

			return 0;
		}

		uint32 Write_MP3ToPCM_AudioThread(StereoSample_INT16* output, uint32 nSamples, STREAM_STATE& state)
		{
			MFT_OUTPUT_DATA_BUFFER buffer;
			buffer.dwStreamID = outputId;
			buffer.pSample = outputSample;
			buffer.dwStatus = 0;
			buffer.pEvents = nullptr;

			DWORD status;
			HRESULT hr = transform->ProcessOutput(0, 1, &buffer, &status);

			if (buffer.pEvents)
			{
				buffer.pEvents->Release();
			}

			uint32 nSamplesWritten;

			if (FAILED(hr))
			{
				// The output buffer still holds the previous block, so it is not read. MF_E_TRANSFORM_NEED_MORE_INPUT is the normal end of the track
				nSamplesWritten = Internal::CopyDecoderOutput(true, hr == MF_E_TRANSFORM_NEED_MORE_INPUT, nullptr, 0, output, nSamples, OUT state);
			}
			else
			{
				BYTE* pPCMData;
				DWORD maxLen, currentLen;
				if (FAILED(pcmBuffer->Lock(&pPCMData, &maxLen, &currentLen)))
				{
					nSamplesWritten = Internal::CopyDecoderOutput(true, false, nullptr, 0, output, nSamples, OUT state);
				}
				else
				{
					nSamplesWritten = Internal::CopyDecoderOutput(false, false, pPCMData, currentLen, output, nSamples, OUT state);
					pcmBuffer->Unlock();
				}
			}

			if (state == STREAM_STATE_ERROR || state == STREAM_STATE_FINISHED)
			{
				isStreaming = false;
			}

			return nSamplesWritten;
		}

		uint32 GetOutput(StereoSample_INT16* output, uint32 nSamples, STREAM_STATE& state) override
		{
			struct AutoInc
			{
				std::atomic<int64>& i;
				~AutoInc()
				{
					i++;
				}
			};

			AutoInc inc{ blockLock };
			blockLock++; // lock is odd. Sequentially consistent, so it is ordered before the isStreaming load below

			// Since this function will be called by an audio thread, blocking objects are prohibited
			if (isStreaming)
			{	
				auto nSamplesWritten = Write_MP3ToPCM_AudioThread(output, nSamples, state);
				return nSamplesWritten;
			}
			else
			{
				WriteSilence(output, nSamples);
				state = STREAM_STATE_SILENCE;
				return nSamples;
			}

			// AutoInc => lock is now even
		}

		bool HasOutput() const override
		{
			return isStreaming;
		}

		void Free() override
		{
			delete this;
		}
	};

	struct MP3Loader : ILoaderSupervisor
	{
		IAudioInstallationSupervisor& installation;
		AutoRelease<IMFTransform> transformer; 
		AutoRelease<IMFMediaBuffer> mp3Buffer;
		AutoRelease<IMFSample> mp3Sample;
		AutoRelease<IMFSample> outputSample;
		AutoRelease<IMFMediaBuffer> pcmBuffer;

		DWORD inputId;
		DWORD outputId;

		uint32 nChannels;

		std::vector<uint8> scratchBuffer;

		MP3Loader(IAudioInstallationSupervisor& _installation, uint32 localChannels, uint32 reserveSeconds = 120) : installation(_installation), nChannels(localChannels)
		{
			scratchBuffer.reserve(44'100 * reserveSeconds * sizeof(int16) * nChannels);
			transformer = CreateMP32TransformerWith1InputAnd1OutputStream();

			HRESULT hr;

			VALIDATE(hr = MFCreateMemoryBuffer(MAX_MP3_SAMPLE_FILE_BYTES, &mp3Buffer));

			hr = transformer->GetStreamIDs(1, &inputId, 1, &outputId);
			if (hr == E_NOTIMPL)
			{
				inputId = 0;
				outputId = 0;
			}
			else if FAILED(hr)
			{
				Throw(hr, "%s: transform->GetStreamIDs(1, &inputId, 1, &outputId);", __ROCOCO_FUNCTION__);
			}

			VALIDATE(hr = MFCreateSample(&mp3Sample));
			VALIDATE(hr = mp3Sample->AddBuffer(mp3Buffer));

			AutoRelease<IMFMediaType> outputType;
			CreatePCMAudioType(44100, 16, nChannels, &outputType);

			AutoRelease<IMFMediaType> inputType;
			CreateMP3AudioType(44100, nChannels, &inputType);

			VALIDATE(hr = transformer->SetInputType(inputId, inputType, 0));

			for (UINT typeIndex = 0; ; ++typeIndex)
			{
				AutoRelease<IMFMediaType> optType;
				hr = transformer->GetOutputAvailableType(outputId, typeIndex, &optType);
				if FAILED(hr)
				{
					Throw(hr, "%s: (MP3 to PCM) transform->GetOutputAvailableType(outputId, typeIndex, optType) failed", __ROCOCO_FUNCTION__);
				}

				if (IsPCMWithSpecifiedChannelCount(*optType, 44100, nChannels))
				{
					hr = transformer->SetOutputType(outputId, optType, 0);
					if FAILED(hr)
					{
						Throw(hr, "%s: (MP3 to PCM) transform->SetOutputType(0, outputType, 0)", __ROCOCO_FUNCTION__);
					}

					break;
				}
			}

			MFT_INPUT_STREAM_INFO inputInfo;
			VALIDATE(hr = transformer->GetInputStreamInfo(inputId, &inputInfo));

			MFT_OUTPUT_STREAM_INFO outputInfo;
			VALIDATE(hr = transformer->GetOutputStreamInfo(outputId, &outputInfo));

			VALIDATE(hr = MFCreateMemoryBuffer(4410 * sizeof(int16) * nChannels, &pcmBuffer));
			VALIDATE(hr = MFCreateSample(&outputSample));
			VALIDATE(hr = outputSample->AddBuffer(pcmBuffer));
		}

		uint32 DecodeAudio(cstr utf8Path, IAudioSample& sample, IAudioSampleEvents& eventHandler, IPCMAudioBufferManager& audioBufferManager) override
		{
			// As the ogg loader does: a bad file marks the sample bad. Previously the exception escaped into the sample database thread and ended it,
			// so no later sample of any type loaded
			try
			{
				uint32 length = DecodeAudioProtected(utf8Path, audioBufferManager);
				if (length == 0)
				{
					eventHandler.MarkBadSample(sample, "The MP3 decoded to no samples");
				}

				return length;
			}
			catch (IException& ex)
			{
				eventHandler.MarkBadSample(sample, ex.Message());
				return 0;
			}
		}

		uint32 DecodeAudioProtected(cstr utf8Path, IPCMAudioBufferManager& audioBufferManager)
		{
			// Our algorithm expands the mp3 into a scratch buffer. This grows to accomodate the largest decoded MP3 put through the system
			// The sample we extract copies the relevant portion of the scratch buffer - this way we ensure the minimum of memory fragmentation.

			try
			{
				PopulateMediaBufferWithFileData(installation, utf8Path, *mp3Buffer, MAX_MP3_SAMPLE_FILE_BYTES, "MP3 sample loader", 44100, nChannels);
			}
			catch (IException& ex)
			{
				Throw(ex.ErrorCode(), "%s:\n%s: %s", __ROCOCO_FUNCTION__, utf8Path, ex.Message());
			}

			DWORD length = 0;
			HRESULT hr;
			VALIDATE(hr = mp3Buffer->GetCurrentLength(&length));

			// Assume 11:1 compression ratio. Increase ratio to 12 to try to minimize resizing
			DWORD approxDecompressedSize = (length * 12) & (0xFFFFFF00);

			scratchBuffer.resize(approxDecompressedSize);

			VALIDATE(hr = transformer->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0));
			VALIDATE(hr = transformer->ProcessInput(inputId, mp3Sample, 0));

			if (!audioBufferManager.Accept(AudioBufferDescriptor{ nChannels, 16 }))
			{
				Throw(0, "%s: The audio buffer manager rejected %u channel 16-bit PCM", __ROCOCO_FUNCTION__, nChannels);
			}
			
			uint32 cursor = 0;

			int32 resizeCount = 0;

			while (true)
			{
				MFT_OUTPUT_DATA_BUFFER buffer;
				buffer.dwStreamID = outputId;
				buffer.pSample = outputSample;
				buffer.dwStatus = 0;
				buffer.pEvents = nullptr;

				DWORD status;
				hr = transformer->ProcessOutput(0, 1, &buffer, &status);

				if (buffer.pEvents)
				{
					buffer.pEvents->Release();
					buffer.pEvents = nullptr;
				}

				if FAILED(hr)
				{
					break;
				}

				BYTE* pPCMData;
				DWORD maxLen, currentLen;
				VALIDATE(hr = pcmBuffer->Lock(&pPCMData, &maxLen, &currentLen));

				uint32 targetWriteLength = cursor + currentLen;
				if (targetWriteLength > scratchBuffer.size())
				{
					scratchBuffer.resize(targetWriteLength);
					resizeCount++;
				}

				memcpy(scratchBuffer.data() + cursor, pPCMData, currentLen);
				cursor += currentLen;

				VALIDATE(hr = pcmBuffer->Unlock());
			}

			PCMAudioLoadingMetrics metrics{ resizeCount };
			audioBufferManager.Finalize(metrics);

			auto& target = audioBufferManager.PCMBuffer();
			target.Resize(cursor);

			memcpy(target.GetData(), scratchBuffer.data(), cursor);

			return cursor;
		}

		void Free() override
		{
			delete this;
		}
	};
}

namespace Rococo::Audio
{
	IAudioDecoder* CreateAudioDecoder_MP3_to_Stereo_16bit_int(IAudioInstallationSupervisor& installation, uint32 nSamplesInOutput)
	{
		return new AudioAnon::AudioDecoder(installation, nSamplesInOutput);
	}

	ILoaderSupervisor* CreateSingleThreadedMP3Loader(IAudioInstallationSupervisor& installation, uint32 nChannels)
	{
		return new AudioAnon::MP3Loader(installation, nChannels);
	}
}

namespace Rococo::Audio::Internal
{
	uint32 CopyDecoderOutput(bool outputFailed, bool endOfStream, const uint8* pcm, uint32 pcmBytes, StereoSample_INT16* output, uint32 nSamples, OUT STREAM_STATE& state)
	{
		if (outputFailed)
		{
			// Do not touch [pcm]: after a failed ProcessOutput it still holds the previous block, which used to be played a second time
			AudioAnon::WriteSilence(output, nSamples);
			state = endOfStream ? STREAM_STATE_FINISHED : STREAM_STATE_ERROR;
			return 0;
		}

		uint32 nSamplesAvailable = pcmBytes / sizeof(StereoSample_INT16);

		// Never report more samples than the output buffer holds
		uint32 nSamplesToCopy = Rococo::min(nSamplesAvailable, nSamples);

		AudioAnon::CopyData(output, (const LPBYTE) pcm, nSamplesToCopy);

		if (nSamplesToCopy < nSamples)
		{
			AudioAnon::WriteSilence(output + nSamplesToCopy, nSamples - nSamplesToCopy);
		}

		if (nSamplesToCopy == 0)
		{
			state = STREAM_STATE_FINISHED;
			return 0;
		}

		state = STREAM_STATE_CONTINUE;
		return nSamplesToCopy;
	}

	struct MP3FrameHeader
	{
		uint32 versionBits; // 3 = MPEG-1, 2 = MPEG-2, 0 = MPEG-2.5
		uint32 sampleRate;
		uint32 nChannels;
		uint32 frameLength;
	};

	// Reads an MPEG audio layer III frame header at [h], which must have 4 readable bytes
	static bool TryParseMP3FrameHeader(const uint8* h, OUT MP3FrameHeader& header)
	{
		if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0) return false; // 11-bit sync

		uint32 versionBits = (h[1] >> 3) & 3;
		uint32 layerBits = (h[1] >> 1) & 3;
		uint32 bitrateIndex = h[2] >> 4;
		uint32 sampleRateIndex = (h[2] >> 2) & 3;
		uint32 padding = (h[2] >> 1) & 1;
		uint32 channelMode = h[3] >> 6;

		if (versionBits == 1) return false; // reserved
		if (layerBits != 1) return false; // 1 = layer III
		if (bitrateIndex == 0 || bitrateIndex == 15) return false; // free format and bad
		if (sampleRateIndex == 3) return false; // reserved

		static const uint32 mpeg1Kbps[16] = { 0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0 };
		static const uint32 mpeg2Kbps[16] = { 0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0 };
		static const uint32 mpeg1Rates[3] = { 44100, 48000, 32000 };

		bool isMPEG1 = versionBits == 3;
		uint32 sampleRate = mpeg1Rates[sampleRateIndex] >> (isMPEG1 ? 0 : (versionBits == 2 ? 1 : 2));
		uint32 bitrate = 1000 * (isMPEG1 ? mpeg1Kbps[bitrateIndex] : mpeg2Kbps[bitrateIndex]);

		header.versionBits = versionBits;
		header.sampleRate = sampleRate;
		header.nChannels = channelMode == 3 ? 1 : 2;
		header.frameLength = (isMPEG1 ? 144 : 72) * bitrate / sampleRate + padding;
		return true;
	}

	bool TryGetMP3Format(const uint8* data, size_t length, OUT MP3StreamFormat& format)
	{
		format = { 0, 0 };

		if (!data) return false;

		// Skip ID3v2 tags: 'ID3', version (2 bytes), flags, then a 28-bit syncsafe size that excludes the 10-byte header and any 10-byte footer
		size_t pos = 0;
		while (pos + 10 <= length && data[pos] == 'I' && data[pos + 1] == 'D' && data[pos + 2] == '3')
		{
			const uint8* tag = data + pos;
			size_t tagSize = ((size_t)(tag[6] & 0x7F) << 21) | ((size_t)(tag[7] & 0x7F) << 14) | ((size_t)(tag[8] & 0x7F) << 7) | (size_t)(tag[9] & 0x7F);
			bool hasFooter = (tag[5] & 0x10) != 0;
			pos += 10 + tagSize + (hasFooter ? 10 : 0);
		}

		// The first header that is followed by a matching header one frame later. A header in the last frame of the data is accepted on its own
		for (; pos + 4 <= length; pos++)
		{
			MP3FrameHeader header;
			if (!TryParseMP3FrameHeader(data + pos, OUT header))
			{
				continue;
			}

			size_t next = pos + header.frameLength;
			if (next + 4 <= length)
			{
				MP3FrameHeader nextHeader;
				if (!TryParseMP3FrameHeader(data + next, OUT nextHeader) || nextHeader.versionBits != header.versionBits || nextHeader.sampleRate != header.sampleRate)
				{
					continue;
				}
			}
			else if (next > length)
			{
				// The frame runs past the end of the data, so this is not a real header
				continue;
			}

			format.sampleRate = header.sampleRate;
			format.nChannels = header.nChannels;
			return true;
		}

		return false;
	}

	void ValidateMP3Format(cstr path, const uint8* data, size_t length, uint32 requiredSampleRate, uint32 requiredChannels, cstr user)
	{
		MP3StreamFormat format;
		if (!TryGetMP3Format(data, length, OUT format))
		{
			Throw(0, "%s: no MPEG audio layer III frame was found. The %s needs MP3 data at %u Hz with %u channel(s)", path, user, requiredSampleRate, requiredChannels);
		}

		if (format.sampleRate != requiredSampleRate || format.nChannels != requiredChannels)
		{
			Throw(0, "%s is %u Hz with %u channel(s). The %s needs %u Hz with %u channel(s), as it does not resample or remix. Re-encode the file",
				path, format.sampleRate, format.nChannels, user, requiredSampleRate, requiredChannels);
		}
	}
}
