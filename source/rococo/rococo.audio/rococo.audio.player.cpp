#include <rococo.audio.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.strings.h>
#include <rococo.debugging.h>

using namespace Rococo;
using namespace Rococo::IO;
using namespace Rococo::Audio;
using namespace Rococo::Strings;

namespace AudioAnon
{
	class AudioPlayer: public IAudioSupervisor, OS::IThreadJob, IAudioSampleEvents
	{
		IAudioInstallationSupervisor& installation;
		IOSAudioAPI& osAPI;

		AutoFree<OS::IThreadSupervisor> thread;
		const AudioConfig config;

		// Mp3 to Stereo 44.1kHz 16-bit per channel decoder
		AutoFree<IAudioDecoder> mp3musicStereoDecoder;

		AutoFree<IAudioStreamerSupervisor> musicStreamer;

		// Set when the MP3 decoder could not be created (no MP3 decoder MFT, as on Windows N without the Media Feature Pack). 3D sounds still work
		HString musicUnavailableReason;

		OS::IdThread managementThreadId;

		// Declared in dependency order, so that if the constructor throws the concert goes before the samples it reads and the 3D API that made its emitters.
		// The destructor tears down explicitly
		AutoFree<IAudio3DSupervisor> audio3D;
		AutoFree<IAudioSampleDatabaseSupervisor> monoSamples;
		AutoFree<IConcert3DSupervisor> concert;
	public:
		AudioPlayer(IAudioInstallationSupervisor& _installation, IOSAudioAPI& ref_osAPI, const AudioConfig& refConfig): installation(_installation), osAPI(ref_osAPI), config(refConfig)
		{
			static_assert(sizeof(StereoSample_INT16) == 4);

			managementThreadId = OS::GetCurrentThreadIdentifier();

			enum { SAMPLES_PER_BLOCK = 4096 };
			try
			{
				mp3musicStereoDecoder = Audio::CreateAudioDecoder_MP3_to_Stereo_16bit_int(_installation, SAMPLES_PER_BLOCK);
			}
			catch (IException& ex)
			{
				musicUnavailableReason = ex.Message();
				Rococo::Debugging::Log("MP3 music is unavailable: %s\n", ex.Message());
			}

			if (mp3musicStereoDecoder)
			{
				musicStreamer = CreateStereoStreamer(osAPI, *mp3musicStereoDecoder);
			}

			float speedOfSoundMetresPerSecond = 343.0f;
			audio3D = osAPI.Create3DAPI(speedOfSoundMetresPerSecond);

			monoSamples = CreateAudioSampleDatabase(_installation, 1, *this);
			concert = CreateConcert(*monoSamples, ref_osAPI, *audio3D);
			
			thread = OS::CreateRococoThread(this, 0);
			thread->Resume();
		}

		~AudioPlayer()
		{
			// The player thread stops the music voice as it exits
			thread = nullptr;

			// The streamer destroys its voice, waiting for XAudio2's callbacks, before the decoder those callbacks pull from goes
			musicStreamer = nullptr;
			mp3musicStereoDecoder = nullptr;

			// No more OnSampleLoaded/MarkBadSample calls from the loader thread into the concert
			if (monoSamples) monoSamples->StopLoading();

			// The concert destroys its voices, which read the samples, so it goes before the sample database and the 3D API
			concert = nullptr;
			monoSamples = nullptr;
			audio3D = nullptr;
		}

		void Free() override
		{
			delete this;
		}

		void ThrowOnThreadError() override
		{
			concert->ThrowOnThreadError();
		}

		// Implementation of IAudioSampleDatabaseEvents::OnSampleLoaded
		void OnSampleLoaded(IAudioSample& sampleLoaded) override
		{
			if (concert) concert->OnSampleLoaded(sampleLoaded);
		}

