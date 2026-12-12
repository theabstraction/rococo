// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The locomotion stage of the animatrix: a track with stride markers and optional steps, a light that follows the doll, the doll itself walking under the doll house's procedural walk, and the camera.
// Time: the walk always advances in fixed steps (IDollHouse.SetWalkTimeStep and ISceneSupervisor::AdvanceAnimations), as many each frame as the scaled real time allows, so slow motion is the same motion, slowed
#include "animatrix.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Components;
using namespace Rococo::Dolls;
using namespace Rococo::Animatrix;

namespace
{
	constexpr cstr TRACK_MESH = "animatrix.track";
	constexpr cstr MARKER_MESH = "animatrix.markers";
	constexpr cstr STEPS_MESH = "animatrix.steps";

	constexpr float MIN_TIME_SCALE = 0.05f;
	constexpr float MAX_TIME_SCALE = 2.0f;
	constexpr float MAX_SPEED = 6.0f;

	// The doll starts this far from the end of the track it runs from, and is taken back when it is this far from the other end
	constexpr float TRACK_MARGIN = 2.0f;

	// At most this many fixed steps a frame, so a hitch does not snowball
	constexpr int32 MAX_STEPS_PER_FRAME = 8;

	float Clamp(float x, float lo, float hi)
	{
		return x < lo ? lo : (x > hi ? hi : x);
	}

	ObjectVertex MakeVertex(cr_vec3 p, cr_vec3 n, RGBAb colour, float u, float v)
	{
		ObjectVertex ov;
		ov.position = p;
		ov.normal = n;
		ov.uv = Vec2{ u, v };
		ov.material.colour = colour;
		ov.material.gloss = 0.1f;
		return ov;
	}

	// A quad a b c d, anticlockwise seen from the side the normal points to
	void AddQuad(IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, cr_vec3 c, cr_vec3 d, cr_vec3 n, RGBAb colour)
	{
		auto va = MakeVertex(a, n, colour, 0, 0);
		auto vb = MakeVertex(b, n, colour, 1, 0);
		auto vc = MakeVertex(c, n, colour, 1, 1);
		auto vd = MakeVertex(d, n, colour, 0, 1);

		// Rococo winds triangles so that Cross(b - a, c - a) points against the normal
		mb.AddTriangle(va, vc, vb);
		mb.AddTriangle(va, vd, vc);
	}

	// A box from (x0, y0, z0) to (x1, y1, z1), the bottom face left out
	void AddBox(IMeshBuilder& mb, float x0, float y0, float z0, float x1, float y1, float z1, RGBAb top, RGBAb side)
	{
		AddQuad(mb, { x0, y0, z1 }, { x1, y0, z1 }, { x1, y1, z1 }, { x0, y1, z1 }, { 0, 0, 1 }, top);
		AddQuad(mb, { x0, y0, z0 }, { x1, y0, z0 }, { x1, y0, z1 }, { x0, y0, z1 }, { 0, -1, 0 }, side);
		AddQuad(mb, { x1, y1, z0 }, { x0, y1, z0 }, { x0, y1, z1 }, { x1, y1, z1 }, { 0, 1, 0 }, side);
		AddQuad(mb, { x0, y1, z0 }, { x0, y0, z0 }, { x0, y0, z1 }, { x0, y1, z1 }, { -1, 0, 0 }, side);
		AddQuad(mb, { x1, y0, z0 }, { x1, y1, z0 }, { x1, y1, z1 }, { x1, y0, z1 }, { 1, 0, 0 }, side);
	}

	// The rotation about z that turns the model's forward to the heading, in degrees anticlockwise from +x
	Matrix4x4 HeadingMatrix(cr_vec3 modelForward, float headingDegrees, cr_vec3 position)
	{
		float modelYaw = atan2f(modelForward.y, modelForward.x);
		float theta = headingDegrees * 0.01745329252f - modelYaw;
		float c = cosf(theta);
		float s = sinf(theta);
		Matrix4x4 m = Matrix4x4::Identity();
		m.row0 = Vec4{ c, -s, 0, position.x };
		m.row1 = Vec4{ s,  c, 0, position.y };
		m.row2 = Vec4{ 0,  0, 1, position.z };
		return m;
	}

	Vec3 Normalized(cr_vec3 v)
	{
		float len = sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
		return len > 1.0e-6f ? Vec3{ v.x / len, v.y / len, v.z / len } : Vec3{ 1, 0, 0 };
	}

