// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Thin Shoe Design stage shell for rococo.animatrix: close-up free WASD + mouse-look camera around the lower leg and foot,
// studio floor and lighting, delegating all lower-leg filtering, inner bones, shoe layer meshes and inspection overlays to Apparel::IShoeStudioRenderer.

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
		constexpr cstr SHOE_FLOOR_MESH = "animatrix.shoe.floor";
		constexpr float FLOOR_HALF_SPAN = 1.2f;
		constexpr float DRAG_DEGREES_PER_PIXEL = 0.30f;
		constexpr float FREE_PITCH_LIMIT = 85.0f;
		constexpr float ZOOM_STEP_METRES = 0.05f;
		constexpr float CAMERA_NEAR_PLANE = 0.02f;
		constexpr float CAMERA_FAR_PLANE = 100.0f;

		class ShoeStage final : public IShoeStage
		{
			Platform& platform;
			AnimatrixConfig config;
			AutoFree<Apparel::IShoeStudioRenderer> studio;
			ShoeSettings solesSettings;
			bool isActive = false;

			ROID floorId;
			Vec3 focusPoint{ 0, 0.1f, 0.06f };
			Vec3 cameraEye{ 0.35f, 0.35f, 0.22f };
			Degrees viewYaw{ -135.0f };
			Degrees viewPitch{ -18.0f };
			bool isViewPlaced = false;

			Apparel::ShoeTrianglePick picked;   // The triangle picked by a clean left click, picked.hit false when none

			Vec3 ViewForward() const
			{
				return Maths::Kinematics::GetDirectionInFrame(viewYaw.ToRadians(), viewPitch.ToRadians(), Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 });
			}

			void BuildFloorMesh()
			{
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(SHOE_FLOOR_MESH));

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
				mb.SetShadowCasting(to_fstring(SHOE_FLOOR_MESH), false);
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
				float footLen = 0.24f;
				studio->GetFocusFoot(OUT focusPoint, OUT footLen);
				float d = max(0.38f, footLen * 2.1f);
				Radians yaw = (38_degrees).ToRadians();
				Radians pitch = (18_degrees).ToRadians();
				cameraEye = focusPoint + Vec3{ d * Cos(pitch) * Cos(yaw), d * Cos(pitch) * Sin(yaw), d * Sin(pitch) };
				Radians lookYaw{ 0 };
				Radians lookPitch{ 0 };
				Maths::Kinematics::GetYawPitchInFrame(focusPoint - cameraEye, Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 }, OUT lookYaw, OUT lookPitch);
				viewYaw = Maths::WrapToFullTurn(Degrees(lookYaw));
				viewPitch = Degrees{ clamp(Degrees(lookPitch).degrees, -FREE_PITCH_LIMIT, FREE_PITCH_LIMIT) };
				isViewPlaced = true;
			}

			// Moves the camera by as much as the focused foot moved in the rebuild, keeping the user's viewing direction, distance and panning
			void FollowFocusFoot()
			{
				if (!isActive) return;
				if (isViewPlaced && studio->HasDoll())
				{
					Vec3 centre{ 0, 0, 0 };
					float footLen = 0.0f;
					studio->GetFocusFoot(OUT centre, OUT footLen);
					cameraEye = cameraEye + (centre - focusPoint);
					focusPoint = centre;
				}
				UpdateCamera();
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
				key.position = placeLight(li.keyAzimuth, li.keyElevation, 3.0f);
				key.direction = NormalizeOr(focusPoint - key.position, Vec3{ 0, 0, -1 });
				key.fov = 40_degrees;
				key.diffuse = RGBA(li.keyIntensity, li.keyIntensity * 0.95f, li.keyIntensity * 0.88f, 1.0f);
				key.ambience = RGBA(0.55f, 0.58f, 0.65f, 0.5f);
				key.cutoffAngle = 35_degrees;
				key.cutoffPower = 8.0f;
				key.attenuation = -0.5f;
				key.nearPlane = Metres{ 0.3f };
				key.farPlane = Metres{ 10.0f };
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
					spec.range = 8.0f;
					spec.attenuation = 0.02f;
					spec.innerAngle = 30_degrees;
					spec.outerAngle = 55_degrees;
					spec.priority = priority;
					spec.castsShadows = false;
					sb.SetSpotlight(spec, slot);
					sb.SetLightEnabled(slot, intensity > 0);
				};

				spot(1, Degrees{ -(li.keyAzimuth.degrees + 20.0f) }, 16_degrees, 2.5f, RGBA(0.75f, 0.84f, 1.0f, 1.0f), max(li.fillIntensity, 0.8f), 50);
				spot(2, Degrees{ -145.0f }, 30_degrees, 2.5f, RGBA(1.0f, 0.96f, 0.92f, 1.0f), max(li.rimIntensity, 0.7f), 40);
			}

			void RebuildSceneList()
			{
				auto& sb = platform.graphics.scene.Builder();
				sb.Clear();
				if (floorId) sb.AddStatics(floorId);
				studio->AddToScene(sb);
			}

			void SyncAndRebuild()
			{
				if (!isActive) return;
				studio->RebuildIfDirty();
				RebuildSceneList();
			}

		public:
			explicit ShoeStage(Platform& _platform)
				: platform(_platform), studio(Apparel::CreateShoeStudioRenderer(_platform))
			{
			}

			~ShoeStage()
			{
				Deactivate();
			}

			void Build(const AnimatrixConfig& _config) override
			{
				config = _config;
				Apparel::DollDescription desc;
				ToDollDescription(config.doll, desc);
				ClearPick();   // A new doll rebuilds the shoes
				studio->SetDoll(desc);
				studio->SetShoeSettings(solesSettings);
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
				floorBody->SetMeshByName(to_fstring(SHOE_FLOOR_MESH));

				Apparel::DollDescription desc;
				ToDollDescription(config.doll, desc);
				studio->SetDoll(desc);
				studio->SetShoeSettings(solesSettings);
				studio->RebuildIfDirty();

				RebuildSceneList();
				PlaceDefaultView();
				SetLights();
				UpdateCamera();
			}

			void Deactivate() override
			{
				if (!isActive) return;
				studio->Clear();
				picked = Apparel::ShoeTrianglePick();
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

			void SetSolesSettings(const ShoeSettings& settings) override
			{
				// The shoe mesh is rebuilt, so the picked triangle index no longer names the same triangle
				ClearPick();
				solesSettings = settings;
				studio->SetShoeSettings(settings);
				SyncAndRebuild();
				FollowFocusFoot();
			}

			void OnDollMorphed() override
			{
				Apparel::DollDescription desc;
				ToDollDescription(config.doll, desc);
				ClearPick();
				studio->SetDoll(desc);
				if (isActive)
				{
					SyncAndRebuild();
					FollowFocusFoot();
				}
			}

			void CycleLayerMode(Apparel::EShoeLayer layer) override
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

			void SetLegMode(Apparel::ELegDisplayMode mode) override
			{
				studio->SetLegMode(mode);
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

			void SetFootBend(Degrees bend) override
			{
				studio->SetFootBend(bend);
				SyncAndRebuild();
				FollowFocusFoot();
			}

			void SetShowWireframeOverlay(bool show) override
			{
				studio->SetShowWireframeOverlay(show);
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

			bool PickRay(cr_vec3 worldRayOrigin, cr_vec3 worldRayDir, OUT Apparel::ShoeTrianglePick& pick) override
			{
				pick = Apparel::ShoeTrianglePick();
				if (!isActive) return false;
				studio->RebuildIfDirty();
				studio->PickShoeTriangle(worldRayOrigin, worldRayDir, OUT pick);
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
				// Screen pixels to the zero centred frustum position, [-1, +1] in each axis, +y up
				Vec2 frustum;
				frustum.x = 2.0f * (cursor.x + 0.5f) / (float)metrics.screenSpan.x - 1.0f;
				frustum.y = 1.0f - 2.0f * (cursor.y + 0.5f) / (float)metrics.screenSpan.y;
				auto& camera = platform.graphics.camera;
				Vec3 eye{ 0, 0, 0 };
				Vec3 dir{ 1, 0, 0 };
				camera.GetPosition(OUT eye);
				camera.GetPixelDirection(frustum, OUT dir);
				Apparel::ShoeTrianglePick pick;
				return PickRay(eye, dir, OUT pick);
			}

			bool PickAt(Vec2i cursor, OUT Apparel::ShoeTrianglePick& pick) override
			{
				pick = Apparel::ShoeTrianglePick();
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
				studio->PickShoeTriangle(eye, dir, OUT pick);
				return pick.hit;
			}

			void ClearPick() override
			{
				picked = Apparel::ShoeTrianglePick();
				studio->ClearHighlightedTriangle();
				SyncAndRebuild();
			}

			void SetPaintedTriangles(const Apparel::TriangleColourOverride* overrides, int32 count) override
			{
				studio->SetPaintedTriangles(overrides, count);
				SyncAndRebuild();
			}

			int32 CollectPaintFillTriangles(int32 seedTriangle, Apparel::EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const override
			{
				return studio->CollectPaintFillTriangles(seedTriangle, fillMode, outTriangles, maxOut);
			}

			void GetTelemetry(OUT ShoeDesignTelemetry& telemetry) const override
			{
				telemetry = ShoeDesignTelemetry();
				telemetry.isActive = isActive;
				telemetry.hasDoll = studio->HasDoll();
				telemetry.soleLift = studio->SoleLift();
				telemetry.legMode = studio->LegMode();
				telemetry.showBones = studio->ShowBones();
				telemetry.showNormals = studio->ShowNormals();
				telemetry.showWinding = studio->ShowWinding();
				telemetry.showWireframeOverlay = studio->ShowWireframeOverlay();
				for (int32 i = 0; i < (int32)Apparel::EShoeLayer::Count; i++)
				{
					telemetry.layerModes[i] = studio->LayerMode((Apparel::EShoeLayer)i);
				}
				studio->GetDiagnostics(OUT telemetry.diagnostics);
				telemetry.pick = picked;
				telemetry.footBendDegrees = studio->FootBend().degrees;
			}

			void Free() override { delete this; }
		};
	}

	IShoeStage* CreateShoeStage(Platform& platform)
	{
		return new ShoeStage(platform);
	}
}
