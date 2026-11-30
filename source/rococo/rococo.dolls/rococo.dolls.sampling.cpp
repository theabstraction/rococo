#include <rococo.dolls.skinning.h>
#include <rococo.maths.h>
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
			const IDollBoneChannel* channel = binding.Channel(bone);
			if (!channel)
			{
				pose.ClearLocalTransform(bone);
				continue;
			}

			auto keys = channel->GetFrameArray();

			if (keys.nElements == 0)
			{
				pose.ClearLocalTransform(bone);
			}
			else if (keys.nElements == 1)
			{
				pose.SetLocalTransform(bone, ToTransform(keys.data[0]));
			}
			else
			{
				if (keys.nElements != (size_t)animation.FrameCount())
				{
					Throw(0, "%s: channel %s has %llu frames, but the animation has %d", __FUNCTION__, channel->BoneName(), (unsigned long long) keys.nElements, animation.FrameCount());
				}

				const Frame& a = keys.data[frames.frameA];
				const Frame& b = keys.data[frames.frameB];

				if (frames.blend <= 0.0f)
				{
					pose.SetLocalTransform(bone, ToTransform(a));
				}
				else
				{
					Transform t;
					t.translation = Lerp(a.position, b.position, frames.blend);
					t.scale = Lerp(a.scale, b.scale, frames.blend);
					t.rotation = InterpolateRotations(a.rotation, b.rotation, frames.blend);
					pose.SetLocalTransform(bone, t);
				}
			}
		}
	}
}