	Vec3 CrossV(cr_vec3 a, cr_vec3 b)
	{
		return Vec3{ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
	}

	class Stage final : public IStage
	{
		Platform& platform;
		AnimatrixConfig config;

		ROID trackId;
		ROID markersId;
		ROID stepsId;

		IdDollModel dollModelId;
		ROID bodyId;
		ROID followerIds[MAX_DOLL_FOLLOWERS];
		int32 followerEntityCount = 0;
		bool hasDoll = false;
		HString dollError;

		bool isPaused = false;
		float timeScale = 1.0f;
		float targetSpeed = 1.4f;
		float direction = 1.0f;     // +1 along +x, -1 along -x
		bool stepsEnabled = false;
		ECameraMode cameraMode = ECameraMode::Side;

		float accumulator = 0;      // Scaled seconds not yet simulated
		float simSeconds = 0;
		float distance = 0;
		Vec3 lastRoot{ 0, 0, 0 };
		int32 wraps = 0;

		enum { STEP_HISTORY = 16 };
		float stepTimes[STEP_HISTORY] = { 0 };
		int32 stepHistoryCount = 0;
		int32 lastStepCount = 0;

		WalkStatus status = {};
		int32 texturedSections = 0;
		int32 untexturedSections = 0;
		float pelvisHeight = 0;

		Vec3 cameraTarget{ 0, 0, 1 };
		Vec3 cameraEye{ 0, 4, 1 };
		bool isCameraSnapped = false;
		float orbitYaw = 90.0f;     // Degrees anticlockwise from +x, of the camera seen from the target
		float orbitPitch = 10.0f;
		float orbitDistance = 4.5f;

	public:
		Stage(Platform& _platform) : platform(_platform)
		{
		}

		~Stage()
		{
			DestroyDoll();
		}

		void Free() override
		{
			delete this;
		}

		bool AssetExists(cstr pingPath)
		{
			if (pingPath == nullptr || *pingPath == 0) return false;
			try
			{
				U8FilePath sysPath;
				platform.os.installation.ConvertPingPathToSysPath(pingPath, OUT sysPath);
				return IO::IsFileExistant(sysPath.buf);
			}
			catch (IException&)
			{
				return false;
			}
		}

		ROID CreateBody(cr_m4x4 model, cstr meshName)
		{
			ROID id = platform.world.ECS.NewROID();
			auto body = API::ForIBodyComponent::Add(id);
			body->SetModelMatrix(model);
			body->SetScale(Vec3{ 1, 1, 1 });
			body->SetMeshByName(to_fstring(meshName));
			return id;
		}

		void BuildTrackMeshes()
		{
			auto& mb = platform.graphics.meshes;
			auto& st = config.stage;
			float z = st.floorHeight;
			float halfWidth = 0.5f * st.trackWidth;

			RGBAb trackColour(72, 78, 84, 255);
			RGBAb apron(40, 44, 48, 255);
			mb.Begin(to_fstring(TRACK_MESH));
			AddQuad(mb, { -4.0f, -halfWidth - 3.0f, z - 0.002f }, { st.trackLength + 4.0f, -halfWidth - 3.0f, z - 0.002f }, { st.trackLength + 4.0f, halfWidth + 3.0f, z - 0.002f }, { -4.0f, halfWidth + 3.0f, z - 0.002f }, { 0, 0, 1 }, apron);
			AddQuad(mb, { 0, -halfWidth, z }, { st.trackLength, -halfWidth, z }, { st.trackLength, halfWidth, z }, { 0, halfWidth, z }, { 0, 0, 1 }, trackColour);
			mb.End(false, false);

			// A thin line across the track every marker, brighter every 5 m and 10 m, and lines along the centre and edges, a few millimetres proud of the track so they never flicker into it
			mb.Begin(to_fstring(MARKER_MESH));
			float lift = z + 0.003f;
			int32 nMarkers = (int32)(st.trackLength / st.markerSpacing);
			for (int32 i = 0; i <= nMarkers; i++)
			{
				float x = i * st.markerSpacing;
				float metres = x;
				bool isTen = fmodf(metres + 0.001f, 10.0f) < 0.01f;
				bool isFive = fmodf(metres + 0.001f, 5.0f) < 0.01f;
				RGBAb colour = isTen ? RGBAb(240, 200, 60, 255) : (isFive ? RGBAb(220, 220, 220, 255) : RGBAb(150, 150, 150, 255));
				float w = isTen ? 0.04f : 0.02f;
				AddQuad(mb, { x - w, -halfWidth, lift }, { x + w, -halfWidth, lift }, { x + w, halfWidth, lift }, { x - w, halfWidth, lift }, { 0, 0, 1 }, colour);
			}

			RGBAb edge(200, 200, 200, 255);
			AddQuad(mb, { 0, -halfWidth, lift }, { st.trackLength, -halfWidth, lift }, { st.trackLength, -halfWidth + 0.03f, lift }, { 0, -halfWidth + 0.03f, lift }, { 0, 0, 1 }, edge);
			AddQuad(mb, { 0, halfWidth - 0.03f, lift }, { st.trackLength, halfWidth - 0.03f, lift }, { st.trackLength, halfWidth, lift }, { 0, halfWidth, lift }, { 0, 0, 1 }, edge);
			AddQuad(mb, { 0, -0.01f, lift }, { st.trackLength, -0.01f, lift }, { st.trackLength, 0.01f, lift }, { 0, 0.01f, lift }, { 0, 0, 1 }, RGBAb(110, 110, 110, 255));
			mb.End(false, false);

			// The steps, or a token sliver under the track if there are none, as a mesh needs triangles
			mb.Begin(to_fstring(STEPS_MESH));
			RGBAb stepTop(150, 120, 90, 255);
			RGBAb stepSide(110, 85, 60, 255);
			for (int32 i = 0; i < st.stepCount; i++)
			{
				auto& step = st.steps[i];
				float top = z + step.height;
				AddBox(mb, step.startX, -halfWidth, top > z ? z : top, step.startX + step.length, halfWidth, top > z ? top : z, stepTop, stepSide);
			}

			if (st.stepCount == 0)
			{
				AddQuad(mb, { 0, 0, z - 0.01f }, { 0.01f, 0, z - 0.01f }, { 0.01f, 0.01f, z - 0.01f }, { 0, 0.01f, z - 0.01f }, { 0, 0, 1 }, stepSide);
			}
			mb.End(false, false);
		}

		// The floor of the walk: a plane at the track's height, and the steps if they are enabled. Steps lower than the track are pits
		void ApplyIKFloor()
		{
			auto& dolls = platform.world.dollHouse;
			auto& st = config.stage;
			dolls.ClearIKFloor();
			dolls.SetIKFloorPlane(st.floorHeight, Vec3{ 0, 0, 1 });

			if (stepsEnabled)
			{
				float halfWidth = 0.5f * st.trackWidth + 2.0f;
				for (int32 i = 0; i < st.stepCount; i++)
				{
					auto& step = st.steps[i];
					dolls.AddIKFloorStep(step.startX, -halfWidth, step.startX + step.length, halfWidth, st.floorHeight + step.height);
				}
			}

			if (stepsId)
			{
				auto body = API::ForIBodyComponent::Get(stepsId);
				if (body)
				{
					// Hidden steps go far below the track
					body->SetModelMatrix(Matrix4x4::Translate(Vec3{ 0, 0, stepsEnabled ? 0.0f : -1000.0f }));
				}
			}
		}

		void SetLights()
		{
			auto& sb = platform.graphics.scene.Builder();
			sb.ClearLights();
			sb.SetClearColour(0.18f, 0.2f, 0.24f, 1.0f);
			UpdateLight();
		}

		// A spotlight above, behind and to the left of the doll, that follows it, casting its shadow on the track
		void UpdateLight()
		{
			Vec3 focus = hasDoll ? status.root : Vec3{ 2.0f, 0, config.stage.floorHeight };
			LightSpec light;
			light.position = Vec3{ focus.x - 2.0f * direction, focus.y + 2.5f, config.stage.floorHeight + 5.0f };
			light.direction = Normalized(Vec3{ focus.x - light.position.x, focus.y - light.position.y, focus.z + 0.8f - light.position.z });
			light.fov = Degrees{ 90.0f };
			light.diffuse = RGBA(3.0f, 3.0f, 2.9f, 1.0f);
			light.ambience = RGBA(0.55f, 0.57f, 0.62f, 0.5f);
			light.cutoffAngle = Degrees{ 40.0f };
			light.cutoffPower = 20.0f;
			light.attenuation = -0.3f;
			light.nearPlane = Metres{ 0.1f };
			light.farPlane = Metres{ 100.0f };
			light.fogConstant = -0.01f;
			light.shadowFudge = 3.0f;

			auto& sb = platform.graphics.scene.Builder();
			sb.SetLight(light, 0);
			sb.SetLightShadows(0, true);
		}

		void DestroyDoll()
		{
			if (!hasDoll && !bodyId)
			{
				return;
			}

			try
			{
				if (bodyId && platform.world.ECS.IsActive(bodyId))
				{
					platform.world.dollHouse.StopWalk(bodyId);
					platform.world.dollHouse.ClearIK(bodyId);
				}
			}
			catch (IException&)
			{
			}

			if (bodyId) platform.world.ECS.Deprecate(bodyId);
			for (int32 i = 0; i < followerEntityCount; i++)
			{
				if (followerIds[i]) platform.world.ECS.Deprecate(followerIds[i]);
				followerIds[i] = ROID();
			}

			bodyId = ROID();
			followerEntityCount = 0;
			hasDoll = false;
		}

		void ApplySections()
		{
			auto& dolls = platform.world.dollHouse;
			auto& doll = config.doll;
			texturedSections = 0;
			untexturedSections = 0;
			for (int32 i = 0; i < doll.sectionCount; i++)
			{
				auto& s = doll.sections[i];
				auto subModel = to_fstring(s.subModel);
				if (s.colour.length() > 0)
				{
					// Textures come from the cooked assets (-assets:<dir>). Without them the doll is flat coloured, which is fine for studying the gait
					if (AssetExists(s.colour))
					{
						cstr normal = AssetExists(s.normal) ? s.normal.c_str() : "";
						cstr srmf = AssetExists(s.srmf) ? s.srmf.c_str() : "";
						dolls.SetSectionTextures(dollModelId, subModel, s.index, to_fstring(s.colour), to_fstring(normal), to_fstring(srmf), s.alphaClip);
						texturedSections++;
					}
					else
					{
						untexturedSections++;
					}
				}

				if (s.hairTangent.length() > 0 && AssetExists(s.hairTangent))
				{
					dolls.SetSectionHairShading(dollModelId, subModel, s.index, to_fstring(s.hairTangent));
				}

				if (s.twoSided)
				{
					dolls.SetSectionTwoSided(dollModelId, subModel, s.index, true);
				}

				if (s.hidden)
				{
					dolls.SetSectionVisible(dollModelId, subModel, s.index, false);
				}
			}
		}

		Vec3 StartPosition() const
		{
			auto& st = config.stage;
			float x = direction > 0 ? TRACK_MARGIN : st.trackLength - TRACK_MARGIN;
			return Vec3{ x, 0, st.floorHeight };
		}

		void ConfigureWalk()
		{
			auto& dolls = platform.world.dollHouse;
			auto& doll = config.doll;

			dolls.SetWalkLegs(bodyId, to_fstring(doll.leftLeg), to_fstring(doll.rightLeg));
			if (doll.armSwing)
			{
				dolls.SetWalkArms(bodyId, to_fstring(doll.leftArm), to_fstring(doll.rightArm));
			}
			else
			{
				dolls.SetWalkArms(bodyId, ""_fstring, ""_fstring);
			}
			dolls.SetWalkSpine(bodyId, to_fstring(doll.spine));
			ApplyWalkSettings();
			dolls.SetWalkTimeStep(bodyId, config.playback.fixedStepSeconds);
		}

		void ApplyWalkSettings()
		{
			WalkConfig wc;
			ToWalkConfig(config.walk, wc);
			platform.world.dollHouse.SetWalkSettings(bodyId, wc);
		}

		void CreateDoll()
		{
			DestroyDoll();
			dollError = "";

			auto& doll = config.doll;
			auto& dolls = platform.world.dollHouse;

			if (!AssetExists(doll.path))
			{
				char msg[512];
				SafeFormat(msg, "The doll %s was not found", doll.path.c_str());
				dollError = msg;
				return;
			}

			try
			{
				dollModelId = dolls.LoadDoll(to_fstring(doll.path));
				ApplySections();

				Matrix4x4 model = HeadingMatrix(doll.modelForward, direction > 0 ? 0.0f : 180.0f, StartPosition());

				HString meshName;
				{
					HStringPopulator populator(meshName);
					dolls.AppendDollSkinnedMeshName(populator, dollModelId, to_fstring(doll.body), 0);
				}
				bodyId = CreateBody(model, meshName);
				dolls.BindSkinnedBody(bodyId, dollModelId, to_fstring(doll.body));

				for (int32 i = 0; i < doll.followerCount; i++)
				{
					auto subModel = to_fstring(doll.followers[i]);
					meshName = "";
					{
						HStringPopulator populator(meshName);
						dolls.AppendDollSkinnedMeshName(populator, dollModelId, subModel, 0);
					}
					ROID id = CreateBody(model, meshName);
					followerIds[followerEntityCount++] = id;
					dolls.BindSkinnedBody(id, dollModelId, subModel);
				}

				dolls.SetIKForward(bodyId, doll.modelForward);
				for (int32 i = 0; i < followerEntityCount; i++)
				{
					dolls.FollowIK(followerIds[i], bodyId);
				}

				ConfigureWalk();
				hasDoll = true;
				StartWalkFromRest();
			}
			catch (IException& ex)
			{
				char msg[1024];
				SafeFormat(msg, "Doll %s: %s", doll.path.c_str(), ex.Message());
				dollError = msg;
				DestroyDoll();
			}
		}

		void ResetCounters()
		{
			simSeconds = 0;
			distance = 0;
			stepHistoryCount = 0;
			lastStepCount = 0;
			accumulator = 0;
			isCameraSnapped = false;
		}

		void StartWalkFromRest()
		{
			if (!hasDoll) return;

			auto& dolls = platform.world.dollHouse;
			dolls.StartWalk(bodyId);
			dolls.SetWalkIntent(bodyId, Vec3{ direction, 0, 0 }, targetSpeed);
			ResetCounters();
			ReadStatus();
			lastRoot = status.root;
		}

		void ReadStatus()
		{
			if (!hasDoll) return;
			platform.world.dollHouse.GetWalkStatus(bodyId, status);

			pelvisHeight = 0;
			if (config.doll.pelvis.length() > 0)
			{
				Matrix4x4 world;
				if (platform.world.dollHouse.GetBoneWorld(bodyId, to_fstring(config.doll.pelvis), world))
				{
					pelvisHeight = world.row2.w - config.stage.floorHeight;
				}
			}
		}

		// Takes the doll back to the start of the track, keeping its gait: the walk restarts already moving at its velocity
		void WrapIfAtEnd()
		{
			auto& st = config.stage;
			float x = status.root.x;
			bool atEnd = direction > 0 ? (x > st.trackLength - TRACK_MARGIN) : (x < TRACK_MARGIN);
			if (!atEnd) return;

			auto& dolls = platform.world.dollHouse;
			Vec3 velocity = status.velocity;
			Vec3 start = StartPosition();
			start.y = status.root.y;
			Matrix4x4 model = HeadingMatrix(config.doll.modelForward, status.heading.degrees, start);

			dolls.StopWalk(bodyId);
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body) body->SetModelMatrix(model);
			for (int32 i = 0; i < followerEntityCount; i++)
			{
				auto follower = API::ForIBodyComponent::Get(followerIds[i]);
				if (follower) follower->SetModelMatrix(model);
			}

			dolls.StartWalkMoving(bodyId, velocity);
			dolls.SetWalkIntent(bodyId, Vec3{ direction, 0, 0 }, targetSpeed);
			wraps++;
			ReadStatus();
			lastRoot = status.root;
			isCameraSnapped = false;
		}

		void AdvanceOneStep()
		{
			float dt = config.playback.fixedStepSeconds;
			platform.graphics.scene.AdvanceAnimations(Seconds{ dt });

			if (!hasDoll) return;

			ReadStatus();
			simSeconds += dt;

			float dx = status.root.x - lastRoot.x;
			float dy = status.root.y - lastRoot.y;
			distance += sqrtf(dx * dx + dy * dy);
			lastRoot = status.root;

			if (status.steps != lastStepCount)
			{
				lastStepCount = status.steps;
				if (stepHistoryCount < STEP_HISTORY)
				{
					stepTimes[stepHistoryCount++] = simSeconds;
				}
				else
				{
					for (int32 i = 1; i < STEP_HISTORY; i++) stepTimes[i - 1] = stepTimes[i];
					stepTimes[STEP_HISTORY - 1] = simSeconds;
				}
			}

			WrapIfAtEnd();
		}

		float Cadence() const
		{
			// Steps a minute over the recent steps, if the last was not long ago
			if (stepHistoryCount < 3) return 0;
			float first = stepTimes[0];
			float last = stepTimes[stepHistoryCount - 1];
			if (simSeconds - last > 2.0f || last <= first) return 0;
			return 60.0f * (stepHistoryCount - 1) / (last - first);
		}

		void UpdateCamera(float realDt)
		{
			auto& st = config.stage;
			Vec3 focus = hasDoll ? status.root : Vec3{ StartPosition().x, 0, st.floorHeight };
			Vec3 target{ focus.x, focus.y, st.floorHeight + st.cameraHeight };

			float k = isCameraSnapped ? 1.0f - expf(-8.0f * realDt) : 1.0f;
			cameraTarget.x += (target.x - cameraTarget.x) * k;
			cameraTarget.y += (target.y - cameraTarget.y) * k;
			cameraTarget.z += (target.z - cameraTarget.z) * k;
			isCameraSnapped = true;

			float d = st.cameraDistance;
			Vec3 offset;
			switch (cameraMode)
			{
			case ECameraMode::ThreeQuarterRear:
				offset = Vec3{ -direction * 0.75f * d, 0.6f * d, 0.35f * d };
				break;
			case ECameraMode::Front:
				offset = Vec3{ direction * d, 0.1f * d, 0.1f * d };
				break;
			case ECameraMode::Orbit:
				{
					float yaw = orbitYaw * 0.01745329252f;
					float pitch = orbitPitch * 0.01745329252f;
					offset = Vec3{ orbitDistance * cosf(pitch) * cosf(yaw), orbitDistance * cosf(pitch) * sinf(yaw), orbitDistance * sinf(pitch) };
				}
				break;
			default:
				// Side on from the doll's left as it runs along +x, level with the target
				offset = Vec3{ 0, direction * d, 0.05f * d };
				break;
			}

			cameraEye = Vec3{ cameraTarget.x + offset.x, cameraTarget.y + offset.y, cameraTarget.z + offset.z };

			// Camera space: x right, y up, looking down -z. The camera's orientation is the rotation whose columns are those axes in world space
			Vec3 forward = Normalized(Vec3{ cameraTarget.x - cameraEye.x, cameraTarget.y - cameraEye.y, cameraTarget.z - cameraEye.z });
			Vec3 right = Normalized(CrossV(forward, Vec3{ 0, 0, 1 }));
			Vec3 up = CrossV(right, forward);
			Vec3 back{ -forward.x, -forward.y, -forward.z };

			Matrix4x4 rotation = Matrix4x4::Identity();
			rotation.row0 = Vec4{ right.x, up.x, back.x, 0 };
			rotation.row1 = Vec4{ right.y, up.y, back.y, 0 };
			rotation.row2 = Vec4{ right.z, up.z, back.z, 0 };

			Quat q;
			Matrix4x4::GetRotationQuat(rotation, q);

			auto& camera = platform.graphics.camera;
			camera.SetRHProjection(st.cameraFov, 0.05f, 500.0f);
			camera.SetPosition(cameraEye);
			camera.SetOrientation(q);
		}

		// The scene's lists of what it draws: the track, and the doll's entities if it has one. Rebuilt whole, so an entity that was deprecated, such as a doll that failed to set up, is never left in them
		void RebuildSceneList()
		{
			auto& sb = platform.graphics.scene.Builder();
			sb.Clear();
			sb.AddStatics(trackId);
			sb.AddStatics(markersId);
			sb.AddStatics(stepsId);

			if (hasDoll)
			{
				sb.AddDynamicObject(bodyId);
				for (int32 i = 0; i < followerEntityCount; i++)
				{
					sb.AddDynamicObject(followerIds[i]);
				}
			}
		}

		void Build(const AnimatrixConfig& newConfig) override
		{
			config = newConfig;
			timeScale = Clamp(config.playback.timeScale, MIN_TIME_SCALE, MAX_TIME_SCALE);
			targetSpeed = Clamp(config.playback.speed, 0, MAX_SPEED);
			stepsEnabled = config.stage.stepsEnabled;
			cameraMode = config.stage.camera;
			orbitDistance = config.stage.cameraDistance;
			direction = 1.0f;
			wraps = 0;

			DestroyDoll();
			platform.graphics.scene.Builder().Clear();

			BuildTrackMeshes();

			if (!trackId || !platform.world.ECS.IsActive(trackId)) trackId = CreateBody(Matrix4x4::Identity(), TRACK_MESH);
			if (!markersId || !platform.world.ECS.IsActive(markersId)) markersId = CreateBody(Matrix4x4::Identity(), MARKER_MESH);
			if (!stepsId || !platform.world.ECS.IsActive(stepsId)) stepsId = CreateBody(Matrix4x4::Identity(), STEPS_MESH);

			ApplyIKFloor();
			CreateDoll();
			RebuildSceneList();
			SetLights();
			UpdateCamera(0);
		}

		static bool SameDoll(const DollSettings& a, const DollSettings& b)
		{
			if (!Eq(a.path, b.path) || !Eq(a.body, b.body) || a.followerCount != b.followerCount || a.sectionCount != b.sectionCount) return false;
			for (int32 i = 0; i < a.followerCount; i++) if (!Eq(a.followers[i], b.followers[i])) return false;
			if (!Eq(a.leftLeg, b.leftLeg) || !Eq(a.rightLeg, b.rightLeg) || !Eq(a.leftArm, b.leftArm) || !Eq(a.rightArm, b.rightArm) || !Eq(a.spine, b.spine)) return false;
			if (a.armSwing != b.armSwing || a.modelForward.x != b.modelForward.x || a.modelForward.y != b.modelForward.y || a.modelForward.z != b.modelForward.z) return false;
			for (int32 i = 0; i < a.sectionCount; i++)
			{
				auto& s = a.sections[i];
				auto& t = b.sections[i];
				if (!Eq(s.subModel, t.subModel) || s.index != t.index || !Eq(s.colour, t.colour) || !Eq(s.normal, t.normal) || !Eq(s.srmf, t.srmf) || !Eq(s.hairTangent, t.hairTangent) || s.alphaClip != t.alphaClip || s.hidden != t.hidden || s.twoSided != t.twoSided) return false;
			}
			return true;
		}

		static bool SameStage(const StageSettings& a, const StageSettings& b)
		{
			if (a.trackLength != b.trackLength || a.trackWidth != b.trackWidth || a.floorHeight != b.floorHeight || a.markerSpacing != b.markerSpacing || a.stepCount != b.stepCount) return false;
			for (int32 i = 0; i < a.stepCount; i++)
			{
				if (a.steps[i].startX != b.steps[i].startX || a.steps[i].length != b.steps[i].length || a.steps[i].height != b.steps[i].height) return false;
			}
			return true;
		}

		bool Apply(const AnimatrixConfig& newConfig) override
		{
			bool isDollSame = SameDoll(config.doll, newConfig.doll);
			bool isStageSame = SameStage(config.stage, newConfig.stage);

			if (!isDollSame || !isStageSame || !hasDoll)
			{
				Build(newConfig);
				return true;
			}

			// The walk changes live, mid stride, as does the playback and the camera
			AnimatrixConfig old = config;
			config = newConfig;
			config.doll.pelvis = newConfig.doll.pelvis;

			if (old.stage.camera != newConfig.stage.camera) cameraMode = newConfig.stage.camera;
			if (old.stage.stepsEnabled != newConfig.stage.stepsEnabled) SetStepsEnabled(newConfig.stage.stepsEnabled);
			if (old.playback.speed != newConfig.playback.speed) SetTargetSpeed(newConfig.playback.speed);
			if (old.playback.timeScale != newConfig.playback.timeScale) SetTimeScale(newConfig.playback.timeScale);
			if (old.stage.cameraDistance != newConfig.stage.cameraDistance) orbitDistance = newConfig.stage.cameraDistance;

			ApplyWalkSettings();
			platform.world.dollHouse.SetWalkTimeStep(bodyId, config.playback.fixedStepSeconds);
			return false;
		}

		void Update(Seconds dt) override
		{
			float realDt = Clamp((float)dt, 0, 0.25f);

			if (!isPaused)
			{
				accumulator += realDt * timeScale;
				float step = config.playback.fixedStepSeconds;
				int32 n = 0;
				// A little slack, so that frames of exactly one step are not lost to rounding
				while (accumulator >= step * 0.999f && n < MAX_STEPS_PER_FRAME)
				{
					AdvanceOneStep();
					accumulator -= step;
					n++;
				}

				if (n == MAX_STEPS_PER_FRAME)
				{
					accumulator = 0;
				}
			}

			if (hasDoll) UpdateLight();
			UpdateCamera(realDt);
		}

		void SingleStep() override
		{
			AdvanceOneStep();
			if (hasDoll) UpdateLight();
		}

		void SetPaused(bool paused) override
		{
			isPaused = paused;
			accumulator = 0;
		}

		bool IsPaused() const override
		{
			return isPaused;
		}

		void SetTimeScale(float scale) override
		{
			timeScale = Clamp(scale, MIN_TIME_SCALE, MAX_TIME_SCALE);
		}

		float TimeScale() const override
		{
			return timeScale;
		}

		void SetTargetSpeed(float metresPerSecond) override
		{
			targetSpeed = Clamp(metresPerSecond, 0, MAX_SPEED);
			if (hasDoll)
			{
				platform.world.dollHouse.SetWalkIntent(bodyId, Vec3{ direction, 0, 0 }, targetSpeed);
			}
		}

		float TargetSpeed() const override
		{
			return targetSpeed;
		}

		void RestartWalk() override
		{
			if (!hasDoll)
			{
				return;
			}

			auto& dolls = platform.world.dollHouse;
			dolls.StopWalk(bodyId);

			Matrix4x4 model = HeadingMatrix(config.doll.modelForward, direction > 0 ? 0.0f : 180.0f, StartPosition());
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body) body->SetModelMatrix(model);
			for (int32 i = 0; i < followerEntityCount; i++)
			{
				auto follower = API::ForIBodyComponent::Get(followerIds[i]);
				if (follower) follower->SetModelMatrix(model);
			}

			// The pose goes back to the bind pose, so the feet plant where they stand
			dolls.ResetPose(bodyId);
			StartWalkFromRest();
		}

