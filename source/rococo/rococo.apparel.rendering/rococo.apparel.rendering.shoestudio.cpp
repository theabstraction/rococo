// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Shoe Design Studio renderer (rococo.apparel.rendering.dll):
// Owns the lower-leg-only doll body (everything above the knee collapsed via BuildCoveredBodySkin), the lower-leg wireframe and inner bone visualizer
// (reusing IBody::SetTransparency and IRodTesselator from the locomotion view), per-layer shoe meshes (Opaque / Translucent / Wireframe / Hidden),
// and the mesh, normal and triangle-winding inspection overlays. Keeps rococo.animatrix a thin GUI/camera shell.

#include "rococo.apparel.rendering.internal.h"
#include <rococo.apparel.materials.h>
#include <rococo.apparel.profile.h>
#include <rococo.apparel.covered.h>
#include <rococo.apparel.footwear.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.strings.h>
#include <rococo.dolls.skinning.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Components;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;

namespace Rococo::Apparel
{
	namespace
	{
		constexpr float TRANSLUCENT_TRANSPARENCY = 0.55f;
		constexpr float LEG_TRANSLUCENT_WIRE_TRANSPARENCY = 0.65f;
		constexpr float SHOE_WIRE_HALF_WIDTH = 0.00045f;
		constexpr float LEG_WIRE_HALF_WIDTH = 0.00035f;
		constexpr float NORMAL_LENGTH = 0.011f;
		constexpr float NORMAL_HALF_WIDTH = 0.00035f;

		// Inner bone visualizer constants, matching animatrix.stage.cpp
		constexpr float BONE_RADIUS_FRACTION = 0.10f;
		constexpr float BONE_MIN_RADIUS = 0.004f;
		constexpr float BONE_MAX_RADIUS = 0.014f;
		constexpr float BONE_WIDEST_FRACTION = 0.2f;
		constexpr float JOINT_RADIUS_FRACTION = 1.15f;
		constexpr float BONE_GLOSS = 0.15f;
		const RGBAb BONE_COLOUR(220, 200, 140, 0);
		const RGBAb JOINT_COLOUR(235, 130, 50, 0);
		const RGBAb LEG_WIRE_COLOUR(185, 210, 235, 0);

		// Distinct wireframe colour per shoe layer so overlapping layers are easy to tell apart
		RGBAb LayerWireColour(EShoeLayer layer)
		{
			switch (layer)
			{
			case EShoeLayer::Sole:         return RGBAb(235, 180, 90, 0);
			case EShoeLayer::UpperOuter:   return RGBAb(90, 220, 130, 0);
			case EShoeLayer::UpperInner:   return RGBAb(110, 165, 245, 0);
			case EShoeLayer::RimCaps:      return RGBAb(245, 110, 190, 0);
			case EShoeLayer::CollarRim:    return RGBAb(245, 230, 90, 0);
			case EShoeLayer::QuarterWalls: return RGBAb(240, 125, 80, 0);
			default:                       return RGBAb(220, 220, 220, 0);
			}
		}

		struct StudioDrawSink final : IApparelDrawSink
		{
			IMeshBuilder& mb;
			int32 triangleCount = 0;

			explicit StudioDrawSink(IMeshBuilder& _mb) : mb(_mb) {}

			void AddTriangle(const GarmentDrawCorner& a, const GarmentDrawCorner& b, const GarmentDrawCorner& c) override
			{
				auto toVert = [](const GarmentDrawCorner& src)
				{
					ObjectVertex v{};
					v.position = src.position;
					v.normal = src.normal;
					v.uv = src.uv;
					v.material = MaterialVertexData::Untextured(src.material.colour, src.material.gloss);
					return v;
				};
				mb.AddTriangleEx(VertexTriangle{ toVert(a), toVert(b), toVert(c) });
				triangleCount++;
			}
		};

		int32 nextStudioNumber = 0;

		class ShoeStudioRenderer final : public IShoeStudioRenderer
		{
			Platform& platform;
			HString owner;

			DollDescription doll;
			bool hasDollDesc = false;
			bool dollDirty = false;

			ShoeSettings shoeSettings;
			bool shoeGeometryDirty = false;
			bool shoeMeshesDirty = false;
			bool legDirty = false;
			bool bonesDirty = false;

