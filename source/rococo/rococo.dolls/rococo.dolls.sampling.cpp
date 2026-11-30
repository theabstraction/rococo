#include <rococo.dolls.skinning.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <vector>
#include <math.h>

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

	// ---- Crossfading ----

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

		void Evaluate(std::vector<BoneSample>& samples) const
		{
			const IDollAnimation& animation = binding->Animation();
			AnimationFrames frames = ComputeAnimationFrames(animation.FrameCount(), animation.FramesPerSecond(), time, loop);

			for (int32 bone = 0; bone < binding->BoneCount(); bone++)
			{
				BoneSample& sample = samples[bone];
				sample.overrides = TryGetBoneTransform(*binding, frames, bone, sample.transform);
			}
		}
	};

	// What the animation being faded out of is
	enum class FadeSource
	{
		BindPose,
		Playing,  // outgoing is still running
		Captured  // a pose that was on show when a new blend started
	};

	struct AnimationMixer : IAnimationMixer
	{
		std::vector<Strings::HString> boneNames; // so that animations can be bound later, without relying on the lifetime of the caller's bones
		std::vector<Bone> bones;

		PlayingLayer incoming;
		PlayingLayer outgoing;
		FadeSource fadeSource = FadeSource::BindPose;
		std::vector<BoneSample> captured;

		bool blending = false;
		float blendElapsed = 0;
		float blendDuration = 0;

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
		}

		void Free() override
		{
			delete this;
		}

		bool IsPlaying() const override
		{
			return incoming.binding;
		}

		bool IsBlending() const override
		{
			return blending;
		}

		float BlendWeight() const override
		{
			if (!blending)
			{
				return 1.0f;
			}

			float x = blendElapsed / blendDuration;
			x = x < 0 ? 0 : (x > 1.0f ? 1.0f : x);
			return x * x * (3.0f - 2.0f * x);
		}

		const IDollAnimation* CurrentAnimation() const override
		{
			return incoming.binding ? &incoming.binding->Animation() : nullptr;
		}

		float Time() const override
		{
			return incoming.binding ? incoming.time : 0.0f;
		}

		ArrayInternal<Bone> BoneArray() const
		{
			return { bones.data(), bones.size() };
		}

		void EndBlend()
		{
			blending = false;
			blendElapsed = 0;
			blendDuration = 0;
			fadeSource = FadeSource::BindPose;
			outgoing.binding = (IAnimationBinding*) nullptr;
		}

		// Makes what is on show the thing to fade from, and starts a blend. The incoming animation is then replaced by the caller
		void BeginFade(float blendSeconds)
		{
			if (blending)
			{
				captured.resize(bones.size());
				Evaluate(captured);
				outgoing.binding = (IAnimationBinding*) nullptr;
				fadeSource = FadeSource::Captured;
			}
			else if (incoming.binding)
			{
				outgoing.binding = incoming.binding.Detach();
				outgoing.time = incoming.time;
				outgoing.speed = incoming.speed;
				outgoing.loop = incoming.loop;
				fadeSource = FadeSource::Playing;
			}
			else
			{
				fadeSource = FadeSource::BindPose;
			}

			blending = true;
			blendElapsed = 0;
			blendDuration = blendSeconds;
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
			if (!isfinite(speed))
			{
				Throw(0, "%s: speed was not a finite number", __FUNCTION__);
			}

			ValidateBlend(__FUNCTION__, blendSeconds);

			AutoFree<IAnimationBinding> binding = CreateAnimationBinding(animation, BoneArray());
			int32 matchedBones = binding->MatchedBoneCount();
			if (matchedBones == 0)
			{
				Throw(0, "%s: none of the %d channels of the animation matched a bone of the skeleton", __FUNCTION__, animation.ChannelCount());
			}

			if (blendSeconds > 0.0f)
			{
				BeginFade(blendSeconds);
			}
			else
			{
				EndBlend();
			}

			incoming.binding = binding.Detach();
			incoming.time = 0;
			incoming.speed = speed;
			incoming.loop = loop;
			return matchedBones;
		}

		void Stop(float blendSeconds) override
		{
			ValidateBlend(__FUNCTION__, blendSeconds);

			if (!incoming.binding && !blending)
			{
				return;
			}

			if (blendSeconds > 0.0f)
			{
				BeginFade(blendSeconds);
			}
			else
			{
				EndBlend();
			}

			incoming.binding = (IAnimationBinding*) nullptr;
			incoming.time = 0;
		}

		void SetTime(float seconds) override
		{
			if (!incoming.binding)
			{
				Throw(0, "%s: no animation is playing", __FUNCTION__);
			}

			incoming.time = NormalizeAnimationTime(incoming.binding->Animation(), seconds, incoming.loop);
		}

		bool Advance(float dtSeconds) override
		{
			if (!isfinite(dtSeconds) || dtSeconds <= 0.0f)
			{
				return false;
			}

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

		// Fills the samples with the local transform of every bone as they are on show
		void Evaluate(std::vector<BoneSample>& samples) const
		{
			samples.resize(bones.size());

			if (!blending)
			{
				if (incoming.binding)
				{
					incoming.Evaluate(samples);
				}
				else
				{
					for (auto& sample : samples)
					{
						sample.overrides = false;
					}
				}
				return;
			}

			std::vector<BoneSample> from(bones.size());
			std::vector<BoneSample> to(bones.size());

			switch (fadeSource)
			{
			case FadeSource::Playing:
				outgoing.Evaluate(from);
				break;
			case FadeSource::Captured:
				from = captured;
				break;
			case FadeSource::BindPose:
				break;
			}

			if (incoming.binding)
			{
				incoming.Evaluate(to);
			}

			float weight = BlendWeight();

			for (size_t i = 0; i < bones.size(); i++)
			{
				Mix(from[i], to[i], weight, bones[i].transform, samples[i]);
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
