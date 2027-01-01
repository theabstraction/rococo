// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The live-physics shirt of the Cloth mode of the animatrix, behind IClothShirtGeometry (rococo.apparel.h):
// the doll as tailoring sees her, in the world where she stands; the body mesh the shirt keeps off, from her body and her skin appendages but not her hair;
// the shirt drafted to her measurements, cut and sewn, and taken into IClothPhysics, which keeps simulating it in world space, so wind sampled at the particles' positions stays as it is;
// the shirt's UVs and the material kind of each of its triangles; and the draw arrays of the shirt, layered with the trousers and, when tucked, clipped below the trouser waist.
// The caller places the doll with her model matrix, steps the physics when it chooses, and builds and draws the renderer meshes from the draw arrays
#include <rococo.apparel.shirt.h>
#include <rococo.apparel.materials.h>
#include <rococo.apparel.profile.h>
#include "rococo.apparel.internal.h"
#include <rococo.mplat.h>
#include <rococo.cloth.tesselator.h>
#include <rococo.strings.h>
#include <rococo.tailor.h>
#include <rococo.dolls.skinning.h>
#include <rococo.dolls.weapons.h>
#include <vector>
#include <unordered_map>
#include <unordered_set>

namespace Rococo::Apparel
{
	using namespace Rococo::Strings;
	using Rococo::Tailor::IClothPhysics;

	namespace
	{
		constexpr float FACE_OFFSET = 0.0008f;     // Metres each face is lifted along its own normal, so front and back never fight for the same depth
		constexpr float SHIRT_UV_METRES = 0.5f;    // The pattern's metres a repeat of the texture covers
		constexpr int32 MAX_GARMENT_COLLIDERS = 32;
		constexpr int32 MAX_COLLIDER_TRIANGLES = 20000; // The body mesh the shirt keeps off is the most detailed LOD of her body with no more triangles than this
		constexpr float SHIRT_MESH_CLEARANCE = 0.007f;   // Metres the shirt's particles are kept off the body mesh
		constexpr float MESH_CAPSULE_BACKSTOP = 0.55f;   // The share of their radius the garment capsules keep when the body mesh is there: well inside her, so they only backstop the mesh and never hold a fitted waist or sleeve out

		// The wireframe: a ribbon of this width along each edge, lifted off the cloth so it is seen from both sides
		constexpr float WIRE_HALF_WIDTH = 0.0016f;
		constexpr float WIRE_OFFSET = 0.0015f;
	}

	class ClothShirtGeometry final : public IClothShirtGeometry
	{
		AutoFree<Tailor::IClothPhysicsSupervisor> shirt;
		AutoFree<Tailor::ITailorSupervisor> tailor;

		// The doll as tailoring sees her: the world capsules of her body, from the bones the doll file names, and her frame
		BindDollTailoring dollBody;
		bool hasDoll = false;
		Tailor::TailorMeasurements measurements;
		bool hasMeasurements = false;
		Maths::Physics::ParticleCapsule garmentColliders[MAX_GARMENT_COLLIDERS];
		int32 garmentColliderCount = 0;
		std::vector<Vec3> bodyColliderVertices;                           // Her body mesh in the world, as she stands, for the shirt to keep off
		std::vector<Maths::Triangulation::IndexTriangle> bodyColliderTriangles;
		int32 bodyColliderLod = -1;
		std::vector<uint32> bodyTriangleRegions;

		bool hasShirt = false;
		uint64 attachmentRevision = 0;
		std::vector<uint8> shirtTriangleKinds;       // The Apparel::EShirtMaterialKind of each shirt triangle, in the physics' triangle order
		std::vector<uint32> shirtParticleRegions;
		std::vector<Tailor::ShirtSeamEdge> shirtSeamEdges;
		std::vector<uint8> shirtPinnedFlags;
		std::vector<int32> shirtTrianglePanels;

		// The draw arrays of the shirt
		std::vector<int32> corners;      // Particles, three a triangle, the front faces' corners then the back faces'
		std::vector<Vec2> uvs;           // Of the corners
		std::vector<Vec3> positions;     // Of the corners, as drawn
		std::vector<Vec3> normals;
		std::vector<int32> edges;        // Pairs of particles, each edge of the triangles once
		std::vector<Vec3> wirePositions; // Twelve a edge: the front ribbon's two triangles, then the back's
		std::vector<Vec3> wireNormals;

		// Layering with the trousers, as offsets of the particles from where the physics puts them, so the physics itself is unchanged
		std::vector<Vec3> layerOffsets;
		std::vector<uint8> hiddenEdges;     // Tucked: 1 for each edge below the cutoff
		bool clipTucked = false;            // Tucked with the trousers on: the drawn shirt is clipped below the cutoff, and the mesh carries spare triangles
		float tuckCutoff = 0;
		std::vector<float> clipHeights;     // Of the particles, along the body up, when the layering was worked out

	public:
		ClothShirtGeometry()
		{
			shirt = Tailor::CreateClothPhysics();
			tailor = Tailor::CreateTailor();
		}

		void Free() override
		{
			delete this;
		}


		Vec3 LayeredPosition(const Maths::Physics::PhysicsParticle* p, int32 c) const
		{
			Vec3 q = p[c].position;
			return (size_t)c < layerOffsets.size() ? q + layerOffsets[(size_t)c] : q;
		}

