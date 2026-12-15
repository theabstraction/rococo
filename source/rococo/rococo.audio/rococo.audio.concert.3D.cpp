#include <rococo.SI.h>
#include <rococo.audio.h>
#include <rococo.strings.h>
#include <rococo.maths.h>
#include <rococo.os.h>
#include <rococo.time.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <string.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Audio;
using namespace Rococo::Strings;

namespace Rococo::Audio
{
	enum class InstrumentFlag: int32
	{
		None = 0,
		FreeAtEnd = 0x1,
		FreeIfSilent = 0x2,
		Loop = 0x4,
	};

	// Returns an instrument slot to the free list. Called from the concert thread, the XAudio2 thread and the sample loader thread
	ROCOCO_INTERFACE IInstrumentRecycler
	{
		virtual void Recycle(IdInstrument id) = 0;
	};

	struct InstrumentDescriptor: IAudioVoiceContext
	{
		enum { SAMPLES_PER_BLOCK = 32 * 6 }; // This gives a block size of just over 5ms. It also creates blocks entirely aligned on 64-byte boundaries
		enum { BEST_SAMPLE_RATE = 44100, PCM_BLOCK_COUNT = 4 };

		IdInstrumentIndexType index = 0;
		IdInstrumentSaltType salt = 0;
		IAudioSample* sample = nullptr;
		IAudio3DEmitterSupervisor* emitter = nullptr;
		IOSAudioVoiceSupervisor* monoVoice = nullptr;
		int32 flags = 0; // Combination of Rococo::Audio::InstrumentFlag enumeration values
		int priority = 0; // The higher the priority the more urgent to preserve the instrument
		float volume = 1.0f; // Amplitude
		Vec3 dopplerVelocity = { 0,0,0 };
		Vec3 worldPosition = { 0.0f, 0.0f, 0.0f };
		uint32 cursor = 0;
		std::atomic<uint32> playCount;
		std::atomic<uint32> stopCount;
		std::array<int16*, PCM_BLOCK_COUNT> pcm_blocks;
		size_t currentIndex = 0;
		bool isSampleQueued = false;
		std::atomic<bool> waitingForLoad = false;
		Seconds delayRemaining = 0.0_seconds;
		Time::ticks assignmentStart = 0;
		IAudio3D* audio3DProcessor = nullptr;
		IInstrumentRecycler* recycler = nullptr;

		InstrumentDescriptor() : playCount(0), stopCount(0)
		{
			pcm_blocks.fill(nullptr);

			size_t nBytesPerBlock = SAMPLES_PER_BLOCK * sizeof(int16);
			for (auto& block : pcm_blocks)
			{
				block = (int16*) AudioAlignedAlloc(nBytesPerBlock, 64);
				if (!block)
				{
					FreeBlocks();
					Throw(0, "%s: could not allocate %llu bytes for an instrument sample block", __ROCOCO_FUNCTION__, (uint64) nBytesPerBlock);
				}
				memset(block, 0, nBytesPerBlock);
			}
		}

		void FreeBlocks()
		{
			for (auto*& block : pcm_blocks)
			{
				if (block) AudioAlignedFree(block);
				block = nullptr;
			}
		}

		IdInstrument Id() const
		{
			return IdInstrument(index, salt);
		}

		virtual ~InstrumentDescriptor()
		{
			FreeBlocks();
		}
		
		void Assign(IAudioSample* sample, const AudioSource3D& source, OS::IThreadControl& thread)
		{
			this->sample = sample;
			this->priority = source.priority; // Previously 'this->priority = priority', a self-assignment that kept the previous owner's priority
			this->cursor = 0; // Previously kept, so a reused instrument started where its last sample ended
			this->flags = 0;
			this->volume = source.volume;
			this->dopplerVelocity = source.dopplerVelocity;
			this->worldPosition = source.position;
			this->isSampleQueued = false;
			this->playCount = 0;
			this->stopCount = 0;
			this->waitingForLoad = !sample->IsLoaded();
			this->assignmentStart = Time::TickCount();

			if (!this->waitingForLoad)
			{
				SendPlayMessageOnThread(thread);
			}
		}

