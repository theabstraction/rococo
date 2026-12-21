// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The skinned shirt of rococo.animatrix stages (Locomotion, Weapons, etc.), behind ISkinnedShirt (animatrix.impl.h).
// The drafting, settling, skin weight transfer, subdivision, tucking and posing are the work of rococo.apparel (ISkinnedShirtGeometry, rococo.apparel.h).
// This file finds the doll in the ECS, gives its bind-pose sub models to rococo.apparel, and builds and poses the renderer mesh from the draw data it gives back,
// with the animatrix's own materials, colours and weave shaders. It owns the shirt's entity and its debug draws, and keeps the skin link debug draw shared with the Cloth mode.
#include "animatrix.impl.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.tailor.h>
#include <rococo.dolls.skinning.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <algorithm>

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


	namespace
	{
	// Gathers the doll for rococo.apparel from the animatrix's ECS entities: the body's sub model and pose, and the followers' sub models.
	// A follower named "Hair" is not skin, so it is passed as nullptr, as the animatrix used to skip it
	inline bool GatherDollApparelInput(const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount,
		std::vector<const Dolls::Geometry::ISubModel*>& followerModels, OUT Apparel::DollApparelInput& input)
	{
		auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
		auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
		auto* pose = skeleton ? skeleton->DollPose() : nullptr;
		if (!subModel || !pose) return false;
		followerModels.assign((size_t)max(followerCount, 0), nullptr);
		for (int32 i = 0; followerIds && i < followerCount; i++)
		{
			if (i < doll.followerCount && Strings::EqI(doll.followers[i].c_str(), "Hair")) continue;
			auto followerSkel = Components::API::ForISkeletonComponent::Get(followerIds[i]);
			followerModels[(size_t)i] = followerSkel ? followerSkel->DollSubModel() : nullptr;
		}
		input.body = subModel;
		input.pose = pose;
		input.followers = followerModels.empty() ? nullptr : followerModels.data();
		input.followerCount = followerCount;
		input.leftLeg = doll.leftLeg.c_str();
		input.rightLeg = doll.rightLeg.c_str();
		input.modelForward = doll.modelForward;
		input.capsules = doll.weaponRig.capsules;
		input.capsuleCount = doll.weaponRig.capsuleCount;
		return true;
	}
	}

	class SkinnedShirt final : public ISkinnedShirt
	{
		static constexpr cstr MATERIAL_FILE = "!textures/hv/materials/hi-rez/fabric.sexml";
		static constexpr cstr MATERIAL_NAME = "fabric.wool";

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

		static Graphics::MaterialVertexData DarkenMaterial(Graphics::MaterialVertexData mat, float factor)
		{
			mat.colour = RGBAb((uint8)(mat.colour.red * factor), (uint8)(mat.colour.green * factor), (uint8)(mat.colour.blue * factor), mat.colour.alpha);
			return mat;
		}

		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;
		HString shirtMeshName;
		AutoFree<Apparel::ISkinnedShirtGeometry> geometry = Apparel::CreateSkinnedShirtGeometry();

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
		int32 meshDensityExp = 0;

		ESkinLinkDebug linkDebugMode = ESkinLinkDebug::Off;
		Components::ROID debugEntityId;
		bool isDiagOverlay = false;
		Components::ROID diagOverlayEntityId;
		ShirtGuiSettings lastShirtSettings;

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

		// Builds the shirt mesh from the draw corners rococo.apparel gives, in draw order: both sides of every drawn triangle, front then back, then the spare triangles of the tucked clip
		bool RebuildMesh(Platform& platform)
		{
			if (!geometry || !geometry->IsBuilt() || shirtMeshName.length() == 0) return false;
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			geometry->GetDrawMesh(pos, nrm, count);
			std::vector<Vec2> cornerUVs;
			std::vector<uint8> cornerKinds;
			geometry->GetDrawAttributes(cornerUVs, cornerKinds);
			if (count <= 0 || !pos || !nrm || cornerUVs.size() != (size_t)count || cornerKinds.size() != (size_t)count) return false;

			auto bodyMat = useCustomBodyColour ? MakeTintedMaterial(bodiceMaterial, customBodyColour) : MakeSleeveMaterial(bodiceMaterial, bodyColour);
			auto sleeveMat = useCustomSleeveColour ? MakeTintedMaterial(bodyMat, customSleeveColour) : MakeSleeveMaterial(bodyMat, sleeveColour);
			auto cuffMat = useCustomCuffColour ? MakeTintedMaterial(bodyMat, customCuffColour) : cuffColour == EShirtSleeveColour::MatchBodice ? sleeveMat : MakeSleeveMaterial(bodyMat, cuffColour);
			auto lipMat = DarkenMaterial(cuffMat, 0.45f);
			auto collarMat = bodyMat;
			auto collarCreaseMat = DarkenMaterial(bodyMat, 0.65f);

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
			for (int32 i = 0; i + 2 < count; i += 3)
			{
				Graphics::ObjectVertex v[3];
				const auto& mat = matForKind(cornerKinds[(size_t)i]);
				for (int32 j = 0; j < 3; j++)
				{
					int32 c = i + j;
					v[j].position = pos[c];
					v[j].normal = nrm[c];
					v[j].uv = cornerUVs[(size_t)c];
					v[j].material = mat;
				}
				mb.AddTriangle(v[0], v[1], v[2]);
			}
			mb.End(true, false);
			// The shirt casts shadows, as the body did under it: the body triangles it covers are collapsed, so without this their shadow is lost
			mb.SetShadowCasting(to_fstring(shirtMeshName.c_str()), true);
			ApplyActiveWeaveShader(platform);

			AABB bounds;
			hasMesh = mb.TryGetByName(shirtMeshName.c_str(), meshId, bounds);
			return hasMesh;
		}

		void RebuildAndAssignMesh(Platform& platform)
		{
			if (RebuildMesh(platform))
			{
				if (auto shirtBody = Components::API::ForIBodyComponent::Get(entityId))
				{
					shirtBody->SetMeshByName(to_fstring(shirtMeshName.c_str()));
				}
			}
		}

		// ---- Skin link debug draw: a thin rod from each cloth particle to the body point it took its skin weights from, in the doll's model space ----

		void DestroyLinkDebug(Platform& platform)
		{
			SkinLinks::DestroyMesh(platform, debugEntityId);
		}

		void BuildLinkDebugMesh(Platform& platform)
		{
			auto links = geometry->GetSkinLinkData();
			HString name;
			Strings::Format(name, "%s.skinlinks", shirtMeshName.c_str());
			SkinLinks::BuildMesh(platform, name.c_str(), linkDebugMode, links.links, links.linkCount, links.clothPositions, links.clothCount, links.bodyPositions, links.bodyCount, links.bodyTriangles, links.bodyTriangleCount, debugEntityId);
		}

		void BuildDiagOverlayMesh(Platform& platform)
		{
			auto links = geometry->GetSkinLinkData();
			int32 clothTriangleCount = 0, seamEdgeCount = 0;
			auto* clothTriangles = geometry->DiagnosticClothTriangles(clothTriangleCount);
			auto* seamEdges = geometry->DiagnosticSeamEdges(seamEdgeCount);
			HString name;
			Strings::Format(name, "%s.diag", shirtMeshName.c_str());
			ShirtDiag::BuildOverlayMesh(
				platform, name.c_str(),
				links.clothPositions, links.clothCount,
				clothTriangles, clothTriangleCount,
				geometry->DiagnosticPinnedFlags(), geometry->DiagnosticTrianglePanels(),
				seamEdges, seamEdgeCount,
				links.bodyPositions, links.bodyCount,
				links.bodyTriangles, links.bodyTriangleCount,
				diagOverlayEntityId);
		}

	public:
		void SetTrouserLayer(const Vec3* trouserBindPositions, int32 trouserCount, float waistHeight, cr_vec3 up, bool tucked) override
		{
			if (geometry) geometry->SetTrouserLayer(trouserBindPositions, trouserCount, waistHeight, up, tucked);
		}

		void Free() override
		{
			delete this;
		}

		bool IsCreated() const override { return hasMesh && (bool)entityId && geometry && geometry->IsBuilt(); }

		const uint8* CoveredBodyTriangles(OUT int32& count) const override
		{
			if (!geometry)
			{
				count = 0;
				return nullptr;
			}
			return geometry->CoveredBodyTriangles(count);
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
			DestroyLinkDebug(platform);
			ShirtDiag::DestroyOverlayMesh(platform, diagOverlayEntityId);
			shirtMeshName = HString();
			if (geometry) geometry->Clear();
		}

		bool Create(Platform& platform, cstr meshName, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount, const ShirtGuiSettings& shirtSettings) override
		{
			Destroy(platform);
			if (!bodyId || !geometry) return false;
			shirtMeshName = HString(meshName);
			lastShirtSettings = shirtSettings;
			bodyColour = shirtSettings.bodyColour;
			sleeveColour = shirtSettings.sleeveColour;
			TakeCustomColours(shirtSettings);
			weave = shirtSettings.weave;
			meshDensityExp = clamp(shirtSettings.meshDensityExp, 0, 6);

			Apparel::DollApparelInput input;
			std::vector<const Dolls::Geometry::ISubModel*> followerModels;
			if (!GatherDollApparelInput(doll, bodyId, followerIds, followerCount, followerModels, input)) return false;

			if (!geometry->Build(input, shirtSettings)) return false;

			try
			{
				// The mesh is built in the bind pose, as before: rococo.apparel posed the shirt at the end of Build
				geometry->PrepareMeshBuild();

				bodiceMaterial = LoadShirtMaterial(platform, weave);
				bodiceMaterial.gloss = clamp(shirtSettings.gloss, 0.0f, 1.0f);
				if (!RebuildMesh(platform))
				{
					Destroy(platform);
					return false;
				}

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

			auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;

			// Tucking or untucking changes whether the draw arrays carry the spare triangles, so the mesh is made again when that changes.
			// Pose marks that, and PrepareMeshBuild makes the draw arrays for the bind pose again, so the shirt is posed again after the rebuild
			if (pose) geometry->Pose(*pose);
			if (geometry->NeedsMeshRebuild())
			{
				geometry->PrepareMeshBuild();
				if (RebuildMesh(platform))
				{
					if (auto rebuiltBody = Components::API::ForIBodyComponent::Get(entityId)) rebuiltBody->SetMeshByName(to_fstring(shirtMeshName.c_str()));
				}
				if (pose) geometry->Pose(*pose);
			}

			auto dollBody = Components::API::ForIBodyComponent::Get(bodyId);
			auto shirtBody = Components::API::ForIBodyComponent::Get(entityId);
			if (dollBody && shirtBody)
			{
				shirtBody->SetModelMatrix(dollBody->Model());
				shirtBody->SetScale(dollBody->Scale());
			}

			if (!pose) return;

			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			geometry->GetDrawMesh(pos, nrm, count);
			if (count > 0 && pos && nrm)
			{
				platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, pos, nrm, (uint32)count);
			}

			if (shirtBody) shirtBody->SetTransparency(linkDebugMode != ESkinLinkDebug::Off ? SkinLinks::SHIRT_LINK_TRANSPARENCY : 0.0f);

			bool skinnedBody = false;
			auto links = geometry->GetSkinLinkData();
			if (linkDebugMode != ESkinLinkDebug::Off && links.linkCount > 0)
			{
				geometry->UpdateSkinLinks(*pose);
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
				if (!skinnedBody) geometry->UpdateSkinLinks(*pose);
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
			RebuildAndAssignMesh(platform);
		}

		void SetBodyColour(Platform& platform, EShirtSleeveColour colour) override
		{
			if (bodyColour == colour) return;
			bodyColour = colour;
			lastShirtSettings.bodyColour = colour;
			if (!IsCreated()) return;
			RebuildAndAssignMesh(platform);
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
				RebuildAndAssignMesh(platform);
			}
		}

		void SetMeshDensityExp(Platform& platform, int32 densityExp) override
		{
			int32 clamped = clamp(densityExp, 0, 6);
			if (meshDensityExp == clamped) return;
			meshDensityExp = clamped;
			lastShirtSettings.meshDensityExp = clamped;
			if (!IsCreated()) return;
			// rococo.apparel rewrites the draw arrays at the current subdivision from the posed particles, so the mesh stays posed
			geometry->SetMeshDensityExp(clamped);
			RebuildAndAssignMesh(platform);
		}

		void SetCuffColour(Platform& platform, EShirtSleeveColour colour) override
		{
			if (cuffColour == colour) return;
			cuffColour = colour;
			if (!IsCreated()) return;
			RebuildAndAssignMesh(platform);
		}

		void SetSleeveColour(Platform& platform, EShirtSleeveColour colour) override
		{
			if (sleeveColour == colour) return;
			sleeveColour = colour;
			if (!IsCreated()) return;
			RebuildAndAssignMesh(platform);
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
			ShirtGuiSettings snapshotSettings;
			Vec3 bodyForward{ 1, 0, 0 };
			Vec3 bodyUp{ 0, 0, 1 };
			if (!IsCreated() || !geometry->GetDiagnosticSnapshot(snapshotSettings, bodyForward, bodyUp))
			{
				if (outError && outErrorCapacity > 0) Strings::SafeFormat(outError, outErrorCapacity, "runner shirt is not active");
				return false;
			}
			auto links = geometry->GetSkinLinkData();
			ShirtDiag::SnapshotParams sp;
			sp.modeName = "skinned";
			sp.dollName = dollName ? dollName : "";
			sp.shirtSettings = lastShirtSettings;
			sp.clothStiffness = 0.35f;
			sp.clothDamping = 0.45f;
			sp.skinLinkDebug = (int32)linkDebugMode;
			sp.bodyForward = bodyForward;
			sp.bodyUp = bodyUp;
			sp.capsules = geometry->DiagnosticCapsules(sp.capsuleCount);
			auto* cloth = geometry->DiagnosticClothPositions(sp.particleCount);
			sp.clothPositions = cloth;
			sp.clothTriangles = geometry->DiagnosticClothTriangles(sp.triangleCount);
			sp.pinnedFlags = geometry->DiagnosticPinnedFlags();
			sp.trianglePanels = geometry->DiagnosticTrianglePanels();
			sp.seamEdges = geometry->DiagnosticSeamEdges(sp.seamEdgeCount);
			sp.bodyVertices = geometry->DiagnosticBodyVertices(sp.bodyVertexCount);
			sp.bodyTriangles = geometry->DiagnosticBodyTriangles(sp.bodyTriangleCount);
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
			return Apparel::ShirtWeave::ChooseSubdivisionFactor(baseVertices, baseEdges, baseTriangles, densityExp, outActualPoints);
		}

		Vec3 EvalPhongPosition(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& n0, const Vec3& n1, const Vec3& n2, float u, float v, float w)
		{
			return Apparel::ShirtWeave::EvalPhongPosition(p0, p1, p2, n0, n1, n2, u, v, w);
		}
	}

	ISkinnedShirt* CreateSkinnedShirt()
	{
		return new SkinnedShirt();
	}

	// Layers a shirt with the trousers, in one space, for the skinned shirt and the shirt of the Cloth mode (rococo.apparel does the layering)
	void LayerShirtOverTrousers(const Vec3* shirt, int32 shirtCount, const Vec3* trousers, int32 trouserCount, float waistHeight, cr_vec3 up, bool tucked, std::vector<Vec3>& layered)
	{
		Apparel::LayerShirtOverTrousers(shirt, shirtCount, trousers, trouserCount, waistHeight, up, tucked, layered);
	}
}
