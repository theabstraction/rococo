// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The Weapons mode of the animatrix: a scene of its own, apart from the track of the locomotion stage. She stands on a floor at the world origin in a fighting stance, with a weapon of the weapons file in her hands.
// Her own bodies of the doll are posed by a rig of this stage, not by the doll house, so nothing of the walk runs here, and the track's stage keeps its state while this one shows.
// Each frame: the weapon's pose comes from the guard, or from the swing that plays; the solver of animatrix.weapons.cpp turns it out of the floor and her body capsules; her legs are put in the stance,
// her spine is turned and her hands are put on the grips by the rig's two bone limbs and end orientations, and each finger joint closes until it touches the grip. No bone name is known here: they come from the doll file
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
#include <rococo.dolls.ik.h>
#include <vector>
#include <math.h> // atan2f, expf, powf

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Components;
using namespace Rococo::Dolls;
using namespace Rococo::Animatrix;

namespace
{
	cstr const FLOOR_MESH = "animatrix.weapons.floor";
	cstr const WEAPON_MESH = "animatrix.weapons.weapon";
	cstr const VOLUMES_MESH = "animatrix.weapons.volumes";

	constexpr float GUARD_BLEND_SECONDS = 0.12f;   // The time constant of the weapon and the stance easing to a new guard, about a third of the time to settle
	constexpr float DRAG_DEGREES_PER_PIXEL = 0.3f;
	constexpr float VOLUMES_TRANSPARENCY = 0.65f;
	constexpr int32 MAX_CONTACTS = 16;
	constexpr float CHEST_HEIGHT = 1.0f;

	const RGBAb STEEL_COLOUR(200, 205, 215, 255);
	const RGBAb WOOD_COLOUR(120, 80, 45, 255);
	const RGBAb WRAP_COLOUR(50, 35, 30, 255);
	const RGBAb CAPSULE_COLOUR(48, 232, 255, 255);
	const RGBAb CONTACT_COLOUR(255, 40, 40, 255);
	const RGBAb FLOOR_LIGHT(150, 145, 135, 255);
	const RGBAb FLOOR_DARK(105, 100, 95, 255);

	Vec3 ColumnOf(cr_m4x4 m, int32 i)
	{
		switch (i)
		{
		case 0: return Vec3{ m.row0.x, m.row1.x, m.row2.x };
		case 1: return Vec3{ m.row0.y, m.row1.y, m.row2.y };
		default: return Vec3{ m.row0.z, m.row1.z, m.row2.z };
		}
	}

	Vec3 Unit(cr_vec3 v, cr_vec3 fallback)
	{
		Vec3 n{ 0, 0, 0 };
		return TryNormalize(v, n) ? n : fallback;
	}

	// The rotation about z that turns the model's forward to the heading, in degrees anticlockwise from +x
	Matrix4x4 HeadingMatrix(cr_vec3 modelForward, Degrees heading, cr_vec3 position)
	{
		Radians modelYaw{ atan2f(modelForward.y, modelForward.x) };
		Radians theta{ Radians(heading).radians - modelYaw.radians };
		Matrix4x4 m = Matrix4x4::RotateRHAnticlockwiseZ(theta);
		m.SetPosition(position);
		return m;
	}

	// The frame whose z axis runs from a towards b, with its origin at a
	bool TryGetFrameAlong(cr_vec3 a, cr_vec3 b, Matrix4x4& frame, float& length)
	{
		Vec3 axis = b - a;
		length = Length(axis);
		if (length < 0.0005f)
		{
			return false;
		}

		Vec3 zAxis = axis * (1.0f / length);
		Vec3 xAxis{ 0, 0, 0 };
		Vec3 yAxis{ 0, 0, 0 };
		Maths::Particles::GetOrthonormalBasis(zAxis, xAxis, yAxis);

		frame =
		{
			{ xAxis.x, yAxis.x, zAxis.x, a.x },
			{ xAxis.y, yAxis.y, zAxis.y, a.y },
			{ xAxis.z, yAxis.z, zAxis.z, a.z },
			{ 0,       0,       0,       1.0f }
		};
		return true;
	}

	void AddFloorQuad(IMeshBuilder& mb, float x0, float y0, float x1, float y1, RGBAb colour)
	{
		auto vertex = [colour](float x, float y, float u, float v)
		{
			ObjectVertex ov;
			ov.position = Vec3{ x, y, 0 };
			ov.normal = Vec3{ 0, 0, 1 };
			ov.uv = Vec2{ u, v };
			ov.material = MaterialVertexData::Untextured(colour, 0.1f);
			return ov;
		};

		auto a = vertex(x0, y0, 0, 0);
		auto b = vertex(x1, y0, 1, 0);
		auto c = vertex(x1, y1, 1, 1);
		auto d = vertex(x0, y1, 0, 1);

		// Rococo winds triangles so that Cross(b - a, c - a) points against the normal
		mb.AddTriangle(a, c, b);
		mb.AddTriangle(a, d, c);
	}

	// The last bone of a chain of the doll file, names separated by spaces or commas
	HString LastBoneOf(cstr chain)
	{
		cstr last = nullptr;
		size_t lastLength = 0;
		cstr p = chain;
		while (p && *p)
		{
			while (*p == ' ' || *p == ',' || *p == '\t') p++;
			cstr start = p;
			while (*p && *p != ' ' && *p != ',' && *p != '\t') p++;
			if (p > start)
			{
				last = start;
				lastLength = (size_t)(p - start);
			}
		}

		if (!last || lastLength >= 128) return HString();
		char name[128];
		memcpy(name, last, lastLength);
		name[lastLength] = 0;
		return HString(name);
	}