		// this method is only invoked from the concert thread via APCs
		void Play()
		{
			if (isSampleQueued)
			{
				// Already queued
				return;
			}

			monoVoice->StartPulling();

			if (!StreamCurrentBlock())
			{
				// Nothing was queued, so no OnSampleComplete will come to free the slot. Previously the slot leaked
				if (recycler) recycler->Recycle(Id());
			}
		}

		void SendPlayMessageOnThread(OS::IThreadControl& thread)
		{
			struct Anon
			{
				static void OnPlayMessage(InstrumentDescriptor* instrument)
				{
					instrument->stopCount = 0;
					instrument->Play();
					instrument->playCount = 0;
				}
			};
			thread.QueueAPC((OS::IThreadControl::FN_APC)Anon::OnPlayMessage, this);
		}

		void Stop()
		{
			this->stopCount++;
			this->playCount = 0;
		}

		bool StreamCurrentBlock()
		{
			isSampleQueued = false;

			if (stopCount > 0)
			{
				monoVoice->Stop();
				stopCount = 0;
				return false;
			}

			uint32 nSamples = SAMPLES_PER_BLOCK;

			int16* sampleBuffer = pcm_blocks[currentIndex];

			currentIndex = (currentIndex + 1) % PCM_BLOCK_COUNT;

			auto* sampleThisTick = this->sample;
			if (!sampleThisTick || !sampleThisTick->IsLoaded())
			{
				return true;
			}
			else
			{
				waitingForLoad = false;

				nSamples = sampleThisTick->ReadSamples(sampleBuffer, SAMPLES_PER_BLOCK, cursor);
				cursor += nSamples;

				if (nSamples == 0)
				{
					if (HasFlag(InstrumentFlag::Loop, flags))
					{
						nSamples = sampleThisTick->ReadSamples(sampleBuffer, SAMPLES_PER_BLOCK, cursor);
						if (nSamples == 0)
						{
							return true;
						}
					}
					else
					{
						monoVoice->Stop();
						return false;
					}
				}
			}
			
			monoVoice->QueueSample((uint8*)sampleBuffer, SAMPLES_PER_BLOCK * sizeof(int16), 0, nSamples);
			isSampleQueued = true;
			return true;
		}
	};

	// Private methods in this class indicate that they are run inside the concert thread
	class Concert3D : public IConcert3DSupervisor, public IConcertGoer, private IOSAudioVoiceCompletionHandler, private OS::IThreadJob, private IInstrumentRecycler
	{
		enum { MAX_VOICES = 255, STALE_ID_CAPACITY = 2 * MAX_VOICES };
		IAudioSampleDatabase& sampleDatabase;
		IOSAudioAPI& osAudio;
		IAudio3D& audio3Dprocessor;
		Matrix4x4 worldToGoer;

		// Ids of instruments that have finished, appended by the XAudio2 thread (sample exhausted), the concert thread (nothing to play) and
		// the loader thread (sample failed), and moved to freeIds by the assignment methods on the main thread. Guarded by staleSync.
		// Reserved up front so that the XAudio2 callback never allocates. Previously a one reader one writer ring, which three writers would corrupt
		std::vector<IdInstrument> staleIds;
		AutoFree<OS::ICriticalSection> staleSync;
		uint32 droppedStaleIds = 0;
		std::vector<IdInstrument> freeIds;
		std::array<InstrumentDescriptor, MAX_VOICES> instruments;
		IdInstrumentSaltType nextSalt = 1;
		AutoFree<OS::IThreadSupervisor> thread;
		uint32 maxVoices;
	public:
		Concert3D(IAudioSampleDatabase& refSampleDatabase, IOSAudioAPI& _audio, IAudio3D& _audio3Dprocessor):
			osAudio(_audio),
			sampleDatabase(refSampleDatabase),
			worldToGoer(Matrix4x4::Identity()),
			maxVoices(MAX_VOICES),
			audio3Dprocessor(_audio3Dprocessor),
			staleSync(OS::CreateCriticalSection())
		{
			staleIds.reserve(STALE_ID_CAPACITY);
			freeIds.reserve(MAX_VOICES);
			InitVectors();		

			thread = OS::CreateRococoThread(this, 0);
			thread->Resume();
		}

