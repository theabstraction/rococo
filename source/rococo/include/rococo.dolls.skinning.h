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

		virtual void ResetPose() = 0;

		// Sets a rotation relative to the bone's bind pose rotation. Throws if the bone index is out of range
		virtual void SetRotation(int32 bone, const Matrix4x4& rotation) = 0;

		// Fills the palette with world(bone) * inverse(bindWorld(bone)) for each bone in paletteBones. The palette has to have room for paletteBones.nElements matrices
		virtual void ComputePalette(ArrayInternal<int32> paletteBones, Matrix4x4* palette) = 0;
	};

	// Bones must be in the order of the doll: a parent is always before its children. Throws if a bind pose matrix is singular.
	// The caller owns the result and has to call Free() on it
	[[nodiscard]] ROCOCO_DOLLS_API ISkeletonPose* CreateSkeletonPose(ArrayInternal<Geometry::Bone> bones);
}