// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The locomotion stage of the animatrix: a track with stride markers and optional steps, a light that follows the doll, the doll itself walking under the doll house's procedural walk, and the camera.
// Time: each frame advances the walk by the scaled frame time (ISceneSupervisor::AdvanceAnimations), divided into equal steps no longer than the fixed step, so slow motion is a short step every frame rather than full steps on some frames.
// Display: the body can be made see through (IBody::SetTransparency, screen door in the G-buffer shaders), and its skeleton is then drawn inside it as tapered bones and joint balls built with the platform's rod tesselator from the posed skeleton
#include "animatrix.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <rococo.dolls.skinning.h>
#include <vector>
#include <math.h> // atan2f, fmodf, expf and powf, which rococo.maths does not wrap

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Components;
using namespace Rococo::Dolls;
using namespace Rococo::Animatrix;

namespace
{
	constexpr float MIN_TIME_SCALE = 0.05f;
	constexpr float MAX_TIME_SCALE = 2.0f;
	constexpr float MAX_SPEED = 6.0f;

	// The doll starts this far from the end of the track it runs from, and is taken back when it is this far from the other end
	constexpr float TRACK_MARGIN = 2.0f;

	// At most this many steps a frame, so a hitch does not snowball
	constexpr int32 MAX_STEPS_PER_FRAME = 8;

	// The turntable turns her this many degrees a real second, and a mouse drag this many degrees a pixel
	constexpr float SPIN_DEGREES_PER_SECOND = 30.0f;
	constexpr float DRAG_DEGREES_PER_PIXEL = 0.3f;

	// The Orbit camera looks from this far round anticlockwise from +x, and this far above the horizon
	constexpr float ORBIT_YAW_DEGREES = 90.0f;
	constexpr float ORBIT_PITCH_DEGREES = 10.0f;

	// However the view is tilted, the camera stays between these elevations, in degrees above the horizon
	constexpr float MIN_ELEVATION_DEGREES = -10.0f;
	constexpr float MAX_ELEVATION_DEGREES = 85.0f;

	// The lights aim at her chest, and sit this far from it
	constexpr float CHEST_HEIGHT = 0.9f;
	constexpr float KEY_DISTANCE = 4.5f;
	constexpr float FILL_DISTANCE = 5.0f;
	constexpr float RIM_DISTANCE = 4.5f;

	// The 3D bones: a bone shorter than this at the bind pose is not drawn, as it is a nub or an offset with nothing to see. Its children are still drawn from its parent's joint
	constexpr float MIN_BONE_METRES = 0.01f;

	// The bones are octahedral, as Blender draws them: four sided, widest a fraction of the way from the parent's joint, tapering to a point at the bone's own joint, which has a ball.
	// The width is a fraction of the length, within limits, so the fingers are fine and the thighs are not fat
	constexpr float BONE_WIDEST_FRACTION = 0.12f;
	constexpr float BONE_RADIUS_FRACTION = 0.09f;
	constexpr float BONE_MIN_RADIUS = 0.0035f;
	constexpr float BONE_MAX_RADIUS = 0.022f;
	constexpr float JOINT_RADIUS_FRACTION = 0.7f; // Of the radius of the bone that ends at the joint
	const RGBAb BONE_COLOUR(232, 222, 196, 255);
	const RGBAb JOINT_COLOUR(120, 170, 255, 255);
	constexpr float BONE_GLOSS = 0.35f;

	// Degrees 0 up to but not including 360
	Degrees WrapDegrees(Degrees angle)
	{
		float wrapped = fmodf(angle.degrees, 360.0f);
		if (wrapped < 0) wrapped += 360.0f;
		return Degrees{ wrapped >= 360.0f ? 0.0f : wrapped };
	}

	ObjectVertex MakeVertex(cr_vec3 p, cr_vec3 n, RGBAb colour, float u, float v)
	{
		ObjectVertex ov;
		ov.position = p;
		ov.normal = n;
		ov.uv = Vec2{ u, v };
		// These meshes have no texture. Untextured gives a colour blend of 0 (the alpha of a vertex colour is how much of the material texture is blended in over the colour, and an opaque 255 sampled slice 0 of the
		// material array, which is black) and no normal map or ORM map (a default slice is slice 0, so the flat floor was bumped by the normal map of material 0, stretched over the whole quad, and took its metalness)
		ov.material = MaterialVertexData::Untextured(colour, 0.1f);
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
		Radians modelYaw{ atan2f(modelForward.y, modelForward.x) };
		Radians theta{ Degrees{ headingDegrees } - modelYaw };
		Matrix4x4 m = Matrix4x4::RotateRHAnticlockwiseZ(theta);
		m.SetPosition(position);
		return m;
	}

