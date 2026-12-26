// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Thin Garment Design stage shell for rococo.animatrix (Shirt, Trousers, and Shirt & Trousers Outfit):
// free WASD + mouse-look camera around the garment, studio floor and lighting, delegating all body display,
// inner bones, per-layer garment meshes, picking and inspection overlays to Apparel::IGarmentStudioRenderer.

#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.apparel.rendering.h>
#include <rococo.maths.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.strings.h>
#include <components/rococo.components.body.h>

using namespace Rococo;
using namespace Rococo::Components;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;

namespace Rococo::Animatrix
{
	namespace
	{
		constexpr float FLOOR_HALF_SPAN = 1.8f;
		constexpr float DRAG_DEGREES_PER_PIXEL = 0.30f;
		constexpr float FREE_PITCH_LIMIT = 85.0f;
		constexpr float ZOOM_STEP_METRES = 0.08f;
		constexpr float CAMERA_NEAR_PLANE = 0.02f;
		constexpr float CAMERA_FAR_PLANE = 100.0f;

		cstr FloorMeshName(Apparel::EGarmentStudioKind kind)
		{
			switch (kind)
			{
			case Apparel::EGarmentStudioKind::Shirt:    return "animatrix.shirt.stage.floor";
			case Apparel::EGarmentStudioKind::Trousers: return "animatrix.trousers.stage.floor";
			case Apparel::EGarmentStudioKind::Tights:   return "animatrix.tights.stage.floor";
			case Apparel::EGarmentStudioKind::Bodywear: return "animatrix.bodywear.stage.floor";
			default:                                    return "animatrix.outfit.stage.floor";
			}
		}

		class GarmentStage final : public IGarmentStage
		{
			Platform& platform;
			Apparel::EGarmentStudioKind kind;
			AnimatrixConfig config;
			AutoFree<Apparel::IGarmentStudioRenderer> studio;
			ShirtSettings shirtSettings;
			TrousersSettings trousersSettings;
			TightsSettings tightsSettings;
			BodywearSettings bodywearSettings;
			bool isActive = false;

			ROID floorId;
			Vec3 focusPoint{ 0, 0, 1.0f };
			Vec3 cameraEye{ 1.1f, 0.7f, 1.25f };
			Degrees viewYaw{ -145.0f };
			Degrees viewPitch{ -12.0f };
			bool isViewPlaced = false;

			Apparel::GarmentTrianglePick picked;
			bool isShirtShown = true;
			Apparel::EShoeLayerRenderMode shirtModesBeforeHiding[4] = { Apparel::EShoeLayerRenderMode::Opaque, Apparel::EShoeLayerRenderMode::Opaque, Apparel::EShoeLayerRenderMode::Opaque, Apparel::EShoeLayerRenderMode::Opaque };
			int32 skinLinkDebug = 0; // The skin link debug draw of this screen's shirt: 0 off, 1 all links, 2 seams and suspect links
			ROID skinLinkId;
			HString skinLinkMesh;

			Vec3 ViewForward() const
			{
				return Maths::Kinematics::GetDirectionInFrame(viewYaw.ToRadians(), viewPitch.ToRadians(), Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 });
			}

			void BuildFloorMesh()
			{
				cstr meshName = FloorMeshName(kind);
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(meshName));

