// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The skinned shirt of rococo.animatrix stages (Locomotion, Weapons, etc.), behind ISkinnedShirt (animatrix.impl.h):
// drafts and settles a tailored shirt in the doll's bind model space, transfers skinning weights from the body (and non-Hair skin followers)
// via Rococo::Tailor::TransferSkinWeights (barycentric closest-triangle interpolation + Laplacian edge smoothing),
// and deforms the shirt mesh each frame from the doll's live ISkeletonPose.
#include "animatrix.impl.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.tailor.h>
#include <rococo.dolls.skinning.h>
#include <rococo.dolls.ik.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <algorithm>
#include <unordered_map>

namespace Rococo::Animatrix
{
	// ---- Skin link debug draw, shared by the skinned shirt and the shirt of the Cloth mode ----

	namespace SkinLinks
	{
	constexpr float LINK_RADIUS = 0.0012f;
	constexpr float LINK_END_RADIUS = 0.003f;   // The ball at the body end of a link
	constexpr float LONG_LINK_METRES = 0.03f;    // A link longer than this in the bind pose is drawn red, as are mismatched and fallback links
	const RGBAb LINK_TORSO_COLOUR{ 40, 220, 70, 255 };
	const RGBAb LINK_LEFT_ARM_COLOUR{ 50, 110, 255, 255 };
	const RGBAb LINK_RIGHT_ARM_COLOUR{ 220, 60, 230, 255 };
	const RGBAb LINK_SEAM_COLOUR{ 255, 220, 20, 255 };
	const RGBAb LINK_SUSPECT_COLOUR{ 255, 30, 30, 255 };
	const RGBAb LINK_OTHER_COLOUR{ 230, 230, 230, 255 };
	// Heads of red (suspect) links show the cause, in this priority: black = unmatched, orange = fallback, cyan = region mismatch, white = longer than 30 mm
	const RGBAb LINK_UNMATCHED_HEAD_COLOUR{ 20, 20, 20, 255 };
	const RGBAb LINK_FALLBACK_HEAD_COLOUR{ 255, 140, 0, 255 };
	const RGBAb LINK_MISMATCH_HEAD_COLOUR{ 0, 235, 255, 255 };
	const RGBAb LINK_LONG_HEAD_COLOUR{ 255, 255, 255, 255 };

	bool IsSuspectLink(const Tailor::SkinTransferDebugLink& link)
	{
		if (link.bodyTriangleIndex == 0xFFFFFFFFu || link.isFallback || link.linkDistance > LONG_LINK_METRES) return true;
		return (link.clothRegion & link.bodyRegion) == 0;
	}

	RGBAb LinkColour(const Tailor::SkinTransferDebugLink& link)
	{
		if (IsSuspectLink(link)) return LINK_SUSPECT_COLOUR;
		if (link.isSeam) return LINK_SEAM_COLOUR;
		if ((link.clothRegion & Tailor::BodyRegionMask::LeftArm) != 0) return LINK_LEFT_ARM_COLOUR;
		if ((link.clothRegion & Tailor::BodyRegionMask::RightArm) != 0) return LINK_RIGHT_ARM_COLOUR;
		if ((link.clothRegion & (Tailor::BodyRegionMask::Torso | Tailor::BodyRegionMask::Pelvis)) != 0) return LINK_TORSO_COLOUR;
		return LINK_OTHER_COLOUR;
	}

	// The ball at the body end of a link: for a suspect link the colour of its cause, otherwise the shaft colour
	RGBAb LinkHeadColour(const Tailor::SkinTransferDebugLink& link)
	{
		if (link.bodyTriangleIndex == 0xFFFFFFFFu) return LINK_UNMATCHED_HEAD_COLOUR;
		if (!IsSuspectLink(link)) return LinkColour(link);
		if (link.isFallback) return LINK_FALLBACK_HEAD_COLOUR;
		if ((link.clothRegion & link.bodyRegion) == 0) return LINK_MISMATCH_HEAD_COLOUR;
		return LINK_LONG_HEAD_COLOUR;
	}

	void SetRodMaterial(Graphics::IRodTesselator& rod, RGBAb colour)
	{
		auto material = Graphics::MaterialVertexData::Untextured(colour, 0.1f);
		rod.SetMaterialBottom(material);
		rod.SetMaterialMiddle(material);
		rod.SetMaterialTop(material);
	}

	void EmitRod(Graphics::IRodTesselator& rod, Graphics::IMeshBuilder& mb, cr_m4x4 frame)
	{
		rod.TransformVertices(frame);
		Graphics::VertexTriangle t;
		while (rod.PopNextTriangle(t))
		{
			mb.AddTriangleEx(t);
		}
	}

	void AddLinkRod(Graphics::IRodTesselator& rod, Graphics::IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, RGBAb colour)
	{
		Matrix4x4 frame = Matrix4x4::Identity();
		float length = 0;
		if (!Maths::TryGetFrameAlong(a, b, 0.0005f, frame, length)) return;
		rod.Clear();
		rod.UseSmoothNormals();
		rod.SetTubeCaps(false, false);
		SetRodMaterial(rod, colour);
		rod.SetOrigin(Vec3{ 0, 0, 0 });
		rod.AddTube(Metres{ length }, Metres{ LINK_RADIUS }, Metres{ LINK_RADIUS }, 4);
		EmitRod(rod, mb, frame);
	}

	void AddLinkBall(Graphics::IRodTesselator& rod, Graphics::IMeshBuilder& mb, cr_vec3 centre, RGBAb colour)
	{
		rod.Clear();
		rod.UseSmoothNormals();
		SetRodMaterial(rod, colour);
		rod.SetOrigin(Vec3{ 0, 0, -LINK_END_RADIUS });
		rod.AddSphere(Metres{ LINK_END_RADIUS }, 4, 5); // AddSphere throws unless nRings >= 4 and nDivs >= 3
		EmitRod(rod, mb, Matrix4x4::Translate(centre));
	}

	// Builds (or rebuilds) the mesh of rods and balls of the links, named meshName, into entityId, which is made if it is not active.
	// clothPositions are the cloth particles as drawn now, bodyPositions the body vertices as posed now, both in the same space
	void BuildMesh(
		Platform& platform,
		cstr meshName,
		ESkinLinkDebug linkDebugMode,
		const Tailor::SkinTransferDebugLink* debugLinks,
		int32 linkCount,
		const Vec3* clothPositions,
		int32 clothCount,
		const Vec3* bodyPositions,
		int32 bodyCount,
		const Maths::Triangulation::IndexTriangle* bodyTriangles,
		int32 bodyTriangleCount,
		Components::ROID& debugEntityId)
	{
		auto& rod = platform.tesselators.rod;
		auto& mb = platform.graphics.meshes;
		mb.Begin(to_fstring(meshName));
		int32 drawn = 0;
		size_t n = (size_t)min(max(linkCount, 0), max(clothCount, 0));
		for (size_t i = 0; linkDebugMode != ESkinLinkDebug::Off && i < n; i++)
		{
			const auto& link = debugLinks[i];
			if (link.bodyTriangleIndex == 0xFFFFFFFFu)
			{
				// Unmatched: there is no body point, so mark the cloth vertex with a black head and no shaft
				if (linkDebugMode == ESkinLinkDebug::SeamsAndSuspects && !link.isSeam && !IsSuspectLink(link)) continue;
				AddLinkBall(rod, mb, clothPositions[i], LINK_UNMATCHED_HEAD_COLOUR);
				drawn++;
				continue;
			}
			if (link.bodyTriangleIndex >= (uint32)max(bodyTriangleCount, 0)) continue;
			if (linkDebugMode == ESkinLinkDebug::SeamsAndSuspects && !link.isSeam && !IsSuspectLink(link)) continue;

			const auto& tri = bodyTriangles[link.bodyTriangleIndex];
			if (tri.a < 0 || tri.a >= bodyCount || tri.b < 0 || tri.b >= bodyCount || tri.c < 0 || tri.c >= bodyCount) continue;
			Vec3 bodyPoint = bodyPositions[(size_t)tri.a] * link.bodyBarycentric.x + bodyPositions[(size_t)tri.b] * link.bodyBarycentric.y + bodyPositions[(size_t)tri.c] * link.bodyBarycentric.z;
			RGBAb colour = LinkColour(link);
			AddLinkRod(rod, mb, clothPositions[i], bodyPoint, colour);
			AddLinkBall(rod, mb, bodyPoint, LinkHeadColour(link));
			drawn++;
		}
		rod.Clear();

		if (drawn == 0)
		{
			// A mesh needs triangles: a token sliver far under the floor
			Graphics::ObjectVertex v[3];
			for (int32 k = 0; k < 3; k++)
			{
				v[k].position = Vec3{ 0.001f * (float)k, 0, -100.0f };
				v[k].normal = Vec3{ 0, 0, 1 };
				v[k].uv = Vec2{ 0, 0 };
				v[k].material = Graphics::MaterialVertexData::Untextured(LINK_OTHER_COLOUR, 0.1f);
			}
			mb.AddTriangle(v[0], v[1], v[2]);
		}

		mb.End(true, false);
		mb.SetShadowCasting(to_fstring(meshName), false);

		if (!debugEntityId || !platform.world.ECS.IsActive(debugEntityId))
		{
			debugEntityId = platform.world.ECS.NewROID();
			auto debugBody = Components::API::ForIBodyComponent::Add(debugEntityId);
			debugBody->SetModelMatrix(Matrix4x4::Identity());
			debugBody->SetScale(Vec3{ 1, 1, 1 });
			debugBody->SetMeshByName(to_fstring(meshName));
		}
	}

		void DestroyMesh(Platform& platform, Components::ROID& debugEntityId)
		{
			if (debugEntityId && platform.world.ECS.IsActive(debugEntityId))
			{
				platform.world.ECS.Deprecate(debugEntityId);
			}
			debugEntityId = Components::ROID();
		}
	}

	class SkinnedShirt final : public ISkinnedShirt
	{
		static constexpr float FACE_OFFSET = 0.0008f;
		static constexpr float SHIRT_PARTICLE_RADIUS = 0.008f;
		static constexpr float SHIRT_UV_METRES = 0.5f;
		static constexpr int32 MAX_GARMENT_COLLIDERS = 32;
		static constexpr int32 MAX_COLLIDER_TRIANGLES = 20000;
		static constexpr float SHIRT_MESH_CLEARANCE = 0.007f;
		static constexpr float MESH_CAPSULE_BACKSTOP = 0.55f;
		static constexpr int32 SETTLE_FRAMES = 45;
		static constexpr cstr MATERIAL_FILE = "!textures/hv/materials/hi-rez/fabric.sexml";
		static constexpr cstr MATERIAL_NAME = "fabric.wool";
		static constexpr int32 MAX_SUBDIV_K = 28; // Supports up to ~784k mesh points on a ~1k-particle shirt

