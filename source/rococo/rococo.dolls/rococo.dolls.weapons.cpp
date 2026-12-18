// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The Weapons mode apart from any scene: the weapon's geometry, the poses of its guards, the path of a swing and the solver that keeps the weapon out of the floor and her body. See rococo.dolls.weapons.h
#include <rococo.dolls.weapons.h>
#include <rococo.dolls.ik.h>
#include <rococo.strings.h>
#include <math.h>
#include <string.h> // strlen, strncmp

using namespace Rococo;
using namespace Rococo::Dolls::Weapons;

namespace
{
	constexpr float NEAR_HOLD_METRES = 0.08f;   // A contact this near the hold is pushed out bodily: turning about the hold would barely move it
	constexpr float MAX_TURN_RADIANS = 0.6f;    // The most one iteration turns the weapon
	constexpr float MIN_FORWARD_NORMAL = 0.3f;  // A butt side contact whose normal points ahead at least this much is pushed out ahead of her
	constexpr float MAX_FORWARD_PUSH = 3.0f;     // The most, in depths, such a forward push moves the weapon

	struct Penetration
	{
		Vec3 point{ 0, 0, 0 };
		Vec3 normal{ 0, 0, 1 };
		float depth = 0;
		int32 capsule = -1;
	};

	void TestFloor(cr_vec3 p, float radius, float floorZ, float clearance, Penetration& worst)
	{
		float depth = floorZ + radius + clearance - p.z;
		if (depth > worst.depth)
		{
			worst.point = p;
			worst.normal = Vec3{ 0, 0, 1 };
			worst.depth = depth;
			worst.capsule = -1;
		}
	}

	void TestCapsule(cr_vec3 a, cr_vec3 b, float radius, const BodyCapsule& c, int32 index, float clearance, Penetration& worst)
	{
		Vec3 onWeapon, onBody;
		Maths::Kinematics::GetClosestPointsOfSegments(a, b, c.a, c.b, OUT onWeapon, OUT onBody);
		Vec3 away = onWeapon - onBody;
		float distance = Length(away);
		float depth = radius + c.radius + clearance - distance;
		if (depth <= worst.depth)
		{
			return;
		}

		Vec3 normal{ 0, 0, 1 };
		if (distance < 1.0e-5f || !TryNormalize(away, normal))
		{
			// On the capsule's axis: out sideways from it, else up
			Vec3 axis = c.b - c.a;
			Vec3 side = Cross(axis, Vec3{ 0, 0, 1 });
			if (!TryNormalize(side, normal)) normal = Vec3{ 0, 0, 1 };
		}

		worst.point = onWeapon;
		worst.normal = normal;
		worst.depth = depth;
		worst.capsule = index;
	}

	float TopGripAlong(const WeaponSettings& w)
	{
		float top = 0;
		for (int32 i = 0; i < w.gripCount; i++)
		{
			top = max(top, w.grips[i].along);
		}
		return w.gripCount > 0 ? top : 0.5f * w.length;
	}
	// The body capsules of her trunk: the pelvis, the torso and the head
	bool IsTrunk(EBodyPart part)
	{
		return part == EBodyPart::Pelvis || part == EBodyPart::Torso || part == EBodyPart::Head;
	}

	// The front of her trunk, facing space (x ahead): the furthest forward its capsules reach
	bool TryGetTrunkFront(const BodyCapsule* capsules, int32 capsuleCount, float& front)
	{
		bool found = false;
		front = 0;
		for (int32 i = 0; i < capsuleCount; i++)
		{
			auto& c = capsules[i];
			if (!IsTrunk(c.part)) continue;
			float f = max(c.a.x, c.b.x) + c.radius;
			front = found ? max(front, f) : f;
			found = true;
		}
		return found;
	}

	// The height of her shoulders, from the tops of the upper arm capsules, or of the trunk if she has none
	float ShoulderHeight(const BodyCapsule* capsules, int32 capsuleCount)
	{
		float top = -1.0e30f;
		for (int32 i = 0; i < capsuleCount; i++)
		{
			auto& c = capsules[i];
			if (c.part == EBodyPart::UpperArm) top = max(top, max(c.a.z, c.b.z));
		}

		if (top > -1.0e29f) return top;

		for (int32 i = 0; i < capsuleCount; i++)
		{
			auto& c = capsules[i];
			if (IsTrunk(c.part)) top = max(top, max(c.a.z, c.b.z) + c.radius);
		}
		return top > -1.0e29f ? top : 1.3f;
	}

