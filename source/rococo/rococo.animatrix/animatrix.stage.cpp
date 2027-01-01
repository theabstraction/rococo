// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The locomotion stage of the animatrix: a track with stride markers and optional steps, a light that follows the doll, the doll itself walking under the doll house's procedural walk, and the camera.
// Time: each frame advances the walk by the scaled frame time (ISceneSupervisor::AdvanceAnimations), divided into equal steps no longer than the fixed step, so slow motion is a short step every frame rather than full steps on some frames.
// Display: the body can be made see through (IBody::SetTransparency, screen door in the G-buffer shaders), and its skeleton is then drawn inside it as tapered bones and joint balls built with the platform's rod tesselator from the posed skeleton
#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.apparel.rendering.h>
#include <rococo.mplat.h>
#include <rococo.mplat.dolls.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <RAL/RAL.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <rococo.dolls.skinning.h>
#include <vector>
#include <algorithm>
#include <math.h> // atan2f, fmodf, expf, powf and sqrtf, which rococo.maths does not wrap
#include <string.h> // memcpy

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

	// The vertical field of view of the face view of Character Customization, narrow, as a portrait lens
	constexpr float FACE_VIEW_FOV_DEGREES = 30.0f;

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

	// While a tuning slider is active the bones it moves are amber, and its guide is cyan: thin rods and balls, built with the rod tesselator into the bone mesh
	const RGBAb HIGHLIGHT_BONE_COLOUR(255, 168, 24, 255);
	const RGBAb HIGHLIGHT_JOINT_COLOUR(255, 214, 72, 255);
	const RGBAb GUIDE_COLOUR(48, 232, 255, 255);
	constexpr float GUIDE_RADIUS = 0.005f;
	constexpr float GUIDE_BALL_RADIUS = 0.014f;
	constexpr int32 GUIDE_ARC_SEGMENTS = 16;
	constexpr float REPOSE_SECONDS = 1.0e-4f;  // The step that poses her again, paused, when Pelvis forward moves
	constexpr float GUIDE_AHEAD = 0.3f;        // The bars of the pelvis stand this far ahead of it, so that they show beside her body in the side view
	constexpr float GUIDE_TICK = 0.14f;        // The width of the ticks across the bars
	constexpr float GUIDE_FOOT_RADIUS = 0.16f; // The fan of the foot's pitch, about the ankle
	constexpr float PI_F = 3.14159265f;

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
		ROID appendageIds[MAX_DOLL_APPENDAGES];
		int32 appendageEntityCount = 0;
		bool appendageIsHair[MAX_DOLL_APPENDAGES] = {};
		HairEditorSnapshot editorHair; // Last hair copied from the hair editor. Kept across doll rebuilds
		AutoFree<IHairStyleTextureCache> hairStyleTexCache;
		HString customHairMeshName;
		ROID customHairEntityId;
		bool customHairActive = false;
		uint32 customHairDollGeneration = 0;
		ROID appliedHairIds[MAX_DOLL_APPENDAGES];
		HString appliedHairMeshNames[MAX_DOLL_APPENDAGES];
		int32 appliedHairCount = 0;
		bool hasDoll = false;
		HString dollError;

		// The bone each bone of her face folds its skin weights into, from the SkinFold helper patterns of the config, found by pattern matching every helper pattern against every bone of the face.
		// That is costly, so it is done once, and kept until the doll, its face sub model or the config changes: dollGeneration counts those changes
		uint32 dollGeneration = 1;
		mutable std::vector<int32> faceFoldTargets;
		mutable const void* faceFoldSubModel = nullptr;
		mutable int32 faceFoldBoneCount = -1;
		mutable uint32 faceFoldGeneration = 0;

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
		// Cached bind-pose measurements of the unmodified body skin mesh, computed only when the doll changes
		bool hasModelMetrics = false;
		float modelHeightMetres = 0.0f;
		float modelWeightKg = 0.0f;
		int32 modelOpenBoundaryEdges = 0;

		Vec3 cameraTarget{ 0, 0, 1 };
		Vec3 cameraEye{ 0, 4, 1 };
		bool isCameraSnapped = false;

		// The face view of Character Customization: she stands at the start in her bind pose and the camera looks at her face
		bool isFaceView = false;
		bool wasPausedBeforeFaceView = false;
		Vec3 faceFocus{ 0, 0, 0 };   // Model space
		float faceDistance = 0.6f;
		Vec3 facePivot{ 0, 0, 0 };
		Matrix4x4 faceViewModel = Matrix4x4::Identity();

		// The skinned meshes of the sub models of the doll, as the doll house names them: the body, then the appendages
		HString bodySubModel;
		HString bodyMeshName;
		HString appendageSubModels[MAX_DOLL_APPENDAGES];
		HString appendageMeshNames[MAX_DOLL_APPENDAGES];
		// The view: turned about her up axis, tilted, zoomed, and optionally turning on its own
		Degrees viewYaw{ 0.0f };
		Degrees viewPitch{ 0.0f };
		float viewZoom = 1.0f;
		bool isSpinning = false;

		HString skyError;

		// The see through body and the bones inside it
		float bodyTransparency = 0;
		bool showBones = true;
		bool showShirt = false;
		// The doll dresser of rococo.apparel.rendering makes, poses and layers the garments, lifts the doll onto its soles and hides the covered body triangles.
		// The stage keeps only the debug draws of the garments, and the clothing settings the outfit is made from
		// The doll dresser component of the body entity of the doll now standing on the stage, which owns the dresser, and the dresser itself, or nullptr while there is no doll.
		// The Ref is kept while the doll stands, so that the component, and its dresser, is freed when the stage releases it after the body entity is deprecated
		Components::Ref<Components::IDollDresserComponent> dresserComponent;
		Apparel::IDollDresser* dresser = nullptr;
		bool dresserBodyGiven = false; // The doll dresser component has been added to the body of the doll now standing on the stage, and given the doll
		AutoFree<ISkinnedShirtDebug> shirt = CreateSkinnedShirtDebug("animatrix.stage");
		int32 skinLinkDebug = 0; // ESkinLinkDebug of the shirt's skin link debug draw
		int32 trouserSkinLinkDebug = 0; // ESkinLinkDebug of the trousers' skin link debug draw
		bool isShirtDiag = false;
		bool isShirtDiagInScene = false;
		ShirtSettings shirtSettings;
		bool showTrousers = false;
		AutoFree<ISkinnedTrousersDebug> trousers = CreateSkinnedTrousersDebug("animatrix.stage");
		AutoFree<IArmourRig> armour;
		AutoFree<IButtonRig> buttons;
		ArmourSettings armourSettings;
		bool showSoles = false;
		ShoeSettings solesSettings;
		TrousersSettings trousersSettings;
		bool showTights = false;
		TightsSettings tightsSettings;
		bool showBodywear = false;
		BodywearSettings bodywearSettings;
		DollMorphSettings modelMorph;
		bool isLinkDebugInScene = false;
		bool areBonesDrawn = false;
		bool isBoneMeshStale = true;
		int32 boneSegments = 0;
		int64 boneMeshBuilds = 0;
		std::vector<int32> boneParents; // For each bone of her body's pose, the bone whose joint its bone is drawn from, or -1 if it is not drawn
		struct BoneTriangle { Vec3 a, b, c; EBoneMeshPart part; };
		std::vector<BoneTriangle> boneTriangles; // The world positions of the triangles of the bone mesh as last built, for the self-tests

		// The highlight of the active tuning slider, and its guide
		EWalkTuning tuning = EWalkTuning::None;
		bool isGuideDrawn = false;    // The guide of the tuning is in the bone mesh
		bool isBoneMeshInScene = false; // The bone mesh is drawn: the bones, the guide, or both
		int32 highlightedSegments = 0;
		int32 guideTriangles = 0;
		std::vector<uint32> boneGroups; // For each bone of her body's pose, the EBoneGroup flags of the parts of the doll's chains it is in
		std::vector<int32> leftLegChain, rightLegChain, leftArmChain, rightArmChain, spineChain; // The bones of the chains of the doll file, root first, as found in her skeleton
		int32 pelvisBone = -1;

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
			boneGroups.clear();
			leftLegChain.clear();
			rightLegChain.clear();
			leftArmChain.clear();
			rightArmChain.clear();
			spineChain.clear();
			pelvisBone = -1;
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
			ChooseBoneGroups(*pose, subModel->GetBoneArray());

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

		// The bone of the name in her skeleton, ignoring case, or -1
		static int32 FindBone(ArrayInternal<Geometry::Bone> bones, cstr name)
		{
			for (size_t i = 0; i < bones.nElements; i++)
			{
				cstr boneName = bones.data[i].boneName;
				if (boneName && EqI(boneName, name))
				{
					return (int32)i;
				}
			}
			return -1;
		}

		// The bones of a chain of the doll file, names separated by spaces or commas, root first. Names her skeleton has not got are left out
		static void FindChain(ArrayInternal<Geometry::Bone> bones, cstr chain, std::vector<int32>& indices)
		{
			indices.clear();
			cstr p = chain ? chain : "";
			while (*p)
			{
				while (*p == ' ' || *p == ',' || *p == '\t') p++;
				cstr start = p;
				while (*p && *p != ' ' && *p != ',' && *p != '\t') p++;
				size_t n = (size_t)(p - start);
				if (n > 0 && n < 128)
				{
					char name[128];
					memcpy(name, start, n);
					name[n] = 0;
					int32 index = FindBone(bones, name);
					if (index >= 0) indices.push_back(index);
				}
			}
		}

		// The first bone of a limb's chain is its upper part, the last its end, and those between its middle
		void MarkLimb(const std::vector<int32>& chain, EBoneGroup upper, EBoneGroup middle, EBoneGroup end)
		{
			for (size_t i = 0; i < chain.size(); i++)
			{
				EBoneGroup group = (i == 0) ? upper : ((i + 1 == chain.size()) ? end : middle);
				boneGroups[(size_t)chain[i]] |= (uint32)group;
			}
		}

		// Sorts her bones into the groups that the tunings highlight, from the chains the doll file gives the walk. Nothing here knows a bone name
		void ChooseBoneGroups(const Skinning::ISkeletonPose& pose, ArrayInternal<Geometry::Bone> bones)
		{
			int32 nBones = pose.BoneCount();
			boneGroups.assign((size_t)nBones, 0);

			auto& doll = config.doll;
			FindChain(bones, doll.leftLeg, leftLegChain);
			FindChain(bones, doll.rightLeg, rightLegChain);
			FindChain(bones, doll.leftArm, leftArmChain);
			FindChain(bones, doll.rightArm, rightArmChain);
			FindChain(bones, doll.spine, spineChain);

			pelvisBone = doll.pelvis.length() > 0 ? FindBone(bones, doll.pelvis) : -1;
			if (pelvisBone < 0 && !leftLegChain.empty())
			{
				pelvisBone = pose.Parent(leftLegChain[0]);
			}

			MarkLimb(leftLegChain, EBoneGroup::Thighs, EBoneGroup::Shins, EBoneGroup::Feet);
			MarkLimb(rightLegChain, EBoneGroup::Thighs, EBoneGroup::Shins, EBoneGroup::Feet);
			MarkLimb(leftArmChain, EBoneGroup::UpperArms, EBoneGroup::Forearms, EBoneGroup::Hands);
			MarkLimb(rightArmChain, EBoneGroup::UpperArms, EBoneGroup::Forearms, EBoneGroup::Hands);
			for (int32 i : spineChain) boneGroups[(size_t)i] |= (uint32)EBoneGroup::Spine;
			if (pelvisBone >= 0 && pelvisBone < nBones) boneGroups[(size_t)pelvisBone] |= (uint32)EBoneGroup::Pelvis;

			// The toes are part of the foot and the fingers of the hand. A parent is always before its children
			constexpr uint32 inherited = (uint32)EBoneGroup::Feet | (uint32)EBoneGroup::Hands;
			for (int32 i = 0; i < nBones; i++)
			{
				int32 parent = pose.Parent(i);
				if (parent >= 0 && parent < i)
				{
					boneGroups[(size_t)i] |= boneGroups[(size_t)parent] & inherited;
				}
			}
		}

		// Moves what the rod tesselator built along +z from its origin into the frame, and adds it to the mesh being built as the part
		void EmitRod(IRodTesselator& rod, IMeshBuilder& mb, cr_m4x4 frame, EBoneMeshPart part)
		{
			rod.TransformVertices(frame);

			VertexTriangle t;
			while (rod.PopNextTriangle(t))
			{
				mb.AddTriangleEx(t);
				boneTriangles.push_back(BoneTriangle{ t.a.position, t.b.position, t.c.position, part });
			}
		}

		void SetRodMaterial(IRodTesselator& rod, RGBAb colour)
		{
			auto material = MaterialVertexData::Untextured(colour, BONE_GLOSS);
			rod.SetMaterialBottom(material);
			rod.SetMaterialMiddle(material);
			rod.SetMaterialTop(material);
		}

		// A ball whose centre is at z in the frame. A sphere is centred one radius on from the origin
		void AddBall(IRodTesselator& rod, IMeshBuilder& mb, cr_m4x4 frame, float z, float radius, bool isLit)
		{
			rod.Clear();
			rod.UseSmoothNormals();
			SetRodMaterial(rod, isLit ? HIGHLIGHT_JOINT_COLOUR : JOINT_COLOUR);
			rod.SetOrigin(Vec3{ 0, 0, z - radius });
			rod.AddSphere(Metres{ radius }, 4, 6);
			EmitRod(rod, mb, frame, isLit ? EBoneMeshPart::HighlightedBone : EBoneMeshPart::Bone);
		}

		// Adds an octahedral bone from a to b, and a ball at b, and at a if isBallAtStart, to the mesh being built, with the platform's rod tesselator. The lit parts are in the colours of the highlight
		void AddBone(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, bool isBallAtStart, bool isBoneLit, bool isEndLit, bool isStartLit)
		{
			// The rod tesselator builds along +z from its origin, so the bone is built along z and put in a frame whose z is along the bone, at a
			Matrix4x4 frame;
			float length;
			if (!Maths::TryGetFrameAlong(a, b, 0.001f, frame, length))
			{
				return;
			}

			float radius = clamp(BONE_RADIUS_FRACTION * length, BONE_MIN_RADIUS, BONE_MAX_RADIUS);
			float ball = JOINT_RADIUS_FRACTION * radius;

			rod.Clear();
			rod.UseFaceNormals();
			rod.SetTubeCaps(false, false);
			rod.SetOrigin(Vec3{ 0, 0, 0 });
			SetRodMaterial(rod, isBoneLit ? HIGHLIGHT_BONE_COLOUR : BONE_COLOUR);
			rod.AddTube(Metres{ BONE_WIDEST_FRACTION * length }, Metres{ 0 }, Metres{ radius }, 4);
			rod.AddTube(Metres{ (1.0f - BONE_WIDEST_FRACTION) * length }, Metres{ radius }, Metres{ 0 }, 4);
			EmitRod(rod, mb, frame, isBoneLit ? EBoneMeshPart::HighlightedBone : EBoneMeshPart::Bone);

			AddBall(rod, mb, frame, length, ball, isEndLit);
			if (isBallAtStart)
			{
				AddBall(rod, mb, frame, 0, ball, isStartLit);
			}
		}

		// ---- The guides of the tunings, in world space ----

		// A thin rod of the guide from a to b, capped at both ends
		void AddGuideRod(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 a, cr_vec3 b)
		{
			Matrix4x4 frame;
			float length;
			if (!Maths::TryGetFrameAlong(a, b, 0.001f, frame, length))
			{
				return;
			}

			rod.Clear();
			rod.UseFaceNormals();
			rod.SetOrigin(Vec3{ 0, 0, 0 });
			SetRodMaterial(rod, GUIDE_COLOUR);
			rod.AddTube(Metres{ length }, Metres{ GUIDE_RADIUS }, Metres{ GUIDE_RADIUS }, 6);
			EmitRod(rod, mb, frame, EBoneMeshPart::Guide);
		}

		void AddGuideBall(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 centre)
		{
			Matrix4x4 frame;
			float length;
			if (!Maths::TryGetFrameAlong(centre, centre + Vec3{ 0, 0, 1.0f }, 0.001f, frame, length))
			{
				return;
			}

			rod.Clear();
			rod.UseSmoothNormals();
			SetRodMaterial(rod, GUIDE_COLOUR);
			rod.SetOrigin(Vec3{ 0, 0, -GUIDE_BALL_RADIUS });
			rod.AddSphere(Metres{ GUIDE_BALL_RADIUS }, 4, 8);
			EmitRod(rod, mb, frame, EBoneMeshPart::Guide);
		}

		// A tick across a bar, along the axis, centred on the point
		void AddGuideTick(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 centre, cr_vec3 axis)
		{
			AddGuideRod(rod, mb, centre - axis * (0.5f * GUIDE_TICK), centre + axis * (0.5f * GUIDE_TICK));
		}

		// An arc of the circle about the centre in the plane of the unit axes u and v, from angle a0 to a1, anticlockwise from u towards v, with a ball at each end
		void AddGuideArc(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 centre, cr_vec3 u, cr_vec3 v, float radius, Radians a0, Radians a1)
		{
			Vec3 last{ 0, 0, 0 };
			for (int32 k = 0; k <= GUIDE_ARC_SEGMENTS; k++)
			{
				Radians theta{ a0.radians + (a1.radians - a0.radians) * (float)k / (float)GUIDE_ARC_SEGMENTS };
				Vec3 p = centre + u * (radius * Cos(theta)) + v * (radius * Sin(theta));
				if (k > 0) AddGuideRod(rod, mb, last, p);
				last = p;
			}

			AddGuideBall(rod, mb, centre + u * (radius * Cos(a0)) + v * (radius * Sin(a0)));
			AddGuideBall(rod, mb, last);
		}

		Vec3 BoneWorld(const Skinning::ISkeletonPose& pose, cr_m4x4 model, int32 bone) const
		{
			return (model * pose.GetBoneWorld(bone)).GetPosition();
		}

		// The height of the bone above the floor as she stands in her bind pose
		float StandingHeight(const Skinning::ISkeletonPose& pose, int32 bone) const
		{
			return config.stage.floorHeight + pose.BindOrigin(bone).z;
		}

		// Under each hip, the arc the ankle swings through, a stride long and as high as the lift. The line on the floor is the longest stride, either side of the hip
		void AddStrideArcs(IRodTesselator& rod, IMeshBuilder& mb, const Skinning::ISkeletonPose& pose, cr_m4x4 model, cr_vec3 forward, EWalkGait gait)
		{
			auto& w = config.walk;
			bool isRun = gait == EWalkGait::Run;
			float top = isRun ? w.runSpeed : w.speed;
			float cycle = isRun ? max(0.05f, w.runStepSeconds - w.runFlightSeconds) : w.stepSeconds + w.doubleSupportSeconds;
			float longest = isRun ? w.runMaxStepMetres : w.maxStepMetres;
			float lift = isRun ? w.runLiftMetres : w.liftMetres;
			float speed = isRun ? clamp(targetSpeed, min(w.runThresholdSpeed, top), top) : (targetSpeed > 0.05f ? min(targetSpeed, top) : top);

			// The body moves a step at each swing, and the swinging foot from a step behind to a step ahead
			float step = min(longest, speed * cycle);
			Vec3 up{ 0, 0, 1.0f };

			const std::vector<int32>* legs[2] = { &leftLegChain, &rightLegChain };
			for (auto* leg : legs)
			{
				if (leg->empty()) continue;

				Vec3 hip = BoneWorld(pose, model, leg->front());
				float ankleHeight = StandingHeight(pose, leg->back());
				Vec3 centre{ hip.x, hip.y, ankleHeight };

				Vec3 last{ 0, 0, 0 };
				for (int32 k = 0; k <= GUIDE_ARC_SEGMENTS; k++)
				{
					float t = (float)k / (float)GUIDE_ARC_SEGMENTS;
					Vec3 p = centre + forward * (step * (2.0f * t - 1.0f)) + up * (lift * Sin(Radians{ PI_F * t }));
					if (k > 0) AddGuideRod(rod, mb, last, p);
					last = p;
				}
				AddGuideBall(rod, mb, centre - forward * step);
				AddGuideBall(rod, mb, centre + up * lift);
				AddGuideBall(rod, mb, last);

				Vec3 onFloor{ hip.x, hip.y, config.stage.floorHeight + 0.006f };
				AddGuideRod(rod, mb, onFloor - forward * longest, onFloor + forward * longest);
			}
		}

		// At each ankle, a fan from the heel strike, toes up, to the toe off, toes down
		void AddFootPitchFans(IRodTesselator& rod, IMeshBuilder& mb, const Skinning::ISkeletonPose& pose, cr_m4x4 model, cr_vec3 forward)
		{
			auto& w = config.walk;
			Vec3 down{ 0, 0, -1.0f };
			Radians toesUp = -w.heelStrikePitch;
			Radians toesDown = w.toeOffPitch;

			const std::vector<int32>* legs[2] = { &leftLegChain, &rightLegChain };
			for (auto* leg : legs)
			{
				if (leg->empty()) continue;
				Vec3 ankle = BoneWorld(pose, model, leg->back());
				AddGuideArc(rod, mb, ankle, forward, down, GUIDE_FOOT_RADIUS, toesUp, toesDown);
				AddGuideRod(rod, mb, ankle, ankle + forward * (GUIDE_FOOT_RADIUS * Cos(toesUp)) + down * (GUIDE_FOOT_RADIUS * Sin(toesUp)));
				AddGuideRod(rod, mb, ankle, ankle + forward * (GUIDE_FOOT_RADIUS * Cos(toesDown)) + down * (GUIDE_FOOT_RADIUS * Sin(toesDown)));
			}
		}

		// From the middle of each leg, forwards to the point the knee bends towards
		void AddKneePoles(IRodTesselator& rod, IMeshBuilder& mb, const Skinning::ISkeletonPose& pose, cr_m4x4 model, cr_vec3 forward)
		{
			const std::vector<int32>* legs[2] = { &leftLegChain, &rightLegChain };
			for (auto* leg : legs)
			{
				if (leg->size() < 2) continue;
				Vec3 middle = (BoneWorld(pose, model, leg->front()) + BoneWorld(pose, model, leg->back())) * 0.5f;
				Vec3 pole = middle + forward * config.walk.kneePoleMetres;
				AddGuideRod(rod, mb, middle, pole);
				AddGuideBall(rod, mb, pole);
			}
		}

		// The bars ahead of the pelvis: the rise and fall of the walk or the run, the sway to either side, and the dip of a landing
		void AddPelvisBar(IRodTesselator& rod, IMeshBuilder& mb, const Skinning::ISkeletonPose& pose, cr_m4x4 model, cr_vec3 forward, cr_vec3 left, EWalkGuide guide, EWalkGait gait)
		{
			if (pelvisBone < 0) return;

			auto& w = config.walk;
			Vec3 pelvis = BoneWorld(pose, model, pelvisBone);
			float standing = StandingHeight(pose, pelvisBone);
			Vec3 base = Vec3{ pelvis.x, pelvis.y, standing } + forward * GUIDE_AHEAD;
			Vec3 up{ 0, 0, 1.0f };

			if (guide == EWalkGuide::PelvisForwardBar)
			{
				// The pelvis is pelvisForwardMetres ahead of the place over the feet, which the walk centres the stride on
				Vec3 under{ pelvis.x, pelvis.y, config.stage.floorHeight + 0.006f };
				Vec3 centre = under - forward * w.pelvisForwardMetres;
				AddGuideRod(rod, mb, pelvis, under);
				AddGuideRod(rod, mb, centre, under);
				AddGuideBall(rod, mb, under);
				AddGuideBall(rod, mb, pelvis);
				AddGuideTick(rod, mb, centre, left);
				return;
			}

			if (guide == EWalkGuide::PelvisSwayBar)
			{
				Vec3 centre = Vec3{ pelvis.x, pelvis.y, pelvis.z } + forward * GUIDE_AHEAD;
				AddGuideRod(rod, mb, centre - left * w.shiftMetres, centre + left * w.shiftMetres);
				AddGuideBall(rod, mb, centre - left * w.shiftMetres);
				AddGuideBall(rod, mb, centre + left * w.shiftMetres);
				AddGuideTick(rod, mb, centre, up);
				return;
			}

			float low, high;
			if (guide == EWalkGuide::PelvisDipBar)
			{
				float dip = min(w.maxLandingDipMetres, w.landingDipMetres * w.runLandingImpact);
				low = -dip;
				high = 0;
			}
			else if (gait == EWalkGait::Run)
			{
				float middle = -w.runCrouchMetres;
				low = middle - 0.5f * w.runBounceMetres;
				high = middle + 0.5f * w.runBounceMetres;
			}
			else
			{
				low = -w.crouchMetres;
				high = low + w.bobMetres;
			}

			// From standing height down to the lowest the setting takes her, with ticks at standing, and at either end of the span
			AddGuideRod(rod, mb, base + up * max(0.0f, high), base + up * low);
			AddGuideTick(rod, mb, base, left);
			AddGuideTick(rod, mb, base + up * low, left);
			AddGuideTick(rod, mb, base + up * high, left);
			AddGuideBall(rod, mb, base + up * low);
			AddGuideBall(rod, mb, base + up * high);
		}

		// The lean of the torso about the pelvis, against the upright: forwards for the pitch, to either side for the bank
		void AddTorsoFan(IRodTesselator& rod, IMeshBuilder& mb, const Skinning::ISkeletonPose& pose, cr_m4x4 model, cr_vec3 forward, cr_vec3 left, EWalkGuide guide)
		{
			if (pelvisBone < 0) return;

			auto& w = config.walk;
			Vec3 pelvis = BoneWorld(pose, model, pelvisBone);
			float length = 0.5f;
			if (!spineChain.empty())
			{
				length = max(0.3f, Length(BoneWorld(pose, model, spineChain.back()) - pelvis) + 0.15f);
			}

			Vec3 up{ 0, 0, 1.0f };
			AddGuideRod(rod, mb, pelvis, pelvis + up * length);

			if (guide == EWalkGuide::TorsoRollArc)
			{
				// The bank of a turn at the walk's speed and turn rate, or the most the torso rolls
				float centripetal = w.speed * Radians(w.turnRate).radians;
				float roll = (tuning == EWalkTuning::MaxLeanRoll) ? w.maxLeanRoll.degrees : min(w.bankPerAcceleration.degrees * centripetal, w.maxLeanRoll.degrees);
				Radians r = Degrees{ roll };
				AddGuideArc(rod, mb, pelvis, up, left, 0.8f * length, Radians{ -r.radians }, r);
				AddGuideRod(rod, mb, pelvis, pelvis + (up * Cos(r) + left * Sin(r)) * length);
				AddGuideRod(rod, mb, pelvis, pelvis + (up * Cos(r) - left * Sin(r)) * length);
				return;
			}

			// The lean of running fully, of acceleration at the walk's or the run's rate, or the most the torso pitches
			float pitch;
			switch (tuning)
			{
			case EWalkTuning::RunLean: pitch = w.runLean.degrees; break;
			case EWalkTuning::WalkLean: pitch = w.walkLean.degrees; break;
			case EWalkTuning::LeanPerAcceleration: pitch = w.leanPerAcceleration.degrees * w.acceleration; break;
			case EWalkTuning::RunAcceleration: pitch = w.runLean.degrees + w.leanPerAcceleration.degrees * w.runAcceleration; break;
			default: pitch = w.maxLeanPitch.degrees; break;
			}
			pitch = clamp(pitch, -w.maxLeanPitch.degrees, w.maxLeanPitch.degrees);

			Radians p = Degrees{ pitch };
			Radians most = w.maxLeanPitch;
			AddGuideArc(rod, mb, pelvis, up, forward, 0.8f * length, Radians{ 0 }, p);
			AddGuideRod(rod, mb, pelvis, pelvis + (up * Cos(p) + forward * Sin(p)) * length);
			AddGuideTick(rod, mb, pelvis + (up * Cos(most) + forward * Sin(most)) * length, left);
		}

		// From each shoulder, the arc the hand swings through, hanging below it and out to its side
		void AddArmSwingArcs(IRodTesselator& rod, IMeshBuilder& mb, const Skinning::ISkeletonPose& pose, cr_m4x4 model, cr_vec3 forward, cr_vec3 left, EWalkGait gait)
		{
			auto& w = config.walk;
			bool isRun = gait == EWalkGait::Run;
			float swing = isRun ? w.runArmSwingMetres : w.armSwingMetres;
			float hangFraction = isRun ? w.runArmHangFraction : w.armHangFraction;
			Vec3 up{ 0, 0, 1.0f };

			struct Arm { const std::vector<int32>* chain; float side; };
			Arm arms[2] = { { &leftArmChain, 1.0f }, { &rightArmChain, -1.0f } };
			for (auto& arm : arms)
			{
				auto& chain = *arm.chain;
				if (chain.size() < 2) continue;

				float armLength = 0;
				for (size_t i = 1; i < chain.size(); i++)
				{
					armLength += Length(pose.BindOrigin(chain[i]) - pose.BindOrigin(chain[i - 1]));
				}

				float hang = hangFraction * armLength;
				float reach = min(swing, 0.95f * hang);
				Vec3 shoulder = BoneWorld(pose, model, chain.front());
				Vec3 pivot = shoulder + left * (arm.side * w.armOutwardsMetres);

				Vec3 last{ 0, 0, 0 };
				for (int32 k = 0; k <= GUIDE_ARC_SEGMENTS; k++)
				{
					float s = reach * (2.0f * (float)k / (float)GUIDE_ARC_SEGMENTS - 1.0f);
					Vec3 p = pivot + forward * s - up * sqrtf(max(hang * hang - s * s, 0.0f));
					if (k > 0) AddGuideRod(rod, mb, last, p);
					else AddGuideRod(rod, mb, shoulder, p);
					last = p;
				}
				AddGuideRod(rod, mb, shoulder, last);
				AddGuideBall(rod, mb, pivot - up * hang);
			}
		}

		// The guide of the active tuning, sized by the walk settings as they are now
		void AddGuide(IRodTesselator& rod, IMeshBuilder& mb, const Skinning::ISkeletonPose& pose, cr_m4x4 model)
		{
			auto& spec = GetWalkTuning(tuning);
			Vec3 forward = NormalizeOr(Vec3{ status.forward.x, status.forward.y, 0 }, Vec3{ 1, 0, 0 });
			Vec3 left = Cross(Vec3{ 0, 0, 1.0f }, forward);

			switch (spec.guide)
			{
			case EWalkGuide::StrideArc: AddStrideArcs(rod, mb, pose, model, forward, spec.gait); break;
			case EWalkGuide::FootPitchArc: AddFootPitchFans(rod, mb, pose, model, forward); break;
			case EWalkGuide::KneePole: AddKneePoles(rod, mb, pose, model, forward); break;
			case EWalkGuide::PelvisRiseBar:
			case EWalkGuide::PelvisForwardBar:
			case EWalkGuide::PelvisSwayBar:
			case EWalkGuide::PelvisDipBar: AddPelvisBar(rod, mb, pose, model, forward, left, spec.guide, spec.gait); break;
			case EWalkGuide::TorsoPitchArc:
			case EWalkGuide::TorsoRollArc: AddTorsoFan(rod, mb, pose, model, forward, left, spec.guide); break;
			case EWalkGuide::ArmSwingArc: AddArmSwingArcs(rod, mb, pose, model, forward, left, spec.gait); break;
			default: break;
			}
		}

		// Builds the bone mesh from her pose as it is now, in world space, when it is drawn and her pose, the highlight or the walk settings have changed since it was last built: the bones if they show, with those the active tuning moves lit,
		// and the guide of the tuning if it has one
		void BuildBonesIfStale()
		{
			if (!isBoneMeshInScene || !isBoneMeshStale)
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

			// A segment from a parent's joint to its child's is the parent bone as it is seen, so it is lit if the parent is in a group of the tuning. A joint ball is lit with the bone that ends there, or if its own bone is in a group
			uint32 lit = tuning != EWalkTuning::None ? GetWalkTuning(tuning).boneGroups : 0;
			bool hasGroups = boneGroups.size() == boneParents.size();

			mb.Begin(to_fstring(BONES_MESH));
			boneTriangles.clear();
			int32 segments = 0;
			int32 litSegments = 0;
			for (int32 i = 0; areBonesDrawn && i < (int32)boneParents.size(); i++)
			{
				int32 parent = boneParents[i];
				if (parent < 0) continue;

				Vec3 a = (model * pose->GetBoneWorld(parent)).GetPosition();
				Vec3 b = (model * pose->GetBoneWorld(i)).GetPosition();

				// The joint a bone starts at has a ball of its own if no drawn bone ends there, as at the pelvis, from which the spine and the legs start. Only the first bone from it draws it
				bool isBallAtStart = !isDrawnJoint[parent];
				if (isBallAtStart) isDrawnJoint[parent] = 1;

				bool isBoneLit = hasGroups && (boneGroups[(size_t)parent] & lit) != 0;
				bool isEndLit = isBoneLit || (hasGroups && (boneGroups[(size_t)i] & lit) != 0);
				AddBone(rod, mb, a, b, isBallAtStart, isBoneLit, isEndLit, isBoneLit);
				segments++;
				if (isBoneLit) litSegments++;
			}

			size_t beforeGuide = boneTriangles.size();
			if (isGuideDrawn)
			{
				AddGuide(rod, mb, *pose, model);
			}
			rod.Clear();

			if (boneTriangles.empty())
			{
				float z = config.stage.floorHeight - 0.02f;
				AddQuad(mb, { 0, 0, z }, { 0.01f, 0, z }, { 0.01f, 0.01f, z }, { 0, 0.01f, z }, { 0, 0, 1 }, BONE_COLOUR);
			}

			mb.End(true, false);
			boneSegments = segments;
			highlightedSegments = litSegments;
			guideTriangles = (int32)(boneTriangles.size() - beforeGuide);
			boneMeshBuilds++;
			isBoneMeshStale = false;
		}

		void ApplyDisplay()
		{
			if (hasDoll)
			{
				auto body = API::ForIBodyComponent::Get(bodyId);
				if (body) body->SetTransparency(bodyTransparency);
				for (int32 i = 0; i < appendageEntityCount; i++)
				{
					auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
					if (appendage) appendage->SetTransparency(bodyTransparency);
				}
			}

			bool isDrawn = hasDoll && showBones && bodyTransparency > 0 && !boneParents.empty() && bonesId;
			bool isGuide = hasDoll && bonesId && BodyPose() != nullptr && tuning != EWalkTuning::None && GetWalkTuning(tuning).guide != EWalkGuide::None;
			if (isDrawn != areBonesDrawn || isGuide != isGuideDrawn)
			{
				areBonesDrawn = isDrawn;
				isGuideDrawn = isGuide;
				isBoneMeshStale = true;
			}

			// The guide of an active slider is drawn even when her body is opaque, as it stands out of her
			bool isInScene = areBonesDrawn || isGuideDrawn;
			if (isInScene != isBoneMeshInScene)
			{
				isBoneMeshInScene = isInScene;
				if (!isInScene)
				{
					boneTriangles.clear();
					highlightedSegments = 0;
					guideTriangles = 0;
				}
				RebuildSceneList();
			}

			BuildBonesIfStale();

			// A change of the body's transparency changes whether the garments hide the body triangles they cover, so the covered body is refreshed at once
			UpdateDresser();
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

		// ---- The doll dresser of rococo.apparel.rendering ----

		// Adds the doll dresser component to the body entity of the doll now standing on the stage, after CreateDoll, and gives its dresser the doll and the appendage entities.
		// The previous doll's body entity was deprecated by DestroyDoll, and its dresser component released, before the doll was made again
		void GiveDollToDresser()
		{
			if (!hasDoll || !bodyId) return;
			dresserComponent = Components::API::ForIDollDresserComponent::Add(bodyId);
			if (!dresserComponent)
			{
				Throw(0, "The locomotion stage: the doll dresser component could not be added to the body entity #%llX of the doll. Add it to an active body entity, after the doll dresser component table is linked with LinkDollDresserComponents", (unsigned long long) bodyId.Value());
			}
			dresser = &dresserComponent->Dresser();
			shirt->SetDollDresser(dresser);
			trousers->SetDollDresser(dresser);

			Apparel::DollDescription description;
			ToDollDescription(config.doll, OUT description);
			dresser->SetDollDescription(description);
			dresser->SetAppendages(appendageIds, appendageEntityCount);
			dresserBodyGiven = true;
		}

		// Forgets the doll dresser component of the doll, after its body entity is deprecated, which frees the component and its dresser: the dresser puts the body's own mesh back and takes its garment entities away
		void ReleaseDresserComponent()
		{
			shirt->SetDollDresser(nullptr);
			trousers->SetDollDresser(nullptr);
			dresser = nullptr;
			dresserComponent.Release();
			dresserBodyGiven = false;
		}

		Apparel::Outfit CurrentOutfit() const
		{
			return MakeDressedOutfit(shirtSettings, trousersSettings, solesSettings, tightsSettings, bodywearSettings, showShirt, showTrousers, showSoles, showTights, showBodywear, Apparel::EShirtKind::Skinned);
		}

		bool IsShirtCreated() const { return dresserBodyGiven && (bool)dresser->ShirtEntityId(); }
		bool IsTrousersCreated() const { return dresserBodyGiven && showTrousers && (bool)dresser->TrousersEntityId(); }

		// Gives the doll dresser the clothing as it is now, and refreshes it: AdvanceAnimations, through the doll house, updates every doll dresser component,
		// which makes the garments that changed, layers the shirt with the trousers, poses them, lifts the doll onto its soles and hides the body triangles the garments cover.
		// The step is 0, so the dolls are not advanced again, and the garments are refreshed even while paused. The debug draws are then drawn for the garments as posed and lifted
		void UpdateDresser()
		{
			if (!hasDoll || !dresserBodyGiven)
			{
				PlaceCustomHair();
				return;
			}
			dresser->SetOutfit(CurrentOutfit());
			platform.graphics.scene.AdvanceAnimations(Seconds{ 0.0f });
			shirt->Update(platform, bodyId, shirtSettings);
			trousers->Update(platform, bodyId);
			FollowDollModel(bodyId, shirt->LinkDebugEntityId());
			FollowDollModel(bodyId, shirt->DiagOverlayEntityId());
			FollowDollModel(bodyId, trousers->LinkDebugEntityId());
			if (armour) armour->Update(bodyId);
			const Components::ROID previousButtons = buttons ? buttons->EntityId() : Components::ROID();
			RebuildButtons();
			if (buttons) buttons->Update(bodyId);
			const Components::ROID currentButtons = buttons ? buttons->EntityId() : Components::ROID();
			if (isSceneListed && previousButtons != currentButtons) RebuildSceneList();
			PlaceCustomHair();
	}

		MailFootwearClip MakeMailFootwearClip() const
		{
			MailFootwearClip clip;
			if (showSoles && (solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington || solesSettings.upperStyle == Apparel::EShoeUpperStyle::Sabaton))
			{
				clip.clipWellington = true;
				clip.bootHeight = solesSettings.bootHeight;
				clip.heelElevation = solesSettings.heelElevation;
				if (dresser) dresser->GetBootOpenings(OUT clip.bootOpenings[0], OUT clip.bootOpenings[1]);
			}
			return clip;
		}

		void RebuildArmour()
		{
			if (!armour) armour = CreateArmourRig(platform, "animatrix.stage");
			if (hasDoll && bodyId) armour->Build(bodyId, appendageIds, appendageEntityCount, config.doll, armourSettings, true, MakeMailFootwearClip());
			else armour->Destroy();
		}

		void RebuildButtons()
		{
			if (!buttons) buttons = CreateButtonRig(platform, "animatrix.stage");
			if (hasDoll && bodyId)
			{
				ButtonGarment garment;
				garment.showShirt = showShirt;
				garment.shirt = shirtSettings;
				garment.showBodywear = showBodywear;
				garment.bodywear = bodywearSettings;
				buttons->Build(bodyId, config.doll, armourSettings, garment);
			}
			else if (buttons) buttons->Destroy();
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

			shirt->Destroy(platform);
			trousers->Destroy(platform);
			if (armour) armour->Destroy();
		if (buttons) buttons->Destroy();
			// The doll dresser takes its garments away and puts the body's own mesh back while the body is still there
			if (bodyId && platform.world.ECS.IsActive(bodyId) && dresserBodyGiven)
			{
				Apparel::Outfit none;
				dresser->SetOutfit(none);
				platform.graphics.scene.AdvanceAnimations(Seconds{ 0.0f });
			}
			ReleaseCustomHair();
			ReleaseAppliedHair();
			if (bodyId) platform.world.ECS.Deprecate(bodyId);
			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				if (appendageIds[i]) platform.world.ECS.Deprecate(appendageIds[i]);
				appendageIds[i] = ROID();
			}

			// The body entity is deprecated, so releasing the Ref frees its doll dresser component now
			ReleaseDresserComponent();
			bodyId = ROID();
			appendageEntityCount = 0;
			hasDoll = false;
			dollGeneration++;
			bodySubModel = "";
			bodyMeshName = "";
			boneParents.clear();
			boneTriangles.clear();
			boneSegments = 0;
			areBonesDrawn = false;
			hasModelMetrics = false;
			modelHeightMetres = 0.0f;
			modelWeightKg = 0.0f;
			modelOpenBoundaryEdges = 0;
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

				// After SetSectionTextures, which gives the section the maps the eyeball shader samples
				if (s.eye && s.colour.length() > 0 && AssetExists(s.colour))
				{
					platform.world.dollHouseSupervisor.SetSectionEyeShading(dollModelId, subModel, s.index, true);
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
				if (!isHotReloadingDoll) Throw(0, "%s", msg);
				return;
			}

			try
			{
				dollModelId = dolls.LoadDoll(to_fstring(doll.path));
				ApplySkinFolds();
				ApplySections();
				// Always applied: the loaded model is cached and may still carry an earlier morph, which all-zero controls must restore away
				ApplyCurrentMorphToModel();

				Matrix4x4 model = Maths::GetHeadingMatrix(doll.modelForward, Degrees{ direction > 0 ? 0.0f : 180.0f }, StartPosition());

				HString meshName;
				{
					HStringPopulator populator(meshName);
					dolls.AppendDollSkinnedMeshName(populator, dollModelId, to_fstring(doll.body), 0);
				}
				bodyId = CreateBody(model, meshName);
				dolls.BindSkinnedBody(bodyId, dollModelId, to_fstring(doll.body));
				bodySubModel = doll.body;
				bodyMeshName = meshName;

				for (int32 i = 0; i < doll.appendageCount; i++)
				{
					auto subModel = to_fstring(doll.appendages[i]);
					meshName = "";
					{
						HStringPopulator populator(meshName);
						dolls.AppendDollSkinnedMeshName(populator, dollModelId, subModel, 0);
					}
					ROID id = CreateBody(model, meshName);
					appendageSubModels[appendageEntityCount] = doll.appendages[i];
					appendageMeshNames[appendageEntityCount] = meshName;
					appendageIsHair[appendageEntityCount] = IsAppendageHair(doll.appendages[i].c_str());
					appendageIds[appendageEntityCount++] = id;
					dolls.BindSkinnedBody(id, dollModelId, subModel);
				}

				dolls.SetIKForward(bodyId, doll.modelForward);
				for (int32 i = 0; i < appendageEntityCount; i++)
				{
					dolls.FollowIK(appendageIds[i], bodyId);
				}

				ConfigureWalk();
				hasDoll = true;
				dollGeneration++;
				ComputeModelMetrics();
				StartWalkFromRest();
			}
			catch (IException& ex)
			{
				char msg[1024];
				SafeFormat(msg, "Doll %s: %s", doll.path.c_str(), ex.Message());
				dollError = msg;
				DestroyDoll();
				if (!isHotReloadingDoll) Throw(ex.ErrorCode(), "%s", msg);
			}
		}

		// Excludes hidden overlays, alpha-clipped cards (such as eyelashes or hair), two-sided sheets and hair-shaded sections
		bool IsSkinSectionEligible(cstr subModelName, int32 sectionIndex) const
		{
			for (int32 i = 0; i < config.doll.sectionCount; i++)
			{
				const auto& sec = config.doll.sections[i];
				if (EqI(sec.subModel.c_str(), subModelName) && sec.index == sectionIndex)
				{
					if (sec.hidden || sec.alphaClip || sec.twoSided || sec.hairTangent.length() > 0)
					{
						return false;
					}
				}
			}
			return true;
		}

		void AppendSubModelSkin(const Dolls::Geometry::ISubModel* subModel, cstr subModelName, std::vector<Vec3>& vertices, std::vector<Maths::Triangulation::IndexTriangle>& triangles) const
		{
			if (!subModel || subModel->GetLODCount() <= 0)
			{
				return;
			}

			const auto& lod = subModel->Lod(0);
			const int32 secCount = lod.GetSectionCount();
			bool anyEligible = false;
			for (int32 si = 0; si < secCount; si++)
			{
				if (IsSkinSectionEligible(subModelName, si))
				{
					anyEligible = true;
					break;
				}
			}
			if (!anyEligible)
			{
				return;
			}

			const auto srcVerts = lod.GetVertexArray();
			if (srcVerts.nElements == 0)
			{
				return;
			}

			const int32 baseVertex = (int32)vertices.size();
			vertices.reserve(vertices.size() + srcVerts.nElements);
			for (size_t vi = 0; vi < srcVerts.nElements; vi++)
			{
				vertices.push_back(srcVerts.data[vi].position);
			}

			for (int32 si = 0; si < secCount; si++)
			{
				if (!IsSkinSectionEligible(subModelName, si))
				{
					continue;
				}
				const auto srcTris = lod.GetSection(si).GetTriangleArray();
				triangles.reserve(triangles.size() + srcTris.nElements);
				for (size_t ti = 0; ti < srcTris.nElements; ti++)
				{
					const auto& tri = srcTris.data[ti];
					triangles.push_back(Maths::Triangulation::IndexTriangle{ baseVertex + tri.A, baseVertex + tri.B, baseVertex + tri.C });
				}
			}
		}

		// Measures the bind-pose body skin mesh (body + eligible skin appendages, excluding hair/overlays/apparel) as the doll model holds it now,
		// so a model morph that is applied is included. Called when the doll loads and again after each model morph
		void ComputeModelMetrics()
		{
			hasModelMetrics = false;
			modelHeightMetres = 0.0f;
			modelWeightKg = 0.0f;
			modelOpenBoundaryEdges = 0;

			if (!hasDoll)
			{
				return;
			}

			std::vector<Vec3> vertices;
			std::vector<Maths::Triangulation::IndexTriangle> triangles;

			if (auto bodySkel = API::ForISkeletonComponent::Get(bodyId))
			{
				AppendSubModelSkin(bodySkel->DollSubModel(), bodySubModel.c_str(), vertices, triangles);
			}

			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				if (auto appSkel = API::ForISkeletonComponent::Get(appendageIds[i]))
				{
					AppendSubModelSkin(appSkel->DollSubModel(), appendageSubModels[i].c_str(), vertices, triangles);
				}
			}

			constexpr double WATER_DENSITY_KG_PER_M3 = 1000.0;
			Maths::TriangleMeshMetrics metrics;
			if (Maths::MeasureTriangleMesh(vertices.data(), (int32)vertices.size(), triangles.data(), (int32)triangles.size(), OUT metrics))
			{
				hasModelMetrics = true;
				modelHeightMetres = metrics.maxBounds.z - metrics.minBounds.z;
				modelWeightKg = (float)(metrics.volume * WATER_DENSITY_KG_PER_M3);
				modelOpenBoundaryEdges = metrics.openBoundaryEdges;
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
			Matrix4x4 model = Maths::GetHeadingMatrix(config.doll.modelForward, Degrees{ status.heading.degrees }, start);

			dolls.StopWalk(bodyId);
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body) body->SetModelMatrix(model);
			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
				if (appendage) appendage->SetModelMatrix(model);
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
			// The garments are posed once a frame by UpdateDresser, after the walk steps. Posing them on every step
			// rebuilt the shirt's Phong-tessellated draw arrays for poses that are never drawn, and a slow frame takes several steps.
			struct RestoreDresserUpdates
			{
				~RestoreDresserUpdates() { Apparel::SetDollDresserPostPoseUpdatesEnabled(true); }
			} restoreDresserUpdates;
			Apparel::SetDollDresserPostPoseUpdatesEnabled(false);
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

			if (isFaceView)
			{
				UpdateFaceCamera(realDt);
				return;
			}

			Vec3 focus = hasDoll ? status.root : Vec3{ StartPosition().x, 0, st.floorHeight };
			Vec3 target{ focus.x, focus.y, st.floorHeight + st.cameraHeight };

			float k = isCameraSnapped ? Maths::Smoothing::GetEaseFraction(8.0f, realDt) : 1.0f;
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
			Vec3 forward = NormalizeOr(cameraTarget - cameraEye, Vec3{ 1, 0, 0 });
			Vec3 right = NormalizeOr(Cross(forward, Vec3{ 0, 0, 1 }), Vec3{ 1, 0, 0 });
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
		// False while another mode's scene, such as the Weapons mode's, is on show. The stages share the one scene builder,
		// so rebuilding this stage's list then would replace that scene with the track and its doll
		bool isSceneListed = true;

		void SetSceneListed(bool isListed) override
		{
			isSceneListed = isListed;
		}

		void RebuildSceneList()
		{
			if (!isSceneListed) return;
			// Before the stage is built its track, markers and steps do not exist yet, and settings can arrive before then (the clothing gloss of the config at start)
			if (!trackId || !markersId || !stepsId) return;
			auto& sb = platform.graphics.scene.Builder();
			sb.Clear();
			sb.AddStatics(trackId);
			sb.AddStatics(markersId);
			sb.AddStatics(stepsId);

			if (hasDoll)
			{
				sb.AddDynamicObject(bodyId);
				for (int32 i = 0; i < appendageEntityCount; i++)
				{
					if ((customHairActive || appliedHairCount > 0) && appendageIsHair[i]) continue;
					sb.AddDynamicObject(appendageIds[i]);
				}
				if (customHairActive && customHairEntityId)
				{
					sb.AddDynamicObject(customHairEntityId);
				}
				for (int32 i = 0; i < appliedHairCount; i++)
				{
					if (appliedHairIds[i]) sb.AddDynamicObject(appliedHairIds[i]);
				}
				// The garments the doll dresser shows: the shirt, the trousers and the soles
				if (dresserBodyGiven)
				{
					// Unskinned garments stay in statics; GPU-skinned garments (tights, bodywear, sabatons) go in dynamics so the scene binds their shared bone palette and casts skinned shadows
					Components::ROID solesId = dresser->IsSolesGpuSkinned() ? dresser->SolesEntityId() : Components::ROID();
					Components::ROID tightsId = dresser->TightsEntityId();
					Components::ROID bodywearId = dresser->BodywearEntityId();
					const Apparel::IDollDresser* bodywearDresser = dresser;
					dresser->ForEachGarment([&sb, solesId, tightsId, bodywearId, bodywearDresser](Components::ROID garmentId)
					{
						if (!garmentId) return;
						if ((solesId && garmentId == solesId) || (tightsId && garmentId == tightsId) || (bodywearId && bodywearDresser->IsBodywearEntity(garmentId))) sb.AddDynamicObject(garmentId);
						else sb.AddStatics(garmentId);
					});
				}
				if (IsShirtCreated())
				{
					if (shirt->LinkDebugEntityId())
					{
						sb.AddDynamicObject(shirt->LinkDebugEntityId());
					}
					if (shirt->DiagOverlayEntityId())
					{
						sb.AddDynamicObject(shirt->DiagOverlayEntityId());
					}
				}
				if (showTrousers && trousers->LinkDebugEntityId())
				{
					sb.AddDynamicObject(trousers->LinkDebugEntityId());
				}
				if (armour && (armour->EntityId() || armour->MailEntityId()))
				{
					if (armour->EntityId()) sb.AddDynamicObject(armour->EntityId());
					if (armour->MailEntityId())
					{
						sb.AddDynamicObject(armour->MailEntityId());
					}
				}
				if (buttons && buttons->EntityId())
				{
					sb.AddDynamicObject(buttons->EntityId());
				}
			}
			isLinkDebugInScene = IsShirtCreated() && (bool)shirt->LinkDebugEntityId();
			isShirtDiagInScene = IsShirtCreated() && (bool)shirt->DiagOverlayEntityId();

			if (isBoneMeshInScene)
			{
				sb.AddDynamicObject(bonesId);
			}
		}

		// Puts the track's scene, lights and camera back after another scene, the Weapons mode's, has shown. The walk is as it was left
		void ActivateScene() override
		{
			isSceneListed = true;
			RebuildSceneList();
			SetLights();
			isCameraSnapped = false;
			UpdateCamera(0);
		}

		void Build(const AnimatrixConfig& newConfig) override
		{
			config = newConfig;
			dollGeneration++;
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
			GiveDollToDresser();
			UpdateDresser();
			RebuildArmour();
			ChooseBones();
			areBonesDrawn = false;
			isGuideDrawn = false;
			isBoneMeshInScene = false;
			boneTriangles.clear();
			highlightedSegments = 0;
			guideTriangles = 0;
			RebuildSceneList();
			ApplyDisplay();
			SetLights();
			UpdateCamera(0);
		}

		static bool SameDoll(const DollSettings& a, const DollSettings& b)
		{
			if (!Eq(a.path, b.path) || !Eq(a.body, b.body) || a.appendageCount != b.appendageCount || a.sectionCount != b.sectionCount) return false;
			for (int32 i = 0; i < a.appendageCount; i++) if (!Eq(a.appendages[i], b.appendages[i])) return false;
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
			dollGeneration++;
			config.doll.pelvis = newConfig.doll.pelvis;

			if (old.stage.camera != newConfig.stage.camera) cameraMode = newConfig.stage.camera;
			if (old.stage.viewYaw.degrees != newConfig.stage.viewYaw.degrees) viewYaw = Maths::WrapToFullTurn(newConfig.stage.viewYaw);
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

			// The guide of an active slider is sized by the walk settings
			isBoneMeshStale = true;
			BuildBonesIfStale();
			return false;
		}

		void Update(Seconds dt) override
		{
			float realDt = clamp((float)dt, 0.0f, 0.25f);

			// The turntable runs in real time, paused or not
			if (isSpinning)
			{
				viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees + SPIN_DEGREES_PER_SECOND * realDt });
			}

			if (!isPaused && !isFaceView)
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

			UpdateDresser();
			SyncLinkDebugScene();
			UpdateCamera(realDt);
			UpdateLights();
			BuildBonesIfStale();
		}

		// The single step is not slow motion: it is always one fixed step, whatever the time scale
		void SingleStep() override
		{
			AdvanceBy(config.playback.fixedStepSeconds);
			UpdateDresser();
			SyncLinkDebugScene();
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

		// The debug rods are made by the shirt's update, so the scene list is rebuilt once they exist
		void SyncLinkDebugScene()
		{
			bool wantLink = IsShirtCreated() && (bool)shirt->LinkDebugEntityId();
			bool wantDiag = IsShirtCreated() && (bool)shirt->DiagOverlayEntityId();
			if (wantLink != isLinkDebugInScene || wantDiag != isShirtDiagInScene) RebuildSceneList();
		}

		void SetSkinLinkDebug(int32 mode) override
		{
			skinLinkDebug = clamp(mode, 0, 2);
			shirt->SetLinkDebugMode((ESkinLinkDebug)skinLinkDebug);
			if (skinLinkDebug != 0 && !showShirt)
			{
				SetShowShirt(true);
			}
			UpdateDresser();
			SyncLinkDebugScene();
		}

		void SetShirtDiagOverlay(bool isOn) override
		{
			isShirtDiag = isOn;
			shirt->SetDiagOverlay(isShirtDiag);
			if (isShirtDiag && !showShirt)
			{
				SetShowShirt(true);
			}
			UpdateDresser();
			SyncLinkDebugScene();
		}

		bool DumpShirtSnapshot(OUT char* outPath, size_t outPathCapacity, OUT char* outError, size_t outErrorCapacity) const override
		{
			if (!hasDoll || !IsShirtCreated())
			{
				if (outError && outErrorCapacity > 0) Strings::SafeFormat(outError, outErrorCapacity, "turn on Shirt before dumping");
				return false;
			}
			return shirt->DumpSnapshot(config.doll.path.c_str(), shirtSettings, outPath, outPathCapacity, outError, outErrorCapacity);
		}


		void SetTrouserSkinLinkDebug(int32 mode) override
		{
			trouserSkinLinkDebug = clamp(mode, 0, 2);
			trousers->SetLinkDebugMode((ESkinLinkDebug)trouserSkinLinkDebug);
			UpdateDresser();
			RebuildSceneList();
		}

		void SetShowSoles(bool isShown) override
		{
			if (showSoles == isShown) return;
			bool wasWellington = showSoles && solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington;
			showSoles = isShown;
			bool isWellington = showSoles && solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington;
			UpdateDresser();
			if (wasWellington != isWellington && armourSettings.mailType != ArmourSettings::EMailType::None) RebuildArmour();
			RebuildSceneList();
		}

		void SetSolesSettings(const ShoeSettings& settings) override
		{
			// The doll dresser decides from the settings whether the soles are made again or only given their new appearance
			bool wasWellington = showSoles && solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington;
			float oldBootHeight = solesSettings.bootHeight;
			float oldHeelElevation = solesSettings.heelElevation;
			solesSettings = settings;
			bool isWellington = showSoles && solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington;
			bool mailClipChanged = (wasWellington != isWellington) ||
				(isWellington && (fabsf(solesSettings.bootHeight - oldBootHeight) > 1.0e-5f || fabsf(solesSettings.heelElevation - oldHeelElevation) > 1.0e-5f));
			UpdateDresser();
			if (mailClipChanged && armourSettings.mailType != ArmourSettings::EMailType::None) RebuildArmour();
			RebuildSceneList();
		}

		void SetShowTrousers(bool isShown) override
		{
			if (showTrousers == isShown) return;
			showTrousers = isShown;
			UpdateDresser();
			RebuildSceneList();
		}

		void SetShowTights(bool isShown) override
		{
			if (showTights == isShown) return;
			showTights = isShown;
			UpdateDresser();
			RebuildSceneList();
		}

		void SetTightsSettings(const TightsSettings& settings, bool showIfOff) override
		{
			tightsSettings = settings;
			if (!showTights)
			{
				if (showIfOff) SetShowTights(true);
				return;
			}
			UpdateDresser();
			RebuildSceneList();
		}

		void SetShowBodywear(bool isShown) override
		{
			if (showBodywear == isShown) return;
			showBodywear = isShown;
			UpdateDresser();
			RebuildSceneList();
		}

		void SetBodywearSettings(const BodywearSettings& settings, bool showIfOff) override
		{
			bodywearSettings = settings;
			if (!showBodywear)
			{
				if (showIfOff) SetShowBodywear(true);
				return;
			}
			UpdateDresser();
			RebuildSceneList();
		}

		void SetTrousersSettings(const TrousersSettings& settings, bool showIfOff) override
		{
			bool geometryChanged = settings.length != trousersSettings.length || fabsf(settings.fit - trousersSettings.fit) > 1.0e-4f;
			bool wasCreated = IsTrousersCreated();
			trousersSettings = settings;
			if (!showTrousers)
			{
				if (showIfOff) SetShowTrousers(true);
				return;
			}
			if (!hasDoll) return;
			UpdateDresser();
			if (geometryChanged || !wasCreated) RebuildSceneList();
		}

		void SetShowShirt(bool isShown) override
		{
			// A shirt that is on but not created, such as one whose doll was rebuilt, is made again rather than left missing
			if (showShirt == isShown && (!isShown || !hasDoll || IsShirtCreated())) return;
			showShirt = isShown;
			UpdateDresser();
			RebuildSceneList();
		}

		void SetShirtSleeveColour(EGarmentColour colour) override
		{
			shirtSettings.sleeveColour = colour;
			if (!showShirt)
			{
				SetShowShirt(true);
				return;
			}
			if (hasDoll && IsShirtCreated())
			{
				UpdateDresser();
			}
		}

		void SetPaintedTriangles(Apparel::EGarmentPaintTarget target, const Apparel::TriangleColourOverride* overrides, int32 count) override
		{
			if (dresser) dresser->SetPaintedTriangles(target, overrides, count);
		}

		void SetShirtSettings(const ShirtSettings& settings, bool showIfOff) override
		{
			bool geometryChanged =
				fabsf(shirtSettings.fit - settings.fit) > 1.0e-4f ||
				fabsf(shirtSettings.lengthBelowWaist - settings.lengthBelowWaist) > 1.0e-4f ||
				fabsf(shirtSettings.sleeveLength - settings.sleeveLength) > 1.0e-4f ||
				fabsf(shirtSettings.upperArmTaper - settings.upperArmTaper) > 1.0e-4f ||
				fabsf(shirtSettings.wristTaper - settings.wristTaper) > 1.0e-4f ||
				fabsf(shirtSettings.cuffHeight - settings.cuffHeight) > 1.0e-4f ||
				shirtSettings.collar != settings.collar ||
				shirtSettings.front != settings.front ||
				(shirtSettings.boning == EShirtBoning::Princess) != (settings.boning == EShirtBoning::Princess) ||
				!((shirtSettings.boning == EShirtBoning::None && settings.boning == EShirtBoning::None) ||
					(shirtSettings.boning == settings.boning && fabsf(shirtSettings.boningStiffness - settings.boningStiffness) <= 1.0e-3f));
			bool wasCreated = IsShirtCreated();
			shirtSettings = settings;
			if (!showShirt)
			{
				if (showIfOff) SetShowShirt(true);
				return;
			}
			if (!hasDoll) return;
			// The doll dresser makes the shirt again only when its shape changed, and otherwise puts the new colours, gloss, weave and mesh density on the existing shirt
			UpdateDresser();
			if (geometryChanged || !wasCreated) RebuildSceneList();
		}

		int32 BoneMeshTriangleCount() const override
		{
			return isBoneMeshInScene ? (int32)boneTriangles.size() : 0;
		}

		EBoneMeshPart BoneMeshTrianglePart(int32 index) const override
		{
			if (!isBoneMeshInScene || index < 0 || index >= (int32)boneTriangles.size())
			{
				return EBoneMeshPart::Bone;
			}
			return boneTriangles[(size_t)index].part;
		}

		void SetTuningHighlight(EWalkTuning newTuning) override
		{
			if (newTuning != EWalkTuning::None && ((int32)newTuning < 0 || (int32)newTuning >= (int32)EWalkTuning::Count))
			{
				newTuning = EWalkTuning::None;
			}

			if (newTuning == tuning)
			{
				return;
			}

			tuning = newTuning;
			isBoneMeshStale = true;
			ApplyDisplay();
		}

		bool TrySetWalkSettings(const Dolls::IK::WalkSettings& walk, HString& error) override
		{
			bool isPelvisMoved = walk.pelvisForwardMetres != config.walk.pelvisForwardMetres;
			if (hasDoll)
			{
				try
				{
					WalkConfig wc;
					ToWalkConfig(walk, wc);
					platform.world.dollHouse.SetWalkSettings(bodyId, wc);
				}
				catch (IException& ex)
				{
					error = ex.Message();
					return false;
				}
			}

			config.walk = walk;

			// Paused, the pelvis goes to its new place over her feet at once: the doll house does nothing for a step of 0, so the walk takes a step of a tenth of a millisecond, too short to move her feet
			if (hasDoll && isPaused && isPelvisMoved)
			{
				AdvanceBy(REPOSE_SECONDS);
			}

			// The guide is sized by the settings, so it follows the slider at once, paused or not
			if (isGuideDrawn)
			{
				isBoneMeshStale = true;
				BuildBonesIfStale();
			}
			return true;
		}

		bool TryGetBoneMeshTriangle(int32 index, Vec3& a, Vec3& b, Vec3& c) const override
		{
			if (!isBoneMeshInScene || index < 0 || index >= (int32)boneTriangles.size())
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

			Matrix4x4 model = Maths::GetHeadingMatrix(config.doll.modelForward, Degrees{ direction > 0 ? 0.0f : 180.0f }, StartPosition());
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body) body->SetModelMatrix(model);
			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
				if (appendage) appendage->SetModelMatrix(model);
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
			viewYaw = Maths::WrapToFullTurn(yaw);
		}

		void RotateViewBy(Degrees turn) override
		{
			viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees + turn.degrees });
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
			viewYaw = Maths::WrapToFullTurn(config.stage.viewYaw);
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

		void ApplyCurrentMorphToModel()
		{
			if (!dollModelId) return;
			auto& doll = config.doll;
			Dolls::DollMorphLandmarks landmarks{};
			landmarks.bodySubModel = to_fstring(doll.body);
			landmarks.modelForward = doll.modelForward;
			landmarks.pelvisBone = to_fstring(doll.pelvis);
			landmarks.leftLeg = to_fstring(doll.leftLeg);
			landmarks.rightLeg = to_fstring(doll.rightLeg);
			landmarks.leftArm = to_fstring(doll.leftArm);
			landmarks.rightArm = to_fstring(doll.rightArm);
			landmarks.headChain = doll.gaze.isDefined ? doll.gaze.headChain.c_str() : "";
			platform.world.dollHouseSupervisor.ApplyDollMorph(dollModelId, landmarks, modelMorph);
		}

		void SetModelMorph(const DollMorphSettings& morph) override
		{
			modelMorph = morph;
			if (!hasDoll || !dollModelId || !bodyId) return;

			ApplyCurrentMorphToModel();

			auto& doll = config.doll;
			auto& dolls = platform.world.dollHouse;
			dolls.BindSkinnedBody(bodyId, dollModelId, to_fstring(doll.body));
			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				dolls.BindSkinnedBody(appendageIds[i], dollModelId, to_fstring(appendageSubModels[i]));
			}
			dolls.SetIKForward(bodyId, doll.modelForward);
			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				dolls.FollowIK(appendageIds[i], bodyId);
			}
			ConfigureWalk();
			StartWalkFromRest();

			// The morph changed the bind-pose skin, so the height and weight shown are measured again from it
			ComputeModelMetrics();

			if (dresserBodyGiven)
			{
				Apparel::DollDescription description;
				ToDollDescription(config.doll, OUT description);
				dresser->SetDollDescription(description);
				RebuildArmour();
				UpdateDresser();
			}
			isBoneMeshStale = true;
			// The morph changed the bind-pose hair cards, so the applied copy is built again from them
			if (editorHair.kind == EHairEditorCarry::Applied) RebuildAppliedHair();
			RebuildSceneList();
		}

		void SetArmourSettings(const ArmourSettings& settings) override
		{
			armourSettings = settings;
			if (!hasDoll || !bodyId) return;
			RebuildArmour();
			RebuildButtons();
			RebuildSceneList();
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
			t.showShirt = showShirt;
			t.showTrousers = showTrousers;
			t.showTights = showTights;
			t.tights = tightsSettings;
			t.showBodywear = showBodywear;
			t.bodywear = bodywearSettings;
			t.modelMorph = modelMorph;
			t.showSoles = showSoles;
			t.soles = solesSettings;
			t.trouserSkinLinkDebug = trouserSkinLinkDebug;
			t.trousers = trousersSettings;
			t.skinLinkDebug = skinLinkDebug;
			t.isShirtDiag = isShirtDiag;
			t.shirt = shirtSettings;
			t.areBonesDrawn = areBonesDrawn;
			t.boneSegments = areBonesDrawn ? boneSegments : 0;
			t.boneMeshBuilds = boneMeshBuilds;
			t.tuning = tuning;
			t.highlightedSegments = areBonesDrawn ? highlightedSegments : 0;
			t.guideTriangles = isGuideDrawn ? guideTriangles : 0;
			t.hasModelMetrics = hasModelMetrics;
			t.modelHeightMetres = modelHeightMetres;
			t.modelWeightKg = modelWeightKg;
			t.modelOpenBoundaryEdges = modelOpenBoundaryEdges;
			t.armour = armourSettings;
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
				t.pelvisAhead = PelvisAhead();
				t.walkState = (int32)platform.world.dollHouse.GetWalkState(bodyId);
			}
		}

		// The Pelvis bone ahead of the midpoint of the ankles, the last bones of the leg chains, along her heading. 0 without the bones
		float PelvisAhead() const
		{
			auto* pose = BodyPose();
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (!pose || !body || pelvisBone < 0 || leftLegChain.empty() || rightLegChain.empty() || max(pelvisBone, max(leftLegChain.back(), rightLegChain.back())) >= pose->BoneCount())
			{
				return 0;
			}

			cr_m4x4 model = body->Model();
			Vec3 forward = NormalizeOr(Vec3{ status.forward.x, status.forward.y, 0 }, Vec3{ 1, 0, 0 });
			Vec3 feet = (BoneWorld(*pose, model, leftLegChain.back()) + BoneWorld(*pose, model, rightLegChain.back())) * 0.5f;
			return Dot(BoneWorld(*pose, model, pelvisBone) - feet, forward);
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

		Degrees CameraFov() const override
		{
			return isFaceView ? Degrees{ FACE_VIEW_FOV_DEGREES } : config.stage.cameraFov;
		}

		// The camera of the face view: in front of her face, turned and tilted by the drag about the point it looks at, and zoomed by the wheel
		void UpdateFaceCamera(float realDt)
		{
			Vec3 target = TransformPosition(faceViewModel, faceFocus);
			float k = isCameraSnapped ? Maths::Smoothing::GetEaseFraction(12.0f, realDt) : 1.0f;
			facePivot = Lerp(facePivot, target, k);
			isCameraSnapped = true;

			// Heading 0 turns her model forward to +x of the world
			float d = faceDistance * viewZoom;
			Vec3 eyeOffset = TurnAndTilt(Vec3{ d, 0, 0 });
			Vec3 forward = NormalizeOr(-eyeOffset, Vec3{ 1, 0, 0 });
			Vec3 right = NormalizeOr(Cross(forward, Vec3{ 0, 0, 1 }), Vec3{ 1, 0, 0 });

			// Her face is in the centre of the screen, even where the panel covers the right of it, and the turn and tilt orbit the pivot
			cameraTarget = facePivot;
			cameraEye = cameraTarget + eyeOffset;
			Vec3 up = Cross(right, forward);
			Vec3 back = -forward;

			Matrix4x4 rotation = Matrix4x4::Identity();
			rotation.row0 = Vec4{ right.x, up.x, back.x, 0 };
			rotation.row1 = Vec4{ right.y, up.y, back.y, 0 };
			rotation.row2 = Vec4{ right.z, up.z, back.z, 0 };

			Quat q;
			Matrix4x4::GetRotationQuat(rotation, q);

			auto& camera = platform.graphics.camera;
			camera.SetRHProjection(Degrees{ FACE_VIEW_FOV_DEGREES }, 0.02f, 100.0f);
			camera.SetPosition(cameraEye);
			camera.SetOrientation(q);
		}

		void SetFaceView(bool isOn, cr_vec3 modelFocus, float viewDistance) override
		{
			if (isOn)
			{
				if (!isFaceView)
				{
					wasPausedBeforeFaceView = isPaused;
					viewYaw = Degrees{ 0 };
					viewPitch = Degrees{ 0 };
					viewZoom = 1.0f;
					isSpinning = false;
				}

				isFaceView = true;
				faceFocus = modelFocus;
				faceDistance = clamp(viewDistance, 0.1f, 10.0f);

				// She stands at the start, facing along +x, in her bind pose, which is the pose the nodes are placed from
				faceViewModel = Maths::GetHeadingMatrix(config.doll.modelForward, Degrees{ 0.0f }, StartPosition());
				if (hasDoll)
				{
					auto& dolls = platform.world.dollHouse;
					dolls.StopWalk(bodyId);
					auto body = API::ForIBodyComponent::Get(bodyId);
					if (body) body->SetModelMatrix(faceViewModel);
					for (int32 i = 0; i < appendageEntityCount; i++)
					{
						auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
						if (appendage) appendage->SetModelMatrix(faceViewModel);
					}
					dolls.ResetPose(bodyId);
					isBoneMeshStale = true;
				}
				isCameraSnapped = false;
			}
			else if (isFaceView)
			{
				isFaceView = false;
				isPaused = wasPausedBeforeFaceView;
				viewYaw = config.stage.viewYaw;
				viewPitch = Degrees{ 0 };
				viewZoom = 1.0f;
				isCameraSnapped = false;
				direction = 1.0f;
				RestartWalk();
			}
		}

		bool IsFaceView() const override
		{
			return isFaceView;
		}

		// Her model matrix as the renderer draws her face now: the model matrix of the face appendage's body component, or of her body if the face is not a appendage
		bool TryGetFaceViewModelMatrix(Matrix4x4& model) const override
		{
			if (!isFaceView || !hasDoll) return false;
			ROID id = bodyId;
			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				if (config.doll.face.length() > 0 && Eq(appendageSubModels[i], config.doll.face))
				{
					id = appendageIds[i];
					break;
				}
			}

			auto body = API::ForIBodyComponent::Get(id);
			model = body ? body->Model() : faceViewModel;
			return true;
		}

		bool TryGetFaceSkinning(Matrix4x4* boneSkinMatrices, int32* foldTargets, int32 capacity, int32& boneCount) const override
		{
			boneCount = 0;
			if (!hasDoll) return false;

			ROID id = bodyId;
			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				if (config.doll.face.length() > 0 && Eq(appendageSubModels[i], config.doll.face))
				{
					id = appendageIds[i];
					break;
				}
			}

			auto skeleton = API::ForISkeletonComponent::Get(id);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
			if (!pose || !subModel) return false;

			int32 nBones = pose->BoneCount();
			boneCount = nBones;
			if (!boneSkinMatrices && !foldTargets) return true; // The caller only asks for the bone count
			if (!boneSkinMatrices || !foldTargets || capacity < nBones) return false;

			for (int32 b = 0; b < nBones; b++)
			{
				boneSkinMatrices[b] = pose->GetSkinMatrix(b);
			}

			const std::vector<int32>& targets = GetFaceFoldTargets(subModel, nBones);
			memcpy(foldTargets, targets.data(), (size_t)nBones * sizeof(int32));
			return true;
		}

		// The fold targets of her face, from the cache. They are found again only if the face sub model, its bone count or the doll generation is not that of the cache
		template<class TSubModel>
		const std::vector<int32>& GetFaceFoldTargets(const TSubModel* subModel, int32 nBones) const
		{
			if (faceFoldSubModel == (const void*) subModel && faceFoldBoneCount == nBones && faceFoldGeneration == dollGeneration)
			{
				return faceFoldTargets;
			}

			faceFoldTargets.resize((size_t)nBones);
			for (int32 b = 0; b < nBones; b++) faceFoldTargets[b] = b;

			HString patterns;
			for (int32 i = 0; i < config.doll.skinFoldCount; i++)
			{
				auto& f = config.doll.skinFolds[i];
				if (EqI(f.subModel.c_str(), config.doll.face.c_str()))
				{
					char joined[4096];
					SafeFormat(joined, "%s %s", patterns.c_str(), f.helperBones.c_str());
					patterns = joined;
				}
			}

			if (patterns.length() > 0)
			{
				std::vector<int32> targets((size_t)nBones, 0);
				try
				{
					(void) Dolls::Skinning::MapSkinFolds(subModel->GetBoneArray(), patterns.c_str(), targets.data(), nBones);
					faceFoldTargets = targets;
				}
				catch (IException&)
				{
					// The folds were refused when the doll was bound, so this does not happen. Skin unfolded if it does, and the refusal is cached too, so it is not thrown on every call
				}
			}

			faceFoldSubModel = subModel;
			faceFoldBoneCount = nBones;
			faceFoldGeneration = dollGeneration;
			return faceFoldTargets;
		}

		bool TryGetSubModelMeshName(cstr subModel, HString& meshName) const override
		{
			if (!hasDoll || subModel == nullptr) return false;
			if (Eq(bodySubModel, subModel))
			{
				meshName = bodyMeshName;
				return true;
			}
			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				if (Eq(appendageSubModels[i], subModel))
				{
					meshName = appendageMeshNames[i];
					return true;
				}
			}
			return false;
		}

		bool IsAppendageHair(cstr subModel) const
		{
			for (int32 i = 0; i < config.doll.sectionCount; i++)
			{
				if (EqI(config.doll.sections[i].subModel.c_str(), subModel) && (config.doll.sections[i].hairTangent.length() > 0 || (config.doll.sections[i].alphaClip && config.doll.sections[i].twoSided)))
				{
					return true;
				}
			}
			for (cstr p = subModel; p && *p; ++p)
			{
				if ((p[0] == 'h' || p[0] == 'H') && (p[1] == 'a' || p[1] == 'A') && (p[2] == 'i' || p[2] == 'I') && (p[3] == 'r' || p[3] == 'R')) return true;
			}
			return false;
		}

		int32 FindHeadBone() const
		{
			auto skel = API::ForISkeletonComponent::Get(bodyId);
			auto* subModel = skel ? skel->DollSubModel() : nullptr;
			if (!subModel) return -1;
			cstr headBoneName = config.doll.gaze.headChain.c_str();
			for (cstr c = headBoneName; *c; ++c)
			{
				if (*c == ' ' || *c == ',') headBoneName = c + 1;
			}
			if (!*headBoneName) return -1;
			auto bones = subModel->GetBoneArray();
			for (size_t i = 0; i < bones.nElements; i++)
			{
				if (EqI(bones.data[i].boneName, headBoneName)) return (int32)i;
			}
			return -1;
		}

		void ReleaseCustomHair()
		{
			if (customHairEntityId && platform.world.ECS.IsActive(customHairEntityId))
			{
				platform.world.ECS.Deprecate(customHairEntityId);
			}
			customHairEntityId = ROID();
			if (customHairMeshName.length() > 0)
			{
				platform.graphics.meshes.Delete(to_fstring(customHairMeshName));
				customHairMeshName = "";
			}
			customHairActive = false;
		}

		void ReleaseAppliedHair()
		{
			for (int32 i = 0; i < appliedHairCount; i++)
			{
				if (appliedHairIds[i] && platform.world.ECS.IsActive(appliedHairIds[i]))
				{
					platform.world.ECS.Deprecate(appliedHairIds[i]);
				}
				appliedHairIds[i] = ROID();
				if (appliedHairMeshNames[i].length() > 0)
				{
					platform.graphics.meshes.Delete(to_fstring(appliedHairMeshNames[i]));
					appliedHairMeshNames[i] = "";
				}
			}
			appliedHairCount = 0;
		}

		// Rebuilds the doll's own hair cards with the generated strip the hair editor applied, from this doll's current skin
		void RebuildAppliedHair()
		{
			ReleaseAppliedHair();
			ReleaseCustomHair();
			customHairDollGeneration = dollGeneration;
			if (!hasDoll || editorHair.kind != EHairEditorCarry::Applied) return;
			if (!hairStyleTexCache) hairStyleTexCache = CreateHairStyleTextureCache(platform);
			IHairCardTextures& textures = hairStyleTexCache->GetOrCreate(editorHair.appliedSettings);
			textures.EnsureGenerated(editorHair.appliedSettings);

			int32 hairIndices[MAX_DOLL_APPENDAGES] = {};
			int32 hairCount = CollectAppliedHairAppendages(config.doll, OUT hairIndices, MAX_DOLL_APPENDAGES);
			auto body = API::ForIBodyComponent::Get(bodyId);
			Matrix4x4 model = body ? body->Model() : Matrix4x4::Identity();
			for (int32 h = 0; h < hairCount; h++)
			{
				int32 appIndex = hairIndices[h];
				if (appIndex < 0 || appIndex >= appendageEntityCount) continue;
				char meshName[96] = {};
				SafeFormat(meshName, "animatrix.stage.applied.hair.%d", h);
				ROID id{};
				if (!BuildAppliedHairCardMesh(platform, config.doll, appendageIds[appIndex], appendageSubModels[appIndex].c_str(), dollModelId, model, textures, meshName, OUT id))
				{
					platform.graphics.meshes.Delete(to_fstring(meshName));
					continue;
				}
				platform.world.dollHouse.FollowIK(id, bodyId);
				appliedHairIds[appliedHairCount] = id;
				appliedHairMeshNames[appliedHairCount] = meshName;
				appliedHairCount++;
			}
		}

		void CollectHeadLocalPoints(OUT std::vector<Vec3>& outPts) const
		{
			outPts.clear();
			int32 headBone = FindHeadBone();
			if (!hasDoll || !bodyId || headBone < 0) return;
			ROID srcEntity = bodyId;
			for (int32 i = 0; i < appendageEntityCount && i < config.doll.appendageCount; i++)
			{
				if (config.doll.face.length() > 0 && EqI(config.doll.face.c_str(), config.doll.appendages[i].c_str()))
				{
					srcEntity = appendageIds[i];
					break;
				}
			}
			auto skel = API::ForISkeletonComponent::Get(srcEntity);
			if (!skel && srcEntity != bodyId) skel = API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skel ? skel->DollPose() : nullptr;
			auto* subModel = skel ? skel->DollSubModel() : nullptr;
			if (!pose || !subModel || subModel->GetLODCount() <= 0) return;
			Matrix4x4 invHead = InvertMatrix(pose->GetBoneWorld(headBone));
			auto verts = subModel->Lod(0).GetVertexArray();
			outPts.reserve(min((size_t)2048, verts.nElements));
			size_t step = max((size_t)1, verts.nElements / 2048);
			for (size_t i = 0; i < verts.nElements; i += step)
			{
				Vec3 lp = TransformPosition(invHead, verts.data[i].position);
				if (LengthSq(lp) < 0.09f) outPts.push_back(lp);
			}
		}

		void RebuildCustomHair()
		{
			ReleaseCustomHair();
			customHairDollGeneration = dollGeneration;
			if (!hasDoll || editorHair.kind == EHairEditorCarry::None || editorHair.kind == EHairEditorCarry::Original) return;
			int32 headBone = FindHeadBone();
			if (headBone < 0) return;
			if (!hairStyleTexCache) hairStyleTexCache = CreateHairStyleTextureCache(platform);
			cstr mName = "animatrix.stage.hair";
			customHairMeshName = mName;
			std::vector<Vec3> headPts;
			bool baked = editorHair.kind == EHairEditorCarry::Baked;
			if (!baked) CollectHeadLocalPoints(OUT headPts);
			HairMirrorPlane mirrorPlane;
			if (!headPts.empty())
			{
				auto* pose = BodyPose();
				if (pose)
				{
					Matrix4x4 invHead = InvertMatrix(pose->GetBoneWorld(headBone));
					Vec3 modelForward = NormalizeOr(config.doll.modelForward, Vec3{ 1.0f, 0.0f, 0.0f });
					Vec3 up = Vec3{ 0.0f, 0.0f, 1.0f };
					Vec3 front = modelForward - up * Dot(modelForward, up);
					Vec3 lateralModel = NormalizeOr(Cross(front, up), Vec3{ 0.0f, -1.0f, 0.0f });
					Vec3 sum{ 0.0f, 0.0f, 0.0f };
					for (const Vec3& p : headPts) sum = sum + p;
					mirrorPlane.origin = sum * (1.0f / (float)headPts.size());
					mirrorPlane.lateral = NormalizeOr(TransformDirection(invHead, lateralModel), Vec3{ 0.0f, 1.0f, 0.0f });
					mirrorPlane.valid = true;
				}
			}
			char errBuf[256] = {};
			bool ok = false;
			if (baked)
			{
				ok = BuildHairStyleMeshForHead(platform, *hairStyleTexCache, editorHair.bakedFile.c_str(), mName, headPts, mirrorPlane, OUT customHairEntityId, OUT errBuf, sizeof(errBuf));
			}
			else
			{
				ok = BuildHairStyleMeshFromEditable(platform, *hairStyleTexCache, editorHair.editable, mName, headPts, mirrorPlane, OUT customHairEntityId, OUT errBuf, sizeof(errBuf));
			}
			if (ok) customHairActive = true;
			else ReleaseCustomHair();
		}

		void PlaceCustomHair()
		{
			if (editorHair.kind != EHairEditorCarry::None && customHairDollGeneration != dollGeneration && hasDoll)
			{
				if (editorHair.kind == EHairEditorCarry::Applied) RebuildAppliedHair();
				else RebuildCustomHair();
				RebuildSceneList();
			}
			if (appliedHairCount > 0)
			{
				// Applied hair is skinned like the doll's own hair, so it takes the body's model matrix when the doll is moved or turned
				auto appliedBody = API::ForIBodyComponent::Get(bodyId);
				if (appliedBody)
				{
					Matrix4x4 model = appliedBody->Model();
					for (int32 i = 0; i < appliedHairCount; i++)
					{
						auto hairBody = API::ForIBodyComponent::Get(appliedHairIds[i]);
						if (hairBody) hairBody->SetModelMatrix(model);
					}
				}
			}
			if (!customHairActive || !customHairEntityId) return;
			int32 headBone = FindHeadBone();
			auto* pose = BodyPose();
			auto body = API::ForIBodyComponent::Get(bodyId);
			auto hairBody = API::ForIBodyComponent::Get(customHairEntityId);
			if (!pose || !body || !hairBody || headBone < 0 || headBone >= pose->BoneCount()) return;
			hairBody->SetModelMatrix(body->Model() * pose->GetBoneWorld(headBone));
		}

		void ApplyHairEditorSnapshot(const HairEditorSnapshot& snapshot) override
		{
			if (snapshot.kind == EHairEditorCarry::None) return;
			editorHair = snapshot;
			if (snapshot.kind == EHairEditorCarry::Original)
			{
				ReleaseCustomHair();
				ReleaseAppliedHair();
				customHairDollGeneration = dollGeneration;
			}
			else if (snapshot.kind == EHairEditorCarry::Applied)
			{
				RebuildAppliedHair();
			}
			else
			{
				ReleaseAppliedHair();
				RebuildCustomHair();
			}
			RebuildSceneList();
			PlaceCustomHair();
		}

		const Dolls::Skinning::ISkeletonPose* GetBodyPose() const override
		{
			return BodyPose();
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
