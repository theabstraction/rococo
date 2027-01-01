// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Garment Design Studio renderer (rococo.apparel.rendering.dll):
// Serves the three garment debugging stages: Shirt alone, Trousers alone, and Outfit (Shirt + Trousers layered together).
// Owns the bind-pose doll body (Opaque / Translucent / Trans+Wire / Wireframe / Hidden), inner bone visualizer,
// per-layer garment meshes (Bodice, Sleeves, Cuffs, Collar, Trousers), wireframe/normal/winding/seams overlays,
// and world-ray triangle picking with 3D highlight.

#include "rococo.apparel.rendering.internal.h"
#include <rococo.apparel.materials.h>
#include <rococo.apparel.profile.h>
#include <rococo.apparel.covered.h>
#include <rococo.apparel.outfit.h>
#include <rococo.apparel.shirt.h>
#include <rococo.apparel.trousers.h>
#include <rococo.apparel.bodywear.h>
#include <rococo.apparel.diagnostics.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.strings.h>
#include <rococo.dolls.skinning.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <unordered_set>
#include <algorithm>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Components;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;

namespace Rococo::Apparel
{
	namespace
	{
		constexpr float TRANSLUCENT_TRANSPARENCY = 0.55f;
		constexpr float SHIRT_LINK_SEE_THROUGH = 0.6f; // As SkinLinks::SHIRT_LINK_TRANSPARENCY of the animatrix dithers the shirt while its links show
		constexpr float BODY_TRANSLUCENT_WIRE_TRANSPARENCY = 0.65f;
		constexpr float GARMENT_WIRE_HALF_WIDTH = 0.00055f;
		constexpr float BODY_WIRE_HALF_WIDTH = 0.00045f;
		constexpr float NORMAL_LENGTH = 0.015f;
		constexpr float NORMAL_HALF_WIDTH = 0.0004f;
		constexpr int32 MAX_NORMAL_RIBBONS = 24000;

		constexpr float BONE_RADIUS_FRACTION = 0.09f;
		constexpr float BONE_MIN_RADIUS = 0.004f;
		constexpr float BONE_MAX_RADIUS = 0.018f;
		constexpr float BONE_WIDEST_FRACTION = 0.2f;
		constexpr float JOINT_RADIUS_FRACTION = 1.15f;
		constexpr float BONE_GLOSS = 0.15f;
		const RGBAb BONE_COLOUR(220, 200, 140, 0);
		const RGBAb JOINT_COLOUR(235, 130, 50, 0);
		const RGBAb BODY_WIRE_COLOUR(185, 210, 235, 0);

		const RGBAb WINDING_OUTWARD_COLOUR(70, 215, 110, 0);
		const RGBAb WINDING_INWARD_COLOUR(235, 65, 65, 0);
		const RGBAb WINDING_DEGEN_COLOUR(240, 220, 60, 0);
		const RGBAb WINDING_BACK_COLOUR(70, 130, 235, 0);
		const RGBAb NORMAL_COLOUR(80, 235, 245, 0);

		RGBAb LayerWireColour(EGarmentLayer layer)
		{
			switch (layer)
			{
			case EGarmentLayer::Bodice:   return RGBAb(90, 220, 130, 0);
			case EGarmentLayer::Sleeves:  return RGBAb(110, 165, 245, 0);
			case EGarmentLayer::Cuffs:    return RGBAb(245, 230, 90, 0);
			case EGarmentLayer::Collar:   return RGBAb(245, 110, 190, 0);
			case EGarmentLayer::Trousers:        return RGBAb(235, 180, 90, 0);
			case EGarmentLayer::TightsWaistband: return RGBAb(245, 220, 90, 0);
			case EGarmentLayer::TightsBrief:     return RGBAb(235, 120, 190, 0);
			case EGarmentLayer::TightsLegs:      return RGBAb(110, 215, 245, 0);
			case EGarmentLayer::BodywearFabric:  return RGBAb(245, 130, 175, 0);
			default:                      return RGBAb(220, 220, 220, 0);
			}
		}

		EGarmentLayer ShirtKindToLayer(uint8 kind)
		{
			switch ((EShirtMaterialKind)kind)
			{
			case EShirtMaterialKind::Sleeve:       return EGarmentLayer::Sleeves;
			case EShirtMaterialKind::CuffBand:
			case EShirtMaterialKind::CuffLip:      return EGarmentLayer::Cuffs;
			case EShirtMaterialKind::Collar:
			case EShirtMaterialKind::CollarCrease: return EGarmentLayer::Collar;
			default:                               return EGarmentLayer::Bodice;
			}
		}

		bool KindIncludesShirt(EGarmentStudioKind kind)
		{
			return kind == EGarmentStudioKind::Shirt || kind == EGarmentStudioKind::Outfit;
		}

		bool KindIncludesTrousers(EGarmentStudioKind kind)
		{
			return kind == EGarmentStudioKind::Trousers || kind == EGarmentStudioKind::Outfit;
		}

		bool KindIncludesTights(EGarmentStudioKind kind)
		{
			return kind == EGarmentStudioKind::Tights;
		}

		bool KindIncludesBodywear(EGarmentStudioKind kind)
		{
			return kind == EGarmentStudioKind::Bodywear;
		}

		bool IsTightsLayer(EGarmentLayer layer)
		{
			return layer == EGarmentLayer::TightsWaistband || layer == EGarmentLayer::TightsBrief || layer == EGarmentLayer::TightsLegs;
		}

		bool IsBodywearLayer(EGarmentLayer layer)
		{
			return layer == EGarmentLayer::BodywearFabric;
		}

		EGarmentLayer TightsLayerToGarmentLayer(uint8 tLayer)
		{
			switch ((ETightsLayer)tLayer)
			{
			case ETightsLayer::Waistband: return EGarmentLayer::TightsWaistband;
			case ETightsLayer::Brief:     return EGarmentLayer::TightsBrief;
			default:                      return EGarmentLayer::TightsLegs;
			}
		}

		bool LayerBelongsToKind(EGarmentStudioKind kind, EGarmentLayer layer)
		{
			if (IsBodywearLayer(layer)) return KindIncludesBodywear(kind);
			if (IsTightsLayer(layer)) return KindIncludesTights(kind);
			if (layer == EGarmentLayer::Trousers) return KindIncludesTrousers(kind);
			return KindIncludesShirt(kind);
		}

		struct StudioDrawSink final : IApparelDrawSink
		{
			IMeshBuilder& mb;
			int32 triangleCount = 0;
			int32 colourSliceFlag = -1;
			int32 normalSliceFlag = -1;
			bool keepTextureAlpha = false;

			explicit StudioDrawSink(IMeshBuilder& _mb, int32 _colourSliceFlag = -1, int32 _normalSliceFlag = -1, bool _keepTextureAlpha = false)
				: mb(_mb), colourSliceFlag(_colourSliceFlag), normalSliceFlag(_normalSliceFlag), keepTextureAlpha(_keepTextureAlpha) {}

			void AddTriangle(const GarmentDrawCorner& a, const GarmentDrawCorner& b, const GarmentDrawCorner& c) override
			{
				auto toVert = [&](const GarmentDrawCorner& src)
				{
					ObjectVertex v{};
					v.position = src.position;
					v.normal = src.normal;
					v.uv = src.uv;
					v.material = MaterialVertexData::Untextured(src.material.colour, src.material.gloss);
					if (src.material.keepsTextures)
					{
						// The wool fallback keeps the colour alpha, which is the blend of the fabric texture over the vertex colour
						if (keepTextureAlpha)
						{
							v.material.colour = src.material.colour;
						}
						v.material.txColourId = TextureSliceId(colourSliceFlag);
						v.material.txNormalId = TextureSliceId(normalSliceFlag);
					}
					return v;
				};
				mb.AddTriangleEx(VertexTriangle{ toVert(a), toVert(b), toVert(c) });
				triangleCount++;
			}
		};