	// The middle of her trunk along her facing, facing space (x ahead): the mean of its capsules' ends
	float TrunkMiddle(const BodyCapsule* capsules, int32 capsuleCount)
	{
		float sum = 0;
		int32 n = 0;
		for (int32 i = 0; i < capsuleCount; i++)
		{
			auto& c = capsules[i];
			if (!IsTrunk(c.part)) continue;
			sum += 0.5f * (c.a.x + c.b.x);
			n++;
		}
		return n > 0 ? sum / (float)n : 0.0f;
	}

	// Turns the frame about the pivot by the rotation
	void TurnFrameAbout(Matrix4x4& frame, cr_m4x4 rotation, cr_vec3 pivot)
	{
		Vec3 x{ 0, 0, 0 };
		Vec3 y{ 0, 0, 0 };
		Vec3 z{ 0, 0, 0 };
		TransformDirection(rotation, Maths::GetColumn(frame, 0), x);
		TransformDirection(rotation, Maths::GetColumn(frame, 1), y);
		TransformDirection(rotation, Maths::GetColumn(frame, 2), z);
		Vec3 offset = frame.GetPosition() - pivot;
		Vec3 turned{ 0, 0, 0 };
		TransformDirection(rotation, offset, turned);
		frame = Maths::FrameFromAxes(x, y, z, pivot + turned);
	}
}

namespace Rococo::Dolls::Weapons
{
	float WeaponHoldAlong(const WeaponSettings& weapon)
	{
		if (weapon.gripCount <= 0)
		{
			return 0.5f * weapon.length;
		}

		float sum = 0;
		for (int32 i = 0; i < weapon.gripCount; i++)
		{
			sum += weapon.grips[i].along;
		}
		return sum / (float)weapon.gripCount;
	}

	bool TryMakeWeaponPose(cr_vec3 hold, cr_vec3 point, cr_vec3 edge, WeaponPose& pose)
	{
		Vec3 z{ 0, 0, 1 };
		if (!TryNormalize(point, z))
		{
			return false;
		}

		// The edge made perpendicular to the point. An edge along the point takes the way down, else ahead
		Vec3 x = edge - z * Dot(edge, z);
		if (!TryNormalize(x, x))
		{
			Vec3 down{ 0, 0, -1 };
			x = down - z * Dot(down, z);
			if (!TryNormalize(x, x))
			{
				Vec3 ahead{ 1, 0, 0 };
				x = ahead - z * Dot(ahead, z);
				if (!TryNormalize(x, x)) return false;
			}
		}

		Vec3 y = Cross(z, x);
		Matrix4x4 m = Maths::FrameFromAxes(x, y, z, Vec3{ 0, 0, 0 });
		Matrix4x4::GetRotationQuat(m, pose.rotation);
		pose.hold = hold;
		return true;
	}

	Matrix4x4 WeaponPoseMatrix(const WeaponPose& pose)
	{
		Matrix4x4 m = Matrix4x4::Identity();
		Matrix4x4::FromQuat(pose.rotation, m);
		m.SetPosition(pose.hold);
		return m;
	}

	Vec3 WeaponPointAt(const WeaponSettings& weapon, cr_m4x4 frame, float along)
	{
		Vec3 p{ 0, 0, 0 };
		TransformPosition(frame, Vec3{ 0, 0, along - WeaponHoldAlong(weapon) }, p);
		return p;
	}

	float WeaponGripRadius(const WeaponSettings& weapon)
	{
		if (weapon.gripRadius > 0) return weapon.gripRadius;
		// As the weapon mesh draws it: a wrapped handle of a steel weapon is 1.15 times its radius
		if (weapon.material != EWeaponMaterial::Wood && weapon.handleLength > 0) return 1.15f * weapon.radius;
		return weapon.radius;
	}

	bool IsNamedIn(cstr nameList, cstr name)
	{
		if (!nameList || !name || !*name) return false;
		size_t n = strlen(name);
		cstr p = nameList;
		while (*p)
		{
			while (*p == ' ' || *p == ',' || *p == '\t') p++;
			cstr start = p;
			while (*p && *p != ' ' && *p != ',' && *p != '\t') p++;
			if ((size_t)(p - start) == n && strncmp(start, name, n) == 0)
			{
				return true;
			}
		}
		return false;
	}