				const int32 cells = 12;
				float step = (2.0f * FLOOR_HALF_SPAN) / (float)cells;
				for (int32 ix = 0; ix < cells; ix++)
				{
					for (int32 iy = 0; iy < cells; iy++)
					{
						float x0 = -FLOOR_HALF_SPAN + ix * step;
						float y0 = -FLOOR_HALF_SPAN + iy * step;
						float x1 = x0 + step;
						float y1 = y0 + step;
						bool dark = ((ix + iy) & 1) == 0;
						RGBAb col = dark ? RGBAb(46, 50, 58, 0) : RGBAb(56, 61, 70, 0);
						auto mat = MaterialVertexData::Untextured(col, 0.08f);
						auto mk = [&](float x, float y)
						{
							ObjectVertex v{};
							v.position = Vec3{ x, y, 0.0f };
							v.normal = Vec3{ 0, 0, 1 };
							v.uv = Vec2{ 0, 0 };
							v.material = mat;
							return v;
						};
						ObjectVertex a = mk(x0, y0), b = mk(x1, y0), c = mk(x1, y1), d = mk(x0, y1);
						mb.AddTriangleEx(VertexTriangle{ a, c, b });
						mb.AddTriangleEx(VertexTriangle{ a, d, c });
					}
				}
				mb.End(true, false);
				mb.SetShadowCasting(to_fstring(meshName), false);
			}

			void DestroyFloor()
			{
				if (floorId && platform.world.ECS.IsActive(floorId))
				{
					platform.world.ECS.Deprecate(floorId);
				}
				floorId = ROID();
			}