		// The front of a triangle (a, b, c) of the physics, whose normal is Cross(b - a, c - a), is (a, c, b) in Rococo's winding, its back (a, b, c). uvOf gives the UV of each of its corners
		template<class UV_OF> void Prepare(const IClothPhysics& physics, UV_OF uvOf)
		{
			int32 nTriangles = physics.TriangleCount();
			auto* triangles = physics.Triangles();
			corners.resize(6 * (size_t)nTriangles);
			uvs.resize(6 * (size_t)nTriangles);
			std::unordered_set<uint64> seen;
			edges.clear();
			for (int32 t = 0; t < nTriangles; t++)
			{
				auto& tri = triangles[t];
				const int32 front[3] = { tri.a, tri.c, tri.b };
				const int32 frontCorner[3] = { 0, 2, 1 };
				const int32 back[3] = { tri.a, tri.b, tri.c };
				for (int32 k = 0; k < 3; k++)
				{
					corners[3 * t + k] = front[k];
					uvs[3 * t + k] = uvOf(t, frontCorner[k]);
					corners[3 * (nTriangles + t) + k] = back[k];
					uvs[3 * (nTriangles + t) + k] = uvOf(t, k);
				}

				for (int32 k = 0; k < 3; k++)
				{
					int32 u = back[k];
					int32 v = back[(k + 1) % 3];
					uint64 key = u < v ? (((uint64)(uint32)u << 32) | (uint32)v) : (((uint64)(uint32)v << 32) | (uint32)u);
					if (seen.insert(key).second)
					{
						edges.push_back(u);
						edges.push_back(v);
					}
				}
			}
			positions.resize(corners.size());
			normals.resize(corners.size());
			size_t nEdges = edges.size() / 2;
			wirePositions.resize(12 * nEdges);
			wireNormals.resize(12 * nEdges);
		}

		// Tucked: the shirt is clipped at the cutoff, by the heights the particles had when the layering was worked out, so the cut is a fixed line.
		// tri is the physics triangle, face 0 front, 1 back. Writes the clipped triangles into the triangle's slot and its spare
		void WriteClippedTriangle(size_t t, int32 face, size_t nTriangles)
		{
			size_t base = (face == 0 ? 0 : 3 * nTriangles) + 3 * t;
			size_t spare = 6 * nTriangles + (face == 0 ? 0 : 3 * nTriangles) + 3 * t;
			int32 c[3] = { corners[base], corners[base + 1], corners[base + 2] };
			Vec3 p[3];
			Vec3 nn[3];
			float h[3] = { 0, 0, 0 };
			for (int32 k = 0; k < 3; k++)
			{
				nn[k] = normals[base + k];
				p[k] = LayeredPosition(shirt->Particles(), c[k]) + nn[k] * FACE_OFFSET;
				h[k] = (size_t)c[k] < clipHeights.size() ? clipHeights[(size_t)c[k]] : tuckCutoff;
			}
			Vec3 outP[6];
			Vec3 outN[6];
			int32 made = 0;
			int32 above = 0;
			for (int32 k = 0; k < 3; k++) if (h[k] >= tuckCutoff) above++;
			if (above == 3)
			{
				for (int32 k = 0; k < 3; k++) { outP[k] = p[k]; outN[k] = nn[k]; }
				made = 1;
			}
			else if (above > 0)
			{
				Vec3 polyP[4];
				Vec3 polyN[4];
				int32 nPoly = 0;
				for (int32 i = 0; i < 3; i++)
				{
					int32 j = (i + 1) % 3;
					bool inI = h[i] >= tuckCutoff;
					bool inJ = h[j] >= tuckCutoff;
					if (inI) { polyP[nPoly] = p[i]; polyN[nPoly] = nn[i]; nPoly++; }
					if (inI != inJ)
					{
						float f = (tuckCutoff - h[i]) / (h[j] - h[i]);
						polyP[nPoly] = p[i] + (p[j] - p[i]) * f;
						polyN[nPoly] = nn[i] + (nn[j] - nn[i]) * f;
						nPoly++;
					}
				}
				if (nPoly >= 3)
				{
					for (int32 k = 0; k < 3; k++) { outP[k] = polyP[k]; outN[k] = polyN[k]; }
					made = 1;
					if (nPoly == 4)
					{
						outP[3] = polyP[0]; outP[4] = polyP[2]; outP[5] = polyP[3];
						outN[3] = polyN[0]; outN[4] = polyN[2]; outN[5] = polyN[3];
						made = 2;
					}
				}
			}
			for (int32 part = 0; part < 2; part++)
			{
				size_t at = part == 0 ? base : spare;
				for (int32 k = 0; k < 3; k++)
				{
					bool has = part < made;
					positions[at + k] = has ? outP[3 * part + k] : Vec3{ 0, 0, 0 };
					normals[at + k] = has ? outN[3 * part + k] : nn[k];
				}
			}
		}