	// The unit vector along v, or +x if v is too short to have a direction
	Vec3 NormalizedOrX(cr_vec3 v)
	{
		Vec3 n;
		return TryNormalize(v, n) ? n : Vec3{ 1, 0, 0 };
	}

	class Stage final : public IStage
	{
		Platform& platform;
		AnimatrixConfig config;

		ROID trackId;
		ROID markersId;
		ROID stepsId;
		ROID bonesId;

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
		int32 foldedSkinBones = 0;
		float pelvisHeight = 0;

		Vec3 cameraTarget{ 0, 0, 1 };
		Vec3 cameraEye{ 0, 4, 1 };
		bool isCameraSnapped = false;
		// The view: turned about her up axis, tilted, zoomed, and optionally turning on its own
		Degrees viewYaw{ 0.0f };
		Degrees viewPitch{ 0.0f };
		float viewZoom = 1.0f;
		bool isSpinning = false;

		HString skyError;

		// The see through body and the bones inside it
		float bodyTransparency = 0;
		bool showBones = true;
		bool areBonesDrawn = false;
		bool isBoneMeshStale = true;
		int32 boneSegments = 0;
		int64 boneMeshBuilds = 0;
		std::vector<int32> boneParents; // For each bone of her body's pose, the bone whose joint its bone is drawn from, or -1 if it is not drawn
		struct BoneTriangle { Vec3 a, b, c; };
		std::vector<BoneTriangle> boneTriangles; // The world positions of the triangles of the bone mesh as last built, for the self-tests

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

		// The track and its lines are flat and lie on the floor, which nothing is under, so they have no shadow to cast. Left out of the shadow pass they cannot shadow themselves or her feet
		void DisableShadowCasting(cstr meshName)
		{
			platform.graphics.meshes.SetShadowCasting(to_fstring(meshName), false);
		}

		void BuildTrackMeshes()
		{
			auto& mb = platform.graphics.meshes;
			auto& st = config.stage;
			float z = st.floorHeight;
			float halfWidth = 0.5f * st.trackWidth;

			RGBAb trackColour(112, 118, 126, 255);
			RGBAb apron(66, 70, 76, 255);
			mb.Begin(to_fstring(TRACK_MESH));
			AddQuad(mb, { -4.0f, -halfWidth - 3.0f, z - 0.002f }, { st.trackLength + 4.0f, -halfWidth - 3.0f, z - 0.002f }, { st.trackLength + 4.0f, halfWidth + 3.0f, z - 0.002f }, { -4.0f, halfWidth + 3.0f, z - 0.002f }, { 0, 0, 1 }, apron);
			AddQuad(mb, { 0, -halfWidth, z }, { st.trackLength, -halfWidth, z }, { st.trackLength, halfWidth, z }, { 0, halfWidth, z }, { 0, 0, 1 }, trackColour);
			mb.End(true, false);
			DisableShadowCasting(TRACK_MESH);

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
			mb.End(true, false);
			DisableShadowCasting(MARKER_MESH);

			// The steps, or a token sliver under the track if there are none, as a mesh needs triangles
			mb.Begin(to_fstring(STEPS_MESH));
			RGBAb stepTop(150, 120, 90, 255);
			RGBAb stepSide(110, 85, 60, 255);
			for (int32 i = 0; i < st.stepCount; i++)
			{
				auto& step = st.steps[i];
				float top = z + step.height;
				AddBox(mb, step.startX, -halfWidth, min(top, z), step.startX + step.length, halfWidth, max(top, z), stepTop, stepSide);
			}

			if (st.stepCount == 0)
			{
				AddQuad(mb, { 0, 0, z - 0.01f }, { 0.01f, 0, z - 0.01f }, { 0.01f, 0.01f, z - 0.01f }, { 0, 0.01f, z - 0.01f }, { 0, 0, 1 }, stepSide);
			}
			mb.End(true, false);

			// The bones are built from her pose each frame they show. Until then the mesh is a token sliver under the track, as a mesh needs triangles
			BuildBonePlaceholder();
		}

		void BuildBonePlaceholder()
		{
			auto& mb = platform.graphics.meshes;
			float z = config.stage.floorHeight - 0.02f;
			mb.Begin(to_fstring(BONES_MESH));
			AddQuad(mb, { 0, 0, z }, { 0.01f, 0, z }, { 0.01f, 0.01f, z }, { 0, 0.01f, z }, { 0, 0, 1 }, BONE_COLOUR);
			mb.End(true, false);
			DisableShadowCasting(BONES_MESH);
		}

		// The pose of her body, or nullptr if she has none
		Skinning::ISkeletonPose* BodyPose() const
		{
			if (!hasDoll) return nullptr;
			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			return skeleton ? skeleton->DollPose() : nullptr;
		}