	int32 FindWeapon(const WeaponsSettings& weapons, cstr name)
	{
		for (int32 i = 0; i < weapons.weaponCount; i++)
		{
			if (Strings::Eq(weapons.weapons[i].name, name)) return i;
		}
		return -1;
	}

	int32 FindGuard(const WeaponsSettings& weapons, cstr name)
	{
		for (int32 i = 0; i < weapons.guardCount; i++)
		{
			if (Strings::Eq(weapons.guards[i].name, name)) return i;
		}
		return -1;
	}

	void ResolveGuardStance(const WeaponsSettings& weapons, const GuardSettings& guard, WeaponStance& stance)
	{
		stance = weapons.stance;
		EWeaponHand lead = guard.hasLead ? guard.lead : stance.lead;
		if (lead != stance.lead)
		{
			// The mirror image, left for right
			stance.leadFoot.y = -stance.leadFoot.y;
			stance.rearFoot.y = -stance.rearFoot.y;
			stance.leadFootYaw = Degrees{ -stance.leadFootYaw.degrees };
			stance.rearFootYaw = Degrees{ -stance.rearFootYaw.degrees };
			stance.hipYaw = Degrees{ -stance.hipYaw.degrees };
			stance.twist = Degrees{ -stance.twist.degrees };
			stance.lead = lead;
		}

		if (guard.hasCrouch) stance.crouch = guard.crouch;
		if (guard.hasTwist) stance.twist = guard.twist;
		if (guard.hasLean) stance.lean = guard.lean;
	}

	bool TryGetGuardPose(const GuardSettings& guard, float crouch, WeaponPose& pose)
	{
		Vec3 hold = guard.hold;
		hold.z -= crouch;
		return TryMakeWeaponPose(hold, guard.point, guard.edge, pose);
	}

	float SwingTotalSeconds(const SwingSettings& swing, bool hasApproach)
	{
		return (hasApproach ? max(0.0f, swing.approach) : 0.0f) + max(0.0f, swing.duration) + max(0.0f, swing.recovery);
	}

	void SampleSwing(const SwingSettings& swing, const WeaponPose& guard, const WeaponPose* from, const WeaponPose* to, float crouch, float seconds, SwingSample& sample)
	{
		// The poses the path goes through, their times and the phase of the stretch up to each
		enum { MAX_POINTS = MAX_SWING_KEYS + 4 };
		WeaponPose poses[MAX_POINTS];
		float times[MAX_POINTS] = { 0 };
		ESwingPhase phases[MAX_POINTS] = { ESwingPhase::None };
		int32 n = 0;

		poses[n] = guard;
		times[n] = 0;
		phases[n++] = ESwingPhase::None;

		float start = 0;
		if (from)
		{
			start = max(0.0f, swing.approach);
			poses[n] = *from;
			times[n] = start;
			phases[n++] = ESwingPhase::Approach;
		}

		float lastTime = start;
		for (int32 i = 0; i < swing.keyCount && i < MAX_SWING_KEYS; i++)
		{
			auto& k = swing.keys[i];
			WeaponPose p;
			Vec3 hold = k.hold;
			hold.z -= crouch;
			if (!TryMakeWeaponPose(hold, k.point, k.edge, p)) continue;
			float t = start + clamp(k.time, 0.0f, max(0.0f, swing.duration));
			if (t <= lastTime) t = lastTime + 0.001f;
			poses[n] = p;
			times[n] = t;
			phases[n++] = k.phase;
			lastTime = t;
		}

		float end = max(lastTime + 0.001f, start + max(0.0f, swing.duration));
		poses[n] = to ? *to : guard;
		times[n] = end;
		phases[n++] = swing.keyCount > 0 ? ESwingPhase::FollowThrough : ESwingPhase::Strike;

		// A swing with a To guard ends in it, and the host takes it as her guard; else she recovers to the guard she started in
		poses[n] = to ? *to : guard;
		times[n] = end + max(0.001f, swing.recovery);
		phases[n++] = ESwingPhase::Recovery;

		if (seconds >= times[n - 1])
		{
			sample.pose = to ? *to : guard;
			sample.phase = ESwingPhase::None;
			sample.isFinished = true;
			return;
		}

		sample.isFinished = false;
		int32 k = 0;
		while (k + 1 < n - 1 && seconds >= times[k + 1]) k++;

		float span = max(1.0e-4f, times[k + 1] - times[k]);
		float u = clamp((seconds - times[k]) / span, 0.0f, 1.0f);
		ESwingPhase phase = phases[k + 1];
		if (phase == ESwingPhase::Approach || phase == ESwingPhase::Recovery)
		{
			u = Maths::SmoothStep01(u);
		}

		const Vec3& a = poses[max(0, k - 1)].hold;
		const Vec3& b = poses[k].hold;
		const Vec3& c = poses[k + 1].hold;
		const Vec3& d = poses[min(n - 1, k + 2)].hold;
		sample.pose.hold = Maths::CatmullRom(a, b, c, d, u);
		sample.pose.rotation = InterpolateRotations(poses[k].rotation, poses[k + 1].rotation, u);
		sample.phase = phase;
	}