		static EShirtWeave ResolveAvailableWeave(Platform& platform, EShirtWeave requested, OUT bool& outHasWeave)
		{
			if (ShirtWeave::IsShaderAvailable(platform, requested))
			{
				outHasWeave = true;
				return requested;
			}
			if (requested != EShirtWeave::Plain && ShirtWeave::IsShaderAvailable(platform, EShirtWeave::Plain))
			{
				outHasWeave = true;
				return EShirtWeave::Plain;
			}
			outHasWeave = false;
			return EShirtWeave::Plain;
		}

		class BindDollTailoring final : public Tailor::IDollTailoring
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

		static Tailor::ETailorBodyPart ToTailorPart(EBodyPart part)
		{
			switch (part)
			{
			case EBodyPart::Pelvis: return Tailor::ETailorBodyPart::Pelvis;
			case EBodyPart::Torso: return Tailor::ETailorBodyPart::Torso;
			case EBodyPart::Head: return Tailor::ETailorBodyPart::Head;
			case EBodyPart::UpperArm: return Tailor::ETailorBodyPart::UpperArm;
			case EBodyPart::Forearm: return Tailor::ETailorBodyPart::Forearm;
			case EBodyPart::Thigh: return Tailor::ETailorBodyPart::Thigh;
			case EBodyPart::Shin: return Tailor::ETailorBodyPart::Shin;
			default: return Tailor::ETailorBodyPart::Other;
			}
		}

		static int32 FindBoneByName(ArrayInternal<Dolls::Geometry::Bone> bones, cstr name)
		{
			if (!name || !*name) return -1;
			for (size_t i = 0; i < bones.nElements; i++)
			{
				cstr boneName = bones.data[i].boneName;
				if (boneName && Strings::EqI(boneName, name)) return (int32)i;
			}
			return -1;
		}

		static Tailor::GarmentSkinWeights ExtractVertexWeights(
			const Dolls::Geometry::Vertex& v,
			const int32* followerToBodyMap,
			int32 followerBoneCount,
			ArrayInternal<Dolls::Geometry::Bone> followerBones)
		{
			Dolls::Geometry::Influence mapped[Dolls::Geometry::Vertex::MAX_INFLUENCES];
			int32 mappedCount = 0;
			for (int32 k = 0; k < Dolls::Geometry::Vertex::MAX_INFLUENCES; k++)
			{
				auto inf = v.influences[k];
				if (inf.weight <= 0) continue;
				int32 boneId = inf.boneId;
				if (followerToBodyMap != nullptr)
				{
					int32 resolved = -1;
					int32 cursor = boneId;
					int32 guard = 0;
					while (cursor >= 0 && cursor < followerBoneCount && guard < 64)
					{
						if (followerToBodyMap[cursor] >= 0)
						{
							resolved = followerToBodyMap[cursor];
							break;
						}
						if ((size_t)cursor >= followerBones.nElements) break;
						int32 parent = followerBones.data[cursor].parentBoneId;
						if (parent == cursor) break;
						cursor = parent;
						guard++;
					}
					boneId = resolved >= 0 ? resolved : 0;
				}
				mapped[mappedCount].boneId = boneId;
				mapped[mappedCount].weight = inf.weight;
				mappedCount++;
			}

			auto sw4 = Dolls::Skinning::SelectTopInfluences(mapped, mappedCount);
			Tailor::GarmentSkinWeights out;
			float sum = 0.0f;
			for (int32 k = 0; k < 4; k++)
			{
				out.bone[k] = sw4.bone[k];
				out.weight[k] = (float)sw4.weight[k] / 65535.0f;
				sum += out.weight[k];
			}
			if (sum > 0.0f)
			{
				float inv = 1.0f / sum;
				for (int32 k = 0; k < 4; k++) out.weight[k] *= inv;
			}
			else
			{
				out = Tailor::GarmentSkinWeights();
			}
			return out;
		}

		static void AppendSkinnedCollider(
			const Dolls::Geometry::ISubModel& subModel,
			const int32* followerToBodyMap,
			int32 followerBoneCount,
			std::vector<Vec3>& outVertices,
			std::vector<Tailor::GarmentSkinWeights>& outWeights,
			std::vector<Maths::Triangulation::IndexTriangle>& outTriangles)
		{
			int32 lodCount = subModel.GetLODCount();
			if (lodCount <= 0) return;

			auto countLodTris = [](const Dolls::Geometry::ILod& lod)
			{
				size_t total = 0;
				for (int32 i = 0; i < lod.GetSectionCount(); i++) total += lod.GetSection(i).GetTriangleArray().nElements;
				return total;
			};

			int32 chosen = lodCount - 1;
			for (int32 l = 0; l < lodCount; l++)
			{
				if (countLodTris(subModel.Lod(l)) <= (size_t)MAX_COLLIDER_TRIANGLES)
				{
					chosen = l;
					break;
				}
			}

			auto& lod = subModel.Lod(chosen);
			auto vertices = lod.GetVertexArray();
			auto followerBones = subModel.GetBoneArray();
			int32 firstVertex = (int32)outVertices.size();
			outVertices.reserve(outVertices.size() + vertices.nElements);
			outWeights.reserve(outWeights.size() + vertices.nElements);
			for (size_t i = 0; i < vertices.nElements; i++)
			{
				outVertices.push_back(vertices.data[i].position);
				outWeights.push_back(ExtractVertexWeights(vertices.data[i], followerToBodyMap, followerBoneCount, followerBones));
			}

			outTriangles.reserve(outTriangles.size() + countLodTris(lod));
			for (int32 s = 0; s < lod.GetSectionCount(); s++)
			{
				auto sectionTris = lod.GetSection(s).GetTriangleArray();
				for (size_t t = 0; t < sectionTris.nElements; t++)
				{
					auto& tri = sectionTris.data[t];
					Maths::Triangulation::IndexTriangle it;
					it.a = firstVertex + tri.A;
					it.b = firstVertex + tri.B;
					it.c = firstVertex + tri.C;
					outTriangles.push_back(it);
				}
			}
		}

		// The material of a part dyed with a colour chosen with the colour picker
		static Graphics::MaterialVertexData MakeTintedMaterial(const Graphics::MaterialVertexData& bodiceMaterial, RGBAb tint)
		{
			if (bodiceMaterial.txColourId != Graphics::TextureSliceId(-1))
			{
				Graphics::MaterialVertexData mat = bodiceMaterial;
				mat.colour = RGBAb(tint.red, tint.green, tint.blue, 48);
				return mat;
			}
			return Graphics::MaterialVertexData::Untextured(RGBAb(tint.red, tint.green, tint.blue, 255), bodiceMaterial.gloss);
		}

		static Graphics::MaterialVertexData MakeSleeveMaterial(const Graphics::MaterialVertexData& bodiceMaterial, EShirtSleeveColour colour)
		{
			if (colour == EShirtSleeveColour::MatchBodice) return bodiceMaterial;

			RGBAb tint(244, 244, 246, 0);
			switch (colour)
			{
			case EShirtSleeveColour::White: tint = RGBAb(244, 244, 246, 0); break;
			case EShirtSleeveColour::Black: tint = RGBAb(34, 34, 40, 0); break;
			case EShirtSleeveColour::Red:   tint = RGBAb(196, 44, 44, 0); break;
			case EShirtSleeveColour::Blue:  tint = RGBAb(52, 112, 212, 0); break;
			case EShirtSleeveColour::Green: tint = RGBAb(46, 148, 76, 0); break;
			case EShirtSleeveColour::Navy:  tint = RGBAb(34, 52, 108, 0); break;
			case EShirtSleeveColour::Gold:  tint = RGBAb(218, 174, 48, 0); break;
			default: return bodiceMaterial;
			}

			if (bodiceMaterial.txColourId != Graphics::TextureSliceId(-1))
			{
				Graphics::MaterialVertexData mat = bodiceMaterial;
				// Alpha blends the fabric colour texture over the vertex colour (~19% weave, ~81% crisp sleeve colour) while keeping the wool normal map
				mat.colour = RGBAb(tint.red, tint.green, tint.blue, 48);
				return mat;
			}
			return Graphics::MaterialVertexData::Untextured(tint, bodiceMaterial.gloss);
		}

		static Graphics::MaterialVertexData LoadShirtMaterial(Platform& platform, EShirtWeave weave)
		{
			// The weave shader dyes the cloth with the vertex colour, so the bodice is the wool's average colour and no fabric texture is loaded
			bool hasWeave = false;
			ResolveAvailableWeave(platform, weave, hasWeave);
			if (hasWeave)
			{
				return Graphics::MaterialVertexData::Untextured(RGBAb(128, 125, 121, 255), 0.05f);
			}
			auto flat = Graphics::MaterialVertexData::Untextured(RGBAb(70, 96, 150, 255), 0.05f);
			try
			{
				auto& materials = platform.graphics.renderer.Materials();
				Graphics::MaterialId id = materials.GetMaterialId(MATERIAL_NAME);
				if (!materials.IsDefined(id))
				{
					materials.LoadMaterialTextureFile(MATERIAL_FILE);
					materials.CommitMaterials();
					id = materials.GetMaterialId(MATERIAL_NAME);
				}
				if (materials.IsDefined(id))
				{
					Graphics::MaterialVertexData textured;
					textured.colour = RGBAb(255, 255, 255, 255);
					textured.txColourId = materials.GetMaterialColourTextureIndex(id);
					textured.txNormalId = materials.GetMaterialNormalTextureIndex(id);
					textured.gloss = 0.05f;
					return textured;
				}
			}
			catch (IException&)
			{
			}
			return flat;
		}

		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;

		std::vector<Vec3> bindPositions;
		std::vector<uint8> coveredBodyTriangles;
		std::vector<Vec3> bindNormals;
		std::vector<Tailor::GarmentSkinWeights> skinWeights; // Bone indices are indices into paletteBones
		std::vector<int32> paletteBones;
		std::vector<Matrix4x4> skinPalette;

		std::vector<Vec3> skinnedPositions;
		std::vector<Vec3> skinnedNormals;

		// Base (physics-resolution) triangles: 3 particle indices & 3 UVs per base triangle, in front-facing winding (a, c, b)
		std::vector<int32> baseCorners;
		std::vector<Vec2> baseUVs;
		// Per base triangle material kind: 0 bodice, 1 sleeve, 2 cuff band, 3 cuff turned-in lip, 4 collar/lapel outer, 5 collar/lapel stand crease
		std::vector<uint8> baseTriKind;
		int32 baseEdgeCount = 0;

