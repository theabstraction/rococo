#pragma once
#include <rococo.dolls.h>

// Skinning support for dolls: choosing the bone influences of each vertex, building the bone palette of a sub model, and posing a skeleton.
// Implemented in rococo.dolls.skinning.cpp, which is part of rococo.dolls
//
// Conventions:
//  - Doll bone transforms are in Rococo space: metres, right handed, Z up.
//  - Geometry::Transform::rotation is a quaternion (v.x, v.y, v.z, s) that rotates column vectors: v' = R v. It is normalized before use. A zero length quaternion is treated as the identity.
//  - A bone's local matrix is T * R * S, and the world matrix of a bone is the world matrix of its parent times its local matrix.
//  - The skinning matrix of a bone, as put in the renderer's bone palette, is world(bone) * inverse(bindWorld(bone)).
//    At the bind pose that is the identity, and a vertex in bind pose model space is posed by: v' = sum( weight[i] * skin[bone[i]] * v ).

namespace Rococo::Dolls::Skinning
{
	// Four bone influences of a vertex. Weights are unorm16 and add to 65535. Unused influences have a zero weight.
	struct SkinWeights4
	{
		int32 bone[4];
		uint16 weight[4];
	};

	// Chooses the four heaviest influences and renormalizes them to add to 65535.
	// Influences on the same bone are merged. Zero weights are ignored. Ties are won by the lower bone index.
	// A vertex with no weight at all is given full weight on bone 0.
	// Unused slots have weight 0 and the bone index of the heaviest influence, so the index is always valid.
	[[nodiscard]] ROCOCO_DOLLS_API SkinWeights4 SelectTopInfluences(const Geometry::Influence* influences, int32 count);

	// The skin of one LOD of a sub model
	ROCOCO_INTERFACE ISubModelSkin
	{
		virtual void Free() = 0;

		// One entry per vertex of the LOD. The bone indices are palette indices, not doll bone indices.
		[[nodiscard]] virtual ArrayInternal<SkinWeights4> VertexWeights() const = 0;

		// PaletteBones[i] is the doll bone index of palette entry i. The entries are the bones used by the LOD, in ascending bone index order
		[[nodiscard]] virtual ArrayInternal<int32> PaletteBones() const = 0;
	};

	// Selects the top four influences of every vertex, and maps the bones they use to a compact palette. 
	// A character with several hundred bones typically has vertices influenced by fewer than all of them, and the palette is sized to what the mesh uses.
	// Throws if the palette would be larger than paletteCapacity. The caller owns the result and has to call Free() on it
	[[nodiscard]] ROCOCO_DOLLS_API ISubModelSkin* BuildSubModelSkin(const Geometry::ILod& lod, int32 boneCount, uint32 paletteCapacity);

	// The pose of a skeleton. Initially it is the bind pose, and each bone can be given a rotation relative to its bind pose, which is applied in the bone's own space about the bone's origin.
	ROCOCO_INTERFACE ISkeletonPose
	{
		virtual void Free() = 0;

		[[nodiscard]] virtual int32 BoneCount() const = 0;
		[[nodiscard]] virtual int32 Parent(int32 bone) const = 0;

		// The position of the bone's origin in the bind pose, in doll model space. This is the pivot for rotations of the bone.
		[[nodiscard]] virtual Vec3 BindOrigin(int32 bone) const = 0;

		// Returns every bone to the bind pose: clears all rotations and all local transform overrides
		virtual void ResetPose() = 0;

		// Sets a rotation relative to the bone's current local transform (the bind pose, or the override below). Throws if the bone index is out of range
		virtual void SetRotation(int32 bone, const Matrix4x4& rotation) = 0;

		// Replaces the bind pose local transform of the bone, i.e translation, rotation and scale relative to its parent, as sampled from an animation. 
		// A rotation set with SetRotation is still applied on top of it. The rotation is normalized, as for the bind pose. Throws if the bone index is out of range
		virtual void SetLocalTransform(int32 bone, const Geometry::Transform& local) = 0;

		// Removes the override of SetLocalTransform, so the bone uses its bind pose local transform again. Throws if the bone index is out of range
		virtual void ClearLocalTransform(int32 bone) = 0;

		// Fills the palette with world(bone) * inverse(bindWorld(bone)) for each bone in paletteBones. The palette has to have room for paletteBones.nElements matrices
		virtual void ComputePalette(ArrayInternal<int32> paletteBones, Matrix4x4* palette) = 0;
	};