		void EmitRibbonSegment(StudioDrawSink& sink, cr_vec3 a, cr_vec3 b, float halfWidth, RGBAb colour)
		{
			Vec3 d = b - a;
			float len = Length(d);
			if (len < 1.0e-7f) return;
			Vec3 dir = d * (1.0f / len);
			Vec3 ref = fabsf(dir.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
			Vec3 side = NormalizeOr(Cross(dir, ref), Vec3{ 0, 1, 0 }) * halfWidth;
			Vec3 nrm = NormalizeOr(Cross(dir, side), Vec3{ 0, 0, 1 });

			GarmentMaterial mat;
			mat.colour = colour;
			mat.gloss = 0.0f;
			mat.keepsTextures = false;

			auto mk = [&](cr_vec3 p, cr_vec3 n)
			{
				GarmentDrawCorner c;
				c.position = p;
				c.normal = n;
				c.uv = Vec2{ 0, 0 };
				c.material = mat;
				return c;
			};

			Vec3 p0 = a - side;
			Vec3 p1 = a + side;
			Vec3 p2 = b + side;
			Vec3 p3 = b - side;
			sink.AddTriangle(mk(p0, nrm), mk(p2, nrm), mk(p1, nrm));
			sink.AddTriangle(mk(p0, nrm), mk(p3, nrm), mk(p2, nrm));
			sink.AddTriangle(mk(p0, -nrm), mk(p1, -nrm), mk(p2, -nrm));
			sink.AddTriangle(mk(p0, -nrm), mk(p2, -nrm), mk(p3, -nrm));
		}

		void EmitTubeRibbon(StudioDrawSink& sink, cr_vec3 a, cr_vec3 b, float halfWidth, RGBAb colour)
		{
			Vec3 d = b - a;
			float len = Length(d);
			if (len < 1.0e-7f) return;
			Vec3 dir = d * (1.0f / len);
			Vec3 ref = fabsf(dir.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
			Vec3 u = NormalizeOr(Cross(dir, ref), Vec3{ 0, 1, 0 }) * halfWidth;
			Vec3 v = NormalizeOr(Cross(dir, u), Vec3{ 0, 0, 1 }) * halfWidth;

			GarmentMaterial mat;
			mat.colour = colour;
			mat.gloss = 0.0f;
			mat.keepsTextures = false;

			auto mk = [&](cr_vec3 q, cr_vec3 nrm)
			{
				GarmentDrawCorner c;
				c.position = q;
				c.normal = nrm;
				c.uv = Vec2{ 0, 0 };
				c.material = mat;
				return c;
			};

			const Vec3 offsets[4] = { u, v, -u, -v };
			for (int32 k = 0; k < 4; k++)
			{
				Vec3 o0 = offsets[k];
				Vec3 o1 = offsets[(k + 1) % 4];
				Vec3 nrm = NormalizeOr(o0 + o1, Vec3{ 0, 0, 1 });
				sink.AddTriangle(mk(a + o0, nrm), mk(b + o1, nrm), mk(b + o0, nrm));
				sink.AddTriangle(mk(a + o0, nrm), mk(a + o1, nrm), mk(b + o1, nrm));
			}
		}

		struct SeamOverlaySink final : IShirtOverlaySink
		{
			IRodTesselator& rod;
			IMeshBuilder& mb;
			int32 drawCount = 0;

			SeamOverlaySink(IRodTesselator& _rod, IMeshBuilder& _mb) : rod(_rod), mb(_mb) {}

			void AddRod(cr_vec3 a, cr_vec3 b, float radius, RGBAb colour) override
			{
				Matrix4x4 frame;
				float len = 0.0f;
				if (!Maths::TryGetFrameAlong(a, b, 1.0e-5f, frame, len)) return;
				auto mat = MaterialVertexData::Untextured(colour, 0.05f);
				rod.Clear();
				rod.UseFaceNormals();
				rod.SetTubeCaps(false, false);
				rod.SetOrigin(Vec3{ 0, 0, 0 });
				rod.SetMaterialBottom(mat);
				rod.SetMaterialMiddle(mat);
				rod.SetMaterialTop(mat);
				rod.AddTube(Metres{ len }, Metres{ radius }, Metres{ radius }, 6);
				rod.TransformVertices(frame);
				VertexTriangle t;
				while (rod.PopNextTriangle(t))
				{
					mb.AddTriangleEx(t);
					drawCount++;
				}
			}

			void AddOffsetTriangle(cr_vec3 a, cr_vec3 b, cr_vec3 c, float offset, RGBAb colour) override
			{
				Vec3 n = NormalizeOr(-Cross(b - a, c - a), Vec3{ 0, 0, 1 });
				auto mat = MaterialVertexData::Untextured(colour, 0.05f);
				auto mk = [&](cr_vec3 p, cr_vec3 nrm)
				{
					ObjectVertex v{};
					v.position = p;
					v.normal = nrm;
					v.uv = Vec2{ 0, 0 };
					v.material = mat;
					return v;
				};
				mb.AddTriangleEx(VertexTriangle{ mk(a + n * offset, n), mk(b + n * offset, n), mk(c + n * offset, n) });
				mb.AddTriangleEx(VertexTriangle{ mk(a - n * offset, -n), mk(c - n * offset, -n), mk(b - n * offset, -n) });
				drawCount += 2;
			}
		};

		// Cached front-face triangle for diagnostics, overlays, picking and highlight
		struct FrontTriRecord
		{
			Vec3 a{ 0, 0, 0 };
			Vec3 b{ 0, 0, 0 };
			Vec3 c{ 0, 0, 0 };
			Vec3 faceNormal{ 0, 0, 1 };
			Vec3 storedNormal{ 0, 0, 1 };
			EGarmentLayer layer = EGarmentLayer::Bodice;
			int32 sourceTriangleIndex = 0;
			int32 layerTriangleIndex = 0;
			bool isOutwardWound = true;
			bool isDegenerate = false;
		};

		bool IntersectRayTriangle(cr_vec3 orig, cr_vec3 dir, cr_vec3 v0, cr_vec3 v1, cr_vec3 v2, OUT float& tOut)
		{
			constexpr float EPS = 1.0e-7f;
			Vec3 e1 = v1 - v0;
			Vec3 e2 = v2 - v0;
			Vec3 h = Cross(dir, e2);
			float a = Dot(e1, h);
			if (fabsf(a) < EPS) return false;
			float f = 1.0f / a;
			Vec3 s = orig - v0;
			float u = f * Dot(s, h);
			if (u < 0.0f || u > 1.0f) return false;
			Vec3 q = Cross(s, e1);
			float v = f * Dot(dir, q);
			if (v < 0.0f || u + v > 1.0f) return false;
			float t = f * Dot(e2, q);
			if (t <= EPS) return false;
			tOut = t;
			return true;
		}

		// Quantized edge key to deduplicate wireframe ribbons within a layer
		uint64 QuantizedVertexKey(cr_vec3 p)
		{
			int64 qx = (int64)llroundf(p.x * 2000.0f) + 524288;
			int64 qy = (int64)llroundf(p.y * 2000.0f) + 524288;
			int64 qz = (int64)llroundf(p.z * 2000.0f) + 524288;
			return ((uint64)(qx & 0x1FFFFF) << 42) | ((uint64)(qy & 0x1FFFFF) << 21) | (uint64)(qz & 0x1FFFFF);
		}

		struct EdgeKey
		{
			uint64 lo;
			uint64 hi;
			bool operator==(const EdgeKey& o) const { return lo == o.lo && hi == o.hi; }
		};

		struct EdgeKeyHash
		{
			size_t operator()(const EdgeKey& k) const
			{
				return (size_t)(k.lo * 11400714819323198485ull ^ (k.hi + 0x9e3779b97f4a7c15ull));
			}
		};

		int32 nextGarmentStudioNumber = 0;

		class GarmentStudioRenderer final : public IGarmentStudioRenderer
		{
			Platform& platform;
			EGarmentStudioKind kind;
			HString owner;

			DollDescription doll;
			bool hasDollDesc = false;
			bool dollDirty = false;

			ShirtSettings shirtSettings;
			TrousersSettings trousersSettings;
			TightsSettings tightsSettings;
			BodywearSettings bodywearSettings;
			bool geometryDirty = false;
			bool meshesDirty = false;
			bool bodyDirty = false;
			bool bonesDirty = false;

			EShoeLayerRenderMode layerModes[(int32)EGarmentLayer::Count];
			ELegDisplayMode bodyMode = ELegDisplayMode::Opaque;
			bool showBones = false;
			bool showNormals = false;
			bool showWinding = false;
			bool showWireframeOverlay = false;
			bool showSeamsOverlay = false;

			bool hasDoll = false;
			ROID bodyId;
			// The appendages of the doll, her Face and Hair, which carry her head and neck. Shown in the Shirt and Shirt & Trousers views only
			ROID appendageIds[MAX_DOLL_APPENDAGES];
			int32 appendageCount = 0;
			ROID bodyWireId;
			bool hasBodyWire = false;

			ROID bonesId;
			bool hasBonesMesh = false;

			// Set to false to fall back to CPU cloth physics for the 45-frame drape settle during Build
			static constexpr bool USE_GPU_DRAPE_SETTLE = true;

			AutoFree<ISkinnedShirtGeometry> shirtGeometry = CreateSkinnedShirtGeometry();
			AutoFree<ISkinnedTrousersGeometry> trousersGeometry = CreateSkinnedTrousersGeometry();
			AutoFree<IOutfitLayering> outfitLayering = CreateOutfitLayering();
			AutoFree<ITightsGeometry> tightsGeometry = CreateTightsGeometry();
			AutoFree<IBodywearGeometry> bodywearGeometry = CreateBodywearGeometry();
			AutoFree<IDressedCoveredBody> coveredBody;
			ROID skinTrimEntityId;
			ROID neckTrimEntityId;
			bool hasSkinTrimMesh = false;

			GarmentMeshDiagnostics diagnostics;
			std::vector<FrontTriRecord> frontTriangles;

			ROID layerEntityIds[(int32)EGarmentLayer::Count];
			bool layerHasMesh[(int32)EGarmentLayer::Count] = { false };
			bool shirtLayersSeeThrough = false; // The skin link debug draw is on, so the shirt layers are dithered away

			ROID normalsId;
			bool hasNormalsMesh = false;

			ROID wireOverlayId;
			bool hasWireOverlayMesh = false;

			ROID seamsId;
			bool hasSeamsMesh = false;

			Matrix4x4 dollModel = Matrix4x4::Identity();

			int32 highlightedTriangle = -1;
			ROID highlightId;
			bool hasHighlightMesh = false;
			bool highlightDirty = false;

			HString MeshName(cstr suffix) const
			{
				char buf[160];
				SafeFormat(buf, "%s.%s", owner.c_str(), suffix);
				return HString(buf);
			}

			void DeprecateEntity(ROID& id)
			{
				if (id && platform.world.ECS.IsActive(id))
				{
					platform.world.ECS.Deprecate(id);
				}
				id = ROID();
			}

			ROID CreateSimpleEntity(cstr meshName, cr_m4x4 model)
			{
				ROID id = platform.world.ECS.NewROID();
				auto body = API::ForIBodyComponent::Add(id);
				body->SetModelMatrix(model);
				body->SetMeshByName(to_fstring(meshName));
				return id;
			}

			void DestroyHighlight()
			{
				DeprecateEntity(highlightId);
				hasHighlightMesh = false;
			}

			void DestroyOverlaysAndLayers()
			{
				for (int32 i = 0; i < (int32)EGarmentLayer::Count; i++)
				{
					DeprecateEntity(layerEntityIds[i]);
					layerHasMesh[i] = false;
				}
				DeprecateEntity(normalsId);
				hasNormalsMesh = false;
				DeprecateEntity(wireOverlayId);
				hasWireOverlayMesh = false;
				DeprecateEntity(seamsId);
				hasSeamsMesh = false;
				DeprecateEntity(skinTrimEntityId);
				DeprecateEntity(neckTrimEntityId);
				hasSkinTrimMesh = false;
			}

			void DestroyDollEntities()
			{
				DestroyOverlaysAndLayers();
				DestroyHighlight();
				highlightedTriangle = -1;
				DeprecateEntity(bodyWireId);
				hasBodyWire = false;
				DeprecateEntity(bonesId);
				hasBonesMesh = false;
				DeprecateEntity(bodyId);
				for (int32 i = 0; i < appendageCount; i++)
				{
					DeprecateEntity(appendageIds[i]);
				}
				appendageCount = 0;
				if (shirtGeometry) shirtGeometry->Clear();
				if (trousersGeometry) trousersGeometry->Clear();
				if (tightsGeometry) tightsGeometry->Clear();
				if (bodywearGeometry) bodywearGeometry->Clear();
				frontTriangles.clear();
				diagnostics = GarmentMeshDiagnostics();
				hasDoll = false;
			}

			void BuildDoll()
			{
				DestroyDollEntities();
				if (!hasDollDesc || doll.path.length() == 0 || doll.body.length() == 0) return;

				auto& dolls = platform.world.dollHouse;
				Dolls::IdDollModel modelId = dolls.LoadDoll(to_fstring(doll.path));
				dollModel = Maths::GetHeadingMatrix(doll.modelForward, Degrees{ 0 }, Vec3{ 0, 0, 0 });

				HString meshName;
				{
					HStringPopulator populator(meshName);
					dolls.AppendDollSkinnedMeshName(populator, modelId, to_fstring(doll.body), 0);
				}

				bodyId = CreateSimpleEntity(meshName.c_str(), dollModel);
				dolls.BindSkinnedBody(bodyId, modelId, to_fstring(doll.body));

				auto skeleton = API::ForISkeletonComponent::Get(bodyId);
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!subModel || !pose)
				{
					DestroyDollEntities();
					Throw(0, "GarmentStudioRenderer: the body %s has no skeleton", doll.body.c_str());
				}
				pose->ClearIKCorrections();
				skeleton->MarkPaletteStale();

				// The body sub model can stop at the base of the neck, with the head and neck on an appendage such as the face, and the hair on another.
				// The Shirt and Shirt & Trousers views show them, so the collar is seen against her neck and head
				if (KindIncludesShirt(kind))
				{
					for (int32 i = 0; i < doll.appendageCount && appendageCount < MAX_DOLL_APPENDAGES; i++)
					{
						auto subModelName = to_fstring(doll.appendages[i]);
						HString appendageMesh;
						{
							HStringPopulator populator(appendageMesh);
							dolls.AppendDollSkinnedMeshName(populator, modelId, subModelName, 0);
						}
						ROID id = CreateSimpleEntity(appendageMesh.c_str(), dollModel);
						dolls.BindSkinnedBody(id, modelId, subModelName);
						appendageIds[appendageCount++] = id;
					}
					for (int32 i = 0; i < appendageCount; i++)
					{
						dolls.FollowIK(appendageIds[i], bodyId);
					}
				}

				hasDoll = true;
				geometryDirty = true;
				bodyDirty = true;
				bonesDirty = true;
			}

			void RebuildGarmentGeometry()
			{
				frontTriangles.clear();
				diagnostics = GarmentMeshDiagnostics();
				if (shirtGeometry) shirtGeometry->Clear();
				if (trousersGeometry) trousersGeometry->Clear();

				if (!hasDoll)
				{
					geometryDirty = false;
					meshesDirty = true;
					return;
				}

				auto skeleton = API::ForISkeletonComponent::Get(bodyId);
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!subModel || !pose)
				{
					geometryDirty = false;
					meshesDirty = true;
					return;
				}

				DollDresserBinding binding;
				binding.doll = &doll;
				binding.bodyId = bodyId;
				binding.appendageIds = appendageIds;
				binding.appendageCount = appendageCount;
				binding.owner = "garment.studio";

				std::vector<const Dolls::Geometry::ISubModel*> appendageModels;
				DollApparelSource src;
				GatherDollApparelInput(binding, appendageModels, src);

				bool builtShirt = false;
				bool builtTrousers = false;
				bool builtTights = false;
				bool builtBodywear = false;

				if (KindIncludesTrousers(kind))
				{
					try
					{
						trousersGeometry->Build(src, trousersSettings);
						builtTrousers = trousersGeometry->IsBuilt();
					}
					catch (IException&)
					{
						trousersGeometry->Clear();
					}
				}

				if (KindIncludesTights(kind))
				{
					cstr helpers = "";
					for (int32 i = 0; i < doll.skinFoldCount; i++)
					{
						if (Strings::EqI(doll.skinFolds[i].subModel.c_str(), doll.body.c_str())) { helpers = doll.skinFolds[i].helperBones.c_str(); break; }
					}
					try
					{
						tightsGeometry->Build(src, helpers, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, tightsSettings);
						builtTights = tightsGeometry->IsBuilt();
					}
					catch (IException&)
					{
						tightsGeometry->Clear();
					}
				}

				if (KindIncludesBodywear(kind))
				{
					cstr helpers = "";
					for (int32 i = 0; i < doll.skinFoldCount; i++)
					{
						if (Strings::EqI(doll.skinFolds[i].subModel.c_str(), doll.body.c_str())) { helpers = doll.skinFolds[i].helperBones.c_str(); break; }
					}
					try
					{
						bodywearGeometry->Build(src, helpers, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, bodywearSettings);
						builtBodywear = bodywearGeometry->IsBuilt();
					}
					catch (IException&)
					{
						bodywearGeometry->Clear();
					}
				}

				if (KindIncludesShirt(kind))
				{
					try
					{
						shirtGeometry->Build(src, shirtSettings);
						builtShirt = shirtGeometry->IsBuilt();
					}
					catch (IException&)
					{
						shirtGeometry->Clear();
					}
				}

				if (builtTights)
				{
					bool meshOn = builtBodywear && bodywearSettings.style == EBodywearStyle::Leotard && bodywearSettings.leotardMeshBodysuit;
					tightsGeometry->SetBodysuitThickness(meshOn ? clamp(bodywearSettings.meshBodysuitThicknessMm, 0.0f, 5.0f) * 0.001f : 0.0f);
				}
				ApparelProfileScope studioLayerPoseScope(EApparelProfileSlot::GenStudioLayerPose);

				if (kind == EGarmentStudioKind::Outfit && outfitLayering)
				{
					OutfitVisibility shown;
					shown.isShirtShown = builtShirt;
					shown.isTrousersShown = builtTrousers;
					shown.tucked = shirtSettings.tucked;

					if (builtTrousers)
					{
						outfitLayering->ApplySkinnedTrousersFlare(trousersGeometry, shown);
						trousersGeometry->Pose(*pose);
					}
					if (builtShirt)
					{
						outfitLayering->LayerWithTrousers(shirtGeometry, builtTrousers ? (const ISkinnedTrousersGeometry*)trousersGeometry : nullptr, shown);
						shirtGeometry->Pose(*pose);
						if (shirtGeometry->NeedsMeshRebuild())
						{
							shirtGeometry->MeshRebuilt();
							shirtGeometry->Pose(*pose);
						}
					}
					diagnostics.isTucked = builtShirt && builtTrousers && shirtSettings.tucked;
				}
				else
				{
					if (builtTrousers) trousersGeometry->Pose(*pose);
					if (builtShirt) shirtGeometry->Pose(*pose);
					if (builtTights) tightsGeometry->Pose(*pose);
					if (builtBodywear) bodywearGeometry->Pose(*pose);
				}

				if (builtTrousers)
				{
					diagnostics.waistHeight = trousersGeometry->WaistHeight();
				}
				if (builtTights)
				{
					diagnostics.waistHeight = tightsGeometry->WaistHeight();
				}
				if (builtBodywear)
				{
					diagnostics.waistHeight = bodywearGeometry->TopHeight();
				}

				// Gather front-face triangle records, diagnostics and bounding box for camera framing
				Vec3 bbMin{ 1.0e9f, 1.0e9f, 1.0e9f };
				Vec3 bbMax{ -1.0e9f, -1.0e9f, -1.0e9f };
				bool hasBounds = false;

				auto recordFrontTri = [&](cr_vec3 a, cr_vec3 b, cr_vec3 c, cr_vec3 na, cr_vec3 nb, cr_vec3 nc, EGarmentLayer layer, bool isShirt, int32 srcTriIdx)
				{
					// Skip intentionally collapsed tucked-clip triangles (all 3 corners identical)
					if (LengthSq(b - a) < 1.0e-12f && LengthSq(c - a) < 1.0e-12f) return;

					Vec3 rawFace = -Cross(b - a, c - a);
					float areaSq = LengthSq(rawFace);
					bool degen = areaSq < 1.0e-12f;
					Vec3 faceN = degen ? Vec3{ 0, 0, 1 } : rawFace * (1.0f / sqrtf(areaSq));
					Vec3 storedN = NormalizeOr(na + nb + nc, faceN);
					bool outward = !degen && (Dot(faceN, storedN) >= 0.0f);

					auto& ls = diagnostics.layers[(int32)layer];
					FrontTriRecord rec;
					rec.a = a;
					rec.b = b;
					rec.c = c;
					rec.faceNormal = faceN;
					rec.storedNormal = storedN;
					rec.layer = layer;
					rec.sourceTriangleIndex = srcTriIdx;
					rec.layerTriangleIndex = ls.triangleCount;
					rec.isOutwardWound = outward;
					rec.isDegenerate = degen;
					frontTriangles.push_back(rec);

					ls.triangleCount++;
					ls.vertexCount += 3;
					diagnostics.totalTriangles++;
					diagnostics.totalVertices += 3;
					if (IsTightsLayer(layer)) diagnostics.tightsTriangles++;
					if (IsBodywearLayer(layer)) diagnostics.bodywearTriangles++;
					else if (isShirt) diagnostics.shirtTriangles++;
					else diagnostics.trousersTriangles++;

					if (degen) { ls.degenerateCount++; diagnostics.degenerateCount++; }
					else if (outward) { ls.outwardWoundCount++; diagnostics.outwardWoundCount++; }
					else { ls.inwardWoundCount++; diagnostics.inwardWoundCount++; }

					const Vec3 pts[3] = { a, b, c };
					for (int32 k = 0; k < 3; k++)
					{
						bbMin.x = min(bbMin.x, pts[k].x); bbMin.y = min(bbMin.y, pts[k].y); bbMin.z = min(bbMin.z, pts[k].z);
						bbMax.x = max(bbMax.x, pts[k].x); bbMax.y = max(bbMax.y, pts[k].y); bbMax.z = max(bbMax.z, pts[k].z);
					}
					hasBounds = true;
				};

				if (builtShirt)
				{
					const Vec3* pos = nullptr;
					const Vec3* nrm = nullptr;
					int32 count = 0;
					shirtGeometry->GetDrawMesh(pos, nrm, count);
					std::vector<Vec2> uvs;
					std::vector<uint8> kinds;
					shirtGeometry->GetDrawAttributes(uvs, kinds);
					if (pos && nrm && count > 0 && kinds.size() == (size_t)count)
					{
						bool hasSpares = (kind == EGarmentStudioKind::Outfit && builtTrousers && shirtSettings.tucked && (count % 12) == 0);
						int32 half = hasSpares ? (count / 4) : (count / 2);
						auto scanRange = [&](int32 start, int32 end)
						{
							for (int32 i = start; i + 2 < end; i += 3)
							{
								EGarmentLayer layer = ShirtKindToLayer(kinds[(size_t)i]);
								recordFrontTri(pos[i], pos[i + 1], pos[i + 2], nrm[i], nrm[i + 1], nrm[i + 2], layer, true, (i - start) / 3);
							}
						};
						scanRange(0, half);
						if (hasSpares) scanRange(2 * half, 3 * half);
					}

					ShirtCloth cloth;
					if (shirtGeometry->GetClothData(cloth))
					{
						diagnostics.seamEdgeCount = cloth.seamEdgeCount;
						if (cloth.pinnedFlags && cloth.particleCount > 0)
						{
							int32 pinned = 0;
							for (int32 i = 0; i < cloth.particleCount; i++)
							{
								if (cloth.pinnedFlags[i]) pinned++;
							}
							diagnostics.pinnedParticleCount = pinned;
						}
					}
				}

				if (builtTrousers)
				{
					const Vec3* pos = nullptr;
					const Vec3* nrm = nullptr;
					int32 count = 0;
					trousersGeometry->GetDrawMesh(pos, nrm, count);
					if (pos && nrm && count > 0)
					{
						int32 half = count / 2;
						for (int32 i = 0; i + 2 < half; i += 3)
						{
							recordFrontTri(pos[i], pos[i + 1], pos[i + 2], nrm[i], nrm[i + 1], nrm[i + 2], EGarmentLayer::Trousers, false, i / 3);
						}
					}
				}

				if (builtTights)
				{
					const Vec3* pos = nullptr;
					const Vec3* nrm = nullptr;
					const Vec2* uvs = nullptr;
					const uint8* tLayers = nullptr;
					int32 count = 0;
					tightsGeometry->GetPosedDrawMesh(pos, nrm, uvs, tLayers, count);
					if (pos && nrm && tLayers && count > 0)
					{
						for (int32 i = 0; i + 2 < count; i += 3)
						{
							int32 ti = i / 3;
							recordFrontTri(pos[i], pos[i + 1], pos[i + 2], nrm[i], nrm[i + 1], nrm[i + 2], TightsLayerToGarmentLayer(tLayers[ti]), false, ti);
						}
					}
					bodyDirty = true;
				}

				if (builtBodywear)
				{
					const Vec3* pos = nullptr;
					const Vec3* nrm = nullptr;
					const Vec2* uvs = nullptr;
					const uint8* bLayers = nullptr;
					int32 count = 0;
					bodywearGeometry->GetPosedDrawMesh(pos, nrm, uvs, bLayers, count);
					if (pos && nrm && count > 0)
					{
						for (int32 i = 0; i + 2 < count; i += 3)
						{
							int32 ti = i / 3;
							recordFrontTri(pos[i], pos[i + 1], pos[i + 2], nrm[i], nrm[i + 1], nrm[i + 2], EGarmentLayer::BodywearFabric, false, ti);
						}
					}
					bodyDirty = true;
				}

				if (hasBounds)
				{
					diagnostics.focusCentre = (bbMin + bbMax) * 0.5f;
					diagnostics.focusRadius = max(0.25f, Length(bbMax - bbMin) * 0.5f);
				}
				else
				{
					diagnostics.focusCentre = Vec3{ 0, 0, kind == EGarmentStudioKind::Trousers ? 0.65f : 1.15f };
					diagnostics.focusRadius = 0.45f;
				}

				geometryDirty = false;
				meshesDirty = true;
			}

			void WriteLayerWireframe(EGarmentLayer layer, StudioDrawSink& sink) const
			{
				RGBAb col = LayerWireColour(layer);
				std::unordered_set<EdgeKey, EdgeKeyHash> seen;
				for (const auto& tri : frontTriangles)
				{
					if (tri.layer != layer) continue;
					const Vec3 pts[3] = { tri.a, tri.b, tri.c };
					for (int32 e = 0; e < 3; e++)
					{
						uint64 ka = QuantizedVertexKey(pts[e]);
						uint64 kb = QuantizedVertexKey(pts[(e + 1) % 3]);
						if (ka == kb) continue;
						EdgeKey ek{ min(ka, kb), max(ka, kb) };
						if (seen.insert(ek).second)
						{
							EmitRibbonSegment(sink, pts[e], pts[(e + 1) % 3], GARMENT_WIRE_HALF_WIDTH, col);
						}
					}
				}
			}

			void WriteWindingLayer(EGarmentLayer layer, StudioDrawSink& sink) const
			{
				for (const auto& tri : frontTriangles)
				{
					if (tri.layer != layer) continue;
					RGBAb frontCol = tri.isDegenerate ? WINDING_DEGEN_COLOUR : (tri.isOutwardWound ? WINDING_OUTWARD_COLOUR : WINDING_INWARD_COLOUR);
					GarmentMaterial fMat;
					fMat.colour = frontCol;
					fMat.gloss = 0.05f;
					GarmentMaterial bMat;
					bMat.colour = WINDING_BACK_COLOUR;
					bMat.gloss = 0.05f;

					auto mk = [](cr_vec3 p, cr_vec3 n, const GarmentMaterial& m)
					{
						GarmentDrawCorner c;
						c.position = p;
						c.normal = n;
						c.uv = Vec2{ 0, 0 };
						c.material = m;
						return c;
					};

					sink.AddTriangle(mk(tri.a, tri.storedNormal, fMat), mk(tri.b, tri.storedNormal, fMat), mk(tri.c, tri.storedNormal, fMat));
					sink.AddTriangle(mk(tri.a, -tri.storedNormal, bMat), mk(tri.c, -tri.storedNormal, bMat), mk(tri.b, -tri.storedNormal, bMat));
				}
			}

			void WriteSolidLayer(EGarmentLayer layer, StudioDrawSink& sink, bool tightsSheerShader) const
			{
				if (IsBodywearLayer(layer))
				{
					if (!bodywearGeometry || !bodywearGeometry->IsBuilt()) return;
					bodywearGeometry->WritePosedDrawCorners(bodywearSettings, tightsSheerShader, sink);
					return;
				}
				if (IsTightsLayer(layer))
				{
					if (!tightsGeometry || !tightsGeometry->IsBuilt()) return;
					struct LayerFilterSink final : IApparelDrawSink
					{
						StudioDrawSink& dst;
						const uint8* layers;
						EGarmentLayer target;
						int32 triIdx = 0;
						LayerFilterSink(StudioDrawSink& _dst, const uint8* _layers, EGarmentLayer _target) : dst(_dst), layers(_layers), target(_target) {}
						void AddTriangle(const GarmentDrawCorner& a, const GarmentDrawCorner& b, const GarmentDrawCorner& c) override
						{
							int32 idx = triIdx++;
							if (layers && TightsLayerToGarmentLayer(layers[idx]) == target)
							{
								dst.AddTriangle(a, b, c);
							}
						}
					};
					const Vec3* pos = nullptr; const Vec3* nrm = nullptr; const Vec2* uvs = nullptr; const uint8* tLayers = nullptr; int32 count = 0;
					tightsGeometry->GetPosedDrawMesh(pos, nrm, uvs, tLayers, count);
					LayerFilterSink filter(sink, tLayers, layer);
					tightsGeometry->WritePosedDrawCorners(tightsSettings, tightsSheerShader, filter);
					return;
				}

				if (layer == EGarmentLayer::Trousers)
				{
					if (trousersGeometry && trousersGeometry->IsBuilt())
					{
						trousersGeometry->WriteDrawCorners(trousersSettings, sink);
					}
					return;
				}

				if (!shirtGeometry || !shirtGeometry->IsBuilt()) return;
				const Vec3* pos = nullptr;
				const Vec3* nrm = nullptr;
				int32 count = 0;
				shirtGeometry->GetDrawMesh(pos, nrm, count);
				std::vector<Vec2> uvs;
				std::vector<uint8> kinds;
				shirtGeometry->GetDrawAttributes(uvs, kinds);
				if (!pos || !nrm || count <= 0 || uvs.size() != (size_t)count || kinds.size() != (size_t)count) return;

				// The same fabric as the locomotion shirt: the weave shader's flat colour, dyed by the vertex colour, else the wool texture, else a flat colour
				Graphics::MaterialVertexData shirtFabric = LoadShirtFabricMaterial(platform, shirtSettings.weave);
				shirtFabric.gloss = clamp(shirtSettings.gloss, 0.0f, 1.0f);
				GarmentMaterial baseMat;
				baseMat.colour = shirtFabric.colour;
				baseMat.gloss = shirtFabric.gloss;
				baseMat.keepsTextures = shirtFabric.txColourId != TextureSliceId(-1);
				GarmentMaterial parts[SHIRT_MATERIAL_KIND_COUNT];
				GetShirtPartMaterials(baseMat, shirtSettings, parts);
				bool hasSpares = (kind == EGarmentStudioKind::Outfit && trousersGeometry && trousersGeometry->IsBuilt() && shirtSettings.tucked && (count % 12) == 0);
				int32 nFrontTris = (hasSpares ? (count / 4) : (count / 2)) / 3;

				for (int32 i = 0; i + 2 < count; i += 3)
				{
					uint8 k = kinds[(size_t)i];
					if (ShirtKindToLayer(k) != layer) continue;
					GarmentMaterial mat = parts[k < SHIRT_MATERIAL_KIND_COUNT ? k : 0];
					if (nFrontTris > 0)
					{
						int32 triIdx = (i / 3) % nFrontTris;
						RGBAb paintedCol{ 255, 255, 255, 255 };
						if (shirtGeometry->TryGetPaintedTriangle(triIdx, OUT paintedCol))
						{
							mat.colour = paintedCol;
							mat.keepsTextures = false;
						}
					}
					GarmentDrawCorner c[3];
					for (int32 j = 0; j < 3; j++)
					{
						c[j].position = pos[i + j];
						c[j].normal = nrm[i + j];
						c[j].uv = uvs[(size_t)(i + j)];
						c[j].material = mat;
					}
					sink.AddTriangle(c[0], c[1], c[2]);
				}
			}

			void RebuildGarmentMeshes()
			{
				DestroyOverlaysAndLayers();
				if (!hasDoll)
				{
					meshesDirty = false;
					return;
				}

				auto& mb = platform.graphics.meshes;
				uint8 visibleMask[(int32)EGarmentLayer::Count] = { 0 };

				for (int32 i = 0; i < (int32)EGarmentLayer::Count; i++)
				{
					EGarmentLayer layer = (EGarmentLayer)i;
					if (!LayerBelongsToKind(kind, layer)) continue;
					EShoeLayerRenderMode mode = layerModes[i];
					if (mode == EShoeLayerRenderMode::Hidden) continue;
					visibleMask[i] = 1;

					char suffix[64];
					SafeFormat(suffix, "layer.%d", i);
					HString mName = MeshName(suffix);

					bool isSolidSheer = (IsTightsLayer(layer) || IsBodywearLayer(layer)) && mode != EShoeLayerRenderMode::Wireframe && !showWinding;
					bool tightsHasColour = false, tightsHasNormal = false;
					bool tightsSheerShader = isSolidSheer && QueryTightsShaderSupport(platform, doll, OUT tightsHasColour, OUT tightsHasNormal);

					bool isSolidShirt = KindIncludesShirt(kind) && !IsTightsLayer(layer) && !IsBodywearLayer(layer) && layer != EGarmentLayer::Trousers
						&& mode != EShoeLayerRenderMode::Wireframe && !showWinding;
					Graphics::MaterialVertexData shirtFabric;
					if (isSolidShirt)
					{
						shirtFabric = LoadShirtFabricMaterial(platform, shirtSettings.weave);
					}
					bool nudeBodysuit = IsBodywearLayer(layer) && bodywearGeometry && bodywearGeometry->IsBuilt() && bodywearGeometry->HasNudeBodysuit();
					int32 colourSlice = tightsHasColour && !nudeBodysuit ? 0 : -1;
					int32 normalSlice = tightsHasNormal && !nudeBodysuit ? 0 : -1;
					if (isSolidShirt && shirtFabric.txColourId != TextureSliceId(-1))
					{
						colourSlice = shirtFabric.txColourId.ToInt();
						normalSlice = shirtFabric.txNormalId.ToInt();
					}

					mb.Begin(to_fstring(mName));
					StudioDrawSink sink(mb, colourSlice, normalSlice, isSolidShirt);
					if (mode == EShoeLayerRenderMode::Wireframe)
					{
						WriteLayerWireframe(layer, sink);
					}
					else if (showWinding)
					{
						WriteWindingLayer(layer, sink);
					}
					else
					{
						WriteSolidLayer(layer, sink, tightsSheerShader);
					}
					mb.End(true, false);

					if (sink.triangleCount > 0)
					{
						if (tightsSheerShader)
						{
							ApplyTightsShaderSection(platform, doll, mName.c_str(), sink.triangleCount * 3, nudeBodysuit);
						}
						if (KindIncludesShirt(kind) && !IsTightsLayer(layer) && !IsBodywearLayer(layer) && layer != EGarmentLayer::Trousers)
						{
							// Locomotion binds the weave shader when the shirt has no fabric texture. The layer mesh is reused, so a wireframe or winding view puts the default shader back
							if (isSolidShirt && shirtFabric.txColourId == TextureSliceId(-1))
							{
								ApplyShirtWeaveShader(platform, mName.c_str(), shirtSettings.weave);
							}
							else
							{
								mb.SetSpecialAmbientShader(to_fstring(mName), "!shaders/compiled/object.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
							}
						}
						mb.SetShadowCasting(to_fstring(mName), mode == EShoeLayerRenderMode::Opaque);
						layerEntityIds[i] = CreateSimpleEntity(mName.c_str(), dollModel);
						auto body = API::ForIBodyComponent::Get(layerEntityIds[i]);
						if (body)
						{
							body->SetTransparency(mode == EShoeLayerRenderMode::Translucent ? TRANSLUCENT_TRANSPARENCY : 0.0f);
						}
						layerHasMesh[i] = true;
					}
				}

				if (KindIncludesBodywear(kind) && bodywearGeometry && bodywearGeometry->IsBuilt() && bodywearGeometry->SkinTrimCornerCount() > 0)
				{
					HString trimName = MeshName("bodywear.skintrim");
					mb.Begin(to_fstring(trimName));
					StudioDrawSink trimSink(mb, -1, -1, false);
					bodywearGeometry->WritePosedSkinTrimCorners(trimSink);
					mb.End(true, false);
					if (trimSink.triangleCount > 0)
					{
						ApplyBodySkinShaderSection(platform, doll, trimName.c_str(), trimSink.triangleCount * 3);
						mb.SetShadowCasting(to_fstring(trimName), true);
						skinTrimEntityId = CreateSimpleEntity(trimName.c_str(), dollModel);
						hasSkinTrimMesh = true;
					}
				}

				if (KindIncludesBodywear(kind) && bodywearGeometry && bodywearGeometry->IsBuilt() && bodywearGeometry->NeckTrimCornerCount() > 0)
				{
					HString neckName = MeshName("bodywear.necktrim");
					mb.Begin(to_fstring(neckName));
					StudioDrawSink neckSink(mb, -1, -1, false);
					bodywearGeometry->WritePosedNeckTrimCorners(neckSink);
					mb.End(true, false);
					if (neckSink.triangleCount > 0)
					{
						ApplyBodySkinShaderSection(platform, doll, neckName.c_str(), neckSink.triangleCount * 3);
						mb.SetShadowCasting(to_fstring(neckName), true);
						neckTrimEntityId = CreateSimpleEntity(neckName.c_str(), dollModel);
					}
				}

				if (showWireframeOverlay)
				{
					HString mName = MeshName("wire.overlay");
					mb.Begin(to_fstring(mName));
					StudioDrawSink sink(mb);
					for (int32 i = 0; i < (int32)EGarmentLayer::Count; i++)
					{
						if (!visibleMask[i] || layerModes[i] == EShoeLayerRenderMode::Wireframe) continue;
						WriteLayerWireframe((EGarmentLayer)i, sink);
					}
					mb.End(true, false);
					if (sink.triangleCount > 0)
					{
						mb.SetShadowCasting(to_fstring(mName), false);
						wireOverlayId = CreateSimpleEntity(mName.c_str(), dollModel);
						hasWireOverlayMesh = true;
					}
				}

				if (showNormals && !frontTriangles.empty())
				{
					HString mName = MeshName("normals");
					mb.Begin(to_fstring(mName));
					StudioDrawSink sink(mb);
					int32 visibleTris = 0;
					for (const auto& tri : frontTriangles)
					{
						if (visibleMask[(int32)tri.layer]) visibleTris++;
					}
					int32 stride = max(1, visibleTris / MAX_NORMAL_RIBBONS);
					int32 seenIdx = 0;
					for (const auto& tri : frontTriangles)
					{
						if (!visibleMask[(int32)tri.layer]) continue;
						if ((seenIdx++ % stride) != 0) continue;
						Vec3 centre = (tri.a + tri.b + tri.c) * (1.0f / 3.0f);
						EmitRibbonSegment(sink, centre, centre + tri.faceNormal * NORMAL_LENGTH, NORMAL_HALF_WIDTH, NORMAL_COLOUR);
					}
					mb.End(true, false);
					if (sink.triangleCount > 0)
					{
						mb.SetShadowCasting(to_fstring(mName), false);
						normalsId = CreateSimpleEntity(mName.c_str(), dollModel);
						hasNormalsMesh = true;
					}
				}

				if (showSeamsOverlay && KindIncludesShirt(kind) && shirtGeometry && shirtGeometry->IsBuilt())
				{
					ShirtCloth cloth;
					if (shirtGeometry->GetClothData(cloth) && cloth.particles && cloth.particleCount > 0)
					{
						HString mName = MeshName("seams");
						auto& rod = platform.tesselators.rod;
						mb.Begin(to_fstring(mName));
						SeamOverlaySink sink(rod, mb);
						DrawShirtOverlay(
							sink,
							cloth.particles,
							cloth.particleCount,
							cloth.triangles,
							cloth.triangleCount,
							cloth.pinnedFlags,
							cloth.trianglePanels,
							cloth.seamEdges,
							cloth.seamEdgeCount,
							nullptr, 0, nullptr, 0);
						int32 boningEdgeCount = 0;
						const int32* boningPairs = shirtGeometry->BoningSeamEdges(OUT boningEdgeCount);
						for (int32 bi = 0; bi < boningEdgeCount; bi++)
						{
							int32 ba = boningPairs[2 * bi + 0];
							int32 bb = boningPairs[2 * bi + 1];
							if (ba >= 0 && bb >= 0 && ba < cloth.particleCount && bb < cloth.particleCount)
							{
								sink.AddRod(cloth.particles[ba], cloth.particles[bb], 0.0022f, RGBAb(255, 210, 48, 0));
							}
						}
						rod.Clear();
						mb.End(true, false);
						if (sink.drawCount > 0)
						{
							mb.SetShadowCasting(to_fstring(mName), false);
							seamsId = CreateSimpleEntity(mName.c_str(), dollModel);
							hasSeamsMesh = true;
						}
					}
				}

				ApplyShirtLayerTransparency();
				meshesDirty = false;
			}

			void RebuildBodyDisplay()
			{
				if (!hasDoll) return;
				if ((KindIncludesTights(kind) || KindIncludesBodywear(kind)) && coveredBody)
				{
					DollDresserBinding binding;
					binding.owner = owner.c_str();
					binding.doll = &doll;
					binding.bodyId = bodyId;
					if (bodyMode == ELegDisplayMode::Opaque && KindIncludesTights(kind) && tightsGeometry && tightsGeometry->IsBuilt())
					{
						int32 covCount = 0;
						const uint8* cov = tightsGeometry->CoveredBodyTriangles(OUT covCount);
						coveredBody->Sync(binding, cov, covCount);
					}
					else if (bodyMode == ELegDisplayMode::Opaque && KindIncludesBodywear(kind) && bodywearGeometry && bodywearGeometry->IsBuilt())
					{
						int32 covCount = 0;
						const uint8* cov = bodywearGeometry->CoveredBodyTriangles(OUT covCount);
						coveredBody->Sync(binding, cov, covCount);
					}
					else
					{
						coveredBody->Restore(bodyId);
					}
				}
				auto body = API::ForIBodyComponent::Get(bodyId);
				if (body)
				{
					float t = 0.0f;
					if (bodyMode == ELegDisplayMode::Translucent) t = TRANSLUCENT_TRANSPARENCY;
					else if (bodyMode == ELegDisplayMode::TranslucentWire) t = BODY_TRANSLUCENT_WIRE_TRANSPARENCY;
					body->SetTransparency(t);
				}
				for (int32 i = 0; i < appendageCount; i++)
				{
					auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
					if (appendage)
					{
						float t = 0.0f;
						if (bodyMode == ELegDisplayMode::Translucent) t = TRANSLUCENT_TRANSPARENCY;
						else if (bodyMode == ELegDisplayMode::TranslucentWire) t = BODY_TRANSLUCENT_WIRE_TRANSPARENCY;
						appendage->SetTransparency(t);
					}
				}

				bool needWire = (bodyMode == ELegDisplayMode::Wireframe || bodyMode == ELegDisplayMode::TranslucentWire);
				if (needWire && !hasBodyWire)
				{
					auto skeleton = API::ForISkeletonComponent::Get(bodyId);
					auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
					auto* pose = skeleton ? skeleton->DollPose() : nullptr;
					if (subModel && pose)
					{
						HString mName = MeshName("body.wire");
						auto& mb = platform.graphics.meshes;
						mb.Begin(to_fstring(mName));
						StudioDrawSink sink(mb);
						WriteSubModelWireframe(*subModel, *pose, nullptr, 0, BODY_WIRE_HALF_WIDTH, BODY_WIRE_COLOUR, sink);
						for (int32 i = 0; i < appendageCount; i++)
						{
							auto appendageSkeleton = API::ForISkeletonComponent::Get(appendageIds[i]);
							auto* appendageModel = appendageSkeleton ? appendageSkeleton->DollSubModel() : nullptr;
							auto* appendagePose = appendageSkeleton ? appendageSkeleton->DollPose() : nullptr;
							if (appendageModel && appendagePose)
							{
								WriteSubModelWireframe(*appendageModel, *appendagePose, nullptr, 0, BODY_WIRE_HALF_WIDTH, BODY_WIRE_COLOUR, sink);
							}
						}
						mb.End(true, false);
						if (sink.triangleCount > 0)
						{
							mb.SetShadowCasting(to_fstring(mName), false);
							bodyWireId = CreateSimpleEntity(mName.c_str(), dollModel);
							hasBodyWire = true;
						}
					}
				}
				else if (!needWire && hasBodyWire)
				{
					DeprecateEntity(bodyWireId);
					hasBodyWire = false;
				}

				bodyDirty = false;
			}

			void EmitRodToMesh(IRodTesselator& rod, IMeshBuilder& mb, cr_m4x4 frame)
			{
				rod.TransformVertices(frame);
				VertexTriangle t;
				while (rod.PopNextTriangle(t))
				{
					mb.AddTriangleEx(t);
				}
			}

			void SetRodColour(IRodTesselator& rod, RGBAb colour)
			{
				auto material = MaterialVertexData::Untextured(colour, BONE_GLOSS);
				rod.SetMaterialBottom(material);
				rod.SetMaterialMiddle(material);
				rod.SetMaterialTop(material);
			}

			void RebuildBones()
			{
				DeprecateEntity(bonesId);
				hasBonesMesh = false;
				if (!hasDoll || !showBones)
				{
					bonesDirty = false;
					return;
				}

				auto skeleton = API::ForISkeletonComponent::Get(bodyId);
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!subModel || !pose)
				{
					bonesDirty = false;
					return;
				}

				auto bones = subModel->GetBoneArray();
				if (bones.nElements == 0)
				{
					bonesDirty = false;
					return;
				}

				HString mName = MeshName("bones");
				auto& rod = platform.tesselators.rod;
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(mName));

				int32 drawnSegments = 0;
				for (size_t i = 0; i < bones.nElements; i++)
				{
					int32 p = bones.data[i].parentBoneId;
					int32 c = (int32)i;
					if (p < 0 || p >= pose->BoneCount() || c >= pose->BoneCount()) continue;

					cstr bname = bones.data[i].boneName;
					if (bname && (Strings::FindSubstring(bname, "twist") || Strings::FindSubstring(bname, "corrective") || Strings::FindSubstring(bname, "bulge")))
					{
						continue;
					}

					Vec3 a = pose->GetBoneWorld(p).GetPosition();
					Vec3 b = pose->GetBoneWorld(c).GetPosition();
					Matrix4x4 frame;
					float length = 0.0f;
					if (!Maths::TryGetFrameAlong(a, b, 0.005f, frame, length)) continue;

					float radius = clamp(length * BONE_RADIUS_FRACTION, BONE_MIN_RADIUS, BONE_MAX_RADIUS);
					float ball = JOINT_RADIUS_FRACTION * radius;

					rod.Clear();
					rod.UseFaceNormals();
					rod.SetTubeCaps(false, false);
					rod.SetOrigin(Vec3{ 0, 0, 0 });
					SetRodColour(rod, BONE_COLOUR);
					rod.AddTube(Metres{ BONE_WIDEST_FRACTION * length }, Metres{ 0 }, Metres{ radius }, 4);
					rod.AddTube(Metres{ (1.0f - BONE_WIDEST_FRACTION) * length }, Metres{ radius }, Metres{ 0 }, 4);
					EmitRodToMesh(rod, mb, frame);

					rod.Clear();
					rod.UseSmoothNormals();
					SetRodColour(rod, JOINT_COLOUR);
					rod.SetOrigin(Vec3{ 0, 0, length - ball });
					rod.AddSphere(Metres{ ball }, 4, 6);
					EmitRodToMesh(rod, mb, frame);

					rod.Clear();
					rod.UseSmoothNormals();
					SetRodColour(rod, JOINT_COLOUR);
					rod.SetOrigin(Vec3{ 0, 0, -ball });
					rod.AddSphere(Metres{ ball }, 4, 6);
					EmitRodToMesh(rod, mb, frame);

					drawnSegments++;
				}
				rod.Clear();
				mb.End(true, false);

				if (drawnSegments > 0)
				{
					mb.SetShadowCasting(to_fstring(mName), false);
					bonesId = CreateSimpleEntity(mName.c_str(), dollModel);
					hasBonesMesh = true;
				}
				bonesDirty = false;
			}