		// Uniform k x k Phong subdivision state (keeps physics fast at ~1k particles while rendering ~10k..640k smooth mesh points)
		int32 meshDensityExp = 0;
		int32 subdivK = 1;
		int32 actualMeshPoints = 0;
		std::vector<Vec3> gridPosScratch;
		std::vector<Vec3> gridNormScratch;
		std::vector<Vec2> gridUVScratch;

		std::vector<Vec3> drawPositions;
		std::vector<Vec3> drawNormals;
		std::vector<float> drawBindHeights;  // Tucked: bind-pose height of each front-face draw vertex, for clipping the UVs of the spares at the mesh build
		std::vector<float> gridHeightScratch; // Tucked: bind-pose height of each subdivision grid point
		bool clipSpares = false;             // Tucked with the trousers on: the draw arrays carry spare triangles for the clips
		bool builtClipSpares = false;        // Whether the mesh was built with the spares
		float tuckCutoff = 0;                // Tucked: bind-pose height below which the shirt is clipped away
		Graphics::MaterialVertexData bodiceMaterial;
		EShirtSleeveColour bodyColour = EShirtSleeveColour::MatchBodice;
		EShirtSleeveColour sleeveColour = EShirtSleeveColour::MatchBodice;
		EShirtSleeveColour cuffColour = EShirtSleeveColour::MatchBodice;
		bool useCustomBodyColour = false;
		RGBAb customBodyColour{ 128, 125, 121, 255 };
		bool useCustomSleeveColour = false;
		RGBAb customSleeveColour{ 244, 244, 246, 255 };
		bool useCustomCuffColour = false;
		RGBAb customCuffColour{ 244, 244, 246, 255 };
		EShirtWeave weave = EShirtWeave::Plain;
		float cuffHeight = 0.025f;

		static Graphics::MaterialVertexData DarkenMaterial(Graphics::MaterialVertexData mat, float factor)
		{
			mat.colour = RGBAb((uint8)(mat.colour.red * factor), (uint8)(mat.colour.green * factor), (uint8)(mat.colour.blue * factor), mat.colour.alpha);
			return mat;
		}

		static int32 GridIndex(int32 k, int32 row, int32 col)
		{
			return row * (k + 1) - (row * (row - 1)) / 2 + col;
		}

		void ConfigureSubdivision()
		{
			int32 nBaseTris = (int32)baseTriKind.size();
			int32 nBaseVerts = (int32)bindPositions.size();
			subdivK = ShirtWeave::ChooseSubdivisionFactor(nBaseVerts, baseEdgeCount, nBaseTris, meshDensityExp, actualMeshPoints);
			if (subdivK < 1) subdivK = 1;
			if (subdivK > MAX_SUBDIV_K) subdivK = MAX_SUBDIV_K;

			size_t gridVerts = (size_t)((subdivK + 1) * (subdivK + 2) / 2);
			gridPosScratch.resize(gridVerts);
			gridNormScratch.resize(gridVerts);
			gridUVScratch.resize(gridVerts);
			gridHeightScratch.resize(gridVerts);

			size_t totalDrawVerts = 6 * (size_t)nBaseTris * (size_t)subdivK * (size_t)subdivK;
			// Tucked: each drawn triangle, front and back, has a spare beside it, for the second triangle a clip against the cutoff can make
			clipSpares = hideBelowWaist;
			if (clipSpares) totalDrawVerts *= 2;
			drawPositions.resize(totalDrawVerts);
			drawNormals.resize(totalDrawVerts);
			drawBindHeights.resize(totalDrawVerts);
		}

		// Tucked: clips a drawn triangle, given in its front winding, against the cutoff plane, by the bind-pose heights of its corners, so the cut is a
		// fixed horizontal line on the shirt. The skinned positions and normals are interpolated at the bind-pose edge fractions. Writes 0, 1 or 2 triangles
		int32 ClipTuckTriangle(const Vec3* p, const Vec3* n, const float* h, Vec3* outP, Vec3* outN) const
		{
			int32 above = 0;
			for (int32 i = 0; i < 3; i++) if (h[i] >= tuckCutoff) above++;
			if (above == 3)
			{
				for (int32 i = 0; i < 3; i++) { outP[i] = p[i]; outN[i] = n[i]; }
				return 1;
			}
			if (above == 0) return 0;

			Vec3 polyP[4];
			Vec3 polyN[4];
			int32 nPoly = 0;
			for (int32 i = 0; i < 3; i++)
			{
				int32 j = (i + 1) % 3;
				bool inI = h[i] >= tuckCutoff;
				bool inJ = h[j] >= tuckCutoff;
				if (inI)
				{
					polyP[nPoly] = p[i];
					polyN[nPoly] = n[i];
					nPoly++;
				}
				if (inI != inJ)
				{
					float f = (tuckCutoff - h[i]) / (h[j] - h[i]);
					polyP[nPoly] = p[i] + (p[j] - p[i]) * f;
					polyN[nPoly] = NormalizeOr(n[i] + (n[j] - n[i]) * f, n[i]);
					nPoly++;
				}
			}
			if (nPoly < 3) return 0;
			outP[0] = polyP[0]; outP[1] = polyP[1]; outP[2] = polyP[2];
			outN[0] = polyN[0]; outN[1] = polyN[1]; outN[2] = polyN[2];
			if (nPoly == 3) return 1;
			outP[3] = polyP[0]; outP[4] = polyP[2]; outP[5] = polyP[3];
			outN[3] = polyN[0]; outN[4] = polyN[2]; outN[5] = polyN[3];
			return 2;
		}

		// Writes one drawn triangle, front and back, into its slot, and when tucked clips it first; a second triangle from the clip goes to the spare slot.
		// slot and spareSlot count vertices of the front faces; the back faces follow all the front faces, total of them
		void EmitDrawTriangle(size_t slot, size_t spareSlot, size_t total, const Vec3* p, const Vec3* n, const float* h)
		{
			Vec3 cp[6];
			Vec3 cn[6];
			int32 made = 1;
			if (clipSpares)
			{
				made = ClipTuckTriangle(p, n, h, cp, cn);
			}
			else
			{
				for (int32 i = 0; i < 3; i++) { cp[i] = p[i]; cn[i] = n[i]; }
			}
			for (int32 part = 0; part < 2; part++)
			{
				if (part == 1 && !clipSpares) break;
				size_t at = part == 0 ? slot : spareSlot;
				if (part < made)
				{
					const Vec3* q = cp + 3 * part;
					const Vec3* m = cn + 3 * part;
					drawPositions[at + 0] = q[0] + m[0] * FACE_OFFSET;
					drawPositions[at + 1] = q[1] + m[1] * FACE_OFFSET;
					drawPositions[at + 2] = q[2] + m[2] * FACE_OFFSET;
					drawNormals[at + 0] = m[0];
					drawNormals[at + 1] = m[1];
					drawNormals[at + 2] = m[2];
					drawPositions[total + at + 0] = q[0] - m[0] * FACE_OFFSET;
					drawPositions[total + at + 1] = q[2] - m[2] * FACE_OFFSET;
					drawPositions[total + at + 2] = q[1] - m[1] * FACE_OFFSET;
					drawNormals[total + at + 0] = -m[0];
					drawNormals[total + at + 1] = -m[2];
					drawNormals[total + at + 2] = -m[1];
				}
				else
				{
					for (int32 j = 0; j < 3; j++)
					{
						drawPositions[at + j] = Vec3{ 0, 0, 0 };
						drawNormals[at + j] = Vec3{ 0, 0, 1 };
						drawPositions[total + at + j] = Vec3{ 0, 0, 0 };
						drawNormals[total + at + j] = Vec3{ 0, 0, 1 };
					}
				}
			}
		}

		void WriteDrawArrays(const Vec3* particlePos, const Vec3* particleNorm)
		{
			size_t nBaseTris = baseTriKind.size();
			int32 k = subdivK;
			size_t subTrisPerBase = (size_t)(k * k);
			size_t total = 3 * nBaseTris * subTrisPerBase; // Vertices of the front faces; the back faces follow, then the spares when tucked
			size_t spareBase = 2 * total;
			float invK = 1.0f / (float)k;
			Vec3 up = NormalizeOr(bodyUp, Vec3{ 0, 0, 1 });

			for (size_t t = 0; t < nBaseTris; t++)
			{
				int32 i0 = baseCorners[3 * t + 0];
				int32 i1 = baseCorners[3 * t + 1];
				int32 i2 = baseCorners[3 * t + 2];

				Vec3 p0 = particlePos[i0];
				Vec3 p1 = particlePos[i1];
				Vec3 p2 = particlePos[i2];
				Vec3 n0 = particleNorm[i0];
				Vec3 n1 = particleNorm[i1];
				Vec3 n2 = particleNorm[i2];
				float h0 = 0.0f, h1 = 0.0f, h2 = 0.0f;
				if (clipSpares && (size_t)i0 < bindPositions.size() && (size_t)i1 < bindPositions.size() && (size_t)i2 < bindPositions.size())
				{
					h0 = Dot(bindPositions[(size_t)i0], up);
					h1 = Dot(bindPositions[(size_t)i1], up);
					h2 = Dot(bindPositions[(size_t)i2], up);
				}

				if (k == 1)
				{
					const Vec3 p[3] = { p0, p1, p2 };
					const Vec3 n[3] = { n0, n1, n2 };
					const float h[3] = { h0, h1, h2 };
					size_t slot = 3 * t;
					EmitDrawTriangle(slot, spareBase + slot, total, p, n, h);
					if (clipSpares)
					{
						drawBindHeights[slot + 0] = h0; drawBindHeights[slot + 1] = h1; drawBindHeights[slot + 2] = h2;
					}
					continue;
				}

				Vec3 faceFallback = NormalizeOr(n0 + n1 + n2, Vec3{ 0, 0, 1 });
				for (int32 r = 0; r <= k; r++)
				{
					float v = (float)r * invK;
					int32 rowBase = GridIndex(k, r, 0);
					int32 maxC = k - r;
					for (int32 c = 0; c <= maxC; c++)
					{
						float w = (float)c * invK;
						float u = 1.0f - v - w;
						Vec3 pos = ShirtWeave::EvalPhongPosition(p0, p1, p2, n0, n1, n2, u, v, w);
						Vec3 nrm = NormalizeOr(n0 * u + n1 * v + n2 * w, faceFallback);
						gridPosScratch[(size_t)(rowBase + c)] = pos;
						gridNormScratch[(size_t)(rowBase + c)] = nrm;
						gridHeightScratch[(size_t)(rowBase + c)] = h0 * u + h1 * v + h2 * w;
					}
				}

				size_t subIndex = 0;
				auto emitSubTri = [&](int32 gA, int32 gB, int32 gC)
				{
					const Vec3 p[3] = { gridPosScratch[(size_t)gA], gridPosScratch[(size_t)gB], gridPosScratch[(size_t)gC] };
					const Vec3 n[3] = { gridNormScratch[(size_t)gA], gridNormScratch[(size_t)gB], gridNormScratch[(size_t)gC] };
					const float h[3] = { gridHeightScratch[(size_t)gA], gridHeightScratch[(size_t)gB], gridHeightScratch[(size_t)gC] };
					size_t slot = 3 * (t * subTrisPerBase + subIndex);
					EmitDrawTriangle(slot, spareBase + slot, total, p, n, h);
					if (clipSpares)
					{
						for (int32 j = 0; j < 3; j++) drawBindHeights[slot + j] = h[j];
					}
					subIndex++;
				};

				for (int32 r = 0; r < k; r++)
				{
					int32 row0 = GridIndex(k, r, 0);
					int32 row1 = GridIndex(k, r + 1, 0);
					int32 cells = k - r;
					for (int32 c = 0; c < cells; c++)
					{
						emitSubTri(row0 + c, row1 + c, row0 + c + 1);
						if (c + 1 < cells)
						{
							emitSubTri(row0 + c + 1, row1 + c, row1 + c + 1);
						}
					}
				}
			}
		}