		// Implementation of IAudioSampleDatabaseEvents::MarkBadSample
		void MarkBadSample(IAudioSample& badSample, cstr reason) override
		{
			char msg[512];
			SafeFormat(msg, "Bad audio file: %s (%s)", badSample.Name(), reason);
			Rococo::Debugging::Log("%s", msg);
			OS::AddThreadError(0, "%s", msg);

			// Free the instruments waiting for it. The concert is created after the sample database, so a sample can fail before it exists
			if (concert) concert->OnSampleFailed(badSample);
		}

		void SetMP3Music(const fstring& mp3pingPath)
		{
			if (mp3pingPath.length == 0)
			{
				Throw(0, "%s blank filename", __ROCOCO_FUNCTION__);
			}

			if (!EndsWith(mp3pingPath, ".mp3"))
			{
				Throw(0, "%s: filename '%s' must end with .mp3", __ROCOCO_FUNCTION__, mp3pingPath.buffer);
			}

			int err;
			cstr msg = thread->GetErrorMessage(err);
			if (msg)
			{
				char osErr[256];
				osAPI.TranslateErrorCode(err, osErr, sizeof(osErr));
				Throw(err, "%s: Thread error: %s.\n%s", __ROCOCO_FUNCTION__, msg, osErr);
			}

			if (!mp3musicStereoDecoder)
			{
				Throw(0, "%s: MP3 music is unavailable. The decoder could not be created: %s", __ROCOCO_FUNCTION__, musicUnavailableReason.c_str());
			}

			mp3musicStereoDecoder->StreamInputFile(mp3pingPath);
		}

		IdSample Bind3DSample(const fstring& mp3fxPingPath) override
		{
			auto& sample = monoSamples->Bind(mp3fxPingPath);
			return sample.Id();
		}

		IdInstrument Play3DSound(IdSample id, const Rococo::Audio::AudioSource3D& source, int32 forceLevel) override
		{
			if (forceLevel <= 0)
			{
				return concert->AssignFreeInstrument(id, source);
			}
			else if (forceLevel == 1)
			{
				return concert->AssignInstrumentByPriority(id, source);
			}
			else // > 1
			{
				return concert->AssignInstrumentAlways(id, source);
			}
		}

		uint32 RunThread(OS::IThreadControl& tc) override
		{
			tc.SetRealTimePriority();

			if (musicStreamer)
			{
				musicStreamer->Start();
				musicStreamer->StreamCurrentBlock();
			}

			while (tc.IsRunning())
			{
				tc.SleepUntilAysncEvent(1000);
			}

			if (musicStreamer)
			{
				musicStreamer->Stop();
			}

			return 0;
		}
	};

	struct RococoAudioInstallation : IAudioInstallationSupervisor
	{
		IInstallation& installation;

		RococoAudioInstallation(IInstallation& _installation): installation(_installation)
		{

		}

		void NormalizePath(cstr pingPath, U8FilePath& expandedPingPath) override
		{
			WideFilePath sysPath;
			installation.ConvertPingPathToSysPath(pingPath, sysPath);
			installation.ConvertSysPathToPingPath(sysPath, expandedPingPath);
		}

		bool TryLoadResource(cstr utf8Path, ILoadEventsCallback& onLoaded, OUT ErrorCode& errorCode) override
		{	
			return installation.TryLoadResource(utf8Path, onLoaded, OUT errorCode);
		}

		void Free() override
		{
			delete this;
		}
	};
}

namespace Rococo::Audio
{
	ROCOCO_AUDIO_API IAudioInstallationSupervisor* CreateAudioInstallation(IInstallation& installation)
	{
		return new AudioAnon::RococoAudioInstallation(installation);
	}

	ROCOCO_AUDIO_API IAudioSupervisor* CreateAudioSupervisor(IAudioInstallationSupervisor& installation, IOSAudioAPI& osAPI, const AudioConfig& config)
	{
		return new AudioAnon::AudioPlayer(installation, osAPI, config);
	}
}