			void RebuildHighlight()
			{
				DestroyHighlight();
				highlightDirty = false;
				if (!hasDoll || highlightedTriangle < 0 || highlightedTriangle >= (int32)frontTriangles.size()) return;

				const auto& tri = frontTriangles[(size_t)highlightedTriangle];
				if (layerModes[(int32)tri.layer] == EShoeLayerRenderMode::Hidden) return;

				HString mName = MeshName("highlight");
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(mName));
				StudioDrawSink sink(mb);

				const RGBAb outlineCol(255, 240, 40, 0);
				const RGBAb fillCol(255, 110, 20, 0);
				EmitTubeRibbon(sink, tri.a, tri.b, 0.0014f, outlineCol);
				EmitTubeRibbon(sink, tri.b, tri.c, 0.0014f, outlineCol);
				EmitTubeRibbon(sink, tri.c, tri.a, 0.0014f, outlineCol);

				GarmentMaterial fMat;
				fMat.colour = fillCol;
				fMat.gloss = 0.05f;
				auto mk = [&](cr_vec3 p, cr_vec3 n)
				{
					GarmentDrawCorner c;
					c.position = p;
					c.normal = n;
					c.uv = Vec2{ 0, 0 };
					c.material = fMat;
					return c;
				};
				Vec3 off = tri.faceNormal * 0.0006f;
				sink.AddTriangle(mk(tri.a + off, tri.faceNormal), mk(tri.b + off, tri.faceNormal), mk(tri.c + off, tri.faceNormal));
				sink.AddTriangle(mk(tri.a - off, -tri.faceNormal), mk(tri.c - off, -tri.faceNormal), mk(tri.b - off, -tri.faceNormal));