		void ApplyActiveWeaveShader(Platform& platform)
		{
			if (bodiceMaterial.txColourId != Graphics::TextureSliceId(-1)) return;
			bool hasWeave = false;
			EShirtWeave active = ResolveAvailableWeave(platform, weave, hasWeave);
			if (hasWeave)
			{
				platform.graphics.meshes.SetSpecialAmbientShader(to_fstring(shirtMeshName.c_str()), "!shaders/compiled/object.vs"_fstring, to_fstring(ShirtWeave::PixelShaderPath(active)), false);
			}
		}

		bool RebuildMesh(Platform& platform)
		{
			if (baseCorners.empty() || baseTriKind.empty() || drawPositions.empty() || shirtMeshName.length() == 0) return false;
			auto bodyMat = useCustomBodyColour ? MakeTintedMaterial(bodiceMaterial, customBodyColour) : MakeSleeveMaterial(bodiceMaterial, bodyColour);
			auto sleeveMat = useCustomSleeveColour ? MakeTintedMaterial(bodyMat, customSleeveColour) : MakeSleeveMaterial(bodyMat, sleeveColour);
			auto cuffMat = useCustomCuffColour ? MakeTintedMaterial(bodyMat, customCuffColour) : cuffColour == EShirtSleeveColour::MatchBodice ? sleeveMat : MakeSleeveMaterial(bodyMat, cuffColour);
			auto lipMat = DarkenMaterial(cuffMat, 0.45f);
			auto collarMat = bodyMat;
			auto collarCreaseMat = DarkenMaterial(bodyMat, 0.65f);

			size_t nBaseTris = baseTriKind.size();
			int32 k = subdivK;
			size_t subTrisPerBase = (size_t)(k * k);
			size_t half = 3 * nBaseTris * subTrisPerBase;
			size_t total = half;
			float invK = 1.0f / (float)k;

			auto matForKind = [&](uint8 kind) -> const Graphics::MaterialVertexData&
			{
				switch (kind)
				{
				case 1: return sleeveMat;
				case 2: return cuffMat;
				case 3: return lipMat;
				case 4: return collarMat;
				case 5: return collarCreaseMat;
				default: return bodyMat;
				}
			};

			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(shirtMeshName.c_str()));
			builtClipSpares = clipSpares;
			std::vector<Vec2> cornerUVs;   // UVs of the front and back draw vertices, in draw order, to give the spares theirs
			std::vector<uint8> cornerKinds;

			for (int32 pass = 0; pass < 2; pass++)
			{
				size_t cursor = pass == 0 ? 0 : half;
				for (size_t t = 0; t < nBaseTris; t++)
				{
					const auto& mat = matForKind(baseTriKind[t]);
					Vec2 uv0 = baseUVs[3 * t + 0];
					Vec2 uv1 = baseUVs[3 * t + 1];
					Vec2 uv2 = baseUVs[3 * t + 2];

					if (k == 1)
					{
						Graphics::ObjectVertex v[3];
						const Vec2 triUV[3] = { uv0, pass == 0 ? uv1 : uv2, pass == 0 ? uv2 : uv1 };
						for (int32 j = 0; j < 3; j++)
						{
							v[j].position = drawPositions[cursor + j];
							v[j].normal = drawNormals[cursor + j];
							v[j].uv = triUV[j];
							v[j].material = mat;
						}
						mb.AddTriangle(v[0], v[1], v[2]);
						if (clipSpares)
						{
							for (int32 j = 0; j < 3; j++) { cornerUVs.push_back(v[j].uv); cornerKinds.push_back(baseTriKind[t]); }
						}
						cursor += 3;
						continue;
					}

					for (int32 r = 0; r <= k; r++)
					{
						float vf = (float)r * invK;
						int32 rowBase = GridIndex(k, r, 0);
						int32 maxC = k - r;
						for (int32 c = 0; c <= maxC; c++)
						{
							float wf = (float)c * invK;
							float uf = 1.0f - vf - wf;
							gridUVScratch[(size_t)(rowBase + c)] = uv0 * uf + uv1 * vf + uv2 * wf;
						}
					}

					auto emitUVTri = [&](int32 gA, int32 gB, int32 gC)
					{
						Graphics::ObjectVertex v[3];
						const Vec2 triUV[3] = {
							gridUVScratch[(size_t)gA],
							gridUVScratch[(size_t)(pass == 0 ? gB : gC)],
							gridUVScratch[(size_t)(pass == 0 ? gC : gB)]
						};
						for (int32 j = 0; j < 3; j++)
						{
							v[j].position = drawPositions[cursor + j];
							v[j].normal = drawNormals[cursor + j];
							v[j].uv = triUV[j];
							v[j].material = mat;
						}
						mb.AddTriangle(v[0], v[1], v[2]);
						if (clipSpares)
						{
							for (int32 j = 0; j < 3; j++) { cornerUVs.push_back(v[j].uv); cornerKinds.push_back(baseTriKind[t]); }
						}
						cursor += 3;
					};

					for (int32 r = 0; r < k; r++)
					{
						int32 row0 = GridIndex(k, r, 0);
						int32 row1 = GridIndex(k, r + 1, 0);
						int32 cells = k - r;
						for (int32 c = 0; c < cells; c++)
						{
							emitUVTri(row0 + c, row1 + c, row0 + c + 1);
							if (c + 1 < cells)
							{
								emitUVTri(row0 + c + 1, row1 + c, row1 + c + 1);
							}
						}
					}
				}
			}

			// Tucked: the spare triangles, front then back, each taking the UVs of the triangle it belongs to, clipped as that triangle is, by bind-pose height
			if (clipSpares && cornerUVs.size() == 2 * total)
			{
				for (int32 pass = 0; pass < 2; pass++)
				{
					for (size_t tri = 0; tri < total / 3; tri++)
					{
						size_t src = (pass == 0 ? 0 : total) + 3 * tri;
						size_t at = 2 * total + (pass == 0 ? 0 : total) + 3 * tri;
						const Vec2 uv[3] = { cornerUVs[src], cornerUVs[src + 1], cornerUVs[src + 2] };
						// The front winding decides the clip; the back face lists its corners in the opposite order
						float h[3] = { 0, 0, 0 };
						Vec2 uvFront[3];
						for (int32 j = 0; j < 3; j++)
						{
							int32 f = pass == 0 ? j : (j == 0 ? 0 : 3 - j);
							h[j] = drawBindHeights[3 * tri + f];
							uvFront[j] = cornerUVs[3 * tri + f];
						}
						Vec2 poly[4];
						int32 nPoly = 0;
						int32 above = 0;
						for (int32 j = 0; j < 3; j++) if (h[j] >= tuckCutoff) above++;
						if (above == 1 || above == 2)
						{
							for (int32 i = 0; i < 3; i++)
							{
								int32 j = (i + 1) % 3;
								bool inI = h[i] >= tuckCutoff;
								bool inJ = h[j] >= tuckCutoff;
								if (inI) poly[nPoly++] = uvFront[i];
								if (inI != inJ)
								{
									float f = (tuckCutoff - h[i]) / (h[j] - h[i]);
									poly[nPoly++] = uvFront[i] + (uvFront[j] - uvFront[i]) * f;
								}
							}
						}
						Graphics::ObjectVertex v[3];
						bool second = nPoly == 4;
						const Vec2 secondFront[3] = { poly[0], poly[2], poly[3] };
						for (int32 j = 0; j < 3; j++)
						{
							int32 f = pass == 0 ? j : (j == 0 ? 0 : 3 - j);
							v[j].position = drawPositions[at + j];
							v[j].normal = drawNormals[at + j];
							v[j].uv = second ? secondFront[f] : uv[j];
							v[j].material = matForKind(cornerKinds[src]);
						}
						mb.AddTriangle(v[0], v[1], v[2]);
					}
				}
			}

			mb.End(true, false);
			// The shirt casts shadows, as the body did under it: the body triangles it covers are collapsed, so without this their shadow is lost
			mb.SetShadowCasting(to_fstring(shirtMeshName.c_str()), true);
			ApplyActiveWeaveShader(platform);

			AABB bounds;
			hasMesh = mb.TryGetByName(shirtMeshName.c_str(), meshId, bounds);
			return hasMesh;
		}


		// ---- Skin link debug draw: a thin rod from each cloth particle to the body point it took its skin weights from, in the doll's model space ----

		std::vector<Tailor::SkinTransferDebugLink> debugLinks;
		std::vector<Vec3> bodyBindPositions;
		std::vector<Tailor::GarmentSkinWeights> bodyBindWeights;
		std::vector<Maths::Triangulation::IndexTriangle> bodyTriangles;
		std::vector<Vec3> skinnedBodyPositions;
		ESkinLinkDebug linkDebugMode = ESkinLinkDebug::Off;
		Components::ROID debugEntityId;
		bool isDiagOverlay = false;
		Components::ROID diagOverlayEntityId;
		std::vector<Maths::Physics::ParticleTriangle> clothTriangles;
		std::vector<uint8> pinnedFlags;
		std::vector<int32> trianglePanels;
		std::vector<Tailor::ShirtSeamEdge> seamEdges;
		std::vector<Tailor::TailorCapsule> tailorCapsules;
		Vec3 bodyForward{ 1, 0, 0 };
		Vec3 bodyUp{ 0, 0, 1 };

		// Layering with the trousers
		std::vector<Vec3> trouserBind;
		float trouserWaistHeight = 0;
		bool layerTucked = false;
		bool hideBelowWaist = false;
		std::vector<Vec3> layeredBind;
		ShirtGuiSettings lastShirtSettings;
		HString shirtMeshName;