		void TurnAround() override
		{
			direction = -direction;
			if (hasDoll)
			{
				platform.world.dollHouse.SetWalkIntent(bodyId, Vec3{ direction, 0, 0 }, targetSpeed);
			}
		}

		void SetStepsEnabled(bool enabled) override
		{
			stepsEnabled = enabled;
			ApplyIKFloor();
		}

		void SetCameraMode(ECameraMode mode) override
		{
			cameraMode = mode;
		}

		void OrbitBy(int32 dx, int32 dy) override
		{
			orbitYaw -= 0.3f * dx;
			orbitPitch = Clamp(orbitPitch + 0.3f * dy, -10.0f, 80.0f);
		}

		void ZoomBy(int32 clicks) override
		{
			orbitDistance = Clamp(orbitDistance * powf(0.9f, (float)clicks), 1.0f, 40.0f);
		}

		void GetTelemetry(StageTelemetry& t) const override
		{
			t = StageTelemetry{};
			t.hasDoll = hasDoll;
			t.isPaused = isPaused;
			t.targetSpeed = targetSpeed;
			t.timeScale = timeScale;
			t.simSeconds = simSeconds;
			t.distance = distance;
			t.wraps = wraps;
			t.camera = cameraMode;
			t.stepsEnabled = stepsEnabled;
			t.texturedSections = texturedSections;
			t.untexturedSections = untexturedSections;

			if (hasDoll)
			{
				t.actualSpeed = status.speed;
				t.steps = status.steps;
				t.cadence = Cadence();
				t.runBlend = status.runBlend;
				t.isAirborne = status.isAirborne != 0;
				t.leftPlanted = status.leftPlanted != 0;
				t.rightPlanted = status.rightPlanted != 0;
				t.leftFootHeight = (status.leftHeel.z < status.leftBall.z ? status.leftHeel.z : status.leftBall.z) - status.leftFloorHeight;
				t.rightFootHeight = (status.rightHeel.z < status.rightBall.z ? status.rightHeel.z : status.rightBall.z) - status.rightFloorHeight;
				t.hipHeight = pelvisHeight;
				t.pelvisDrop = status.pelvisDrop;
				t.walkState = (int32)platform.world.dollHouse.GetWalkState(bodyId);
			}
		}

		cstr DollError() const override
		{
			return dollError.c_str();
		}

		bool TryGetLiveWalkSettings(Dolls::IK::WalkSettings& walk) const override
		{
			if (!hasDoll) return false;
			WalkConfig wc;
			platform.world.dollHouse.GetWalkSettings(bodyId, wc);
			FromWalkConfig(wc, walk);
			return true;
		}

		void GetCameraPose(Vec3& eye, Vec3& target) const override
		{
			eye = cameraEye;
			target = cameraTarget;
		}
	};
}

namespace Rococo::Animatrix
{
	IStage* CreateStage(Platform& platform)
	{
		return new Stage(platform);
	}
}