				mb.End(true, false);
				if (sink.triangleCount > 0)
				{
					mb.SetShadowCasting(to_fstring(mName), false);
					highlightId = CreateSimpleEntity(mName.c_str(), dollModel);
					hasHighlightMesh = true;
				}
			}

		public:
			GarmentStudioRenderer(Platform& _platform, EGarmentStudioKind _kind) : platform(_platform), kind(_kind)
			{
				char buf[64];
				SafeFormat(buf, "apparel.garmentstudio.%d", ++nextGarmentStudioNumber);
				owner = buf;
				for (int32 i = 0; i < (int32)EGarmentLayer::Count; i++)
				{
					layerModes[i] = EShoeLayerRenderMode::Opaque;
				}
				auto* gpuCloth = USE_GPU_DRAPE_SETTLE ? platform.graphics.renderer.GPUClothSolver() : nullptr;
				if (shirtGeometry) shirtGeometry->SetGPUSolver(gpuCloth);
				if (trousersGeometry) trousersGeometry->SetGPUSolver(gpuCloth);
				if (KindIncludesTights(kind) || KindIncludesBodywear(kind))
				{
					HString covName = MeshName("body.covered");
					coveredBody = CreateDressedCoveredBody(platform, covName.c_str());
				}
			}

			~GarmentStudioRenderer()
			{
				DestroyDollEntities();
			}