		virtual ~Concert3D()
		{
			// Stop the concert thread first, so that no queued Play message reaches a voice freed below
			thread = nullptr;

			// Stop every voice before destroying any, so XAudio2 is not calling back into one instrument while another is torn down
			for (auto& i : instruments)
			{
				if (i.monoVoice) i.monoVoice->Stop();
			}

			// Destroying a voice waits for its callbacks to return. The instruments' sample blocks are freed after this, in ~InstrumentDescriptor
			for (auto& i : instruments)
			{
				Rococo::Free(i.monoVoice);
				i.monoVoice = nullptr;
			}

			for (auto& i : instruments)
			{
				Rococo::Free(i.emitter);
				i.emitter = nullptr;
			}
		}

		void ThrowOnThreadError() override
		{
			int32 dbErrorCode;
			cstr dbError = sampleDatabase.GetLastError(dbErrorCode);
			if (dbError) Throw(dbErrorCode, "The audio sample database thread crashed with exception:\n%s", dbError);

			int32 concertErrorCode;
			cstr concertError = thread->GetErrorMessage(concertErrorCode);
			if (concertError)
			{
				Throw(concertErrorCode, "The Concert3D thread crashed with exception:\n%s", concertError);
			}
		}

		void InitVectors()
		{
			freeIds.clear();

			{
				OS::Lock lock(staleSync);
				staleIds.clear();
			}

			IdInstrumentIndexType counter = 1;
			for (auto& i : instruments)
			{
				i.recycler = this;
				i.audio3DProcessor = &audio3Dprocessor;
				i.index = counter++;
				i.salt = nextSalt;
				i.priority = 0x00000000;
				i.dopplerVelocity = Vec3{ 0,0,0 };
				if (!i.emitter) i.emitter = audio3Dprocessor.CreateEmitter();
				if (!i.monoVoice) i.monoVoice = osAudio.Create16bitVoice(44100, 1, *this, i);
			}

			for (auto i = instruments.begin(); i != instruments.end() && i->index <= maxVoices; i++)
			{
				freeIds.push_back(IdInstrument(i->index, i->salt));
			}

			std::reverse(freeIds.begin(), freeIds.end());
		}

		void SetMaxVoices(uint32 nVoices)
		{
			enum { HARD_LIMIT = 4095 };
			if (nVoices > HARD_LIMIT)
			{
				Throw(0, "%s. There is a hard maximum of 4095 voices", __ROCOCO_FUNCTION__);
			}

			size_t maximumRepresentableIds = 1 << sizeof(IdInstrument) << 3;

			if (nVoices > maximumRepresentableIds - 1)
			{
				Throw(0, "%s. There were more voices specified than can be represented with an IdInstrument", __ROCOCO_FUNCTION__);
			}

			this->maxVoices = (int32) nVoices;

			InitVectors();
		}

		InstrumentDescriptor& GetRef(IdInstrument goodId)
		{
			IdInstrumentIndexType index = goodId.Index() - 1;
			if (index >= instruments.size())
			{
				Throw(0, "%s: Bad index. Not a good id!", __ROCOCO_FUNCTION__);
			}
			
			auto& i = instruments[index];
			if (i.salt != goodId.Salt())
			{
				Throw(0, "%s: salt mismatch. Not a good id!", __ROCOCO_FUNCTION__);
			}

			return i;
		}

