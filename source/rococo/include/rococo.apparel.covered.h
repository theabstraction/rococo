// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Rococo apparel: the covered body skin, the body skin with the triangles under clothing collapsed, and the lower-leg inspection helpers

#include <rococo.apparel.h>

namespace Rococo::Apparel
{
	// ---- Covered body skin: the body's skin with the triangles under clothing collapsed, and the union of the garments' coverage (rococo.apparel.covered.body.cpp) ----

	// The skinning data of one covered body corner: up to four bone influences, laid out as the renderer's BoneWeights (four uint16 bone indices, then four uint16 unorm16 weights)
	struct CoveredBodyBoneWeights
	{
		enum { MAX_BONES_PER_VERTEX = 4 };
		uint16 index[MAX_BONES_PER_VERTEX] = { 0, 0, 0, 0 };
		uint16 weight[MAX_BONES_PER_VERTEX] = { 0, 0, 0, 0 };
	};

	// One corner of a covered body triangle, in the body's bind model space. The colour is the flat placeholder colour of its section, with alpha 0
	struct CoveredBodyCorner
	{
		Vec3 position;
		Vec3 normal;
		Vec2 uv;
		RGBAb colour;
		float gloss = 0.0f;
		CoveredBodyBoneWeights boneWeights;
		bool bareMetal = false;   // Sabaton plate: the caller marks the vertex colour slice -2, so g.object.ps writes metalness 1
	};

	// Fills corners, three a triangle, with the LOD 0 skin of a body, as the doll house bakes its skinned mesh: section by section, each section in its flat placeholder colour.
	// The bone weights fold the helper bones named by foldHelpers (a list of bone name patterns, blank or null for none) into their ancestors.
	// Each body triangle, numbered in that order, whose covered flag is set (covered[i] for i < coveredCount) is collapsed to its first corner and given that corner's bone weights,
	// so skinning keeps it degenerate. Null covered collapses nothing.
	// bodyName names the body in errors, and bonePaletteCapacity is the most bones the renderer's palette holds.
	// Returns the number of corners written. Throws, saying what to fix, if the body has no LOD, its skin or skin folds cannot be built, or corners is null or capacity is too small
	ROCOCO_APPAREL_API int32 BuildCoveredBodySkin(const Dolls::Geometry::ISubModel& subModel, cstr foldHelpers, cstr bodyName, uint32 bonePaletteCapacity, const uint8* covered, int32 coveredCount, OUT CoveredBodyCorner* corners, int32 capacity);

	// Writes into merged the union of two sets of body coverage flags, such as those of the shirt and the trousers, or of the garments so far and the shoes,
	// padded with 0 to the longer. A set that is null or has a count of 0 or less covers nothing. Returns the number of flags written, 0 if neither covers anything.
	// Throws if something is covered and merged is null or capacity is less than the number of flags needed
	ROCOCO_APPAREL_API int32 MergeCoveredBodyTriangles(const uint8* first, int32 firstCount, const uint8* second, int32 secondCount, OUT uint8* merged, int32 capacity);

	// Marks every LOD 0 body triangle above the knee (not belonging to the selected lower leg(s) beneath the knee) as 1 in outHidden, for close-up foot and lower-leg inspection.
	// sideFilter: -1 both legs, 0 left leg only, 1 right leg only. Returns the number of flags written (the LOD 0 triangle count)
	ROCOCO_APPAREL_API int32 ComputeBodyTrianglesAboveKnee(const Dolls::Geometry::ISubModel& subModel, Dolls::Skinning::ISkeletonPose& pose, cstr leftLeg, cstr rightLeg, int32 sideFilter, OUT uint8* outHidden, int32 capacity);

	// Writes thin double-sided wireframe ribbons for the non-hidden LOD 0 triangles of subModel, posed by pose
	ROCOCO_APPAREL_API void WriteSubModelWireframe(const Dolls::Geometry::ISubModel& subModel, Dolls::Skinning::ISkeletonPose& pose, const uint8* hiddenTriangles, int32 hiddenCount, float ribbonHalfWidth, RGBAb colour, IApparelDrawSink& sink);

	// Gathers (child, parent) bone index pairs for the lower leg(s) beneath the knee, for bone visualization. Returns the number of pairs written
	ROCOCO_APPAREL_API int32 GatherLowerLegBonePairs(const Dolls::Geometry::ISubModel& subModel, cstr leftLeg, cstr rightLeg, int32 sideFilter, OUT int32* outChildBones, OUT int32* outParentBones, int32 capacity);
}