			EGarmentStudioKind Kind() const override { return kind; }

			void SetDoll(const DollDescription& _doll) override
			{
				doll = _doll;
				hasDollDesc = true;
				dollDirty = true;
			}

			void SetShirtSettings(const ShirtSettings& settings) override
			{
				shirtSettings = settings;
				if (KindIncludesShirt(kind)) geometryDirty = true;
			}

			void SetTrousersSettings(const TrousersSettings& settings) override
			{
				trousersSettings = settings;
				if (KindIncludesTrousers(kind)) geometryDirty = true;
			}

			void SetTightsSettings(const TightsSettings& settings) override
			{
				tightsSettings = settings;
				if (KindIncludesTights(kind)) geometryDirty = true;
			}

			void SetBodywearSettings(const BodywearSettings& settings) override
			{
				bodywearSettings = settings;
				if (KindIncludesBodywear(kind)) geometryDirty = true;
			}

			void SetLayerMode(EGarmentLayer layer, EShoeLayerRenderMode mode) override
			{
				int32 idx = (int32)layer;
				if (idx < 0 || idx >= (int32)EGarmentLayer::Count) return;
				if (layerModes[idx] != mode)
				{
					layerModes[idx] = mode;
					meshesDirty = true;
					highlightDirty = true;
				}
			}