		InstrumentDescriptor* TryGetRef(IdInstrument id)
		{
			if (!id) return nullptr;

			IdInstrumentIndexType index = id.Index() - 1;
			if (index >= instruments.size())
			{
				return nullptr;
			}

			auto& i = instruments[index];
			return i.salt == id.Salt() ? &i : nullptr;
		}

		IdInstrument AssignFreeInstrument(IdSample sampleId, const Rococo::Audio::AudioSource3D& source) override
		{
			IAudioSample* sample = sampleDatabase.Find(sampleId);

			if (!sample)
			{
				Throw(0, "AssignFreeInstrument([sampleId=%lld], %d]). bad sampleId", sampleId.value, source.priority);
			}

			if (source.priority <= 0)
			{
				Throw(0, "AssignFreeInstrument([id=%lld], [priority=%d]). priority must be > 0", sampleId.value, source.priority);
			}

			CollectStaleIds();

			while (!freeIds.empty())
			{
				IdInstrument id = freeIds.back();
				freeIds.pop_back();

				// A free id whose salt has moved on belongs to an instrument that was taken by priority since it was freed
				auto* i = TryGetRef(id);
				if (i)
				{
					return Reassign(*i, *sample, source);
				}
			}

			return IdInstrument::None();
		}

		static bool Contains(const std::vector<IdInstrument>& ids, IdInstrument id)
		{
			for (auto j : ids)
			{
				if (j.Index() == id.Index() && j.Salt() == id.Salt()) return true;
			}
			return false;
		}

		// Moves the stale ids to freeIds, dropping ids that are no longer current and duplicates
		void CollectStaleIds()
		{
			OS::Lock lock(staleSync);
			for (auto id : staleIds)
			{
				if (TryGetRef(id) && !Contains(freeIds, id))
				{
					freeIds.push_back(id);
				}
			}
			staleIds.clear();
		}

		// Called on any thread
		void Recycle(IdInstrument id) override
		{
			OS::Lock lock(staleSync);
			if (Contains(staleIds, id))
			{
				return;
			}

			if (staleIds.size() < staleIds.capacity())
			{
				staleIds.push_back(id);
			}
			else
			{
				// Not reachable in practice, as the main thread empties the list on every assignment. The slot can still be taken by priority
				droppedStaleIds++;
			}
		}

		// Every assignment gives the instrument a new salt, so ids from earlier assignments of the slot are rejected.
		// Previously a slot reused from the free list kept its salt, so an old id controlled the new sound
		void BumpSalt(InstrumentDescriptor& i)
		{
			i.salt = nextSalt++;
			if (nextSalt == 0) nextSalt = 1;
		}

		void Set3DParameters(InstrumentDescriptor& i, const Rococo::Audio::AudioSource3D& source)
		{
			Audio3DObjectFrame frame;
			frame.dopplerVelocity = source.dopplerVelocity;
			frame.facingDirection = Vec3{ 0,0,1.0f };
			frame.position = source.position;
			frame.upDirection = Vec3{ 0, 0, 1.0f };
			i.emitter->SetFrame(frame);
			audio3Dprocessor.ComputeDSP(*i.emitter);
			auto& dsp = i.emitter->Dsp();
			i.monoVoice->Set3DParameters(dsp);
		}

		// Used by all three assignment paths. Previously the priority paths skipped the 3D set-up, so a stolen instrument played with its previous owner's position
		IdInstrument Reassign(InstrumentDescriptor& i, IAudioSample& sample, const Rococo::Audio::AudioSource3D& source)
		{
			BumpSalt(i);
			Set3DParameters(i, source);
			i.Assign(&sample, source, *thread);
			return i.Id();
		}

		IdInstrument GetInstrumentWithLeastPriority(int& leastPriority) const
		{
			auto& i0 = instruments[0];

			IdInstrument id = IdInstrument(i0.index, i0.salt);
			leastPriority = i0.priority;

			for (auto& i : instruments)
			{
				if (i.priority < leastPriority)
				{
					leastPriority = i.priority;
					id = IdInstrument(i.index, i.salt);
				}
			}

			return id;
		}