			void PlaceDefaultView()
			{
				float radius = 0.45f;
				studio->GetFocusRegion(OUT focusPoint, OUT radius);
				float d = max(1.1f, radius * 2.8f);
				Radians yaw = (26_degrees).ToRadians();
				Radians pitch = (10_degrees).ToRadians();
				cameraEye = focusPoint + Vec3{ d * Cos(pitch) * Cos(yaw), d * Cos(pitch) * Sin(yaw), d * Sin(pitch) };
				Radians lookYaw{ 0 };
				Radians lookPitch{ 0 };
				Maths::Kinematics::GetYawPitchInFrame(focusPoint - cameraEye, Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 }, OUT lookYaw, OUT lookPitch);
				viewYaw = Maths::WrapToFullTurn(Degrees(lookYaw));
				viewPitch = Degrees{ clamp(Degrees(lookPitch).degrees, -FREE_PITCH_LIMIT, FREE_PITCH_LIMIT) };
				isViewPlaced = true;
			}

			void UpdateCamera()
			{
				if (!isViewPlaced) PlaceDefaultView();
				Vec3 forward = ViewForward();
				Vec3 right = NormalizeOr(Cross(forward, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
				Vec3 up = Cross(right, forward);
				Vec3 back = -forward;

				Matrix4x4 rotation = Matrix4x4::Identity();
				rotation.row0 = Vec4{ right.x, up.x, back.x, 0 };
				rotation.row1 = Vec4{ right.y, up.y, back.y, 0 };
				rotation.row2 = Vec4{ right.z, up.z, back.z, 0 };

				Quat q;
				Matrix4x4::GetRotationQuat(rotation, q);

				auto& camera = platform.graphics.camera;
				camera.SetRHProjection(config.stage.cameraFov, CAMERA_NEAR_PLANE, CAMERA_FAR_PLANE);
				camera.SetPosition(cameraEye);
				camera.SetOrientation(q);
			}

			void SetLights()
			{
				auto& sb = platform.graphics.scene.Builder();
				sb.ClearLights();
				sb.SetClearColour(0.05f, 0.06f, 0.08f, 1.0f);

				auto& li = config.lighting;
				auto placeLight = [&](Degrees az, Degrees el, float dist)
				{
					Radians a = az.ToRadians(), e = el.ToRadians();
					return focusPoint + Vec3{ dist * Cos(e) * Cos(a), dist * Cos(e) * Sin(a), dist * Sin(e) };
				};

				LightSpec key{};
				key.position = placeLight(li.keyAzimuth, li.keyElevation, 3.6f);
				key.direction = NormalizeOr(focusPoint - key.position, Vec3{ 0, 0, -1 });
				key.fov = 45_degrees;
				key.diffuse = RGBA(li.keyIntensity, li.keyIntensity * 0.95f, li.keyIntensity * 0.88f, 1.0f);
				key.ambience = RGBA(0.55f, 0.58f, 0.65f, 0.5f);
				key.cutoffAngle = 40_degrees;
				key.cutoffPower = 8.0f;
				key.attenuation = -0.4f;
				key.nearPlane = Metres{ 0.3f };
				key.farPlane = Metres{ 12.0f };
				key.fogConstant = -0.02f;
				key.shadowFudge = 1.0f;

				bool isKeyOn = li.keyIntensity > 0;
				sb.SetLight(key, 0);
				sb.SetLightPriority(0, 100);
				sb.SetLightShadows(0, isKeyOn);
				sb.SetLightEnabled(0, isKeyOn);

				auto spot = [&](int32 slot, Degrees az, Degrees el, float dist, RGBA tint, float intensity, int32 priority)
				{
					SpotlightSpec spec{};
					spec.position = placeLight(az, el, dist);
					spec.direction = focusPoint - spec.position;
					spec.colour = tint;
					spec.intensity = intensity;
					spec.range = 10.0f;
					spec.attenuation = 0.02f;
					spec.innerAngle = 32_degrees;
					spec.outerAngle = 58_degrees;
					spec.priority = priority;
					spec.castsShadows = false;
					sb.SetSpotlight(spec, slot);
					sb.SetLightEnabled(slot, intensity > 0);
				};

				spot(1, Degrees{ -(li.keyAzimuth.degrees + 20.0f) }, 16_degrees, 3.2f, RGBA(0.75f, 0.84f, 1.0f, 1.0f), max(li.fillIntensity, 0.8f), 50);
				spot(2, Degrees{ -145.0f }, 30_degrees, 3.2f, RGBA(1.0f, 0.96f, 0.92f, 1.0f), max(li.rimIntensity, 0.7f), 40);
			}

			void DestroySkinLinks()
			{
				SkinLinks::DestroyMesh(platform, skinLinkId);
			}

			// Rebuilds the rods of the skin links from the shirt as it is now, or removes them when the draw is off or the shirt is hidden
			void UpdateSkinLinks()
			{
				bool show = skinLinkDebug != 0 && isShirtShown;
				studio->SetShirtLayersSeeThrough(show);
				Apparel::SkinLinks links;
				if (!show || !studio->TryGetShirtSkinLinks(OUT links))
				{
					DestroySkinLinks();
					return;
				}
				if (skinLinkMesh.length() == 0)
				{
					Strings::Format(skinLinkMesh, "%s.skinlinks", FloorMeshName(kind));
				}
				SkinLinks::BuildMesh(platform, skinLinkMesh.c_str(), (ESkinLinkDebug)skinLinkDebug, links.links, links.linkCount, links.clothPositions, links.clothCount, links.bodyPositions, links.bodyCount, links.bodyTriangles, links.bodyTriangleCount, skinLinkId);
				auto linkBody = API::ForIBodyComponent::Get(skinLinkId);
				if (linkBody)
				{
					linkBody->SetModelMatrix(studio->DollModelMatrix());
					linkBody->SetScale(Vec3{ 1, 1, 1 });
				}
			}

			void RebuildSceneList()
			{
				auto& sb = platform.graphics.scene.Builder();
				sb.Clear();
				if (floorId) sb.AddStatics(floorId);
				studio->AddToScene(sb);
				if (skinLinkId) sb.AddDynamicObject(skinLinkId);
			}

			void SyncAndRebuild()
			{
				if (!isActive) return;
				studio->RebuildIfDirty();
				UpdateSkinLinks();
				RebuildSceneList();
			}

		public:
			GarmentStage(Platform& _platform, Apparel::EGarmentStudioKind _kind)
				: platform(_platform), kind(_kind), studio(Apparel::CreateGarmentStudioRenderer(_platform, _kind))
			{
			}

			~GarmentStage()
			{
				Deactivate();
			}

			Apparel::EGarmentStudioKind Kind() const override { return kind; }

			void Build(const AnimatrixConfig& _config) override
			{
				config = _config;
				Apparel::DollDescription desc;
				ToDollDescription(config.doll, desc);
				ClearPick();
				studio->SetDoll(desc);
				studio->SetShirtSettings(shirtSettings);
				studio->SetTrousersSettings(trousersSettings);
				studio->SetTightsSettings(tightsSettings);
				studio->SetBodywearSettings(bodywearSettings);
				if (isActive)
				{
					SyncAndRebuild();
					PlaceDefaultView();
					SetLights();
					UpdateCamera();
				}
			}

			void Activate() override
			{
				DestroyFloor();
				isActive = true;

				BuildFloorMesh();
				floorId = platform.world.ECS.NewROID();
				auto floorBody = API::ForIBodyComponent::Add(floorId);
				floorBody->SetModelMatrix(Matrix4x4::Identity());
				floorBody->SetMeshByName(to_fstring(FloorMeshName(kind)));

				Apparel::DollDescription desc;
				ToDollDescription(config.doll, desc);
				studio->SetDoll(desc);
				studio->SetShirtSettings(shirtSettings);
				studio->SetTrousersSettings(trousersSettings);
				studio->SetTightsSettings(tightsSettings);
				studio->SetBodywearSettings(bodywearSettings);
				studio->RebuildIfDirty();
				UpdateSkinLinks();

				RebuildSceneList();
				PlaceDefaultView();
				SetLights();
				UpdateCamera();
			}

			void Deactivate() override
			{
				if (!isActive) return;
				studio->Clear();
				DestroySkinLinks();
				picked = Apparel::GarmentTrianglePick();
				DestroyFloor();
				isActive = false;
				isViewPlaced = false;
			}

			bool IsActive() const override { return isActive; }

			void Update(Seconds dt) override
			{
				UNUSED(dt);
				if (!isActive) return;
				UpdateCamera();
			}

			void SetShirtSettings(const ShirtSettings& settings) override
			{
				ClearPick();
				shirtSettings = settings;
				studio->SetShirtSettings(settings);
				SyncAndRebuild();
			}

			void SetTrousersSettings(const TrousersSettings& settings) override
			{
				ClearPick();
				trousersSettings = settings;
				studio->SetTrousersSettings(settings);
				SyncAndRebuild();
			}

			void SetTightsSettings(const TightsSettings& settings) override
			{
				ClearPick();
				tightsSettings = settings;
				studio->SetTightsSettings(settings);
				SyncAndRebuild();
			}

			void SetBodywearSettings(const BodywearSettings& settings) override
			{
				ClearPick();
				bodywearSettings = settings;
				studio->SetBodywearSettings(settings);
				SyncAndRebuild();
			}

			void OnDollMorphed() override
			{
				Apparel::DollDescription desc;
				ToDollDescription(config.doll, desc);
				ClearPick();
				studio->SetDoll(desc);
				if (isActive) SyncAndRebuild();
			}

			void CycleLayerMode(Apparel::EGarmentLayer layer) override
			{
				int32 next = ((int32)studio->LayerMode(layer) + 1) % 4;
				studio->SetLayerMode(layer, (Apparel::EShoeLayerRenderMode)next);
				SyncAndRebuild();
			}

			void SetAllLayersMode(Apparel::EShoeLayerRenderMode mode) override
			{
				studio->SetAllLayersMode(mode);
				SyncAndRebuild();
			}

			void SetShirtShown(bool isShown) override
			{
				if (isShirtShown == isShown) return;
				isShirtShown = isShown;
				for (int32 i = (int32)Apparel::EGarmentLayer::Bodice; i <= (int32)Apparel::EGarmentLayer::Collar; i++)
				{
					auto layer = (Apparel::EGarmentLayer)i;
					if (!isShown)
					{
						shirtModesBeforeHiding[i] = studio->LayerMode(layer);
						studio->SetLayerMode(layer, Apparel::EShoeLayerRenderMode::Hidden);
					}
					else
					{
						studio->SetLayerMode(layer, shirtModesBeforeHiding[i]);
					}
				}
				ClearPick();
				SyncAndRebuild();
			}

			void SetSkinLinkDebug(int32 mode) override
			{
				int32 next = clamp(mode, 0, 2);
				if (next == skinLinkDebug) return;
				skinLinkDebug = next;
				// As on the track, turning the links on shows the shirt if it was hidden
				if (skinLinkDebug != 0 && !isShirtShown)
				{
					SetShirtShown(true);
				}
				SyncAndRebuild();
			}

			void SetBodyMode(Apparel::ELegDisplayMode mode) override
			{
				studio->SetBodyMode(mode);
				SyncAndRebuild();
			}

			void SetShowBones(bool show) override
			{
				studio->SetShowBones(show);
				SyncAndRebuild();
			}

			void SetShowNormals(bool show) override
			{
				studio->SetShowNormals(show);
				SyncAndRebuild();
			}

			void SetShowWinding(bool show) override
			{
				studio->SetShowWinding(show);
				SyncAndRebuild();
			}

			void SetShowWireframeOverlay(bool show) override
			{
				studio->SetShowWireframeOverlay(show);
				SyncAndRebuild();
			}

			void SetShowSeamsOverlay(bool show) override
			{
				studio->SetShowSeamsOverlay(show);
				SyncAndRebuild();
			}

			void ResetView() override
			{
				PlaceDefaultView();
				if (isActive) UpdateCamera();
			}

			void MoveView(float forward, float right, float up, float metresPerSecond, float realSeconds) override
			{
				if (!isActive || realSeconds <= 0) return;
				Vec3 look = ViewForward();
				Vec3 side = NormalizeOr(Cross(look, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
				Vec3 step = look * forward + side * right + Vec3{ 0, 0, up };
				float len = Length(step);
				if (len > 1.0f) step = step * (1.0f / len);
				cameraEye = cameraEye + step * (metresPerSecond * realSeconds);
				UpdateCamera();
			}

			void DragView(int32 dx, int32 dy) override
			{
				if (!isActive) return;
				viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees - dx * DRAG_DEGREES_PER_PIXEL });
				viewPitch = Degrees{ clamp(viewPitch.degrees - dy * DRAG_DEGREES_PER_PIXEL, -FREE_PITCH_LIMIT, FREE_PITCH_LIMIT) };
				UpdateCamera();
			}

			void RotateViewBy(Degrees yaw) override
			{
				if (!isActive) return;
				viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees + yaw.degrees });
				UpdateCamera();
			}

			void ZoomBy(int32 clicks) override
			{
				if (!isActive || clicks == 0) return;
				cameraEye = cameraEye + ViewForward() * (clicks * ZOOM_STEP_METRES);
				UpdateCamera();
			}

			bool PickRay(cr_vec3 worldRayOrigin, cr_vec3 worldRayDir, OUT Apparel::GarmentTrianglePick& pick) override
			{
				pick = Apparel::GarmentTrianglePick();
				if (!isActive) return false;
				studio->RebuildIfDirty();
				studio->PickGarmentTriangle(worldRayOrigin, worldRayDir, OUT pick);
				picked = pick;
				if (pick.hit) studio->SetHighlightedTriangle(pick.triangleIndex);
				else studio->ClearHighlightedTriangle();
				SyncAndRebuild();
				return pick.hit;
			}

			bool ClickAt(Vec2i cursor) override
			{
				if (!isActive) return false;
				GuiMetrics metrics;
				platform.graphics.renderer.GetGuiMetrics(metrics);
				if (metrics.screenSpan.x <= 0 || metrics.screenSpan.y <= 0) return false;
				UpdateCamera();
				Vec2 frustum;
				frustum.x = 2.0f * (cursor.x + 0.5f) / (float)metrics.screenSpan.x - 1.0f;
				frustum.y = 1.0f - 2.0f * (cursor.y + 0.5f) / (float)metrics.screenSpan.y;
				auto& camera = platform.graphics.camera;
				Vec3 eye{ 0, 0, 0 };
				Vec3 dir{ 1, 0, 0 };
				camera.GetPosition(OUT eye);
				camera.GetPixelDirection(frustum, OUT dir);
				Apparel::GarmentTrianglePick pick;
				return PickRay(eye, dir, OUT pick);
			}

			bool PickAt(Vec2i cursor, OUT Apparel::GarmentTrianglePick& pick) override
			{
				pick = Apparel::GarmentTrianglePick();
				if (!isActive) return false;
				GuiMetrics metrics;
				platform.graphics.renderer.GetGuiMetrics(metrics);
				if (metrics.screenSpan.x <= 0 || metrics.screenSpan.y <= 0) return false;
				UpdateCamera();
				Vec2 frustum;
				frustum.x = 2.0f * (cursor.x + 0.5f) / (float)metrics.screenSpan.x - 1.0f;
				frustum.y = 1.0f - 2.0f * (cursor.y + 0.5f) / (float)metrics.screenSpan.y;
				auto& camera = platform.graphics.camera;
				Vec3 eye{ 0, 0, 0 };
				Vec3 dir{ 1, 0, 0 };
				camera.GetPosition(OUT eye);
				camera.GetPixelDirection(frustum, OUT dir);
				studio->PickGarmentTriangle(eye, dir, OUT pick);
				return pick.hit;
			}

			void ClearPick() override
			{
				picked = Apparel::GarmentTrianglePick();
				studio->ClearHighlightedTriangle();
				SyncAndRebuild();
			}

			int32 CollectTightsPaintFillTriangles(int32 seedTriangle, Apparel::EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const override
			{
				return studio ? studio->CollectTightsPaintFillTriangles(seedTriangle, fillMode, outTriangles, maxOut) : 0;
			}

			int32 CollectBodywearPaintFillTriangles(int32 seedTriangle, Apparel::EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const override
			{
				return studio ? studio->CollectBodywearPaintFillTriangles(seedTriangle, fillMode, outTriangles, maxOut) : 0;
			}

			void SetPaintedTriangles(Apparel::EGarmentPaintTarget target, const Apparel::TriangleColourOverride* overrides, int32 count) override
			{
				studio->SetPaintedTriangles(target, overrides, count);
				SyncAndRebuild();
			}

			void GetTelemetry(OUT GarmentDesignTelemetry& telemetry) const override
			{
				telemetry = GarmentDesignTelemetry();
				telemetry.kind = kind;
				telemetry.isShirtShown = isShirtShown;
				telemetry.skinLinkDebug = skinLinkDebug;
				telemetry.isActive = isActive;
				telemetry.hasDoll = studio->HasDoll();
				telemetry.bodyMode = studio->BodyMode();
				telemetry.showBones = studio->ShowBones();
				telemetry.showNormals = studio->ShowNormals();
				telemetry.showWinding = studio->ShowWinding();
				telemetry.showWireframeOverlay = studio->ShowWireframeOverlay();
				telemetry.showSeamsOverlay = studio->ShowSeamsOverlay();
				for (int32 i = 0; i < (int32)Apparel::EGarmentLayer::Count; i++)
				{
					telemetry.layerModes[i] = studio->LayerMode((Apparel::EGarmentLayer)i);
				}
				studio->GetDiagnostics(OUT telemetry.diagnostics);
				telemetry.pick = picked;
				telemetry.tights = tightsSettings;
				telemetry.bodywear = bodywearSettings;
			}

			void Free() override { delete this; }
		};
	}

	IGarmentStage* CreateGarmentStage(Platform& platform, Apparel::EGarmentStudioKind kind)
	{
		return new GarmentStage(platform, kind);
	}
}