	// Bones must be in the order of the doll: a parent is always before its children. Throws if a bind pose matrix is singular.
	// The caller owns the result and has to call Free() on it
	[[nodiscard]] ROCOCO_DOLLS_API ISkeletonPose* CreateSkeletonPose(ArrayInternal<Geometry::Bone> bones);

	// ---- Animation playback: sampling an IDollAnimation into a pose ----
	//
	// Timing: frame i of an animation is at i / FramesPerSecond() seconds, and the last frame is at Duration() seconds.
	// Clamped playback holds the first frame before time 0 and the last frame after Duration().
	// Looped playback wraps time with a period of FrameCount() / FramesPerSecond(), i.e the last frame is blended into the first over one frame, so that a clip that was not authored as a loop does not pop.
	// An animation of one frame is a constant pose, whatever the time.

	// The two frames to blend and the weight of the second, which is in the range 0 to 1
	struct AnimationFrames
	{
		int32 frameA;
		int32 frameB;
		float blend;
	};

	// Maps a time in seconds to the frames to blend. Time can be negative or beyond the end of the animation. Throws if the frameCount is not positive or the frame rate is not positive for an animation of more than one frame
	[[nodiscard]] ROCOCO_DOLLS_API AnimationFrames ComputeAnimationFrames(int32 frameCount, float framesPerSecond, float timeSeconds, bool loop);

	// Brings a time in seconds into the range of the playback: [0, FrameCount()/FramesPerSecond()) if looping, and [0, (FrameCount()-1)/FramesPerSecond()] otherwise, the time of the last frame.
	// Use it to stop a playback clock from growing without bound. Non-finite times are treated as zero
	[[nodiscard]] ROCOCO_DOLLS_API float NormalizeAnimationTime(const IDollAnimation& animation, float timeSeconds, bool loop);

	// Matches the channels of an animation to the bones of a skeleton by name. The match is exact, and doll bone names are lower case.
	// Bones with no channel, and channels for bones that are not in the skeleton, are ignored. A skeleton usually has bones the animation does not know: the face of MarySue shares 32 bones with the body.
	// The binding refers to the animation, which has to outlive it. Animations live as long as their loader.
	ROCOCO_INTERFACE IAnimationBinding
	{
		virtual void Free() = 0;
		[[nodiscard]] virtual const IDollAnimation& Animation() const = 0;
		[[nodiscard]] virtual int32 BoneCount() const = 0;

		// The channel for the bone or nullptr. A channel may have no frames. Throws if the bone index is out of range
		[[nodiscard]] virtual const IDollBoneChannel* Channel(int32 bone) const = 0;

		// The number of bones that have a channel
		[[nodiscard]] virtual int32 MatchedBoneCount() const = 0;
	};

	// The caller owns the result and has to call Free() on it
	[[nodiscard]] ROCOCO_DOLLS_API IAnimationBinding* CreateAnimationBinding(const IDollAnimation& animation, ArrayInternal<Geometry::Bone> bones);

	// Poses the skeleton as the animation is at the given time. Position and scale are linearly interpolated, rotation takes the shortest path (slerp, flipping the sign of a quaternion that is more than 90 degrees from its neighbour).
	// A channel with no frames leaves the bone at its bind pose, a channel with one frame holds that frame, and bones without a channel are at the bind pose.
	// Rotations set with SetRotation are kept. Throws if the pose does not have as many bones as the binding
	ROCOCO_DOLLS_API void SampleAnimation(const IAnimationBinding& binding, float timeSeconds, bool loop, ISkeletonPose& pose);
}
