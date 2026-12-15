#include <rococo.audio.h>
#include <rococo.os.h>
#include <rococo.strings.h>
#include <rococo.xaudio2.h>
#include <rococo.time.h>

#include <stdlib.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Audio;
using namespace Rococo::Strings;

namespace Rococo::Audio
{
	IAudio3DSupervisor* CreateX3D(float speedOfSoundInMetresPerSecond, IXAudio2MasteringVoice& master);
}

namespace AudioAnon
{
	cstr GetX2Err(HRESULT x2err)
	{
		switch (x2err)
		{
		case XAUDIO2_E_INVALID_CALL:		 return "XAUDIO2_E_INVALID_CALL";
		case XAUDIO2_E_XMA_DECODER_ERROR:	 return "XAUDIO2_E_XMA_DECODER_ERROR";
		case XAUDIO2_E_XAPO_CREATION_FAILED: return "XAUDIO2_E_XAPO_CREATION_FAILED";
		case XAUDIO2_E_DEVICE_INVALIDATED:	 return "XAUDIO2_E_DEVICE_INVALIDATED";
		default:							 return "";
		}
	}

	void SetWhiteNoise(StereoSample_INT16* samples, size_t capacity)
	{
		auto* end = samples + capacity;
		for (auto* s = samples; s < end; ++s)
		{
			s->left = 0x0000FFFF & rand();
			s->right = 0x0000FFFF & rand();
		}
	}

	struct X2AudioVoice : IOSAudioVoiceSupervisor, IXAudio2VoiceCallback
	{
		IAudioVoiceContext& context;
		AutoVoice<IXAudio2SourceVoice> sourceVoice;
		IOSAudioVoiceCompletionHandler& completionHandler;
		IXAudio2MasteringVoice& masterVoice;

		HRESULT lastError = S_FALSE;

		X2AudioVoice(IXAudio2& x2, IXAudio2MasteringVoice& _masterVoice, const WAVEFORMATEX* format, IOSAudioVoiceCompletionHandler& refCompletionHandler, IAudioVoiceContext& refContext):
			context(refContext),
			completionHandler(refCompletionHandler),
			masterVoice(_masterVoice)
		{
			HRESULT hr;
			VALIDATE(hr, hr = x2.CreateSourceVoice(&sourceVoice.src, (const WAVEFORMATEX*) format, 0, 2.0f, this));
		}

		static X2AudioVoice* Create16bitVoice(IXAudio2& x2, uint32 sampleHz, uint32 channelCount, IXAudio2MasteringVoice& masterVoice, IOSAudioVoiceCompletionHandler& completionHandler, IAudioVoiceContext& context)
		{
			if (channelCount == 0) Throw(0, "%s(...[channelCount==0])", __ROCOCO_FUNCTION__);
			if (channelCount > 8) Throw(0, "%s: Sample count limit is 8", __ROCOCO_FUNCTION__);
			if (sampleHz != 44100) Throw(0, "%s: For now some of the Rococo::Audio API assumes a sample rate of 44.1 kHz at the lowest level", __ROCOCO_FUNCTION__);

			PCMWAVEFORMAT srcFormat;
			srcFormat.wBitsPerSample = 16;
			srcFormat.wf.nSamplesPerSec = sampleHz;
			srcFormat.wf.nChannels = (WORD) channelCount;
			srcFormat.wf.nBlockAlign = (WORD) channelCount * sizeof(MonoSample_INT16);
			srcFormat.wf.nAvgBytesPerSec = srcFormat.wf.nBlockAlign * srcFormat.wf.nSamplesPerSec;
			srcFormat.wf.wFormatTag = WAVE_FORMAT_PCM;

			return new X2AudioVoice(x2, masterVoice,(const WAVEFORMATEX*)&srcFormat, completionHandler, context);
		}

		void QueueSample(const uint8* buffer, uint32 nBytesInBuffer, uint32 beginAt, uint32 nSamplesToPlay) override
		{
			XAUDIO2_BUFFER x2buffer = { 0 };
			x2buffer.AudioBytes = nBytesInBuffer;
			x2buffer.pAudioData = buffer;
			x2buffer.PlayBegin = beginAt;
			x2buffer.PlayLength = nSamplesToPlay;

			HRESULT hr;
			VALIDATE(hr, hr = sourceVoice->SubmitSourceBuffer(&x2buffer));
		}

