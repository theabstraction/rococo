// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Internal helpers shared by the skinned shirt and the skinned trousers of rococo.apparel: the doll's body capsules as tailoring sees them,
// and the bind-pose body and skin appendage surfaces, with their skin weights mapped to the body's bones, as the colliders the garments are settled against

#include <rococo.apparel.h>
#include <rococo.apparel.shirt.h>
#include <rococo.tailor.h>
#include <rococo.dolls.skinning.h>
#include <rococo.dolls.weapons.h>
#include <vector>
#include <atomic>
#include <rococo.time.h>

namespace Rococo::Apparel
{
	// A new value each time a garment is built or cleared, so buttons bound to an earlier garment are placed again
	uint64 NextAttachmentRevision();

	class BindDollTailoring final : public Tailor::ITailoringBody
	{
	public:
		std::vector<Tailor::TailorCapsule> capsules;
		Vec3 forward{ 1, 0, 0 };
		Vec3 up{ 0, 0, 1 };

		int32 BodyCapsuleCount() const override { return (int32)capsules.size(); }

		Tailor::TailorCapsule GetBodyCapsule(int32 index) const override
		{
			return index >= 0 && index < (int32)capsules.size() ? capsules[(size_t)index] : Tailor::TailorCapsule();
		}

		void GetBodyFrame(Vec3& outForward, Vec3& outUp) const override
		{
			outForward = forward;
			outUp = up;
		}
	};

	// The body part of a doll file's (BodyCapsule ...) as tailoring names it
	Tailor::ETailorBodyPart ToTailorPart(Dolls::Weapons::EBodyPart part);

	// The index of the bone named name, ignoring case. -1 if there is none
	int32 FindBoneByName(ArrayInternal<Dolls::Geometry::Bone> bones, cstr name);

	// The four strongest skin influences of a vertex, as weights that sum to 1. A appendage's bones are mapped to the body's bones through appendageToBodyMap,
	// walking up to a mapped parent where a bone is not mapped itself
	Tailor::GarmentSkinWeights ExtractVertexWeights(const Dolls::Geometry::Vertex& v, const int32* appendageToBodyMap, int32 appendageBoneCount, ArrayInternal<Dolls::Geometry::Bone> appendageBones);

	// Appends the bind-pose vertices, their skin weights and the triangles of the finest LOD of subModel with at most 20,000 triangles, as a collider
	void AppendSkinnedCollider(const Dolls::Geometry::ISubModel& subModel, const int32* appendageToBodyMap, int32 appendageBoneCount,
		std::vector<Vec3>& outVertices, std::vector<Tailor::GarmentSkinWeights>& outWeights, std::vector<Maths::Triangulation::IndexTriangle>& outTriangles);

	// Collects the unique undirected boning seam edges (as pairs of particle indices) for any EShirtBoning pattern
	void CollectShirtBoningEdges(
		EShirtBoning pattern,
		int32 particleCount,
		const Tailor::ShirtSeamEdge* seamEdges,
		int32 seamEdgeCount,
		const int32* baseCorners,
		const Vec2* baseUVs,
		const uint8* baseTriKind,
		const int32* trianglePanels,
		int32 baseTriCount,
		float uvMetres,
		std::vector<int32>& outEdgePairs);

	// Computes edge-graph geodesic distance (in metres) from the boning seam edges to every particle within maxDist (FLT_MAX beyond)
	void ComputeBoningSeamDistances(
		const Vec3* positions,
		int32 particleCount,
		const int32* baseCorners,
		int32 baseTriCount,
		const int32* seamEdgePairs,
		int32 seamEdgeCount,
		float maxDist,
		std::vector<float>& outDistances);
}
