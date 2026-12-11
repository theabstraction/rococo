#include <rococo.dolls.skinning.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <vector>
#include <math.h>
#include <string.h>
#include <algorithm>

// Samples animations into skeleton poses. See the notes on timing in rococo.dolls.skinning.h

using namespace Rococo::Dolls::Geometry;
using namespace Rococo::Dolls::Animation;

namespace Rococo::Dolls::Skinning
{
	AnimationFrames ComputeAnimationFrames(int32 frameCount, float framesPerSecond, float timeSeconds, bool loop)
	{
		if (frameCount <= 0)
		{
			Throw(0, "%s: frameCount = %d", __FUNCTION__, frameCount);
		}

		if (frameCount == 1)
		{
			return { 0, 0, 0.0f };
		}

		if (!(framesPerSecond > 0.0f))
		{
			Throw(0, "%s: framesPerSecond = %f for an animation of %d frames", __FUNCTION__, framesPerSecond, frameCount);
		}

		if (!isfinite(timeSeconds))
		{
			timeSeconds = 0;
		}

		// Doubles keep the fractional frame accurate in long running playbacks
		double position = (double)timeSeconds * (double)framesPerSecond;

		if (loop)
		{
			double period = (double)frameCount;
			position = fmod(position, period);
			if (position < 0)
			{
				position += period;
			}

			if (position >= period)
			{
				position = 0; // Rounding of a tiny negative number
			}

			int32 a = (int32)floor(position);
			if (a > frameCount - 1)
			{
				a = frameCount - 1;
			}

			int32 b = (a + 1) % frameCount;
			return { a, b, (float)(position - (double)a) };
		}

		double lastFrame = (double)(frameCount - 1);
		if (position <= 0)
		{
			return { 0, 0, 0.0f };
		}

		if (position >= lastFrame)
		{
			return { frameCount - 1, frameCount - 1, 0.0f };
		}

		int32 a = (int32)floor(position);
		return { a, a + 1, (float)(position - (double)a) };
	}

	float NormalizeAnimationTime(const IDollAnimation& animation, float timeSeconds, bool loop)
	{
		int32 frameCount = animation.FrameCount();
		float fps = animation.FramesPerSecond();

		if (frameCount <= 1 || !(fps > 0.0f) || !isfinite(timeSeconds))
		{
			return 0;
		}

		if (loop)
		{
			double period = (double)frameCount / (double)fps;
			double t = fmod((double)timeSeconds, period);
			if (t < 0)
			{
				t += period;
			}

			if (t >= period)
			{
				t = 0;
			}

			return (float)t;
		}

		float lastFrameTime = (float)((double)(frameCount - 1) / (double)fps);
		if (timeSeconds < 0)
		{
			return 0;
		}

		return timeSeconds > lastFrameTime ? lastFrameTime : timeSeconds;
	}

	struct AnimationBinding : IAnimationBinding
	{
		const IDollAnimation& animation;
		std::vector<const IDollBoneChannel*> channels;
		int32 matchedBoneCount = 0;

		AnimationBinding(const IDollAnimation& _animation, ArrayInternal<Bone> bones) : animation(_animation)
		{
			channels.resize(bones.nElements);

			for (size_t i = 0; i < bones.nElements; i++)
			{
				channels[i] = animation.FindChannel(bones.data[i].boneName);
				if (channels[i])
				{
					matchedBoneCount++;
				}
			}
		}

		void Free() override
		{
			delete this;
		}

		const IDollAnimation& Animation() const override
		{
			return animation;
		}

		int32 BoneCount() const override
		{
			return (int32)channels.size();
		}

		const IDollBoneChannel* Channel(int32 bone) const override
		{
			if (bone < 0 || bone >= BoneCount())
			{
				Throw(0, "AnimationBinding::Channel: bone index %d was not in the range 0 to %d", bone, BoneCount() - 1);
			}
			return channels[bone];
		}

