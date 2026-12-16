// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The Weapons mode apart from any scene: the weapon's geometry, the poses of its guards, the path of a swing and the solver that keeps the weapon out of the floor and her body. See animatrix.h
#include "animatrix.h"
#include <rococo.dolls.ik.h>
#include <rococo.strings.h>
#include <math.h>
#include <string.h> // strlen, strncmp

using namespace Rococo;
using namespace Rococo::Animatrix;

namespace
{
	constexpr float NEAR_HOLD_METRES = 0.08f;   // A contact this near the hold is pushed out bodily: turning about the hold would barely move it
	constexpr float MAX_TURN_RADIANS = 0.6f;    // The most one iteration turns the weapon

	Vec3 Column(cr_m4x4 m, int32 i)
	{
		switch (i)
		{
		case 0: return Vec3{ m.row0.x, m.row1.x, m.row2.x };
		case 1: return Vec3{ m.row0.y, m.row1.y, m.row2.y };
		default: return Vec3{ m.row0.z, m.row1.z, m.row2.z };
		}
	}

	Matrix4x4 FrameOf(cr_vec3 x, cr_vec3 y, cr_vec3 z, cr_vec3 origin)
	{
		return Matrix4x4
		{
			{ x.x, y.x, z.x, origin.x },
			{ x.y, y.y, z.y, origin.y },
			{ x.z, y.z, z.z, origin.z },
			{ 0, 0, 0, 1.0f }
		};
	}

	// The closest points of the segments p0-p1 and q0-q1 (Ericson, Real-Time Collision Detection 5.1.9). rococo.maths has no segment to segment test
	void ClosestPointsOfSegments(cr_vec3 p0, cr_vec3 p1, cr_vec3 q0, cr_vec3 q1, Vec3& onP, Vec3& onQ)
	{
		Vec3 d1 = p1 - p0;
		Vec3 d2 = q1 - q0;
		Vec3 r = p0 - q0;
		float a = Dot(d1, d1);
		float e = Dot(d2, d2);
		float f = Dot(d2, r);
		float s = 0;
		float t = 0;
		constexpr float EPSILON = 1.0e-8f;

		if (a <= EPSILON && e <= EPSILON)
		{
			onP = p0;
			onQ = q0;
			return;
		}

		if (a <= EPSILON)
		{
			t = clamp(f / e, 0.0f, 1.0f);
		}
		else
		{
			float c = Dot(d1, r);
			if (e <= EPSILON)
			{
				s = clamp(-c / a, 0.0f, 1.0f);
			}
			else
			{
				float b = Dot(d1, d2);
				float denom = a * e - b * b;
				s = denom > EPSILON ? clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
				t = (b * s + f) / e;
				if (t < 0)
				{
					t = 0;
					s = clamp(-c / a, 0.0f, 1.0f);
				}
				else if (t > 1.0f)
				{
					t = 1.0f;
					s = clamp((b - c) / a, 0.0f, 1.0f);
				}
			}
		}

		onP = p0 + d1 * s;
		onQ = q0 + d2 * t;
	}

	// A uniform Catmull-Rom spline through b and c, with a and d either side, at u from 0 (b) to 1 (c)
	Vec3 CatmullRom(cr_vec3 a, cr_vec3 b, cr_vec3 c, cr_vec3 d, float u)
	{
		float u2 = u * u;
		float u3 = u2 * u;
		return ((b * 2.0f) + (c - a) * u + (a * 2.0f - b * 5.0f + c * 4.0f - d) * u2 + (b * 3.0f - a - c * 3.0f + d) * u3) * 0.5f;
	}

	float SmoothStep01(float u)
	{
		float x = clamp(u, 0.0f, 1.0f);
		return x * x * (3.0f - 2.0f * x);
	}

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
		ClosestPointsOfSegments(a, b, c.a, c.b, onWeapon, onBody);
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
}

namespace Rococo::Animatrix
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
		Matrix4x4 m = FrameOf(x, y, z, Vec3{ 0, 0, 0 });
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
			u = SmoothStep01(u);
		}

		const Vec3& a = poses[max(0, k - 1)].hold;
		const Vec3& b = poses[k].hold;
		const Vec3& c = poses[k + 1].hold;
		const Vec3& d = poses[min(n - 1, k + 2)].hold;
		sample.pose.hold = CatmullRom(a, b, c, d, u);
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
			Vec3 x = Column(frame, 0) * (0.5f * weapon.crossLength);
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

				Vec3 a = s.a;
				if (s.part == EWeaponPart::Rod)
				{
					if (bladeStart >= s.alongB) continue;
					a = WeaponPointAt(weapon, frame, max(s.alongA, bladeStart));
				}

				for (int32 j = 0; j < capsuleCount; j++)
				{
					auto& c = capsules[j];
					if (c.part == EBodyPart::Forearm) continue;
					if (s.part != EWeaponPart::Rod && c.part == EBodyPart::UpperArm) continue;
					TestCapsule(a, s.b, s.radius, c, j, clearance, worst);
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
			if (isNearHold || iteration >= maxIterations / 2)
			{
				// Bodily: the hands follow it
				frame.SetPosition(hold + worst.normal * worst.depth);
				continue;
			}

			// Turned about the hold, so the grips barely move, until the point is out along the normal
			float turn = min(MAX_TURN_RADIANS, worst.depth / leverLength);
			Matrix4x4 rotation = Dolls::IK::RotationAboutAxis(unitAxis, turn);
			Vec3 x, y, z;
			TransformDirection(rotation, Column(frame, 0), x);
			TransformDirection(rotation, Column(frame, 1), y);
			TransformDirection(rotation, Column(frame, 2), z);
			frame = FrameOf(x, y, z, hold);
		}

		return result;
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