		// Skins the body vertices the links use from the doll's live pose, into skinnedBodyPositions
		void SkinBodyVertices(Dolls::Skinning::ISkeletonPose& pose)
		{
			size_t n = bodyBindPositions.size();
			// Skin each body vertex from its own bones, through GetSkinMatrix, which is what the palette holds for a bone
			skinnedBodyPositions.resize(n);
			for (size_t i = 0; i < n; i++)
			{
				const auto& bw = bodyBindWeights[i];
				Vec3 p{ 0, 0, 0 };
				float sum = 0;
				for (int32 k = 0; k < 4; k++)
				{
					float w = bw.weight[k];
					if (w <= 0.0f || bw.bone[k] < 0 || bw.bone[k] >= pose.BoneCount()) continue;
					p = p + TransformPosition(pose.GetSkinMatrix(bw.bone[k]), bodyBindPositions[i]) * w;
					sum += w;
				}
				skinnedBodyPositions[i] = sum > 0.0f ? p * (1.0f / sum) : bodyBindPositions[i];
			}
		}

		void DestroyLinkDebug(Platform& platform)
		{
			if (debugEntityId && platform.world.ECS.IsActive(debugEntityId))
			{
				platform.world.ECS.Deprecate(debugEntityId);
			}
			debugEntityId = Components::ROID();
		}

		void BuildLinkDebugMesh(Platform& platform)
		{
			HString name;
			Strings::Format(name, "%s.skinlinks", shirtMeshName.c_str());
			SkinLinks::BuildMesh(platform, name.c_str(), linkDebugMode, debugLinks.data(), (int32)debugLinks.size(), skinnedPositions.data(), (int32)skinnedPositions.size(), skinnedBodyPositions.data(), (int32)skinnedBodyPositions.size(), bodyTriangles.data(), (int32)bodyTriangles.size(), debugEntityId);
		}

		void BuildDiagOverlayMesh(Platform& platform)
		{
			HString name;
			Strings::Format(name, "%s.diag", shirtMeshName.c_str());
			ShirtDiag::BuildOverlayMesh(
				platform, name.c_str(),
				skinnedPositions.data(), (int32)skinnedPositions.size(),
				clothTriangles.data(), (int32)clothTriangles.size(),
				pinnedFlags.data(), trianglePanels.data(),
				seamEdges.data(), (int32)seamEdges.size(),
				skinnedBodyPositions.data(), (int32)skinnedBodyPositions.size(),
				bodyTriangles.data(), (int32)bodyTriangles.size(),
				diagOverlayEntityId);
		}

	public:

		// Works out the shirt as layered with the trousers, in the bind pose. Both are skinned from the body, so the layering holds as she moves
		void ApplyTrouserLayer()
		{
			layeredBind.clear();
			hideBelowWaist = false;
			if (trouserBind.empty() || bindPositions.empty()) return;
			LayerShirtOverTrousers(bindPositions.data(), (int32)bindPositions.size(), trouserBind.data(), (int32)trouserBind.size(), trouserWaistHeight, bodyUp, layerTucked, layeredBind);
			hideBelowWaist = layerTucked && !layeredBind.empty();
			tuckCutoff = trouserWaistHeight - 0.015f;
		}

		void SetTrouserLayer(const Vec3* trouserBindPositions, int32 trouserCount, float waistHeight, cr_vec3 up, bool tucked) override
		{
			trouserBind.clear();
			if (trouserBindPositions && trouserCount > 0) trouserBind.assign(trouserBindPositions, trouserBindPositions + trouserCount);
			trouserWaistHeight = waistHeight;
			layerTucked = tucked;
			if (LengthSq(up) > 0.5f) bodyUp = up;
			ApplyTrouserLayer();
		}

		void Free() override
		{
			delete this;
		}

		bool IsCreated() const override { return hasMesh && (bool)entityId; }
		const uint8* CoveredBodyTriangles(OUT int32& count) const override { count = (int32)coveredBodyTriangles.size(); return coveredBodyTriangles.empty() ? nullptr : coveredBodyTriangles.data(); }

		// Marks the LOD 0 body triangles the settled shirt covers, so the stage can hide them while the shirt is shown opaque
		void ComputeBodyCoverage(const Dolls::Geometry::ISubModel& subModel, const Tailor::IDollTailoring& bindBody, const Tailor::TailorMeasurements& measurements)
		{
			coveredBodyTriangles.clear();
			if (subModel.GetLODCount() <= 0 || bindPositions.empty() || clothTriangles.empty()) return;
			auto& lod = subModel.Lod(0);
			auto vertices = lod.GetVertexArray();
			std::vector<Vec3> bodyVerts;
			bodyVerts.reserve(vertices.nElements);
			for (size_t i = 0; i < vertices.nElements; i++) bodyVerts.push_back(vertices.data[i].position);
			std::vector<Maths::Triangulation::IndexTriangle> bodyTris;
			for (int32 s = 0; s < lod.GetSectionCount(); s++)
			{
				auto sectionTris = lod.GetSection(s).GetTriangleArray();
				for (size_t t = 0; t < sectionTris.nElements; t++)
				{
					const auto& tri = sectionTris.data[t];
					Maths::Triangulation::IndexTriangle it;
					it.a = tri.A;
					it.b = tri.B;
					it.c = tri.C;
					bodyTris.push_back(it);
				}
			}
			if (bodyTris.empty()) return;
			std::vector<uint32> regions(bodyTris.size(), Tailor::BodyRegionMask::Any);
			Tailor::ClassifyBodyTrianglesByRegion(bindBody, measurements, bodyVerts.data(), (int32)bodyVerts.size(), bodyTris.data(), (int32)bodyTris.size(), regions.data());
			coveredBodyTriangles.assign(bodyTris.size(), 0);
			Tailor::ComputeCoveredBodyTriangles(bindPositions.data(), (int32)bindPositions.size(), clothTriangles.data(), (int32)clothTriangles.size(),
				bodyVerts.data(), (int32)bodyVerts.size(), bodyTris.data(), (int32)bodyTris.size(), regions.data(), 0.020f, coveredBodyTriangles.data());
		}

		Components::ROID EntityId() const override { return entityId; }

		void Destroy(Platform& platform) override
		{
			if (entityId && platform.world.ECS.IsActive(entityId))
			{
				platform.world.ECS.Deprecate(entityId);
			}
			entityId = Components::ROID();
			meshId = ID_SYS_MESH();
			hasMesh = false;
			bindPositions.clear();
			bindNormals.clear();
			skinWeights.clear();
			paletteBones.clear();
			skinPalette.clear();
			skinnedPositions.clear();
			skinnedNormals.clear();
			baseCorners.clear();
			baseUVs.clear();
			baseTriKind.clear();
			baseEdgeCount = 0;
			subdivK = 1;
			actualMeshPoints = 0;
			drawPositions.clear();
			drawNormals.clear();
			debugLinks.clear();
			bodyBindPositions.clear();
			bodyBindWeights.clear();
			bodyTriangles.clear();
			skinnedBodyPositions.clear();
			DestroyLinkDebug(platform);
			ShirtDiag::DestroyOverlayMesh(platform, diagOverlayEntityId);
			clothTriangles.clear();
			coveredBodyTriangles.clear();
			pinnedFlags.clear();
			trianglePanels.clear();
			seamEdges.clear();
			tailorCapsules.clear();
			shirtMeshName = HString();
		}

		bool Create(Platform& platform, cstr meshName, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount, const ShirtGuiSettings& shirtSettings) override
		{
			Destroy(platform);
			if (!bodyId) return false;
			shirtMeshName = HString(meshName);
			lastShirtSettings = shirtSettings;
			bodyColour = shirtSettings.bodyColour;
			sleeveColour = shirtSettings.sleeveColour;
			TakeCustomColours(shirtSettings);
			weave = shirtSettings.weave;
			meshDensityExp = clamp(shirtSettings.meshDensityExp, 0, 6);

			auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!subModel || !pose) return false;

			try
			{
				auto bones = subModel->GetBoneArray();
				BindDollTailoring bindBody;
				auto& rig = doll.weaponRig;
				for (int32 i = 0; i < rig.capsuleCount && i < MAX_BODY_CAPSULES; i++)
				{
					auto& c = rig.capsules[i];
					int32 from = FindBoneByName(bones, c.from.c_str());
					int32 to = FindBoneByName(bones, c.to.c_str());
					if (from < 0 || to < 0) continue;

					Tailor::TailorCapsule cap;
					cap.a = pose->GetBindWorld(from).GetPosition() + c.fromOffset;
					cap.b = pose->GetBindWorld(to).GetPosition() + c.toOffset;
					cap.radius = c.radius;
					cap.part = ToTailorPart(c.part);
					bindBody.capsules.push_back(cap);
				}

				bindBody.forward = NormalizeOr(doll.modelForward, Vec3{ 1, 0, 0 });
				bindBody.up = Vec3{ 0, 0, 1 };

				AutoFree<Tailor::ITailorSupervisor> tailor(Tailor::CreateTailor());
				Tailor::TailorMeasurements measurements;
				if (!tailor->TryMeasure(bindBody, measurements) || !measurements.hasArms)
				{
					return false;
				}

				// Build collider mesh + per-vertex body skin weights in bind model space
				std::vector<Vec3> colliderVerts;
				std::vector<Tailor::GarmentSkinWeights> colliderWeights;
				std::vector<Maths::Triangulation::IndexTriangle> colliderTris;
				AppendSkinnedCollider(*subModel, nullptr, 0, colliderVerts, colliderWeights, colliderTris);
				int32 bodyTriangleCount = (int32)colliderTris.size();

				for (int32 i = 0; i < followerCount; i++)
				{
					if (i < doll.followerCount && Strings::EqI(doll.followers[i].c_str(), "Hair")) continue;
					auto followerSkel = Components::API::ForISkeletonComponent::Get(followerIds[i]);
					auto* followerModel = followerSkel ? followerSkel->DollSubModel() : nullptr;
					if (!followerModel) continue;

					auto followerBones = followerModel->GetBoneArray();
					std::vector<int32> boneMap(followerBones.nElements, -1);
					if (!boneMap.empty())
					{
						Dolls::IK::MapBonesByName(bones, followerBones, boneMap.data(), (int32)boneMap.size());
					}
					AppendSkinnedCollider(*followerModel, boneMap.data(), (int32)boneMap.size(), colliderVerts, colliderWeights, colliderTris);
				}

				// Surfaces of a follower inside her body, such as the inside of her neck, would hide particles inside her from the collider: drop them
				if (bodyTriangleCount > 0 && (int32)colliderTris.size() > bodyTriangleCount)
				{
					int32 kept = Tailor::RemoveFollowerTrianglesInsideBody(colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), bodyTriangleCount);
					colliderTris.resize((size_t)kept);
				}