			EShoeLayerRenderMode LayerMode(EGarmentLayer layer) const override
			{
				int32 idx = (int32)layer;
				if (idx < 0 || idx >= (int32)EGarmentLayer::Count) return EShoeLayerRenderMode::Opaque;
				return layerModes[idx];
			}

			void SetAllLayersMode(EShoeLayerRenderMode mode) override
			{
				for (int32 i = 0; i < (int32)EGarmentLayer::Count; i++)
				{
					if (!LayerBelongsToKind(kind, (EGarmentLayer)i)) continue;
					if (layerModes[i] != mode)
					{
						layerModes[i] = mode;
						meshesDirty = true;
						highlightDirty = true;
					}
				}
			}

			void SetBodyMode(ELegDisplayMode mode) override
			{
				if (bodyMode != mode)
				{
					bodyMode = mode;
					bodyDirty = true;
				}
			}

			ELegDisplayMode BodyMode() const override { return bodyMode; }

			void SetShowBones(bool show) override
			{
				if (showBones != show)
				{
					showBones = show;
					bonesDirty = true;
				}
			}

			bool ShowBones() const override { return showBones; }

			void SetShowNormals(bool show) override
			{
				if (showNormals != show)
				{
					showNormals = show;
					meshesDirty = true;
				}
			}

