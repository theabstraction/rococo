#pragma once
#include <rococo.types.h>

#ifndef ROCOCO_DOLLS_API
# define ROCOCO_DOLLS_API ROCOCO_API_IMPORT
#endif

namespace Rococo::Dolls
{
	namespace Geometry
	{
		struct Transform
		{
			Quat rotation;
			Vec3 scale;
			Vec3 translation;
		};

		struct Bone
		{
			int boneId;
			int parentBoneId;
			cstr boneName;
			Transform transform;
		};

		struct Influence
		{
			int32 boneId = 0;
			int32 weight = 0;
		};

		struct Triangle
		{
			// Vertex indices
			int32 A;
			int32 B;
			int32 C;
		};

		struct Vertex
		{
			Vec3 position;
			Vec2 uv;
			Vec3 tangent;
			Vec3 bitangent;
			Vec3 normal;
			RGBAb colour;

			enum { MAX_INFLUENCES = 12 };

			Influence influences[MAX_INFLUENCES];
		};

		ROCOCO_INTERFACE ISection
		{
			virtual int32 MaterialIndex() const = 0;
			virtual ArrayInternal<Triangle> GetTriangleArray() const = 0;
		};

		ROCOCO_INTERFACE ILod
		{
			virtual ArrayInternal<Vertex> GetVertexArray() const = 0;
			virtual int32 GetSectionCount() const = 0;
			virtual const ISection& GetSection(int32 index) const = 0;
		};

		ROCOCO_INTERFACE ISubModel
		{
			virtual cstr Name() const = 0;
			virtual int32 GetBoneIndex(cstr boneName) const = 0;
			virtual int32 GetLODCount() const = 0;
			virtual const ILod& Lod(int32 index) const = 0;
			virtual ArrayInternal<Bone> GetBoneArray() const = 0;
		};
	}

	ROCOCO_ID(IdDollModel, int32, 0);

	ROCOCO_INTERFACE IDollModel
	{
		virtual IdDollModel Id() const = 0;
		virtual cstr Name() const = 0;
		virtual int32 SubModelCount() const = 0;
		virtual const Geometry::ISubModel& GetSubModel(int32 index) const = 0;
	};

	ROCOCO_INTERFACE IDollModelSupervisor: IDollModel
	{
		virtual void Free() = 0;
	};

	ROCOCO_INTERFACE IDollLoader
	{
		virtual IDollModel& LoadFromSExprString(fstring s_expression, cstr sourceName, Rococo::Function<void (const IDollModel&)> onLoad) = 0;

		// Attempts to find the model with the given id. If zero is supplied, returns nullptr. 
		// Otherwise returns the doll, throwing if the id is out of bounds altogether
		virtual IDollModel* Find(IdDollModel id) = 0;

		// Attempts to find the model with the given source name. If blank is supplied, throws
		// Otherwise returns the doll or null if no match
		virtual IDollModel* Find(cstr sourceName) = 0;
	};

	ROCOCO_INTERFACE IDollLoaderSupervisor : IDollLoader
	{
		virtual void Free() = 0;
	};

	ROCOCO_DOLLS_API IDollLoaderSupervisor* CreateDollLoader();

	namespace Animation
	{
		// A key of a bone channel. Local space, like Geometry::Transform in the doll: position in metres relative to the parent bone, rotation as a unit quaternion
		struct Frame
		{
			Vec3 position;
			Quat rotation;
			Vec3 scale;
		};
	}

	// The keys of one bone of the doll skeleton. Bones are matched to the doll by name, exactly, so they use the same (lower case) names.
	ROCOCO_INTERFACE IDollBoneChannel
	{
		virtual cstr BoneName() const = 0;

		// The keys of the channel. The array has one of three lengths:
		//   0: the bone is not animated, use its bind transform in the doll
		//   1: the bone is constant, the single key applies to every frame of the animation
		//   IDollAnimation::FrameCount(): the key for each frame in order
		virtual ArrayInternal<Animation::Frame> GetFrameArray() const = 0;
	};

	ROCOCO_ID(IdDollAnimation, int32, 0);

	ROCOCO_INTERFACE IDollAnimation
	{
		virtual IdDollAnimation Id() const = 0;

		// The source name supplied to the loader
		virtual cstr Name() const = 0;

		// The sequence name authored in the file, i.e (Name BPA_AS_DiscoDance)
		virtual cstr SequenceName() const = 0;

		// The length of the animation in seconds. Always > 0
		virtual float Duration() const = 0;

		// Frames per second. Frame i is at i / FramesPerSecond() seconds. Zero for an animation of a single frame.
		virtual float FramesPerSecond() const = 0;

		// The number of frames in the animation. Always >= 1
		virtual int32 FrameCount() const = 0;

		// The number of bone channels. Channels are in file order
		virtual int32 ChannelCount() const = 0;
		virtual const IDollBoneChannel& GetChannel(int32 index) const = 0;

		// Returns the channel for the bone name, or nullptr if the animation does not have the bone. The match is exact.
		virtual const IDollBoneChannel* FindChannel(cstr boneName) const = 0;
	};

	ROCOCO_INTERFACE IDollAnimationSupervisor : IDollAnimation
	{
		virtual void Free() = 0;
	};

	ROCOCO_INTERFACE IDollAnimationLoader
	{
		// Loads (Sexy.DollAnimation ...). Loading a sourceName that was already loaded returns the cached animation. onLoad is called once for new animations, before they are cached.
		// Throws on malformed files, and nothing is cached for them.
		virtual IDollAnimation& LoadFromSExprString(fstring s_expression, cstr sourceName, Rococo::Function<void(const IDollAnimation&)> onLoad) = 0;

		// Attempts to find the animation with the given id. If zero is supplied, returns nullptr. 
		// Otherwise returns the animation, throwing if the id is out of bounds altogether
		virtual IDollAnimation* Find(IdDollAnimation id) = 0;

		// Attempts to find the animation with the given source name. If blank is supplied, throws
		// Otherwise returns the animation or null if no match
		virtual IDollAnimation* Find(cstr sourceName) = 0;
	};

	ROCOCO_INTERFACE IDollAnimationLoaderSupervisor : IDollAnimationLoader
	{
		virtual void Free() = 0;
	};

	ROCOCO_DOLLS_API IDollAnimationLoaderSupervisor* CreateDollAnimationLoader();
}