				if (colliderTris.empty()) return false;

				// Draft and settle the shirt in bind model space
				auto& tess = platform.tesselators.cloth;
				Tailor::ShirtStyle style;
				style.narrowness = shirtSettings.narrowness;
				style.lengthBelowWaist = shirtSettings.lengthBelowWaist;
				style.sleeveLength = shirtSettings.sleeveLength;
				style.upperArmTaper = shirtSettings.upperArmTaper;
				style.wristTaper = shirtSettings.wristTaper;
				style.cuffHeight = shirtSettings.cuffHeight;
				style.collarStyle = (int32)shirtSettings.collar;
				cuffHeight = shirtSettings.cuffHeight;
				cuffColour = shirtSettings.cuffColour;
				tailor->DraftShirt(measurements, style, tess);

				int32 tessTriCount = tess.TriangleCount();
				std::vector<Vec2> cornerUVs(3 * (size_t)tessTriCount);
				auto* vt = tess.VertexTriangles();
				auto* tessVerts = tess.Vertices();
				for (int32 t = 0; t < tessTriCount; t++)
				{
					const int32 c[3] = { vt[t].a, vt[t].b, vt[t].c };
					for (int32 k = 0; k < 3; k++)
					{
						cornerUVs[3 * (size_t)t + k] = tessVerts[c[k]].pattern * (1.0f / SHIRT_UV_METRES);
					}
				}

				AutoFree<Tailor::IClothPhysicsSupervisor> physics(Tailor::CreateClothPhysics());
				physics->LoadFromTesselator(tess);

				Tailor::ClothPhysicsSettings physSettings;
				physSettings.particleRadius = SHIRT_PARTICLE_RADIUS;
				physSettings.bendStiffness = 0.35f;
				physSettings.damping = 0.45f;
				physSettings.hasFloor = true;
				physSettings.floorHeight = 0.0f;
				physics->SetSettings(physSettings);

				Maths::Physics::GustingWind noWind;
				noWind.speed = 0.0f;
				physics->SetWind(noWind, false);