		// Start and Stop are called on the concert thread and inside the XAudio2 callback, where an exception has no handler, so failures are reported, not thrown (review #20)
		void StartPulling() override
		{
			HRESULT hr = sourceVoice->Start();
			if (FAILED(hr))
			{
				lastError = hr;
				OS::AddThreadError(hr, "IXAudio2SourceVoice::Start failed: %s", GetX2Err(hr));
			}
		}

		void Stop() override
		{
			HRESULT hr = sourceVoice->Stop();
			if (FAILED(hr))
			{
				lastError = hr;
				OS::AddThreadError(hr, "IXAudio2SourceVoice::Stop failed: %s", GetX2Err(hr));
			}
		}

		~X2AudioVoice()
		{


		}

		void Set3DParameters(const EmitterDSP& dsp) override
		{
			HRESULT hr;
			if (dsp.pMatrixCoefficients)
			{
				VALIDATE(hr, hr = sourceVoice->SetOutputMatrix(&masterVoice, 1, 2, dsp.pMatrixCoefficients->all.speakers, 0));
			}

			// The voice was created with a maximum frequency ratio of 2. X3DAudio can return a larger Doppler factor, which SetFrequencyRatio rejects
			float ratio = dsp.DopplerFactor;
			if (!(ratio >= XAUDIO2_MIN_FREQ_RATIO)) ratio = XAUDIO2_MIN_FREQ_RATIO; // Also catches NaN
			if (ratio > 2.0f) ratio = 2.0f;
			VALIDATE(hr, hr = sourceVoice->SetFrequencyRatio(ratio));
		}

		void Free() override
		{
			delete this;
		}

		STDMETHOD_(void, OnVoiceProcessingPassStart)(uint32) override
		{
		};

		STDMETHOD_(void, OnVoiceProcessingPassEnd)() override
		{
		};

		STDMETHOD_(void, OnStreamEnd)() override
		{
		};

		STDMETHOD_(void, OnBufferStart)(void*) override
		{
		};

		STDMETHOD_(void, OnBufferEnd)(void*) override
		{
			// This runs on the XAudio2 engine thread, which has no handler of its own: an exception escaping here would end the process
			try
			{
				completionHandler.OnSampleComplete(*this, context);
			}
			catch (IException& ex)
			{
				lastError = (HRESULT) ex.ErrorCode();
				OS::AddThreadError(ex.ErrorCode(), "XAudio2 voice callback: %s", ex.Message());
			}
			catch (...)
			{
				OS::AddThreadError(0, "XAudio2 voice callback: unknown exception");
			}
		};

		STDMETHOD_(void, OnLoopEnd)(void*) override
		{
		};

		STDMETHOD_(void, OnVoiceError)(void*, HRESULT hr) override
		{
			lastError = hr;
		};
	};

	struct X2Audio : IOSAudioAPISupervisor
	{
		AutoRelease<IXAudio2> x2;
		AutoVoice<IXAudio2MasteringVoice> masterVoice;

		X2Audio()
		{
			HRESULT hr;
			VALIDATE(hr, hr = XAudio2Create(&x2, 0, XAUDIO2_DEFAULT_PROCESSOR));
			VALIDATE(hr, hr = x2->CreateMasteringVoice(&masterVoice, 2, 44100));
		}

		void Free() override
		{
			delete this;
		}

		void TranslateErrorCode(int errCode, char* msg, size_t capacity) override
		{
			cstr err = GetX2Err(errCode);
			CopyString(msg, capacity, err);
		}

		IOSAudioVoiceSupervisor* Create16bitVoice(uint32 sampleHz, uint32 channelCount, IOSAudioVoiceCompletionHandler& completionHandler, IAudioVoiceContext& context) override
		{
			return X2AudioVoice::Create16bitVoice(*x2, sampleHz, channelCount, *masterVoice, completionHandler, context);
		}

		IAudio3DSupervisor* Create3DAPI(float speedOfSoundInMetresPerSecond) override
		{
			return CreateX3D(speedOfSoundInMetresPerSecond, *masterVoice);
		}
	};
}

namespace Rococo::Audio
{
	ROCOCO_AUDIO_API IOSAudioAPISupervisor* CreateOSAudio()
	{
		return new AudioAnon::X2Audio();
	}
}