		IdInstrument AssignInstrumentByPriority(IdSample sampleId, const Rococo::Audio::AudioSource3D& source) override
		{
			IAudioSample* sample = sampleDatabase.Find(sampleId);

			if (!sample)
			{
				Throw(0, "AssignInstrumentByPriority([sampleId=%lld], %d]). bad sampleId", sampleId.value, source.priority);
			}

			if (source.priority <= 0)
			{
				Throw(0, "AssignInstrumentByPriority([id=%lld], [priority=%d]). priority must be > 0", sampleId.value, source.priority);
			}

			auto id = AssignFreeInstrument(sampleId, source);
			if (id) return id;

			int leastPriority;
			IdInstrument idLeastPriority = GetInstrumentWithLeastPriority(OUT leastPriority);
			if (source.priority >= leastPriority)
			{
				auto& i = GetRef(idLeastPriority);
				return Reassign(i, *sample, source);
			}

			return IdInstrument::None();
		}

		IdInstrument AssignInstrumentAlways(IdSample sampleId, const Rococo::Audio::AudioSource3D& source)
		{
			IAudioSample* sample = sampleDatabase.Find(sampleId);

			if (!sample)
			{
				Throw(0, "AssignInstrumentAlways([sampleId=%lld], %d]). bad sampleId", sampleId.value, source.priority);
			}

			if (source.priority <= 0)
			{
				Throw(0, "AssignInstrumentAlways([id=%lld], [priority=%d]). priority must be > 0", sampleId.value, source.priority);
			}

			IdInstrument id = AssignInstrumentByPriority(sampleId, source);
			if (id) return id;

			int leastPriority;
			IdInstrument idLeastPriority = GetInstrumentWithLeastPriority(OUT leastPriority);

			auto& i = GetRef(idLeastPriority);
			return Reassign(i, *sample, source);
		}

		// Frees the instrument slot when the current sample has completed
		bool FreeAtEnd(IdInstrument id) override
		{
			auto* i = TryGetRef(id);
			if (!i)
			{
				return false;
			}
			else
			{
				i->flags |= (int32) InstrumentFlag::FreeAtEnd;
				return true;
			}
		}

		// Frees the instrument if the current output is silent
		bool FreeIfSilent(IdInstrument id) override
		{
			auto* i = TryGetRef(id);
			if (!i)
			{
				return false;
			}
			else
			{
				i->flags |= (int32)InstrumentFlag::FreeIfSilent;
				return true;
			}
		}

		// Retrieves the friendly name/path supplied at assignment
		bool GetName(IdInstrument id, U8FilePath& name) override
		{
			auto* i = TryGetRef(id);
			if (!i || !i->sample)
			{
				name.buf[0] = 0;
				return false;
			}
			else
			{
				CopyString(name.buf, U8FilePath::CAPACITY, i->sample->Name());
				return true;
			}
		}

		bool GetPriority(IdInstrument id, OUT int& priority) override
		{
			auto* i = TryGetRef(id);
			if (!i)
			{
				priority = 0;
				return false;
			}
			else
			{
				priority = i->priority;
				return true;
			}
		}

		bool Play(IdInstrument id) override
		{
			auto* i = TryGetRef(id);
			if (!i)
			{
				return false;
			}
			else
			{
				i->stopCount = 0;
				i->SendPlayMessageOnThread(*thread);
				return true;
			}
		}

		bool Pause(IdInstrument id) override
		{
			auto* i = TryGetRef(id);
			if (!i)
			{
				return false;
			}
			else
			{
				return true;
			}
		}

		bool Stop(IdInstrument id, bool andFree) override
		{
			UNUSED(andFree);

			auto* i = TryGetRef(id);
			if (!i)
			{
				return false;
			}
			else
			{
				i->Stop();
				return true;
			}
		}