		// Chooses the bones to draw, from the skeleton of her body: those with a parent that is not a root (a root, such as the root of a MetaHuman, is at the floor, and its bone to the pelvis is not a bone of her body),
		// that are not the helper bones her doll file folds into their ancestors for the body (SkinFold ...), as they sit rigidly on their parents, and that are long enough to see.
		// Each is drawn from the joint of its nearest drawn ancestor, or of its parent if none is. Nothing here knows a bone name
		void ChooseBones()
		{
			boneParents.clear();
			if (!hasDoll)
			{
				return;
			}

			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
			if (!pose || !subModel)
			{
				return;
			}

			int32 nBones = pose->BoneCount();
			boneParents.resize((size_t)nBones, -1);

			HString patterns;
			for (int32 i = 0; i < config.doll.skinFoldCount; i++)
			{
				auto& f = config.doll.skinFolds[i];
				if (EqI(f.subModel.c_str(), config.doll.body.c_str()))
				{
					char joined[4096];
					SafeFormat(joined, "%s %s", patterns.c_str(), f.helperBones.c_str());
					patterns = joined;
				}
			}

			std::vector<int32> foldTargets((size_t)nBones);
			for (int32 i = 0; i < nBones; i++) foldTargets[i] = i;
			if (patterns.length() > 0)
			{
				try
				{
					[[maybe_unused]] int32 folded = Skinning::MapSkinFolds(subModel->GetBoneArray(), patterns.c_str(), foldTargets.data(), nBones);
				}
				catch (IException&)
				{
					// A pattern that matches nothing fails the skin build too, which reports it. The bones are drawn unfolded
					for (int32 i = 0; i < nBones; i++) foldTargets[i] = i;
				}
			}

			for (int32 i = 0; i < nBones; i++)
			{
				int32 parent = pose->Parent(i);
				if (parent < 0 || pose->Parent(parent) < 0 || foldTargets[i] != i)
				{
					continue;
				}

				if (Length(pose->BindOrigin(i) - pose->BindOrigin(parent)) < MIN_BONE_METRES)
				{
					continue;
				}

				boneParents[i] = parent;
			}
		}

		// Adds an octahedral bone from a to b, and a ball at b, and at a if isBallAtStart, to the mesh being built, with the platform's rod tesselator
		void AddBone(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, bool isBallAtStart)
		{
			Vec3 axis = b - a;
			float length = Length(axis);
			if (length < 0.001f)
			{
				return;
			}

			Vec3 zAxis = axis * (1.0f / length);
			Vec3 xAxis, yAxis;
			Maths::Particles::GetOrthonormalBasis(zAxis, xAxis, yAxis);

			// The rod tesselator builds along +z from its origin, so the bone is built along z and put in a frame whose z is along the bone, at a
			Matrix4x4 frame =
			{
				{ xAxis.x, yAxis.x, zAxis.x, a.x },
				{ xAxis.y, yAxis.y, zAxis.y, a.y },
				{ xAxis.z, yAxis.z, zAxis.z, a.z },
				{ 0,       0,       0,       1.0f }
			};

			float radius = clamp(BONE_RADIUS_FRACTION * length, BONE_MIN_RADIUS, BONE_MAX_RADIUS);
			float ball = JOINT_RADIUS_FRACTION * radius;

			rod.Clear();
			rod.UseFaceNormals();
			rod.SetTubeCaps(false, false);

			auto bone = MaterialVertexData::Untextured(BONE_COLOUR, BONE_GLOSS);
			rod.SetMaterialBottom(bone);
			rod.SetMaterialMiddle(bone);
			rod.SetMaterialTop(bone);
			rod.AddTube(Metres{ BONE_WIDEST_FRACTION * length }, Metres{ 0 }, Metres{ radius }, 4);
			rod.AddTube(Metres{ (1.0f - BONE_WIDEST_FRACTION) * length }, Metres{ radius }, Metres{ 0 }, 4);

			auto joint = MaterialVertexData::Untextured(JOINT_COLOUR, BONE_GLOSS);
			rod.SetMaterialBottom(joint);
			rod.SetMaterialMiddle(joint);
			rod.SetMaterialTop(joint);
			rod.UseSmoothNormals();

			// A sphere is centred one radius on from the origin
			rod.SetOrigin(Vec3{ 0, 0, length - ball });
			rod.AddSphere(Metres{ ball }, 4, 6);
			if (isBallAtStart)
			{
				rod.SetOrigin(Vec3{ 0, 0, -ball });
				rod.AddSphere(Metres{ ball }, 4, 6);
			}

			rod.TransformVertices(frame);

			VertexTriangle t;
			while (rod.PopNextTriangle(t))
			{
				mb.AddTriangleEx(t);
				boneTriangles.push_back(BoneTriangle{ t.a.position, t.b.position, t.c.position });
			}
		}