	int32 FindBoneIndex(ArrayInternal<Geometry::Bone> bones, cstr name)
	{
		if (!name || !*name) return -1;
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

	constexpr int32 MAX_GRASP_FINGERS = 5;
	constexpr int32 MAX_PHALANGES = 4;

	// A finger of a gripping hand: its bones root first, the flexion axis of each in the bone's own space, from the bind pose, and the tip of the last bone in its own space
	struct FingerChain
	{
		int32 bones[MAX_PHALANGES] = { -1, -1, -1, -1 };
		int32 count = 0;
		Vec3 flexAxes[MAX_PHALANGES] = { Vec3{ 1, 0, 0 }, Vec3{ 1, 0, 0 }, Vec3{ 1, 0, 0 }, Vec3{ 1, 0, 0 } };
		Vec3 tip{ 0, 0, 0 };
	};

	// Reads the bone names of one chain, separated by spaces, commas or tabs, up to a semicolon or the end, and returns the position after it. Throws for an unknown bone or too many
	cstr ParseFingerChain(cstr p, ArrayInternal<Geometry::Bone> bones, FingerChain& chain)
	{
		chain.count = 0;
		while (*p && *p != ';')
		{
			while (*p == ' ' || *p == ',' || *p == '	') p++;
			cstr start = p;
			while (*p && *p != ' ' && *p != ',' && *p != '	' && *p != ';') p++;
			size_t length = (size_t)(p - start);
			if (length == 0) continue;

			char name[128] = { 0 };
			if (length >= sizeof(name)) Throw(0, "(WeaponHand ...): a finger bone name is too long");
			memcpy(name, start, length);
			int32 bone = FindBoneIndex(bones, name);
			if (bone < 0) Throw(0, "(WeaponHand ...): her skeleton has no finger bone %s", name);
			if (chain.count >= MAX_PHALANGES) Throw(0, "(WeaponHand ...): a finger chain has more than %d bones", MAX_PHALANGES);
			chain.bones[chain.count++] = bone;
		}

		if (*p == ';') p++;
		return p;
	}

	// The grasp of a hand, from its finger bones at the bind pose. Directions and points are in the space of the hand bone
	struct HandRig
	{
		FingerChain fingers[MAX_GRASP_FINGERS]; // From the index finger to the little finger
		int32 fingerCount = 0;
		FingerChain thumb;
		bool hasThumb = false;
		bool isBuilt = false;            // The frame below is valid
		Vec3 gripDirection{ 1, 0, 0 };   // The grip's axis across the palm, from the index side towards the heel on the little finger side, unit
		Vec3 palmNormal{ 0, 0, 1 };      // The way the palm faces, unit, perpendicular to the knuckle line and the fingers
		Vec3 fingerDirection{ 0, 1, 0 }; // Along the middle finger, from the knuckles out, unit, perpendicular to the knuckle line
		Vec3 gripOrigin{ 0, 0, 0 };      // A point on the grip's axis for a grip of radius 0, the grip inset towards the wrist from the index base and PalmDepth off the palm
		float gripHalfWidth = 0;         // Half the knuckle span measured along the grip's axis: the hand's grip point is this far along it from gripOrigin, under the middle of the hand
	};

	class WeaponStage final : public IWeaponStage
	{
		Platform& platform;
		AnimatrixConfig config;
		bool isActive = false;

		ROID floorId;
		ROID weaponId;
		ROID volumesId;
		ROID bodyId;
		ROID followerIds[MAX_DOLL_FOLLOWERS];
		std::vector<int32> followerMaps[MAX_DOLL_FOLLOWERS];
		int32 followerEntityCount = 0;
		bool hasDoll = false;
		HString error;

		AutoFree<IK::IDollRig> rig;

		// Bones of her body's pose, from the names of the doll file
		int32 handBones[2] = { -1, -1 };
		int32 shoulderBones[2] = { -1, -1 };
		int32 footBones[2] = { -1, -1 };
		struct CapsuleBones { int32 from = -1; int32 to = -1; };
		CapsuleBones capsuleBones[MAX_BODY_CAPSULES];

		// The choices: the weapon of the weapons file, and the guards and swings that name it
		int32 weaponIndex = -1;
		int32 guardIndices[MAX_GUARDS] = { 0 };
		int32 guardCount = 0;
		int32 guardChoice = -1;
		int32 swingIndices[MAX_SWINGS] = { 0 };
		int32 swingCount = 0;
		int32 swingChoice = -1;
		bool isGripSet = false;     // The grips and end offsets of the weapon are given to the rig
		HandRig handRigs[2];        // Indexed by EWeaponHand
		bool areHandFramesBuilt = false;

		// The live state
		WeaponStance stance;
		WeaponPose weaponPose;
		Matrix4x4 weaponFrame = Matrix4x4::Identity();
		bool isSwinging = false;
		float swingSeconds = 0;
		float swingSpeed = 1.0f;
		float slide = 0;            // How far the weapon has slid forward through her hands, metres
		float builtSlide = 0;       // The slide the weapon mesh was built with
		float lunge = 0;            // How far a swing has carried her forward, metres, added to her model and her feet
		WeaponPose swingStart;
		WeaponPose swingFrom;
		WeaponPose swingTo;
		bool hasSwingFrom = false;
		bool hasSwingTo = false;
		ESwingPhase phase = ESwingPhase::None;
		bool isSnapped = false;

		BodyCapsule capsules[MAX_BODY_CAPSULES];
		int32 capsuleCount = 0;
		WeaponContact contacts[MAX_CONTACTS];
		WeaponSolveResult solve;
		float gripGap = 0;
		int32 gripsHeld = 0;
		bool showVolumes = false;

		// The camera orbits her
		Degrees viewYaw{ 0 };
		Degrees viewPitch{ 0 };
		float viewZoom = 1.0f;
		Vec3 cameraEye{ 3, 0, 1 };
		Vec3 cameraTarget{ 0, 0, 1 };

	public:
		WeaponStage(Platform& _platform) : platform(_platform)
		{
		}

		~WeaponStage()
		{
			DestroyEntities();
		}

		void Free() override
		{
			delete this;
		}

		const WeaponsSettings& Weapons() const
		{
			return config.weapons;
		}

		const WeaponSettings* Weapon() const
		{
			return weaponIndex >= 0 && weaponIndex < Weapons().weaponCount ? &Weapons().weapons[weaponIndex] : nullptr;
		}

		mutable WeaponSettings slidWeapon;

		// The weapon as it is held now: when a swing has slid it forward through her hands, its forward grip is further back along it by the slide
		const WeaponSettings* HeldWeapon() const
		{
			auto* weapon = Weapon();
			if (!weapon || slide <= 0 || weapon->gripCount < 2) return weapon;
			slidWeapon = *weapon;
			int32 front = slidWeapon.grips[0].along >= slidWeapon.grips[1].along ? 0 : 1;
			int32 rear = 1 - front;
			slidWeapon.grips[front].along = max(slidWeapon.grips[rear].along + 0.15f, slidWeapon.grips[front].along - slide);
			return &slidWeapon;
		}

		const GuardSettings* Guard() const
		{
			return guardChoice >= 0 && guardChoice < guardCount ? &Weapons().guards[guardIndices[guardChoice]] : nullptr;
		}

		const SwingSettings* Swing() const
		{
			return swingChoice >= 0 && swingChoice < swingCount ? &Weapons().swings[swingIndices[swingChoice]] : nullptr;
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

		void Deprecate(ROID& id)
		{
			if (id && platform.world.ECS.IsActive(id))
			{
				platform.world.ECS.Deprecate(id);
			}
			id = ROID();
		}

		void DestroyEntities()
		{
			Deprecate(bodyId);
			for (int32 i = 0; i < followerEntityCount; i++)
			{
				Deprecate(followerIds[i]);
				followerMaps[i].clear();
			}
			followerEntityCount = 0;
			Deprecate(floorId);
			Deprecate(weaponId);
			Deprecate(volumesId);
			rig = nullptr;
			hasDoll = false;
			isGripSet = false;
		}

		// ---- Choices ----

		void ChooseWeapon(int32 index)
		{
			auto& ws = Weapons();
			weaponIndex = ws.weaponCount > 0 ? ((index % ws.weaponCount) + ws.weaponCount) % ws.weaponCount : -1;
			guardCount = 0;
			swingCount = 0;
			guardChoice = -1;
			swingChoice = -1;
			isSwinging = false;
			isGripSet = false;

			auto* weapon = Weapon();
			if (!weapon) return;

			for (int32 i = 0; i < ws.guardCount; i++)
			{
				if (IsNamedIn(ws.guards[i].weapons.c_str(), weapon->name.c_str())) guardIndices[guardCount++] = i;
			}

			for (int32 i = 0; i < ws.swingCount; i++)
			{
				if (IsNamedIn(ws.swings[i].weapons.c_str(), weapon->name.c_str())) swingIndices[swingCount++] = i;
			}

			guardChoice = guardCount > 0 ? 0 : -1;
			swingChoice = swingCount > 0 ? 0 : -1;
			BuildWeaponMesh();
		}

		static int32 Cycle(int32 choice, int32 count, int32 delta)
		{
			if (count <= 0) return -1;
			return (((choice + delta) % count) + count) % count;
		}

		// The guard of the current weapon with the name, as a choice, or -1
		int32 GuardChoiceOf(cstr name) const
		{
			for (int32 i = 0; i < guardCount; i++)
			{
				if (Eq(Weapons().guards[guardIndices[i]].name.c_str(), name)) return i;
			}
			return -1;
		}

		bool TryGetPoseOfGuard(cstr name, WeaponPose& pose) const
		{
			int32 index = FindGuard(Weapons(), name);
			if (index < 0) return false;
			auto& guard = Weapons().guards[index];
			WeaponStance guardStance;
			ResolveGuardStance(Weapons(), guard, guardStance);
			return TryGetGuardPose(guard, guardStance.crouch, pose);
		}

		// ---- Meshes ----

		void EmitRod(IRodTesselator& rod, IMeshBuilder& mb, cr_m4x4 frame)
		{
			rod.TransformVertices(frame);
			VertexTriangle t;
			while (rod.PopNextTriangle(t))
			{
				mb.AddTriangleEx(t);
			}
		}

		void SetRodMaterial(IRodTesselator& rod, RGBAb colour, float gloss)
		{
			auto material = MaterialVertexData::Untextured(colour, gloss);
			rod.SetMaterialBottom(material);
			rod.SetMaterialMiddle(material);
			rod.SetMaterialTop(material);
		}

		void AddBall(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 centre, float radius, RGBAb colour, float gloss)
		{
			rod.Clear();
			rod.UseSmoothNormals();
			SetRodMaterial(rod, colour, gloss);
			rod.SetOrigin(Vec3{ 0, 0, -radius });
			rod.AddSphere(Metres{ radius }, 6, 8);
			Matrix4x4 frame = Matrix4x4::Translate(centre);
			EmitRod(rod, mb, frame);
		}

		void AddTube(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, float r0, float r1, RGBAb colour, float gloss, int32 sides)
		{
			Matrix4x4 frame = Matrix4x4::Identity();
			float length = 0;
			if (!TryGetFrameAlong(a, b, frame, length)) return;
			rod.Clear();
			rod.UseSmoothNormals();
			rod.SetTubeCaps(true, true);
			SetRodMaterial(rod, colour, gloss);
			rod.SetOrigin(Vec3{ 0, 0, 0 });
			rod.AddTube(Metres{ length }, Metres{ r0 }, Metres{ r1 }, sides);
			EmitRod(rod, mb, frame);
		}

		// The weapon in its own space: z from the butt to the point, the origin at its hold, as WeaponPoseMatrix places it
		void BuildWeaponMesh()
		{
			auto& mb = platform.graphics.meshes;
			auto& rod = platform.tesselators.rod;
			mb.Begin(to_fstring(WEAPON_MESH));

			auto* weapon = HeldWeapon();
			if (weapon)
			{
				float hold = WeaponHoldAlong(*weapon); // A slid weapon has its grips further back along it, so its hold is further back
				auto at = [hold](float along) { return Vec3{ 0, 0, along - hold }; };
				bool isWood = weapon->material == EWeaponMaterial::Wood;
				RGBAb body = isWood ? WOOD_COLOUR : STEEL_COLOUR;
				float gloss = isWood ? 0.25f : 0.8f;

				if (isWood || weapon->handleLength <= 0)
				{
					AddTube(rod, mb, at(0), at(weapon->length), weapon->radius, weapon->tipRadius > 0 ? weapon->tipRadius : weapon->radius, body, gloss, 10);
				}
				else
				{
					float handle = min(weapon->handleLength, weapon->length);
					AddTube(rod, mb, at(0), at(handle), weapon->radius * 1.15f, weapon->radius * 1.15f, WRAP_COLOUR, 0.1f, 10);
					AddTube(rod, mb, at(handle), at(weapon->length), weapon->radius, weapon->tipRadius > 0 ? weapon->tipRadius : 0.2f * weapon->radius, body, gloss, 10);
				}

				if (weapon->crossLength > 0)
				{
					Vec3 centre = at(weapon->crossAlong);
					Vec3 half{ 0.5f * weapon->crossLength, 0, 0 };
					AddTube(rod, mb, centre - half, centre + half, weapon->crossRadius, weapon->crossRadius, STEEL_COLOUR, 0.8f, 8);
				}

				if (weapon->pommelRadius > 0)
				{
					AddBall(rod, mb, at(-0.5f * weapon->pommelRadius), weapon->pommelRadius, STEEL_COLOUR, 0.8f);
				}
			}
			else
			{
				AddFloorQuad(mb, 0, 0, 0.001f, 0.001f, STEEL_COLOUR);
			}

			rod.Clear();
			mb.End(true, false);
		}

		void BuildFloorMesh()
		{
			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(FLOOR_MESH));
			float size = max(1.0f, Weapons().arena.floorSize);
			int32 tiles = 8;
			float tile = size / (float)tiles;
			float x0 = -0.5f * size;
			for (int32 j = 0; j < tiles; j++)
			{
				for (int32 i = 0; i < tiles; i++)
				{
					float x = x0 + i * tile;
					float y = x0 + j * tile;
					AddFloorQuad(mb, x, y, x + tile, y + tile, ((i + j) & 1) ? FLOOR_DARK : FLOOR_LIGHT);
				}
			}
			mb.End(true, false);
			platform.graphics.meshes.SetShadowCasting(to_fstring(FLOOR_MESH), false);
		}

		// Her body capsules and the contacts of the solver, in world space
		void BuildVolumesMesh()
		{
			auto& mb = platform.graphics.meshes;
			auto& rod = platform.tesselators.rod;
			mb.Begin(to_fstring(VOLUMES_MESH));
			for (int32 i = 0; i < capsuleCount; i++)
			{
				auto& c = capsules[i];
				AddBall(rod, mb, c.a, c.radius, CAPSULE_COLOUR, 0.1f);
				if (LengthSq(c.b - c.a) > 1.0e-6f)
				{
					AddTube(rod, mb, c.a, c.b, c.radius, c.radius, CAPSULE_COLOUR, 0.1f, 10);
					AddBall(rod, mb, c.b, c.radius, CAPSULE_COLOUR, 0.1f);
				}
			}

			for (int32 i = 0; i < solve.contactCount && i < MAX_CONTACTS; i++)
			{
				AddBall(rod, mb, contacts[i].point, 0.02f, CONTACT_COLOUR, 0.1f);
			}

			AddFloorQuad(mb, 0, 0, 0.001f, 0.001f, CAPSULE_COLOUR);
			rod.Clear();
			mb.End(true, false);
		}

		// ---- The doll ----

		Skinning::ISkeletonPose* BodyPose() const
		{
			if (!hasDoll) return nullptr;
			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			return skeleton ? skeleton->DollPose() : nullptr;
		}

		void CreateDoll()
		{
			auto& doll = config.doll;
			auto& dolls = platform.world.dollHouse;

			try
			{
				IdDollModel modelId = dolls.LoadDoll(to_fstring(doll.path));
				Matrix4x4 model = HeadingMatrix(doll.modelForward, Degrees{ 0 }, Vec3{ 0, 0, 0 });

				HString meshName;
				{
					HStringPopulator populator(meshName);
					dolls.AppendDollSkinnedMeshName(populator, modelId, to_fstring(doll.body), 0);
				}
				bodyId = CreateBody(model, meshName);
				dolls.BindSkinnedBody(bodyId, modelId, to_fstring(doll.body));

				auto skeleton = API::ForISkeletonComponent::Get(bodyId);
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				if (!subModel || !skeleton->DollPose())
				{
					Throw(0, "The body %s has no skeleton", doll.body.c_str());
				}

				auto bones = subModel->GetBoneArray();

				for (int32 i = 0; i < doll.followerCount; i++)
				{
					auto subModelName = to_fstring(doll.followers[i]);
					meshName = "";
					{
						HStringPopulator populator(meshName);
						dolls.AppendDollSkinnedMeshName(populator, modelId, subModelName, 0);
					}
					ROID id = CreateBody(model, meshName);
					followerIds[followerEntityCount++] = id;
					dolls.BindSkinnedBody(id, modelId, subModelName);

					auto followerSkeleton = API::ForISkeletonComponent::Get(id);
					auto* followerModel = followerSkeleton ? followerSkeleton->DollSubModel() : nullptr;
					if (followerModel)
					{
						auto followerBones = followerModel->GetBoneArray();
						auto& map = followerMaps[followerEntityCount - 1];
						map.assign(followerBones.nElements, -1);
						int32 matched = IK::MapBonesByName(bones, followerBones, map.data(), (int32)map.size());
						if (matched == 0) map.clear();
					}
				}

				rig = IK::CreateDollRig(bones);
				ConfigureRig(bones);
				hasDoll = true;
			}
			catch (IException& ex)
			{
				char msg[1024];
				SafeFormat(msg, "Doll %s: %s", doll.path.c_str(), ex.Message());
				error = msg;
				Deprecate(bodyId);
				for (int32 i = 0; i < followerEntityCount; i++)
				{
					Deprecate(followerIds[i]);
					followerMaps[i].clear();
				}
				followerEntityCount = 0;
				rig = nullptr;
				hasDoll = false;
			}
		}

		void ConfigureRig(ArrayInternal<Geometry::Bone> bones)
		{
			auto& doll = config.doll;
			auto& weaponRig = doll.weaponRig;

			rig->SetModelForward(doll.modelForward);

			IK::HandSettings hands = rig->GetHandSettings();
			hands.limbBlendRate = 0;   // The targets are eased here, so the limbs take them at once
			hands.gripBlendRate = 10.0f;
			hands.maxWristSwing = 35.0f;   // The wrist bends no more than this from its neutral; the forearm roll takes the rest, so a grip does not fold the wrist
			rig->SetHandSettings(hands);

			if (doll.spine.length() > 0)
			{
				rig->SetLeanSpine(doll.spine.c_str());
			}

			cstr arms[2] = { doll.leftArm.c_str(), doll.rightArm.c_str() };
			cstr legs[2] = { doll.leftLeg.c_str(), doll.rightLeg.c_str() };
			for (int32 i = 0; i < 2; i++)
			{
				HString hand = LastBoneOf(arms[i]);
				handBones[i] = FindBoneIndex(bones, hand.c_str());
				shoulderBones[i] = -1;
				// The shoulder is the first bone of the arm chain
				cstr p = arms[i];
				while (*p == ' ' || *p == ',') p++;
				char first[128] = { 0 };
				size_t n = 0;
				while (p[n] && p[n] != ' ' && p[n] != ',' && n < sizeof(first) - 1) { first[n] = p[n]; n++; }
				shoulderBones[i] = FindBoneIndex(bones, first);

				HString foot = LastBoneOf(legs[i]);
				footBones[i] = FindBoneIndex(bones, foot.c_str());

				auto& h = weaponRig.hands[i];
				auto& hr = handRigs[i];
				hr = HandRig();
				if (h.isDefined)
				{
					try
					{
						cstr cursor = h.fingers.c_str();
						while (*cursor && hr.fingerCount < MAX_GRASP_FINGERS)
						{
							FingerChain chain;
							cursor = ParseFingerChain(cursor, bones, chain);
							if (chain.count > 0) hr.fingers[hr.fingerCount++] = chain;
						}

						if (h.thumb.length() > 0)
						{
							ParseFingerChain(h.thumb.c_str(), bones, hr.thumb);
							hr.hasThumb = hr.thumb.count > 0;
						}
					}
					catch (IException& ex)
					{
						// The hand still goes to the grip, with its fingers as posed. Shown, as it is a fault of the doll file
						hr = HandRig();
						error = ex.Message();
					}
				}

				if (h.isDefined && h.clavicle.length() > 0 && arms[i][0])
				{
					try
					{
						rig->SetLimbReachBones(arms[i], h.clavicle.c_str());
					}
					catch (IException& ex)
					{
						// Without the clavicle the arm still reaches, only less far. Shown, as it is a fault of the doll file
						char msg[512];
						SafeFormat(msg, "(WeaponHand ...) Clavicle %s: %s", h.clavicle.c_str(), ex.Message());
						error = msg;
					}
				}
			}

			areHandFramesBuilt = false;
			isGripSet = false;

			for (int32 i = 0; i < weaponRig.capsuleCount; i++)
			{
				capsuleBones[i].from = FindBoneIndex(bones, weaponRig.capsules[i].from.c_str());
				capsuleBones[i].to = FindBoneIndex(bones, weaponRig.capsules[i].to.c_str());
				if (capsuleBones[i].from < 0 || capsuleBones[i].to < 0)
				{
					Throw(0, "(BodyCapsule (Name %s) ...): her skeleton has no bone %s", weaponRig.capsules[i].name.c_str(), capsuleBones[i].from < 0 ? weaponRig.capsules[i].from.c_str() : weaponRig.capsules[i].to.c_str());
				}
			}

			if (handBones[0] < 0 || handBones[1] < 0 || footBones[0] < 0 || footBones[1] < 0)
			{
				Throw(0, "The LeftArm, RightArm, LeftLeg and RightLeg chains of the doll file must end in bones of her skeleton");
			}
		}

		// ---- The scene ----

		void RebuildSceneList()
		{
			auto& sb = platform.graphics.scene.Builder();
			sb.Clear();
			if (floorId) sb.AddStatics(floorId);
			if (hasDoll)
			{
				sb.AddDynamicObject(bodyId);
				for (int32 i = 0; i < followerEntityCount; i++)
				{
					sb.AddDynamicObject(followerIds[i]);
				}
			}
			if (weaponId && Weapon()) sb.AddDynamicObject(weaponId);
			if (showVolumes && volumesId) sb.AddDynamicObject(volumesId);
		}

		Vec3 PlaceLight(cr_vec3 centre, Degrees azimuthFromCamera, Degrees elevationAboveHorizon, float radius) const
		{
			Vec3 toEye = cameraEye - cameraTarget;
			Radians relative = azimuthFromCamera;
			Radians azimuth{ atan2f(toEye.y, toEye.x) + relative.radians };
			Radians elevation = elevationAboveHorizon;
			return centre + Vec3{ radius * Cos(elevation) * Cos(azimuth), radius * Cos(elevation) * Sin(azimuth), radius * Sin(elevation) };
		}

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
			ID_CUBE_TEXTURE cubeId;
			if (li.skyBox.length() > 0)
			{
				try
				{
					cubeId = platform.graphics.materials.CreateCubeTexture(to_fstring(li.skyBox), to_fstring(li.skyBoxExtension));
				}
				catch (IException&)
				{
					// The track's stage reports a bad sky box
				}
			}

			sb.SetSkyBox(cubeId);
			sb.SetEnvironmentMap(cubeId);
		}

		// The key light from the front left of the camera, a fill and a rim, about her chest, as the track's stage lights her
		void UpdateLights()
		{
			auto& li = config.lighting;
			auto& sb = platform.graphics.scene.Builder();
			Vec3 chest{ 0, 0, CHEST_HEIGHT };

			LightSpec key;
			key.position = PlaceLight(chest, li.keyAzimuth, li.keyElevation, 4.5f);
			key.direction = chest - key.position;
			key.fov = Degrees{ 60.0f };
			key.diffuse = RGBA(li.keyIntensity, li.keyIntensity * 0.93f, li.keyIntensity * 0.82f, 1.0f);
			key.ambience = RGBA(0.45f, 0.5f, 0.6f, 0.5f);
			key.cutoffAngle = Degrees{ 30.0f };
			key.cutoffPower = 10.0f;
			key.attenuation = -0.5f;
			key.nearPlane = Metres{ 1.0f };
			key.farPlane = Metres{ 20.0f };
			key.fogConstant = -0.02f;
			key.shadowFudge = 1.0f;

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

			spot(1, Degrees{ -(li.keyAzimuth.degrees + 15.0f) }, Degrees{ 12.0f }, 5.0f, RGBA(0.62f, 0.74f, 1.0f, 1.0f), li.fillIntensity, 50);
			spot(2, Degrees{ -150.0f }, Degrees{ 35.0f }, 4.5f, RGBA(1.0f, 0.95f, 0.9f, 1.0f), li.rimIntensity, 40);
		}

		void SetLights()
		{
			auto& sb = platform.graphics.scene.Builder();
			sb.ClearLights();
			sb.SetClearColour(0.04f, 0.05f, 0.07f, 1.0f);
			ApplyLighting();
			UpdateLights();
		}

		void UpdateCamera()
		{
			auto& arena = Weapons().arena;
			cameraTarget = Vec3{ 0, 0, arena.cameraHeight };
			Radians yaw = Degrees{ arena.cameraYaw.degrees + viewYaw.degrees };
			Radians pitch = Degrees{ clamp(arena.cameraPitch.degrees + viewPitch.degrees, -10.0f, 85.0f) };
			float d = max(0.3f, arena.cameraDistance * viewZoom);
			cameraEye = cameraTarget + Vec3{ d * Cos(pitch) * Cos(yaw), d * Cos(pitch) * Sin(yaw), d * Sin(pitch) };

			// Camera space: x right, y up, looking down -z. The camera's orientation is the rotation whose columns are those axes in world space
			Vec3 forward = Unit(cameraTarget - cameraEye, Vec3{ 1, 0, 0 });
			Vec3 right = Unit(Cross(forward, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
			Vec3 up = Cross(right, forward);
			Vec3 back = -forward;

			Matrix4x4 rotation = Matrix4x4::Identity();
			rotation.row0 = Vec4{ right.x, up.x, back.x, 0 };
			rotation.row1 = Vec4{ right.y, up.y, back.y, 0 };
			rotation.row2 = Vec4{ right.z, up.z, back.z, 0 };

			Quat q;
			Matrix4x4::GetRotationQuat(rotation, q);

			auto& camera = platform.graphics.camera;
			camera.SetRHProjection(config.stage.cameraFov, 0.05f, 500.0f);
			camera.SetPosition(cameraEye);
			camera.SetOrientation(q);
		}

		void ApplyTransparency()
		{
			float transparency = showVolumes ? VOLUMES_TRANSPARENCY : 0.0f;
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body) body->SetTransparency(transparency);
			for (int32 i = 0; i < followerEntityCount; i++)
			{
				auto follower = API::ForIBodyComponent::Get(followerIds[i]);
				if (follower) follower->SetTransparency(transparency);
			}
		}

		// ---- Posing ----

		// Her body capsules in world space, from the pose of the last frame
		void UpdateCapsules(const Skinning::ISkeletonPose& pose, cr_m4x4 model)
		{
			auto& rigSettings = config.doll.weaponRig;
			capsuleCount = 0;
			for (int32 i = 0; i < rigSettings.capsuleCount; i++)
			{
				auto& c = rigSettings.capsules[i];
				auto& b = capsuleBones[i];
				if (b.from < 0 || b.to < 0) continue;

				Vec3 a = (model * pose.GetBoneWorld(b.from)).GetPosition();
				Vec3 z = (model * pose.GetBoneWorld(b.to)).GetPosition();
				Vec3 fromOffset{ 0, 0, 0 };
				Vec3 toOffset{ 0, 0, 0 };
				TransformDirection(model, c.fromOffset, fromOffset);
				TransformDirection(model, c.toOffset, toOffset);

				auto& out = capsules[capsuleCount++];
				out.a = a + fromOffset;
				out.b = z + toOffset;
				out.radius = c.radius;
				out.part = c.part;
			}
		}

		void EaseStance(const WeaponStance& target, float k)
		{
			stance.leadFoot = Lerp(stance.leadFoot, target.leadFoot, k);
			stance.rearFoot = Lerp(stance.rearFoot, target.rearFoot, k);
			auto ease = [k](Degrees a, Degrees b) { return Degrees{ a.degrees + (b.degrees - a.degrees) * k }; };
			stance.leadFootYaw = ease(stance.leadFootYaw, target.leadFootYaw);
			stance.rearFootYaw = ease(stance.rearFootYaw, target.rearFootYaw);
			stance.hipYaw = ease(stance.hipYaw, target.hipYaw);
			stance.twist = ease(stance.twist, target.twist);
			stance.lean = ease(stance.lean, target.lean);
			stance.crouch += (target.crouch - stance.crouch) * k;
			stance.kneePole += (target.kneePole - stance.kneePole) * k;
			stance.lead = target.lead;
		}

		void AdvanceWeaponPose(float dt)
		{
			auto* guard = Guard();
			WeaponStance target = Weapons().stance;
			WeaponPose guardPose;
			bool hasGuardPose = false;
			if (guard)
			{
				ResolveGuardStance(Weapons(), *guard, target);
				hasGuardPose = TryGetGuardPose(*guard, target.crouch, guardPose);
			}

			float k = isSnapped ? 1.0f - expf(-dt / GUARD_BLEND_SECONDS) : 1.0f;
			if (!isSnapped) stance = target;
			EaseStance(target, k);

			auto* swing = Swing();
			if (isSwinging && swing)
			{
				SwingSample sample;
				SampleSwing(*swing, swingStart, hasSwingFrom ? &swingFrom : nullptr, hasSwingTo ? &swingTo : nullptr, stance.crouch, swingSeconds, sample);
				weaponPose = sample.pose;
				phase = sample.phase;
				swingSeconds += dt * swingSpeed;
				if (sample.isFinished)
				{
					isSwinging = false;
					phase = ESwingPhase::None;
					if (swing->to.length() > 0)
					{
						int32 choice = GuardChoiceOf(swing->to.c_str());
						if (choice >= 0) guardChoice = choice;
					}
				}
			}
			else if (hasGuardPose)
			{
				phase = ESwingPhase::None;
				if (!isSnapped)
				{
					weaponPose = guardPose;
				}
				else
				{
					weaponPose.hold = Lerp(weaponPose.hold, guardPose.hold, k);
					weaponPose.rotation = InterpolateRotations(weaponPose.rotation, guardPose.rotation, k);
				}
			}

			// The lunge and the slide of a swing: in over the approach and the swing, peaking at full extension, and out over the recovery
			lunge = 0;
			float newSlide = 0;
			if (isSwinging && swing)
			{
				float toEnd = (hasSwingFrom ? max(0.0f, swing->approach) : 0.0f) + max(0.0f, swing->duration);
				float recovery = max(0.001f, swing->recovery);
				float f = swingSeconds < toEnd ? (toEnd > 0 ? swingSeconds / toEnd : 1.0f) : 1.0f - (swingSeconds - toEnd) / recovery;
				f = clamp(f, 0.0f, 1.0f);
				f = f * f * (3.0f - 2.0f * f);
				lunge = max(0.0f, swing->lunge) * f;
				newSlide = max(0.0f, swing->slide) * f;
			}
			slide = newSlide;
			if (fabsf(slide - builtSlide) > 1.0e-4f)
			{
				BuildWeaponMesh();
				builtSlide = slide;
			}

			isSnapped = true;
		}

		// The palm's grip on the weapon: where the end offset of the hand goes, and the way the fingers and palm face
		struct HandGrip
		{
			Vec3 target{ 0, 0, 0 };
			Vec3 fingers{ 1, 0, 0 };
			Vec3 palm{ 0, 1, 0 };
		};

		HandGrip gripsOf[2];
		bool isOnGrip[2] = { false, false };
		// The hand on the grip: the grip's axis of the hand rig laid along the weapon, the thumb towards the point (or the butt, as the weapon says), and the roll about the weapon chosen
		// so that the fingers point on from the forearm, which keeps the wrist near its neutral. The rig clamps what the wrist cannot take (HandSettings.maxWristSwing), and the fingers close round the grip as the hand ends up
		HandGrip GripOf(const WeaponSettings& weapon, const WeaponGrip& grip, cr_vec3 shoulder) const
		{
			HandGrip g;
			g.target = WeaponPointAt(weapon, weaponFrame, grip.along);
			Vec3 point = Unit(ColumnOf(weaponFrame, 2), Vec3{ 0, 0, 1 });
			Vec3 toGrip = g.target - shoulder;
			Vec3 across = toGrip - point * Dot(toGrip, point);
			Vec3 sideways = Unit(Cross(point, Vec3{ 0, 0, 1 }), Vec3{ 1, 0, 0 });

			int32 i = (int32)grip.hand;
			auto& hr = handRigs[i];
			if (!hr.isBuilt)
			{
				// A hand without finger chains: the palm faces the grip from the shoulder's side
				g.palm = Unit(across, sideways);
				g.fingers = grip.hand == EWeaponHand::Right ? Cross(g.palm, point) : Cross(point, g.palm);
				return g;
			}

			// The grip direction runs from the index side, where the thumb is, so a thumb towards the point lays it towards the butt
			Vec3 d = weapon.thumbs[i] == EGripThumb::Butt ? point : point * -1.0f;
			Vec3 handE = Cross(hr.gripDirection, hr.palmNormal);
			float fingersOnE = Dot(hr.fingerDirection, handE);
			Vec3 e = Unit(across, sideways) * (fingersOnE < 0 ? -1.0f : 1.0f);
			Vec3 n = Cross(e, d);

			// The hand's rotation takes its (gripDirection, palmNormal, handE) to (d, n, e)
			Matrix4x4 endFrame = rig->LimbEndFrame(ArmOf(grip.hand));
			Vec3 localFingers = ColumnOf(endFrame, 0);
			Vec3 localPalm = ColumnOf(endFrame, 1);
			g.fingers = d * Dot(localFingers, hr.gripDirection) + n * Dot(localFingers, hr.palmNormal) + e * Dot(localFingers, handE);
			g.palm = d * Dot(localPalm, hr.gripDirection) + n * Dot(localPalm, hr.palmNormal) + e * Dot(localPalm, handE);
			return g;
		}

		// The palm frame of each hand rig from the finger bones at the bind pose, and the flexion axis of each finger joint, which closes it towards the palm
		void BuildHandFrames(const Skinning::ISkeletonPose& pose)
		{
			areHandFramesBuilt = true;
			for (int32 i = 0; i < 2; i++)
			{
				auto& hr = handRigs[i];
				auto& h = config.doll.weaponRig.hands[i];
				hr.isBuilt = false;
				if (!h.isDefined || hr.fingerCount < 1 || handBones[i] < 0) continue;

				Matrix4x4 handBind = pose.GetBindWorld(handBones[i]);
				Matrix4x4 toHand = InvertMatrix(handBind);
				auto inHand = [&pose, &toHand](int32 bone)
				{
					Vec3 p{ 0, 0, 0 };
					TransformPosition(toHand, pose.BindOrigin(bone), p);
					return p;
				};

				const FingerChain& first = hr.fingers[0];
				const FingerChain& last = hr.fingers[hr.fingerCount - 1];
				const FingerChain& middle = hr.fingers[hr.fingerCount >= 3 ? 1 : 0];
				Vec3 indexBase = inHand(first.bones[0]);
				Vec3 littleBase = inHand(last.bones[0]);
				Vec3 middleBase = inHand(middle.bones[0]);
				Vec3 middleNext = middle.count > 1 ? inHand(middle.bones[1]) : middleBase * 2.0f; // One bone: on from the wrist, the hand bone's origin

				Vec3 knuckleLine{ 1, 0, 0 };
				float span = Length(littleBase - indexBase);
				if (hr.fingerCount < 2 || !TryNormalize(littleBase - indexBase, knuckleLine))
				{
					span = 0;
					if (!TryNormalize(Cross(middleNext - middleBase, h.palmNormal), knuckleLine)) continue;
				}

				Vec3 along = middleNext - middleBase;
				along = along - knuckleLine * Dot(along, knuckleLine);
				Vec3 fingerDirection{ 0, 0, 0 };
				if (!TryNormalize(along, fingerDirection)) continue;

				// Which face is the palm: the configured PalmNormal, else the side the fingers bend to at rest
				Vec3 palmNormal = Cross(knuckleLine, fingerDirection);
				float side = Dot(palmNormal, h.palmNormal);
				if (fabsf(side) < 0.1f * Length(h.palmNormal))
				{
					side = Dot(palmNormal, inHand(middle.bones[middle.count - 1]) - middleBase - fingerDirection * Dot(inHand(middle.bones[middle.count - 1]) - middleBase, fingerDirection));
				}
				if (side < 0) palmNormal = palmNormal * -1.0f;

				float diagonal = Radians(h.gripDiagonal).radians;
				hr.gripDirection = knuckleLine * cosf(diagonal) - fingerDirection * sinf(diagonal);
				hr.palmNormal = palmNormal;
				hr.fingerDirection = fingerDirection;
				hr.gripOrigin = indexBase - fingerDirection * h.gripInset + palmNormal * h.palmDepth;
				hr.gripHalfWidth = 0.5f * span / max(0.2f, cosf(diagonal));

				auto buildChain = [&](FingerChain& c)
				{
					for (int32 j = 0; j < c.count; j++)
					{
						Vec3 o = inHand(c.bones[j]);
						Vec3 end{ 0, 0, 0 };
						if (j + 1 < c.count)
						{
							end = inHand(c.bones[j + 1]);
						}
						else
						{
							Vec3 before = j > 0 ? inHand(c.bones[j - 1]) : Vec3{ 0, 0, 0 };
							end = o + (o - before) * h.tipLength;
						}

						Matrix4x4 toBone = InvertMatrix(pose.GetBindWorld(c.bones[j]));
						if (j + 1 == c.count)
						{
							Vec3 endInModel{ 0, 0, 0 };
							TransformPosition(handBind, end, endInModel);
							TransformPosition(toBone, endInModel, c.tip);
						}

						// Turning about (bone x palm normal) moves the far end of the bone towards the palm normal, so the finger closes towards the palm
						Vec3 axis{ 0, 0, 0 };
						if (!TryNormalize(Cross(end - o, palmNormal), axis)) axis = knuckleLine;
						Vec3 axisInModel{ 0, 0, 0 };
						TransformDirection(handBind, axis, axisInModel);
						Vec3 axisInBone{ 0, 0, 0 };
						TransformDirection(toBone, axisInModel, axisInBone);
						c.flexAxes[j] = Unit(axisInBone, Vec3{ 1, 0, 0 });
					}
				};

				for (int32 f = 0; f < hr.fingerCount; f++)
				{
					buildChain(hr.fingers[f]);
				}

				if (hr.hasThumb)
				{
					buildChain(hr.thumb);
				}

				hr.isBuilt = true;
			}
		}

		// Turns the bone about its origin by radians about the model space axis, as an IK correction on top of the one it has
		void TurnBone(Skinning::ISkeletonPose& pose, int32 bone, cr_m4x4 world, cr_vec3 modelAxis, float radians)
		{
			Vec3 local{ 0, 0, 0 };
			TransformDirection(InvertMatrix(world), modelAxis, local);
			Vec3 unitLocal{ 0, 0, 0 };
			if (!TryNormalize(local, unitLocal)) return;

			Matrix4x4 correction = Matrix4x4::Identity();
			if (!pose.TryGetIKCorrection(bone, OUT correction))
			{
				correction = Matrix4x4::Identity();
			}
			pose.SetIKCorrection(bone, correction * IK::RotationAboutAxis(unitLocal, radians));
		}

		// The far end of joint j of the chain as posed: the origin of the next bone, or the tip of the last
		Vec3 FingerJointEnd(const Skinning::ISkeletonPose& pose, const FingerChain& c, int32 j, cr_m4x4 world) const
		{
			if (j + 1 < c.count) return pose.GetBoneWorld(c.bones[j + 1]).GetPosition();
			Vec3 tip{ 0, 0, 0 };
			TransformPosition(world, c.tip, tip);
			return tip;
		}

		// Closes each joint of the chain, root first, about its flexion axis until its phalanx, a capsule of the finger radius, touches the grip, within the joint's limit.
		// The thumb closes about the axis that turns it towards the grip's axis, so it wraps round the grip the other way from the fingers
		void CloseChain(Skinning::ISkeletonPose& pose, const FingerChain& c, const Degrees (&limits)[3], float fingerRadius, cr_vec3 gripPoint, cr_vec3 gripAxis, float gripRadius, bool isThumb)
		{
			for (int32 j = 0; j < c.count; j++)
			{
				int32 bone = c.bones[j];
				Matrix4x4 world = pose.GetBoneWorld(bone);
				Vec3 o = world.GetPosition();
				Vec3 end = FingerJointEnd(pose, c, j, world);

				Vec3 axis{ 0, 0, 0 };
				if (isThumb)
				{
					Vec3 onAxis = gripPoint + gripAxis * Dot(o - gripPoint, gripAxis);
					if (!TryNormalize(Cross(end - o, onAxis - o), axis)) continue;
				}
				else
				{
					TransformDirection(world, c.flexAxes[j], axis);
					if (!TryNormalize(axis, axis)) continue;
				}

				Maths::Kinematics::HingeCylinderProblem problem;
				problem.pivot = o;
				problem.unitAxis = axis;
				problem.segmentStart = o + (end - o) * 0.25f; // The knuckle itself is inside the palm, which the grip lies against
				problem.segmentEnd = end;
				problem.segmentRadius = fingerRadius;
				problem.cylinderPoint = gripPoint;
				problem.cylinderDirection = gripAxis;
				problem.cylinderRadius = gripRadius;
				problem.minRadians = 0;
				problem.maxRadians = Radians(limits[j < 3 ? j : 2]).radians;
				auto solution = Maths::Kinematics::SolveHingeTouchingCylinder(problem);
				if (solution.radians > 0)
				{
					TurnBone(pose, bone, world, axis, solution.radians);
				}
			}
		}

		// Swings the base of the thumb across the palm, so that the thumb runs round the grip rather than along it, by no more than the opposition limit
		void OpposeThumb(Skinning::ISkeletonPose& pose, const FingerChain& c, Degrees maxTurn, cr_vec3 gripAxis)
		{
			int32 root = c.bones[0];
			Matrix4x4 world = pose.GetBoneWorld(root);
			Vec3 o = world.GetPosition();
			Matrix4x4 lastWorld = pose.GetBoneWorld(c.bones[c.count - 1]);
			Vec3 tip = FingerJointEnd(pose, c, c.count - 1, lastWorld);

			Vec3 u{ 0, 0, 0 };
			Vec3 round{ 0, 0, 0 };
			if (!TryNormalize(tip - o, u)) return;
			if (!TryNormalize(u - gripAxis * Dot(u, gripAxis), round)) return;

			Vec3 axis{ 0, 0, 0 };
			if (!TryNormalize(Cross(u, round), axis)) return;
			float angle = min(acosf(clamp(Dot(u, round), -1.0f, 1.0f)), Radians(maxTurn).radians);
			TurnBone(pose, root, world, axis, angle);
		}

		// The fingers and thumb of each gripping hand closed round the grip on the pose the rig solved, in the doll's model space
		void SolveGrasps(Skinning::ISkeletonPose& pose, cr_m4x4 model, const WeaponSettings& weapon)
		{
			Matrix4x4 toModel = InvertMatrix(model);
			float gripRadius = WeaponGripRadius(weapon);
			for (int32 i = 0; i < 2; i++)
			{
				auto& hr = handRigs[i];
				if (!isOnGrip[i] || !hr.isBuilt) continue;

				const WeaponGrip* grip = nullptr;
				for (int32 j = 0; j < weapon.gripCount; j++)
				{
					if (weapon.grips[j].hand == (EWeaponHand)i) grip = &weapon.grips[j];
				}
				if (!grip) continue;

				Vec3 gripPoint{ 0, 0, 0 };
				TransformPosition(toModel, WeaponPointAt(weapon, weaponFrame, grip->along), gripPoint);
				Vec3 gripAxis{ 0, 0, 0 };
				TransformDirection(toModel, ColumnOf(weaponFrame, 2), gripAxis);
				if (!TryNormalize(gripAxis, gripAxis)) continue;

				auto& h = config.doll.weaponRig.hands[i];
				for (int32 f = 0; f < hr.fingerCount; f++)
				{
					CloseChain(pose, hr.fingers[f], h.fingerFlex, h.fingerRadius, gripPoint, gripAxis, gripRadius, false);
				}

				if (hr.hasThumb)
				{
					OpposeThumb(pose, hr.thumb, h.thumbOpposition, gripAxis);
					CloseChain(pose, hr.thumb, h.thumbFlex, h.fingerRadius, gripPoint, gripAxis, gripRadius, true);
				}
			}
		}

		cstr ArmOf(EWeaponHand hand) const
		{
			return hand == EWeaponHand::Left ? config.doll.leftArm.c_str() : config.doll.rightArm.c_str();
		}

		// The end offsets of the hands for the weapon, given once a weapon is chosen: the point of the hand's grip axis under the middle of the hand, the grip's radius off the palm
		void SetGrips(const WeaponSettings& weapon)
		{
			auto& hands = config.doll.weaponRig.hands;
			for (int32 i = 0; i < 2; i++)
			{
				auto side = (EWeaponHand)i;
				auto& h = hands[i];
				bool isGripping = false;
				for (int32 j = 0; j < weapon.gripCount; j++)
				{
					if (weapon.grips[j].hand == side) isGripping = true;
				}

				cstr arm = ArmOf(side);
				if (isGripping && h.isDefined)
				{
					float gripRadius = WeaponGripRadius(weapon);
					auto& hr = handRigs[i];
					Vec3 offset = hr.isBuilt ? hr.gripOrigin + hr.palmNormal * gripRadius + hr.gripDirection * hr.gripHalfWidth : h.palmCentre + h.palmNormal * (h.palmDepth + gripRadius);
					rig->SetLimbEndOffset(arm, offset);
				}
				else
				{
					rig->SetLimbEndOffset(arm, Vec3{ 0, 0, 0 });
				}
			}
			isGripSet = true;
		}

		// A hand target inside her trunk (pelvis, torso or chest capsules, from the doll file), or within the clearance of it, is pushed out to the clearance,
		// forwards and away from the capsule's axis, so the hand does not sink into her chest
		Vec3 PushOutOfTrunk(cr_vec3 target, float weaponRadius) const
		{
			Vec3 p = target;
			float clearance = max(0.0f, Weapons().arena.clearance) + weaponRadius;
			for (int32 pass = 0; pass < 2; pass++)
			{
				for (int32 i = 0; i < capsuleCount; i++)
				{
					auto& c = capsules[i];
					if (c.part != EBodyPart::Pelvis && c.part != EBodyPart::Torso) continue;
					Vec3 ab = c.b - c.a;
					float len2 = Dot(ab, ab);
					float t = len2 > 1.0e-8f ? clamp(Dot(p - c.a, ab) / len2, 0.0f, 1.0f) : 0.0f;
					Vec3 onAxis = c.a + ab * t;
					Vec3 away = p - onAxis;
					float d = Length(away);
					float want = c.radius + clearance;
					if (d >= want) continue;
					Vec3 dir{ 1, 0, 0 };
					if (d > 1.0e-5f) dir = away * (1.0f / d);
					if (dir.x < 0.3f)
					{
						// Out to the side or behind: lean the push forwards, so the hand comes round to her front
						dir = dir + Vec3{ 0.6f, 0, 0 };
						float l = Length(dir);
						if (l > 1.0e-5f) dir = dir * (1.0f / l);
					}
					p = onAxis + dir * want;
				}
			}
			return p;
		}

		// The fraction of each arm's length, from the shoulder to the palm point, that a grip may be from its shoulder
		static constexpr float REACH_FRACTION = 0.97f;

		// Brings both grips of a two handed weapon within reach of their arms, after the collision solve and KeepWeaponGripsInFront, before the arm IK.
		// Each arm's reach is REACH_FRACTION of its length from the shoulder to the palm point (MeasureLimb, which includes the end offset), on the preview pose.
		// The reach and the collision and front constraints are projected in turn for a few passes, so they do not fight, and the last projection is the reach,
		// so both hands end on the shaft whenever both can be reached. Starts from the weapon as it is now, which comes from the target each frame, so it is deterministic
		void BringGripsWithinReach(const WeaponSettings& weapon, Matrix4x4& frame, const Skinning::ISkeletonPose& pose, cr_m4x4 model)
		{
			if (weapon.gripCount < 2) return;

			Maths::Kinematics::TwoPointReachProblem problem;
			int32 gripOfHand[2] = { -1, -1 };
			for (int32 j = 0; j < weapon.gripCount; j++)
			{
				gripOfHand[(int32)weapon.grips[j].hand] = j;
			}
			if (gripOfHand[0] < 0 || gripOfHand[1] < 0) return;

			for (int32 i = 0; i < 2; i++)
			{
				if (!config.doll.weaponRig.hands[i].isDefined) return;
				IK::LimbMeasure m = rig->MeasureLimb(pose, model, ArmOf((EWeaponHand)i));
				if (!(m.length > 0)) return;
				if (i == 0) { problem.centreA = m.rootWorld; problem.radiusA = REACH_FRACTION * m.length; }
				else { problem.centreB = m.rootWorld; problem.radiusB = REACH_FRACTION * m.length; }
			}

			constexpr int32 PASSES = 4;
			for (int32 pass = 0; pass < PASSES; pass++)
			{
				problem.pointA = WeaponPointAt(weapon, frame, weapon.grips[gripOfHand[0]].along);
				problem.pointB = WeaponPointAt(weapon, frame, weapon.grips[gripOfHand[1]].along);
				problem.passes = 8;
				bool isOut = Maths::Kinematics::GetDistanceOutsideBall(problem.pointA, problem.centreA, problem.radiusA) > 1.0e-5f
					|| Maths::Kinematics::GetDistanceOutsideBall(problem.pointB, problem.centreB, problem.radiusB) > 1.0e-5f;
				if (isOut)
				{
					Maths::Kinematics::RigidMotion motion = Maths::Kinematics::SolveTwoPointReach(problem);
					Maths::Kinematics::ApplyRigidMotion(motion, frame);
				}
				else if (pass > 0)
				{
					break;
				}

				if (pass + 1 < PASSES)
				{
					// The floor and her body, then both grips in front of her trunk, may push a grip out of reach again: the next pass brings it back
					ResolveWeaponCollisions(weapon, frame, capsules, capsuleCount, 0.0f, Weapons().arena, nullptr, 0);
					KeepWeaponGripsInFront(weapon, frame, capsules, capsuleCount, Weapons().arena.clearance);
				}
			}
		}

		// Poses her legs, spine and arms for the weapon frame, and solves the rig. A preview does not advance the easing of the rig
		void PoseBody(float dt, cr_m4x4 model, bool preview)
		{
			auto* pose = BodyPose();
			auto* weapon = HeldWeapon();
			auto& doll = config.doll;
			if (!pose || !rig) return;
			// The legs: the ankles at the stance, as high as at the bind pose, the knees bent forward, and the feet turned
			bool isLeftLead = stance.lead == EWeaponHand::Left;
			cstr legs[2] = { doll.leftLeg.c_str(), doll.rightLeg.c_str() };
			for (int32 i = 0; i < 2; i++)
			{
				bool isLead = (i == 0) == isLeftLead;
				Vec3 foot = isLead ? stance.leadFoot : stance.rearFoot;
				Degrees footYaw = isLead ? stance.leadFootYaw : stance.rearFootYaw;
				Matrix4x4 bindFoot = pose->GetBindWorld(footBones[i]);
				Vec3 ankle{ foot.x + lunge, foot.y, bindFoot.GetPosition().z };

				Matrix4x4 footTurn = HeadingMatrix(doll.modelForward, footYaw, Vec3{ 0, 0, 0 });
				Vec3 ahead{ Cos(Radians(footYaw)), Sin(Radians(footYaw)), 0 };
				Vec3 pole = ankle + Vec3{ 0, 0, 0.45f } + ahead * stance.kneePole;
				rig->SetLimbTarget(legs[i], ankle, pole, 1.0f);

				Matrix4x4 endFrame = rig->LimbEndFrame(legs[i]);
				Vec3 bindFingers{ 0, 0, 0 };
				Vec3 bindPalm{ 0, 0, 0 };
				TransformDirection(bindFoot, ColumnOf(endFrame, 0), bindFingers);
				TransformDirection(bindFoot, ColumnOf(endFrame, 1), bindPalm);
				Vec3 fingers{ 0, 0, 0 };
				Vec3 palm{ 0, 0, 0 };
				TransformDirection(footTurn, bindFingers, fingers);
				TransformDirection(footTurn, bindPalm, palm);
				rig->SetLimbEndOrientation(legs[i], fingers, palm, 1.0f);
			}

			rig->SetBodyTwist(Degrees{ stance.twist.degrees - stance.hipYaw.degrees * 0.5f });
			rig->SetBodyLean(stance.lean, Degrees{ 0 });

			// The arms: each gripping hand to its grip, the free hand to its rest
			gripsHeld = 0;
			if (!areHandFramesBuilt) BuildHandFrames(*pose);
			if (weapon && !isGripSet) SetGrips(*weapon);

						Vec3 forward{ 1, 0, 0 };
			for (int32 i = 0; i < 2; i++)
			{
				auto side = (EWeaponHand)i;
				auto& h = doll.weaponRig.hands[i];
				cstr arm = ArmOf(side);
				Vec3 shoulder = (model * pose->GetBoneWorld(shoulderBones[i] >= 0 ? shoulderBones[i] : handBones[i])).GetPosition();
				Vec3 sideAxis{ 0, i == 0 ? 1.0f : -1.0f, 0 };

				const WeaponGrip* grip = nullptr;
				if (weapon && h.isDefined)
				{
					for (int32 j = 0; j < weapon->gripCount; j++)
					{
						if (weapon->grips[j].hand == side) grip = &weapon->grips[j];
					}
				}

				if (grip)
				{
					HandGrip g = GripOf(*weapon, *grip, shoulder);
					g.target = PushOutOfTrunk(g.target, weapon->radius);
					Vec3 mid = (shoulder + g.target) * 0.5f;
					Vec3 elbowPole = mid + Vec3{ 0, 0, -0.4f } + sideAxis * 0.35f + forward * 0.15f; // Down, out to its side and forward, so the elbow bends forward
					// A hand on the other side of her body: the elbow goes forward and down, in front of her chest, so the arm goes round her front, not across or through her breast
					float across = i == 0 ? -g.target.y : g.target.y;
					if (across > 0.02f)
					{
						float t = clamp(across / 0.15f, 0.0f, 1.0f);
						elbowPole = mid + Vec3{ 0, 0, -0.45f } + sideAxis * (0.35f * (1.0f - t)) + forward * (0.15f + 0.45f * t);
					}
					rig->SetLimbTarget(arm, g.target, elbowPole, 1.0f);
					rig->SetLimbEndOrientation(arm, g.fingers, g.palm, 1.0f);
					gripsOf[i] = g;
					isOnGrip[i] = true;
					gripsHeld++;
				}
				else
				{
					isOnGrip[i] = false;
					Vec3 rest = h.isDefined ? h.rest : Vec3{ 0.05f, i == 0 ? 0.2f : -0.2f, 0.95f };
					rest.z -= stance.crouch;
					Vec3 elbowPole = (shoulder + rest) * 0.5f + sideAxis * 0.3f - forward * 0.2f;
					rig->SetLimbTarget(arm, rest, elbowPole, 0.6f);
					rig->SetLimbEndOrientation(arm, forward, sideAxis * -1.0f, 0.0f);
				}
			}

			IK::DollSurroundings surroundings;
			rig->Solve(*pose, model, preview ? 0.0f : dt, surroundings);

		}

		void PoseDoll(float dt)
		{
			auto* pose = BodyPose();
			auto* weapon = HeldWeapon();
			if (!pose || !rig) return;

			auto& doll = config.doll;
			Matrix4x4 model = HeadingMatrix(doll.modelForward, stance.hipYaw, Vec3{ lunge, 0, -stance.crouch });

			// The capsules of the body as it is posed for this frame's target weapon, not of the last frame's result: the body is posed once to the
			// target, without advancing the rig's easing, and its capsules taken, so the collision solve starts from the same state every frame and settles the same way
			weaponFrame = WeaponPoseMatrix(weaponPose);
			pose->ClearIKCorrections();
			PoseBody(0.0f, model, true);
			UpdateCapsules(*pose, model);
			solve = WeaponSolveResult();
			if (weapon)
			{
				solve = ResolveWeaponCollisions(*weapon, weaponFrame, capsules, capsuleCount, 0.0f, Weapons().arena, contacts, MAX_CONTACTS);
			}

			// Both grips of a two handed weapon in front of her trunk, so neither arm reaches behind or through her
			if (weapon)
			{
				KeepWeaponGripsInFront(*weapon, weaponFrame, capsules, capsuleCount, Weapons().arena.clearance);
			}

			// Both grips of a two handed weapon within reach of their arms, so both hands end on the shaft
			if (weapon)
			{
				BringGripsWithinReach(*weapon, weaponFrame, *pose, model);
			}

			pose->ClearIKCorrections();
			PoseBody(dt, model, false);
			if (weapon) SolveGrasps(*pose, model, *weapon);

			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			if (skeleton) skeleton->MarkPaletteStale();

			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body) body->SetModelMatrix(model);

			for (int32 i = 0; i < followerEntityCount; i++)
			{
				auto follower = API::ForIBodyComponent::Get(followerIds[i]);
				if (follower) follower->SetModelMatrix(model);
				auto followerSkeleton = API::ForISkeletonComponent::Get(followerIds[i]);
				auto* followerPose = followerSkeleton ? followerSkeleton->DollPose() : nullptr;
				if (followerPose && !followerMaps[i].empty())
				{
					followerPose->ClearIKCorrections();
					IK::FollowLeaderPose(*pose, *followerPose, ArrayInternal<int32>{ followerMaps[i].data(), followerMaps[i].size() });
					followerSkeleton->MarkPaletteStale();
				}
			}

			// How far each gripping hand's grip point ended up from its grip on the weapon, the worst of the hands
			gripGap = 0;
			for (int32 i = 0; i < 2; i++)
			{
				if (!isOnGrip[i] || !weapon) continue;
				const WeaponGrip* grip = nullptr;
				for (int32 j = 0; j < weapon->gripCount; j++)
				{
					if (weapon->grips[j].hand == (EWeaponHand)i) grip = &weapon->grips[j];
				}
				if (!grip) continue;
				Matrix4x4 endFrame = rig->LimbEndFrame(ArmOf((EWeaponHand)i));
				Vec3 palmPoint{ 0, 0, 0 };
				TransformPosition(model * pose->GetBoneWorld(handBones[i]), endFrame.GetPosition(), palmPoint);
				gripGap = max(gripGap, Length(palmPoint - WeaponPointAt(*weapon, weaponFrame, grip->along)));
			}

			auto weaponBody = API::ForIBodyComponent::Get(weaponId);
			if (weaponBody) weaponBody->SetModelMatrix(weaponFrame);

			if (showVolumes) BuildVolumesMesh();
		}

		void ResetToStance()
		{
			isSwinging = false;
			swingSeconds = 0;
			phase = ESwingPhase::None;
			isSnapped = false;
			solve = WeaponSolveResult();
			gripGap = 0;
			if (rig)
			{
				// The fresh rig of Activate has no state to forget. Two solves settle her into the stance, the capsules of the second from her posed body
				PoseAt(0);
				PoseAt(0);
			}
		}

		void PoseAt(float dt)
		{
			AdvanceWeaponPose(dt);
			PoseDoll(max(dt, 1.0e-4f));
		}

	public:
		void Build(const AnimatrixConfig& newConfig) override
		{
			bool wasActive = isActive;
			if (wasActive) Deactivate();
			config = newConfig;
			error = "";
			weaponIndex = -1;
			guardCount = swingCount = 0;
			guardChoice = swingChoice = -1;
			if (wasActive) Activate();
		}

		void Activate() override
		{
			DestroyEntities();
			isActive = true;
			error = "";

			auto& ws = Weapons();
			if (config.weaponsFile.length() == 0)
			{
				error = "The preset names no weapons file. Add (WeaponsFile \"!animatrix/weapons.sexml\") to its (Animatrix ...) directive";
			}
			else if (ws.weaponCount == 0)
			{
				error = "The weapons file defines no (Weapon ...)";
			}

			BuildFloorMesh();
			floorId = CreateBody(Matrix4x4::Identity(), FLOOR_MESH);

			int32 keep = weaponIndex >= 0 ? weaponIndex : 0;
			int32 keepGuard = guardChoice;
			int32 keepSwing = swingChoice;
			ChooseWeapon(keep);
			if (keepGuard >= 0 && keepGuard < guardCount) guardChoice = keepGuard;
			if (keepSwing >= 0 && keepSwing < swingCount) swingChoice = keepSwing;
			weaponId = CreateBody(Matrix4x4::Identity(), WEAPON_MESH);
			platform.graphics.meshes.SetShadowCasting(to_fstring(WEAPON_MESH), true);

			capsuleCount = 0;
			solve = WeaponSolveResult();
			BuildVolumesMesh();
			volumesId = CreateBody(Matrix4x4::Identity(), VOLUMES_MESH);
			platform.graphics.meshes.SetShadowCasting(to_fstring(VOLUMES_MESH), false);

			if (config.doll.path.length() > 0)
			{
				CreateDoll();
			}
			else if (error.length() == 0)
			{
				error = "The config has no doll";
			}

			ApplyTransparency();
			ResetToStance();
			RebuildSceneList();
			UpdateCamera();
			SetLights();
		}

		void Deactivate() override
		{
			DestroyEntities();
			isActive = false;
		}

		bool IsActive() const override
		{
			return isActive;
		}

		void Update(Seconds dt) override
		{
			if (!isActive) return;
			float realDt = clamp((float)dt, 0.0f, 0.1f);
			if (hasDoll)
			{
				PoseAt(realDt);
			}
			UpdateCamera();
			UpdateLights();
		}

		void CycleWeapon(int32 delta) override
		{
			if (Weapons().weaponCount == 0) return;
			ChooseWeapon(weaponIndex + delta);
			isSnapped = false;
		}

		void CycleGuard(int32 delta) override
		{
			isSwinging = false;
			guardChoice = Cycle(guardChoice, guardCount, delta);
		}

		void CycleSwing(int32 delta) override
		{
			isSwinging = false;
			swingChoice = Cycle(swingChoice, swingCount, delta);
		}

		void PlaySwing() override
		{
			auto* swing = Swing();
			auto* guard = Guard();
			if (!swing || !hasDoll) return;

			swingStart = weaponPose;
			hasSwingFrom = swing->from.length() > 0 && !(guard && Eq(guard->name.c_str(), swing->from.c_str())) && TryGetPoseOfGuard(swing->from.c_str(), swingFrom);
			hasSwingTo = swing->to.length() > 0 && TryGetPoseOfGuard(swing->to.c_str(), swingTo);
			swingSeconds = 0;
			isSwinging = true;
		}

		void SetSwingSpeed(float speed) override
		{
			swingSpeed = clamp(speed, 0.1f, 2.0f);
		}

		void SetShowVolumes(bool isShown) override
		{
			if (showVolumes == isShown) return;
			showVolumes = isShown;
			if (isActive)
			{
				if (showVolumes) BuildVolumesMesh();
				ApplyTransparency();
				RebuildSceneList();
			}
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

		void RotateViewBy(Degrees turn) override
		{
			float yaw = viewYaw.degrees + turn.degrees;
			while (yaw >= 360.0f) yaw -= 360.0f;
			while (yaw < 0) yaw += 360.0f;
			viewYaw = Degrees{ yaw };
		}

		void ResetView() override
		{
			viewYaw = Degrees{ 0 };
			viewPitch = Degrees{ 0 };
			viewZoom = 1.0f;
		}

		void GetTelemetry(WeaponTelemetry& t) const override
		{
			auto* weapon = HeldWeapon();
			auto* guard = Guard();
			auto* swing = Swing();
			t.hasDoll = hasDoll;
			t.error = error.c_str();
			t.weapon = weapon ? weapon->name.c_str() : "";
			t.guard = guard ? guard->name.c_str() : "";
			t.swing = swing ? swing->name.c_str() : "";
			t.weaponIndex = weaponIndex;
			t.weaponCount = Weapons().weaponCount;
			t.guardChoice = guardChoice;
			t.guardChoices = guardCount;
			t.swingChoice = swingChoice;
			t.swingChoices = swingCount;
			t.isSwinging = isSwinging;
			t.phase = phase;
			t.swingSeconds = swingSeconds;
			t.swingSpeed = swingSpeed;
			t.showVolumes = showVolumes;
			t.contacts = solve.contactCount;
			t.firstDepth = solve.firstDepth;
			t.residualDepth = solve.residualDepth;
			t.lowestPoint = weapon ? WeaponLowestPoint(*weapon, weaponFrame) : 0;
			t.gripGap = gripGap;
			t.grips = gripsHeld;
		}
	};
}

namespace Rococo::Animatrix
{
	IWeaponStage* CreateWeaponStage(Platform& platform)
	{
		return new WeaponStage(platform);
	}
}