		// Tucked: the UVs of each triangle and its spare, clipped at the cutoff as WriteClippedTriangle clips their positions
		void ClipUVs(size_t nTriangles)
		{
			for (int32 face = 0; face < 2; face++)
			{
				for (size_t t = 0; t < nTriangles; t++)
				{
					size_t base = (face == 0 ? 0 : 3 * nTriangles) + 3 * t;
					size_t spare = 6 * nTriangles + base;
					Vec2 uv[3] = { uvs[base], uvs[base + 1], uvs[base + 2] };
					float h[3] = { 0, 0, 0 };
					for (int32 k = 0; k < 3; k++)
					{
						int32 c = corners[base + k];
						h[k] = (size_t)c < clipHeights.size() ? clipHeights[(size_t)c] : tuckCutoff;
					}
					Vec2 poly[4] = { uv[0], uv[1], uv[2], uv[2] };
					int32 nPoly = 0;
					int32 above = 0;
					for (int32 k = 0; k < 3; k++) if (h[k] >= tuckCutoff) above++;
					if (above == 1 || above == 2)
					{
						for (int32 i = 0; i < 3; i++)
						{
							int32 j = (i + 1) % 3;
							bool inI = h[i] >= tuckCutoff;
							bool inJ = h[j] >= tuckCutoff;
							if (inI) poly[nPoly++] = uv[i];
							if (inI != inJ)
							{
								float f = (tuckCutoff - h[i]) / (h[j] - h[i]);
								poly[nPoly++] = uv[i] + (uv[j] - uv[i]) * f;
							}
						}
					}
					else
					{
						nPoly = 3;
					}
					for (int32 k = 0; k < 3; k++) uvs[base + k] = poly[k];
					uvs[spare + 0] = poly[0];
					uvs[spare + 1] = nPoly == 4 ? poly[2] : poly[1];
					uvs[spare + 2] = nPoly == 4 ? poly[3] : poly[2];
				}
			}
		}

		void WriteSolid()
		{
			auto* p = shirt->Particles();
			auto* n = shirt->Normals();
			size_t half = corners.size() / 2;
			size_t nTriangles = half / 3;
			if (clipTucked && positions.size() == 2 * corners.size())
			{
				for (size_t t = 0; t < nTriangles; t++)
				{
					WriteClippedTriangle(t, 0, nTriangles);
					WriteClippedTriangle(t, 1, nTriangles);
				}
				return;
			}
			for (size_t i = 0; i < corners.size(); i++)
			{
				int32 c = corners[i];
				bool isFront = i < half;
				Vec3 normal = isFront ? n[c] : -n[c];
				positions[i] = LayeredPosition(p, c) + normal * FACE_OFFSET;
				normals[i] = normal;
			}
		}

		// A ribbon along each edge, in the plane of the cloth there, its front lifted along the mean normal and its back below. Rococo winds a triangle so Cross(b - a, c - a) is against its normal
		void WriteWire()
		{
			auto* p = shirt->Particles();
			auto* n = shirt->Normals();
			size_t nEdges = edges.size() / 2;
			for (size_t e = 0; e < nEdges; e++)
			{
				int32 u = edges[2 * e];
				int32 v = edges[2 * e + 1];
				Vec3 pu = LayeredPosition(p, u);
				Vec3 pv = LayeredPosition(p, v);
				if (e < hiddenEdges.size() && hiddenEdges[e]) pu = pv = Vec3{ 0, 0, 0 };
				else if (clipTucked && (size_t)u < clipHeights.size() && (size_t)v < clipHeights.size())
				{
					// Tucked: an edge crossing the cutoff ends on it
					float hu = clipHeights[(size_t)u], hv = clipHeights[(size_t)v];
					if (hu < tuckCutoff && hv > hu) pu = pu + (pv - pu) * ((tuckCutoff - hu) / (hv - hu));
					else if (hv < tuckCutoff && hu > hv) pv = pv + (pu - pv) * ((tuckCutoff - hv) / (hu - hv));
				}
				Vec3 normal = NormalizeOr(n[u] + n[v], Vec3{ 0, 0, 1 });
				Vec3 side = NormalizeOr(Cross(pv - pu, normal), Vec3{ 0, 0, 1 }) * WIRE_HALF_WIDTH;

				Vec3* out = &wirePositions[12 * e];
				Vec3* outNormals = &wireNormals[12 * e];
				for (int32 face = 0; face < 2; face++)
				{
					Vec3 lift = normal * (face == 0 ? WIRE_OFFSET : -WIRE_OFFSET);
					Vec3 a = pu - side + lift;
					Vec3 b = pu + side + lift;
					Vec3 c = pv + side + lift;
					Vec3 d = pv - side + lift;
					Vec3 facing = face == 0 ? normal : -normal;
					const Vec3 front[6] = { a, c, b, a, d, c };
					const Vec3 back[6] = { a, b, c, a, c, d };
					for (int32 k = 0; k < 6; k++)
					{
						out[6 * face + k] = face == 0 ? front[k] : back[k];
						outNormals[6 * face + k] = facing;
					}
				}
			}
		}

		// Tucked: an edge with both ends below the cutoff is not drawn in the wireframe
		void ComputeHiddenEdges()
		{
			hiddenEdges.clear();
			if (!clipTucked) return;
			hiddenEdges.assign(edges.size() / 2, 0);
			for (size_t e = 0; e < hiddenEdges.size(); e++)
			{
				size_t u = (size_t)edges[2 * e], v = (size_t)edges[2 * e + 1];
				bool belowU = u < clipHeights.size() && clipHeights[u] < tuckCutoff;
				bool belowV = v < clipHeights.size() && clipHeights[v] < tuckCutoff;
				hiddenEdges[e] = belowU && belowV ? 1 : 0;
			}
		}

		// Works out the solid and wire draw arrays from the shirt as it is now, and when tucked lays out the spare triangles and clips their UVs, as the mesh build did
		void RefreshDrawArrays()
		{
			WriteSolid();
			WriteWire();
			size_t nTriangles = corners.size() / 6;
			if (clipTucked)
			{
				positions.resize(2 * corners.size());
				normals.resize(2 * corners.size());
				// The spares take the UVs of the triangles they belong to
				uvs.resize(2 * corners.size());
				ClipUVs(nTriangles);
				WriteSolid();
			}
		}