	int32 GetWeaponSegments(const WeaponSettings& weapon, cr_m4x4 frame, WeaponSegment* segments, int32 capacity)
	{
		int32 count = 0;
		if (capacity <= 0) return 0;

		auto& rod = segments[count++];
		rod.a = WeaponPointAt(weapon, frame, 0);
		rod.b = WeaponPointAt(weapon, frame, weapon.length);
		rod.radius = weapon.radius;
		rod.part = EWeaponPart::Rod;
		rod.alongA = 0;
		rod.alongB = weapon.length;

		if (weapon.crossLength > 0 && count < capacity)
		{
			Vec3 centre = WeaponPointAt(weapon, frame, weapon.crossAlong);
			Vec3 x = Maths::GetColumn(frame, 0) * (0.5f * weapon.crossLength);
			auto& cross = segments[count++];
			cross.a = centre - x;
			cross.b = centre + x;
			cross.radius = weapon.crossRadius;
			cross.part = EWeaponPart::Cross;
			cross.alongA = cross.alongB = weapon.crossAlong;
		}

		if (weapon.pommelRadius > 0 && count < capacity)
		{
			auto& pommel = segments[count++];
			pommel.a = pommel.b = WeaponPointAt(weapon, frame, -0.5f * weapon.pommelRadius);
			pommel.radius = weapon.pommelRadius;
			pommel.part = EWeaponPart::Pommel;
			pommel.alongA = pommel.alongB = 0;
		}

		return count;
	}

	float WeaponLowestPoint(const WeaponSettings& weapon, cr_m4x4 frame)
	{
		WeaponSegment segments[3];
		int32 n = GetWeaponSegments(weapon, frame, segments, 3);
		float lowest = 1.0e30f;
		for (int32 i = 0; i < n; i++)
		{
			lowest = min(lowest, min(segments[i].a.z, segments[i].b.z) - segments[i].radius);
		}
		return lowest;
	}