			EShoeLayerRenderMode layerModes[(int32)EShoeLayer::Count];
			ELegDisplayMode legMode = ELegDisplayMode::Opaque;
			bool showBones = false;
			bool showNormals = false;
			bool showWinding = false;
			bool showWireframeOverlay = false;
			Degrees footBend{ 0 };
			bool footPoseDirty = false;

			bool hasDoll = false;
			ROID bodyId;
			AutoFree<IDressedCoveredBody> coveredBody;
			std::vector<uint8> aboveKneeMask;

			ROID legWireId;
			bool hasLegWire = false;

			ROID bonesId;
			bool hasBonesMesh = false;

			AutoFree<IShoeGeometry> shoeGeometry = CreateShoeGeometry();
			ShoeMeshDiagnostics diagnostics;
			float bindHeelLift = 0.0f;

			ROID layerEntityIds[(int32)EShoeLayer::Count];
			bool layerHasMesh[(int32)EShoeLayer::Count] = { false };

			ROID normalsId;
			bool hasNormalsMesh = false;

			ROID wireOverlayId;
			bool hasWireOverlayMesh = false;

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

			void DestroyOverlaysAndLayers()
			{
				for (int32 i = 0; i < (int32)EShoeLayer::Count; i++)
				{
					DeprecateEntity(layerEntityIds[i]);
					layerHasMesh[i] = false;
				}
				DeprecateEntity(normalsId);
				hasNormalsMesh = false;
				DeprecateEntity(wireOverlayId);
				hasWireOverlayMesh = false;
			}

			void DestroyDollEntities()
			{
				DestroyOverlaysAndLayers();
				DestroyHighlight();
				highlightedTriangle = -1;
				DeprecateEntity(legWireId);
				hasLegWire = false;
				DeprecateEntity(bonesId);
				hasBonesMesh = false;
				if (coveredBody) { coveredBody->Restore(bodyId); coveredBody->Reset(); }
				DeprecateEntity(bodyId);
				aboveKneeMask.clear();
				if (shoeGeometry) shoeGeometry->Clear();
				diagnostics = ShoeMeshDiagnostics();
				bindHeelLift = 0.0f;
				hasDoll = false;
			}

			void UpdateDollModelMatrix()
			{
				float lift = shoeGeometry && shoeGeometry->IsBuilt() ? shoeGeometry->SoleLift() + bindHeelLift : 0.0f;
				dollModel = Maths::GetHeadingMatrix(doll.modelForward, Degrees{ 0 }, Vec3{ 0, 0, lift });

				auto syncModel = [&](ROID id)
				{
					if (!id || !platform.world.ECS.IsActive(id)) return;
					auto b = API::ForIBodyComponent::Get(id);
					if (b) b->SetModelMatrix(dollModel);
				};

				syncModel(bodyId);
				syncModel(legWireId);
				syncModel(bonesId);
				syncModel(normalsId);
				syncModel(wireOverlayId);
				for (int32 i = 0; i < (int32)EShoeLayer::Count; i++)
				{
					syncModel(layerEntityIds[i]);
				}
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
					Throw(0, "ShoeStudioRenderer: the body %s has no skeleton", doll.body.c_str());
				}
				skeleton->MarkPaletteStale();

				// Compute above-knee mask so only the lower legs beneath the knees are shown
				if (subModel->GetLODCount() > 0)
				{
					auto& lod = subModel->Lod(0);
					int32 totalTris = 0;
					for (int32 s = 0; s < lod.GetSectionCount(); s++) totalTris += (int32)lod.GetSection(s).GetTriangleArray().nElements;
					aboveKneeMask.assign((size_t)max(totalTris, 0), 0);
					if (totalTris > 0)
					{
						ComputeBodyTrianglesAboveKnee(*subModel, *pose, doll.leftLeg.c_str(), doll.rightLeg.c_str(), -1, aboveKneeMask.data(), totalTris);
					}
				}

				DollDresserBinding binding;
				binding.doll = &doll;
				binding.bodyId = bodyId;
				binding.owner = owner.c_str();
				coveredBody->Sync(binding, aboveKneeMask.empty() ? nullptr : aboveKneeMask.data(), (int32)aboveKneeMask.size());

