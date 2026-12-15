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

	// ---- Skin folding ----
	// A skeleton can have helper bones that nothing animates, such as the twist and corrective bones of a MetaHuman, which sit at their bind pose and move rigidly with their parent.
	// A vertex can have more influences than the four the renderer skins with, and dropping a helper bone's weight shifts it onto whichever bones are kept, such as the pelvis, tearing the mesh where neighbouring vertices lose different amounts.
	// Folding gives the weight of each helper bone to the nearest ancestor that is not a helper before the four heaviest influences are chosen. As a helper moves rigidly with that ancestor, a vertex skinned with its folded weights is where it would be with all its influences.
	// Fold only bones that are never animated or solved by IK, as the folded weight no longer follows the helper itself. Which bones those are is known to the doll's configuration, not the C++.

	// Fills foldTargets[i], for every bone i, with the bone that takes its weight: i itself, or, for a bone whose name matches one of the helper patterns, the nearest ancestor whose name does not match.
	// helperPatterns is a list of bone names separated by spaces or commas, in which * matches any run of characters, such as "*_twist_0* *_correctiveroot_*". Matching ignores case. A blank list folds nothing.
	// Returns the number of bones that fold into another. Throws if the capacity is less than the bone count, a pattern matches no bone, or a root bone matches, as it has no ancestor to take its weight
	[[nodiscard]] ROCOCO_DOLLS_API int32 MapSkinFolds(ArrayInternal<Geometry::Bone> bones, cstr helperPatterns, int32* foldTargets, int32 capacity);

	// As SelectTopInfluences above, but each influence is first moved to foldTargets[boneId], as MapSkinFolds fills it, so the weights of the helper bones of a vertex add to their ancestors before the four heaviest are kept.
	// An empty foldTargets folds nothing. A bone index beyond the end of foldTargets is kept as it is
	[[nodiscard]] ROCOCO_DOLLS_API SkinWeights4 SelectTopInfluences(const Geometry::Influence* influences, int32 count, ArrayInternal<int32> foldTargets);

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

	// As BuildSubModelSkin above, folding the weights of helper bones into their ancestors (MapSkinFolds) before the top four influences of each vertex are chosen. Folded helpers that are left with no weight drop out of the palette.
	// An empty foldTargets folds nothing. Throws as BuildSubModelSkin does, and if foldTargets is not empty and does not have boneCount entries, or a target is not a bone index
	[[nodiscard]] ROCOCO_DOLLS_API ISubModelSkin* BuildSubModelSkin(const Geometry::ILod& lod, int32 boneCount, uint32 paletteCapacity, ArrayInternal<int32> foldTargets);

	// The pose of a skeleton. Initially it is the bind pose, and each bone can be given a rotation relative to its bind pose, which is applied in the bone's own space about the bone's origin.
	ROCOCO_INTERFACE ISkeletonPose
	{
		virtual void Free() = 0;

		[[nodiscard]] virtual int32 BoneCount() const = 0;
		[[nodiscard]] virtual int32 Parent(int32 bone) const = 0;

		// The position of the bone's origin in the bind pose, in doll model space. This is the pivot for rotations of the bone.
		[[nodiscard]] virtual Vec3 BindOrigin(int32 bone) const = 0;

		// Returns every bone to the bind pose: clears all rotations and all local transform overrides. IK corrections are kept, as the IK layer is cleared and solved again by its owner (see ClearIKCorrections)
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

		// Returns world(bone), the transform of the bone in the doll's model space as it is posed now, i.e its local transforms (bind pose or override) and rotations concatenated from the root.
		// The translation is the position of the bone's origin, and at the bind pose it is BindOrigin(bone). To place something at a bone of a doll body, such as a first person camera at the head, multiply by the model matrix of the body.
		// Throws if the bone index is out of range
		[[nodiscard]] virtual Matrix4x4 GetBoneWorld(int32 bone) const = 0;

		// Returns bindWorld(bone), the transform of the bone in the doll's model space at the bind pose. Its translation is BindOrigin(bone). Throws if the bone index is out of range
		[[nodiscard]] virtual Matrix4x4 GetBindWorld(int32 bone) const = 0;

		// Returns the skinning matrix of the bone as it is posed now, IK corrections included: GetBoneWorld(bone) * inverse(bindWorld(bone)), the matrix ComputePalette gives for the bone. It is the identity at the bind pose. Throws if the bone index is out of range
		[[nodiscard]] virtual Matrix4x4 GetSkinMatrix(int32 bone) const = 0;

		// ---- The IK layer, see rococo.dolls.ik.h ----
		// The local transform of a bone is (bind pose local or SetLocalTransform override) * SetRotation rotation * IK correction. The correction is in the bone's own space, so it can rotate the bone about its origin or move it.
		// It is the identity unless IK sets it. Corrections are separate from the animation, so a rig can clear and solve them again each frame from the animated pose.

		// The local transform of the bone without its IK correction: (bind pose local or override) * rotation. Throws if the bone index is out of range
		[[nodiscard]] virtual Matrix4x4 GetBoneLocal(int32 bone) const = 0;

		// Sets the IK correction of the bone. Throws if the bone index is out of range
		virtual void SetIKCorrection(int32 bone, const Matrix4x4& correction) = 0;

		// Gets the IK correction of the bone and returns true, or returns false, giving the identity, if it has none. Throws if the bone index is out of range
		[[nodiscard]] virtual bool TryGetIKCorrection(int32 bone, OUT Matrix4x4& correction) const = 0;

		// Removes every IK correction
		virtual void ClearIKCorrections() = 0;

		// True if any bone has an IK correction
		[[nodiscard]] virtual bool HasIKCorrections() const = 0;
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

	// ---- Crossfading between animations ----
	//
	// The mixer owns the playback of a skeleton: the animation that is playing with its clock, speed and loop flag, and while a crossfade is under way, the animation it replaces with its own clock.
	// During a crossfade both are sampled every time, and the local transform of each bone is blended: position and scale are linearly interpolated, and rotation takes the shortest path (InterpolateRotations).
	// The weight of the incoming animation is ramped from 0 to 1 over the blend duration, eased with smoothstep (3t^2 - 2t^3) so that the motion does not start or stop abruptly.
	// A bone that an animation does not animate (no channel, or a channel with no frames) is at its bind pose in that animation, so it blends toward or away from the bind pose.
	// The outgoing animation keeps playing, at its own speed, until the blend is done, and is then released. Stopping with a blend fades out to the bind pose.
	// If a new animation starts during a blend, the pose that is on show is captured and faded from, so nothing jumps.
	//
	// ---- Body slots (EAnimationSlot in rococo.dolls.h) ----
	//
	// The methods without a slot, Play, Stop, SetTime, IsPlaying, IsBlending, BlendWeight, CurrentAnimation and Time, are those of the FullBody slot, and with no other slot playing the mixer behaves exactly as it did before slots.
	// LowerBody, UpperBody and Head have no bones until SetSlotBones gives them the subtrees of root bones of the skeleton, so the mixer knows nothing of any particular doll.
	// Each slot has its own playback, clock, speed, loop flag and crossfade, as the FullBody has. A slot plays on the bones it owns, and also on the bones of the slots that fall back to it while they play nothing,
	// so the UpperBody animation drives the head too until the Head slot plays something. A bone of a playing slot that the slot's animation does not animate shows the fallback slot, except in the FullBody, where it is at the bind pose as before.
	// A slot that starts playing with a blend fades in from its fallback, and a slot stopped with a blend fades back out to it, so starting a wave on the UpperBody over a walk on the FullBody does not jump.
	ROCOCO_INTERFACE IAnimationMixer
	{
		virtual void Free() = 0;

		// True if an animation is playing, i.e it was started with Play and not stopped
		[[nodiscard]] virtual bool IsPlaying() const = 0;

		// True while a crossfade is under way, including a fade out to the bind pose
		[[nodiscard]] virtual bool IsBlending() const = 0;

		// The eased weight of the incoming animation, in the range 0 to 1. It is 1 when not blending
		[[nodiscard]] virtual float BlendWeight() const = 0;

		// The animation that is playing, or null. The animation has to outlive the mixer. Animations live as long as their loader.
		[[nodiscard]] virtual const IDollAnimation* CurrentAnimation() const = 0;

		// The clock of the playing animation in seconds, normalized as NormalizeAnimationTime does. 0 if nothing is playing
		[[nodiscard]] virtual float Time() const = 0;

		// Starts the animation at time 0 and returns the number of bones that it has a channel for.
		// If blendSeconds is more than zero then the pose on show (the animation that was playing, or the bind pose) is faded to the new animation over that time. If it is zero, the change is immediate.
		// Throws, leaving the playback as it was, if the speed or blendSeconds is not finite, if blendSeconds is negative, or if none of the channels match a bone
		[[nodiscard]] virtual int32 Play(const IDollAnimation& animation, bool loop, float speed, float blendSeconds) = 0;

		// Stops the animation. If blendSeconds is more than zero the pose on show is faded to the bind pose, otherwise it is at the bind pose at once. Does nothing if nothing is playing or blending.
		// Throws, leaving the playback as it was, if blendSeconds is not finite or is negative
		virtual void Stop(float blendSeconds) = 0;

		// Moves the clock of the playing animation, normalized to its range. Throws if nothing is playing
		virtual void SetTime(float seconds) = 0;

		// Advances the clocks and the blend by dtSeconds. Time that is not positive and finite is ignored.
		// Returns true if the pose on show has changed and so needs sampling again: a clock moved, or a blend moved
		[[nodiscard]] virtual bool Advance(float dtSeconds) = 0;

		// Poses the skeleton as it is on show now. If nothing is playing or blending, every bone is returned to the bind pose
		// Rotations set with SetRotation are kept. Throws if the pose does not have as many bones as the mixer
		virtual void Sample(ISkeletonPose& pose) const = 0;

		// ---- Body slots ----

		// Gives the slot the subtrees of the root bones, names separated by spaces or commas, such as "spine_01" for the UpperBody of MarySue, replacing the roots it had. Returns the number of bones the slot owns after the more specific slots have taken theirs.
		// A slot that is playing keeps playing on its new bones. Throws, leaving the slots as they were, if the slot is FullBody (which always has every bone), the list is blank, or a name is not a bone of the skeleton
		[[nodiscard]] virtual int32 SetSlotBones(EAnimationSlot slot, cstr rootBones) = 0;

		// The number of bones the slot owns: all of them less those of the more specific slots for the FullBody, 0 for a slot that SetSlotBones has not given bones
		[[nodiscard]] virtual int32 SlotBoneCount(EAnimationSlot slot) const = 0;

		// The slot that owns the bone. Throws if the skeleton has no bone of that name
		[[nodiscard]] virtual EAnimationSlot BoneSlot(cstr boneName) const = 0;

		// Plays the animation on the slot from time 0, as Play does on the FullBody, crossfading over blendSeconds from what the slot shows now (its own animation, or its fallback). Returns the number of bones of the slot, and of the slots that fall back to it, that the animation animates.
		// Throws, leaving the playback as it was, if the slot is not FullBody and has no bones (SetSlotBones), the speed or blendSeconds is not finite, blendSeconds is negative, or the animation animates none of those bones
		[[nodiscard]] virtual int32 PlaySlot(EAnimationSlot slot, const IDollAnimation& animation, bool loop, float speed, float blendSeconds) = 0;

		// Stops the slot, fading over blendSeconds to its fallback (the bind pose for the FullBody), or at once for 0. Does nothing if the slot is playing nothing. Throws if blendSeconds is not finite or is negative
		virtual void StopSlot(EAnimationSlot slot, float blendSeconds) = 0;

		// Moves the clock of the slot's animation, normalized to its range. Throws if the slot is playing nothing
		virtual void SetSlotTime(EAnimationSlot slot, float seconds) = 0;

		// True if the slot is playing an animation, not counting a fade out after StopSlot
		[[nodiscard]] virtual bool IsSlotPlaying(EAnimationSlot slot) const = 0;

		// True while the slot is crossfading, fading in from its fallback, or fading out to it
		[[nodiscard]] virtual bool IsSlotBlending(EAnimationSlot slot) const = 0;

		// The animation the slot is playing, or null
		[[nodiscard]] virtual const IDollAnimation* SlotAnimation(EAnimationSlot slot) const = 0;

		// The clock of the slot's animation, 0 if it is playing nothing
		[[nodiscard]] virtual float SlotTime(EAnimationSlot slot) const = 0;
	};

	// The bones are the skeleton the animations are played on, and their local transforms are the bind pose that unanimated bones blend with.
	// The caller owns the result and has to call Free() on it
	[[nodiscard]] ROCOCO_DOLLS_API IAnimationMixer* CreateAnimationMixer(ArrayInternal<Geometry::Bone> bones);
}