	WeaponSolveResult ResolveWeaponCollisions(const WeaponSettings& weapon, Matrix4x4& frame, const BodyCapsule* capsules, int32 capsuleCount, float floorZ, const WeaponArenaSettings& arena, WeaponContact* contacts, int32 contactCapacity)
	{
		WeaponSolveResult result;
		float clearance = max(0.0f, arena.clearance);
		float bladeStart = TopGripAlong(weapon) + max(0.0f, arena.handClearance);
		int32 maxIterations = clamp(arena.solverIterations, 1, 64);

		for (int32 iteration = 0; iteration <= maxIterations; iteration++)
		{
			WeaponSegment segments[3];
			int32 n = GetWeaponSegments(weapon, frame, segments, 3);

			Penetration worst;
			for (int32 i = 0; i < n; i++)
			{
				auto& s = segments[i];
				TestFloor(s.a, s.radius, floorZ, clearance, worst);
				TestFloor(s.b, s.radius, floorZ, clearance, worst);

				if (s.part == EWeaponPart::Rod)
				{
					// Beyond the top grip, past handClearance, the rod is kept out of every capsule but the forearms
					float split = clamp(bladeStart, s.alongA, s.alongB);
					if (split < s.alongB)
					{
						Vec3 bladeA = WeaponPointAt(weapon, frame, split);
						for (int32 j = 0; j < capsuleCount; j++)
						{
							auto& c = capsules[j];
							if (c.part == EBodyPart::Forearm) continue;
							TestCapsule(bladeA, s.b, s.radius, c, j, clearance, worst);
						}
					}

					// From the butt to there, the shaft and both grips may pass close to the arms that hold it, but not through her trunk:
					// the pelvis, torso, chest and head. Skipping this part let the rear of the staff and its rear grip sink into her chest (Contacts 0)
					if (split > s.alongA)
					{
						Vec3 gripB = WeaponPointAt(weapon, frame, split);
						for (int32 j = 0; j < capsuleCount; j++)
						{
							auto& c = capsules[j];
							if (!IsTrunk(c.part)) continue;
							TestCapsule(s.a, gripB, s.radius, c, j, clearance, worst);
						}
					}
					continue;
				}

				for (int32 j = 0; j < capsuleCount; j++)
				{
					auto& c = capsules[j];
					if (c.part == EBodyPart::Forearm) continue;
					if (c.part == EBodyPart::UpperArm) continue;
					TestCapsule(s.a, s.b, s.radius, c, j, clearance, worst);
				}
			}

			if (iteration == 0)
			{
				result.firstDepth = worst.depth;
			}

			result.residualDepth = worst.depth;
			if (worst.depth <= 1.0e-5f || iteration == maxIterations)
			{
				break;
			}

			result.iterations = iteration + 1;
			if (result.contactCount < contactCapacity && contacts)
			{
				auto& c = contacts[result.contactCount++];
				c.point = worst.point;
				c.normal = worst.normal;
				c.depth = worst.depth;
				c.capsule = worst.capsule;
			}

			Vec3 hold = frame.GetPosition();
			Vec3 lever = worst.point - hold;
			Vec3 axis = Cross(lever, worst.normal);
			float leverLength = Length(lever);
			Vec3 unitAxis{ 1, 0, 0 };
			bool isNearHold = leverLength < NEAR_HOLD_METRES || !TryNormalize(axis, unitAxis) || Length(axis) < 0.2f * leverLength;

			// A contact on the butt side of the hold, such as the pommel of a sword held low with its point down and forward (Alber, Gedan) sunk in her belly:
			// turning about the hold to free it swings the long blade on the other side of the hold sideways, across her body, and crosses her arms.
			// So such a contact moves the weapon bodily, ahead of her when the contact pushes it forward, keeping the direction the guard gives the blade
			bool isButtSide = worst.capsule >= 0 && Dot(lever, Maths::GetColumn(frame, 2)) < 0.0f;
			if (isButtSide || isNearHold || iteration >= maxIterations / 2)
			{
				// Bodily: the hands follow it
				Vec3 push = worst.normal * worst.depth;
				Vec3 ahead{ 1, 0, 0 }; // Facing space: x ahead
				float forward = Dot(worst.normal, ahead);
				if (isButtSide && forward > MIN_FORWARD_NORMAL)
				{
					push = ahead * min(worst.depth / forward, MAX_FORWARD_PUSH * worst.depth);
				}
				frame.SetPosition(hold + push);
				continue;
			}

			// Turned about the hold, so the grips barely move, until the point is out along the normal
			float turn = min(MAX_TURN_RADIANS, worst.depth / leverLength);
			Matrix4x4 rotation = Maths::Kinematics::RotationAboutAxis(unitAxis, turn);
			Vec3 x, y, z;
			TransformDirection(rotation, Maths::GetColumn(frame, 0), x);
			TransformDirection(rotation, Maths::GetColumn(frame, 1), y);
			TransformDirection(rotation, Maths::GetColumn(frame, 2), z);
			frame = Maths::FrameFromAxes(x, y, z, hold);
		}

		return result;
	}