			bool ShowNormals() const override { return showNormals; }

			void SetShowWinding(bool show) override
			{
				if (showWinding != show)
				{
					showWinding = show;
					meshesDirty = true;
				}
			}

			bool ShowWinding() const override { return showWinding; }

			void SetShowWireframeOverlay(bool show) override
			{
				if (showWireframeOverlay != show)
				{
					showWireframeOverlay = show;
					meshesDirty = true;
				}
			}

			bool ShowWireframeOverlay() const override { return showWireframeOverlay; }

			void SetShowSeamsOverlay(bool show) override
			{
				if (showSeamsOverlay != show)
				{
					showSeamsOverlay = show;
					meshesDirty = true;
				}
			}

			bool ShowSeamsOverlay() const override { return showSeamsOverlay; }

			void RebuildIfDirty() override
			{
				bool anyDirty = dollDirty || geometryDirty || meshesDirty || bodyDirty || bonesDirty || highlightDirty;
				if (!anyDirty) return;
				ApparelGenerationRunScope studioRunScope;
				ApparelProfileScope studioScope(EApparelProfileSlot::GenStudio);
				ApparelProfilePhase studioPhase;
				if (dollDirty)
				{
					dollDirty = false;
					BuildDoll();
				}
				studioPhase.Next(EApparelProfileSlot::GenStudioDoll);
				if (geometryDirty)
				{
					RebuildGarmentGeometry();
				}
				studioPhase.Next(EApparelProfileSlot::GenStudioGeometry);
				if (meshesDirty)
				{
					RebuildGarmentMeshes();
				}
				studioPhase.Next(EApparelProfileSlot::GenStudioMeshes);
				if (bodyDirty)
				{
					RebuildBodyDisplay();
				}
				studioPhase.Next(EApparelProfileSlot::GenStudioBody);
				if (bonesDirty)
				{
					RebuildBones();
				}
				studioPhase.Next(EApparelProfileSlot::GenStudioBones);
				if (highlightDirty)
				{
					RebuildHighlight();
				}
				studioPhase.Next(EApparelProfileSlot::GenStudioHighlight);
			}