		// Builds the bone mesh from her pose as it is now, in world space, when it is drawn and her pose has changed since it was last built
		void BuildBonesIfStale()
		{
			if (!areBonesDrawn || !isBoneMeshStale)
			{
				return;
			}

			auto* pose = BodyPose();
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (!pose || !body || (int32)boneParents.size() != pose->BoneCount())
			{
				return;
			}

			cr_m4x4 model = body->Model();
			auto& rod = platform.tesselators.rod;
			auto& mb = platform.graphics.meshes;

			std::vector<uint8> isDrawnJoint(boneParents.size(), 0);
			for (size_t i = 0; i < boneParents.size(); i++)
			{
				if (boneParents[i] >= 0) isDrawnJoint[i] = 1;
			}

			mb.Begin(to_fstring(BONES_MESH));
			boneTriangles.clear();
			int32 segments = 0;
			for (int32 i = 0; i < (int32)boneParents.size(); i++)
			{
				int32 parent = boneParents[i];
				if (parent < 0) continue;

				Vec3 a = (model * pose->GetBoneWorld(parent)).GetPosition();
				Vec3 b = (model * pose->GetBoneWorld(i)).GetPosition();

				// The joint a bone starts at has a ball of its own if no drawn bone ends there, as at the pelvis, from which the spine and the legs start. Only the first bone from it draws it
				bool isBallAtStart = !isDrawnJoint[parent];
				if (isBallAtStart) isDrawnJoint[parent] = 1;

				AddBone(rod, mb, a, b, isBallAtStart);
				segments++;
			}
			rod.Clear();

			if (segments == 0)
			{
				float z = config.stage.floorHeight - 0.02f;
				AddQuad(mb, { 0, 0, z }, { 0.01f, 0, z }, { 0.01f, 0.01f, z }, { 0, 0.01f, z }, { 0, 0, 1 }, BONE_COLOUR);
			}

			mb.End(true, false);
			boneSegments = segments;
			boneMeshBuilds++;
			isBoneMeshStale = false;
		}

		// Gives her body and the sub models that follow it the transparency, and puts the bones in the scene or takes them out
		void ApplyDisplay()
		{
			if (hasDoll)
			{
				auto body = API::ForIBodyComponent::Get(bodyId);
				if (body) body->SetTransparency(bodyTransparency);
				for (int32 i = 0; i < followerEntityCount; i++)
				{
					auto follower = API::ForIBodyComponent::Get(followerIds[i]);
					if (follower) follower->SetTransparency(bodyTransparency);
				}
			}

			bool isDrawn = hasDoll && showBones && bodyTransparency > 0 && !boneParents.empty() && bonesId;
			if (isDrawn != areBonesDrawn)
			{
				areBonesDrawn = isDrawn;
				isBoneMeshStale = true;
				RebuildSceneList();
			}

			BuildBonesIfStale();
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
			sb.SetClearColour(0.04f, 0.05f, 0.07f, 1.0f);
			ApplyLighting();
			UpdateLights();
		}

		// The renderer's exposure, sky, ambient and shadow settings, and the sky box and environment map. The sky box is also what the shiny surfaces of the doll reflect
		void ApplyLighting()
		{
			auto& li = config.lighting;
			auto& rc = platform.graphics.rendererConfig;
			rc.SetExposure(li.exposure);
			rc.SetBloom(0.6f, 1.5f, 0.5f);
			rc.SetSkyLighting(li.skyBrightness, li.ambient, li.reflection);
			rc.SetShadowQuality(li.shadowMapSize, li.shadowFilterRadius, li.shadowNormalOffset);
			rc.SetShadowBias(li.shadowDepthBias, li.shadowSlopeBias, li.shadowBiasClamp);

			auto& sb = platform.graphics.scene.Builder();
			skyError = "";
			ID_CUBE_TEXTURE cubeId;
			if (li.skyBox.length() > 0)
			{
				try
				{
					cubeId = platform.graphics.materials.CreateCubeTexture(to_fstring(li.skyBox), to_fstring(li.skyBoxExtension));
				}
				catch (IException& ex)
				{
					char msg[1024];
					SafeFormat(msg, "The sky box %s: %s", li.skyBox.c_str(), ex.Message());
					skyError = msg;
				}
			}

			sb.SetSkyBox(cubeId);
			sb.SetEnvironmentMap(cubeId);
		}

		// A point on a sphere about the centre, its azimuth measured anticlockwise seen from above from the direction of the camera, and its elevation above the horizon, both in degrees
		Vec3 PlaceLight(cr_vec3 centre, Degrees azimuthFromCamera, Degrees elevationAboveHorizon, float radius) const
		{
			Vec3 toEye = cameraEye - cameraTarget;
			Radians relative = azimuthFromCamera;
			Radians azimuth{ atan2f(toEye.y, toEye.x) + relative.radians };
			Radians elevation = elevationAboveHorizon;
			return centre + Vec3{ radius * Cos(elevation) * Cos(azimuth), radius * Cos(elevation) * Sin(azimuth), radius * Sin(elevation) };
		}