		// Adds the triangles of one sub model of her doll to the shirt's collider: the most detailed LOD of it with no more than MAX_COLLIDER_TRIANGLES triangles, or the least
		// detailed if none is that small, in the world as she stands in her bind pose, through her model matrix. Returns the LOD taken, or -1 if the sub model has none
		// (The finest such LOD is the one rococo.apparel's AppendSkinnedCollider takes for the skinned garments)
		int32 AppendColliderMesh(const Dolls::Geometry::ISubModel& subModel, const Matrix4x4& model)
		{
			int32 first = (int32)bodyColliderVertices.size();
			std::vector<Tailor::GarmentSkinWeights> weights;
			AppendSkinnedCollider(subModel, nullptr, 0, bodyColliderVertices, weights, bodyColliderTriangles);
			for (size_t i = (size_t)first; i < bodyColliderVertices.size(); i++)
			{
				bodyColliderVertices[i] = TransformPosition(model, bodyColliderVertices[i]);
			}

			int32 lodCount = subModel.GetLODCount();
			if (lodCount <= 0) return -1;
			int32 chosen = lodCount - 1;
			for (int32 l = 0; l < lodCount; l++)
			{
				size_t total = 0;
				auto& lod = subModel.Lod(l);
				for (int32 i = 0; i < lod.GetSectionCount(); i++) total += lod.GetSection(i).GetTriangleArray().nElements;
				if (total <= (size_t)MAX_COLLIDER_TRIANGLES)
				{
					chosen = l;
					break;
				}
			}
			return chosen;
		}

		// The triangles of her doll for the shirt to keep off: those of her body sub model and of every appendage drawn with her that is skin, such as a head and neck mesh that reaches
		// down over the clavicles where the body mesh is open, but not her hair. Any doll will do: the C++ knows no LOD, section or bone of hers
		void MakeBodyColliderMesh(const DollApparelSource& doll, const Matrix4x4& model)
		{
			bodyColliderVertices.clear();
			bodyColliderTriangles.clear();
			bodyColliderLod = AppendColliderMesh(*doll.body, model);
			int32 bodyTriangleCount = (int32)bodyColliderTriangles.size();

			// The caller leaves out appendages that are not skin, such as hair, as null entries
			for (int32 i = 0; doll.appendages && i < doll.appendageCount; i++)
			{
				auto* appendageModel = doll.appendages[i];
				if (appendageModel) AppendColliderMesh(*appendageModel, model);
			}

			// Surfaces of a appendage inside her body, such as the inside of her neck, would hide particles inside her from the collider: drop them
			if (bodyTriangleCount > 0 && (int32)bodyColliderTriangles.size() > bodyTriangleCount)
			{
				int32 kept = Tailor::RemoveAppendageTrianglesInsideBody(bodyColliderVertices.data(), (int32)bodyColliderVertices.size(), bodyColliderTriangles.data(), (int32)bodyColliderTriangles.size(), bodyTriangleCount);
				bodyColliderTriangles.resize((size_t)kept);
			}
		}

	public:
		// Her body capsules in the world, from the bones of her bind pose, and her body mesh in the world
		void SetDoll(const DollApparelSource& doll, const Matrix4x4& model) override
		{
			ClearDoll();
			hasMeasurements = false;
			if (!doll.body || !doll.pose)
			{
				Throw(0, "IClothShirtGeometry::SetDoll: the doll has no body sub model or no pose. Give DollApparelSource::body and DollApparelSource::pose the doll's body and the pose it is bound to");
			}
			auto* subModel = doll.body;
			auto* pose = doll.pose;

			auto bones = subModel->GetBoneArray();
			dollBody.capsules.clear();
			for (int32 i = 0; doll.capsules && i < doll.capsuleCount && i < Dolls::Weapons::MAX_BODY_CAPSULES; i++)
			{
				auto& c = doll.capsules[i];
				int32 from = FindBoneByName(bones, c.from.c_str());
				int32 to = FindBoneByName(bones, c.to.c_str());
				if (from < 0 || to < 0) Throw(0, "(BodyCapsule (Name %s) ...): her skeleton has no bone %s", c.name.c_str(), from < 0 ? c.from.c_str() : c.to.c_str());

				Vec3 fromOffset{ 0, 0, 0 };
				Vec3 toOffset{ 0, 0, 0 };
				TransformDirection(model, c.fromOffset, fromOffset);
				TransformDirection(model, c.toOffset, toOffset);

				Tailor::TailorCapsule capsule;
				capsule.a = (model * pose->GetBindWorld(from)).GetPosition() + fromOffset;
				capsule.b = (model * pose->GetBindWorld(to)).GetPosition() + toOffset;
				capsule.radius = c.radius;
				capsule.part = ToTailorPart(c.part);
				dollBody.capsules.push_back(capsule);
			}

			Vec3 forward{ 1, 0, 0 };
			TransformDirection(model, doll.modelForward, forward);
			dollBody.forward = NormalizeOr(forward, Vec3{ 1, 0, 0 });
			dollBody.up = Vec3{ 0, 0, 1 };

			MakeBodyColliderMesh(doll, model);

			hasMeasurements = tailor->TryMeasure(dollBody, measurements);
			bodyTriangleRegions.assign(bodyColliderTriangles.size(), Tailor::BodyRegionMask::Any);
			if (hasMeasurements && !bodyColliderTriangles.empty())
			{
				Tailor::ClassifyBodyTrianglesByRegion(dollBody, measurements, bodyColliderVertices.data(), (int32)bodyColliderVertices.size(), bodyColliderTriangles.data(), (int32)bodyColliderTriangles.size(), bodyTriangleRegions.data());
			}
			garmentColliderCount = hasMeasurements ? tailor->GetGarmentColliders(dollBody, measurements, garmentColliders, MAX_GARMENT_COLLIDERS) : 0;
			hasDoll = true;
		}