		int32 MatchedBoneCount() const override
		{
			return matchedBoneCount;
		}
	};

	IAnimationBinding* CreateAnimationBinding(const IDollAnimation& animation, ArrayInternal<Bone> bones)
	{
		return new AnimationBinding(animation, bones);
	}

	static Transform ToTransform(const Frame& f)
	{
		return { f.rotation, f.scale, f.position };
	}

	// Gets the local transform of the bone in the animation at the frames. Returns false if the animation does not animate the bone, in which case the bone is at its bind pose
	static bool TryGetBoneTransform(const IAnimationBinding& binding, const AnimationFrames& frames, int32 bone, Transform& t)
	{
		const IDollBoneChannel* channel = binding.Channel(bone);
		if (!channel)
		{
			return false;
		}

		auto keys = channel->GetFrameArray();

		if (keys.nElements == 0)
		{
			return false;
		}

		if (keys.nElements == 1)
		{
			t = ToTransform(keys.data[0]);
			return true;
		}

		const IDollAnimation& animation = binding.Animation();

		if (keys.nElements != (size_t)animation.FrameCount())
		{
			Throw(0, "%s: channel %s has %llu frames, but the animation has %d", __FUNCTION__, channel->BoneName(), (unsigned long long)keys.nElements, animation.FrameCount());
		}

		const Frame& a = keys.data[frames.frameA];
		const Frame& b = keys.data[frames.frameB];

		if (frames.blend <= 0.0f)
		{
			t = ToTransform(a);
		}
		else
		{
			t.translation = Lerp(a.position, b.position, frames.blend);
			t.scale = Lerp(a.scale, b.scale, frames.blend);
			t.rotation = InterpolateRotations(a.rotation, b.rotation, frames.blend);
		}

		return true;
	}

	void SampleAnimation(const IAnimationBinding& binding, float timeSeconds, bool loop, ISkeletonPose& pose)
	{
		int32 boneCount = binding.BoneCount();
		if (pose.BoneCount() != boneCount)
		{
			Throw(0, "%s: the pose has %d bones, but the animation was bound to a skeleton of %d bones", __FUNCTION__, pose.BoneCount(), boneCount);
		}

		const IDollAnimation& animation = binding.Animation();
		AnimationFrames frames = ComputeAnimationFrames(animation.FrameCount(), animation.FramesPerSecond(), timeSeconds, loop);

		for (int32 bone = 0; bone < boneCount; bone++)
		{
			Transform t;
			if (TryGetBoneTransform(binding, frames, bone, t))
			{
				pose.SetLocalTransform(bone, t);
			}
			else
			{
				pose.ClearLocalTransform(bone);
			}
		}
	}

	// ---- Crossfading and body slots ----

	// The local transform of a bone as it is on show. If overrides is false the bone is at its bind pose, and the transform is not meaningful
	struct BoneSample
	{
		Transform transform;
		bool overrides = false;
	};

	// A playing animation and its clock
	struct PlayingLayer
	{
		AutoFree<IAnimationBinding> binding;
		float time = 0;
		float speed = 1.0f;
		bool loop = false;

		// Moves the clock on and returns true if it changed
		bool Advance(float dtSeconds)
		{
			if (!binding || speed == 0.0f)
			{
				return false;
			}

			float newTime = NormalizeAnimationTime(binding->Animation(), time + dtSeconds * speed, loop);
			if (newTime == time)
			{
				return false;
			}

			time = newTime;
			return true;
		}

		[[nodiscard]] AnimationFrames Frames() const
		{
			const IDollAnimation& animation = binding->Animation();
			return ComputeAnimationFrames(animation.FrameCount(), animation.FramesPerSecond(), time, loop);
		}

		// The bone as the animation has it at the frames, or the fallback if the animation does not animate it
		void SampleBone(const AnimationFrames& frames, int32 bone, const BoneSample& fallback, OUT BoneSample& sample) const
		{
			if (TryGetBoneTransform(*binding, frames, bone, sample.transform))
			{
				sample.overrides = true;
			}
			else
			{
				sample = fallback;
			}
		}
	};