		// +1 if the doll's front is on the anticlockwise side of the camera's direction seen from above, -1 if it is on the clockwise side. The key light goes to that side, so that it lights the front of her that the camera sees
		// instead of her back. With the camera dead ahead or dead behind either side will do, so the last is kept
		float FrontSide()
		{
			Degrees heading = hasDoll ? status.heading : Degrees{ direction > 0 ? 0.0f : 180.0f };
			Radians h = heading;
			Vec3 toEye = cameraEye - cameraTarget;
			float horizontal = sqrtf(toEye.x * toEye.x + toEye.y * toEye.y);
			if (horizontal > 0.001f)
			{
				float cross = (toEye.x * sinf(h.radians) - toEye.y * cosf(h.radians)) / horizontal;
				if (fabsf(cross) > 0.05f)
				{
					frontSide = cross > 0 ? 1.0f : -1.0f;
				}
			}
			return frontSide;
		}

		// Three point lighting that follows the doll and keeps its place relative to the camera: a warm key that casts the shadow, a cool fill from the other side, and a rim from behind her
		float frontSide = 1.0f;

		void UpdateLights()
		{
			auto& li = config.lighting;
			auto& sb = platform.graphics.scene.Builder();

			Vec3 focus = hasDoll ? status.root : Vec3{ 2.0f, 0, config.stage.floorHeight };
			Vec3 chest{ focus.x, focus.y, config.stage.floorHeight + CHEST_HEIGHT };

			float side = FrontSide();
			LightSpec key;
			key.position = PlaceLight(chest, Degrees{ side * li.keyAzimuth.degrees }, li.keyElevation, KEY_DISTANCE);
			key.direction = chest - key.position;
			key.fov = Degrees{ 60.0f };
			key.diffuse = RGBA(li.keyIntensity, li.keyIntensity * 0.93f, li.keyIntensity * 0.82f, 1.0f);
			key.ambience = RGBA(0.45f, 0.5f, 0.6f, 0.5f);
			key.cutoffAngle = Degrees{ 30.0f };
			key.cutoffPower = 10.0f;
			key.attenuation = -0.5f; // pow(R^2, -0.5): the 1/R fall off that t3d lights MarySue with, so a diffuse of 4 gives her 0.9 at 4.5 m, not the 1.6 that -0.3 gave and that burned out the lit side
			key.nearPlane = Metres{ 1.0f };
			key.farPlane = Metres{ 20.0f };
			key.fogConstant = -0.02f;
			key.shadowFudge = 1.0f;

			// The shadow frustum spans only the doll and the track about her, at a distance of a few metres, so that the shadow map is dense and its depth precise: the cure for the striping of a surface that shadows itself
			bool isKeyOn = li.keyIntensity > 0;
			sb.SetLight(key, 0);
			sb.SetLightPriority(0, 100);
			sb.SetLightShadows(0, isKeyOn);
			sb.SetLightEnabled(0, isKeyOn);

			auto spot = [&](int32 slot, Degrees azimuth, Degrees elevation, float radius, RGBA tint, float intensity, int32 priority)
			{
				SpotlightSpec spec;
				spec.position = PlaceLight(chest, azimuth, elevation, radius);
				spec.direction = chest - spec.position;
				spec.colour = tint;
				spec.intensity = intensity;
				spec.range = 14.0f;
				spec.attenuation = 0.02f;
				spec.innerAngle = Degrees{ 25.0f };
				spec.outerAngle = Degrees{ 50.0f };
				spec.priority = priority;
				spec.castsShadows = false;
				sb.SetSpotlight(spec, slot);
				sb.SetLightEnabled(slot, intensity > 0);
			};

			spot(1, Degrees{ -side * (li.keyAzimuth.degrees + 15.0f) }, Degrees{ 12.0f }, FILL_DISTANCE, RGBA(0.62f, 0.74f, 1.0f, 1.0f), li.fillIntensity, 50);
			spot(2, Degrees{ -side * 150.0f }, Degrees{ 35.0f }, RIM_DISTANCE, RGBA(1.0f, 0.95f, 0.9f, 1.0f), li.rimIntensity, 40);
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
			boneParents.clear();
			boneTriangles.clear();
			boneSegments = 0;
			areBonesDrawn = false;
		}