		void ClearDoll() override
		{
			hasDoll = false;
			bodyColliderVertices.clear();
			bodyColliderTriangles.clear();
			bodyColliderLod = -1;
		}

		bool HasDoll() const override { return hasDoll; }
		bool HasMeasurements() const override { return hasMeasurements; }
		int32 BodyCapsuleCount() const override { return (int32)dollBody.capsules.size(); }
		const Tailor::TailorCapsule* BodyCapsules() const override { return dollBody.capsules.empty() ? nullptr : dollBody.capsules.data(); }
		void GetBodyFrame(Vec3& outForward, Vec3& outUp) const override { dollBody.GetBodyFrame(outForward, outUp); }
		int32 BodyColliderLod() const override { return bodyColliderLod; }

		const Vec3* BodyColliderVertices(OUT int32& count) const override { count = (int32)bodyColliderVertices.size(); return bodyColliderVertices.data(); }
		const Maths::Triangulation::IndexTriangle* BodyColliderTriangles(OUT int32& count) const override { count = (int32)bodyColliderTriangles.size(); return bodyColliderTriangles.data(); }
		const uint32* BodyTriangleRegions(OUT int32& count) const override { count = (int32)bodyTriangleRegions.size(); return bodyTriangleRegions.data(); }

		// Drafts the shirt to her measurements, cuts and sews it on MPlat's cloth tesselator and takes it into the physics, placed round her in the world
		void Build(const ShirtSettings& shirtSettings) override
		{
			Clear();
			ApparelProfileScope liveShirtBuildScope(EApparelProfileSlot::GenLiveShirt);
			ApparelProfilePhase liveShirtPhase;
			if (!hasDoll || !hasMeasurements)
			{
				Throw(0, "IClothShirtGeometry::Build: %s. Set the doll with SetDoll first, and give her doll file a (BodyCapsule ...) of part Torso to measure", hasDoll ? "her doll file has no Torso capsule to measure" : "no doll");
			}

			AutoFree<Graphics::IClothTesselatorSupervisor> tessSupervisor = Graphics::CreateClothTesselator();
			auto& tess = *tessSupervisor;
			Tailor::ShirtStyle style;
			style.fit = shirtSettings.fit;
			style.lengthBelowWaist = shirtSettings.lengthBelowWaist;
			style.sleeveLength = shirtSettings.sleeveLength;
			style.upperArmTaper = shirtSettings.upperArmTaper;
			style.wristTaper = shirtSettings.wristTaper;
			style.cuffHeight = shirtSettings.cuffHeight;
			style.collarStyle = shirtSettings.collar;
			style.princessSeams = shirtSettings.boning == EShirtBoning::Princess;
			style.frontStyle = shirtSettings.front;
			tailor->DraftShirt(measurements, style, tess);

			const uint32 bodiceRegions = Tailor::BodyRegionMask::Torso | Tailor::BodyRegionMask::Pelvis | Tailor::BodyRegionMask::LeftLeg | Tailor::BodyRegionMask::RightLeg;
			const uint32 collarRegions = Tailor::BodyRegionMask::Torso | Tailor::BodyRegionMask::Head;
			int32 panelCount = tess.PanelCount();
			std::vector<uint32> panelRegions((size_t)max(panelCount, 1), bodiceRegions);
			for (int32 p = 0; p < panelCount; p++)
			{
				cstr pName = tess.PanelName(Graphics::ID_CLOTH_PANEL(p));
				if (EqI(pName, "Left Sleeve") || Strings::EndsWithI(pName, "Left Cuff") || Strings::EndsWithI(pName, "Left Lip Cuff")) panelRegions[(size_t)p] = Tailor::BodyRegionMask::LeftArm;
				else if (EqI(pName, "Right Sleeve") || Strings::EndsWithI(pName, "Right Cuff") || Strings::EndsWithI(pName, "Right Lip Cuff")) panelRegions[(size_t)p] = Tailor::BodyRegionMask::RightArm;
				else if (EqI(pName, "Collar")) panelRegions[(size_t)p] = collarRegions;
				else panelRegions[(size_t)p] = bodiceRegions;
			}
			shirtParticleRegions.assign((size_t)max(tess.ParticleCount(), 0), Tailor::BodyRegionMask::Any);
			Tailor::ClassifyClothParticlesByPanelRegions(tess, panelRegions.data(), panelCount, shirtParticleRegions.data());

			// The UVs of each corner are the pattern coordinates of its panel, a texture repeat every SHIRT_UV_METRES
			std::vector<Vec2> cornerUVs;
			int32 nTriangles = tess.TriangleCount();
			cornerUVs.resize(3 * (size_t)nTriangles);
			auto* vt = tess.VertexTriangles();
			auto* vertices = tess.Vertices();
			for (int32 t = 0; t < nTriangles; t++)
			{
				const int32 corner[3] = { vt[t].a, vt[t].b, vt[t].c };
				for (int32 k = 0; k < 3; k++)
				{
					cornerUVs[3 * t + k] = vertices[corner[k]].pattern * (1.0f / SHIRT_UV_METRES);
				}
			}

			liveShirtPhase.Next(EApparelProfileSlot::GenLiveShirtDraft);
			shirt->LoadFromTesselator(tess);

			// Her body mesh fits the shirt; the capsules, drawn well in under it, only backstop it. The shirt as placed is moved out of the mesh before it drapes
			bool hasBodyMesh = !bodyColliderTriangles.empty();
			Maths::Physics::ParticleCapsule shirtCapsules[MAX_GARMENT_COLLIDERS];
			for (int32 i = 0; i < garmentColliderCount; i++)
			{
				shirtCapsules[i] = garmentColliders[i];
				if (hasBodyMesh) shirtCapsules[i].radius *= MESH_CAPSULE_BACKSTOP;
			}
			shirt->SetColliders(shirtCapsules, garmentColliderCount);
			if (hasBodyMesh)
			{
				shirt->SetColliderMesh(bodyColliderVertices.data(), (int32)bodyColliderVertices.size(), bodyColliderTriangles.data(), (int32)bodyColliderTriangles.size(), SHIRT_MESH_CLEARANCE);
			}
			else
			{
				shirt->SetColliderMesh(nullptr, 0, nullptr, 0, 0);
			}

			// IClothPhysics drops triangles that a seam made degenerate, so the corners are matched to its triangles in order, skipping those
			std::vector<int32> kept;
			auto* pt = tess.ParticleTriangles();
			for (int32 t = 0; t < nTriangles; t++)
			{
				if (pt[t].a == pt[t].b || pt[t].b == pt[t].c || pt[t].c == pt[t].a) continue;
				kept.push_back(t);
			}

			Prepare(*shirt, [&cornerUVs, &kept](int32 t, int32 corner)
			{
				return cornerUVs[3 * (size_t)kept[t] + corner];
			});
			shirt->UpdateNormals();
			shirtTriangleKinds.assign((size_t)max(shirt->TriangleCount(), 0), 0);
			shirtTrianglePanels.assign((size_t)max(shirt->TriangleCount(), 0), 0);
			for (int32 t = 0; t < shirt->TriangleCount() && (size_t)t < kept.size(); t++)
			{
				Graphics::ID_CLOTH_PANEL panelId = vertices[vt[kept[(size_t)t]].a].panel;
				cstr pName = tess.PanelName(panelId);
				shirtTrianglePanels[(size_t)t] = panelId.value;
				uint8 mark = 0;
				if (EqI(pName, "Left Sleeve") || EqI(pName, "Right Sleeve")) mark = 1;
				else if (Strings::EndsWithI(pName, "Cuff"))
				{
					float minY = 0.0f;
					for (int32 k = 0; k < 3; k++) minY = min(minY, cornerUVs[3 * (size_t)kept[(size_t)t] + k].y * SHIRT_UV_METRES);
					mark = minY < -shirtSettings.cuffHeight - 0.0005f ? 3 : 2;
				}
				else if (EqI(pName, "Collar"))
				{
					float maxY = 0.0f;
					for (int32 k = 0; k < 3; k++) maxY = max(maxY, cornerUVs[3 * (size_t)kept[(size_t)t] + k].y * SHIRT_UV_METRES);
					mark = maxY < 0.019f ? 5 : 4;
				}
				shirtTriangleKinds[(size_t)t] = mark;
			}
			int32 seamCount = Tailor::ExtractShirtSeamEdges(tess, nullptr, 0);
			shirtSeamEdges.resize((size_t)max(seamCount, 0));
			if (seamCount > 0) Tailor::ExtractShirtSeamEdges(tess, shirtSeamEdges.data(), seamCount);

			// Apply boning stiffness band for the live-physics shirt
			if (shirtSettings.boning != EShirtBoning::None && shirtSettings.boningStiffness > 0.0f && shirt->TriangleCount() > 0 && shirt->ParticleCount() > 0)
			{
				std::vector<int32> logicalTessPanels((size_t)max(nTriangles, 0), 0);
				Tailor::ExtractShirtTrianglePanels(tess, logicalTessPanels.data(), (int32)logicalTessPanels.size());
				int32 nPhysTris = shirt->TriangleCount();
				std::vector<int32> logicalPanels((size_t)nPhysTris, 0);
				std::vector<int32> frontCorners((size_t)nPhysTris * 3);
				std::vector<Vec2> frontUVs((size_t)nPhysTris * 3);
				auto* physTris = shirt->Triangles();
				for (int32 t = 0; t < nPhysTris && (size_t)t < kept.size(); t++)
				{
					logicalPanels[(size_t)t] = logicalTessPanels[(size_t)kept[(size_t)t]];
					frontCorners[3 * (size_t)t + 0] = physTris[t].a;
					frontCorners[3 * (size_t)t + 1] = physTris[t].c;
					frontCorners[3 * (size_t)t + 2] = physTris[t].b;
					frontUVs[3 * (size_t)t + 0] = cornerUVs[3 * (size_t)kept[(size_t)t] + 0];
					frontUVs[3 * (size_t)t + 1] = cornerUVs[3 * (size_t)kept[(size_t)t] + 2];
					frontUVs[3 * (size_t)t + 2] = cornerUVs[3 * (size_t)kept[(size_t)t] + 1];
				}
				std::vector<int32> liveBoningEdges;
				CollectShirtBoningEdges(
					shirtSettings.boning,
					shirt->ParticleCount(),
					shirtSeamEdges.empty() ? nullptr : shirtSeamEdges.data(),
					(int32)shirtSeamEdges.size(),
					frontCorners.data(),
					frontUVs.data(),
					shirtTriangleKinds.data(),
					logicalPanels.data(),
					nPhysTris,
					SHIRT_UV_METRES,
					liveBoningEdges);
				if (!liveBoningEdges.empty())
				{
					constexpr float LIVE_BONING_BAND_HALF_WIDTH = 0.012f;
					if (shirtSettings.boningStiffness > 0.0f)
					{
						shirt->SetBoningBand(liveBoningEdges.data(), (int32)(liveBoningEdges.size() / 2), LIVE_BONING_BAND_HALF_WIDTH, clamp(shirtSettings.boningStiffness, 0.0f, 1.0f));
					}
				}
			}
			int32 nP = shirt->ParticleCount();
			auto* pArr = shirt->Particles();
			shirtPinnedFlags.assign((size_t)max(nP, 0), 0);
			for (int32 pi = 0; pi < nP; pi++)
			{
				shirtPinnedFlags[(size_t)pi] = pArr[pi].inverseMass <= 0.0f ? 1 : 0;
			}
			layerOffsets.clear();
			hasShirt = true;
			liveShirtPhase.Next(EApparelProfileSlot::GenLiveShirtFinish);
		}