	// What the animation being faded out of is
	enum class FadeSource
	{
		Fallback, // what the slot shows when it plays nothing: the bind pose for the FullBody, the fallback slot for the others
		Playing,  // outgoing is still running
		Captured  // a pose that was on show when a new blend started
	};

	// The playback of one body slot
	struct SlotPlayback
	{
		PlayingLayer incoming;
		PlayingLayer outgoing;
		FadeSource fadeSource = FadeSource::Fallback;
		std::vector<BoneSample> captured;

		bool blending = false;
		float blendElapsed = 0;
		float blendDuration = 0;

		[[nodiscard]] bool IsActive() const
		{
			return incoming.binding || blending;
		}

		[[nodiscard]] float BlendWeight() const
		{
			if (!blending)
			{
				return 1.0f;
			}

			float x = blendElapsed / blendDuration;
			x = x < 0 ? 0 : (x > 1.0f ? 1.0f : x);
			return x * x * (3.0f - 2.0f * x);
		}

		void EndBlend()
		{
			blending = false;
			blendElapsed = 0;
			blendDuration = 0;
			fadeSource = FadeSource::Fallback;
			outgoing.binding = (IAnimationBinding*) nullptr;
		}

		bool Advance(float dtSeconds)
		{
			bool changed = incoming.Advance(dtSeconds);

			if (blending)
			{
				// The outgoing animation keeps running while it is faded out
				(void) outgoing.Advance(dtSeconds);

				blendElapsed += dtSeconds;
				if (blendElapsed >= blendDuration)
				{
					EndBlend();
				}

				changed = true;
			}

			return changed;
		}
	};

	struct AnimationMixer : IAnimationMixer
	{
		std::vector<Strings::HString> boneNames; // so that animations can be bound later, without relying on the lifetime of the caller's bones
		std::vector<Bone> bones;

		SlotPlayback slots[ANIMATION_SLOT_COUNT];

		// The root bones given to each slot by SetSlotBones. Those of the FullBody are not used
		std::vector<int32> slotRoots[ANIMATION_SLOT_COUNT];

		// owners[bone] is the slot that owns the bone
		std::vector<EAnimationSlot> owners;

		// The bones each slot plays on: those it owns, and those of the slots that fall back to it. The FullBody plays on every bone
		std::vector<int32> domains[ANIMATION_SLOT_COUNT];

		// Every bone at the bind pose, the fallback of the FullBody
		std::vector<BoneSample> bindSamples;

		AnimationMixer(ArrayInternal<Bone> _bones)
		{
			if (_bones.nElements == 0)
			{
				Throw(0, "CreateAnimationMixer: the skeleton had no bones");
			}

			boneNames.reserve(_bones.nElements);
			for (size_t i = 0; i < _bones.nElements; i++)
			{
				boneNames.push_back(Strings::HString(_bones.data[i].boneName));
			}

			bones.assign(_bones.data, _bones.data + _bones.nElements);
			for (size_t i = 0; i < bones.size(); i++)
			{
				bones[i].boneName = (cstr)boneNames[i];
			}

			bindSamples.resize(bones.size());
			ComputeOwners();
		}

		void Free() override
		{
			delete this;
		}

		[[nodiscard]] static int32 SlotIndex(cstr functionName, EAnimationSlot slot)
		{
			int32 index = (int32)slot;
			if (index < 0 || index >= ANIMATION_SLOT_COUNT)
			{
				Throw(0, "%s: %d is not an EAnimationSlot", functionName, index);
			}
			return index;
		}

		[[nodiscard]] int32 FindBone(cstr name) const
		{
			for (size_t i = 0; i < boneNames.size(); i++)
			{
				if (strcmp((cstr)boneNames[i], name) == 0)
				{
					return (int32)i;
				}
			}
			return -1;
		}