				hasDoll = true;
				shoeGeometryDirty = true;
				legDirty = true;
				bonesDirty = true;
			}

			// The studio legs are drawn from a mesh skinned on the CPU by the posed skeleton, so they follow the heel pitch and the foot bend
			void BakePosedBody()
			{
				if (!hasDoll || !coveredBody) return;
				DollDresserBinding binding;
				binding.doll = &doll;
				binding.bodyId = bodyId;
				binding.owner = owner.c_str();
				coveredBody->BakePosedBody(binding, aboveKneeMask.empty() ? nullptr : aboveKneeMask.data(), (int32)aboveKneeMask.size());
			}

			void BuildShoeGeometry()
			{
				if (!hasDoll) return;
				auto skeleton = API::ForISkeletonComponent::Get(bodyId);
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!subModel || !pose) return;

				DollApparelSource src;
				src.body = subModel;
				src.pose = pose;
				src.leftLeg = doll.leftLeg.c_str();
				src.rightLeg = doll.rightLeg.c_str();
				src.modelForward = doll.modelForward;
				src.capsules = doll.capsules;
				src.capsuleCount = doll.capsuleCount;

				pose->ClearIKCorrections();
				shoeGeometry->Build(src, shoeSettings);

				shoeGeometryDirty = false;
				ApplyFootPose();
			}

			// Poses the feet for the heel and the foot bend, then the shoes, the leg wireframe, the bones and the highlight from that pose
			void ApplyFootPose()
			{
				footPoseDirty = false;
				if (!hasDoll || !shoeGeometry || !shoeGeometry->IsBuilt()) return;
				auto skeleton = API::ForISkeletonComponent::Get(bodyId);
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!pose) return;

				pose->ClearIKCorrections();
				bindHeelLift = shoeGeometry->PoseBindFeetForHeel(*pose);
				shoeGeometry->MoveLegsToHeeledFeet(*pose);
				shoeGeometry->BendFeetAtAnkle(*pose, footBend);
				shoeGeometry->SeatHeeledToes(*pose);
				skeleton->MarkPaletteStale();
				shoeGeometry->Pose(*pose);
				BakePosedBody();
				shoeGeometry->GetDiagnostics(OUT diagnostics);
				UpdateDollModelMatrix();