		void Clear() override
		{
			attachmentRevision = NextAttachmentRevision();
			hasShirt = false;
			shirtSeamEdges.clear();
			shirtPinnedFlags.clear();
			shirtTrianglePanels.clear();
		}

		bool IsBuilt() const override { return hasShirt; }

		void SetGPUSolver(Graphics::IGPUClothSolver* solver) override { shirt->SetGPUSolver(solver); }
		void SetPhysicsSettings(const Tailor::ClothPhysicsSettings& settings) override { shirt->SetSettings(settings); }
		void SetWind(const Maths::Physics::GustingWind& wind, bool isOn) override { shirt->SetWind(wind, isOn); }
		int32 Advance(float dt) override { return shirt->Advance(dt); }
		void UpdateNormals() override { shirt->UpdateNormals(); }
		void Reset() override { shirt->Reset(); }
		void GetStats(OUT Tailor::ClothPhysicsStats& stats) const override { shirt->GetStats(stats); }
		int32 ParticleCount() const override { return shirt->ParticleCount(); }
		const Maths::Physics::PhysicsParticle* Particles() const override { return shirt->Particles(); }
		int32 TriangleCount() const override { return shirt->TriangleCount(); }
		const Maths::Physics::ParticleTriangle* Triangles() const override { return shirt->Triangles(); }