	// Keeps both grips of a two handed weapon in front of her trunk, before the arm IK. A grip is not in front if it is inside a trunk capsule (pelvis, torso, head), or if it is behind the middle of the trunk,
	// within the trunk's width and not above her shoulders (a grip held over her head may be behind her front). The weapon is moved forward bodily, keeping its orientation,
	// until both grips are in front, so the blade or shaft keeps the direction the guard or swing gives it. Facing space: x ahead, y to her left. Returns how many times it moved the weapon
	int32 KeepWeaponGripsInFront(const WeaponSettings& weapon, Matrix4x4& frame, const BodyCapsule* capsules, int32 capsuleCount, float clearance)
	{
		float front = 0;
		if (weapon.gripCount < 2 || !capsules || !TryGetTrunkFront(capsules, capsuleCount, front))
		{
			return 0;
		}

		float margin = max(0.0f, clearance);
		float middle = TrunkMiddle(capsules, capsuleCount);
		float shoulderZ = ShoulderHeight(capsules, capsuleCount);

		float halfWidth = 0;
		for (int32 i = 0; i < capsuleCount; i++)
		{
			auto& c = capsules[i];
			if (IsTrunk(c.part)) halfWidth = max(halfWidth, c.radius + max(fabsf(c.a.y), fabsf(c.b.y)));
		}

		// How far a grip is from being in front: 0 if it is
		auto deficit = [&](cr_vec3 g) -> float
		{
			// Hands held over her head, as in Jodan, may touch her head capsule, so only grips not above her shoulders are tested against the trunk
			float inside = 0;
			for (int32 i = 0; g.z <= shoulderZ + 0.10f && i < capsuleCount; i++)
			{
				auto& c = capsules[i];
				if (!IsTrunk(c.part)) continue;
				inside = max(inside, c.radius + margin - Maths::Kinematics::GetDistanceFromPointToSegment(g, c.a, c.b));
			}

			// Behind the middle of her trunk, within its width and not above her shoulders: behind her front but before her middle is beside her, where sword guards hold the hands
			float behind = 0;
			if (g.z <= shoulderZ + 0.10f && fabsf(g.y) < halfWidth + 0.05f)
			{
				behind = middle - g.x;
			}


			// A staff, as in Staff HighGuard or a thrust at chest height: a grip above her lower ribs (0.4 m under her shoulders) is not let behind its own shoulder, which the test above skips
			// (it lets a sword held over her head, as in Jodan, go behind her). The swing lunge carries her body forward but not the weapon, and the lag of
			// the AI physics can leave the staff behind her, so without this the rear hand of the staff ended up on or behind her right shoulder
			float behindShoulder = 0;
			if (weapon.material == EWeaponMaterial::Wood && weapon.gripCount >= 2 && g.z > shoulderZ - 0.40f)
			{
				bool found = false;
				float shoulderX = 0;
				for (int32 i = 0; i < capsuleCount; i++)
				{
					auto& c = capsules[i];
					if (c.part != EBodyPart::UpperArm) continue;
					Vec3 shoulder = c.a.z >= c.b.z ? c.a : c.b;
					if ((shoulder.y >= 0) != (g.y >= 0)) continue;
					if (!found || shoulder.x > shoulderX) shoulderX = shoulder.x;
					found = true;
				}
				if (found) behindShoulder = shoulderX + 0.12f - g.x;
			}

			return max(0.0f, max(behindShoulder, max(inside, behind)));
		};

		int32 moved = 0;
		for (int32 pass = 0; pass < 3; pass++)
		{
			Vec3 grips[2] = { WeaponPointAt(weapon, frame, weapon.grips[0].along), WeaponPointAt(weapon, frame, weapon.grips[1].along) };
			float d[2] = { deficit(grips[0]), deficit(grips[1]) };
			if (d[0] <= 1.0e-4f && d[1] <= 1.0e-4f)
			{
				break;
			}

			float shift = max(d[0], d[1]) + 0.005f;
			frame.SetPosition(frame.GetPosition() + Vec3{ shift, 0, 0 });
			moved++;
		}

		return moved;
	}

	cstr SwingPhaseName(ESwingPhase phase)
	{
		switch (phase)
		{
		case ESwingPhase::Approach: return "approach";
		case ESwingPhase::WindUp: return "wind-up";
		case ESwingPhase::Strike: return "strike";
		case ESwingPhase::FollowThrough: return "follow-through";
		case ESwingPhase::Recovery: return "recovery";
		default: return "in guard";
		}
	}

	cstr BodyPartName(EBodyPart part)
	{
		static const cstr names[] = { "Pelvis", "Torso", "Head", "UpperArm", "Forearm", "Thigh", "Shin" };
		int32 i = (int32)part;
		return (i >= 0 && i < (int32)EBodyPart::Count) ? names[i] : "?";
	}
}