				shoeMeshesDirty = true;
				// The leg wireframe and the bones are meshes posed on the CPU, so they are made again from the bent pose
				DeprecateEntity(legWireId);
				hasLegWire = false;
				legDirty = true;
				bonesDirty = true;
				highlightDirty = true;
			}

			void RebuildShoeMeshes()
			{
				DestroyOverlaysAndLayers();
				if (!hasDoll || !shoeGeometry || !shoeGeometry->IsBuilt()) return;

				auto& mb = platform.graphics.meshes;
				uint8 visibleMask[(int32)EShoeLayer::Count] = { 0 };

				for (int32 i = 0; i < (int32)EShoeLayer::Count; i++)
				{
					EShoeLayer layer = (EShoeLayer)i;
					EShoeLayerRenderMode mode = layerModes[i];
					if (mode == EShoeLayerRenderMode::Hidden) continue;
					visibleMask[i] = 1;

					char suffix[64];
					SafeFormat(suffix, "layer.%d", i);
					HString mName = MeshName(suffix);

					mb.Begin(to_fstring(mName));
					StudioDrawSink sink(mb);
					if (mode == EShoeLayerRenderMode::Wireframe)
					{
						shoeGeometry->WriteLayerWireframe(layer, SHOE_WIRE_HALF_WIDTH, LayerWireColour(layer), sink);
					}
					else
					{
						shoeGeometry->WriteLayerDrawCorners(layer, shoeSettings, showWinding, sink);
					}
					mb.End(true, false);

					if (sink.triangleCount > 0)
					{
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

				if (showWireframeOverlay)
				{
					HString mName = MeshName("wire.overlay");
					mb.Begin(to_fstring(mName));
					StudioDrawSink sink(mb);
					for (int32 i = 0; i < (int32)EShoeLayer::Count; i++)
					{
						if (!visibleMask[i] || layerModes[i] == EShoeLayerRenderMode::Wireframe) continue;
						shoeGeometry->WriteLayerWireframe((EShoeLayer)i, SHOE_WIRE_HALF_WIDTH, LayerWireColour((EShoeLayer)i), sink);
					}
					mb.End(true, false);
					if (sink.triangleCount > 0)
					{
						mb.SetShadowCasting(to_fstring(mName), false);
						wireOverlayId = CreateSimpleEntity(mName.c_str(), dollModel);
						hasWireOverlayMesh = true;
					}
				}

				if (showNormals)
				{
					HString mName = MeshName("normals");
					mb.Begin(to_fstring(mName));
					StudioDrawSink sink(mb);
					shoeGeometry->WriteNormalsOverlay(visibleMask, NORMAL_LENGTH, NORMAL_HALF_WIDTH, sink);
					mb.End(true, false);
					if (sink.triangleCount > 0)
					{
						mb.SetShadowCasting(to_fstring(mName), false);
						normalsId = CreateSimpleEntity(mName.c_str(), dollModel);
						hasNormalsMesh = true;
					}
				}

				shoeMeshesDirty = false;
			}

			void RebuildLegDisplay()
			{
				if (!hasDoll) return;
				auto body = API::ForIBodyComponent::Get(bodyId);
				if (body)
				{
					float t = 0.0f;
					if (legMode == ELegDisplayMode::Translucent) t = TRANSLUCENT_TRANSPARENCY;
					else if (legMode == ELegDisplayMode::TranslucentWire) t = LEG_TRANSLUCENT_WIRE_TRANSPARENCY;
					body->SetTransparency(t);
				}

				bool needWire = (legMode == ELegDisplayMode::Wireframe || legMode == ELegDisplayMode::TranslucentWire);
				if (needWire && !hasLegWire)
				{
					auto skeleton = API::ForISkeletonComponent::Get(bodyId);
					auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
					auto* pose = skeleton ? skeleton->DollPose() : nullptr;
					if (subModel && pose)
					{
						HString mName = MeshName("leg.wire");
						auto& mb = platform.graphics.meshes;
						mb.Begin(to_fstring(mName));
						StudioDrawSink sink(mb);
						WriteSubModelWireframe(*subModel, *pose, aboveKneeMask.empty() ? nullptr : aboveKneeMask.data(), (int32)aboveKneeMask.size(), LEG_WIRE_HALF_WIDTH, LEG_WIRE_COLOUR, sink);
						mb.End(true, false);
						if (sink.triangleCount > 0)
						{
							mb.SetShadowCasting(to_fstring(mName), false);
							legWireId = CreateSimpleEntity(mName.c_str(), dollModel);
							hasLegWire = true;
						}
					}
				}
				else if (!needWire && hasLegWire)
				{
					DeprecateEntity(legWireId);
					hasLegWire = false;
				}

				legDirty = false;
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

				int32 count = GatherLowerLegBonePairs(*subModel, doll.leftLeg.c_str(), doll.rightLeg.c_str(), -1, nullptr, nullptr, 0);
				if (count <= 0)
				{
					bonesDirty = false;
					return;
				}

				std::vector<int32> childBones((size_t)count);
				std::vector<int32> parentBones((size_t)count);
				GatherLowerLegBonePairs(*subModel, doll.leftLeg.c_str(), doll.rightLeg.c_str(), -1, childBones.data(), parentBones.data(), count);

				HString mName = MeshName("bones");
				auto& rod = platform.tesselators.rod;
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(mName));

				int32 drawnSegments = 0;
				for (int32 i = 0; i < count; i++)
				{
					int32 p = parentBones[(size_t)i];
					int32 c = childBones[(size_t)i];
					if (p < 0 || p >= pose->BoneCount() || c < 0 || c >= pose->BoneCount()) continue;

					Vec3 a = pose->GetBoneWorld(p).GetPosition();
					Vec3 b = pose->GetBoneWorld(c).GetPosition();
					Matrix4x4 frame;
					float length = 0;
					if (!Maths::TryGetFrameAlong(a, b, 0.004f, frame, length)) continue;

					float radius = clamp(BONE_RADIUS_FRACTION * length, BONE_MIN_RADIUS, BONE_MAX_RADIUS);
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

		public:
			explicit ShoeStudioRenderer(Platform& _platform) : platform(_platform)
			{
				char buf[64];
				SafeFormat(buf, "apparel.shoestudio.%d", ++nextStudioNumber);
				owner = buf;
				coveredBody = CreateDressedCoveredBody(platform, MeshName("covered.body").c_str());
				for (int32 i = 0; i < (int32)EShoeLayer::Count; i++)
				{
					layerModes[i] = EShoeLayerRenderMode::Opaque;
				}
			}

			~ShoeStudioRenderer()
			{
				DestroyDollEntities();
			}

			void SetDoll(const DollDescription& _doll) override
			{
				doll = _doll;
				hasDollDesc = true;
				dollDirty = true;
			}

			void SetShoeSettings(const ShoeSettings& settings) override
			{
				shoeSettings = settings;
				shoeGeometryDirty = true;
			}

			void SetLayerMode(EShoeLayer layer, EShoeLayerRenderMode mode) override
			{
				int32 idx = (int32)layer;
				if (idx < 0 || idx >= (int32)EShoeLayer::Count) return;
				if (layerModes[idx] != mode)
				{
					layerModes[idx] = mode;
					shoeMeshesDirty = true;
				}
			}

			EShoeLayerRenderMode LayerMode(EShoeLayer layer) const override
			{
				int32 idx = (int32)layer;
				if (idx < 0 || idx >= (int32)EShoeLayer::Count) return EShoeLayerRenderMode::Opaque;
				return layerModes[idx];
			}

			void SetAllLayersMode(EShoeLayerRenderMode mode) override
			{
				for (int32 i = 0; i < (int32)EShoeLayer::Count; i++)
				{
					if (layerModes[i] != mode)
					{
						layerModes[i] = mode;
						shoeMeshesDirty = true;
					}
				}
			}

			void SetLegMode(ELegDisplayMode mode) override
			{
				if (legMode != mode)
				{
					legMode = mode;
					legDirty = true;
				}
			}

			ELegDisplayMode LegMode() const override { return legMode; }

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
					shoeMeshesDirty = true;
				}
			}

			bool ShowNormals() const override { return showNormals; }

			void SetShowWinding(bool show) override
			{
				if (showWinding != show)
				{
					showWinding = show;
					shoeMeshesDirty = true;
				}
			}

			bool ShowWinding() const override { return showWinding; }

			void SetShowWireframeOverlay(bool show) override
			{
				if (showWireframeOverlay != show)
				{
					showWireframeOverlay = show;
					shoeMeshesDirty = true;
				}
			}

			bool ShowWireframeOverlay() const override { return showWireframeOverlay; }

			void SetFootBend(Degrees bend) override
			{
				if (footBend.degrees != bend.degrees)
				{
					footBend = bend;
					footPoseDirty = true;
				}
			}

			Degrees FootBend() const override { return footBend; }

			// A double-sided ribbon along a segment, as a square tube, so the outline of the highlighted triangle shows from every angle
			static void EmitHighlightRibbon(StudioDrawSink& sink, cr_vec3 a, cr_vec3 b, float halfWidth, RGBAb colour)
			{
				Vec3 d = b - a;
				float len = Length(d);
				if (len < 1.0e-7f) return;
				Vec3 dir = d / len;
				Vec3 ref = fabsf(dir.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
				Vec3 u = NormalizeOr(Cross(dir, ref), Vec3{ 0, 1, 0 }) * halfWidth;
				Vec3 v = NormalizeOr(Cross(dir, u), Vec3{ 0, 0, 1 }) * halfWidth;
				GarmentMaterial mat;
				mat.colour = colour;
				mat.gloss = 0.0f;
				mat.keepsTextures = false;
				auto corner = [&](cr_vec3 q, cr_vec3 nrm)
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
					Vec3 o0 = offsets[k], o1 = offsets[(k + 1) % 4];
					Vec3 nrm = NormalizeOr(o0 + o1, Vec3{ 0, 0, 1 });
					sink.AddTriangle(corner(a + o0, nrm), corner(b + o0, nrm), corner(b + o1, nrm));
					sink.AddTriangle(corner(a + o0, nrm), corner(b + o1, nrm), corner(a + o1, nrm));
				}
			}

			void DestroyHighlight()
			{
				DeprecateEntity(highlightId);
				hasHighlightMesh = false;
			}

			void RebuildHighlight()
			{
				DestroyHighlight();
				highlightDirty = false;
				if (!hasDoll || highlightedTriangle < 0 || !shoeGeometry || !shoeGeometry->IsBuilt()) return;
				const Vec3* pos = nullptr;
				const Vec3* nrm = nullptr;
				int32 count = 0;
				shoeGeometry->GetDrawMesh(OUT pos, OUT nrm, OUT count);
				size_t i = (size_t)highlightedTriangle * 3;
				if (!pos || i + 2 >= (size_t)count) { highlightedTriangle = -1; return; }
				Vec3 a = pos[i], b = pos[i + 1], c = pos[i + 2];
				Vec3 face = NormalizeOr(Cross(b - a, c - a), Vec3{ 0, 0, 1 });

				HString mName = MeshName("pick.highlight");
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(mName));
				StudioDrawSink sink(mb);
				// The fill, a little off both sides of the triangle, in bright magenta
				GarmentMaterial fill;
				fill.colour = RGBAb(255, 40, 220, 0);
				fill.gloss = 0.0f;
				fill.keepsTextures = false;
				auto corner = [&](cr_vec3 q, cr_vec3 n)
				{
					GarmentDrawCorner g;
					g.position = q;
					g.normal = n;
					g.uv = Vec2{ 0, 0 };
					g.material = fill;
					return g;
				};
				for (int32 side = 0; side < 2; side++)
				{
					Vec3 off = face * (side == 0 ? 0.0003f : -0.0003f);
					sink.AddTriangle(corner(a + off, face), corner(b + off, face), corner(c + off, face));
					sink.AddTriangle(corner(a + off, -face), corner(c + off, -face), corner(b + off, -face));
				}
				RGBAb outline(255, 250, 120, 0);
				EmitHighlightRibbon(sink, a, b, 0.0006f, outline);
				EmitHighlightRibbon(sink, b, c, 0.0006f, outline);
				EmitHighlightRibbon(sink, c, a, 0.0006f, outline);
				mb.End(true, false);
				if (sink.triangleCount > 0)
				{
					mb.SetShadowCasting(to_fstring(mName), false);
					highlightId = CreateSimpleEntity(mName.c_str(), dollModel);
					hasHighlightMesh = true;
				}
			}

			void PickShoeTriangle(cr_vec3 worldRayOrigin, cr_vec3 worldRayDir, OUT ShoeTrianglePick& pick) const override
			{
				pick = ShoeTrianglePick();
				if (!hasDoll || !shoeGeometry || !shoeGeometry->IsBuilt()) return;
				// Into the doll model space, where the shoe meshes are posed
				Matrix4x4 toModel = InvertMatrix(dollModel);
				Vec3 origin = TransformPosition(toModel, worldRayOrigin);
				Vec3 dir = TransformDirection(toModel, worldRayDir);
				shoeGeometry->PickTriangle(origin, dir, layerModes, OUT pick);
				if (pick.hit)
				{
					// Back to world space, where the ray came from
					pick.hitPoint = TransformPosition(dollModel, pick.hitPoint);
					for (auto& v : pick.vertices) v = TransformPosition(dollModel, v);
					pick.faceNormal = NormalizeOr(TransformDirection(dollModel, pick.faceNormal), pick.faceNormal);
					pick.storedNormal = NormalizeOr(TransformDirection(dollModel, pick.storedNormal), pick.storedNormal);
				}
			}

			void SetHighlightedTriangle(int32 triangleIndex) override
			{
				if (highlightedTriangle == triangleIndex) return;
				highlightedTriangle = triangleIndex;
				highlightDirty = true;
			}

			void ClearHighlightedTriangle() override
			{
				SetHighlightedTriangle(-1);
			}

			void RebuildIfDirty() override
			{
				bool anyDirty = dollDirty || (hasDoll && (shoeGeometryDirty || footPoseDirty || shoeMeshesDirty || legDirty || bonesDirty || highlightDirty));
				if (!anyDirty) return;
				ApparelGenerationRunScope shoeStudioRunScope;
				ApparelProfileScope shoeStudioScope(EApparelProfileSlot::GenShoeStudio);
				ApparelProfilePhase shoeStudioPhase;
				if (dollDirty)
				{
					dollDirty = false;
					BuildDoll();
				}
				shoeStudioPhase.Next(EApparelProfileSlot::GenShoeStudioDoll);
				if (!hasDoll) return;
				if (shoeGeometryDirty) BuildShoeGeometry();
				shoeStudioPhase.Next(EApparelProfileSlot::GenShoeStudioGeometry);
				if (footPoseDirty) ApplyFootPose();
				shoeStudioPhase.Next(EApparelProfileSlot::GenShoeStudioFootPose);
				if (shoeMeshesDirty) { RebuildShoeMeshes(); highlightDirty = true; }
				shoeStudioPhase.Next(EApparelProfileSlot::GenShoeStudioMeshes);
				if (legDirty) RebuildLegDisplay();
				shoeStudioPhase.Next(EApparelProfileSlot::GenShoeStudioLeg);
				if (bonesDirty) RebuildBones();
				if (highlightDirty) RebuildHighlight();
				shoeStudioPhase.Next(EApparelProfileSlot::GenShoeStudioBones);
			}

			void AddToScene(Graphics::ISceneBuilder& sb) const override
			{
				if (!hasDoll) return;
				bool showBody = (legMode == ELegDisplayMode::Opaque || legMode == ELegDisplayMode::Translucent || legMode == ELegDisplayMode::TranslucentWire);
				if (showBody && bodyId) sb.AddDynamicObject(bodyId);
				if (hasLegWire && legWireId) sb.AddDynamicObject(legWireId);
				if (hasBonesMesh && bonesId) sb.AddDynamicObject(bonesId);
				for (int32 i = 0; i < (int32)EShoeLayer::Count; i++)
				{
					if (layerHasMesh[i] && layerEntityIds[i]) sb.AddDynamicObject(layerEntityIds[i]);
				}
				if (hasWireOverlayMesh && wireOverlayId) sb.AddDynamicObject(wireOverlayId);
				if (hasNormalsMesh && normalsId) sb.AddDynamicObject(normalsId);
				if (hasHighlightMesh && highlightId) sb.AddDynamicObject(highlightId);
			}

			void GetDiagnostics(OUT ShoeMeshDiagnostics& outDiag) const override
			{
				outDiag = diagnostics;
			}

			void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) override
			{
				if (shoeGeometry) shoeGeometry->SetPaintedTriangles(overrides, count);
				shoeMeshesDirty = true;
			}

			int32 CollectPaintFillTriangles(int32 seedTriangle, EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const override
			{
				return (shoeGeometry && shoeGeometry->IsBuilt()) ? shoeGeometry->CollectPaintFillTriangles(seedTriangle, fillMode, outTriangles, maxOut) : 0;
			}

			void GetFocusFoot(OUT Vec3& outCentre, OUT float& outLength) const override
			{
				if (diagnostics.leftFootLength > 0.01f)
				{
					outCentre = TransformPosition(dollModel, diagnostics.leftFootCentre);
					outLength = diagnostics.leftFootLength;
				}
				else
				{
					outCentre = Vec3{ 0, 0.1f, 0.06f };
					outLength = 0.24f;
				}
			}

			float SoleLift() const override
			{
				return shoeGeometry && shoeGeometry->IsBuilt() ? shoeGeometry->SoleLift() + bindHeelLift : 0.0f;
			}

			bool HasDoll() const override { return hasDoll; }

			void Clear() override
			{
				DestroyDollEntities();
			}

			void Free() override { delete this; }
		};
	}

	cstr LegDisplayModeName(ELegDisplayMode mode)
	{
		switch (mode)
		{
		case ELegDisplayMode::Opaque: return "Opaque";
		case ELegDisplayMode::Translucent: return "Translucent";
		case ELegDisplayMode::TranslucentWire: return "Trans+Wire";
		case ELegDisplayMode::Wireframe: return "Wireframe";
		case ELegDisplayMode::Hidden: return "Hidden";
		default: return "Unknown";
		}
	}

	IShoeStudioRenderer* CreateShoeStudioRenderer(Platform& platform)
	{
		return new ShoeStudioRenderer(platform);
	}
}