			void AddToScene(ISceneBuilder& sb) const override
			{
				if (!hasDoll) return;
				bool showBody = (bodyMode == ELegDisplayMode::Opaque || bodyMode == ELegDisplayMode::Translucent || bodyMode == ELegDisplayMode::TranslucentWire);
				if (showBody && bodyId) sb.AddDynamicObject(bodyId);
				if (bodyMode == ELegDisplayMode::Opaque && hasSkinTrimMesh && skinTrimEntityId) sb.AddDynamicObject(skinTrimEntityId);
				if (bodyMode == ELegDisplayMode::Opaque && neckTrimEntityId) sb.AddDynamicObject(neckTrimEntityId);
				if (showBody)
				{
					for (int32 i = 0; i < appendageCount; i++)
					{
						if (appendageIds[i]) sb.AddDynamicObject(appendageIds[i]);
					}
				}
				if (hasBodyWire && bodyWireId) sb.AddDynamicObject(bodyWireId);
				if (hasBonesMesh && bonesId) sb.AddDynamicObject(bonesId);
				for (int32 i = 0; i < (int32)EGarmentLayer::Count; i++)
				{
					if (layerHasMesh[i] && layerEntityIds[i]) sb.AddDynamicObject(layerEntityIds[i]);
				}
				if (hasWireOverlayMesh && wireOverlayId) sb.AddDynamicObject(wireOverlayId);
				if (hasNormalsMesh && normalsId) sb.AddDynamicObject(normalsId);
				if (hasSeamsMesh && seamsId) sb.AddDynamicObject(seamsId);
				if (hasHighlightMesh && highlightId) sb.AddDynamicObject(highlightId);
			}

			void GetDiagnostics(OUT GarmentMeshDiagnostics& outDiag) const override
			{
				outDiag = diagnostics;
			}

			void PickGarmentTriangle(cr_vec3 worldRayOrigin, cr_vec3 worldRayDir, OUT GarmentTrianglePick& pick) const override
			{
				pick = GarmentTrianglePick();
				if (!hasDoll || frontTriangles.empty()) return;

				Matrix4x4 invModel = InvertMatrix(dollModel);
				Vec3 localOrig = TransformPosition(invModel, worldRayOrigin);
				Vec3 localDir = NormalizeOr(TransformDirection(invModel, worldRayDir), Vec3{ 1, 0, 0 });

				float bestT = 1.0e30f;
				int32 bestIdx = -1;
				for (size_t i = 0; i < frontTriangles.size(); i++)
				{
					const auto& tri = frontTriangles[i];
					if (layerModes[(int32)tri.layer] == EShoeLayerRenderMode::Hidden) continue;
					float t = 0.0f;
					if (IntersectRayTriangle(localOrig, localDir, tri.a, tri.b, tri.c, OUT t) && t < bestT)
					{
						bestT = t;
						bestIdx = (int32)i;
					}
				}

				if (bestIdx < 0) return;

				const auto& hit = frontTriangles[(size_t)bestIdx];
				pick.hit = true;
				pick.triangleIndex = bestIdx;
				pick.sourceTriangleIndex = hit.sourceTriangleIndex;
				pick.layerTriangleIndex = hit.layerTriangleIndex;
				pick.layer = hit.layer;
				pick.isOutwardWound = hit.isOutwardWound;
				pick.isDegenerate = hit.isDegenerate;
				pick.vertices[0] = TransformPosition(dollModel, hit.a);
				pick.vertices[1] = TransformPosition(dollModel, hit.b);
				pick.vertices[2] = TransformPosition(dollModel, hit.c);
				pick.hitPoint = TransformPosition(dollModel, localOrig + localDir * bestT);
				pick.faceNormal = NormalizeOr(TransformDirection(dollModel, hit.faceNormal), Vec3{ 0, 0, 1 });
				pick.storedNormal = NormalizeOr(TransformDirection(dollModel, hit.storedNormal), Vec3{ 0, 0, 1 });
				pick.distance = Length(pick.hitPoint - worldRayOrigin);
			}

			void SetHighlightedTriangle(int32 triangleIndex) override
			{
				highlightedTriangle = triangleIndex;
				highlightDirty = true;
			}

			void ClearHighlightedTriangle() override
			{
				if (highlightedTriangle >= 0 || hasHighlightMesh)
				{
					highlightedTriangle = -1;
					highlightDirty = true;
				}
			}

			void SetPaintedTriangles(EGarmentPaintTarget target, const TriangleColourOverride* overrides, int32 count) override
			{
				if (target == EGarmentPaintTarget::Shirt && shirtGeometry)
				{
					shirtGeometry->SetPaintedTriangles(overrides, count);
					if (KindIncludesShirt(kind)) meshesDirty = true;
				}
				else if (target == EGarmentPaintTarget::Trousers && trousersGeometry)
				{
					trousersGeometry->SetPaintedTriangles(overrides, count);
					if (KindIncludesTrousers(kind)) meshesDirty = true;
				}
				else if (target == EGarmentPaintTarget::Tights && tightsGeometry)
				{
					tightsGeometry->SetPaintedTriangles(overrides, count);
					if (KindIncludesTights(kind)) meshesDirty = true;
				}
				else if (target == EGarmentPaintTarget::Bodywear && bodywearGeometry)
				{
					bodywearGeometry->SetPaintedTriangles(overrides, count);
					if (KindIncludesBodywear(kind)) meshesDirty = true;
				}
			}

			int32 CollectTightsPaintFillTriangles(int32 seedTriangle, EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const override
			{
				if (!tightsGeometry || !tightsGeometry->IsBuilt()) return 0;
				return tightsGeometry->CollectPaintFillTriangles(seedTriangle, fillMode, outTriangles, maxOut);
			}

			int32 CollectBodywearPaintFillTriangles(int32 seedTriangle, EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const override
			{
				if (!bodywearGeometry || !bodywearGeometry->IsBuilt()) return 0;
				return bodywearGeometry->CollectPaintFillTriangles(seedTriangle, fillMode, outTriangles, maxOut);
			}

			void GetFocusRegion(OUT Vec3& outCentre, OUT float& outRadius) const override
			{
				outCentre = TransformPosition(dollModel, diagnostics.focusCentre);
				outRadius = diagnostics.focusRadius;
			}

			bool TryGetShirtSkinLinks(OUT Apparel::SkinLinks& links) override
			{
				links = Apparel::SkinLinks();
				if (!hasDoll || !KindIncludesShirt(kind) || !shirtGeometry || !shirtGeometry->IsBuilt()) return false;
				auto skeleton = API::ForISkeletonComponent::Get(bodyId);
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!pose) return false;
				shirtGeometry->UpdateSkinLinks(*pose);
				links = shirtGeometry->GetSkinLinkData();
				return links.linkCount > 0;
			}

			Matrix4x4 DollModelMatrix() const override
			{
				return dollModel;
			}

			void SetShirtLayersSeeThrough(bool isSeeThrough) override
			{
				shirtLayersSeeThrough = isSeeThrough;
				ApplyShirtLayerTransparency();
			}

			void ApplyShirtLayerTransparency()
			{
				for (int32 i = (int32)EGarmentLayer::Bodice; i <= (int32)EGarmentLayer::Collar; i++)
				{
					if (!layerHasMesh[i] || !layerEntityIds[i]) continue;
					auto body = API::ForIBodyComponent::Get(layerEntityIds[i]);
					if (!body) continue;
					float own = layerModes[i] == EShoeLayerRenderMode::Translucent ? TRANSLUCENT_TRANSPARENCY : 0.0f;
					body->SetTransparency(shirtLayersSeeThrough ? max(own, SHIRT_LINK_SEE_THROUGH) : own);
				}
			}

			bool HasDoll() const override { return hasDoll; }

			void Clear() override
			{
				DestroyDollEntities();
			}

			void Free() override { delete this; }
		};
	}

	cstr GarmentStudioKindName(EGarmentStudioKind kind)
	{
		switch (kind)
		{
		case EGarmentStudioKind::Shirt:    return "Shirt Design";
		case EGarmentStudioKind::Trousers: return "Trousers Design";
		case EGarmentStudioKind::Outfit:   return "Shirt & Trousers Design";
		case EGarmentStudioKind::Tights:   return "Tights Design";
		case EGarmentStudioKind::Bodywear: return "Bodywear Design";
		default:                           return "Garment Design";
		}
	}

	cstr GarmentLayerName(EGarmentLayer layer)
	{
		switch (layer)
		{
		case EGarmentLayer::Bodice:   return "Bodice";
		case EGarmentLayer::Sleeves:  return "Sleeves";
		case EGarmentLayer::Cuffs:    return "Cuffs";
		case EGarmentLayer::Collar:   return "Collar";
		case EGarmentLayer::Trousers:        return "Trousers";
		case EGarmentLayer::TightsWaistband: return "Waistband";
		case EGarmentLayer::TightsBrief:     return "Brief / Pelvis";
		case EGarmentLayer::TightsLegs:      return "Legs";
		case EGarmentLayer::BodywearFabric:  return "Bodywear";
		default:                      return "Unknown";
		}
	}

	IGarmentStudioRenderer* CreateGarmentStudioRenderer(Platform& platform, EGarmentStudioKind kind)
	{
		return new GarmentStudioRenderer(platform, kind);
	}
}