		// Folds the skin weights of the helper bones of the sub models, before the bodies are bound to the skins
		void ApplySkinFolds()
		{
			auto& dolls = platform.world.dollHouse;
			auto& doll = config.doll;
			foldedSkinBones = 0;
			for (int32 i = 0; i < doll.skinFoldCount; i++)
			{
				auto& f = doll.skinFolds[i];
				foldedSkinBones += dolls.FoldSkinWeights(dollModelId, to_fstring(f.subModel), to_fstring(f.helperBones));
			}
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

			// No fixed walk time step (IDollHouse.SetWalkTimeStep): the walk, its IK and the bodies that follow it take the dt given to AdvanceAnimations, so a frame of slow motion is a short step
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
				ApplySkinFolds();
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

		// Advances the animations, and the walk, by dt seconds of simulated time
		void AdvanceBy(float dt)
		{
			platform.graphics.scene.AdvanceAnimations(Seconds{ dt });

			if (!hasDoll) return;

			isBoneMeshStale = true;

			ReadStatus();
			simSeconds += dt;

			float dx = status.root.x - lastRoot.x;
			float dy = status.root.y - lastRoot.y;
			distance += Length(Vec2{ dx, dy });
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

		// The offset of the camera from what it looks at, turned about the up axis the other way to the view yaw, so that she appears to turn anticlockwise seen from above as the yaw grows, then tilted by the view pitch.
		// Nothing but the camera and the lights move: her walk, her feet and the track do not know
		Vec3 TurnAndTilt(cr_vec3 offset) const
		{
			Radians turn = -viewYaw;
			Vec3 turned;
			TransformDirection(Matrix4x4::RotateRHAnticlockwiseZ(turn), offset, turned);

			float horizontal = Length(Vec2{ turned.x, turned.y });
			float length = Length(turned);
			if (horizontal < 1.0e-4f || length < 1.0e-4f)
			{
				return turned;
			}

			Degrees elevation = Radians{ atan2f(turned.z, horizontal) };
			Radians tilted = Degrees{ clamp(elevation.degrees + viewPitch.degrees, MIN_ELEVATION_DEGREES, MAX_ELEVATION_DEGREES) };
			float scale = length * Cos(tilted) / horizontal;
			return Vec3{ turned.x * scale, turned.y * scale, length * Sin(tilted) };
		}

		void UpdateCamera(float realDt)
		{
			auto& st = config.stage;
			Vec3 focus = hasDoll ? status.root : Vec3{ StartPosition().x, 0, st.floorHeight };
			Vec3 target{ focus.x, focus.y, st.floorHeight + st.cameraHeight };

			float k = isCameraSnapped ? 1.0f - expf(-8.0f * realDt) : 1.0f;
			cameraTarget = Lerp(cameraTarget, target, k);
			isCameraSnapped = true;

			float d = st.cameraDistance * viewZoom;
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
					Radians yaw = Degrees{ ORBIT_YAW_DEGREES };
					Radians pitch = Degrees{ ORBIT_PITCH_DEGREES };
					offset = Vec3{ d * Cos(pitch) * Cos(yaw), d * Cos(pitch) * Sin(yaw), d * Sin(pitch) };
				}
				break;
			default:
				// Side on from the doll's left as it runs along +x, level with the target
				offset = Vec3{ 0, direction * d, 0.05f * d };
				break;
			}

			cameraEye = cameraTarget + TurnAndTilt(offset);

			// Camera space: x right, y up, looking down -z. The camera's orientation is the rotation whose columns are those axes in world space
			Vec3 forward = NormalizedOrX(cameraTarget - cameraEye);
			Vec3 right = NormalizedOrX(Cross(forward, Vec3{ 0, 0, 1 }));
			Vec3 up = Cross(right, forward);
			Vec3 back = -forward;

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

			if (areBonesDrawn)
			{
				sb.AddDynamicObject(bonesId);
			}
		}