		const uint8* TriangleMaterialKinds(OUT int32& count) const override { count = (int32)shirtTriangleKinds.size(); return shirtTriangleKinds.data(); }
		const uint32* ShirtParticleRegions(OUT int32& count) const override { count = (int32)shirtParticleRegions.size(); return shirtParticleRegions.data(); }
		const uint8* PinnedFlags(OUT int32& count) const override { count = (int32)shirtPinnedFlags.size(); return shirtPinnedFlags.data(); }
		const int32* TrianglePanels(OUT int32& count) const override { count = (int32)shirtTrianglePanels.size(); return shirtTrianglePanels.data(); }
		const Tailor::ShirtSeamEdge* SeamEdges(OUT int32& count) const override { count = (int32)shirtSeamEdges.size(); return shirtSeamEdges.data(); }

		// Layers the shirt with the trousers, as the skinned shirt is layered. The shirt's particles are where the physics has them now and the trousers are in the world;
		// the offsets are drawn, so the physics is left as it is
		void LayerWithTrousers(const Vec3* trouserWorld, int32 trouserCount, float waistAlongUp, cr_vec3 bodyUpWorld, bool tucked) override
		{
			ClearTrousersLayer();
			if (!hasShirt) return;
			int32 nP = shirt->ParticleCount();
			auto* particles = shirt->Particles();
			std::vector<Vec3> shirtNow((size_t)max(nP, 0));
			for (int32 i = 0; i < nP; i++) shirtNow[(size_t)i] = particles[i].position;
			std::vector<Vec3> layered;
			LayerShirtWithTrousers(shirtNow.data(), nP, trouserWorld, trouserCount, waistAlongUp, bodyUpWorld, tucked, layered);
			if (layered.size() == shirtNow.size())
			{
				layerOffsets.resize(layered.size());
				for (size_t i = 0; i < layered.size(); i++) layerOffsets[i] = layered[i] - shirtNow[i];
				if (tucked)
				{
					clipTucked = true;
					tuckCutoff = waistAlongUp - 0.015f;
					clipHeights.resize(shirtNow.size());
					for (size_t i = 0; i < shirtNow.size(); i++) clipHeights[i] = Dot(shirtNow[i], bodyUpWorld);
				}
			}
			ComputeHiddenEdges();
		}

		void ClearTrousersLayer() override
		{
			layerOffsets.clear();
			hiddenEdges.clear();
			clipHeights.clear();
			clipTucked = false;
		}


	public:
		uint64 AttachmentRevision() const override { return attachmentRevision; }

		bool EvalAttachment(int32 triangle, Vec3 bary, OUT Vec3& position, OUT Vec3& normal) const override
		{
			if (!hasShirt || triangle < 0 || triangle >= shirt->TriangleCount()) return false;
			const auto* particles = shirt->Particles();
			const auto& t = shirt->Triangles()[triangle];
			int32 n = shirt->ParticleCount();
			if (!particles || t.a < 0 || t.b < 0 || t.c < 0 || t.a >= n || t.b >= n || t.c >= n) return false;
			Vec3 a = LayeredPosition(particles, t.a);
			Vec3 b = LayeredPosition(particles, t.b);
			Vec3 c = LayeredPosition(particles, t.c);
			const auto* particleNormals = shirt->Normals();
			Vec3 face = Cross(b - a, c - a);
			float fl = Length(face);
			Vec3 fallback = fl > 1.0e-12f ? face * (1.0f / fl) : Vec3{ 0, 0, 1 };
			Vec3 nn = particleNormals ? particleNormals[t.a] * bary.x + particleNormals[t.b] * bary.y + particleNormals[t.c] * bary.z : fallback;
			float len = Length(nn);
			normal = len > 1.0e-8f ? nn * (1.0f / len) : fallback;
			position = a * bary.x + b * bary.y + c * bary.z + normal * FACE_OFFSET;
			return true;
		}