		bool SetSample(IdInstrument id, IdSample sampleId) override
		{
			auto* sample = sampleDatabase.Find(sampleId);

			auto* i = TryGetRef(id);
			if (!i)
			{
				return false;
			}
			else
			{
				i->sample = sample;
				return true;
			}
		}

		// Sets the volume of the source material
		bool SetVolume(IdInstrument id, float volume) override
		{
			auto* i = TryGetRef(id);
			if (!i)
			{
				return false;
			}
			else
			{
				i->volume = volume;
				return true;
			}
		}

		// Sets the doppler velocity of the source instrument's sound. Note that the position of the instrument itself does not update over time 
		bool SetDopplerVelocity(IdInstrument id, cr_vec3 velocity) override
		{
			auto* i = TryGetRef(id);
			if (!i)
			{
				return false;
			}
			else
			{
				i->dopplerVelocity = velocity;
				return true;
			}
		}

		// Sets the location of the source instrument in world space
		bool SetPosition(IdInstrument id, cr_vec3 position)
		{
			auto* i = TryGetRef(id);
			if (!i)
			{
				
				return false;
			}
			else
			{
				i->worldPosition = position;
				return true;
			}
		}

		IConcertGoer& Goer()
		{
			return *this;
		}

		void SetOrientation(cr_m4x4 worldToGoer) override
		{
			this->worldToGoer = worldToGoer;
		}

		void Free() override
		{
			delete this;
		}

	private:

		void OnSampleComplete(IOSAudioVoice&, IAudioVoiceContext& context) override
		{
			auto& i = static_cast<InstrumentDescriptor&>(context);
			if (!i.StreamCurrentBlock())
			{
				Recycle(i.Id());
			}
		}

		void OnGrossChange()
		{
			for (auto& i : instruments)
			{
				if (i.playCount > 0)
				{
					i.playCount = 0;
					i.Play();
				}
			}
		}

		void SendGrossChangeMessageToThread()
		{
			struct ANON
			{
				static void OnGrossChangeMessage(Concert3D* This)
				{
					This->OnGrossChange();
				}
			};
			thread->QueueAPC((OS::IThreadControl::FN_APC)ANON::OnGrossChangeMessage, this);
		}

		void OnSampleLoaded(IAudioSample& sample) override
		{
			int nChanges = 0;
			// Generally samples will not be reloaded too frequently, so the cost of enumerating all voices here should not be significant
			for (auto& i : instruments)
			{
				if (i.sample == &sample && i.waitingForLoad)
				{
					nChanges++;
					// We increment playCount to flag that we want to play the sample, but we do not do significant play logic here as we are in a thread foreign to our knowledge of the internals of this class
					i.playCount++;
				}
			}

			if (nChanges > 0) SendGrossChangeMessageToThread();
		}

		void OnSampleFailed(IAudioSample& sample) override
		{
			// Called on the sample loader thread. Instruments waiting for a sample that will never load are freed. Previously they waited forever
			for (auto& i : instruments)
			{
				if (i.sample == &sample && i.waitingForLoad)
				{
					i.waitingForLoad = false;
					Recycle(i.Id());
				}
			}
		}

		uint32 RunThread(OS::IThreadControl& tc) override
		{
			tc.SetRealTimePriority();

			while (tc.IsRunning())
			{
				tc.SleepUntilAysncEvent(1000);
			}

			return 0;
		}
	};
}

namespace Rococo::Audio
{
	ROCOCO_AUDIO_API IConcert3DSupervisor* CreateConcert(IAudioSampleDatabase& database, IOSAudioAPI& osAPI, IAudio3D& audio3D)
	{
		if (database.NumberOfChannels() != 1)
		{
			Throw(0, "%s: database channel count must be 1, i.e a mono sample database", __ROCOCO_FUNCTION__);
		}
		return new Concert3D(database, osAPI, audio3D);
	}
}