		void Build(const AnimatrixConfig& newConfig) override
		{
			config = newConfig;
			timeScale = clamp(config.playback.timeScale, MIN_TIME_SCALE, MAX_TIME_SCALE);
			targetSpeed = clamp(config.playback.speed, 0.0f, MAX_SPEED);
			stepsEnabled = config.stage.stepsEnabled;
			cameraMode = config.stage.camera;
			bodyTransparency = clamp(config.display.bodyTransparency, 0.0f, 1.0f);
			showBones = config.display.showBones;
			direction = 1.0f;
			wraps = 0;
			ResetView();

			DestroyDoll();
			platform.graphics.scene.Builder().Clear();

			BuildTrackMeshes();

			if (!trackId || !platform.world.ECS.IsActive(trackId)) trackId = CreateBody(Matrix4x4::Identity(), TRACK_MESH);
			if (!markersId || !platform.world.ECS.IsActive(markersId)) markersId = CreateBody(Matrix4x4::Identity(), MARKER_MESH);
			if (!stepsId || !platform.world.ECS.IsActive(stepsId)) stepsId = CreateBody(Matrix4x4::Identity(), STEPS_MESH);
			if (!bonesId || !platform.world.ECS.IsActive(bonesId)) bonesId = CreateBody(Matrix4x4::Identity(), BONES_MESH);

			ApplyIKFloor();
			CreateDoll();
			ChooseBones();
			areBonesDrawn = false;
			RebuildSceneList();
			ApplyDisplay();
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
			if (a.skinFoldCount != b.skinFoldCount) return false;
			for (int32 i = 0; i < a.skinFoldCount; i++)
			{
				if (!Eq(a.skinFolds[i].subModel, b.skinFolds[i].subModel) || !Eq(a.skinFolds[i].helperBones, b.skinFolds[i].helperBones)) return false;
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

		static bool SameLighting(const StageLighting& a, const StageLighting& b)
		{
			return Eq(a.skyBox, b.skyBox) && Eq(a.skyBoxExtension, b.skyBoxExtension) && a.skyBrightness == b.skyBrightness && a.ambient == b.ambient && a.reflection == b.reflection && a.exposure == b.exposure &&
				a.keyIntensity == b.keyIntensity && a.keyAzimuth.degrees == b.keyAzimuth.degrees && a.keyElevation.degrees == b.keyElevation.degrees && a.fillIntensity == b.fillIntensity && a.rimIntensity == b.rimIntensity &&
				a.shadowMapSize == b.shadowMapSize && a.shadowFilterRadius == b.shadowFilterRadius && a.shadowNormalOffset == b.shadowNormalOffset &&
				a.shadowDepthBias == b.shadowDepthBias && a.shadowSlopeBias == b.shadowSlopeBias && a.shadowBiasClamp == b.shadowBiasClamp;
		}

		bool Apply(const AnimatrixConfig& newConfig) override
		{
			bool isDollSame = SameDoll(config.doll, newConfig.doll);
			bool isStageSame = SameStage(config.stage, newConfig.stage);

			if (!isDollSame || !isStageSame || !hasDoll)
			{
				// Rebuilt, but the view stays as it is turned, unless the file changed its Yaw
				Degrees keptYaw = viewYaw;
				Degrees keptPitch = viewPitch;
				float keptZoom = viewZoom;
				bool isYawChanged = config.stage.viewYaw.degrees != newConfig.stage.viewYaw.degrees;
				Build(newConfig);
				if (!isYawChanged)
				{
					viewYaw = keptYaw;
					viewPitch = keptPitch;
					viewZoom = keptZoom;
				}
				return true;
			}

			// The walk changes live, mid stride, as does the playback and the camera
			AnimatrixConfig old = config;
			config = newConfig;
			config.doll.pelvis = newConfig.doll.pelvis;

			if (old.stage.camera != newConfig.stage.camera) cameraMode = newConfig.stage.camera;
			if (old.stage.viewYaw.degrees != newConfig.stage.viewYaw.degrees) viewYaw = WrapDegrees(newConfig.stage.viewYaw);
			if (old.stage.stepsEnabled != newConfig.stage.stepsEnabled) SetStepsEnabled(newConfig.stage.stepsEnabled);
			if (old.playback.speed != newConfig.playback.speed) SetTargetSpeed(newConfig.playback.speed);
			if (old.playback.timeScale != newConfig.playback.timeScale) SetTimeScale(newConfig.playback.timeScale);
			if (old.display.bodyTransparency != newConfig.display.bodyTransparency) SetBodyTransparency(newConfig.display.bodyTransparency);
			if (old.display.showBones != newConfig.display.showBones) SetShowBones(newConfig.display.showBones);
			if (!SameLighting(old.lighting, newConfig.lighting))
			{
				ApplyLighting();
			}

			ApplyWalkSettings();
			return false;
		}

		void Update(Seconds dt) override
		{
			float realDt = clamp((float)dt, 0.0f, 0.25f);

			// The turntable runs in real time, paused or not
			if (isSpinning)
			{
				viewYaw = WrapDegrees(Degrees{ viewYaw.degrees + SPIN_DEGREES_PER_SECOND * realDt });
			}

			if (!isPaused)
			{
				// Every frame advances, by the frame time scaled. Slow motion is a short step each frame, at the frame rate of the display, and not full steps on some frames and none on others.
				// A scaled frame longer than FixedStepSeconds, as at 2x or after a hitch, is divided into equal steps no longer than it, up to MAX_STEPS_PER_FRAME of them, the rest of a hitch being dropped
				float dtScaled = min(realDt * timeScale, MAX_STEPS_PER_FRAME * config.playback.fixedStepSeconds);
				if (dtScaled > 0)
				{
					// A little slack, so that a frame of exactly one step is not divided by rounding
					int32 n = max(1, (int32)ceilf(dtScaled / (config.playback.fixedStepSeconds * 1.001f)));
					float dtEach = dtScaled / (float)n;
					for (int32 i = 0; i < n; i++)
					{
						AdvanceBy(dtEach);
					}
				}
			}

			UpdateCamera(realDt);
			UpdateLights();
			BuildBonesIfStale();
		}

		// The single step is not slow motion: it is always one fixed step, whatever the time scale
		void SingleStep() override
		{
			AdvanceBy(config.playback.fixedStepSeconds);
			UpdateLights();
			BuildBonesIfStale();
		}

		void SetBodyTransparency(float transparency) override
		{
			bodyTransparency = (transparency > 0.0f) ? min(transparency, 1.0f) : 0.0f;
			ApplyDisplay();
		}

		float BodyTransparency() const override
		{
			return bodyTransparency;
		}

		void SetShowBones(bool isShown) override
		{
			showBones = isShown;
			ApplyDisplay();
		}

		int32 BoneMeshTriangleCount() const override
		{
			return areBonesDrawn ? (int32)boneTriangles.size() : 0;
		}

		bool TryGetBoneMeshTriangle(int32 index, Vec3& a, Vec3& b, Vec3& c) const override
		{
			if (!areBonesDrawn || index < 0 || index >= (int32)boneTriangles.size())
			{
				return false;
			}

			auto& t = boneTriangles[(size_t)index];
			a = t.a;
			b = t.b;
			c = t.c;
			return true;
		}

		void SetPaused(bool paused) override
		{
			isPaused = paused;
		}

		bool IsPaused() const override
		{
			return isPaused;
		}

		void SetTimeScale(float scale) override
		{
			timeScale = clamp(scale, MIN_TIME_SCALE, MAX_TIME_SCALE);
		}

		float TimeScale() const override
		{
			return timeScale;
		}

		void SetTargetSpeed(float metresPerSecond) override
		{
			targetSpeed = clamp(metresPerSecond, 0.0f, MAX_SPEED);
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
			isBoneMeshStale = true;
			BuildBonesIfStale();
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

		void SetViewYaw(Degrees yaw) override
		{
			viewYaw = WrapDegrees(yaw);
		}

		void RotateViewBy(Degrees turn) override
		{
			viewYaw = WrapDegrees(Degrees{ viewYaw.degrees + turn.degrees });
		}

		Degrees ViewYaw() const override
		{
			return viewYaw;
		}

		void SetViewSpin(bool isOn) override
		{
			isSpinning = isOn;
		}

		bool IsViewSpinning() const override
		{
			return isSpinning;
		}

		void ResetView() override
		{
			viewYaw = WrapDegrees(config.stage.viewYaw);
			viewPitch = Degrees{ 0.0f };
			viewZoom = 1.0f;
		}

		void DragView(int32 dx, int32 dy) override
		{
			RotateViewBy(Degrees{ DRAG_DEGREES_PER_PIXEL * dx });
			viewPitch = Degrees{ clamp(viewPitch.degrees + DRAG_DEGREES_PER_PIXEL * dy, -60.0f, 60.0f) };
		}

		void ZoomBy(int32 clicks) override
		{
			viewZoom = clamp(viewZoom * powf(0.9f, (float)clicks), 0.25f, 8.0f);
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
			t.foldedSkinBones = foldedSkinBones;
			t.viewYaw = viewYaw;
			t.viewPitch = viewPitch;
			t.viewZoom = viewZoom;
			t.heading = hasDoll ? status.heading : Degrees{ direction > 0 ? 0.0f : 180.0f };
			t.isSpinning = isSpinning;
			t.bodyTransparency = bodyTransparency;
			t.showBones = showBones;
			t.areBonesDrawn = areBonesDrawn;
			t.boneSegments = areBonesDrawn ? boneSegments : 0;
			t.boneMeshBuilds = boneMeshBuilds;
			if (auto* pose = BodyPose())
			{
				t.skeletonBones = pose->BoneCount();
			}

			if (hasDoll)
			{
				t.actualSpeed = status.speed;
				t.steps = status.steps;
				t.cadence = Cadence();
				t.runBlend = status.runBlend;
				t.isAirborne = status.isAirborne != 0;
				t.leftPlanted = status.leftPlanted != 0;
				t.rightPlanted = status.rightPlanted != 0;
				t.leftFootHeight = min(status.leftHeel.z, status.leftBall.z) - status.leftFloorHeight;
				t.rightFootHeight = min(status.rightHeel.z, status.rightBall.z) - status.rightFloorHeight;
				t.hipHeight = pelvisHeight;
				t.pelvisDrop = status.pelvisDrop;
				t.walkState = (int32)platform.world.dollHouse.GetWalkState(bodyId);
			}
		}

		cstr DollError() const override
		{
			return dollError.length() > 0 ? dollError.c_str() : skyError.c_str();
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
