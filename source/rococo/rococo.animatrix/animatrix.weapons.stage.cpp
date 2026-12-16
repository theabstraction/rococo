// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The Weapons mode of the animatrix: a scene of its own, apart from the track of the locomotion stage. She stands on a floor at the world origin in a fighting stance, with a weapon of the weapons file in her hands.
// Her own bodies of the doll are posed by a rig of this stage, not by the doll house, so nothing of the walk runs here, and the track's stage keeps its state while this one shows.
// Each frame: the weapon's pose comes from the guard, or from the swing that plays; the solver of animatrix.weapons.cpp turns it out of the floor and her body capsules; her legs are put in the stance,
// her spine is turned and her hands are put on the grips by the rig's two bone limbs, end orientations and finger grips. No bone name is known here: they come from the doll file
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
		bool isGripSet = false;     // The grips, end offsets and finger curls of the weapon are given to the rig

		// The live state
		WeaponStance stance;
		WeaponPose weaponPose;
		Matrix4x4 weaponFrame = Matrix4x4::Identity();
		bool isSwinging = false;
		float swingSeconds = 0;
		float swingSpeed = 1.0f;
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

			auto* weapon = Weapon();
			if (weapon)
			{
				float hold = WeaponHoldAlong(*weapon);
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

			isSnapped = true;
		}

		// The palm's grip on the weapon: where the end offset of the hand goes, and the way the fingers and palm face
		struct HandGrip
		{
			Vec3 target{ 0, 0, 0 };
			Vec3 fingers{ 1, 0, 0 };
			Vec3 palm{ 0, 1, 0 };
		};

		HandGrip GripOf(const WeaponSettings& weapon, const WeaponGrip& grip, cr_vec3 shoulder, float fingerSign) const
		{
			HandGrip g;
			g.target = WeaponPointAt(weapon, weaponFrame, grip.along);
			Vec3 axis = Unit(ColumnOf(weaponFrame, 2), Vec3{ 0, 0, 1 });
			Vec3 toGrip = g.target - shoulder;
			Vec3 across = toGrip - axis * Dot(toGrip, axis);
			g.palm = Unit(across, Unit(Cross(axis, Vec3{ 0, 0, 1 }), Vec3{ 1, 0, 0 }));
			Vec3 fingers = grip.hand == EWeaponHand::Right ? Cross(g.palm, axis) : Cross(axis, g.palm);
			g.fingers = fingers * fingerSign;
			return g;
		}

		cstr ArmOf(EWeaponHand hand) const
		{
			return hand == EWeaponHand::Left ? config.doll.leftArm.c_str() : config.doll.rightArm.c_str();
		}

		// The end offsets and finger curls of the hands for the weapon, given once a weapon is chosen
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
					rig->SetLimbEndOffset(arm, h.palmCentre + h.palmNormal * (h.palmDepth + weapon.radius));
					if (h.fingers.length() > 0) rig->SetGrip(h.fingers.c_str(), h.fingerCurl, 1.0f);
					if (h.thumb.length() > 0) rig->SetGrip(h.thumb.c_str(), h.thumbCurl, 1.0f);
				}
				else
				{
					rig->SetLimbEndOffset(arm, Vec3{ 0, 0, 0 });
					if (h.fingers.length() > 0) rig->ClearGrip(h.fingers.c_str());
					if (h.thumb.length() > 0) rig->ClearGrip(h.thumb.c_str());
				}
			}
			isGripSet = true;
		}

		void PoseDoll(float dt)
		{
			auto* pose = BodyPose();
			auto* weapon = Weapon();
			if (!pose || !rig) return;

			auto& doll = config.doll;
			Matrix4x4 model = HeadingMatrix(doll.modelForward, stance.hipYaw, Vec3{ 0, 0, -stance.crouch });

			// The capsules come from the pose of the last frame, before the IK of this one is cleared
			UpdateCapsules(*pose, model);

			weaponFrame = WeaponPoseMatrix(weaponPose);
			solve = WeaponSolveResult();
			if (weapon)
			{
				solve = ResolveWeaponCollisions(*weapon, weaponFrame, capsules, capsuleCount, 0.0f, Weapons().arena, contacts, MAX_CONTACTS);
			}

			pose->ClearIKCorrections();

			// The legs: the ankles at the stance, as high as at the bind pose, the knees bent forward, and the feet turned
			bool isLeftLead = stance.lead == EWeaponHand::Left;
			cstr legs[2] = { doll.leftLeg.c_str(), doll.rightLeg.c_str() };
			for (int32 i = 0; i < 2; i++)
			{
				bool isLead = (i == 0) == isLeftLead;
				Vec3 foot = isLead ? stance.leadFoot : stance.rearFoot;
				Degrees footYaw = isLead ? stance.leadFootYaw : stance.rearFootYaw;
				Matrix4x4 bindFoot = pose->GetBindWorld(footBones[i]);
				Vec3 ankle{ foot.x, foot.y, bindFoot.GetPosition().z };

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
			if (weapon && !isGripSet) SetGrips(*weapon);

			HandGrip gripsOf[2];
			bool isOnGrip[2] = { false, false };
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
					HandGrip g = GripOf(*weapon, *grip, shoulder, h.fingerSign);
					Vec3 mid = (shoulder + g.target) * 0.5f;
					Vec3 elbowPole = mid + Vec3{ 0, 0, -0.4f } + sideAxis * 0.35f - forward * 0.1f;
					rig->SetLimbTarget(arm, g.target, elbowPole, 1.0f);
					rig->SetLimbEndOrientation(arm, g.fingers, g.palm, 1.0f);
					gripsOf[i] = g;
					isOnGrip[i] = true;
					gripsHeld++;
				}
				else
				{
					Vec3 rest = h.isDefined ? h.rest : Vec3{ 0.05f, i == 0 ? 0.2f : -0.2f, 0.95f };
					rest.z -= stance.crouch;
					Vec3 elbowPole = (shoulder + rest) * 0.5f + sideAxis * 0.3f - forward * 0.2f;
					rig->SetLimbTarget(arm, rest, elbowPole, 0.6f);
					rig->SetLimbEndOrientation(arm, forward, sideAxis * -1.0f, 0.0f);
				}
			}

			IK::DollSurroundings surroundings;
			rig->Solve(*pose, model, dt, surroundings);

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

			// How far each gripping hand's grip point ended up from its grip on the weapon
			gripGap = 0;
			for (int32 i = 0; i < 2; i++)
			{
				if (!isOnGrip[i]) continue;
				Matrix4x4 endFrame = rig->LimbEndFrame(ArmOf((EWeaponHand)i));
				Vec3 palmPoint{ 0, 0, 0 };
				TransformPosition(model * pose->GetBoneWorld(handBones[i]), endFrame.GetPosition(), palmPoint);
				gripGap = max(gripGap, Length(palmPoint - gripsOf[i].target));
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
			auto* weapon = Weapon();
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