				Maths::Physics::ParticleCapsule colliders[MAX_GARMENT_COLLIDERS];
				int32 colliderCount = tailor->GetGarmentColliders(bindBody, measurements, colliders, MAX_GARMENT_COLLIDERS);
				for (int32 i = 0; i < colliderCount; i++) colliders[i].radius *= MESH_CAPSULE_BACKSTOP;
				physics->SetColliders(colliders, colliderCount);
				physics->SetColliderMesh(colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), SHIRT_MESH_CLEARANCE);

				for (int32 frame = 0; frame < SETTLE_FRAMES; frame++)
				{
					physics->Advance(physSettings.stepSeconds);
				}
				physics->UpdateNormals();

				int32 nParticles = physics->ParticleCount();
				int32 nTris = physics->TriangleCount();
				auto* particles = physics->Particles();
				auto* norms = physics->Normals();
				auto* physTris = physics->Triangles();

				bindPositions.resize((size_t)nParticles);
				bindNormals.resize((size_t)nParticles);
				for (int32 i = 0; i < nParticles; i++)
				{
					bindPositions[(size_t)i] = particles[i].position;
					bindNormals[(size_t)i] = norms[i];
				}


				// Transfer skinning weights from body + skin followers onto settled shirt particles
				std::vector<Tailor::GarmentSkinWeights> rawWeights((size_t)nParticles);
				debugLinks.assign((size_t)nParticles, Tailor::SkinTransferDebugLink());
				Tailor::SkinWeightTransferSettings transferSettings;
				transferSettings.smoothingPasses = 2;
				transferSettings.smoothingFactor = 0.5f;
				// Region masks: bodice particles take weights from the torso and pelvis only, sleeve particles from their own arm only, and particles of the armhole seams,
				// welded from a bodice and a sleeve, from either. The smoothing passes then blend the weights across the seams
				std::vector<uint32> bodyRegions(colliderTris.size(), Tailor::BodyRegionMask::Any);
				Tailor::ClassifyBodyTrianglesByRegion(bindBody, measurements, colliderVerts.data(), (int32)colliderVerts.size(), colliderTris.data(), (int32)colliderTris.size(), bodyRegions.data());

				const uint32 bodiceRegions = Tailor::BodyRegionMask::Torso | Tailor::BodyRegionMask::Pelvis;
				const uint32 collarRegions = Tailor::BodyRegionMask::Torso | Tailor::BodyRegionMask::Head;
				const uint32 leftArm = Tailor::BodyRegionMask::LeftArm;
				const uint32 rightArm = Tailor::BodyRegionMask::RightArm;
				int32 panelCount = tess.PanelCount();
				std::vector<uint32> panelRegions((size_t)max(panelCount, 1), bodiceRegions);
				for (int32 p = 0; p < panelCount; p++)
				{
					cstr pName = tess.PanelName(Graphics::ID_CLOTH_PANEL(p));
					if (Strings::EqI(pName, "Left Sleeve") || Strings::EndsWithI(pName, "Left Cuff") || Strings::EndsWithI(pName, "Left Lip Cuff")) panelRegions[(size_t)p] = leftArm;
					else if (Strings::EqI(pName, "Right Sleeve") || Strings::EndsWithI(pName, "Right Cuff") || Strings::EndsWithI(pName, "Right Lip Cuff")) panelRegions[(size_t)p] = rightArm;
					else if (Strings::EqI(pName, "Collar")) panelRegions[(size_t)p] = collarRegions;
					else panelRegions[(size_t)p] = bodiceRegions;
				}
				std::vector<uint32> particleRegions((size_t)tess.ParticleCount(), Tailor::BodyRegionMask::Any);
				Tailor::ClassifyClothParticlesByPanelRegions(tess, panelRegions.data(), panelCount, particleRegions.data());
				bool haveParticleRegions = (int32)particleRegions.size() == nParticles;

				Tailor::TransferSkinWeights(
					bindPositions.data(),
					nParticles,
					physTris,
					nTris,
					colliderVerts.data(),
					colliderWeights.data(),
					(int32)colliderVerts.size(),
					colliderTris.data(),
					(int32)colliderTris.size(),
					transferSettings,
					rawWeights.data(),
					haveParticleRegions ? particleRegions.data() : nullptr,
					bodyRegions.data(),
					debugLinks.data());

				bodyBindPositions = colliderVerts;
				bodyBindWeights = colliderWeights;
				bodyTriangles = colliderTris;
				skinnedBodyPositions = colliderVerts;

				// Store diagnostic metadata (seam edges, pin flags, panel per physics triangle, capsules)
				bindBody.GetBodyFrame(bodyForward, bodyUp);
				tailorCapsules.resize((size_t)bindBody.BodyCapsuleCount());
				for (int32 ci = 0; ci < bindBody.BodyCapsuleCount(); ci++) tailorCapsules[(size_t)ci] = bindBody.GetBodyCapsule(ci);
				clothTriangles.assign(physTris, physTris + nTris);
				pinnedFlags.assign((size_t)nParticles, 0);
				for (int32 pi = 0; pi < nParticles; pi++) pinnedFlags[(size_t)pi] = particles[pi].inverseMass <= 0.0f ? 1 : 0;
				int32 seamCount = Tailor::ExtractShirtSeamEdges(tess, nullptr, 0);
				seamEdges.resize((size_t)max(seamCount, 0));
				if (seamCount > 0) Tailor::ExtractShirtSeamEdges(tess, seamEdges.data(), seamCount);
				std::vector<int32> tessTriPanels((size_t)max(tess.TriangleCount(), 0), 0);
				Tailor::ExtractShirtTrianglePanels(tess, tessTriPanels.data(), (int32)tessTriPanels.size());
				trianglePanels.clear();
				trianglePanels.reserve((size_t)nTris);
				auto* tessPt = tess.ParticleTriangles();
				for (int32 ti = 0; ti < tess.TriangleCount(); ti++)
				{
					if (tessPt[ti].a == tessPt[ti].b || tessPt[ti].b == tessPt[ti].c || tessPt[ti].c == tessPt[ti].a) continue;
					trianglePanels.push_back(tessTriPanels[(size_t)ti]);
				}
				// A collar or lapel is worn over the bodice: lift any of its particles that settled into or behind the front bodice to 4 mm in front of it
				if ((int32)trianglePanels.size() == nTris)
				{
					int32 frontPanel = -1;
					int32 collarPanel = -1;
					for (int32 p = 0; p < tess.PanelCount(); p++)
					{
						cstr pName = tess.PanelName(Graphics::ID_CLOTH_PANEL(p));
						if (Strings::EqI(pName, "Front Bodice")) frontPanel = p;
						else if (Strings::EqI(pName, "Collar")) collarPanel = p;
					}
					if (frontPanel >= 0 && collarPanel >= 0)
					{
						Tailor::LiftCollarInFrontOfBodice(bindPositions.data(), nParticles, physTris, nTris, trianglePanels.data(), frontPanel, collarPanel, bindBody.forward, 0.004f, 0.030f);
					}
				}

				// Compact used bone indices into a small palette for fast per-frame LBS
				std::unordered_map<int32, int32> boneToPalette;
				paletteBones.clear();
				int32 bodyBoneCount = pose->BoneCount();
				skinWeights.resize((size_t)nParticles);
				for (int32 i = 0; i < nParticles; i++)
				{
					Tailor::GarmentSkinWeights mapped = rawWeights[(size_t)i];
					for (int32 k = 0; k < 4; k++)
					{
						int32 b = mapped.bone[k];
						if (b < 0 || b >= bodyBoneCount) b = 0;
						auto it = boneToPalette.find(b);
						if (it == boneToPalette.end())
						{
							int32 slot = (int32)paletteBones.size();
							boneToPalette.emplace(b, slot);
							paletteBones.push_back(b);
							mapped.bone[k] = slot;
						}
						else
						{
							mapped.bone[k] = it->second;
						}
					}
					skinWeights[(size_t)i] = mapped;
				}
				skinPalette.resize(paletteBones.size(), Matrix4x4::Identity());
				skinnedPositions.resize((size_t)nParticles);
				skinnedNormals.resize((size_t)nParticles);

				// Build front + back face corner tables matching kept triangles
				std::vector<int32> kept;
				auto* pt = tess.ParticleTriangles();
				for (int32 t = 0; t < tessTriCount; t++)
				{
					if (pt[t].a == pt[t].b || pt[t].b == pt[t].c || pt[t].c == pt[t].a) continue;
					kept.push_back(t);
				}

				// Count unique undirected edges of the base cloth mesh for exact k x k vertex-count targeting
				std::vector<uint64> uniqueEdges;
				uniqueEdges.reserve(3 * (size_t)nTris);
				baseCorners.resize(3 * (size_t)nTris);
				baseUVs.resize(3 * (size_t)nTris);
				baseTriKind.assign((size_t)nTris, 0);
				for (int32 t = 0; t < nTris; t++)
				{
					auto& tri = physTris[t];
					int32 srcTri = kept[(size_t)t];
					Graphics::ID_CLOTH_PANEL panelId = tessVerts[vt[srcTri].a].panel;
					cstr pName = tess.PanelName(panelId);

					uint8 kind = 0;
					if (Strings::EqI(pName, "Left Sleeve") || Strings::EqI(pName, "Right Sleeve"))
					{
						kind = 1;
					}
					else if (Strings::EndsWithI(pName, "Cuff"))
					{
						float minY = 0.0f;
						for (int32 k = 0; k < 3; k++) minY = min(minY, cornerUVs[3 * (size_t)srcTri + k].y * SHIRT_UV_METRES);
						kind = minY < -cuffHeight - 0.0005f ? 3 : 2;
					}
					else if (Strings::EqI(pName, "Collar"))
					{
						float maxY = 0.0f;
						for (int32 k = 0; k < 3; k++) maxY = max(maxY, cornerUVs[3 * (size_t)srcTri + k].y * SHIRT_UV_METRES);
						kind = maxY < 0.019f ? 5 : 4;
					}
					baseTriKind[(size_t)t] = kind;

					const int32 front[3] = { tri.a, tri.c, tri.b };
					const int32 frontCorner[3] = { 0, 2, 1 };
					for (int32 k = 0; k < 3; k++)
					{
						baseCorners[3 * (size_t)t + k] = front[k];
						baseUVs[3 * (size_t)t + k] = cornerUVs[3 * (size_t)srcTri + frontCorner[k]];
						int32 ea = front[k];
						int32 eb = front[(k + 1) % 3];
						if (ea > eb) std::swap(ea, eb);
						uniqueEdges.push_back(((uint64)(uint32)ea << 32) | (uint64)(uint32)eb);
					}
				}
				std::sort(uniqueEdges.begin(), uniqueEdges.end());
				uniqueEdges.erase(std::unique(uniqueEdges.begin(), uniqueEdges.end()), uniqueEdges.end());
				baseEdgeCount = (int32)uniqueEdges.size();

				ConfigureSubdivision();
				WriteDrawArrays(bindPositions.data(), bindNormals.data());

				bodiceMaterial = LoadShirtMaterial(platform, weave);
				bodiceMaterial.gloss = clamp(shirtSettings.gloss, 0.0f, 1.0f);
				if (!RebuildMesh(platform)) return false;

				entityId = platform.world.ECS.NewROID();
				auto shirtBody = Components::API::ForIBodyComponent::Add(entityId);
				if (auto dollBody = Components::API::ForIBodyComponent::Get(bodyId))
				{
					shirtBody->SetModelMatrix(dollBody->Model());
					shirtBody->SetScale(dollBody->Scale());
				}
				else
				{
					shirtBody->SetModelMatrix(Matrix4x4::Identity());
					shirtBody->SetScale(Vec3{ 1, 1, 1 });
				}
				shirtBody->SetMeshByName(to_fstring(meshName));

				ComputeBodyCoverage(*subModel, bindBody, measurements);
				ApplyTrouserLayer();

				Update(platform, bodyId);
				return true;
			}
			catch (IException&)
			{
				Destroy(platform);
				return false;
			}
		}

		void Update(Platform& platform, Components::ROID bodyId) override
		{
			if (!IsCreated() || !bodyId) return;

			// Tucking or untucking changes whether the draw arrays carry the spare triangles, so the mesh is made again when that changes
			if (builtClipSpares != hideBelowWaist)
			{
				ConfigureSubdivision();
				WriteDrawArrays(bindPositions.data(), bindNormals.data());
				if (RebuildMesh(platform))
				{
					if (auto rebuiltBody = Components::API::ForIBodyComponent::Get(entityId)) rebuiltBody->SetMeshByName(to_fstring(shirtMeshName.c_str()));
				}
			}

			auto dollBody = Components::API::ForIBodyComponent::Get(bodyId);
			auto shirtBody = Components::API::ForIBodyComponent::Get(entityId);
			if (dollBody && shirtBody)
			{
				shirtBody->SetModelMatrix(dollBody->Model());
				shirtBody->SetScale(dollBody->Scale());
			}

			auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!pose || paletteBones.empty()) return;

			pose->ComputePalette(ArrayInternal<int32>{ paletteBones.data(), paletteBones.size() }, skinPalette.data());

			size_t nParticles = bindPositions.size();
			for (size_t i = 0; i < nParticles; i++)
			{
				const auto& sw = skinWeights[i];
				Vec3 bp = layeredBind.size() == bindPositions.size() ? layeredBind[i] : bindPositions[i];
				Vec3 bn = bindNormals[i];
				Vec3 p{ 0, 0, 0 };
				Vec3 n{ 0, 0, 0 };
				for (int32 k = 0; k < 4; k++)
				{
					float w = sw.weight[k];
					if (w <= 0.0f) continue;
					const Matrix4x4& m = skinPalette[(size_t)sw.bone[k]];
					p = p + TransformPosition(m, bp) * w;
					n = n + TransformDirection(m, bn) * w;
				}
				skinnedPositions[i] = p;
				skinnedNormals[i] = NormalizeOr(n, bn);
			}

			WriteDrawArrays(skinnedPositions.data(), skinnedNormals.data());
			platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, drawPositions.data(), drawNormals.data(), (uint32)drawPositions.size());

			if (shirtBody) shirtBody->SetTransparency(linkDebugMode != ESkinLinkDebug::Off ? SkinLinks::SHIRT_LINK_TRANSPARENCY : 0.0f);

			bool skinnedBody = false;
			if (linkDebugMode != ESkinLinkDebug::Off && !debugLinks.empty())
			{
				SkinBodyVertices(*pose);
				skinnedBody = true;
				BuildLinkDebugMesh(platform);
				auto debugBody = Components::API::ForIBodyComponent::Get(debugEntityId);
				if (debugBody)
				{
					debugBody->SetModelMatrix(dollBody ? dollBody->Model() : Matrix4x4::Identity());
					debugBody->SetScale(dollBody ? dollBody->Scale() : Vec3{ 1, 1, 1 });
				}
			}
			if (isDiagOverlay)
			{
				if (!skinnedBody) SkinBodyVertices(*pose);
				BuildDiagOverlayMesh(platform);
				auto diagBody = Components::API::ForIBodyComponent::Get(diagOverlayEntityId);
				if (diagBody)
				{
					diagBody->SetModelMatrix(dollBody ? dollBody->Model() : Matrix4x4::Identity());
					diagBody->SetScale(dollBody ? dollBody->Scale() : Vec3{ 1, 1, 1 });
				}
			}
			else if (diagOverlayEntityId)
			{
				ShirtDiag::DestroyOverlayMesh(platform, diagOverlayEntityId);
			}
		}

		void TakeCustomColours(const ShirtGuiSettings& s)
		{
			useCustomBodyColour = s.useCustomBodyColour;
			customBodyColour = s.customBodyColour;
			useCustomSleeveColour = s.useCustomSleeveColour;
			customSleeveColour = s.customSleeveColour;
			useCustomCuffColour = s.useCustomCuffColour;
			customCuffColour = s.customCuffColour;
		}

		void SetColours(Platform& platform, const ShirtGuiSettings& s) override
		{
			bodyColour = s.bodyColour;
			sleeveColour = s.sleeveColour;
			cuffColour = s.cuffColour;
			TakeCustomColours(s);
			lastShirtSettings.bodyColour = s.bodyColour;
			lastShirtSettings.sleeveColour = s.sleeveColour;
			lastShirtSettings.cuffColour = s.cuffColour;
			lastShirtSettings.useCustomBodyColour = s.useCustomBodyColour;
			lastShirtSettings.customBodyColour = s.customBodyColour;
			lastShirtSettings.useCustomSleeveColour = s.useCustomSleeveColour;
			lastShirtSettings.customSleeveColour = s.customSleeveColour;
			lastShirtSettings.useCustomCuffColour = s.useCustomCuffColour;
			lastShirtSettings.customCuffColour = s.customCuffColour;
			lastShirtSettings.gloss = s.gloss;
			bodiceMaterial.gloss = clamp(s.gloss, 0.0f, 1.0f);
			if (!IsCreated()) return;
			if (RebuildMesh(platform))
			{
				if (auto shirtBody = Components::API::ForIBodyComponent::Get(entityId))
				{
					shirtBody->SetMeshByName(to_fstring(shirtMeshName.c_str()));
				}
			}
		}

		void SetBodyColour(Platform& platform, EShirtSleeveColour colour) override
		{
			if (bodyColour == colour) return;
			bodyColour = colour;
			lastShirtSettings.bodyColour = colour;
			if (!IsCreated()) return;
			if (RebuildMesh(platform))
			{
				if (auto shirtBody = Components::API::ForIBodyComponent::Get(entityId))
				{
					shirtBody->SetMeshByName(to_fstring(shirtMeshName.c_str()));
				}
			}
		}

		void SetWeave(Platform& platform, EShirtWeave newWeave) override
		{
			if (weave == newWeave) return;
			weave = newWeave;
			lastShirtSettings.weave = newWeave;
			if (!IsCreated()) return;
			if (bodiceMaterial.txColourId == Graphics::TextureSliceId(-1))
			{
				ApplyActiveWeaveShader(platform);
			}
			else
			{
				bodiceMaterial = LoadShirtMaterial(platform, weave);
				bodiceMaterial.gloss = clamp(lastShirtSettings.gloss, 0.0f, 1.0f);
				if (RebuildMesh(platform))
				{
					if (auto shirtBody = Components::API::ForIBodyComponent::Get(entityId))
					{
						shirtBody->SetMeshByName(to_fstring(shirtMeshName.c_str()));
					}
				}
			}
		}

		void SetMeshDensityExp(Platform& platform, int32 densityExp) override
		{
			int32 clamped = clamp(densityExp, 0, 6);
			if (meshDensityExp == clamped) return;
			meshDensityExp = clamped;
			lastShirtSettings.meshDensityExp = clamped;
			if (!IsCreated() || baseCorners.empty()) return;
			ConfigureSubdivision();
			const Vec3* pos = skinnedPositions.size() == bindPositions.size() ? skinnedPositions.data() : bindPositions.data();
			const Vec3* nrm = skinnedNormals.size() == bindNormals.size() ? skinnedNormals.data() : bindNormals.data();
			WriteDrawArrays(pos, nrm);
			if (RebuildMesh(platform))
			{
				if (auto shirtBody = Components::API::ForIBodyComponent::Get(entityId))
				{
					shirtBody->SetMeshByName(to_fstring(shirtMeshName.c_str()));
				}
			}
		}

		void SetCuffColour(Platform& platform, EShirtSleeveColour colour) override
		{
			if (cuffColour == colour) return;
			cuffColour = colour;
			if (!IsCreated()) return;
			if (RebuildMesh(platform))
			{
				if (auto shirtBody = Components::API::ForIBodyComponent::Get(entityId))
				{
					shirtBody->SetMeshByName(to_fstring(shirtMeshName.c_str()));
				}
			}
		}

		void SetSleeveColour(Platform& platform, EShirtSleeveColour colour) override
		{
			if (sleeveColour == colour) return;
			sleeveColour = colour;
			if (!IsCreated()) return;
			if (RebuildMesh(platform))
			{
				if (auto shirtBody = Components::API::ForIBodyComponent::Get(entityId))
				{
					shirtBody->SetMeshByName(to_fstring(shirtMeshName.c_str()));
				}
			}
		}

		void SetLinkDebugMode(ESkinLinkDebug mode) override
		{
			linkDebugMode = mode;
			if (linkDebugMode == ESkinLinkDebug::Off)
			{
				if (IsCreated())
				{
					auto shirtBody = Components::API::ForIBodyComponent::Get(entityId);
					if (shirtBody) shirtBody->SetTransparency(0.0f);
				}
			}
		}

		ESkinLinkDebug LinkDebugMode() const override { return linkDebugMode; }

		Components::ROID LinkDebugEntityId() const override
		{
			return linkDebugMode != ESkinLinkDebug::Off && IsCreated() ? debugEntityId : Components::ROID();
		}

		void SetDiagOverlay(bool isOn) override
		{
			isDiagOverlay = isOn;
		}

		bool IsDiagOverlay() const override { return isDiagOverlay; }

		Components::ROID DiagOverlayEntityId() const override
		{
			return isDiagOverlay && IsCreated() ? diagOverlayEntityId : Components::ROID();
		}

		bool DumpSnapshot(cstr dollName, OUT char* outPath, size_t outPathCapacity, OUT char* outError, size_t outErrorCapacity) const override
		{
			if (!IsCreated() || skinnedPositions.empty() || clothTriangles.empty())
			{
				if (outError && outErrorCapacity > 0) Strings::SafeFormat(outError, outErrorCapacity, "runner shirt is not active");
				return false;
			}
			ShirtDiag::SnapshotParams sp;
			sp.modeName = "skinned";
			sp.dollName = dollName ? dollName : "";
			sp.shirtSettings = lastShirtSettings;
			sp.clothStiffness = 0.35f;
			sp.clothDamping = 0.45f;
			sp.skinLinkDebug = (int32)linkDebugMode;
			sp.bodyForward = bodyForward;
			sp.bodyUp = bodyUp;
			sp.capsules = tailorCapsules.data();
			sp.capsuleCount = (int32)tailorCapsules.size();
			sp.clothPositions = skinnedPositions.data();
			sp.particleCount = (int32)skinnedPositions.size();
			sp.clothTriangles = clothTriangles.data();
			sp.triangleCount = (int32)clothTriangles.size();
			sp.pinnedFlags = pinnedFlags.data();
			sp.trianglePanels = trianglePanels.size() == clothTriangles.size() ? trianglePanels.data() : nullptr;
			sp.seamEdges = seamEdges.data();
			sp.seamEdgeCount = (int32)seamEdges.size();
			const auto& bodyPos = skinnedBodyPositions.size() == bodyBindPositions.size() ? skinnedBodyPositions : bodyBindPositions;
			sp.bodyVertices = bodyPos.data();
			sp.bodyVertexCount = (int32)bodyPos.size();
			sp.bodyTriangles = bodyTriangles.data();
			sp.bodyTriangleCount = (int32)bodyTriangles.size();
			return ShirtDiag::WriteSnapshot(sp, outPath, outPathCapacity, outError, outErrorCapacity);
		}
	};

	namespace ShirtWeave
	{
		cstr PixelShaderPath(EShirtWeave weave)
		{
			switch (weave)
			{
			case EShirtWeave::Twill:       return "!shaders/compiled/g.weave.twill.ps";
			case EShirtWeave::Herringbone: return "!shaders/compiled/g.weave.herringbone.ps";
			case EShirtWeave::Basket:      return "!shaders/compiled/g.weave.basket.ps";
			default:                       return "!shaders/compiled/g.weave.ps";
			}
		}

		bool IsShaderAvailable(Platform& platform, EShirtWeave weave)
		{
			try
			{
				platform.graphics.renderer.Shaders().CreatePixelShader(PixelShaderPath(weave));
				return true;
			}
			catch (IException&)
			{
				return false;
			}
		}

		int32 ChooseSubdivisionFactor(int32 baseVertices, int32 baseEdges, int32 baseTriangles, int32 densityExp, OUT int32& outActualPoints)
		{
			int32 exp = clamp(densityExp, 0, 6);
			int64 target = 10000LL << exp;
			int32 bestK = 1;
			int64 bestDiff = INT64_MAX;
			int64 bestCount = baseVertices;

			for (int32 k = 1; k <= 28; k++)
			{
				int64 km1 = (int64)(k - 1);
				int64 km2 = (int64)(k - 2);
				int64 count = (int64)baseVertices + (int64)baseEdges * km1 + (int64)baseTriangles * (km1 * km2) / 2;
				int64 diff = count >= target ? count - target : target - count;
				if (diff < bestDiff)
				{
					bestDiff = diff;
					bestK = k;
					bestCount = count;
				}
				if (count > target && diff > bestDiff) break;
			}

			outActualPoints = (int32)bestCount;
			return bestK;
		}

		Vec3 EvalPhongPosition(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& n0, const Vec3& n1, const Vec3& n2, float u, float v, float w)
		{
			Vec3 pLin = p0 * u + p1 * v + p2 * w;
			Vec3 pi0 = pLin - n0 * Dot(pLin - p0, n0);
			Vec3 pi1 = pLin - n1 * Dot(pLin - p1, n1);
			Vec3 pi2 = pLin - n2 * Dot(pLin - p2, n2);
			Vec3 pCurved = pi0 * u + pi1 * v + pi2 * w;
			return pLin * (1.0f - 0.65f) + pCurved * 0.65f;
		}
	}

	ISkinnedShirt* CreateSkinnedShirt()
	{
		return new SkinnedShirt();
	}

	// Layers a shirt with the trousers, in one space, for the skinned shirt and the shirt of the Cloth mode. shirtCorners gives the shirt's triangles as triples of particle indices.
	// Tucked: from 3.5 cm above the trouser waist down, the shirt is drawn in to 6 mm inside the trouser surface, and it is clipped 1.5 cm below the waist when drawn, Untucked: from 5 cm above the trouser waist down to the hem, vertices inside the trouser surface plus 9 mm are let out to it,
	// ramping in over those 5 cm. layered gets the moved shirt positions
	void LayerShirtOverTrousers(const Vec3* shirt, int32 shirtCount, const Vec3* trousers, int32 trouserCount, float waistHeight, cr_vec3 up, bool tucked, std::vector<Vec3>& layered)
	{
		layered.clear();
		if (!shirt || shirtCount <= 0 || !trousers || trouserCount <= 0) return;
		Vec3 axisUp = NormalizeOr(up, Vec3{ 0, 0, 1 });
		Vec3 axis{ 0, 0, 0 };
		for (int32 i = 0; i < trouserCount; i++) axis = axis + trousers[i];
		axis = axis * (1.0f / (float)trouserCount);

		layered.assign(shirt, shirt + shirtCount);
		if (tucked)
		{
			// From 3.5 cm above the trouser waist down, draw the shirt in to 6 mm inside the trouser surface, ramping in fully by the waist,
			// so the tucked shirt stays inside the waistband. Where no trouser vertex is near, fall back to drawing it 8 mm in
			constexpr float TUCK_CLEARANCE = 0.006f;
			constexpr float TUCK_RAMP = 0.035f;
			for (auto& q : layered)
			{
				float h = Dot(q, axisUp);
				if (h > waistHeight + TUCK_RAMP) continue;
				Vec3 radial = q - axis;
				radial = radial - axisUp * Dot(radial, axisUp);
				float r = Length(radial);
				if (r < 1.0e-4f) continue;
				Vec3 dir = radial * (1.0f / r);
				float trouserR = 0;
				for (int32 pass = 0; pass < 2 && trouserR <= 0; pass++)
				{
					float heightWindow = pass == 0 ? 0.025f : 0.05f;
					float sideWindow = pass == 0 ? 0.035f : 0.07f;
					for (int32 i = 0; i < trouserCount; i++)
					{
						const Vec3& tp = trousers[i];
						if (fabsf(Dot(tp, axisUp) - h) > heightWindow) continue;
						Vec3 tr = tp - axis;
						tr = tr - axisUp * Dot(tr, axisUp);
						float along = Dot(tr, dir);
						if (along <= 0) continue;
						Vec3 side = tr - dir * along;
						if (Length(side) > sideWindow) continue;
						trouserR = max(trouserR, along);
					}
				}
				float want = trouserR > 0 ? max(0.0f, trouserR - TUCK_CLEARANCE) : r - 0.008f;
				if (r <= want) continue;
				float blend = clamp((waistHeight + TUCK_RAMP - h) / TUCK_RAMP, 0.0f, 1.0f);
				blend = blend * blend * (3.0f - 2.0f * blend);
				q = q - dir * ((r - want) * blend);
			}
			return;		}

		constexpr float CLEARANCE = 0.009f;
		constexpr float RAMP = 0.05f;
		for (auto& q : layered)
		{
			float h = Dot(q, axisUp);
			if (h > waistHeight + RAMP) continue;
			Vec3 radial = q - axis;
			radial = radial - axisUp * Dot(radial, axisUp);
			float r = Length(radial);
			if (r < 1.0e-4f) continue;
			Vec3 dir = radial * (1.0f / r);
			float trouserR = 0;
			for (int32 i = 0; i < trouserCount; i++)
			{
				const Vec3& tp = trousers[i];
				if (fabsf(Dot(tp, axisUp) - h) > 0.025f) continue;
				Vec3 tr = tp - axis;
				tr = tr - axisUp * Dot(tr, axisUp);
				float along = Dot(tr, dir);
				if (along <= 0) continue;
				Vec3 side = tr - dir * along;
				if (Length(side) > 0.035f) continue;
				trouserR = max(trouserR, along);
			}
			if (trouserR <= 0) continue;
			float want = trouserR + CLEARANCE;
			if (r >= want) continue;
			float blend = clamp((waistHeight + RAMP - h) / RAMP, 0.0f, 1.0f);
			blend = blend * blend * (3.0f - 2.0f * blend);
			q = q + dir * ((want - r) * blend);
		}
	}
}