		// Works out which slot owns each bone, the most specific slot whose subtrees have it, and the bones each slot plays on. Parents precede their children, so a single pass marks a subtree
		void ComputeOwners()
		{
			size_t nBones = bones.size();
			owners.assign(nBones, EAnimationSlot::FullBody);

			std::vector<uint8> inSubtree(nBones);
			for (int32 s = 1; s < ANIMATION_SLOT_COUNT; s++)
			{
				std::fill(inSubtree.begin(), inSubtree.end(), (uint8)0);
				for (int32 root : slotRoots[s])
				{
					inSubtree[root] = 1;
				}

				for (size_t b = 0; b < nBones; b++)
				{
					int32 parent = bones[b].parentBoneId;
					if (parent >= 0 && parent < (int32)b && inSubtree[parent])
					{
						inSubtree[b] = 1;
					}

					if (inSubtree[b])
					{
						owners[b] = (EAnimationSlot)s;
					}
				}
			}

			for (auto& domain : domains)
			{
				domain.clear();
			}

			for (size_t b = 0; b < nBones; b++)
			{
				for (EAnimationSlot s = owners[b]; ; s = GetFallbackSlot(s))
				{
					domains[(int32)s].push_back((int32)b);
					if (s == EAnimationSlot::FullBody)
					{
						break;
					}
				}
			}
		}

		int32 SetSlotBones(EAnimationSlot slot, cstr rootBones) override
		{
			int32 index = SlotIndex(__FUNCTION__, slot);
			if (slot == EAnimationSlot::FullBody)
			{
				Throw(0, "%s: the FullBody slot always has every bone, so it cannot be given bones", __FUNCTION__);
			}

			std::vector<int32> roots;
			cstr p = rootBones ? rootBones : "";
			char name[128];
			while (*p)
			{
				while (*p == ' ' || *p == ',' || *p == '\t') p++;
				if (!*p) break;

				size_t len = 0;
				while (p[len] && p[len] != ' ' && p[len] != ',' && p[len] != '\t') len++;
				if (len >= sizeof(name))
				{
					Throw(0, "%s: a bone name given to the %s slot in '%s' was too long", __FUNCTION__, GetSlotName(slot), rootBones);
				}

				memcpy(name, p, len);
				name[len] = 0;
				p += len;

				int32 bone = FindBone(name);
				if (bone < 0)
				{
					Throw(0, "%s: the %s slot was given the bone '%s', but the skeleton has no bone of that name", __FUNCTION__, GetSlotName(slot), name);
				}
				roots.push_back(bone);
			}

			if (roots.empty())
			{
				Throw(0, "%s: the %s slot was given no bones. Name at least one root bone, such as the root of the legs for the LowerBody", __FUNCTION__, GetSlotName(slot));
			}

			slotRoots[index] = roots;
			ComputeOwners();
			return SlotBoneCount(slot);
		}

		int32 SlotBoneCount(EAnimationSlot slot) const override
		{
			(void) SlotIndex(__FUNCTION__, slot);
			int32 count = 0;
			for (EAnimationSlot owner : owners)
			{
				if (owner == slot) count++;
			}
			return count;
		}

		EAnimationSlot BoneSlot(cstr boneName) const override
		{
			int32 bone = FindBone(boneName ? boneName : "");
			if (bone < 0)
			{
				Throw(0, "%s: the skeleton has no bone '%s'", __FUNCTION__, boneName ? boneName : "<null>");
			}
			return owners[bone];
		}

		bool IsPlaying() const override
		{
			return IsSlotPlaying(EAnimationSlot::FullBody);
		}

		bool IsBlending() const override
		{
			return IsSlotBlending(EAnimationSlot::FullBody);
		}

		float BlendWeight() const override
		{
			return slots[0].BlendWeight();
		}

		const IDollAnimation* CurrentAnimation() const override
		{
			return SlotAnimation(EAnimationSlot::FullBody);
		}