		void GetAttachmentSurface(std::vector<AttachmentTriangle>& triangles) const override
		{
			triangles.clear();
			if (!hasShirt) return;
			const auto* particles = shirt->Particles();
			const auto* trs = shirt->Triangles();
			const auto* particleNormals = shirt->Normals();
			int32 n = shirt->ParticleCount();
			if (!particles || !trs) return;
			for (int32 i = 0; i < shirt->TriangleCount(); i++)
			{
				const auto& t = trs[i];
				int32 idx[3] = { t.a, t.b, t.c };
				if (idx[0] < 0 || idx[1] < 0 || idx[2] < 0 || idx[0] >= n || idx[1] >= n || idx[2] >= n) continue;
				uint8 kind = (size_t)i < shirtTriangleKinds.size() ? shirtTriangleKinds[(size_t)i] : (uint8)0;
				if (kind == 3) continue;
				AttachmentTriangle out;
				out.kind = kind;
				out.source = i;
				Vec3 p[3] = { LayeredPosition(particles, idx[0]), LayeredPosition(particles, idx[1]), LayeredPosition(particles, idx[2]) };
				Vec3 face = Cross(p[1] - p[0], p[2] - p[0]);
				float fl = Length(face);
				if (fl < 1.0e-12f) continue;
				int32 hidden = 0;
				for (int32 k = 0; k < 3; k++)
				{
					if (clipTucked && (size_t)idx[k] < clipHeights.size() && clipHeights[(size_t)idx[k]] < tuckCutoff) hidden++;
					Vec3 nn = particleNormals ? particleNormals[idx[k]] : face * (1.0f / fl);
					out.corner[k].position = p[k] + nn * FACE_OFFSET;
					out.corner[k].normal = nn;
					out.particle[k] = idx[k];
				}
				if (hidden == 3) continue;
				triangles.push_back(out);
			}
		}

		void UpdateDrawArrays() override
		{
			RefreshDrawArrays();
		}

		void UpdateDrawnArrays(bool isWireframe) override
		{
			if (isWireframe) WriteWire();
			else WriteSolid();
		}

		void GetSolidDraw(OUT const Vec3*& outPositions, OUT const Vec3*& outNormals, OUT int32& count) const override
		{
			outPositions = positions.data();
			outNormals = normals.data();
			count = (int32)positions.size();
		}

		const Vec2* SolidUVs() const override { return uvs.data(); }

		int32 DrawTriangleCount() const override { return (int32)(corners.size() / 6); }

		void GetWireDraw(OUT const Vec3*& outPositions, OUT const Vec3*& outNormals, OUT int32& count) const override
		{
			outPositions = wirePositions.data();
			outNormals = wireNormals.data();
			count = (int32)wirePositions.size();
		}

		// The finished solid draw corners, triangle by triangle, each triangle with the material of its shirt part, by its Apparel::EShirtMaterialKind,
		// as the Cloth stage's mesh build gave them
		std::unordered_map<int32, RGBAb> paintedTriangles;

		void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) override
		{
			paintedTriangles.clear();
			if (overrides && count > 0)
			{
				paintedTriangles.reserve((size_t)count);
				for (int32 i = 0; i < count; i++)
				{
					if (overrides[i].triangleIndex >= 0)
					{
						paintedTriangles[overrides[i].triangleIndex] = overrides[i].colour;
					}
				}
			}
		}

		void WriteSolidDrawCorners(const GarmentMaterial& baseMaterial, const ShirtSettings& settings, IApparelDrawSink& sink) const override
		{
			int32 positionCount = (int32)positions.size();
			if (positionCount <= 0 || uvs.size() < (size_t)positionCount || normals.size() < (size_t)positionCount) return;
			int32 nTriangles = (int32)(corners.size() / 6);
			GarmentMaterial parts[SHIRT_MATERIAL_KIND_COUNT];
			GetShirtPartMaterials(baseMaterial, settings, parts);
			for (int32 i = 0; i + 2 < positionCount; i += 3)
			{
				size_t t = nTriangles > 0 ? ((size_t)i / 3) % (size_t)nTriangles : 0;
				int32 mark = t < shirtTriangleKinds.size() ? shirtTriangleKinds[t] : 0;
				GarmentMaterial mat = mark > 0 && mark < SHIRT_MATERIAL_KIND_COUNT ? parts[mark] : parts[0];
				if (!paintedTriangles.empty() && nTriangles > 0)
				{
					auto pit = paintedTriangles.find((int32)t);
					if (pit != paintedTriangles.end())
					{
						mat.colour = pit->second;
						mat.keepsTextures = false;
					}
				}
				GarmentDrawCorner c[3];
				for (int32 k = 0; k < 3; k++)
				{
					c[k].position = positions[(size_t)(i + k)];
					c[k].normal = normals[(size_t)(i + k)];
					c[k].uv = uvs[(size_t)(i + k)];
					c[k].material = mat;
				}
				sink.AddTriangle(c[0], c[1], c[2]);
			}
		}

		int32 DrawnTriangles(bool isWireframe) const override
		{
			return isWireframe ? (int32)(wirePositions.size() / 3) : (int32)(corners.size() / 3);
		}
	};

	IClothShirtGeometry* CreateClothShirtGeometry()
	{
		return new ClothShirtGeometry();
	}
}
