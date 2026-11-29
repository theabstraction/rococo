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
}