		float Time() const override
		{
			return SlotTime(EAnimationSlot::FullBody);
		}

		bool IsSlotPlaying(EAnimationSlot slot) const override
		{
			return slots[SlotIndex(__FUNCTION__, slot)].incoming.binding;
		}

		bool IsSlotBlending(EAnimationSlot slot) const override
		{
			return slots[SlotIndex(__FUNCTION__, slot)].blending;
		}

		const IDollAnimation* SlotAnimation(EAnimationSlot slot) const override
		{
			const SlotPlayback& p = slots[SlotIndex(__FUNCTION__, slot)];
			return p.incoming.binding ? &p.incoming.binding->Animation() : nullptr;
		}

		float SlotTime(EAnimationSlot slot) const override
		{
			const SlotPlayback& p = slots[SlotIndex(__FUNCTION__, slot)];
			return p.incoming.binding ? p.incoming.time : 0.0f;
		}

		ArrayInternal<Bone> BoneArray() const
		{
			return { bones.data(), bones.size() };
		}

		// Makes what the slot shows the thing to fade from, and starts a blend. The incoming animation is then replaced by the caller
		void BeginFade(int32 index, float blendSeconds)
		{
			SlotPlayback& p = slots[index];
			if (p.blending)
			{
				std::vector<BoneSample> results[ANIMATION_SLOT_COUNT];
				const std::vector<BoneSample>* shown[ANIMATION_SLOT_COUNT];
				EvaluateSlots(results, shown);
				std::vector<BoneSample> onShow = *shown[index];
				p.captured.swap(onShow);
				p.outgoing.binding = (IAnimationBinding*) nullptr;
				p.fadeSource = FadeSource::Captured;
			}
			else if (p.incoming.binding)
			{
				p.outgoing.binding = p.incoming.binding.Detach();
				p.outgoing.time = p.incoming.time;
				p.outgoing.speed = p.incoming.speed;
				p.outgoing.loop = p.incoming.loop;
				p.fadeSource = FadeSource::Playing;
			}
			else
			{
				p.fadeSource = FadeSource::Fallback;
			}

			p.blending = true;
			p.blendElapsed = 0;
			p.blendDuration = blendSeconds;
		}

		static void ValidateBlend(cstr functionName, float blendSeconds)
		{
			if (!isfinite(blendSeconds) || blendSeconds < 0.0f)
			{
				Throw(0, "%s: blendSeconds was %f. It has to be zero or more", functionName, blendSeconds);
			}
		}

		int32 Play(const IDollAnimation& animation, bool loop, float speed, float blendSeconds) override
		{
			return PlaySlot(EAnimationSlot::FullBody, animation, loop, speed, blendSeconds);
		}

		int32 PlaySlot(EAnimationSlot slot, const IDollAnimation& animation, bool loop, float speed, float blendSeconds) override
		{
			int32 index = SlotIndex(__FUNCTION__, slot);
			if (slot != EAnimationSlot::FullBody && slotRoots[index].empty())
			{
				Throw(0, "%s: the %s slot has no bones. Give it the root bones of its part of the body with SetSlotBones (IDollHouse.SetAnimationSlotBones in script) before playing animations on it", __FUNCTION__, GetSlotName(slot));
			}

			if (!isfinite(speed))
			{
				Throw(0, "%s: speed was not a finite number", __FUNCTION__);
			}

			ValidateBlend(__FUNCTION__, blendSeconds);

			AutoFree<IAnimationBinding> binding = CreateAnimationBinding(animation, BoneArray());
			int32 matchedBones = 0;
			for (int32 bone : domains[index])
			{
				if (binding->Channel(bone))
				{
					matchedBones++;
				}
			}

			if (matchedBones == 0)
			{
				if (slot == EAnimationSlot::FullBody)
				{
					Throw(0, "%s: none of the %d channels of the animation matched a bone of the skeleton", __FUNCTION__, animation.ChannelCount());
				}
				else
				{
					Throw(0, "%s: none of the %d channels of the animation matched a bone of the %s slot", __FUNCTION__, animation.ChannelCount(), GetSlotName(slot));
				}
			}

			SlotPlayback& p = slots[index];
			if (blendSeconds > 0.0f)
			{
				BeginFade(index, blendSeconds);
			}
			else
			{
				p.EndBlend();
			}

			p.incoming.binding = binding.Detach();
			p.incoming.time = 0;
			p.incoming.speed = speed;
			p.incoming.loop = loop;
			return matchedBones;
		}

		void Stop(float blendSeconds) override
		{
			StopSlot(EAnimationSlot::FullBody, blendSeconds);
		}

		void StopSlot(EAnimationSlot slot, float blendSeconds) override
		{
			int32 index = SlotIndex(__FUNCTION__, slot);
			ValidateBlend(__FUNCTION__, blendSeconds);

			SlotPlayback& p = slots[index];
			if (!p.IsActive())
			{
				return;
			}

			if (blendSeconds > 0.0f)
			{
				BeginFade(index, blendSeconds);
			}
			else
			{
				p.EndBlend();
			}

			p.incoming.binding = (IAnimationBinding*) nullptr;
			p.incoming.time = 0;
		}

		void SetTime(float seconds) override
		{
			SetSlotTime(EAnimationSlot::FullBody, seconds);
		}

		void SetSlotTime(EAnimationSlot slot, float seconds) override
		{
			SlotPlayback& p = slots[SlotIndex(__FUNCTION__, slot)];
			if (!p.incoming.binding)
			{
				if (slot == EAnimationSlot::FullBody)
				{
					Throw(0, "%s: no animation is playing", __FUNCTION__);
				}
				Throw(0, "%s: no animation is playing on the %s slot", __FUNCTION__, GetSlotName(slot));
			}

			p.incoming.time = NormalizeAnimationTime(p.incoming.binding->Animation(), seconds, p.incoming.loop);
		}

		bool Advance(float dtSeconds) override
		{
			if (!isfinite(dtSeconds) || dtSeconds <= 0.0f)
			{
				return false;
			}

			bool changed = false;
			for (auto& p : slots)
			{
				if (p.Advance(dtSeconds))
				{
					changed = true;
				}
			}

			return changed;
		}

		static void Mix(const BoneSample& from, const BoneSample& to, float weight, const Transform& bind, BoneSample& result)
		{
			if (!from.overrides && !to.overrides)
			{
				result.overrides = false;
				return;
			}

			const Transform& a = from.overrides ? from.transform : bind;
			const Transform& b = to.overrides ? to.transform : bind;

			result.overrides = true;
			result.transform.translation = Lerp(a.translation, b.translation, weight);
			result.transform.scale = Lerp(a.scale, b.scale, weight);
			result.transform.rotation = InterpolateRotations(a.rotation, b.rotation, weight);
		}

		// What the slot shows on the bones it plays on, given what its fallback shows. The other bones are copied from the fallback
		void EvaluateSlot(int32 index, const std::vector<BoneSample>& fallback, OUT std::vector<BoneSample>& result) const
		{
			const SlotPlayback& p = slots[index];
			result = fallback;

			AnimationFrames incomingFrames{ 0, 0, 0.0f };
			if (p.incoming.binding)
			{
				incomingFrames = p.incoming.Frames();
			}

			bool fromPlaying = p.blending && p.fadeSource == FadeSource::Playing && p.outgoing.binding;
			AnimationFrames outgoingFrames{ 0, 0, 0.0f };
			if (fromPlaying)
			{
				outgoingFrames = p.outgoing.Frames();
			}

			float weight = p.BlendWeight();

			for (int32 bone : domains[index])
			{
				const BoneSample& below = fallback[bone];

				BoneSample to = below;
				if (p.incoming.binding)
				{
					p.incoming.SampleBone(incomingFrames, bone, below, OUT to);
				}

				if (!p.blending)
				{
					result[bone] = to;
					continue;
				}

				BoneSample from = below;
				switch (p.fadeSource)
				{
				case FadeSource::Playing:
					if (fromPlaying)
					{
						p.outgoing.SampleBone(outgoingFrames, bone, below, OUT from);
					}
					break;
				case FadeSource::Captured:
					if (bone < (int32)p.captured.size())
					{
						from = p.captured[bone];
					}
					break;
				case FadeSource::Fallback:
					break;
				}

				Mix(from, to, weight, bones[bone].transform, result[bone]);
			}
		}

		// Evaluates the slots in order: a fallback always has a lower index than the slots that fall back to it. shown[s] is what slot s shows: results[s] if it is playing or blending, else what its fallback shows
		void EvaluateSlots(std::vector<BoneSample> (&results)[ANIMATION_SLOT_COUNT], const std::vector<BoneSample>* (&shown)[ANIMATION_SLOT_COUNT]) const
		{
			for (int32 s = 0; s < ANIMATION_SLOT_COUNT; s++)
			{
				const std::vector<BoneSample>& fallback = s == 0 ? bindSamples : *shown[(int32)GetFallbackSlot((EAnimationSlot)s)];
				if (!slots[s].IsActive())
				{
					shown[s] = &fallback;
					continue;
				}

				EvaluateSlot(s, fallback, OUT results[s]);
				shown[s] = &results[s];
			}
		}

		// Fills the samples with the local transform of every bone as they are on show: each bone as the slot that owns it shows it
		void Evaluate(std::vector<BoneSample>& samples) const
		{
			std::vector<BoneSample> results[ANIMATION_SLOT_COUNT];
			const std::vector<BoneSample>* shown[ANIMATION_SLOT_COUNT];
			EvaluateSlots(results, shown);

			samples.resize(bones.size());
			for (size_t b = 0; b < bones.size(); b++)
			{
				samples[b] = (*shown[(int32)owners[b]])[b];
			}
		}

		void Sample(ISkeletonPose& pose) const override
		{
			if (pose.BoneCount() != (int32)bones.size())
			{
				Throw(0, "%s: the pose has %d bones, but the mixer was made for a skeleton of %llu bones", __FUNCTION__, pose.BoneCount(), (unsigned long long)bones.size());
			}

			std::vector<BoneSample> samples;
			Evaluate(samples);

			for (int32 bone = 0; bone < (int32)samples.size(); bone++)
			{
				if (samples[bone].overrides)
				{
					pose.SetLocalTransform(bone, samples[bone].transform);
				}
				else
				{
					pose.ClearLocalTransform(bone);
				}
			}
		}
	};

	IAnimationMixer* CreateAnimationMixer(ArrayInternal<Bone> bones)
	{
		return new AnimationMixer(bones);
	}
}

namespace Rococo::Dolls
{
	cstr GetSlotName(EAnimationSlot slot)
	{
		switch (slot)
		{
		case EAnimationSlot::FullBody:  return "FullBody";
		case EAnimationSlot::LowerBody: return "LowerBody";
		case EAnimationSlot::UpperBody: return "UpperBody";
		case EAnimationSlot::Head:      return "Head";
		}

		Throw(0, "%s: %d is not an EAnimationSlot", __FUNCTION__, (int32)slot);
	}

	EAnimationSlot GetFallbackSlot(EAnimationSlot slot)
	{
		switch (slot)
		{
		case EAnimationSlot::FullBody:  return EAnimationSlot::FullBody;
		case EAnimationSlot::LowerBody: return EAnimationSlot::FullBody;
		case EAnimationSlot::UpperBody: return EAnimationSlot::FullBody;
		case EAnimationSlot::Head:      return EAnimationSlot::UpperBody;
		}

		Throw(0, "%s: %d is not an EAnimationSlot", __FUNCTION__, (int32)slot);
	}
}
