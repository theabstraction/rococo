// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The Weapons mode of the animatrix: a scene of its own, apart from the track of the locomotion stage. She stands on a floor at the world origin in a fighting stance, with a weapon of the weapons file in her hands.
// Her own bodies of the doll are posed by a rig of this stage, not by the doll house, so nothing of the walk runs here, and the track's stage keeps its state while this one shows.
// Each frame: the weapon's pose comes from the guard, or from the swing that plays; the solver of rococo.dolls.weapons.cpp turns it out of the floor and her body capsules; her legs are put in the stance,
// her spine is turned and her hands are put on the grips by the rig's two bone limbs and end orientations, and each finger joint closes until it touches the grip. No bone name is known here: they come from the doll file
#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.apparel.rendering.h>
#include <rococo.mplat.h>
#include <rococo.mplat.dolls.h>
#include <rococo.renderer.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.sexml.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <rococo.dolls.skinning.h>
#include <rococo.dolls.ik.h>
#include <rococo.dolls.ragdoll.h>
#include <rococo.dolls.walk.h>
#include <rococo.random.h>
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
	cstr const DUMMY_MESH = "animatrix.weapons.dummy";
	cstr const OPPONENT_WEAPON_MESH = "animatrix.weapons.opponent.weapon";   // The opponent's own, as its weapon slides through its hands apart from hers
	cstr const OPPONENT_VOLUMES_MESH = "animatrix.weapons.opponent.volumes";
	constexpr uint32 OPPONENT_SEED_OFFSET = 7919; // The opponent's random choices are seeded apart from hers, so the two do not move in step

	constexpr float GRIP_SLIDE_RELEASE_SECONDS = 0.15f; // The time constant of a staff's solver slide easing back when less is needed
	constexpr float GUARD_BLEND_SECONDS = 0.12f;   // The time constant of the weapon and the stance easing to a new guard, about a third of the time to settle
	constexpr float GUARD_TRANSITION_SECONDS = 0.35f;       // The shortest guard to guard transition, a smoothstep from rest to rest
	constexpr cstr USER_POSE_PING = "!models/poses/user/user-pose.sexml";
	constexpr cstr LOW_KICK_POSE_NAME = "Low_kick";
	constexpr cstr HIGH_KICK_POSE_NAME = "High-Kick-Better";
	constexpr cstr JAB_FINAL_POSE_NAME = "Jab-Final";
	constexpr cstr ROUNDHOUSE_PREP_POSE_NAME = "roundhouse-prep";
	constexpr cstr ROUNDHOUSE_MID_POSE_NAME = "roundhouse-prep-to-final";
	constexpr cstr ROUNDHOUSE_FINAL_POSE_NAME = "roundhouse-final";
	constexpr float ROUNDHOUSE_PREP_SHARE = 2.0f / 3.0f; // Of the roundhouse Duration: guard to roundhouse-prep in 0.2 s of the 0.3 s to roundhouse-final
	constexpr float ROUNDHOUSE_MID_SHARE = 5.0f / 6.0f;  // Halfway between roundhouse-prep (0.2 s) and roundhouse-final (0.3 s): 0.25 s

	Matrix4x4 PoseRotationAboutAxis(cr_vec3 axis, Radians angle)
	{
		float len = Length(axis);
		if (len < 1.0e-6f || fabsf(angle.radians) < 1.0e-7f)
		{
			return Matrix4x4::Identity();
		}

		Vec3 u = axis * (1.0f / len);
		float c = Cos(angle);
		float s = Sin(angle);
		float t = 1.0f - c;

		Matrix4x4 m = Matrix4x4::Identity();
		m.row0 = Vec4{ t * u.x * u.x + c,         t * u.x * u.y - s * u.z, t * u.x * u.z + s * u.y, 0.0f };
		m.row1 = Vec4{ t * u.x * u.y + s * u.z,   t * u.y * u.y + c,       t * u.y * u.z - s * u.x, 0.0f };
		m.row2 = Vec4{ t * u.x * u.z - s * u.y,   t * u.y * u.z + s * u.x, t * u.z * u.z + c,       0.0f };
		return m;
	}

	Matrix4x4 PoseExtractPureRotation(const Matrix4x4& m)
	{
		Vec3 c0 = NormalizeOr(Vec3{ m.row0.x, m.row1.x, m.row2.x }, Vec3{ 1, 0, 0 });
		Vec3 c1 = NormalizeOr(Vec3{ m.row0.y, m.row1.y, m.row2.y }, Vec3{ 0, 1, 0 });
		Vec3 c2 = NormalizeOr(Cross(c0, c1), Vec3{ 0, 0, 1 });
		c1 = NormalizeOr(Cross(c2, c0), Vec3{ 0, 1, 0 });

		Matrix4x4 r = Matrix4x4::Identity();
		r.row0 = Vec4{ c0.x, c1.x, c2.x, 0.0f };
		r.row1 = Vec4{ c0.y, c1.y, c2.y, 0.0f };
		r.row2 = Vec4{ c0.z, c1.z, c2.z, 0.0f };
		return r;
	}

	Matrix4x4 PoseTranspose3x3(const Matrix4x4& m)
	{
		Matrix4x4 t = Matrix4x4::Identity();
		t.row0 = Vec4{ m.row0.x, m.row1.x, m.row2.x, 0.0f };
		t.row1 = Vec4{ m.row0.y, m.row1.y, m.row2.y, 0.0f };
		t.row2 = Vec4{ m.row0.z, m.row1.z, m.row2.z, 0.0f };
		return t;
	}

	float ParsePoseFloatAttr(const Rococo::Sex::SEXML::ISEXMLDirective& d, cstr attrName, float fallback)
	{
		const auto* a = d.FindAttributeByName(attrName);
		if (!a) return fallback;
		cstr s = Rococo::Sex::SEXML::AsString(a->Value()).c_str();
		return s && *s ? (float)atof(s) : fallback;
	}

	HString TrimPoseString(cstr s)
	{
		if (!s) return HString();
		while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
		size_t len = strlen(s);
		while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r' || s[len - 1] == '\n')) len--;
		if (len == 0) return HString();
		char buf[256] = { 0 };
		size_t n = len < sizeof(buf) - 1 ? len : sizeof(buf) - 1;
		memcpy(buf, s, n);
		buf[n] = 0;
		return HString(buf);
	}

	Vec3 ComputeAuthoredLimbPole(cr_vec3 rootPos, cr_vec3 midPos, cr_vec3 endPos, cr_vec3 fallbackOffset)
	{
		Vec3 chordMid = (rootPos + endPos) * 0.5f;
		Vec3 bend = midPos - chordMid;
		float bendLen = Length(bend);
		if (bendLen > 0.01f)
		{
			return midPos + bend * (0.35f / bendLen);
		}
		return chordMid + fallbackOffset;
	}
	constexpr float GUARD_TRANSITION_MAX_SECONDS = 0.60f;   // The longest, for a large change of the hold or the turn of the weapon
	constexpr float DRAG_DEGREES_PER_PIXEL = 0.3f;
	constexpr float FREE_LOOK_DEGREES_PER_PIXEL = 0.12f;
	constexpr float FREE_CAMERA_WHEEL_METRES = 0.5f;      // The free camera moves this far along its view for each click of the wheel
	constexpr float FREE_CAMERA_PITCH_LIMIT_DEGREES = 89.0f; // The free camera looks up or down to within a degree of straight up or down
	constexpr float VOLUMES_TRANSPARENCY = 0.65f;
	constexpr int32 MAX_CONTACTS = 16;

	// Swept contact between frames. A blade segment from (a0, b0) to (a1, b1) sweeps a quad, split into two triangles.
	struct SweepHit
	{
		bool hit = false;
		float fraction = 1.0f;     // 0 at the previous frame, 1 at the current frame
		float gap = 1.0e9f;        // Closest gap over the sweep, metres, negative when overlapping
		Vec3 point{ 0, 0, 0 };     // On the striking segment, at the contact fraction
		Vec3 other{ 0, 0, 0 };     // On the target
	};

	bool SegmentHitsTriangle(cr_vec3 p, cr_vec3 q, cr_vec3 a, cr_vec3 b, cr_vec3 c, OUT float& tHit, OUT Vec3& point)
	{
		Vec3 dir = q - p;
		Vec3 e1 = b - a;
		Vec3 e2 = c - a;
		Vec3 pv = Cross(dir, e2);
		float det = Dot(e1, pv);
		if (fabsf(det) < 1.0e-8f) return false;
		float inv = 1.0f / det;
		Vec3 tv = p - a;
		float u = Dot(tv, pv) * inv;
		if (u < 0.0f || u > 1.0f) return false;
		Vec3 qv = Cross(tv, e1);
		float v = Dot(dir, qv) * inv;
		if (v < 0.0f || u + v > 1.0f) return false;
		float t = Dot(e2, qv) * inv;
		if (t < 0.0f || t > 1.0f) return false;
		tHit = t;
		point = p + dir * t;
		return true;
	}

	float TriangleTime(cr_vec3 weights, float ta, float tb, float tc)
	{
		return clamp(weights.x * ta + weights.y * tb + weights.z * tc, 0.0f, 1.0f);
	}

	// Closest distance between segment pq and triangle abc, and the points
	float SegmentTriangleDistance(cr_vec3 p, cr_vec3 q, cr_vec3 a, cr_vec3 b, cr_vec3 c, OUT Vec3& onSeg, OUT Vec3& onTri, OUT Vec3& weights)
	{
		float tHit = 0.0f;
		Vec3 hit{ 0, 0, 0 };
		if (SegmentHitsTriangle(p, q, a, b, c, OUT tHit, OUT hit))
		{
			onSeg = hit;
			onTri = hit;
			Vec3 w{ 0, 0, 0 };
			Vec3 ignored = Maths::Physics::GetClosestPointOnTriangle(hit, a, b, c, OUT w);
			UNUSED(ignored);
			weights = w;
			return 0.0f;
		}
		float best = 1.0e9f;
		auto consider = [&](cr_vec3 s, cr_vec3 t, cr_vec3 w)
		{
			float d = Length(s - t);
			if (d < best)
			{
				best = d;
				onSeg = s;
				onTri = t;
				weights = w;
			}
		};
		Vec3 w{ 0, 0, 0 };
		Vec3 cp = Maths::Physics::GetClosestPointOnTriangle(p, a, b, c, OUT w);
		consider(p, cp, w);
		cp = Maths::Physics::GetClosestPointOnTriangle(q, a, b, c, OUT w);
		consider(q, cp, w);
		Vec3 onS{ 0, 0, 0 };
		Vec3 onE{ 0, 0, 0 };
		const Vec3* tv[3] = { &a, &b, &c };
		for (int32 i = 0; i < 3; i++)
		{
			Maths::Kinematics::GetClosestPointsOfSegments(*tv[i], *tv[i], p, q, OUT onE, OUT onS);
			Vec3 ww{ 0, 0, 0 };
			if (i == 0) ww = Vec3{ 1, 0, 0 };
			else if (i == 1) ww = Vec3{ 0, 1, 0 };
			else ww = Vec3{ 0, 0, 1 };
			consider(onS, *tv[i], ww);
		}
		const Vec3* ea[3] = { &a, &b, &c };
		const Vec3* eb[3] = { &b, &c, &a };
		for (int32 i = 0; i < 3; i++)
		{
			Maths::Kinematics::GetClosestPointsOfSegments(p, q, *ea[i], *eb[i], OUT onS, OUT onE);
			Vec3 ww{ 0, 0, 0 };
			float edgeLen = Length(*eb[i] - *ea[i]);
			float along = edgeLen > 1.0e-6f ? clamp(Length(onE - *ea[i]) / edgeLen, 0.0f, 1.0f) : 0.0f;
			if (i == 0) ww = Vec3{ 1.0f - along, along, 0 };
			else if (i == 1) ww = Vec3{ 0, 1.0f - along, along };
			else ww = Vec3{ along, 0, 1.0f - along };
			consider(onS, onE, ww);
		}
		return best;
	}

	void ExpandBox(Vec3& lo, Vec3& hi, cr_vec3 p, float r)
	{
		lo.x = min(lo.x, p.x - r); lo.y = min(lo.y, p.y - r); lo.z = min(lo.z, p.z - r);
		hi.x = max(hi.x, p.x + r); hi.y = max(hi.y, p.y + r); hi.z = max(hi.z, p.z + r);
	}

	bool BoxesOverlap(cr_vec3 alo, cr_vec3 ahi, cr_vec3 blo, cr_vec3 bhi)
	{
		return alo.x <= bhi.x && ahi.x >= blo.x && alo.y <= bhi.y && ahi.y >= blo.y && alo.z <= bhi.z && ahi.z >= blo.z;
	}

	// Swept blade quad against a sphere. Previous and current ends, sphere centre previous and current.
	SweepHit SweepSegmentSphere(cr_vec3 a0, cr_vec3 b0, cr_vec3 a1, cr_vec3 b1, float rodRadius, cr_vec3 c0, cr_vec3 c1, float sphereRadius)
	{
		SweepHit out;
		Vec3 shift = c1 - c0;
		Vec3 a0r = a0 + shift; // Previous blade, moved so the sphere stays at c1
		Vec3 b0r = b0 + shift;
		float reach = rodRadius + sphereRadius;
		Vec3 lo = a0r, hi = a0r;
		ExpandBox(lo, hi, a0r, reach);
		ExpandBox(lo, hi, b0r, reach);
		ExpandBox(lo, hi, a1, reach);
		ExpandBox(lo, hi, b1, reach);
		Vec3 slo = c1, shi = c1;
		ExpandBox(slo, shi, c1, sphereRadius);
		if (!BoxesOverlap(lo, hi, slo, shi)) return out;

		const Vec3 tri[2][3] = { { a0r, b0r, b1 }, { a0r, b1, a1 } };
		const float tt[2][3] = { { 0, 0, 1 }, { 0, 1, 1 } };
		for (int32 k = 0; k < 2; k++)
		{
			Vec3 w{ 0, 0, 0 };
			Vec3 cp = Maths::Physics::GetClosestPointOnTriangle(c1, tri[k][0], tri[k][1], tri[k][2], OUT w);
			float dist = Length(cp - c1);
			float gap = dist - reach;
			if (gap < out.gap)
			{
				out.gap = gap;
				out.fraction = TriangleTime(w, tt[k][0], tt[k][1], tt[k][2]);
				out.point = cp;
				Vec3 n = dist > 1.0e-6f ? (c1 - cp) * (1.0f / dist) : Vec3{ 0, 0, 1 };
				out.other = c1 - n * sphereRadius;
			}
		}
		// A collapsed quad is the segment itself, already covered by the triangles if they degenerate onto it.
		out.hit = out.gap <= 0.0f;
		return out;
	}

	SweepHit SweepSegmentCapsule(cr_vec3 a0, cr_vec3 b0, cr_vec3 a1, cr_vec3 b1, float rodRadius,
		cr_vec3 ca0, cr_vec3 cb0, cr_vec3 ca1, cr_vec3 cb1, float capsuleRadius)
	{
		SweepHit out;
		Vec3 mid0 = (ca0 + cb0) * 0.5f;
		Vec3 mid1 = (ca1 + cb1) * 0.5f;
		Vec3 shift = mid1 - mid0;
		Vec3 a0r = a0 + shift;
		Vec3 b0r = b0 + shift;
		float reach = rodRadius + capsuleRadius;
		Vec3 lo = a0r, hi = a0r;
		ExpandBox(lo, hi, a0r, reach);
		ExpandBox(lo, hi, b0r, reach);
		ExpandBox(lo, hi, a1, reach);
		ExpandBox(lo, hi, b1, reach);
		Vec3 clo = ca1, chi = ca1;
		ExpandBox(clo, chi, ca1, capsuleRadius);
		ExpandBox(clo, chi, cb1, capsuleRadius);
		ExpandBox(clo, chi, ca0 + shift, capsuleRadius);
		ExpandBox(clo, chi, cb0 + shift, capsuleRadius);
		if (!BoxesOverlap(lo, hi, clo, chi)) return out;

		const Vec3 tri[2][3] = { { a0r, b0r, b1 }, { a0r, b1, a1 } };
		const float tt[2][3] = { { 0, 0, 1 }, { 0, 1, 1 } };
		for (int32 k = 0; k < 2; k++)
		{
			Vec3 onSeg{ 0, 0, 0 };
			Vec3 onTri{ 0, 0, 0 };
			Vec3 w{ 0, 0, 0 };
			float dist = SegmentTriangleDistance(ca1, cb1, tri[k][0], tri[k][1], tri[k][2], OUT onSeg, OUT onTri, OUT w);
			float gap = dist - reach;
			if (gap < out.gap)
			{
				out.gap = gap;
				out.fraction = TriangleTime(w, tt[k][0], tt[k][1], tt[k][2]);
				out.point = onTri;
				out.other = onSeg;
			}
		}
		out.hit = out.gap <= 0.0f;
		return out;
	}

	// Continuous closest approach of two moving segments, sampled along the frame and refined. Same time on both.
	SweepHit SweepSegmentSegment(cr_vec3 a0, cr_vec3 b0, cr_vec3 a1, cr_vec3 b1, float r0,
		cr_vec3 c0, cr_vec3 d0, cr_vec3 c1, cr_vec3 d1, float r1, float slack)
	{
		SweepHit out;
		float travel = max(Length(a1 - a0), Length(b1 - b0)) + max(Length(c1 - c0), Length(d1 - d0));
		int32 samples = clamp((int32)ceilf(travel / 0.01f), 2, 24);
		float bestGap = 1.0e9f;
		float bestT = 1.0f;
		Vec3 bestP{ 0, 0, 0 };
		Vec3 bestQ{ 0, 0, 0 };
		float firstT = -1.0f;
		Vec3 firstP{ 0, 0, 0 };
		Vec3 firstQ{ 0, 0, 0 };
		auto gapAt = [&](float t, OUT Vec3& p, OUT Vec3& q)
		{
			Vec3 a = a0 + (a1 - a0) * t;
			Vec3 b = b0 + (b1 - b0) * t;
			Vec3 c = c0 + (c1 - c0) * t;
			Vec3 d = d0 + (d1 - d0) * t;
			Maths::Kinematics::GetClosestPointsOfSegments(a, b, c, d, OUT p, OUT q);
			return Length(p - q) - r0 - r1;
		};
		float prevT = 0.0f;
		Vec3 p{ 0, 0, 0 };
		Vec3 q{ 0, 0, 0 };
		float prevGap = gapAt(0.0f, OUT p, OUT q);
		if (prevGap < bestGap) { bestGap = prevGap; bestT = 0.0f; bestP = p; bestQ = q; }
		if (prevGap <= slack) { firstT = 0.0f; firstP = p; firstQ = q; }
		for (int32 i = 1; i <= samples; i++)
		{
			float t = (float)i / (float)samples;
			float gap = gapAt(t, OUT p, OUT q);
			if (gap < bestGap) { bestGap = gap; bestT = t; bestP = p; bestQ = q; }
			if (firstT < 0.0f && gap <= slack)
			{
				float lo = prevT, hi = t;
				for (int32 k = 0; k < 6; k++)
				{
					float mid = 0.5f * (lo + hi);
					Vec3 mp{ 0, 0, 0 }, mq{ 0, 0, 0 };
					if (gapAt(mid, OUT mp, OUT mq) <= slack) hi = mid; else lo = mid;
				}
				Vec3 hp{ 0, 0, 0 }, hq{ 0, 0, 0 };
				gapAt(hi, OUT hp, OUT hq);
				firstT = hi;
				firstP = hp;
				firstQ = hq;
			}
			prevT = t;
			prevGap = gap;
		}
		UNUSED(prevGap);
		out.gap = bestGap;
		if (firstT >= 0.0f)
		{
			out.hit = true;
			out.fraction = firstT;
			out.point = firstP;
			out.other = firstQ;
		}
		else
		{
			out.fraction = bestT;
			out.point = bestP;
			out.other = bestQ;
		}
		return out;
	}
	constexpr float CHEST_HEIGHT = 1.0f;

	const RGBAb STEEL_COLOUR(200, 205, 215, 255);
	const RGBAb WOOD_COLOUR(120, 80, 45, 255);
	const RGBAb WRAP_COLOUR(50, 35, 30, 255);
	const RGBAb CAPSULE_COLOUR(48, 232, 255, 255);
	const RGBAb CONTACT_COLOUR(255, 40, 40, 255);
	const RGBAb FLOOR_LIGHT(150, 145, 135, 255);
	const RGBAb FLOOR_DARK(105, 100, 95, 255);
	const RGBAb DARK_WOOD_COLOUR(85, 56, 32, 255);
	const RGBAb CANVAS_COLOUR(196, 172, 128, 255);
	const RGBAb MARK_COLOUR(170, 30, 30, 255);
	const RGBAb DUMMY_HIT_COLOUR(30, 190, 50, 255);

	// The point the elbow of an arm whose hand grips a weapon bends towards. Only the part of the pole across the line from the shoulder to the hand bends the arm: the part along it does nothing.
	// A hand ahead of her shoulder takes a pole down, out to its side and a little forward, so the elbow hangs down and out beneath the arm.
	// A hand down by her hip or behind her shoulder reaches down or back, which leaves the forward part of that pole to bend the arm, so the elbow would point forward. An elbow only flexes one way,
	// so the IK turned the upper arm round to bend it, kinking and pinching the elbow of the rear hand on the staff. So as the reach turns from ahead to down and back the pole swings behind her,
	// and the elbow points back and out, as it does with a hand on the hip.
	// A hand across her body (across > 0, metres past her midline) takes a pole forward and down, in front of her chest, so the arm goes round her front, not across or through her breast
	Vec3 GripElbowPole(cr_vec3 shoulder, cr_vec3 hand, cr_vec3 forward, cr_vec3 sideAxis, float across)
	{
		Vec3 mid = (shoulder + hand) * 0.5f;
		Vec3 reach = NormalizeOr(hand - shoulder, Vec3{ 0, 0, -1 });

		// 0 when the reach is 0.35 or more ahead, up to 1 when it is straight down or behind
		float behind = 1.0f - Maths::SmoothStep(0.05f, 0.35f, Dot(reach, forward));
		float forwardPart = 0.15f + (-0.40f - 0.15f) * behind;
		float sidePart = 0.35f;
		float downPart = 0.4f;

		if (across > 0.02f)
		{
			float t = clamp(across / 0.15f, 0.0f, 1.0f);
			downPart = 0.45f;
			sidePart *= 1.0f - t;
			forwardPart += (0.6f - forwardPart) * t;
		}

		return mid + Vec3{ 0, 0, -downPart } + sideAxis * sidePart + forward * forwardPart;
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

	// Reads up to capacity bone names, separated by spaces, commas or tabs, into out, and returns how many. Throws, naming the directive, for an unknown bone or too many
	int32 ParseBoneNames(cstr text, ArrayInternal<Geometry::Bone> bones, int32* out, int32 capacity, cstr directive)
	{
		int32 count = 0;
		cstr p = text ? text : "";
		while (*p)
		{
			while (*p == ' ' || *p == ',' || *p == '	') p++;
			cstr start = p;
			while (*p && *p != ' ' && *p != ',' && *p != '	') p++;
			size_t length = (size_t)(p - start);
			if (length == 0) continue;

			char name[128] = { 0 };
			if (length >= sizeof(name)) Throw(0, "%s: a bone name is too long", directive);
			memcpy(name, start, length);
			int32 bone = FindBoneIndex(bones, name);
			if (bone < 0) Throw(0, "%s: the skeleton has no bone %s", directive, name);
			if (count >= capacity) Throw(0, "%s: more than %d bones", directive, capacity);
			out[count++] = bone;
		}
		return count;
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

	class WeaponStage final : public IWeaponStage, public ICombatEffectBones
	{
		Platform& platform;
		AnimatrixConfig config;
		bool isActive = false;

		ROID floorId;
		ROID weaponId;
		ROID volumesId;
		ROID bodyId;
		ROID appendageIds[MAX_DOLL_APPENDAGES];
		std::vector<int32> appendageMaps[MAX_DOLL_APPENDAGES];
		bool appendageIsHair[MAX_DOLL_APPENDAGES] = {};
		bool appendageIsFace[MAX_DOLL_APPENDAGES] = {};
		int32 neckRootBone = -1; // The first bone of the gaze head chain, the neck: in first person its skin and the head are collapsed
		bool isHeadCollapsed = false; // First person: the neck's IK correction is replaced for drawing. The solved one is kept here and put back before the pose is used again
		Matrix4x4 headCorrectionBeforeCollapse = Matrix4x4::Identity();
		int32 fpView = 0;        // The combat view: 0 free look, 1 first person from the main fighter, 2 from the opponent or the dummy
		int32 appendageEntityCount = 0;
		HString fighterHairstyles[2]; // Host holds [0]=Main, [1]=Opponent saved hairstyle filenames (blank = original hair)
		AutoFree<IHairStyleTextureCache> hairStyleTexCache;
		HString customHairMeshName;
		ROID customHairEntityId;
		bool customHairActive = false;
		HairEditorSnapshot editorHair; // Last hair carried from the hair editor onto the main fighter. Kept across scene and doll rebuilds, and not saved
		ROID appliedHairIds[MAX_DOLL_APPENDAGES];
		HString appliedHairMeshNames[MAX_DOLL_APPENDAGES];
		int32 appliedHairSources[MAX_DOLL_APPENDAGES] = {}; // The appendage each applied copy was made from
		int32 appliedHairCount = 0;
		bool hasDoll = false;
		HString error;

		AutoFree<IK::IDollRig> rig;

		// Bones of her body's pose, from the names of the doll file
		int32 handBones[2] = { -1, -1 };
		int32 elbowBones[2] = { -1, -1 };
		int32 shoulderBones[2] = { -1, -1 };
		int32 pecBones[2] = { -1, -1 };          // [0] left breast, [1] right breast: clavicle_pec_l and clavicle_pec_r
		int32 bustSpineBone = -1;               // spine_05, the chest bone the breast bones hang from
		int32 hipBones[2] = { -1, -1 };
		int32 kneeBones[2] = { -1, -1 };
		int32 footBones[2] = { -1, -1 };
		float armLengths[2] = { 0.58f, 0.58f };    // Bind-pose shoulder-to-hand chain length, metres
		float legLengths[2] = { 0.85f, 0.85f };    // Bind-pose hip-to-ankle chain length, metres
		Vec3 shoulderBind[2] = { { 0, 0, 0 }, { 0, 0, 0 } }; // Bind-pose shoulders in her facing space (x ahead, y to her left, z up), metres, from the morphed bind pose
		bool hasShoulderBind[2] = { false, false };
		float authoredReach[MAX_SWINGS] = { 0 };   // Each attack profile's reach as authored or measured from its strike key, before the body's own reach limits it
		int32 strikeKeys[MAX_SWINGS] = { 0 };       // The key of the swing whose striking point gave that reach
		float measuredReach = 0.0f;                // The furthest ahead of her base any of her attacks reaches standing, metres, as last measured
		float reachShifts[MAX_SWINGS] = { 0 };     // For each attack, how far ahead of its authored hold the weapon can be carried at the strike by her arms; below 0 when they cannot hold it there
		bool hasReachShift[MAX_SWINGS] = { false };
		bool reachFromBody = false;                 // True when measuredReach came from her measured body, false when it is the authored reach or there is none
		float footBallForward[2] = { 0.0f, 0.0f }; // Horizontal distance from ankle to ball bone along forward, bind pose, metres
		float footAnkleZ[2] = { 0.0f, 0.0f };      // Bind-pose ankle height above floor, metres
		Matrix4x4 lastModel = Matrix4x4::Identity();

		struct UnarmedStrikeState
		{
			bool isActive = false;
			EUnarmedMove move = EUnarmedMove::None;
			int32 punchArm = -1;
			float punchWeight = 0.0f;
			Vec3 punchTarget{ 0, 0, 0 };
			int32 kickLeg = -1;
			int32 supportLeg = -1;
			float kickWeight = 0.0f;
			float kickExtension = 0.0f;
			Vec3 kickTarget{ 0, 0, 0 };
			float supportFootPivotDeg = 0.0f;
			float hipYawDeg = 0.0f;
			float pelvisShiftX = 0.0f;     // How far her pelvis moves ahead, metres
			float pelvisShiftY = 0.0f;
			float crouchDelta = 0.0f;
			float spineTwistDeg = 0.0f;
			float spineLeanDeg = 0.0f;
			float spineRollLeftDeg = 0.0f;
			float rearArmCounter = 0.0f;
			float punchLock = 0.0f;        // 0 to 1: how far the punching arm is locked straight, full from the strike on
			float punchChestTurnDeg = 0.0f; // How far the punch has turned her chest from the guard, degrees, to her left positive: the defensive arm turns with it
			int32 punchStepLeg = -1;       // The leg on the punching side, which steps forward as the hips turn, or -1
			float punchStep = 0.0f;        // How far that foot has stepped forward, metres
			float punchStepLift = 0.0f;    // How high that foot is lifted while it steps, metres
			bool hasChinAim = false;       // AI jab: the fist aims for the target's chin
			Vec3 chinAim{ 0, 0, 0 };        // The chin, in her facing space
			bool straightRearPunch = false; // The rear-hand strike from a stance with the lead foot ahead: a straight rear-hand punch, not an upward uppercut
			bool useLowKickKeyframe = false; // Single-keyframe Low_kick loaded from user-pose.sexml
			bool useJabKeyframe = false;     // Single-keyframe Jab-Final loaded from user-pose.sexml, blended in by its saved local rotations
			float jabWeight = 0.0f;          // 0 = guard, 1 = Jab-Final
			float jabShoulderTurnDeg = 0.0f; // How far the punching shoulder is pushed forward about the chest on top of Jab-Final, degrees, to her left positive
			bool useHighKickKeyframe = false; // Single-keyframe High-Kick-Better loaded from user-pose.sexml, its kicking leg driven by the saved local rotations
			bool useRoundhouseKeyframes = false; // Authored roundhouse keyframes (roundhouse-prep, optional roundhouse-prep-to-final, roundhouse-final) from user-pose.sexml
			int32 roundhouseFromFrame = 0;       // 0 = prep, 1 = prep-to-final, 2 = final
			int32 roundhouseToFrame = 0;         // Neighbouring authored frame to blend towards (0, 1, or 2)
			float roundhouseBlend = 0.0f;        // 0 = roundhouseFromFrame, 1 = roundhouseToFrame
			float lowKickWeight = 0.0f;      // 0 = guard stance, 1 = authored Low_kick contact keyframe
			Vec3 lowKickModelOffset{ 0, 0, 0 }; // Facing-space shift placing the authored grounded support foot on the fighter's stance foot
		};
		UnarmedStrikeState unarmedState;

		struct AuthoredBoneRotation
		{
			int32 bone = -1;
			Quat localRotation{ { 0.0f, 0.0f, 0.0f }, 1.0f };
		};

		struct LowKickKeyframeVariant
		{
			bool isValid = false;
			Vec3 anklePos[2]{ { 0, 0, 0 }, { 0, 0, 0 } };
			Vec3 kneePole[2]{ { 0, 0, 0 }, { 0, 0, 0 } };
			Vec3 kneePos[2]{ { 0, 0, 0 }, { 0, 0, 0 } };   // The authored knees, to rebuild the knee pole between the two roundhouse frames
			bool poleFromKnee = false;                      // Set on a blend of roundhouse-prep and roundhouse-final: the knee pole is rebuilt from the blended knee
			Vec3 kickHipPos[2]{ { 0, 0, 0 }, { 0, 0, 0 } };  // The authored hips, facing space
			Vec3 kickContact[2]{ { 0, 0, 0 }, { 0, 0, 0 } }; // Where the kick strikes: 0.10 m past the ankle along the shin, as the strike is scored, facing space
			Vec3 footFingers[2]{ { 1, 0, 0 }, { 1, 0, 0 } };
			Vec3 footPalm[2]{ { 0, 0, 1 }, { 0, 0, 1 } };
			Vec3 handPos[2]{ { 0, 0, 0 }, { 0, 0, 0 } };
			Vec3 elbowPole[2]{ { 0, 0, 0 }, { 0, 0, 0 } };
			Vec3 handFingers[2]{ { 1, 0, 0 }, { 1, 0, 0 } };
			Vec3 handPalm[2]{ { 0, 0, 1 }, { 0, 0, 1 } };
			bool hasKickLegRotations = false;
			Quat kickHipRotation{ { 0.0f, 0.0f, 0.0f }, 1.0f };
			Quat kickKneeRotation{ { 0.0f, 0.0f, 0.0f }, 1.0f };
			Quat kickFootRotation{ { 0.0f, 0.0f, 0.0f }, 1.0f };
			bool useDirectKickLeg = false; // Set on roundhouse-prep -> roundhouse-prep-to-final and roundhouse-prep-to-final -> roundhouse-final so the kicking leg interpolates its saved local rotations directly
			std::vector<AuthoredBoneRotation> nonLimbRotations;
		};

		bool hasLowKickPose = false;
		LowKickKeyframeVariant lowKickVariants[2]; // Indexed by combat kicking leg: 0 = left, 1 = right
		bool hasJabPose = false;
		std::vector<AuthoredBoneRotation> jabVariants[2]; // Jab-Final saved local rotations, indexed by combat jabbing arm: 0 = left, 1 = right
		bool hasHighKickPose = false;
		LowKickKeyframeVariant highKickVariants[2]; // High-Kick-Better, indexed by combat kicking leg: 0 = left, 1 = right
		bool hasRoundhousePoses = false;   // Both roundhouse-prep and roundhouse-final loaded
		bool hasRoundhouseMidPose = false; // Optional roundhouse-prep-to-final loaded
		LowKickKeyframeVariant roundhousePrepVariants[2];  // Indexed by combat kicking leg: 0 = left, 1 = right
		LowKickKeyframeVariant roundhouseMidVariants[2];   // Indexed by combat kicking leg: 0 = left, 1 = right
		LowKickKeyframeVariant roundhouseFinalVariants[2]; // Indexed by combat kicking leg: 0 = left, 1 = right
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
		bool isKeyframeMode = false;
		int32 keyframeIndex = 0;
		int32 keyframeCount = 0;
		cstr keyframeLabel = "";
		float jabPrepSeconds = 0;   // A jab whose lead foot starts ahead of the rear foot: seconds spent first stepping that foot back, before the swing itself begins
		float jabBackStep = 0;      // How far that lead foot steps back, metres, to just behind the line of the rear foot
		float rearFootHeld = 0;     // How far the rear foot stays forward of the stance, metres, after a rear-hand strike brought it up level with the lead foot
		float rearFootReturn = 0;   // The held advance being eased back to the stance, metres
		float rearFootReturnSeconds = 0; // Time into that return
		// The rear foot's follow of a long armed lunge, made as lifted steps instead of a drag
		float rearFollowHeld = 0.0f;       // How far the rear foot is forward of its anchored place, metres
		float rearFollowFrom = 0.0f;       // Where the current step started, metres
		float rearFollowClock = 0.0f;      // Seconds into the current step
		float rearFollowLift = 0.0f;       // How high the rear foot is lifted in its step, metres
		float rearFollowPhase = 0.0f;      // 0 to 1 through the current step
		float rearFollowStride = 0.0f;     // Length of the current or latest step, metres
		float rearFollowTo = 0.0f;         // Where the current step is committed to land, metres
		bool rearFollowStepping = false;   // The rear foot is in a follow or return step
		bool rearFollowLanding = false;    // The target reversed: finish this step down before starting another
		float rearStrikeAdvance = 0; // How far a rear-hand strike under way brings the rear foot forward, metres, to level with the lead foot
		bool jabFromParallelFeet = false; // The jab under way started with the feet near parallel, after a rear-hand strike
		float rearFootHoldSeconds = 0; // How long the rear foot has stayed forward since its strike ended, waiting for the follow-up jab
		static constexpr float JAB_PARALLEL_TOLERANCE = 0.08f; // Feet this close along the facing count as near parallel
		float swingSpeed = 1.0f;
		float slide = 0;            // How far the weapon has slid forward through her hands, metres
		float gripSlide = 0;        // Extra slide, metres, that a staff's solver adds so that a grip held high is not left behind its shoulder
		float builtSlide = 0;       // The slide the weapon mesh was built with
		float builtGripSlide = 0;   // The solver's extra slide the weapon mesh was built with
		float heldGripSlide = 0;    // The solver's extra slide in use, following what the solver asks for: at once when it asks for more, eased when it asks for less
		float lunge = 0;            // How far a swing has carried her forward, metres, added to her model and her feet
		bool isStaffLungeStep = false; // A staff thrust: the lunge is a step of the lead foot, the rear foot stays planted, and her body follows by a share
		float lungeLeadLift = 0;    // How high the lead foot is lifted while it steps out and back in a staff lunge, metres
		float lungeCrouch = 0;      // How far her pelvis sinks in a staff lunge, metres, so the rear leg, its foot planted, can reach back
		float staffLegLunge = 0;    // How far the lead foot of a staff lunge has stepped, metres: the same travel as the lunge, out and back in half the time
		WeaponPose swingStart;
		WeaponPose swingFrom;
		WeaponPose swingTo;
		bool hasSwingFrom = false;
		bool hasSwingTo = false;
		static constexpr int32 AIM_INTENT_HISTORY = 16; // Fixed ring buffer of recent intended striking points during windup (~0.27 s at 60 Hz)
		bool isSwingMirrored = false;    // The armed cut is reflected across her middle, so it starts on the side of the spot she attacks and sweeps toward it
		bool hasSwingMirrorDecision = false; // The mirror is chosen once, on the first frame of the swing, and held until the swing ends
		float aimMirrorBlend = 0.0f;     // 0 to 1: how far the current pose is blended into the mirrored swing (0 at guard, 1 through strike)
		Vec3 aimCrossOffset{ 0, 0, 0 };  // Single smoothed aim offset for the whole cut, facing space, metres; frozen from Strike through FollowThrough
		bool hasAimCrossOffset = false;  // True once aimCrossOffset has been seeded for this swing
		bool aimOffsetFrozen = false;    // True from the Strike key through FollowThrough while the offset is held constant
		float aimPredCrossTime = -1.0f;  // Predicted crossing time into the swing, seconds (-1 when inactive)
		Vec3 aimPredCrossPos{ 0, 0, 0 }; // Predicted crossing point used for aiming, world, metres
		float aimCrossStrikeZ = 0.0f;    // Height of the predicted crossing point used for aiming, facing space, metres
		float aimArmDelay = 0.0f;        // Smoothed arm-physics time lag estimated during windup, seconds
		Vec3 aimIntentHistoryPos[AIM_INTENT_HISTORY] = {};
		float aimIntentHistoryTime[AIM_INTENT_HISTORY] = {};
		int32 aimIntentHistoryCount = 0;
		int32 aimIntentHistoryHead = 0;
		Vec3 aimIntentStrike{ 0, 0, 0 };  // Striking point of the intention the arms chase, facing space, metres, this frame
		Vec3 aimDrawnStrike{ 0, 0, 0 };   // Striking point of the weapon the arms actually drew, facing space, metres, this frame
		Vec3 logSwingPos{ 0, 0, 0 };      // Sampled swing hold before the aim correction, world, metres
		Vec3 logSwingBlade{ 1, 0, 0 };    // Sampled swing blade direction before the aim correction, world
		Vec3 logIntentPos{ 0, 0, 0 };     // Intended weapon hold before the arm physics, world, metres
		Vec3 logIntentBlade{ 1, 0, 0 };   // Intended blade direction before the arm physics, world
		float logAimY = 0.0f;            // Aim correction applied sideways this frame, facing space, metres
		float logAimZ = 0.0f;            // Aim correction applied vertically this frame, facing space, metres
		float logTargetY = 0.0f;         // World y of the spot her attack is aimed at, metres
		ESwingPhase phase = ESwingPhase::None;
		bool isSnapped = false;

		// A guard to guard transition: from the pose and the stance she had when the guard changed, to the new guard's, on a smoothstep over guardTransitionDuration
		int32 posedGuardChoice = -1;
		bool isGuardTransition = false;
		float guardTransitionSeconds = 0;
		float guardTransitionDuration = GUARD_TRANSITION_SECONDS;
		WeaponPose guardTransitionFromPose;
		WeaponStance guardTransitionFromStance;
		// Velocity of weaponPose, in her facing space, over the last advance, so a guard transition that interrupts a swing can carry it on
		Vec3 posedHoldVelocity{ 0, 0, 0 };
		Vec3 posedSpin{ 0, 0, 0 }; // Rotation vector, radians per second
		Vec3 guardTransitionHoldVelocity{ 0, 0, 0 };
		Vec3 guardTransitionSpin{ 0, 0, 0 };
		// Drawn weapon hold relative to her pelvis, from the previous frame, so a sudden constraint jump while she is not swinging can be spread over several frames
		Vec3 lastDrawnHold{ 0, 0, 0 };
		Vec3 drawnHoldVelocity{ 0, 0, 0 };
		bool hasDrawnWeapon = false;
		bool isSpreadingDrawnJump = false;
		bool drawnUpdatedThisAdvance = false;
		Vec3 previousDrawnHold{ 0, 0, 0 };
		Vec3 previousDrawnVelocity{ 0, 0, 0 };
		int32 unarmedGuardFrom = -1;       // Unarmed: the guard she is leaving in a guard transition, so her hands blend from its pose
		float unarmedGuardBlend = 1.0f;    // Unarmed: 0 at the start of a guard transition to 1 at its end, eased
		float unarmedGuardSwitchIn = 0.0f; // Unarmed: seconds until her next guard change

		// Unarmed guard motion: her guard hands never settle. In range they ease toward one guard and set off for another once a random
		// share (10 to 99%) of that blend is done. Out of range they hang relaxed by her sides with small twitches. Offsets are from each
		// shoulder in facing space (x ahead, y to her left, z up), so they follow her body as it turns and steps
		struct UnarmedGuardMotion
		{
			bool isStarted = false;        // The blend has a start and a target
			bool hasDrawn = false;         // drawn[] holds where her guard hands were drawn last frame
			bool wasStriking = false;      // A punch, kick or taunt placed her hands last frame
			bool isRelaxed = false;        // Out of range: arms down
			int32 fromGuard = -1;          // The guard the blend leaves, -1 for the relaxed arms
			int32 toGuard = -1;            // The guard the blend goes to, -1 for the relaxed arms
			float progress = 0.0f;         // 0 at the start of the blend to 1 at its target
			float switchAt = 1.0f;         // The share of the blend at which she sets off for another guard, 0.10 to 0.99
			float relaxWeight = 0.0f;      // 0 guard arms, 1 relaxed arms, eased
			float clock = 0.0f;            // Seconds of guard motion, for the twitches
			float twitchPhase[6] = { 0, 0, 0, 0, 0, 0 };
			float blendStartClock = 0.0f;  // Seconds on clock when this blend started, for the combat log
			Vec3 from[2];                  // Offsets at the start of the blend, left arm then right
			Vec3 drawn[2];                 // Offsets of her guard hands as drawn last frame
			Vec3 offset[2];                // Offsets of her guard hands this frame, facing space
			Vec3 velocity[2];              // Velocity of those offsets, metres per second, kept across a guard change
			Vec3 prevDrawnFacing[2];       // Drawn offsets last frame, facing space, to carry velocity on when a strike lets go
			Vec3 posedDesired[2];          // Guard-hand offset this frame, facing space, twitch included, before the output spring
			Vec3 shown[2];                 // Posed hand offsets from the shoulder, facing space, after the output spring
			Vec3 shownVelocity[2];         // Velocity of the posed offsets
			bool hasShown[2] = { false, false };
			float lastStep = 1.0f / 60.0f; // Seconds of the last guard-motion step
			bool hasPrevDrawnFacing = false;

			// Individual arms: each arm follows a change of guard, or a drop or raise of the arms, in its own time, with its own spring
			// frequency and on its own arc, and each fighter has her own timing, so the arms and the two fighters do not move in lockstep
			bool hasPersonality = false;   // The fighter's own timing below has been rolled
			uint32 personalityRng = 1;     // Her own random sequence for arm timing, apart from attackRng
			float relaxDelay = 0.0f;       // Seconds she waits after the distance says to drop or raise her arms before she does
			float relaxOutShift = 0.0f;    // Metres added to the distance beyond which she drops her arms
			float relaxInShift = 0.0f;     // Metres added to the distance inside which she raises them again
			float relaxPendingFor = -1.0f; // Seconds the distance has asked for the other relaxed state, or -1 while it agrees with isRelaxed
			bool relaxWanted = false;      // The relaxed state the distance asks for
			int32 armChase[2] = { -1, -1 }; // The guard each arm, left then right, is moving to, -1 for the relaxed arms
			float armDelay[2] = { 0.0f, 0.0f };   // Seconds until each arm sets off for toGuard
			bool armWaiting[2] = { false, false }; // The arm has not yet set off for toGuard
			float armArcTime[2] = { 0.0f, 0.0f }; // Seconds since each arm set off
			float armArcSize[2] = { 0.0f, 0.0f }; // Share of the full arc swing for each arm's current move, from how far its target moved
			float armHzScale[2] = { 1.0f, 1.0f }; // Each arm's spring frequency as a share of UnarmedGuardSpringHz
			Vec3 armTarget[2];             // Target offset each arm is moving to, facing space, before the arc and the twitch
		};
		UnarmedGuardMotion unarmedMotion;

		// Unarmed one-two: a fast weak lead jab, then a rear-hand cross launched part way through the jab's retraction
		enum class EOneTwoStep : int32 { None = 0, Jab = 1, Cross = 2 };
		enum class EOneTwoConfirm : int32 { None = 0, Pending = 1, Blocked = 2, Slipped = 3, GuardShift = 4, Clean = 5, Missed = 6 };
		EOneTwoStep oneTwoStep = EOneTwoStep::None;
		EOneTwoConfirm oneTwoConfirm = EOneTwoConfirm::None;
		float oneTwoCrossSeconds = 0.0f;     // Seconds since the cross launched
		float oneTwoForceScale = 1.0f;       // Force of the blow under way, as a share of a plain punch
		int32 oneTwoHitsAtStart = 0;         // Her hit count when the jab started, to see whether the jab landed
		int32 oneTwoOpponentGuard = -1;      // The opponent's guard when the jab started, to see a guard shift
		int32 oneTwoBlockArm = -1;           // The opponent's blocking arm, 0 left, 1 right, or -1
		Vec3 oneTwoJabAim{ 0, 0, 0 };        // Intended jab target, facing space
		Vec3 oneTwoCrossAim{ 0, 0, 0 };      // Intended cross target, facing space
		char oneTwoOpening[20] = { 0 };      // Straight, PastBlock, PastSlip or PastGuardShift
		bool oneTwoCrossAimSet = false;

		BodyCapsule capsules[MAX_BODY_CAPSULES];
		int32 capsuleCount = 0;
		WeaponContact contacts[MAX_CONTACTS];
		WeaponSolveResult solve;
		float gripGap = 0;
		int32 gripsHeld = 0;
		bool showVolumes = false;
		bool showShirt = false;
		// The doll dresser of rococo.apparel.rendering makes, poses and layers the garments of the player fighter, lifts her onto her soles and hides the covered body triangles.
		// The stage keeps only the debug draws of the garments, and the clothing settings the outfit is made from. The opponent (host) wears no clothes and is given no doll dresser
		// The doll dresser component of the body entity of the player fighter now standing on the stage, which owns the dresser, and the dresser itself, or nullptr while there is no doll.
		// The Ref is kept while the doll stands, so that the component, and its dresser, is freed when the stage releases it after the body entity is deprecated
		Components::Ref<Components::IDollDresserComponent> dresserComponent;
		Apparel::IDollDresser* dresser = nullptr;
		bool dresserBodyGiven = false; // The doll dresser component has been added to the body of the doll now standing on the stage, and given the doll
		AutoFree<ISkinnedShirtDebug> shirt;
		ShirtSettings shirtSettings;
		bool showTrousers = false;
		AutoFree<ISkinnedTrousersDebug> trousers;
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
		int32 trouserSkinLinkDebug = 0; // ESkinLinkDebug of the trousers' skin link debug draw

		// The AI mode: the boxer's footwork and the fighter that picks her moves
		bool isAIMode = false;
		AutoFree<IBoxerFootwork> footwork;
		AutoFree<IFighterAI> fighter;
		FootworkPose footPose;
		EFighterMove lastMove = EFighterMove::Hold;

		// The attack dummy in front of her, her eyes on it and the AI's attacks on it
		ROID dummyId;
		AutoFree<IAttackDummy> dummy;
		AutoFree<Combat::IGazeScheduler> gaze;
		AutoFree<Combat::ICombatApproach> approach;
		AutoFree<Combat::ICombatExchange> exchange;
		Random::RandomMT attackRng;

		// Parries and hits (Combat::ICombatDefence): her parries from an active guard, what the resolution of the strikes saw coming at her, the forced guard of her parried strikes, and her score
		AutoFree<Combat::ICombatDefence> defence;
		Combat::DefenceSense defenceSense;       // Set each frame by the resolution of the strikes, after both fighters are posed, and read by her defence the next
		Combat::DefenceCommand defenceCommand;   // What her defence asked this frame
		Combat::CombatScore score;
		bool isGuardActive = false;      // She holds a guard and has settled into it: not swinging, not on her way into a guard, not parrying, her weapon at the guard
		bool isStrikeResolved = false;   // The swing under way was parried or has hit, so it scores no more
		bool hasPrevStrikeRod = false;   // The striking segment of the previous frame is stored, so this frame can sweep from it
		Vec3 prevStrikeA{ 0, 0, 0 };
		Vec3 prevStrikeB{ 0, 0, 0 };
		float prevStrikeR = 0.0f;
		bool hasPrevWeaponRod = false;
		Vec3 prevRodA{ 0, 0, 0 };
		Vec3 prevRodB{ 0, 0, 0 };
		float prevRodR = 0.0f;
		Vec3 prevCapsuleA[MAX_BODY_CAPSULES] = {};
		Vec3 prevCapsuleB[MAX_BODY_CAPSULES] = {};
		int32 prevCapsuleCount = 0;
		Vec3 prevDummySpot[16] = {}; // MAX_DUMMY_SPOTS
		int32 prevDummySpotCount = 0;
		int32 sweepTest = 0;             // 0 none, 1 dummy spot, 2 body, 3 blade, 4 fist or kick
		float sweepFraction = 1.0f;      // Contact time, 0 at the previous frame and 1 at this one
		int32 sweepMissedInstant = 0;    // 1 if the sweep hit and the current-frame test would not
		bool clashEffectEmitted = false; // The swing under way has already made its sparks
		bool fleshEffectEmitted = false; // The swing under way has already made its blood, so a sport contact that scores nothing does not make it every frame
		bool isRiposte = false;          // The attack under way is a riposte
		bool hasParryLine = false;
		Vec3 parryLineA{ 0, 0, 0 };      // The striking weapon she parries, butt to point, her facing space, as last seen
		Vec3 parryLineB{ 0, 0, 0 };
		WeaponPose guardedPose;          // Her weapon in the guard, before the parry is blended in
		bool isParryPoseApplied = false; // weaponPose is guardedPose blended towards the parry
		float recoilLunge = 0;           // The lunge and slide of a parried swing, eased out over her forced guard transition
		float recoilSlide = 0;
		char lastEvent[96] = { 0 };      // The last parry or hit, kept by the stage the app made
		float dummyDistance = -1;   // Set by the panel, kept when the scene is built again. Below 0 is the weapons file's
		bool dummyMovedForOneHanded = false; // The default dummy distance follows the one handed guard margin, until another weapon restores it
		bool isDummyMoving = false;
		bool hasDummyMotionSet = false;
		Combat::TargetSpotIndex gazeSpot;
		Combat::TargetSpotIndex attackSpot;

		// The attacks of the weapon, one for each of its swings, and where the AI's attack is
		Combat::AttackProfile attackProfiles[MAX_SWINGS];
		float strikeKeyTimes[MAX_SWINGS] = { 0 };   // Seconds into the swing proper of its strike
		Vec3 strikePoints[MAX_SWINGS];              // Its striking point at the strike, facing space, standing
		int32 profileCount = 0;
		int32 attackProfile = -1;
		bool isAttacking = false;        // From the choice of the attack to the end of its recovery
		bool isAttackLaunched = false;   // The swing and its legwork are under way
		float attackClock = 0;
		float swingExtension = 0;        // 0 to 1, as the lunge of a swing: in to the strike and out over the recovery
		Combat::EAttackEntry attackEntry = Combat::EAttackEntry::StandStill;
		Combat::EApproachPhase approachPhase = Combat::EApproachPhase::Idle;
		Combat::ExchangeCommand exchangeCommand; // What the exchange asked this frame
		bool isWithdrawing = false;
		bool restoringGuardSpacing = false; // Between one handed sequences: stepping back out to the wider guard before another attack
		bool isCrosspieceJab = false; // Combat mode close-quarters crosspiece strike using unarmed StraightJab motion with the sword still in hand
		float tooCloseSeconds = 0.0f; // Continuous simulation time spent inside PairMinRestDistance()
		float aggression = -1;      // Set by the panel, kept when the scene is built again. Below 0 is the weapons file's
		float targetDistance = 0;
		Vec3 aimShift{ 0, 0, 0 };
		float aimCarryApplied = 0.0f;    // Metres the armed aim raised (+) or lowered (-) the weapon this frame to make up the footwork's dip, as applied
		float aimWeightApplied = 0.0f;   // 0 to 1: how far the aim correction has come in this frame
		float aimStrikeZ = 0.0f;         // Height of the chosen attack's striking point as carried by the footwork, facing space, metres
		float aimLimit = 0.0f;           // The most the chosen attack may be raised or lowered to meet its spot, from her reach, metres

		// Unarmed attack choice and punch tracking
		int32 unarmedRoomProfile = -1;          // The attack she is stepping back to make room for, or -1
		Combat::TargetSpotIndex unarmedRoomSpot; // Its spot
		int32 unarmedRoomDir = 0;               // -1 stepping back, +1 stepping in
		float unarmedRoomSeconds = 0.0f;
		Vec3 punchSpotSample{ 0, 0, 0 };        // The attack or gaze spot last frame, facing space
		Combat::TargetSpotIndex punchSpotSampleIndex;
		bool hasPunchSpotSample = false;
		Vec3 punchSpotVelocity{ 0, 0, 0 };      // Its velocity in her facing space, smoothed
		bool punchAimActive = false;
		bool punchAimCommitted = false;         // Set just before contact: the aim no longer corrects
		bool punchAimUsable = false;            // This frame's punch has an aim
		Vec3 punchAimPoint{ 0, 0, 0 };          // Facing space
		bool kickAimActive = false;
		bool kickAimCommitted = false;          // Set just before contact: the kick's aim no longer corrects
		bool kickAimUsable = false;             // This frame's kick has an aim

		// Dummy mode only: each dummy spot is red until a scored hit turns it green. When all are green they flash and reset to red
		static constexpr int32 MAX_DUMMY_SPOTS = 16;
		bool dummySpotHit[MAX_DUMMY_SPOTS] = { false };
		float dummyFlashSeconds = -1.0f;        // Time into the flash once every spot is green, or below 0 when not flashing
		bool dummySpotMeshDirty = false;
		int32 dummySpotMisses[MAX_DUMMY_SPOTS] = { 0 };
		int32 dummySkipSpot = -1;               // A red spot missed twice running, passed over for the next choice
		int32 dummyChosenSpot = -1;             // The red spot the current dummy-mode attack goes for
		bool dummyAttackHit = false;            // Whether the current dummy-mode attack scored
		Vec3 kickAimPoint{ 0, 0, 0 };           // Facing space

		// What she fights (ESparringMode), and the Opponent mode's second fighter: a stage of this class in the opponent's role, that has no scene of its own. Its doll and weapon are drawn in the scene of
		// the stage that made it, its host. Each fighter thinks in her own facing space, standing at its origin and facing +x; placement maps that to the world, and her target is seen in it through targetView
		WeaponStage* host = nullptr;          // The stage whose opponent this is, or null for the stage the app made
		ESparringMode dummyMode = ESparringMode::Dummy;
		bool hasDummyModeSet = false;         // Set by the panel, kept when the scene is built again. Else the weapons file's
		Matrix4x4 placement = Matrix4x4::Identity();
		AutoFree<Combat::IDollTargetBody> dollTarget;   // Her own spots on her posed bones, for the other fighter
		AutoFree<Combat::ITargetBodyView> targetView;   // What she attacks and looks at, in her facing space
		cstr weaponMesh = WEAPON_MESH;
		cstr volumesMesh = VOLUMES_MESH;
		AutoFree<WeaponStage> opponent;
		int32 opponentWeaponIndex = -1;       // The opponent's weapon of the weapons file, chosen apart from hers by the panel and kept when the scene is made again. Below 0 is hers

		// The Opponent mode gives each fighter a copy of the doll model, made unmorphed, with meshes of its own, so the two can hold different morphs and the shared model keeps the morph of the sliders.
		// Each copy starts unmorphed when the Opponent mode is entered, and takes the morph settings of the sliders when its Assign morph button is pressed. Kept on the host stage
		IdDollModel boundModelId = IdDollModel();             // The doll model this fighter's bodies are bound to and drawn from: the shared model, or its own copy in the Opponent mode
		DollMorphSettings assignedMorph[2];   // [0] hers, [1] the opponent's: the morph settings assigned to each fighter
		char fighterMorphNames[2][64] = { { 0 }, { 0 } }; // The saved morph chosen for each fighter from its morph combo, or empty
		bool hasAssignedMorph[2] = { false, false };

		// The outfit chosen for the opponent by its tights and leotard buttons, kept on the host stage so it survives the opponent being made again
		TightsSettings opponentTights;
		BodywearSettings opponentBodywear;
		bool opponentShowTights = false;
		bool opponentShowBodywear = false;
		// The rest of the opposition's costume, kept on the host so it survives the opponent being made again. It starts undressed, as the opposition always was
		ShirtSettings opponentShirt;
		TrousersSettings opponentTrousers;
		ShoeSettings opponentSoles;
		ArmourSettings opponentArmour;
		bool opponentShowShirt = false;
		bool opponentShowTrousers = false;
		bool opponentShowSoles = false;
		bool morphCloneReady[2] = { false, false }; // The copy of each fighter has been made, and its skin folded as the shared model's was

		// Kill and revive: the ragdoll of her doll (Ragdoll::IDollRagdoll, from the bones of the doll file), and her weapon dropped from her hands, a rod of two particles (Maths::Physics)
		AutoFree<Ragdoll::IDollRagdoll> ragdoll;
		AutoFree<IK::IDollWalker> walker;     // Procedural locomotion for stepping/walking out of a Combat-mode hit ragdoll
		HString ragdollError;                 // Why she has no ragdoll, shown when Kill is pressed
		// Her dead face: the (FaceNode ...) bones of the doll file's Face appendage, slackened by Face::MakeAnguished while she is dead, eased in over DEAD_FACE_EASE_SECONDS
		std::vector<Rococo::Face::FacePoseNode> deadFaceNodes;
		int32 deadFaceAppendage = -1;          // The appendage that is her Face, -1 for none
		uint32 deadFaceSeed = 0;              // Rolled on each death, so each death has its own face
		float deadSeconds = 0;                // Since she died
		static constexpr float DEAD_FACE_EASE_SECONDS = 0.4f;
		bool isDead = false;
		// Physical combat rules (shared from Root()): Sport stops vulnerable hits dead with no penetration and a 200 ms counterattack window;
		// Combat allows penetration, imparts swing-power impulse + equal-and-opposite weapon recoil, and enters hit ragdoll for hitRagdollDuration (0..2000 ms)
		ECombatRulesMode combatRules = ECombatRulesMode::Sport;
		float hitRagdollDuration = 0.100f;
		static constexpr float DEFAULT_DEFENCE_REACTION_SECONDS = 0.033f; // 33 ms human reflex time from an active guard
		static constexpr float STRAFE_FORCE_FACING_ERROR_RAD = 0.209440f; // 12 degrees: above this, always strafe to face opponent, before any attack
		static constexpr float ATTACK_FACING_TOLERANCE_RAD = 0.209440f;   // 12 degrees: an attack starts only when her facing, the way her strikes travel, is this near the other fighter
		static constexpr float STRAFE_MAX_TURN_RATE_RAD = 2.8f;           // Bounded yaw turn rate while strafing (~160 deg/s)
		static constexpr float STRAFE_NORMAL_SPEED = 1.15f;               // Metres/s circling strafe speed
		static constexpr float EVADE_BACK_SPEED = 2.15f;                  // Metres/s quick step back evade
		static constexpr float EVADE_SIDE_SPEED = 2.00f;                  // Metres/s quick sidestep evade
		static constexpr float MAX_PARRY_HAND_SPEED = 5.5f;               // Metres/s max hand speed for parry feasibility
		static constexpr float MAX_PARRY_HAND_ACCEL = 38.0f;              // Metres/s^2 max hand acceleration for parry feasibility
		static constexpr float PARRY_RESTITUTION = 0.35f;                 // Weapon-vs-weapon collision restitution
		static constexpr float PARRY_SWEEP_THROUGH = 0.16f;               // Metres past intercept along deflectDir to drive IK impulse
		static constexpr float PARRY_BIND_SECONDS = 0.14f;                // Brief follow-through after a successful deflection
		static constexpr float PARRY_RETURN_SECONDS = 0.24f;              // Smooth return to guard after parry
		static constexpr float PARRY_FAILED_DISPLAY_SECONDS = 0.45f;      // Intention text hold for "Parry failed"
		float defenceReactionSeconds = DEFAULT_DEFENCE_REACTION_SECONDS;

		struct StrafeState
		{
			bool isActive = false;
			bool isEvade = false;
			bool isEvadeBack = false;
			bool isFacingCorrection = false;
			int32 dirSign = 1;                  // +1 = left, -1 = right
			float elapsed = 0.0f;
			float duration = 0.0f;
			float speed = 0.0f;
			float cooldown = 0.0f;
			Vec3 facingWorld{ 1, 0, 0 };        // Bounded-yaw target facing in world space
			Vec3 evadeDirWorld{ -1, 0, 0 };     // Fixed evade travel direction in world space
			bool isFirstStep = false;           // The next step takes over from the pose and the weapon as they were last drawn
			bool isWeaponTakeover = false;      // The weapon is easing from where it was drawn into the strafe's weapon path
			bool isSportBack = false;           // The victor walking back to the safe distance while the other fighter is down
			Matrix4x4 weaponDrawn = Matrix4x4::Identity();      // Weapon in placement space when the strafe took it over
			Matrix4x4 weaponStartModel = Matrix4x4::Identity(); // Body in placement space on the first strafe frame, which the drawn weapon rides with
			float weaponTakeoverStart = 0.0f;   // Seconds of the strafe elapsed on its first frame
			float weaponTakeoverSeconds = 0.2f; // Seconds over which the drawn weapon eases into the strafe path
		};
		StrafeState strafeState;

		// Pose diagnostics for the combat log. Written only by the counters below and read when the frame is recorded; they never change the pose
		int32 poseLogPath = (int32)ECombatPosePath::None;
		int32 poseLogSolveCount = 0;
		int32 poseLogIKClearCount = 0;
		int32 poseLogBlendApplyCount = 0;
		int32 poseLogBlendSkipCount = 0;
		bool poseLogStrikeRepose = false;
		bool poseLogStrafeFinished = false;
		Matrix4x4 poseLogBodyAfterStep = Matrix4x4::Identity();
		// Unarmed arm diagnostics for the combat log. Written while she is posed and read when the frame is recorded; they never change the pose
		Vec3 poseLogHandTarget[2] = { Vec3{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f } }; // Last limb target of each arm this frame, model space
		bool poseLogHandTargetValid[2] = { false, false };
		Vec3 poseLogElbowPole[2] = { Vec3{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f } }; // Unit bend direction of each arm, across the shoulder-to-hand line, model space
		Vec3 unarmedPoleDirection[2] = { Vec3{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f } }; // Last unarmed elbow bend direction of each arm, facing space
		int32 unarmedPoleMode[2] = { 0, 0 };       // Specialised poles of each unarmed arm last frame: 1 punch, 2 uppercut, 4 defensive, 8 kick. 0 is guard
		float unarmedPoleBlendLeft[2] = { 0.0f, 0.0f }; // Seconds left in each arm's handover between elbow poles
		bool hasUnarmedPole[2] = { false, false }; // Each unarmed arm has a previous elbow direction to blend from
		// Upper arm out of the bust. The flare is the angle, radians, that each elbow is swung outward about the shoulder-to-hand line, eased over frames
		float bustFlare[2] = { 0.0f, 0.0f };
		float bustPoseDt = 0.0f;                  // Seconds of the pose being drawn. 0 for a snapped or preview pose, which does not advance the flare
		bool bustFlareApplied[2] = { false, false }; // Each arm's elbow was already flared in this pose. A weapon adjustment re-poses the arms without clearing IK, and must not flare twice
		std::vector<Matrix4x4> bustSolveWorld;    // Scratch bone transforms for the flare solve, kept to avoid allocating each frame
		float poseLogBustPenUpper[2] = { 0.0f, 0.0f };      // Metres the upper arm flesh of each arm was inside either breast before the bust correction
		float poseLogBustPenFore[2] = { 0.0f, 0.0f };       // Metres the forearm or hand bone of each arm was inside either breast before the bust correction
		float poseLogBustFlare[2] = { 0.0f, 0.0f };         // Radians of outward elbow flare applied to each arm this frame
		float poseLogBustPenUpperAfter[2] = { 0.0f, 0.0f }; // Metres the upper arm flesh of each arm was still inside either breast after the correction
		bool poseLogGripClamp = false;   // A grip reach clamp or the grip enforcement moved the weapon or a gripping hand this frame
		float poseLogSpreadPull = 0.0f;  // Metres the velocity spread held the drawn weapon back from its target this frame
		// Hard hand-target stages for the combat log, model space, left then right. They never change the pose
		Vec3 poseLogRawGuard[2] = {};       // Guard-motion target before the relaxed twitch and before any later adjustment
		Vec3 poseLogAfterTwitch[2] = {};    // After the relaxed twitch
		Vec3 poseLogAfterBlock[2] = {};     // After the unarmed block
		Vec3 poseLogAfterRecoil[2] = {};    // After the neutralised push
		Vec3 poseLogAfterTrunk[2] = {};     // After the trunk push
		Vec3 poseLogSpringIn[2] = {};       // The target fed to the smoothing spring
		bool poseLogStagesValid[2] = { false, false };

		enum class ETauntType : int32
		{
			None = 0,
			Flourish,
			Point,
			Beckon,
			OpenChest,
			LowTip,
			ShoulderRoll,
			GloveTap,    // Unarmed: her gloves tapped together in front of her chest
			BoxingBeckon, // Unarmed: the lead glove, palm up, curls "come on" twice while the rear glove stays at the chin. Was ArmsSpread, both arms spread wide
			Count
		};

		struct TauntState
		{
			bool isActive = false;
			bool isAborting = false;
			ETauntType type = ETauntType::None;
			float elapsed = 0.0f;
			float duration = 1.6f;
			float weight = 0.0f;
			float cooldown = 2.0f;
		};
		TauntState tauntState;
		ETauntType lastTauntType = ETauntType::None; // The last taunt she played, so the next one is another
		float timeSinceTaunt = 1.0e6f;   // Seconds since her last taunt of any kind started, large while she has not taunted

		// Taunt names, for a taunt chosen by name. The old "ArmsSpread" is now the boxing beckon
		static ETauntType ParseTauntName(cstr name)
		{
			static const struct { cstr name; ETauntType type; } table[] = {
				{ "None", ETauntType::None }, { "Flourish", ETauntType::Flourish }, { "Point", ETauntType::Point },
				{ "Beckon", ETauntType::Beckon }, { "OpenChest", ETauntType::OpenChest }, { "LowTip", ETauntType::LowTip },
				{ "ShoulderRoll", ETauntType::ShoulderRoll }, { "GloveTap", ETauntType::GloveTap },
				{ "BoxingBeckon", ETauntType::BoxingBeckon }, { "ArmsSpread", ETauntType::BoxingBeckon },
			};
			if (!name) return ETauntType::Count;
			for (const auto& e : table)
			{
				if (Eq(e.name, name)) return e.type;
			}
			return ETauntType::Count; // Unknown
		}

		static cstr TauntKindName(ETauntType type)
		{
			switch (type)
			{
			case ETauntType::None:         return "None";
			case ETauntType::Flourish:     return "Flourish";
			case ETauntType::Point:        return "Point";
			case ETauntType::Beckon:       return "Beckon";
			case ETauntType::OpenChest:    return "OpenChest";
			case ETauntType::LowTip:       return "LowTip";
			case ETauntType::ShoulderRoll: return "ShoulderRoll";
			case ETauntType::GloveTap:     return "GloveTap";
			case ETauntType::BoxingBeckon: return "BoxingBeckon";
			default:                       return "Unknown";
			}
		}

		// Sportsmanship: the other fighter has been down in a ragdoll longer than RagdollSportSeconds. The victor walks back at a normal pace to a
		// safe distance out of both fighters' reach, holds there without attacking, and makes a friendly gesture once if the other is still down.
		// It ends when the other moves forward towards her or takes a guard stance after recovering
		enum class ESportPhase : int32 { None, BackingOff, Holding };
		struct SportState
		{
			ESportPhase phase = ESportPhase::None;
			float downSeconds = 0.0f;        // How long the other has been down in this ragdoll, through the fall, the recovery walk and the rise
			bool wasDown = false;            // The other was down last frame
			Vec3 otherBaseAtDown{ 0, 0, 0 }; // Where the other stood when she went down, world, on the floor
			bool gestured = false;           // The gesture has been made once in this episode
			bool gestureActive = false;
			float gestureElapsed = 0.0f;
			float gestureWeight = 0.0f;      // 0 to 1, the gesture blended in and out
		};
		SportState sportState;

		enum class EReactiveDefenceOption : int32
		{
			None = 0,
			ParryOutside,
			ParryInside,
			ParryHigh,
			ParryLow,
			EvadeBack,
			EvadeSide,
			Block,   // Unarmed: a guard arm moves to meet the strike
			Slip,    // Unarmed: the head and torso move off the line of a straight punch
			Weave,   // Unarmed: the knees bend and the torso dips and turns under a kick or a rising punch
			Count
		};

		enum class EReactiveDefencePhase : int32
		{
			Idle = 0,
			Reacting,
			Parrying,
			Binding,
			Returning,
			Failed,
			Count
		};

		struct ReactiveDefenceState
		{
			EReactiveDefencePhase phase = EReactiveDefencePhase::Idle;
			EReactiveDefenceOption option = EReactiveDefenceOption::None;
			float elapsed = 0.0f;
			float reactionDelay = DEFAULT_DEFENCE_REACTION_SECONDS;
			float tContact = 0.20f;
			float tIntercept = 0.14f;
			float requiredImpulse = 0.0f;
			float estimatedAvailImpulse = 0.0f;
			float parryWeight = 0.0f;
			float returnStartWeight = 0.0f;
			float failDisplayRemaining = 0.0f;
			bool contactImpulseApplied = false;
			Vec3 interceptFacing{ 0, 0, 0 };
			Vec3 deflectDirFacing{ 0, 1, 0 };
			Vec3 deflectDirWorld{ 0, 1, 0 };
			Vec3 incomingAxisFacing{ 0, 0, 1 };
			WeaponPose targetPose;
			bool hasTargetPose = false;
			bool strikeSeenThisFrame = false;
			Vec3 inAFacing{ 0, 0, 0 };
			Vec3 inBFacing{ 0, 0, 0 };
			Vec3 inVelAFacing{ 0, 0, 0 };
			Vec3 inVelBFacing{ 0, 0, 0 };
			float inRadius = 0.02f;
			float inMass = 2.0f;
			float inBodyGap = 1.0e9f;
			float inRemainingStrikeSec = 0.25f;
			float redirectSeconds = 0.0f;
			bool hasReplanned = false;
			bool inHasBrokenOff = false;     // The incoming swing is a feint that has broken off its first line
			WeaponPose appliedPose;          // Her weapon as the parry left it last frame
			WeaponPose replanFromPose;       // Where her weapon was when she changed parry, eased out of so it does not jump
			float replanBlendSeconds = 0.0f;
			bool isReplanBlending = false;
			float slipSide = 1.0f;           // Unarmed slip or weave: +1 to her left, -1 to her right
			Vec3 blockPointFacing{ 0, 0, 0 }; // Unarmed block: where the blocking hand meets the strike, in her facing space
			int32 blockArm = 1;              // Unarmed block: the arm that blocks, 0 left, 1 right
			bool kickCounterPending = false; // Unarmed: she slipped or wove a kick and may punch back as the kicker recovers
			float kickCounterSeconds = 0.0f; // Seconds left to start that counter
		};
		ReactiveDefenceState reactiveDefence;
		float unarmedBlockRecoil = 0.0f;     // Unarmed: a small push of the blocking arm after a strike landed on her arms, 1 down to 0

		static cstr TauntLabel(ETauntType type)
		{
			switch (type)
			{
			case ETauntType::Flourish:     return "Taunt (flourish)";
			case ETauntType::Point:        return "Taunt (point)";
			case ETauntType::Beckon:       return "Taunt (beckon)";
			case ETauntType::OpenChest:    return "Unguarded (open chest)";
			case ETauntType::LowTip:       return "Unguarded (low tip)";
			case ETauntType::ShoulderRoll: return "Taunt (shoulder roll)";
			case ETauntType::GloveTap:     return "Taunt (glove tap)";
			case ETauntType::BoxingBeckon: return "Taunt (come on)";
			default:                       return "Taunt";
			}
		}

		static cstr ReactiveDefenceLabel(EReactiveDefenceOption opt)
		{
			switch (opt)
			{
			case EReactiveDefenceOption::ParryOutside: return "Parry (outside)";
			case EReactiveDefenceOption::ParryInside:  return "Parry (inside)";
			case EReactiveDefenceOption::ParryHigh:    return "Parry (high)";
			case EReactiveDefenceOption::ParryLow:     return "Parry (low)";
			case EReactiveDefenceOption::EvadeBack:    return "Evade (back)";
			case EReactiveDefenceOption::EvadeSide:    return "Evade (side)";
			case EReactiveDefenceOption::Block:        return "Block";
			case EReactiveDefenceOption::Slip:         return "Slip";
			case EReactiveDefenceOption::Weave:        return "Weave";
			default:                                   return "Parry";
			}
		}
		static constexpr float COUNTER_ATTACK_WINDOW_SECONDS = 0.200f;
		static constexpr float RAGDOLL_GETUP_GATHER_SECONDS = 0.25f;   // Stage 1: gather both legs together on the floor, knees bending in
		static constexpr float RAGDOLL_GETUP_ARM_LIFT_SECONDS = 0.45f; // Stage 2: plant support hand(s) and lift pelvis/torso by the arms
		static constexpr float RAGDOLL_GETUP_STAND_SECONDS = 0.40f;    // Stage 3: move pelvis over feet and extend legs to stand
		static constexpr float RAGDOLL_HANDOFF_BLEND_SECONDS = 0.20f;  // Short blend from finished get-up (or upright hit) into walk or guard
		static constexpr float RAGDOLL_GUARD_HANDOFF_SECONDS = 0.35f;  // Blend from the last recovery pose into the guard, so the walk does not snap into guard
		bool isHitRagdoll = false;
		float hitRagdollRemaining = 0.0f;
		float hitRagdollElapsed = 0.0f;
		int32 hitRagdollMainHand = -1;
		int32 hitRagdollHandBone = -1;
		Matrix4x4 hitRagdollWeaponLocal = Matrix4x4::Identity();
		Vec3 hitRagdollStartPelvis{ 0, 0, 0 };
		Vec3 hitRagdollImpulseDir{ 0, 0, 0 };
		float hitRagdollImpulseMag = 0.0f;
		bool isRagdollWalking = false;
		float ragdollWalkElapsed = 0.0f;
		float ragdollWalkDuration = 0.0f;
		float ragdollWalkSpeed = 0.0f;
		Vec3 ragdollThrowDirFacing{ -1, 0, 0 };
		Vec3 ragdollThrowDirWorld{ -1, 0, 0 };
		std::vector<Matrix4x4> ragdollRecoverFrom; // Each bone's world transform in her model space, captured for smooth handoff into walk or guard
		float ragdollRecoverWeight = 0.0f;
		float ragdollRecoverDuration = RAGDOLL_HANDOFF_BLEND_SECONDS;
		Matrix4x4 ragdollCaptureModelToWorld = Matrix4x4::Identity(); // Her body matrix when ragdollRecoverFrom was captured
		Matrix4x4 ragdollRecoverStartBodyToWorld = Matrix4x4::Identity(); // Her body matrix on the first recovery frame, which the captured pose rides with
		bool hasRagdollRecoverStart = false;
		Matrix4x4 ragdollCaptureWeaponWorld = Matrix4x4::Identity(); // Weapon in the world as drawn when ragdollRecoverFrom was captured
		bool hasRagdollCaptureWeapon = false;
		bool ragdollCaptureWasOnGrip[2] = { false, false }; // Which hands held the weapon when ragdollRecoverFrom was captured
		bool isRagdollRising = false; // Staged IK get-up (gather legs -> arm lift -> extend legs to stand), or fallback rise into guard
		float ragdollRiseElapsed = 0.0f;
		bool isRagdollGuardHandoff = false; // Blending the last recovery pose into the guard after the recovery walk, or after a get-up with no walker
		bool ragdollGuardHandoffFresh = false; // The frame the guard handoff began: hold the captured pose, and do not advance the blend yet

		struct RagdollGetUpState
		{
			bool isActive = false;
			float elapsed = 0.0f;
			Matrix4x4 bodyToWorld = Matrix4x4::Identity();
			Matrix4x4 standModelToWorld = Matrix4x4::Identity();
			Vec3 standBaseWorld{ 0, 0, 0 };
			Vec3 standForwardWorld{ 1, 0, 0 };
			Vec3 standLeftWorld{ 0, 1, 0 };
			Vec3 pelvisStartWorld{ 0, 0, 0 };
			Quat pelvisStartRot{ { 0, 0, 0 }, 1.0f };
			Vec3 pelvisStage1EndWorld{ 0, 0, 0 };
			Vec3 pelvisCrouchWorld{ 0, 0, 0 };
			Quat pelvisCrouchRot{ { 0, 0, 0 }, 1.0f };
			Vec3 pelvisStandWorld{ 0, 0, 0 };
			Quat pelvisStandRot{ { 0, 0, 0 }, 1.0f };
			Vec3 pelvisBindLocalForward{ 0, 1, 0 };
			Vec3 footStartWorld[2]{ { 0, 0, 0 }, { 0, 0, 0 } };
			Vec3 footGatherWorld[2]{ { 0, 0, 0 }, { 0, 0, 0 } };
			Quat footStandRot[2]{ { { 0, 0, 0 }, 1.0f }, { { 0, 0, 0 }, 1.0f } };
			Vec3 handStartWorld[2]{ { 0, 0, 0 }, { 0, 0, 0 } };
			Vec3 handPlantWorld[2]{ { 0, 0, 0 }, { 0, 0, 0 } };
			bool useSupportArm[2] = { false, false };
			std::vector<Matrix4x4> fromLocal;
			std::vector<Matrix4x4> standLocal;
			Vec3 throwDirWorld{ -1, 0, 0 };
			float launchSpeed = 0.85f;
		};
		RagdollGetUpState ragdollGetUp;
		bool isInCounterAttackWindow = false;
		float counterAttackWindowRemaining = 0.0f;
		Vec3 lastCarry{ 0, 0, 0 };
		Vec3 weaponRecoilOffset{ 0, 0, 0 };
		Vec3 weaponRecoilVelocity{ 0, 0, 0 };
		Vec3 unarmedTipWorld{ 0, 0, 0 };
		Vec3 lastUnarmedTipWorld{ 0, 0, 0 };
		float unarmedTipDt = 0.0f;
		bool hasUnarmedTipWorld = false;
		struct PendingHitRagdoll
		{
			bool active = false;
			Vec3 impulseDir{ 0, 0, 0 };
			float impulseMagnitude = 0.0f;
			EBodyPart hitPart = EBodyPart::Torso;
		};
		PendingHitRagdoll pendingHitRagdoll;
		Matrix4x4 posedBodyToWorld = Matrix4x4::Identity(); // Her body's model matrix as last posed, kept while she is dead: the ragdoll is mapped back through it
		enum class ERootPath : int32 { None, Normal, Strafe, Locomotion, Ragdoll, GetUp, Repose };

		struct RootNormalParts
		{
			Matrix4x4 placement = Matrix4x4::Identity();
			Vec3 footwork{ 0, 0, 0 };
			Vec3 lunge{ 0, 0, 0 };
			Vec3 balance{ 0, 0, 0 };
			Vec3 unarmed{ 0, 0, 0 };
			Vec3 posture{ 0, 0, 0 };
			Vec3 kick{ 0, 0, 0 };
			bool ai = false;

			Vec3 Sum() const
			{
				return footwork + lunge + balance + unarmed + posture + kick;
			}
		};

		// Fixed storage for attributing each fighter's translation to the path that wrote it
		struct RootTrace
		{
			Vec3 source[ROOT_SHIFT_COUNT] = {};
			Vec3 pendingFootwork[ROOT_SHIFT_COUNT] = {};
			RootNormalParts normal;       // Components of the last normal pose written to the body
			RootNormalParts next;         // Components of the normal pose PoseDoll is making
			ERootPath path = ERootPath::None;
			ERootPath posePath = ERootPath::None;
			bool handoff = false;
			bool placementReset = false;
			bool bodyCreated = false;
			bool separation = false;
			int32 writes = 0;
			Vec3 lastWritten{ 0, 0, 0 };

			bool captured = false;
			Matrix4x4 previousBody = Matrix4x4::Identity();
			Vec3 previousPelvisLocal{ 0, 0, 0 };
			bool previousPelvisValid = false;
			Vec3 previousPelvis{ 0, 0, 0 };
			Vec3 previousFoot[2] = {};
			bool previousPlanted[2] = {};
			float stride[2] = {};
		};
		RootTrace rootTrace;

		Vec3& RootSource(ERootShift tag)
		{
			return rootTrace.source[(int32)tag];
		}

		void UpdateFootworkTraced(float dt)
		{
			const Vec3 before = footPose.bodyShift;
			footwork->Update(dt, footPose);
			if (footPose.move != EFighterMove::Hold && footPose.move != EFighterMove::Retreat)
			{
				rootTrace.separation = false;
			}
			Vec3* pending = rootTrace.pendingFootwork;
			const Vec3* d = footPose.logShift;
			using FL = Dolls::Weapons::EFootworkLog;
			pending[(int32)ERootShift::Charge] += d[(int32)FL::Charge];
			pending[(int32)ERootShift::ChargeBraking] += d[(int32)FL::ChargeBraking];
			pending[(int32)ERootShift::TravelClamp] += d[(int32)FL::ChargeClamp];
			pending[(int32)ERootShift::ApproachStep] += d[(int32)FL::ApproachStep];
			pending[(int32)ERootShift::StrikeLunge] += d[(int32)FL::EntryLunge];
			pending[(int32)ERootShift::RecoveryReturn] += d[(int32)FL::EntryRecovery];
			pending[(int32)ERootShift::FootworkAdvance] += d[(int32)FL::Advance];
			pending[(int32)(rootTrace.separation ? ERootShift::Separation : ERootShift::FootworkRetreat)] += d[(int32)FL::Retreat];
			pending[(int32)ERootShift::FootworkWeave] += d[(int32)FL::Weave];
			pending[(int32)ERootShift::FootworkVertical] += d[(int32)FL::Vertical];
			pending[(int32)ERootShift::ResetTeleport] += d[(int32)FL::Reset];
			// The stage cleared its foot pose, or the footwork was made again, since that footwork's previous update
			pending[(int32)ERootShift::ResetTeleport] += footPose.logPreviousBody - before;
			if (footPose.move == EFighterMove::Hold)
			{
				rootTrace.separation = false;
			}
		}

		void ClearFootPoseTraced()
		{
			rootTrace.pendingFootwork[(int32)ERootShift::ResetTeleport] -= footPose.bodyShift;
			footPose = FootworkPose();
			rootTrace.separation = false;
		}

		void ClearPendingFootworkTrace()
		{
			for (int32 i = 0; i < ROOT_SHIFT_COUNT; i++)
			{
				rootTrace.pendingFootwork[i] = Vec3{ 0, 0, 0 };
			}
		}

		void LogNormalRootWrite(cr_vec3 before, cr_m4x4 written)
		{
			RootTrace& r = rootTrace;
			const RootNormalParts& now = r.next;
			if (r.path != ERootPath::Normal || r.handoff || r.bodyCreated)
			{
				const ERootShift tag = r.bodyCreated ? ERootShift::ResetTeleport : ERootShift::Handoff;
				RootSource(tag) += written.GetPosition() - before;
			}
			else
			{
				const RootNormalParts& was = r.normal;
				const Vec3 previousLocal = was.Sum();
				const Vec3 placed = TransformPosition(now.placement, previousLocal) - TransformPosition(was.placement, previousLocal);
				RootSource(ERootShift::ResetTeleport) += placed;

				if (now.ai && was.ai)
				{
					for (int32 i = 0; i < ROOT_SHIFT_COUNT; i++)
					{
						r.source[i] += TransformDirection(now.placement, r.pendingFootwork[i]);
					}
				}
				else if (now.ai != was.ai)
				{
					RootSource(ERootShift::ResetTeleport) += TransformDirection(now.placement, now.footwork - was.footwork);
				}

				const Vec3 lungeDelta = now.lunge - was.lunge;
				const bool returning = phase == ESwingPhase::Recovery || (!isSwinging) || fabsf(now.lunge.x) < fabsf(was.lunge.x);
				RootSource(returning ? ERootShift::RecoveryReturn : ERootShift::StrikeLunge) += TransformDirection(now.placement, lungeDelta);
				RootSource(ERootShift::Balance) += TransformDirection(now.placement, now.balance - was.balance);
				RootSource(phase == ESwingPhase::Recovery ? ERootShift::RecoveryReturn : ERootShift::UnarmedDrive) += TransformDirection(now.placement, now.unarmed - was.unarmed);
				RootSource(ERootShift::Posture) += TransformDirection(now.placement, now.posture - was.posture);
				RootSource(ERootShift::KickBlend) += TransformDirection(now.placement, now.kick - was.kick);
			}
			ClearPendingFootworkTrace();
			r.normal = now;
			r.path = ERootPath::Normal;
			r.posePath = ERootPath::Normal;
			r.handoff = false;
			r.placementReset = false;
			r.bodyCreated = false;
			r.lastWritten = written.GetPosition();
			r.writes++;
		}

		void LogPathRootWrite(cr_vec3 before, cr_m4x4 written, ERootShift tag, ERootPath path)
		{
			RootTrace& r = rootTrace;
			RootSource(r.bodyCreated ? ERootShift::ResetTeleport : tag) += written.GetPosition() - before;
			r.path = path;
			r.posePath = path;
			r.handoff = false;
			r.placementReset = false;
			r.bodyCreated = false;
			r.lastWritten = written.GetPosition();
			r.writes++;
			// Later normal poses from another path are attributed as a handoff; keep pending footwork in step with the foot pose
		}

		void LogWeaponRepose(cr_vec3 before, cr_m4x4 written)
		{
			RootTrace& r = rootTrace;
			const Vec3 delta = written.GetPosition() - before;
			RootSource(ERootShift::WeaponRepose) += delta;
			if (delta.x != 0.0f || delta.y != 0.0f || delta.z != 0.0f)
			{
				r.path = ERootPath::Repose;
			}
			r.lastWritten = written.GetPosition();
			r.writes++;
		}

		void RestartRootCapture()
		{
			RootTrace& r = rootTrace;
			r.captured = false;
			r.writes = 0;
			for (int32 i = 0; i < ROOT_SHIFT_COUNT; i++) r.source[i] = Vec3{ 0, 0, 0 };
		}

		void CaptureRootShift(OUT CombatFighterFrame& ff)
		{
			RootTrace& r = rootTrace;
			if (!ff.isPresent) return;
			CombatRootShift& out = ff.rootShift;
			out.sweepTest = sweepTest;
			out.sweepFraction = sweepFraction;
			out.sweepMissedInstant = sweepMissedInstant;
			out.aimCarryComp = aimCarryApplied;
			out.aimStrikeZ = isAttacking ? aimStrikeZ : 0.0f;
			out.aimLimit = isAttacking ? aimLimit : 0.0f;
			out.aimIntentPos = logIntentPos;
			out.aimIntentBlade = logIntentBlade;
			out.aimSwingPos = logSwingPos;
			out.aimSwingBlade = logSwingBlade;
			out.aimAppliedY = logAimY;
			out.aimAppliedZ = logAimZ;
			out.aimTargetY = logTargetY;
			out.swingMirrored = isSwingMirrored ? 1 : 0;
			out.aimPredCrossTime = isAttacking ? aimPredCrossTime : -1.0f;
			out.aimPredCrossPos = isAttacking ? aimPredCrossPos : Vec3{ 0, 0, 0 };
			out.aimArmDelay = isAttacking ? aimArmDelay : 0.0f;
			out.aimOffsetFrozen = (isAttacking && aimOffsetFrozen) ? 1 : 0;
			out.aimMirrorBlend = isSwinging ? aimMirrorBlend : 0.0f;
			out.aimWeight = aimWeightApplied;
			out.aimTargetZ = 0.0f;
			out.aimTipGap = -1.0f;
			auto* aimTarget = Target();
			Combat::VulnerableSpot aimSpot;
			if (isAttacking && aimTarget && aimTarget->TryGetSpot(attackSpot, OUT aimSpot))
			{
				out.aimTargetZ = aimSpot.worldPosition.z;
				auto* logWeapon = HeldWeapon();
				if (logWeapon && hasWeaponWorld)
				{
					Vec3 logTip = WeaponPointAt(*logWeapon, weaponWorld, logWeapon->length);
					out.aimTipGap = Length(logTip - aimSpot.worldPosition);
				}
			}
			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			const Matrix4x4& body = ff.bodyToWorld;
			const bool previous = r.captured;

			out.valid = previous ? 1 : 0;
			out.root = body.GetPosition();
			out.writes = r.writes;
			if (previous)
			{
				out.total = out.root - r.previousBody.GetPosition();
				for (int32 i = 0; i < ROOT_SHIFT_COUNT; i++)
				{
					out.source[i] = r.source[i];
					out.attributed += r.source[i];
				}
				out.unattributed = out.total - out.attributed;
			}

			const bool pelvisValid = pose && pelvisBone >= 0 && pelvisBone < pose->BoneCount();
			Vec3 pelvisLocal{ 0, 0, 0 };
			if (pelvisValid)
			{
				pelvisLocal = pose->GetBoneWorld(pelvisBone).GetPosition();
				out.pelvis = TransformPosition(body, pelvisLocal);
				if (previous && r.previousPelvisValid)
				{
					out.pelvisTotal = out.pelvis - r.previousPelvis;
					out.pelvisTurn = TransformDirection(body, r.previousPelvisLocal) - TransformDirection(r.previousBody, r.previousPelvisLocal);
					EPelvisShift tag = EPelvisShift::Pose;
					if (r.posePath == ERootPath::Ragdoll) tag = EPelvisShift::Ragdoll;
					else if (r.posePath == ERootPath::GetUp) tag = EPelvisShift::GetUp;
					else if (ragdollRecoverWeight > 1.0e-4f && !ragdollRecoverFrom.empty()) tag = EPelvisShift::RecoveryBlend;
					else if (r.posePath == ERootPath::Strafe) tag = EPelvisShift::Strafe;
					else if (r.posePath == ERootPath::Locomotion) tag = EPelvisShift::Locomotion;
					out.pelvisSource[(int32)tag] = TransformDirection(body, pelvisLocal - r.previousPelvisLocal);
					out.pelvisAttributed = out.attributed + out.pelvisTurn + out.pelvisSource[(int32)tag];
					out.pelvisUnattributed = out.pelvisTotal - out.pelvisAttributed;
				}
			}

			const bool walking = walker && (r.posePath == ERootPath::Strafe || r.posePath == ERootPath::Locomotion);
			const bool down = isDead || isHitRagdoll || (isRagdollRising && r.posePath == ERootPath::GetUp);
			const bool leftLead = stance.lead == EWeaponHand::Left;
			for (int32 i = 0; i < 2; i++)
			{
				bool validFoot = false;
				if (pose && footBones[i] >= 0 && footBones[i] < pose->BoneCount())
				{
					out.foot[i] = TransformPosition(body, pose->GetBoneWorld(footBones[i]).GetPosition());
					validFoot = true;
				}
				bool swinging = false;
				float stepPhase = 0.0f;
				if (walking)
				{
					const auto& foot = walker->Report().feet[i];
					swinging = !foot.isPlanted;
					stepPhase = foot.swingPhase;
					if (foot.swingStride > 0.0f) r.stride[i] = foot.swingStride;
				}
				else if (!down)
				{
					const bool lead = (i == 0) == leftLead;
					const int32 k = lead ? 0 : 1;
					if (IsAIOn() && footPose.logSwinging[k])
					{
						swinging = true;
						stepPhase = footPose.logStepPhase[k];
						r.stride[i] = footPose.logStride[k];
					}
					if (unarmedState.isActive && unarmedState.kickLeg == i)
					{
						const bool keyed = unarmedState.useLowKickKeyframe || unarmedState.useRoundhouseKeyframes || unarmedState.useHighKickKeyframe;
						const float weight = keyed ? max(unarmedState.lowKickWeight, unarmedState.kickWeight) : unarmedState.kickWeight;
						if (weight > 1.0e-4f)
						{
							swinging = true;
							stepPhase = weight;
						}
					}
					if (unarmedState.isActive && unarmedState.punchStepLeg == i && unarmedState.punchStepLift > 0.0f)
					{
						swinging = true;
						r.stride[i] = fabsf(unarmedState.punchStep);
					}
					if (isStaffLungeStep && lead && lungeLeadLift > 0.0f)
					{
						swinging = true;
					}
					if (!lead && rearFollowStepping)
					{
						swinging = true;
						stepPhase = rearFollowPhase;
						r.stride[i] = rearFollowStride;
					}
				}
				const bool planted = validFoot && !down && !swinging;
				out.footPlanted[i] = planted ? 1 : 0;
				out.footSwing[i] = validFoot && !down && swinging ? 1 : 0;
				out.footPhase[i] = stepPhase;
				out.footStride[i] = r.stride[i];
				if (previous && planted && r.previousPlanted[i])
				{
					const float dx = out.foot[i].x - r.previousFoot[i].x;
					const float dy = out.foot[i].y - r.previousFoot[i].y;
					out.footSlide[i] = sqrtf(dx * dx + dy * dy);
				}
				r.previousFoot[i] = out.foot[i];
				r.previousPlanted[i] = planted;
			}
			const float gapX = out.foot[0].x - out.foot[1].x;
			const float gapY = out.foot[0].y - out.foot[1].y;
			out.feetGap = sqrtf(gapX * gapX + gapY * gapY);

			r.previousBody = body;
			r.previousPelvisLocal = pelvisLocal;
			r.previousPelvis = out.pelvis;
			r.previousPelvisValid = pelvisValid;
			r.captured = true;
			r.writes = 0;
			r.lastWritten = body.GetPosition();
			for (int32 i = 0; i < ROOT_SHIFT_COUNT; i++) r.source[i] = Vec3{ 0, 0, 0 };
		}

		Matrix4x4 weaponWorld = Matrix4x4::Identity();      // Her weapon in the world as last posed, and the frame before, for its velocity as it drops
		Matrix4x4 lastWeaponWorld = Matrix4x4::Identity();
		float weaponWorldDt = 0;
		bool hasWeaponWorld = false;
		bool isWeaponDropped = false;
		bool isDroppedAsleep = false;
		bool hasDroppedVelocity = false;
		Maths::Physics::PhysicsParticle droppedEnds[2];     // Its butt and point
		Vec3 droppedVelocities[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
		Maths::Physics::ParticleLink droppedLink;
		Matrix4x4 droppedFrame = Matrix4x4::Identity();     // The weapon's frame in the world as it falls, its origin at the hold, as WeaponPoseMatrix places it
		Vec3 droppedAxis{ 0, 0, 1 };
		float droppedHold = 0;
		float droppedStillSeconds = 0;

		// Her eyes and head: the eye bones of the skeleton that has them, -2 for none, -1 the Body's, else the appendage's, and the eased turn of each eye from its head's forward
		int32 eyeAppendage = -2;
		int32 eyeBones[2] = { -1, -1 };
		int32 eyeCount = 0;
		float eyeYaws[2] = { 0, 0 };     // Radians
		float eyePitches[2] = { 0, 0 };
		bool hasHeadChain = false;
		int32 headBone = -1;
		int32 pelvisBone = -1;
		std::vector<int32> getUpSpineBones;

		// Pose variation (Combat mode): small random turns of each limb segment on top of the combat pose

		bool isPoseVariationOn = false;          // Off until chosen, so combat is unchanged

		float poseVariationRangeDeg = 2.0f;      // 1 to 4 degrees, the largest random turn of a limb segment

		float poseVariationPeriod = 0.25f;       // 0.1 to 0.4 s, how long each random orientation lasts in guard

		Random::RandomMT variationRng;

		std::vector<int32> variationBones;

		std::vector<Quat> variationOffsets;   // The offset shown now, blended between variants

		std::vector<Quat> variationBlendFrom; // The offset shown when the current blend started

		std::vector<Quat> variationTargets;   // The variant the current blend goes to

		float variationBlendElapsed = 0.0f;

		float variationBlendSeconds = 0.25f;  // The period when the current blend started

		bool isVariationBlending = false;

		float variationGuardClock = 0.0f;

		int32 variationHeldKey = -1;

		bool variationWasSwinging = false;

		// Combat debugger: simulation time scale (0..1), per-fighter AI intention interval (30..300 ms in simulation time), and slow-motion speech bubble state
		float timeScale = 1.0f;
		float intentionInterval = 0.10f;
		float opponentIntentionInterval = 0.10f;
		float intentionClock = 0.10f;
		bool canSwitchIntention = true;
		char currentIntention[128] = "";
		char bubbleIntention[128] = "";
		bool hasBubbleIntention = false;
		float bubbleFlash = 0.0f;
		Vec3 headWorldPosition{ 0, 0, 1.75f };
		bool hasHeadWorldPosition = false;
		FighterSenseLog senseLog;

		// Rolling combat recorder (host stage only): single contiguous ring buffer, zero per-frame heap allocation
		AutoFree<ICombatRecorder> combatRecorder;

		// Combat effects (host stage only): one circular buffer of points for sparks, blood and cut lines of both fighters
		AutoFree<ICombatEffects> combatEffects;
		CombatCutTrack cutTracks[COMBAT_LOG_MAX_FIGHTERS]; // The cut each fighter's blade is making, by attacker: 0 main, 1 opponent
		int32 recordBufferMB = 16;
		CombatBonePose recordScratchBones[COMBAT_LOG_MAX_FIGHTERS][COMBAT_LOG_MAX_BONES] = {};

		// The physics of her arms and the weapon: the weapon with her hands and forearms lumped at its grips, a rigid body driven by muscles towards the intention
		Maths::Physics::RigidBodyState armBody;
		Maths::Physics::MassProperties armMass;
		Matrix4x4 simulatedFrame = Matrix4x4::Identity();  // The weapon's frame the physics left it in, after the projections
		Matrix4x4 lastIntention = Matrix4x4::Identity();
		bool hasArmBody = false;
		int32 armWeapon = -1;
		float weaponLag = 0;
		int32 substeps = 0;
		bool isMuscleLimited = false;

		// The balance of her lower body: the counter turn of her hips, radians, and the shift of her pelvis
		float counterTurn = 0;
		float counterTurnRate = 0;
		float lastSpin = 0;
		bool hasLastSpin = false;
		Vec3 balanceShift{ 0, 0, 0 };
		Vec3 feetAnkles[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } }; // Where PoseBody put her ankles, and the turns of her feet, indexed by leg
		Degrees feetYaws[2] = { Degrees{ 0 }, Degrees{ 0 } };
		bool areFeetKnown = false;

		// The camera orbits her
		Degrees viewYaw{ 0 };
		Degrees viewPitch{ 0 };
		float viewZoom = 1.0f;
		Vec3 cameraEye{ 3, 0, 1 };
		Vec3 cameraTarget{ 0, 0, 1 };
		// The camera follows what it frames on critically damped springs (Arena CameraFollowHz), so it never jumps as the fighters lunge, charge, withdraw or are placed apart; it snaps only when the scene is made
		Vec3 cameraFocus{ 0, 0, 1 };
		Vec3 cameraFocusRate{ 0, 0, 0 };
		float cameraSpread = 0;
		float cameraSpreadRate = 0;
		bool isCameraSettled = false;
		// The free camera: where it is, and where it looks, as the yaw of its view anticlockwise from the world's x axis seen from above and the pitch of its view up from level
		bool isFreeCamera = false;
		Vec3 freeEye{ 3, 0, 1 };
		Degrees freeYaw{ 0 };
		Degrees freePitch{ 0 };

	public:
		WeaponStage(Platform& _platform, WeaponStage* _host = nullptr) : platform(_platform), host(_host)
		{
			dollTarget = Combat::CreateDollTargetBody();
			targetView = Combat::CreateTargetBodyView();
			// Both fighters wear clothes: each has a doll dresser component, added to its body entity when it is made
			shirt = CreateSkinnedShirtDebug("animatrix.weapons");
			trousers = CreateSkinnedTrousersDebug("animatrix.weapons");
			if (!host)
			{
				combatEffects = CreateCombatEffects();
				shirt = CreateSkinnedShirtDebug("animatrix.weapons");
				trousers = CreateSkinnedTrousersDebug("animatrix.weapons");
			}
			if (host)
			{
				weaponMesh = OPPONENT_WEAPON_MESH;
				volumesMesh = OPPONENT_VOLUMES_MESH;
				isAIMode = true; // The opponent always fights
			}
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

		bool IsUnarmed() const
		{
			auto* weapon = Weapon();
			return weapon != nullptr && weapon->isUnarmed;
		}

		// The weapon as it is held now: when a swing has slid it forward through her hands, its forward grip is further back along it by the slide. Null when unarmed
		const WeaponSettings* HeldWeapon() const
		{
			auto* weapon = Weapon();
			if (!weapon || weapon->isUnarmed) return nullptr;
			float total = slide + gripSlide;
			if (weapon->gripCount < 2) return weapon;
			// Always the copy, even with no slide, so a caller's pointer to it follows later changes of the slide
			slidWeapon = *weapon;
			SlideForwardGrip(slidWeapon, total);
			return &slidWeapon;
		}

		const GuardSettings* Guard() const
		{
			return guardChoice >= 0 && guardChoice < guardCount ? &Weapons().guards[guardIndices[guardChoice]] : nullptr;
		}

		bool HasSwordWithCrosspiece() const
		{
			auto* weapon = Weapon();
			return weapon != nullptr && !weapon->isUnarmed && weapon->crossLength > 0.0f;
		}

		int32 FindUnarmedJabSwingIndex() const
		{
			auto& ws = Weapons();
			for (int32 i = 0; i < ws.swingCount; i++)
			{
				if (ws.swings[i].unarmedMove == EUnarmedMove::StraightJab) return i;
			}
			return -1;
		}

		const SwingSettings* Swing() const
		{
			if (isCrosspieceJab)
			{
				int32 jabIdx = FindUnarmedJabSwingIndex();
				if (jabIdx >= 0) return &Weapons().swings[jabIdx];
			}
			return swingChoice >= 0 && swingChoice < swingCount ? &Weapons().swings[swingIndices[swingChoice]] : nullptr;
		}

		ROID CreateBody(cr_m4x4 model, cstr meshName)
		{
			ROID id = platform.world.ECS.NewROID();
			auto body = API::ForIBodyComponent::Add(id);
			body->SetModelMatrix(model);
			body->SetScale(Vec3{ 1, 1, 1 });
			try
			{
				body->SetMeshByName(to_fstring(meshName));
			}
			catch (IException& ex)
			{
				char msg[512];
				SafeFormat(msg, "Could not make the body for mesh %s: %s", meshName, ex.Message());
				error = msg;
				if (!isHotReloadingDoll) Throw(ex.ErrorCode(), "%s", msg);
			}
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

		// ---- The doll dresser of rococo.apparel.rendering ----

		// Adds the doll dresser component to the body entity of the player fighter now standing on the stage, after CreateDoll, and gives its dresser the doll and the appendage entities.
		// The opponent wears no clothes, so it is given none. The previous doll's body entity was deprecated by DestroyEntities, and its dresser component released, before the doll was made again
		void GiveDollToDresser()
		{
			if (!hasDoll || !bodyId) return;
			dresserComponent = Components::API::ForIDollDresserComponent::Add(bodyId);
			if (!dresserComponent)
			{
				Throw(0, "The Weapons stage: the doll dresser component could not be added to the body entity #%llX of the doll. Add it to an active body entity, after the doll dresser component table is linked with LinkDollDresserComponents", (unsigned long long) bodyId.Value());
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
		// The step is 0, so the doll house does not advance the dolls' animation or IK, which this stage poses itself. The debug draws are then drawn for the garments as posed and lifted
		// Puts her custom hairstyle, and its bun, on her head bone as the body is drawn now: after the sole lift of the dresser, and after every pose path,
		// including the strafe, ragdoll, rise, dead and strike re-pose paths, which place the body and its appendages but not the custom hair
		void PlaceCustomHair()
		{
			if (appliedHairCount > 0)
			{
				// Applied hair shares the skinning palette of the hair appendage it copies, and is drawn with the body's model matrix, sole lift included
				auto appliedBody = API::ForIBodyComponent::Get(bodyId);
				if (appliedBody)
				{
					Matrix4x4 model = appliedBody->Model();
					const ROID* ids = appliedHairIds;
					for (int32 i = 0; i < appliedHairCount; i++)
					{
						auto appliedHairBody = API::ForIBodyComponent::Get(ids[i]);
						if (appliedHairBody) appliedHairBody->SetModelMatrix(model);
					}
				}
			}
			if (!customHairActive || !customHairEntityId || headBone < 0) return;
			auto* pose = BodyPose();
			auto body = API::ForIBodyComponent::Get(bodyId);
			auto hairBody = API::ForIBodyComponent::Get(customHairEntityId);
			if (!pose || !body || !hairBody || headBone >= pose->BoneCount()) return;
			hairBody->SetModelMatrix(body->Model() * pose->GetBoneWorld(headBone));
		}

		// Makes her own hair appendage, with its bun, follow the Body as it is drawn now, at the body's drawn model matrix, which includes the sole lift.
		// Only the hair is followed again: the Face keeps the eye aim given to it after it followed the Body
		void FollowHairAppendages()
		{
			auto* pose = BodyPose();
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (!pose || !body) return;
			Matrix4x4 bodyToWorld = body->Model();
			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				if (!appendageIsHair[i] || appendageMaps[i].empty() || customHairActive) continue; // A custom hairstyle replaces her own hair, which is not drawn
				if (auto appendage = API::ForIBodyComponent::Get(appendageIds[i]))
				{
					appendage->SetModelMatrix(bodyToWorld);
				}
				auto appendageSkeleton = API::ForISkeletonComponent::Get(appendageIds[i]);
				auto* appendagePose = appendageSkeleton ? appendageSkeleton->DollPose() : nullptr;
				if (appendagePose)
				{
					appendagePose->ClearIKCorrections();
					IK::FollowLeaderPose(*pose, *appendagePose, ArrayInternal<int32>{ appendageMaps[i].data(), appendageMaps[i].size() });
					appendageSkeleton->MarkPaletteStale();
				}
			}
		}

		void UpdateDresser(float dt = 0.0f)
		{
			if (!isActive || !hasDoll) return;
			if (!dresserBodyGiven)
			{
				PlaceCustomHair();
				FollowHairAppendages();
				return;
			}
			dresser->SetOutfit(CurrentOutfit());
			platform.graphics.scene.AdvanceAnimations(Seconds{ dt });
			shirt->Update(platform, bodyId, shirtSettings);
			trousers->Update(platform, bodyId);
			FollowDollModel(bodyId, shirt->LinkDebugEntityId());
			FollowDollModel(bodyId, shirt->DiagOverlayEntityId());
			FollowDollModel(bodyId, trousers->LinkDebugEntityId());
			if (armour)
			{
				bool wantShield = ShouldShowShield();
				if (wantShield != lastShieldAllowed)
				{
					RebuildArmour();
					RebuildSceneList();
				}
				armour->Update(bodyId);
			}
			const Components::ROID previousButtons = buttons ? buttons->EntityId() : Components::ROID();
			RebuildButtons();
			if (buttons) buttons->Update(bodyId);
			const Components::ROID currentButtons = buttons ? buttons->EntityId() : Components::ROID();
			if (isActive && previousButtons != currentButtons) RebuildSceneList();
			PlaceCustomHair();
			FollowHairAppendages();
		}

		bool lastShieldAllowed = true;

		bool ShouldShowShield() const
		{
			if (host || armourSettings.shieldType == ArmourSettings::EShieldType::None || IsUnarmed()) return false;
			auto* w = HeldWeapon();
			if (dummyMode == ESparringMode::Opponent)
			{
				return w != nullptr && w->gripCount == 1;
			}
			return !w || w->gripCount <= 1;
		}

		bool IsBucklerGuardActive() const
		{
			auto* w = HeldWeapon();
			return !host && dummyMode == ESparringMode::Opponent &&
				armourSettings.shieldType == ArmourSettings::EShieldType::Buckler &&
				w != nullptr && w->gripCount == 1;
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
			if (!armour) armour = CreateArmourRig(platform, host ? "animatrix.weapons.opponent" : "animatrix.weapons");
			lastShieldAllowed = ShouldShowShield();
			if (isActive && hasDoll && bodyId) armour->Build(bodyId, appendageIds, appendageEntityCount, config.doll, armourSettings, lastShieldAllowed, MakeMailFootwearClip());
			else armour->Destroy();
			RebuildButtons();
		}

		void RebuildButtons()
		{
			if (!buttons) buttons = CreateButtonRig(platform, host ? "animatrix.weapons.opponent.buttons" : "animatrix.weapons.buttons");
			if (isActive && hasDoll && bodyId)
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

		static bool IsHairSectionSpec(const SectionSettings& s)
		{
			return s.hairTangent.length() > 0 || (s.alphaClip && s.twoSided);
		}

		bool IsAppendageHair(cstr subModel) const
		{
			for (int32 i = 0; i < config.doll.sectionCount; i++)
			{
				if (EqI(config.doll.sections[i].subModel.c_str(), subModel) && IsHairSectionSpec(config.doll.sections[i]))
				{
					return true;
				}
			}
			for (cstr p = subModel; p && *p; ++p)
			{
				if ((p[0] == 'h' || p[0] == 'H') &&
					(p[1] == 'a' || p[1] == 'A') &&
					(p[2] == 'i' || p[2] == 'I') &&
					(p[3] == 'r' || p[3] == 'R'))
				{
					return true;
				}
			}
			return false;
		}

		void ReleaseCustomHair()
		{
			if (customHairEntityId && platform.world.ECS.IsActive(customHairEntityId))
			{
				if (auto b = API::ForIBodyComponent::Get(customHairEntityId))
				{
					b->SetMesh(ID_SYS_MESH::Invalid());
					b->SetTransparency(1.0f);
				}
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
					if (auto b = API::ForIBodyComponent::Get(appliedHairIds[i]))
					{
						b->SetMesh(ID_SYS_MESH::Invalid());
						b->SetTransparency(1.0f);
					}
					platform.world.ECS.Deprecate(appliedHairIds[i]);
				}
				appliedHairIds[i] = ROID();
				if (appliedHairMeshNames[i].length() > 0)
				{
					platform.graphics.meshes.Delete(to_fstring(appliedHairMeshNames[i]));
					appliedHairMeshNames[i] = "";
				}
				appliedHairSources[i] = -1;
			}
			appliedHairCount = 0;
		}

		// Rebuilds her own hair cards with the generated strip the hair editor applied, from this fighter's current (possibly morphed) model
		void RebuildAppliedHair()
		{
			if (!hairStyleTexCache) hairStyleTexCache = CreateHairStyleTextureCache(platform);
			IHairCardTextures& textures = hairStyleTexCache->GetOrCreate(editorHair.appliedSettings);
			textures.EnsureGenerated(editorHair.appliedSettings);
			int32 hairIndices[MAX_DOLL_APPENDAGES] = {};
			int32 hairCount = CollectAppliedHairAppendages(config.doll, OUT hairIndices, MAX_DOLL_APPENDAGES);
			auto body = API::ForIBodyComponent::Get(bodyId);
			Matrix4x4 model = body ? body->Model() : Matrix4x4::Identity();
			for (int32 i = 0; i < hairCount; i++)
			{
				int32 appIndex = hairIndices[i];
				if (appIndex < 0 || appIndex >= appendageEntityCount) continue;
				char meshName[96] = {};
				SafeFormat(meshName, "animatrix.weapons.applied.hair.%d.%d", (int) PartyIndex(), (int) i);
				ROID id{};
				if (!BuildAppliedHairCardMesh(platform, config.doll, appendageIds[appIndex], config.doll.appendages[appIndex].c_str(), boundModelId, model, textures, meshName, OUT id))
				{
					platform.graphics.meshes.Delete(to_fstring(meshName));
					continue;
				}
				// The copy has the same bones as its source. Combat poses its own appendages, not through the doll house, so share the source's palette:
				// every pose path, ragdoll and death included, then moves the applied hair with it
				if (auto skeleton = API::ForISkeletonComponent::Get(id))
				{
					skeleton->SharePaletteFrom(appendageIds[appIndex]);
				}
				appliedHairIds[appliedHairCount] = id;
				appliedHairMeshNames[appliedHairCount] = meshName;
				appliedHairSources[appliedHairCount] = appIndex;
				appliedHairCount++;
			}
		}

		void CollectFighterHeadLocalPoints(OUT std::vector<Vec3>& outPts) const
		{
			outPts.clear();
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
			ReleaseAppliedHair();
			if (!isActive || !hasDoll) return;
			auto& h = HostStage();
			int32 party = PartyIndex();
			// The hair last carried from the hair editor is the main fighter's. The opponent keeps the hairstyle chosen for her in combat
			const bool fromEditor = !host && editorHair.kind != EHairEditorCarry::None;
			if (fromEditor && editorHair.kind == EHairEditorCarry::Applied)
			{
				RebuildAppliedHair();
				return;
			}
			if (fromEditor && editorHair.kind == EHairEditorCarry::Original) return;
			if (headBone < 0) return;
			const bool editable = fromEditor && editorHair.kind == EHairEditorCarry::Editable;
			const HString& styleFile = (fromEditor && editorHair.kind == EHairEditorCarry::Baked) ? editorHair.bakedFile : h.fighterHairstyles[party];
			if (!editable && styleFile.length() == 0) return;
			if (!h.hairStyleTexCache) h.hairStyleTexCache = CreateHairStyleTextureCache(platform);

			char mName[64] = {};
			SafeFormat(mName, "animatrix.weapons.hair.%d", (int)party);
			customHairMeshName = mName;
			std::vector<Vec3> headPts;
			if (editable || !IsBakedHairStyleFileName(styleFile.c_str()))
			{
				CollectFighterHeadLocalPoints(OUT headPts);
			}
			char errBuf[256] = {};
			// Symmetry plane of the head in head-bone-local space, from the doll's model axes rather than the bone's own axes
			HairMirrorPlane mirrorPlane;
			if (!headPts.empty())
			{
				auto skel = API::ForISkeletonComponent::Get(bodyId);
				auto* pose = skel ? skel->DollPose() : nullptr;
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
			const bool built = editable ?
				BuildHairStyleMeshFromEditable(platform, *h.hairStyleTexCache, editorHair.editable, mName, headPts, mirrorPlane, OUT customHairEntityId, OUT errBuf, sizeof(errBuf)) :
				BuildHairStyleMeshForHead(platform, *h.hairStyleTexCache, styleFile.c_str(), mName, headPts, mirrorPlane, OUT customHairEntityId, OUT errBuf, sizeof(errBuf));
			if (built)
			{
				customHairActive = true;
			}
			else
			{
				ReleaseCustomHair();
				if (errBuf[0]) error = errBuf;
			}
		}

		void DestroyEntities()
		{
			ReleaseCustomHair();
			ReleaseAppliedHair();
			if (targetView) targetView->SetBody(nullptr, Matrix4x4::Identity());
			RememberOpponentCostume();
			opponent = nullptr; // Its bodies go with it
			{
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
			}
			Deprecate(bodyId);
			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				Deprecate(appendageIds[i]);
				appendageMaps[i].clear();
			}
			appendageEntityCount = 0;
			// The body entity is deprecated, so releasing the Ref frees its doll dresser component now
			ReleaseDresserComponent();
			Deprecate(floorId);
			Deprecate(weaponId);
			Deprecate(volumesId);
			Deprecate(dummyId);
			walker = nullptr;
			rig = nullptr;
			hasDoll = false;
			isGripSet = false;
			ragdoll = nullptr; // She is alive again in the scene made next
			deadFaceNodes.clear();
			deadFaceAppendage = -1;
			isDead = false;
			ClearPhysicalCombatState();
			isWeaponDropped = false;
			hasWeaponWorld = false;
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
			BuildAttackProfiles();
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
			if (!Maths::TryGetFrameAlong(a, b, 0.0005f, frame, length)) return;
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
			mb.Begin(to_fstring(weaponMesh));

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
			mb.Begin(to_fstring(volumesMesh));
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

		// The attack dummy in its own space: its post on the floor at the origin, +x towards her. Placed each frame by the dummy's frame
		void BuildDummyMesh()
		{
			auto& mb = platform.graphics.meshes;
			auto& rod = platform.tesselators.rod;
			mb.Begin(to_fstring(DUMMY_MESH));
			auto& s = Weapons().dummy;
			float half = 0.5f * s.shoulderWidth;
			float neckTop = s.shoulderHeight + s.neckLength;
			float headCentre = neckTop + s.headRadius;

			AddTube(rod, mb, Vec3{ 0, 0, 0 }, Vec3{ 0, 0, s.baseHeight }, s.baseRadius, 0.92f * s.baseRadius, DARK_WOOD_COLOUR, 0.2f, 20);
			for (int32 side = -1; side <= 1; side += 2)
			{
				float y = side * s.legSpread;
				AddTube(rod, mb, Vec3{ 0, y, s.baseHeight }, Vec3{ 0, y, s.hipHeight }, 0.85f * s.legRadius, s.legRadius, WOOD_COLOUR, 0.25f, 10);

				// The shoulders, and the arms hanging forward and a little out from them
				Vec3 shoulder{ 0, side * half, s.shoulderHeight };
				Vec3 hand{ 0.18f, side * (half + 0.06f), s.shoulderHeight - 0.9f * s.armLength };
				AddBall(rod, mb, shoulder, 1.6f * s.armRadius, WOOD_COLOUR, 0.25f);
				AddTube(rod, mb, shoulder, hand, s.armRadius, 0.85f * s.armRadius, WOOD_COLOUR, 0.25f, 10);
				AddBall(rod, mb, hand, 1.2f * s.armRadius, DARK_WOOD_COLOUR, 0.2f);
			}
			AddTube(rod, mb, Vec3{ 0, -s.legSpread - s.legRadius, s.hipHeight }, Vec3{ 0, s.legSpread + s.legRadius, s.hipHeight }, 1.1f * s.legRadius, 1.1f * s.legRadius, DARK_WOOD_COLOUR, 0.2f, 10);
			AddTube(rod, mb, Vec3{ 0, 0, s.hipHeight - 0.04f }, Vec3{ 0, 0, s.shoulderHeight }, s.waistRadius, s.chestRadius, CANVAS_COLOUR, 0.12f, 18);
			AddTube(rod, mb, Vec3{ 0, -half, s.shoulderHeight }, Vec3{ 0, half, s.shoulderHeight }, 1.3f * s.armRadius, 1.3f * s.armRadius, WOOD_COLOUR, 0.25f, 10);
			AddTube(rod, mb, Vec3{ 0, 0, s.shoulderHeight }, Vec3{ 0, 0, neckTop + 0.02f }, s.neckRadius, s.neckRadius, WOOD_COLOUR, 0.25f, 10);
			AddBall(rod, mb, Vec3{ 0, 0, headCentre }, s.headRadius, CANVAS_COLOUR, 0.12f);

			// A mark on each vulnerable spot, so the eyes and the strikes can be judged against them
			if (dummy)
			{
				for (int32 i = 0; i < dummy->SpotCount(); i++)
				{
					Combat::VulnerableSpot spot;
					if (dummy->TryGetLocalSpot(Combat::TargetSpotIndex{ i }, OUT spot))
					{
						RGBAb colour = MARK_COLOUR;
						if (IsDummySpotMode() && i < MAX_DUMMY_SPOTS)
						{
							bool green = dummySpotHit[i];
							if (dummyFlashSeconds >= 0.0f) green = ((int32)(dummyFlashSeconds / DUMMY_FLASH_COLOUR_SECONDS) % 2) == 0;
							if (green) colour = DUMMY_HIT_COLOUR;
						}
						AddBall(rod, mb, spot.worldPosition, 0.018f, colour, 0.3f);
					}
				}
			}

			rod.Clear();
			mb.End(true, false);
		}

		void CreateDummy()
		{
			dummy = nullptr;
			Deprecate(dummyId);
			if (host || dummyMode != ESparringMode::Dummy) return;
			dummy = CreateAttackDummy(Weapons().dummy);
			dummyMovedForOneHanded = false;
			if (dummyDistance >= 0) dummy->SetDistance(dummyDistance);
			else if (ArmedGuardMargin() > 0.0f)
			{
				dummy->SetDistance(DefaultDummyDistance());
				dummyMovedForOneHanded = true;
			}
			if (hasDummyMotionSet) dummy->SetMoving(isDummyMoving);
			dummy->Reset();
			BuildDummyMesh();
			dummyId = CreateBody(dummy->DummyToWorld(), DUMMY_MESH);
			platform.graphics.meshes.SetShadowCasting(to_fstring(DUMMY_MESH), true);
		}

		// The attacks of the weapon's swings: how far ahead and how high each strikes, standing, from its Strike keys, the striking point a cut's three quarters along the blade from the hold and a thrust's point
		void BuildAttackProfiles()
		{
			profileCount = 0;
			auto* weapon = Weapon();
			if (!weapon) return;
			float holdAlong = weapon->isUnarmed ? 0.0f : WeaponHoldAlong(*weapon);
			float crouch = Weapons().stance.crouch;
			for (int32 i = 0; i < swingCount && profileCount < MAX_SWINGS; i++)
			{
				auto& sw = Weapons().swings[swingIndices[i]];
				Combat::AttackProfile p;
				p.id = i;
				p.kind = sw.kind;
				p.targets = sw.targets;
				float strikeAlong = weapon->isUnarmed ? 0.0f : (sw.buttStrike ? 0.0f : (sw.kind == Combat::EAttackKind::Thrust ? weapon->length : holdAlong + 0.75f * (weapon->length - holdAlong)));

				Vec3 best{ 0, 0, 1.2f };
				float bestTime = 0.5f * sw.duration;
				int32 bestKey = 0;
				bool hasStrike = false;
				for (int32 pass = 0; pass < 2 && !hasStrike; pass++)
				{
					for (int32 k = 0; k < sw.keyCount; k++)
					{
						auto& key = sw.keys[k];
						if (pass == 0 && key.phase != ESwingPhase::Strike) continue; // The second pass takes any key, for a swing with no Strike key
						Vec3 dir = NormalizeOr(key.point, Vec3{ 1, 0, 0 });
						Vec3 at = key.hold + dir * (strikeAlong - holdAlong);
						at.z -= crouch;
						if (!hasStrike || at.x > best.x)
						{
							best = at;
							bestTime = key.time;
							bestKey = k;
							hasStrike = true;
						}
					}
				}

				p.strikeReach = sw.reach > 0 ? sw.reach : max(0.1f, best.x);
				authoredReach[profileCount] = p.strikeReach;
				strikeKeys[profileCount] = bestKey;
				p.strikeHeight = best.z;
				strikePoints[profileCount] = best;
				strikeKeyTimes[profileCount] = bestTime;
				p.commitSeconds = max(0.05f, sw.approach + bestTime);
				p.recoverySeconds = max(0.05f, sw.duration - bestTime + sw.recovery);
				bool isUnarmedKick = weapon->isUnarmed && (sw.unarmedMove == EUnarmedMove::LowKick || sw.unarmedMove == EUnarmedMove::RoundhouseKick || sw.unarmedMove == EUnarmedMove::HighKick);
				p.canLunge = !isUnarmedKick;
				attackProfiles[profileCount++] = p;
			}
			ApplyMeasuredReach();
		}

		// How far ahead the weapon is carried at this moment of the swing to use her arms' reach, metres. 0 unless a weapon strike is under way
		float StrikeReachCarry() const
		{
			if (!isSwinging || swingExtension <= 0.0f || IsUnarmed()) return 0.0f;
			auto* target = Target();
			if (!target) return 0.0f;
			int32 pi = -1;
			for (int32 i = 0; i < profileCount; i++)
			{
				if (attackProfiles[i].id == swingChoice) { pi = i; break; }
			}
			if (pi < 0 || !hasReachShift[pi] || reachShifts[pi] <= 0.0f) return 0.0f;
			Combat::VulnerableSpot spot;
			Combat::TargetSpotIndex si = isAttacking ? attackSpot : gazeSpot;
			if (!target->TryGetSpot(si, OUT spot)) return 0.0f;
			auto sense = ApproachSenseOf(spot.worldPosition);
			float distance = Combat::GetDistanceAlongFacing(sense.base, spot.worldPosition, sense.facing);
			float beyond = distance - authoredReach[pi];
			if (beyond <= 0.0f) return 0.0f;
			return min(beyond, reachShifts[pi]) * clamp(swingExtension, 0.0f, 1.0f);
		}

		// Measures the arms and legs and the shoulders again from the bind pose as it is now, after a morph changed it.
		// ConfigureRig does the same when the doll is first made
		void MeasureBodyReach()
		{
			auto* bodyPose = BodyPose();
			if (!bodyPose) return;
			auto& doll = config.doll;
			Matrix4x4 toFacing = Maths::GetHeadingMatrix(doll.modelForward, Degrees{ 0 }, Vec3{ 0, 0, 0 });
			for (int32 i = 0; i < 2; i++)
			{
				if (shoulderBones[i] >= 0 && elbowBones[i] >= 0 && handBones[i] >= 0 && shoulderBones[i] < bodyPose->BoneCount() && elbowBones[i] < bodyPose->BoneCount() && handBones[i] < bodyPose->BoneCount())
				{
					float len = Length(bodyPose->BindOrigin(elbowBones[i]) - bodyPose->BindOrigin(shoulderBones[i])) + Length(bodyPose->BindOrigin(handBones[i]) - bodyPose->BindOrigin(elbowBones[i]));
					if (len > 0.15f) armLengths[i] = len;
				}
				if (hipBones[i] >= 0 && kneeBones[i] >= 0 && footBones[i] >= 0 && hipBones[i] < bodyPose->BoneCount() && kneeBones[i] < bodyPose->BoneCount() && footBones[i] < bodyPose->BoneCount())
				{
					float len = Length(bodyPose->BindOrigin(kneeBones[i]) - bodyPose->BindOrigin(hipBones[i])) + Length(bodyPose->BindOrigin(footBones[i]) - bodyPose->BindOrigin(kneeBones[i]));
					if (len > 0.25f) legLengths[i] = len;
				}
				if (shoulderBones[i] >= 0 && shoulderBones[i] < bodyPose->BoneCount())
				{
					Vec3 shoulderFacing{ 0, 0, 0 };
					TransformDirection(toFacing, bodyPose->BindOrigin(shoulderBones[i]), shoulderFacing);
					shoulderBind[i] = shoulderFacing;
					hasShoulderBind[i] = true;
				}
			}
		}

		// The share of the leg's length that a step and a lunge carry her, so longer legs step and lunge further.
		// Chosen so that a leg of REFERENCE_LEG_LENGTH steps and lunges the distances weapons.sexml gives
		static constexpr float REFERENCE_LEG_LENGTH = 0.85f;
		static constexpr float ARM_REACH_SHARE = 0.97f;          // Of the arm, as BringGripsWithinReach lets a grip go from its shoulder
		static constexpr float SHOULDER_DRIVE_AHEAD = 0.06f;     // The shoulder comes forward of its bind place as the chest turns into the strike, metres
		static constexpr float WEAPON_REACH_SHARE = 1.0f;        // Multiplies the measured reach of weapon strikes
		static constexpr float PUNCH_REACH_SHARE = 0.99f;        // Of the arm, as a locked jab goes out
		static constexpr float UPPERCUT_FORWARD_SHARE = 0.70f;   // Of the punch reach, as the uppercut goes forward and up

		float LegStrideScale() const
		{
			float leg = 0.5f * (legLengths[0] + legLengths[1]);
			return leg > 0.25f ? clamp(leg / REFERENCE_LEG_LENGTH, 0.6f, 1.6f) : 1.0f;
		}

		// How far ahead of her base a grip held by this hand can be, when the grip is dy to the side and dz above or below the shoulder, metres
		float GripAheadLimit(int32 hand, float dy, float dz) const
		{
			float radius = ARM_REACH_SHARE * armLengths[hand];
			float across = dy * dy + dz * dz;
			float ahead = across < radius * radius ? sqrtf(radius * radius - across) : 0.0f;
			return shoulderBind[hand].x + SHOULDER_DRIVE_AHEAD + ahead;
		}

		// The furthest ahead of her base the striking point of a weapon swing gets standing, from her shoulders, her arms and the weapon:
		// each hand can hold its grip only as far ahead as its arm reaches, and the striking point is a fixed way ahead of each grip along the weapon.
		// The furthest forward shift of the authored hold that every grip allows is the limit. Returns false if it cannot be measured
		bool TryMeasureWeaponReach(int32 profile, OUT float& reach, OUT float& shift) const
		{
			auto* weapon = Weapon();
			if (!weapon || weapon->isUnarmed || profile < 0 || profile >= profileCount) return false;
			if (!hasShoulderBind[0] || !hasShoulderBind[1]) return false;
			const auto& sw = Weapons().swings[swingIndices[attackProfiles[profile].id]];
			if (sw.keyCount <= 0) return false;
			int32 k = clamp(strikeKeys[profile], 0, sw.keyCount - 1);
			const auto& key = sw.keys[k];
			Vec3 dir = NormalizeOr(key.point, Vec3{ 1, 0, 0 });
			Vec3 hold = key.hold;
			hold.z -= Weapons().stance.crouch;
			if (stance.lead != EWeaponHand::Left) hold.y = -hold.y;

			// The weapon as held at the strike: a staff thrust slides the weapon forward through her hands, which moves its forward grip back along it
			WeaponSettings held = *weapon;
			if (held.gripCount >= 2 && sw.slide > 0.0f) SlideForwardGrip(held, sw.slide);
			float holdAlong = WeaponHoldAlong(held);
			float strikeAlong = sw.buttStrike ? 0.0f : (sw.kind == Combat::EAttackKind::Thrust ? held.length : holdAlong + 0.75f * (held.length - holdAlong));

			float limit = 1.0e9f;
			int32 grips = 0;
			for (int32 g = 0; g < held.gripCount && g < 2; g++)
			{
				int32 hand = (int32)held.grips[g].hand;
				if (hand < 0 || hand > 1) continue;
				Vec3 grip = hold + dir * (held.grips[g].along - holdAlong);
				// The shoulder on the hand's side: the bind shoulders are mirrored with the stance as the hold is
				float side = shoulderBind[hand].y;
				if (stance.lead != EWeaponHand::Left) side = -side;
				float dy = grip.y - side;
				float dz = grip.z - (shoulderBind[hand].z - Weapons().stance.crouch);
				float most = GripAheadLimit(hand, dy, dz) - grip.x;
				limit = min(limit, most);
				grips++;
			}
			if (grips == 0) return false;
			shift = limit;
			Vec3 tip = hold + dir * (strikeAlong - holdAlong);
			reach = max(0.1f, (tip.x + shift) * WEAPON_REACH_SHARE);
			return true;
		}

		// The furthest ahead of her base a punch reaches standing: the shoulder, the arm nearly straight, and the knuckles past the wrist
		float PunchReach(EUnarmedMove move) const
		{
			int32 leadIdx = stance.lead == EWeaponHand::Left ? 0 : 1;
			int32 arm = move == EUnarmedMove::Uppercut ? 1 - leadIdx : leadIdx;
			if (!hasShoulderBind[arm]) return -1.0f;
			float forward = armLengths[arm] * PUNCH_REACH_SHARE + PUNCH_KNUCKLE_AHEAD;
			if (move == EUnarmedMove::Uppercut) forward *= UPPERCUT_FORWARD_SHARE;
			return shoulderBind[arm].x + SHOULDER_DRIVE_AHEAD + forward;
		}

		// Sets each attack's reach from her body as it is now. A weapon swing reaches as far as her arms can hold it, which may be further
		// or less far than its authored strike key; a punch reaches as far as her shoulder and arm; a kick keeps its own reach, from its pose and leg.
		// A swing that gives its own Reach in weapons.sexml keeps it
		void ApplyMeasuredReach()
		{
			auto* weapon = Weapon();
			measuredReach = 0.0f;
			reachFromBody = false;
			for (int32 pi = 0; pi < MAX_SWINGS; pi++) { reachShifts[pi] = 0.0f; hasReachShift[pi] = false; }
			if (!weapon) return;
			for (int32 pi = 0; pi < profileCount; pi++)
			{
				const auto& sw = Weapons().swings[swingIndices[attackProfiles[pi].id]];
				float reach = authoredReach[pi];
				if (sw.reach <= 0.0f || weapon->isUnarmed)
				{
					if (weapon->isUnarmed)
					{
						if (sw.unarmedMove == EUnarmedMove::StraightJab || sw.unarmedMove == EUnarmedMove::Uppercut)
						{
							float punch = PunchReach(sw.unarmedMove);
							if (punch > 0.0f) reach = punch;
						}
					}
					else
					{
						float measured = 0.0f;
						float shift = 0.0f;
						hasReachShift[pi] = TryMeasureWeaponReach(pi, OUT measured, OUT shift);
						reachShifts[pi] = hasReachShift[pi] ? shift : 0.0f;
						if (hasReachShift[pi]) reach = measured;
					}
				}
				attackProfiles[pi].strikeReach = reach;
				measuredReach = max(measuredReach, reach);
			}
			// The reach is from her body when her shoulders were measured and she has attacks; otherwise the profiles keep their authored reach
			reachFromBody = profileCount > 0 && hasShoulderBind[0] && hasShoulderBind[1] && measuredReach > 0.0f;
		}

		// Measures her limbs and reach again from the bind pose her body is bound to now, before her reach is written to the combat log
		void RefreshReachForLog()
		{
			if (!hasDoll || !bodyId) return;
			MeasureBodyReach();
			ApplyMeasuredReach();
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
			eyeAppendage = -2;
			eyeCount = 0;
			eyeYaws[0] = eyeYaws[1] = eyePitches[0] = eyePitches[1] = 0;
			auto& doll = config.doll;
			auto& dolls = platform.world.dollHouse;

			try
			{
				IdDollModel modelId = dolls.LoadDoll(to_fstring(doll.path));
				if (UsesOwnMorphModel())
				{
					modelId = PrepareMorphClone(modelId);
					ApplyMorphToModel(modelId, AssignedMorph());
				}
				boundModelId = modelId;
				Matrix4x4 model = Maths::GetHeadingMatrix(doll.modelForward, Degrees{ 0 }, Vec3{ 0, 0, 0 });

				HString meshName;
				{
					HStringPopulator populator(meshName);
					dolls.AppendDollSkinnedMeshName(populator, modelId, to_fstring(doll.body), 0);
				}
				bodyId = CreateBody(model, meshName);
				RootSource(ERootShift::ResetTeleport) += model.GetPosition() - rootTrace.lastWritten;
				rootTrace.lastWritten = model.GetPosition();
				rootTrace.bodyCreated = true;
				rootTrace.writes++;
				dolls.BindSkinnedBody(bodyId, modelId, to_fstring(doll.body));

				auto skeleton = API::ForISkeletonComponent::Get(bodyId);
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				if (!subModel || !skeleton->DollPose())
				{
					Throw(0, "The body %s has no skeleton", doll.body.c_str());
				}

				auto bones = subModel->GetBoneArray();

				for (int32 i = 0; i < doll.appendageCount; i++)
				{
					auto subModelName = to_fstring(doll.appendages[i]);
					meshName = "";
					{
						HStringPopulator populator(meshName);
						dolls.AppendDollSkinnedMeshName(populator, modelId, subModelName, 0);
					}
					ROID id = CreateBody(model, meshName);
					appendageIsHair[appendageEntityCount] = IsAppendageHair(doll.appendages[i].c_str());
					appendageIsFace[appendageEntityCount] = doll.face.length() > 0 && EqI(doll.face.c_str(), doll.appendages[i].c_str());
					appendageIds[appendageEntityCount++] = id;
					dolls.BindSkinnedBody(id, modelId, subModelName);

					auto appendageSkeleton = API::ForISkeletonComponent::Get(id);
					auto* appendageModel = appendageSkeleton ? appendageSkeleton->DollSubModel() : nullptr;
					if (appendageModel)
					{
						auto appendageBones = appendageModel->GetBoneArray();
						auto& map = appendageMaps[appendageEntityCount - 1];
						map.assign(appendageBones.nElements, -1);
						int32 matched = IK::MapBonesByName(bones, appendageBones, map.data(), (int32)map.size());
						if (matched == 0) map.clear();

						if (doll.gaze.isDefined && doll.gaze.eyesOf.length() > 0 && EqI(doll.gaze.eyesOf.c_str(), doll.appendages[i].c_str()))
						{
							try
							{
								eyeCount = ParseBoneNames(doll.gaze.eyes.c_str(), appendageBones, eyeBones, 2, "(Gaze (Eyes ...))");
								eyeAppendage = eyeCount > 0 ? appendageEntityCount - 1 : -2;
							}
							catch (IException& ex)
							{
								eyeCount = 0;
								eyeAppendage = -2;
								error = ex.Message();
							}
						}

						// Her Face's nodes, by the bones the doll file names, for her dead face. A node whose bone the appendage lacks is left out
						if (doll.face.length() > 0 && EqI(doll.face.c_str(), doll.appendages[i].c_str()))
						{
							deadFaceNodes.clear();
							for (int32 k = 0; k < doll.faceNodeCount; k++)
							{
								auto& spec = doll.faceNodes[k];
								int32 bone = FindBoneIndex(appendageBones, spec.bone.c_str());
								if (bone < 0) continue;
								Rococo::Face::FacePoseNode node;
								node.bone = bone;
								node.axis = spec.axis;
								node.minOffset = spec.minOffset;
								node.maxOffset = spec.maxOffset;
								deadFaceNodes.push_back(node);
							}
							deadFaceAppendage = deadFaceNodes.empty() ? -1 : appendageEntityCount - 1;
						}
					}
				}

				rig = IK::CreateDollRig(bones);
				ConfigureRig(bones);
				ApplyMeasuredReach();   // The profiles were built before her limbs were measured
				BindTargetSpots(bones);
				hasDoll = true;
				BuildRagdoll(bones);
				BuildWalker(bones);
			}
			catch (IException& ex)
			{
				char msg[1024];
				SafeFormat(msg, "Doll %s: %s", doll.path.c_str(), ex.Message());
				error = msg;
				Deprecate(bodyId);
				for (int32 i = 0; i < appendageEntityCount; i++)
				{
					Deprecate(appendageIds[i]);
					appendageMaps[i].clear();
				}
				appendageEntityCount = 0;
				deadFaceNodes.clear();
				deadFaceAppendage = -1;
				walker = nullptr;
				rig = nullptr;
				hasDoll = false;
				if (!isHotReloadingDoll) Throw(ex.ErrorCode(), "%s", msg);
			}
		}

		// Her vulnerable spots on her bones, from the (TargetSpot ...) of the doll file, for the other fighter of the Opponent mode. A spot on a bone she lacks is left out, and reported
		void BindTargetSpots(ArrayInternal<Geometry::Bone> bones)
		{
			auto& doll = config.doll;
			Combat::DollSpotBinding bindings[MAX_TARGET_SPOTS];
			int32 count = 0;
			for (int32 i = 0; i < doll.targetSpotCount && i < MAX_TARGET_SPOTS; i++)
			{
				auto& s = doll.targetSpots[i];
				bool hasTo = s.to.length() > 0;
				int32 bone = FindBoneIndex(bones, s.bone.c_str());
				int32 to = hasTo ? FindBoneIndex(bones, s.to.c_str()) : -1;
				if (bone < 0 || (hasTo && to < 0))
				{
					if (error.length() == 0)
					{
						char msg[256];
						SafeFormat(msg, "(TargetSpot (Spot %s)): the doll has no bone %s", Combat::VulnerableSpotName(s.spot), bone < 0 ? s.bone.c_str() : s.to.c_str());
						error = msg;
					}
					continue;
				}

				auto& b = bindings[count++];
				b.spot = s.spot;
				b.bone = IK::BoneIndex{ bone };
				b.toBone = IK::BoneIndex{ to };
				b.along = s.along;
				b.offset = s.offset;
				b.radius = s.radius;
				b.weight = s.weight;
			}
			dollTarget->SetSpots(bindings, count);
		}

		// The ragdoll of her doll, from the bones its file names: the pelvis, spine, head chain, legs, arms, clavicles and body capsules. Without them Kill cannot work, and says why
		void BuildRagdoll(ArrayInternal<Geometry::Bone> bones)
		{
			ragdoll = nullptr;
			ragdollError = "";
			auto* pose = BodyPose();
			if (!pose) return;

			auto& doll = config.doll;
			try
			{
				auto readChain = [&bones](cstr text, int32* out, int32 capacity, cstr directive)
				{
					return ParseBoneNames(text, bones, out, capacity, directive);
				};

				Ragdoll::RagdollBody body;
				HString pelvisName = LastBoneOf(doll.pelvis.c_str());
				int32 pelvis = FindBoneIndex(bones, pelvisName.c_str());
				if (pelvis < 0) Throw(0, "the doll file's (Pelvis ...) names no bone of her skeleton");
				body.pelvis = IK::BoneIndex{ pelvis };

				int32 spine[16] = { 0 };
				IK::BoneIndex spineBones[16];
				int32 spineCount = readChain(doll.spine.c_str(), spine, 16, "(Spine ...)");
				for (int32 i = 0; i < spineCount; i++) spineBones[i] = IK::BoneIndex{ spine[i] };
				body.spine = spineBones;
				body.spineCount = spineCount;

				int32 head[8] = { 0 };
				IK::BoneIndex headBones[8];
				int32 headCount = doll.gaze.isDefined ? readChain(doll.gaze.headChain.c_str(), head, 8, "(Gaze (HeadChain ...))") : 0;
				for (int32 i = 0; i < headCount; i++) headBones[i] = IK::BoneIndex{ head[i] };
				body.head = headBones;
				body.headCount = headCount;

				cstr chains[4] = { doll.leftLeg.c_str(), doll.rightLeg.c_str(), doll.leftArm.c_str(), doll.rightArm.c_str() };
				cstr directives[4] = { "(LeftLeg ...)", "(RightLeg ...)", "(LeftArm ...)", "(RightArm ...)" };
				for (int32 limb = 0; limb < 4; limb++)
				{
					int32 chain[3] = { -1, -1, -1 };
					if (readChain(chains[limb], chain, 3, directives[limb]) != 3) Throw(0, "%s needs three bones for the ragdoll", directives[limb]);
					for (int32 j = 0; j < 3; j++) body.limbs[limb][j] = IK::BoneIndex{ chain[j] };
				}

				for (int32 i = 0; i < 2; i++)
				{
					auto& hand = doll.weaponRig.hands[i];
					int32 clavicle = hand.isDefined ? FindBoneIndex(bones, hand.clavicle.c_str()) : -1;
					body.clavicles[i] = IK::BoneIndex{ clavicle };
				}

				Ragdoll::RagdollVolume volumes[MAX_BODY_CAPSULES];
				int32 volumeCount = 0;
				for (int32 i = 0; i < doll.weaponRig.capsuleCount && i < MAX_BODY_CAPSULES; i++)
				{
					if (capsuleBones[i].from < 0 || capsuleBones[i].to < 0) continue;
					auto& c = doll.weaponRig.capsules[i];
					auto& v = volumes[volumeCount++];
					v.from = IK::BoneIndex{ capsuleBones[i].from };
					v.to = IK::BoneIndex{ capsuleBones[i].to };
					v.fromOffset = c.fromOffset;
					v.toOffset = c.toOffset;
					v.radius = c.radius;
				}
				body.volumes = volumes;
				body.volumeCount = volumeCount;
				body.modelForward = doll.modelForward;

				Ragdoll::RagdollSettings settings;
				ragdoll = Ragdoll::CreateDollRagdoll(*pose, body, settings);
			}
			catch (IException& ex)
			{
				ragdoll = nullptr;
				ragdollError = ex.Message();
			}
		}

		// Procedural walker sharing the fighter's IK rig, used to walk/step backwards out of a hit ragdoll before re-entering guard
		void BuildWalker(ArrayInternal<Geometry::Bone> bones)
		{
			walker = nullptr;
			if (!rig) return;
			auto& doll = config.doll;
			if (doll.leftLeg.length() == 0 || doll.rightLeg.length() == 0) return;
			try
			{
				walker = IK::CreateDollWalker(*rig, bones);
				walker->SetLegs(doll.leftLeg.c_str(), doll.rightLeg.c_str());
				if (doll.leftArm.length() > 0 || doll.rightArm.length() > 0)
				{
					walker->SetArms(doll.leftArm.c_str(), doll.rightArm.c_str());
				}
				IK::WalkSettings ws = walker->GetSettings();
				ws.speed = 1.40f;
				ws.backpedalSpeedFraction = 0.80f;
				ws.strafeSpeedFraction = 0.75f;
				ws.stepSeconds = 0.42f;
				ws.acceleration = 4.5f;
				ws.armSwingMetres = 0.14f;
				walker->SetSettings(ws);
			}
			catch (IException&)
			{
				walker = nullptr;
			}
		}

		// ---- Her target, and where the fighters stand ----

		// What she attacks and looks at, in her facing space: the dummy, the opponent's doll, or, for the opponent, its host's. Null for none
		const Combat::ITargetBody* Target() const
		{
			const Combat::ITargetBodyView* view = targetView;
			return view && view->Body() ? view : nullptr;
		}

		// Her target seen from her facing space, this frame
		void UpdateTargetView()
		{
			const Combat::ITargetBody* body = nullptr;
			if (host)
			{
				if (host->hasDoll && !host->isDead) body = host->dollTarget; // A dead fighter is no target
			}
			else if (dummy)
			{
				body = dummy;
			}
			else if (opponent && opponent->hasDoll)
			{
				body = opponent->dollTarget;
			}
			targetView->SetBody(body, InvertMatrix(placement));
		}

		// Her base on the floor, between her feet, in the world: her travel along her facing from where she was placed
		Vec3 BaseInWorld() const
		{
			if (isHitRagdoll && ragdoll)
			{
				Vec3 p = ragdoll->PelvisInWorld();
				return Vec3{ p.x, p.y, 0.0f };
			}
			if (isRagdollWalking && walker)
			{
				Vec3 p = TransformPosition(placement, walker->Model().GetPosition());
				return Vec3{ p.x, p.y, 0.0f };
			}
			if (isRagdollRising && ragdollGetUp.isActive)
			{
				return Vec3{ ragdollGetUp.standBaseWorld.x, ragdollGetUp.standBaseWorld.y, 0.0f };
			}
			if (strafeState.isActive && walker)
			{
				Vec3 p = TransformPosition(placement, walker->Model().GetPosition());
				return Vec3{ p.x, p.y, 0.0f };
			}
			float travel = footwork && IsAIOn() ? footwork->Travel() : 0.0f;
			return TransformPosition(placement, Vec3{ travel, 0, 0 });
		}

		// Signed yaw error in radians from this fighter's current world facing to the other fighter (+left, -right)
		float FacingErrorToOpponentRadians() const
		{
			auto* other = OtherFighter();
			if (!other || !other->hasDoll || other->isDead) return 0.0f;
			Vec3 myPos = BaseInWorld();
			Vec3 toOther = other->BaseInWorld() - myPos;
			toOther.z = 0.0f;
			if (LengthSq(toOther) < 1.0e-4f) return 0.0f;
			Vec3 myFacing = NormalizeOr(TransformDirection(placement, Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
			if (strafeState.isActive && walker)
			{
				myFacing = NormalizeOr(TransformDirection(placement, walker->Report().forward), myFacing);
			}
			myFacing.z = 0.0f;
			myFacing = NormalizeOr(myFacing, Vec3{ 1, 0, 0 });
			Vec3 myLeft{ -myFacing.y, myFacing.x, 0.0f };
			Vec3 dir = Normalize(toOther);
			return atan2f(Dot(dir, myLeft), Dot(dir, myFacing));
		}

		float ArenaHalfFloor() const
		{
			return max(1.0f, Weapons().arena.floorSize * 0.45f);
		}

		bool IsOutsideArena(cr_vec3 worldPos, float margin = 0.0f) const
		{
			float limit = ArenaHalfFloor() + margin;
			return fabsf(worldPos.x) > limit || fabsf(worldPos.y) > limit;
		}

		// Horizontal room from originWorld along unit dirWorld before leaving [-halfFloor, halfFloor]^2, capped at maxDist
		float ArenaRoomAlong(cr_vec3 originWorld, cr_vec3 dirWorld, float maxDist) const
		{
			float halfFloor = ArenaHalfFloor();
			float room = max(0.0f, maxDist);
			if (dirWorld.x > 1.0e-4f) room = min(room, (halfFloor - originWorld.x) / dirWorld.x);
			else if (dirWorld.x < -1.0e-4f) room = min(room, (-halfFloor - originWorld.x) / dirWorld.x);
			if (dirWorld.y > 1.0e-4f) room = min(room, (halfFloor - originWorld.y) / dirWorld.y);
			else if (dirWorld.y < -1.0e-4f) room = min(room, (-halfFloor - originWorld.y) / dirWorld.y);
			return max(0.0f, room);
		}

		// Backward footwork travel limit in facing space: bounded by footwork.maxTravel and the arena room behind placement,
		// without pulling ahead of current travel if she is already outside the floor
		float BehindTravelLimit() const
		{
			float maxTravel = Weapons().footwork.maxTravel;
			float margin = ArmedGuardMargin();
			if (auto* other = OtherFighter()) margin = max(margin, other->ArmedGuardMargin());
			if (margin > 0.0f && footwork)
			{
				// A strafe may leave her placement close to the opponent: she must still be able to back out to the wider one handed guard, within the arena
				float post = 0.0f;
				if (TryGetTargetPost(OUT post))
				{
					maxTravel = max(maxTravel, PairGuardOuterDistance() - post);
				}
			}
			Vec3 origin = placement.GetPosition();
			origin.z = 0.0f;
			Vec3 backWorld = NormalizeOr(TransformDirection(placement, Vec3{ -1, 0, 0 }), Vec3{ -1, 0, 0 });
			backWorld.z = 0.0f;
			backWorld = NormalizeOr(backWorld, Vec3{ -1, 0, 0 });
			float room = ArenaRoomAlong(origin, backWorld, maxTravel);
			float curTravel = footwork ? footwork->Travel() : 0.0f;
			return min(-room, min(0.0f, curTravel));
		}

		// True if this fighter faces the other closely enough to attack it: within ATTACK_FACING_TOLERANCE_RAD of the direction to it.
		// Her facing is the +x of her placement, which her strikes, steps and lunges travel along; the bladed hips of her stance turn her chest, not this facing.
		// With no other fighter, as before the dummy, there is nothing to face
		bool IsFacingOpponentForAttack() const
		{
			auto* other = OtherFighter();
			if (!other || !other->hasDoll || other->isDead) return true;
			return fabsf(FacingErrorToOpponentRadians()) <= ATTACK_FACING_TOLERANCE_RAD;
		}

		// How far ahead of the origin of her facing space her target stands: the dummy's post, or the other fighter's base. False if she has none
		bool TryGetTargetPost(OUT float& ahead) const
		{
			Vec3 post{ 0, 0, 0 };
			if (host) post = host->BaseInWorld();
			else if (dummy) post = dummy->DummyToWorld().GetPosition();
			else if (opponent) post = opponent->BaseInWorld();
			else return false;
			ahead = TransformPosition(InvertMatrix(placement), post).x;
			return true;
		}

		const WeaponStage* OtherFighter() const
		{
			if (host) return host;
			return opponent ? (const WeaponStage*)opponent : nullptr;
		}

		// Forward reach of the held weapon's tip (or unarmed hands) ahead of the fighter's base in a guard stance, metres
		float WeaponTipAheadAtGuard() const
		{
			auto* weapon = Weapon();
			if (!weapon || weapon->isUnarmed) return 0.42f;
			float holdAlong = WeaponHoldAlong(*weapon);
			float bladeBeyondHold = max(0.0f, weapon->length - holdAlong);
			return 0.35f + bladeBeyondHold;
		}

		// Closest base-to-base distance at which this fighter's weapon does not penetrate an opponent at rest, metres
		float WeaponMinRestDistance() const
		{
			auto* weapon = Weapon();
			if (!weapon || weapon->isUnarmed) return min(Weapons().attack.minStandOff, 0.60f);
			return max(Weapons().attack.minStandOff, WeaponTipAheadAtGuard() + 0.42f);
		}

		// A pace of this fighter: her attacking step, StepDistance of weapons.sexml, scaled by her leg length, metres
		float PaceLength() const
		{
			constexpr float FALLBACK_STEP = 0.35f; // StepDistance's default, used if the file gives none, metres
			float step = Weapons().attack.balance.stepDistance;
			return (step > 0.05f ? step : FALLBACK_STEP) * LegStrideScale();
		}

		// Extra guard distance for an armed weapon, metres. Fists keep the shared spacing. A staff is the wooden weapon; a two handed sword has two grips
		float ArmedGuardMargin() const
		{
			auto* weapon = Weapon();
			if (!weapon || weapon->isUnarmed) return 0.0f;
			if (weapon->material == Dolls::Weapons::EWeaponMaterial::Wood) return Weapons().exchange.staffGuardMargin;
			if (weapon->gripCount >= 2) return Weapons().exchange.twoHandedGuardMargin;
			return Weapons().exchange.oneHandedGuardMargin;
		}

		// Between sequences an armed fight returns to the weapon's guard, unless she is relentless and does not withdraw. Unarmed fighting is unchanged
		bool KeepArmedSpacing() const
		{
			if (!exchange || !IsAIOn()) return false;
			auto* weapon = Weapon();
			bool armed = weapon && !weapon->isUnarmed;
			if (auto* other = OtherFighter())
			{
				if (other->isDead) return false;
				auto* otherWeapon = other->Weapon();
				armed = armed || (otherWeapon && !otherWeapon->isUnarmed);
			}
			return armed && Combat::GetWithdrawalShare(Weapons().exchange, exchange->Aggression()) > 0.0f;
		}

		// Guard distance of this fighter, paces beyond her measured standing reach, weapon or fists and kicks included, metres.
		// The reach is to the target spot, as the withdrawal measures to the chest. Until her reach is measured, the authored guard distance
		float WeaponGuardStandOffDistance(float paces) const
		{
			float margin = ArmedGuardMargin();
			if (measuredReach > 0.0f) return measuredReach + max(0.0f, paces) * PaceLength() + margin;
			auto* weapon = Weapon();
			if (!weapon || weapon->isUnarmed) return max(1.15f, min(Weapons().exchange.standOffDistance, 1.30f));
			return max(Weapons().exchange.standOffDistance, WeaponTipAheadAtGuard() + 0.75f) + margin;
		}

		float PairMinRestDistance() const
		{
			float d = WeaponMinRestDistance();
			if (auto* other = OtherFighter()) d = max(d, other->WeaponMinRestDistance());
			return d;
		}

		// The nearer edge of the guard band: the longer reach of the two fighters, plus GuardPacesMin paces. She holds her guard here or further,
		// and steps or lunges in to attack
		float PairGuardStandOffDistance() const
		{
			return PairGuardDistance(Weapons().exchange.guardPacesMin);
		}

		// The further edge of the guard band, GuardPacesMax paces beyond the longer reach. After a sequence she withdraws to it, and no retreat,
		// making of room or evade takes her further back than it
		float PairGuardOuterDistance() const
		{
			return max(PairGuardStandOffDistance(), PairGuardDistance(max(Weapons().exchange.guardPacesMin, Weapons().exchange.guardPacesMax)));
		}

		float PairGuardDistance(float paces) const
		{
			float d = WeaponGuardStandOffDistance(paces);
			if (auto* other = OtherFighter()) d = max(d, other->WeaponGuardStandOffDistance(paces));
			return d;
		}

		// True when she stands at or beyond the further edge of the guard band, so she should not go further back
		bool IsBeyondGuardBand() const
		{
			float post = 0.0f;
			if (!TryGetTargetPost(OUT post)) return false;
			float baseDist = post - (footwork ? footwork->Travel() : 0.0f);
			return baseDist >= PairGuardOuterDistance();
		}

		bool IsRestWeaponPenetratingOpponent() const
		{
			auto* other = OtherFighter();
			if (!other || !other->hasDoll || other->isDead || !HeldWeapon()) return false;
			Vec3 a{ 0, 0, 0 };
			Vec3 b{ 0, 0, 0 };
			float r = 0.0f;
			if (!TryGetWorldRod(OUT a, OUT b, OUT r)) return false;
			return other->FindBodyContact(a, b, r).gap < 0.02f;
		}

		void SyncExchangeStandOff()
		{
			if (!exchange) return;
			Combat::ExchangeSettings ex = Weapons().exchange;
			ex.aggression = exchange->Aggression();
			// She withdraws to the further edge of the guard band, one to two paces out of reach, and the withdrawal may be as short as the file says
			ex.standOffDistance = PairGuardOuterDistance();
			exchange->SetSettings(ex);
		}

		// The dummy's distance when the panel has not set one, metres. A one handed weapon starts out of measure, as the two fighters of the Opponent mode do
		float DefaultDummyDistance() const
		{
			float d = Weapons().dummy.distance;
			if (ArmedGuardMargin() > 0.0f)
			{
				constexpr float START_BEYOND_GUARD = 0.30f; // Metres beyond the nearer edge of the guard band, as OpponentDistance starts
				d = max(d, PairGuardStandOffDistance() + START_BEYOND_GUARD);
			}
			return d;
		}

		void SyncSpacingForWeapons()
		{
			SyncExchangeStandOff();
			if (opponent) opponent->SyncExchangeStandOff();
			if (!host && dummyMode == ESparringMode::Opponent && dummyDistance < 0.0f)
			{
				PlaceFighters();
			}
			if (!host && dummy && dummyId && dummyDistance < 0.0f)
			{
				float d = DefaultDummyDistance();
				if (fabsf(dummy->Distance() - d) > 0.0001f && (ArmedGuardMargin() > 0.0f || dummyMovedForOneHanded))
				{
					dummy->SetDistance(d);
					auto dummyBody = API::ForIBodyComponent::Get(dummyId);
					if (dummyBody) dummyBody->SetModelMatrix(dummy->DummyToWorld());
				}
				dummyMovedForOneHanded = ArmedGuardMargin() > 0.0f;
			}
		}

		// How far apart the two fighters of the Opponent mode start, metres: scaled to weapon reach by default, or the slider's distance once set
		float OpponentDistance() const
		{
			auto& s = Weapons().dummy;
			float defaultDist = PairGuardStandOffDistance() + 0.30f;
			float d = dummyDistance >= 0 ? dummyDistance : defaultDist;
			return clamp(d, s.minDistance, max(s.minDistance, s.maxDistance));
		}

		// Alone, or before the dummy, she stands at the middle of the floor facing +x. In the Opponent mode the two start the distance apart, either side of the middle, facing each other
		void PlaceFighters()
		{
			if (host) return;
			if (dummyMode != ESparringMode::Opponent)
			{
				placement = Matrix4x4::Identity();
				return;
			}

			float half = 0.5f * OpponentDistance();
			placement = Maths::GetHeadingMatrix(Vec3{ 1, 0, 0 }, Degrees{ 0 }, Vec3{ -half, 0, 0 });
			if (opponent) opponent->placement = Maths::GetHeadingMatrix(Vec3{ 1, 0, 0 }, Degrees{ 180.0f }, Vec3{ half, 0, 0 });
		}

		// The second fighter of the Opponent mode: a stage of this class in the opponent's role, with her doll and weapon, its AI always on and its random choices seeded apart from hers.
		// It is made after her doll, whose model it shares, and placed facing her before it is activated, so it settles into its stance where it stands
		bool apparelToOpponent = false;

		bool ApparelGoesToOpponent() const
		{
			return apparelToOpponent && !host;
		}

		void RememberOpponentCostume()
		{
			if (host || !opponent) return;
			opponentTights = opponent->tightsSettings;
			opponentBodywear = opponent->bodywearSettings;
			opponentShowTights = opponent->showTights;
			opponentShowBodywear = opponent->showBodywear;
			opponentShirt = opponent->shirtSettings;
			opponentTrousers = opponent->trousersSettings;
			opponentSoles = opponent->solesSettings;
			opponentArmour = opponent->armourSettings;
			opponentShowShirt = opponent->showShirt;
			opponentShowTrousers = opponent->showTrousers;
			opponentShowSoles = opponent->showSoles;
		}

		void CreateOpponent()
		{
			RememberOpponentCostume();
			opponent = nullptr;
			if (!hasDoll) return;

			auto* o = new WeaponStage(platform, this);
			opponent = o;
			o->config = config;
			auto& ws = o->config.weapons;
			if (ws.fighter.seed != 0) ws.fighter.seed += OPPONENT_SEED_OFFSET;
			ws.gaze.seed += OPPONENT_SEED_OFFSET;
			ws.exchange.seed += OPPONENT_SEED_OFFSET;
			o->weaponIndex = opponentWeaponIndex >= 0 ? opponentWeaponIndex : weaponIndex; // Its own weapon, once the panel has chosen one
			o->swingSpeed = swingSpeed;
			o->showVolumes = showVolumes;
			o->aggression = exchange ? exchange->Aggression() : aggression;
			o->intentionInterval = clamp(opponentIntentionInterval, 0.03f, 0.30f);
			o->intentionClock = o->intentionInterval;
			o->EnsureFighter();
			o->tightsSettings = opponentTights;
			o->bodywearSettings = opponentBodywear;
			o->showTights = opponentShowTights;
			o->showBodywear = opponentShowBodywear;
			o->shirtSettings = opponentShirt;
			o->trousersSettings = opponentTrousers;
			o->solesSettings = opponentSoles;
			o->armourSettings = opponentArmour;
			o->showShirt = opponentShowShirt;
			o->showTrousers = opponentShowTrousers;
			o->showSoles = opponentShowSoles;
			PlaceFighters();
			o->Activate();
			opponentWeaponIndex = o->weaponIndex;
			SyncSpacingForWeapons();

			if (error.length() == 0)
			{
				if (o->error.length() > 0)
				{
					char msg[1024];
					SafeFormat(msg, "Opponent: %s", o->error.c_str());
					error = msg;
				}
				else if (config.doll.targetSpotCount == 0)
				{
					error = "The doll file has no (TargetSpot ...) directives, so neither fighter has anything of the other to aim at";
				}
			}
		}

		// Her bodies in the scene: the doll, the weapon and, when shown, the volumes
		// Whether the first person view is through this fighter's eyes
		bool IsFirstPersonViewed() const
		{
			int32 view = host ? host->fpView : fpView;
			if (view == 1) return host == nullptr;
			if (view == 2) return host != nullptr;
			return false;
		}

		void AddFighterBodies()
		{
			auto& sb = platform.graphics.scene.Builder();
			bool hideHead = IsFirstPersonViewed();
			if (hasDoll)
			{
				sb.AddDynamicObject(bodyId);
				for (int32 i = 0; i < appendageEntityCount; i++)
				{
					if ((customHairActive || appliedHairCount > 0) && appendageIsHair[i]) continue;
					bool replacedByApplied = false;
					for (int32 a = 0; a < appliedHairCount; a++)
					{
						if (appliedHairSources[a] == i) replacedByApplied = true;
					}
					if (replacedByApplied) continue;
					if (hideHead && (appendageIsHair[i] || appendageIsFace[i])) continue; // First person: her face, eyes, lashes and hair are not drawn
					sb.AddDynamicObject(appendageIds[i]);
				}
				if (customHairActive && customHairEntityId && !hideHead)
				{
					sb.AddDynamicObject(customHairEntityId);
				}
				if (!hideHead)
				{
					for (int32 i = 0; i < appliedHairCount; i++)
					{
						if (appliedHairIds[i]) sb.AddDynamicObject(appliedHairIds[i]);
					}
				}
				// The garments the doll dresser shows: the shirt, the trousers and the soles
				if (dresserBodyGiven)
				{
					// As the stage added them before: the shirt and GPU-skinned garments (tights, bodywear, sabatons) as dynamic objects, unskinned trousers and soles as statics
					Components::ROID shirtId = dresser->ShirtEntityId();
					Components::ROID solesId = dresser->IsSolesGpuSkinned() ? dresser->SolesEntityId() : Components::ROID();
					Components::ROID tightsId = dresser->TightsEntityId();
					Components::ROID bodywearId = dresser->BodywearEntityId();
					const Apparel::IDollDresser* bodywearDresser = dresser;
					dresser->ForEachGarment([&sb, shirtId, solesId, tightsId, bodywearId, bodywearDresser](Components::ROID garmentId)
					{
						if (!garmentId) return;
						if ((shirtId && garmentId == shirtId) || (solesId && garmentId == solesId) || (tightsId && garmentId == tightsId) || (bodywearId && bodywearDresser->IsBodywearEntity(garmentId))) sb.AddDynamicObject(garmentId);
						else sb.AddStatics(garmentId);
					});
				}
				if (!host && showTrousers && trousers->LinkDebugEntityId())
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
			if (weaponId && HeldWeapon()) sb.AddDynamicObject(weaponId);
			if (showVolumes && volumesId) sb.AddDynamicObject(volumesId);
		}

		// One frame of her, the stage's own fighter or its opponent: her eyes pick a spot of her target, the AI decides, the footwork moves and she is posed
		void BuildIntentionText(char (&out)[128]) const
		{
			if (isDead)
			{
				SafeFormat(out, "Down (dead)");
				return;
			}
			if (isHitRagdoll)
			{
				SafeFormat(out, "Hit (ragdoll)");
				return;
			}
			if (isRagdollWalking)
			{
				SafeFormat(out, "Recover (step back)");
				return;
			}
			if (isRagdollRising)
			{
				if (ragdollGetUp.isActive)
				{
					if (ragdollGetUp.elapsed < RAGDOLL_GETUP_GATHER_SECONDS)
						SafeFormat(out, "Recover (gather legs)");
					else if (ragdollGetUp.elapsed < RAGDOLL_GETUP_GATHER_SECONDS + RAGDOLL_GETUP_ARM_LIFT_SECONDS)
						SafeFormat(out, "Recover (arm lift)");
					else
						SafeFormat(out, "Recover (stand up)");
				}
				else
				{
					SafeFormat(out, "Recover (rise to guard)");
				}
				return;
			}
			if (!IsAIOn())
			{
				SafeFormat(out, "Manual control");
				return;
			}
			if (host && host->isDead)
			{
				SafeFormat(out, "Hold guard (opponent down)");
				return;
			}
			if (strafeState.isActive)
			{
				if (strafeState.isSportBack)
				{
					SafeFormat(out, "Sport (step back)");
				}
				else if (strafeState.isEvade)
				{
					SafeFormat(out, "%s", strafeState.isEvadeBack ? "Evade (back)" : "Evade (side)");
				}
				else
				{
					SafeFormat(out, "%s", strafeState.dirSign >= 0 ? "Strafe (left)" : "Strafe (right)");
				}
				return;
			}
			if (reactiveDefence.phase == EReactiveDefencePhase::Parrying)
			{
				SafeFormat(out, "%s", ReactiveDefenceLabel(reactiveDefence.option));
				return;
			}
			if (reactiveDefence.phase == EReactiveDefencePhase::Binding)
			{
				SafeFormat(out, "%s", ReactiveDefenceLabel(reactiveDefence.option));
				return;
			}
			if (reactiveDefence.phase == EReactiveDefencePhase::Reacting)
			{
				SafeFormat(out, "Guard (reacting)");
				return;
			}
			if (reactiveDefence.phase == EReactiveDefencePhase::Returning)
			{
				SafeFormat(out, "Return to guard");
				return;
			}
			if (reactiveDefence.phase == EReactiveDefencePhase::Failed || reactiveDefence.failDisplayRemaining > 0.0f)
			{
				SafeFormat(out, "Parry failed");
				return;
			}
			if (sportState.phase != ESportPhase::None)
			{
				SafeFormat(out, "%s", sportState.gestureActive ? "Sport (gesture)" : (sportState.phase == ESportPhase::BackingOff ? "Sport (step back)" : "Sport (hold)"));
				return;
			}
			if (tauntState.isActive && tauntState.weight > 0.08f)
			{
				SafeFormat(out, "%s", TauntLabel(tauntState.type));
				return;
			}
			if (isWithdrawing)
			{
				SafeFormat(out, "Withdraw (retreat)");
				return;
			}
			if (isAttacking)
			{
				auto* sw = Swing();
				cstr swingName = isCrosspieceJab ? "Crosspiece Jab" : ((sw && sw->name.length() > 0) ? sw->name.c_str() : "attack");
				Combat::VulnerableSpot spot;
				auto* target = Target();
				cstr spotName = (target && target->TryGetSpot(attackSpot, OUT spot)) ? Combat::VulnerableSpotName(spot.spot) : "target";
				if (isAttackLaunched || isSwinging)
				{
					SafeFormat(out, "%s: %s -> %s", isRiposte ? "Riposte" : "Strike", swingName, spotName);
				}
				else
				{
					cstr action = "Approach";
					switch (approachPhase)
					{
					case Combat::EApproachPhase::Charging:       action = "Charge"; break;
					case Combat::EApproachPhase::StoppingCharge: action = "Brake"; break;
					case Combat::EApproachPhase::Planting:       action = "Plant"; break;
					case Combat::EApproachPhase::Ready:          action = "Ready"; break;
					default: break;
					}
					SafeFormat(out, "%s: %s -> %s", action, swingName, spotName);
				}
				return;
			}
			if (isGuardTransition)
			{
				auto* g = Guard();
				SafeFormat(out, "Guard -> %s", (g && g->name.length() > 0) ? g->name.c_str() : "stance");
				return;
			}
			if (exchange && Target() && exchangeCommand.mayStartAttack)
			{
				if (profileCount <= 0) SafeFormat(out, "Attack blocked (no profiles)");
				else if (!canSwitchIntention) SafeFormat(out, "Attack queued (AI dt wait)");
				else if (footwork && footwork->IsBusy() && !exchangeCommand.isRiposte) SafeFormat(out, "Attack blocked (feet busy)");
				else if (isSwinging) SafeFormat(out, "Attack blocked (swinging)");
				else SafeFormat(out, "Seek opening");
				return;
			}
			if (footwork && footwork->IsBusy())
			{
				SafeFormat(out, "Footwork: %s", FighterMoveName(lastMove));
				return;
			}
			if (lastMove == EFighterMove::ChangeGuard)
			{
				auto* g = Guard();
				SafeFormat(out, "Guard: %s", (g && g->name.length() > 0) ? g->name.c_str() : "stance");
				return;
			}
			if (lastMove == EFighterMove::SwitchFootwork && footwork)
			{
				SafeFormat(out, "Footwork: %s", FootworkSetName(footwork->Footwork()));
				return;
			}
			if (exchange && exchange->Phase() == Combat::EExchangePhase::Waiting)
			{
				SafeFormat(out, "Wait in guard");
				return;
			}
			SafeFormat(out, "Hold guard");
		}

		void RecordIntention()
		{
			char next[128] = "";
			BuildIntentionText(next);
			if (!Eq(next, currentIntention))
			{
				SafeFormat(currentIntention, "%s", next);
				SafeFormat(bubbleIntention, "%s", next);
				hasBubbleIntention = true;
				bubbleFlash = 1.0f;
			}
		}

		void ClearPhysicalCombatState()
		{
			ResetSweepHistory();
			if (walker) walker->Stop();
			isHitRagdoll = false;
			hitRagdollRemaining = 0.0f;
			hitRagdollElapsed = 0.0f;
			hitRagdollMainHand = -1;
			hitRagdollHandBone = -1;
			hitRagdollWeaponLocal = Matrix4x4::Identity();
			hitRagdollStartPelvis = Vec3{ 0, 0, 0 };
			hitRagdollImpulseDir = Vec3{ 0, 0, 0 };
			hitRagdollImpulseMag = 0.0f;
			isRagdollWalking = false;
			ragdollWalkElapsed = 0.0f;
			ragdollWalkDuration = 0.0f;
			ragdollWalkSpeed = 0.0f;
			ragdollThrowDirFacing = Vec3{ -1, 0, 0 };
			ragdollThrowDirWorld = Vec3{ -1, 0, 0 };
			ragdollRecoverFrom.clear();
			ragdollRecoverWeight = 0.0f;
			ragdollRecoverDuration = RAGDOLL_HANDOFF_BLEND_SECONDS;
			ragdollCaptureModelToWorld = Matrix4x4::Identity();
			ragdollRecoverStartBodyToWorld = Matrix4x4::Identity();
			hasRagdollRecoverStart = false;
			hasRagdollCaptureWeapon = false;
			isRagdollRising = false;
			ragdollRiseElapsed = 0.0f;
			ragdollGetUp = RagdollGetUpState();
			isRagdollGuardHandoff = false;
			ragdollGuardHandoffFresh = false;
			isInCounterAttackWindow = false;
			counterAttackWindowRemaining = 0.0f;
			weaponRecoilOffset = Vec3{ 0, 0, 0 };
			weaponRecoilVelocity = Vec3{ 0, 0, 0 };
			hasUnarmedTipWorld = false;
			unarmedTipDt = 0.0f;
			pendingHitRagdoll = PendingHitRagdoll();
			strafeState = StrafeState();
			tauntState = TauntState();
			sportState = SportState();
			reactiveDefence = ReactiveDefenceState();
		}

		void NoteBodyAfterStep()
		{
			poseLogBodyAfterStep = Matrix4x4::Identity();
			if (auto body = API::ForIBodyComponent::Get(bodyId))
			{
				poseLogBodyAfterStep = body->Model();
			}
		}

		void StepFighter(float dt)
		{
			poseLogPath = (int32)ECombatPosePath::None;
			poseLogSolveCount = 0;
			poseLogIKClearCount = 0;
			poseLogBlendApplyCount = 0;
			poseLogBlendSkipCount = 0;
			poseLogStrikeRepose = false;
			poseLogStrafeFinished = false;
			poseLogHandTargetValid[0] = false;
			poseLogHandTargetValid[1] = false;
			poseLogElbowPole[0] = Vec3{ 0.0f, 0.0f, 0.0f };
			poseLogElbowPole[1] = Vec3{ 0.0f, 0.0f, 0.0f };
			for (int32 i = 0; i < 2; i++)
			{
				poseLogBustPenUpper[i] = 0.0f;
				poseLogBustPenFore[i] = 0.0f;
				poseLogBustFlare[i] = 0.0f;
				poseLogBustPenUpperAfter[i] = 0.0f;
			}
			poseLogStagesValid[0] = false;
			poseLogStagesValid[1] = false;
			poseLogGripClamp = false;
			poseLogSpreadPull = 0.0f;
			poseLogBodyAfterStep = Matrix4x4::Identity();

			UpdateTargetView();
			if (isDead)
			{
				poseLogPath = (int32)ECombatPosePath::Dead;
				StepDead(dt);
				UpdateDresser(dt);
				RecordIntention();
				NoteBodyAfterStep();
				return;
			}
			if (isHitRagdoll)
			{
				poseLogPath = (int32)ECombatPosePath::HitRagdoll;
				StepHitRagdoll(dt);
				if (isHitRagdoll || isRagdollWalking || isRagdollRising)
				{
					UpdateDresser(dt);
					RecordIntention();
					NoteBodyAfterStep();
					return;
				}
			}
			if (isRagdollWalking)
			{
				poseLogPath = (int32)ECombatPosePath::RagdollWalk;
				StepRagdollWalk(dt);
				if (isRagdollWalking)
				{
					UpdateDresser(dt);
					RecordIntention();
					NoteBodyAfterStep();
					return;
				}
			}
			if (isRagdollRising)
			{
				poseLogPath = (int32)ECombatPosePath::RagdollRise;
				StepRagdollRise(dt);
				if (isRagdollRising || isRagdollWalking)
				{
					UpdateDresser(dt);
					RecordIntention();
					NoteBodyAfterStep();
					return;
				}
			}
			// While the victor walks back, the strafe runs instead of AdvanceFighter, so her sportsmanship is kept up to date here
			if (strafeState.isActive && strafeState.isSportBack) AdvanceSportsmanship(dt);

			bool beganStepStrafing = strafeState.isActive;
			if (strafeState.isActive)
			{
				poseLogPath = (int32)ECombatPosePath::Strafe;
				StepStrafe(dt);
				if (strafeState.isActive)
				{
					UpdateDresser(dt);
					RecordIntention();
					NoteBodyAfterStep();
					return;
				}
				poseLogStrafeFinished = beganStepStrafing;
			}
			if (isInCounterAttackWindow)
			{
				counterAttackWindowRemaining -= dt;
				if (counterAttackWindowRemaining <= 0.0f)
				{
					isInCounterAttackWindow = false;
					counterAttackWindowRemaining = 0.0f;
					if (isSwinging && !isStrikeResolved)
					{
						ForceIntoGuard(false);
					}
				}
			}
			auto* target = Target();
			// Every interval her eyes pick a spot, perhaps the same, perhaps the one she attacks, and hold on its live position
			if (target && gaze) gazeSpot = gaze->Advance(dt, *target, isAttacking ? attackSpot : Combat::TargetSpotIndex::Invalid());
			if (!host) AdvanceDummySpotFlash(dt);
			if (hasDoll)
			{
				poseLogPath = (int32)(poseLogStrafeFinished ? ECombatPosePath::StrafeThenGuard : ECombatPosePath::Guard);
				AdvanceFighter(dt);
				PoseAt(dt);
				if (isRagdollGuardHandoff)
				{
					BlendRecoveryIntoGuard(ragdollGuardHandoffFresh ? 0.0f : dt);
					ragdollGuardHandoffFresh = false;
					RememberUnarmedGuardHands(); // The hands as the recovery blend drew them, so the guard resumes from there
				}
				UpdateDresser(dt);
				RecordIntention();
			}
			NoteBodyAfterStep();
		}

		// Her head turns slightly after her eyes by the rig's look-at, on the head chain of the doll file. The eyes of the Body, if the doll file puts them there, are found here; those of a appendage in CreateDoll
		void ConfigureGaze(ArrayInternal<Geometry::Bone> bones)
		{
			auto& g = config.doll.gaze;
			hasHeadChain = false;
			headBone = -1;
			if (!g.isDefined) return;

			if (g.eyesOf.length() == 0 && g.eyes.length() > 0)
			{
				try
				{
					eyeCount = ParseBoneNames(g.eyes.c_str(), bones, eyeBones, 2, "(Gaze (Eyes ...))");
					eyeAppendage = eyeCount > 0 ? -1 : -2;
				}
				catch (IException& ex)
				{
					eyeCount = 0;
					eyeAppendage = -2;
					error = ex.Message();
				}
			}

			if (g.headChain.length() > 0)
			{
				try
				{
					rig->LookAt().SetLookAtBones(g.headChain.c_str(), "");
					IK::LookAtSettings look = rig->LookAt().GetLookAtSettings();
					look.yawLimit = g.headYawLimit.degrees;
					look.pitchUpLimit = g.headPitchUpLimit.degrees;
					look.pitchDownLimit = g.headPitchDownLimit.degrees;
					look.turnRate = g.headTurnRate;
					rig->LookAt().SetLookAtSettings(look);
					HString last = LastBoneOf(g.headChain.c_str());
					{
						char first[64] = "";
						cstr chain = g.headChain.c_str();
						int32 n = 0;
						while (chain[n] && chain[n] != ' ' && n < 63) { first[n] = chain[n]; n++; }
						first[n] = 0;
						neckRootBone = FindBoneIndex(bones, first);
					}
					headBone = FindBoneIndex(bones, last.c_str());
					hasHeadChain = headBone >= 0;
				}
				catch (IException& ex)
				{
					char msg[512];
					SafeFormat(msg, "(Gaze (HeadChain %s)): %s", g.headChain.c_str(), ex.Message());
					error = msg;
				}
			}
		}

		// The live position of the spot her eyes are on: the spot, not where it was, so the eyes keep their lock as the dummy bobs and turns
		bool TryGetGazePoint(Vec3& point) const
		{
			auto* target = Target();
			if (!target || !gazeSpot) return false;
			Combat::VulnerableSpot spot;
			if (!target->TryGetSpot(gazeSpot, OUT spot)) return false;
			point = spot.worldPosition;
			return true;
		}

		// The head looks at a point turned from her facing by only a share of the gaze beyond the threshold the eyes take alone, so it turns slightly, and only when it must
		void AimHead(const Skinning::ISkeletonPose& pose, cr_m4x4 model, float lookWeight = 1.0f)
		{
			if (!hasHeadChain) return;
			if (lookWeight <= 1.0e-4f)
			{
				rig->LookAt().ClearLookAt();
				return;
			}
			Vec3 target{ 0, 0, 0 };
			if (!TryGetGazePoint(target))
			{
				rig->LookAt().ClearLookAt();
				return;
			}

			auto& g = config.doll.gaze;
			Vec3 head = (model * pose.GetBoneWorld(headBone)).GetPosition();
			Vec3 forward{ 1, 0, 0 }; // Facing space: x ahead, towards the dummy
			Vec3 up{ 0, 0, 1 };
			Radians yaw{ 0 };
			Radians pitch{ 0 };
			Maths::Kinematics::GetYawPitchInFrame(target - head, forward, up, OUT yaw, OUT pitch);

			Radians threshold = g.headThreshold;
			auto share = [&g, &threshold](float angle, Radians limit)
			{
				float beyond = max(0.0f, fabsf(angle) - threshold.radians) * g.headShare;
				return copysignf(min(beyond, limit.radians), angle);
			};
			Radians headYaw{ share(yaw.radians, g.headYawLimit) };
			Radians headPitch{ share(pitch.radians, pitch.radians > 0 ? Radians(g.headPitchUpLimit) : Radians(g.headPitchDownLimit)) };
			Vec3 look = head + Maths::Kinematics::GetDirectionInFrame(headYaw, headPitch, forward, up) * 2.0f;
			rig->LookAt().SetLookAt(look, clamp(lookWeight, 0.0f, 1.0f));
		}

		// Each eye turns from its head's forward to the spot, quickly, a saccade, and is held on it as the spot moves, within the eyes' limits. The eyes look along ModelForward at the bind pose
		void AimEyes(Skinning::ISkeletonPose& eyePose, cr_m4x4 model, float dt)
		{
			if (eyeCount <= 0) return;
			Vec3 worldTarget{ 0, 0, 0 };
			bool hasTarget = TryGetGazePoint(worldTarget);
			auto& g = config.doll.gaze;
			Vec3 target = TransformPosition(InvertMatrix(model), worldTarget);
			Vec3 modelForward = NormalizeOr(config.doll.modelForward, Vec3{ 1, 0, 0 });
			for (int32 i = 0; i < eyeCount; i++)
			{
				int32 bone = eyeBones[i];
				Matrix4x4 world = eyePose.GetBoneWorld(bone);
				Matrix4x4 skin = eyePose.GetSkinMatrix(bone);
				Vec3 forward = NormalizeOr(TransformDirection(skin, modelForward), modelForward);
				Vec3 rawUp = TransformDirection(skin, Vec3{ 0, 0, 1 });
				Vec3 up = NormalizeOr(rawUp - forward * Dot(rawUp, forward), Vec3{ 0, 0, 1 });

				Radians yaw{ 0 };
				Radians pitch{ 0 };
				if (hasTarget)
				{
					Maths::Kinematics::GetYawPitchInFrame(target - world.GetPosition(), forward, up, OUT yaw, OUT pitch);
				}
				Radians maxYaw = g.maxEyeYaw;
				Radians maxPitch = g.maxEyePitch;
				float goalYaw = clamp(yaw.radians, -maxYaw.radians, maxYaw.radians);
				float goalPitch = clamp(pitch.radians, -maxPitch.radians, maxPitch.radians);
				eyeYaws[i] = Maths::Smoothing::EaseTowards(eyeYaws[i], goalYaw, g.saccadeRate, dt);
				eyePitches[i] = Maths::Smoothing::EaseTowards(eyePitches[i], goalPitch, g.saccadeRate, dt);

				Vec3 look = Maths::Kinematics::GetDirectionInFrame(Radians{ eyeYaws[i] }, Radians{ eyePitches[i] }, forward, up);
				Vec3 axis = Cross(forward, look);
				float sine = Length(axis);
				if (sine < 1.0e-6f) continue;
				float angle = atan2f(sine, Dot(forward, look));
				TurnBone(eyePose, bone, world, axis * (1.0f / sine), angle);
			}
		}

		void ConfigureRig(ArrayInternal<Geometry::Bone> bones)
		{
			auto& doll = config.doll;
			auto& weaponRig = doll.weaponRig;

			rig->SetModelForward(doll.modelForward);

			IK::HandSettings hands = rig->Limbs().GetHandSettings();
			hands.limbBlendRate = 0;   // The targets are eased here, so the limbs take them at once
			hands.gripBlendRate = 10.0f;
			hands.maxWristSwing = 35.0f;   // The wrist bends no more than this from its neutral; the forearm roll takes the rest, so a grip does not fold the wrist
			rig->Limbs().SetHandSettings(hands);

			if (doll.spine.length() > 0)
			{
				rig->Spine().SetLeanSpine(doll.spine.c_str());
			}

			ConfigureGaze(bones);

			cstr arms[2] = { doll.leftArm.c_str(), doll.rightArm.c_str() };
			cstr legs[2] = { doll.leftLeg.c_str(), doll.rightLeg.c_str() };
			auto parseChainFirstTwo = [&](cstr chainText, int32& firstIdx, int32& secondIdx)
			{
				firstIdx = -1;
				secondIdx = -1;
				cstr p = chainText;
				for (int32 token = 0; token < 2; token++)
				{
					while (*p == ' ' || *p == ',') p++;
					if (!*p) break;
					char tok[128] = { 0 };
					size_t n = 0;
					while (p[n] && p[n] != ' ' && p[n] != ',' && n < sizeof(tok) - 1) { tok[n] = p[n]; n++; }
					int32 idx = FindBoneIndex(bones, tok);
					if (token == 0) firstIdx = idx;
					else secondIdx = idx;
					p += n;
				}
			};

			for (int32 i = 0; i < 2; i++)
			{
				HString hand = LastBoneOf(arms[i]);
				handBones[i] = FindBoneIndex(bones, hand.c_str());
				parseChainFirstTwo(arms[i], shoulderBones[i], elbowBones[i]);
			}
			pecBones[0] = FindBoneIndex(bones, "clavicle_pec_l");
			pecBones[1] = FindBoneIndex(bones, "clavicle_pec_r");
			bustSpineBone = FindBoneIndex(bones, "spine_05");
			for (int32 i = 0; i < 2; i++)
			{

				HString foot = LastBoneOf(legs[i]);
				footBones[i] = FindBoneIndex(bones, foot.c_str());
				parseChainFirstTwo(legs[i], hipBones[i], kneeBones[i]);
				armLengths[i] = 0.58f;
				legLengths[i] = 0.85f;
				footBallForward[i] = 0.0f;
				footAnkleZ[i] = 0.0f;
				// ConfigureRig runs before hasDoll becomes true, so read the skeleton component directly rather than through BodyPose()
				auto bodySkeleton = API::ForISkeletonComponent::Get(bodyId);
				if (auto* bodyPose = bodySkeleton ? bodySkeleton->DollPose() : nullptr; bodyPose && footBones[i] >= 0 && footBones[i] < bodyPose->BoneCount())
				{
					if (shoulderBones[i] >= 0 && elbowBones[i] >= 0 && handBones[i] >= 0 && shoulderBones[i] < bodyPose->BoneCount() && elbowBones[i] < bodyPose->BoneCount() && handBones[i] < bodyPose->BoneCount())
					{
						float len = Length(bodyPose->BindOrigin(elbowBones[i]) - bodyPose->BindOrigin(shoulderBones[i])) + Length(bodyPose->BindOrigin(handBones[i]) - bodyPose->BindOrigin(elbowBones[i]));
						if (len > 0.15f) armLengths[i] = len;
					}
					if (hipBones[i] >= 0 && kneeBones[i] >= 0 && hipBones[i] < bodyPose->BoneCount() && kneeBones[i] < bodyPose->BoneCount())
					{
						float len = Length(bodyPose->BindOrigin(kneeBones[i]) - bodyPose->BindOrigin(hipBones[i])) + Length(bodyPose->BindOrigin(footBones[i]) - bodyPose->BindOrigin(kneeBones[i]));
						if (len > 0.25f) legLengths[i] = len;
					}
					hasShoulderBind[i] = false;
					if (shoulderBones[i] >= 0 && shoulderBones[i] < bodyPose->BoneCount())
					{
						// The bind pose turned so that she faces +x, as facing space is
						Matrix4x4 toFacing = Maths::GetHeadingMatrix(doll.modelForward, Degrees{ 0 }, Vec3{ 0, 0, 0 });
						Vec3 shoulderFacing{ 0, 0, 0 };
						TransformDirection(toFacing, bodyPose->BindOrigin(shoulderBones[i]), shoulderFacing);
						shoulderBind[i] = shoulderFacing;
						hasShoulderBind[i] = true;
					}
					Vec3 ankleBind = bodyPose->BindOrigin(footBones[i]);
					footAnkleZ[i] = max(0.0f, ankleBind.z);
					float furthest = 0.0f;
					int32 ballBone = -1;
					Vec3 ballBind{ 0, 0, 0 };
					for (size_t bi = (size_t)footBones[i] + 1; bi < bones.nElements; bi++)
					{
						if (bones.data[bi].parentBoneId == footBones[i])
						{
							Vec3 cPos = bodyPose->BindOrigin((int32)bi);
							float dx = cPos.x - ankleBind.x;
							float dy = cPos.y - ankleBind.y;
							float distSq = dx * dx + dy * dy;
							if (distSq > furthest)
							{
								furthest = distSq;
								ballBone = (int32)bi;
								ballBind = cPos;
							}
						}
					}
					if (ballBone >= 0)
					{
						Matrix4x4 heading0 = Maths::GetHeadingMatrix(doll.modelForward, Degrees{ 0 }, Vec3{ 0, 0, 0 });
						Vec3 ballOffset{ 0, 0, 0 };
						TransformDirection(heading0, ballBind - ankleBind, ballOffset);
						footBallForward[i] = max(0.0f, ballOffset.x);
					}
				}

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
						rig->Reach().SetLimbReachBones(arms[i], h.clavicle.c_str());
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

			LoadLowKickKeyframe(bones);
			LoadRoundhouseKeyframes(bones);
			LoadHighKickKeyframe(bones);
			LoadJabFinalPose(bones);
			pelvisBone = FindBoneIndex(bones, LastBoneOf(doll.pelvis.c_str()).c_str());
			getUpSpineBones.clear();
			if (doll.spine.length() > 0)
			{
				cstr p = doll.spine.c_str();
				while (*p)
				{
					while (*p == ' ' || *p == ',') p++;
					if (!*p) break;
					char tok[128] = { 0 };
					size_t n = 0;
					while (p[n] && p[n] != ' ' && p[n] != ',' && n < sizeof(tok) - 1) { tok[n] = p[n]; n++; }
					int32 idx = FindBoneIndex(bones, tok);
					if (idx >= 0 && idx != pelvisBone)
					{
						getUpSpineBones.push_back(idx);
					}
					p += n;
				}
			}
			CollectVariationBones(bones);
		}

		void LoadLowKickKeyframe(ArrayInternal<Geometry::Bone> bones)
		{
			LoadAuthoredKickPose(bones, LOW_KICK_POSE_NAME, hasLowKickPose, lowKickVariants);
		}

		void LoadHighKickKeyframe(ArrayInternal<Geometry::Bone> bones)
		{
			LoadAuthoredKickPose(bones, HIGH_KICK_POSE_NAME, hasHighKickPose, highKickVariants);
		}

		void LoadRoundhouseKeyframes(ArrayInternal<Geometry::Bone> bones)
		{
			bool hasPrep = false;
			bool hasMid = false;
			bool hasFinal = false;
			LoadAuthoredKickPose(bones, ROUNDHOUSE_PREP_POSE_NAME, hasPrep, roundhousePrepVariants);
			LoadAuthoredKickPose(bones, ROUNDHOUSE_MID_POSE_NAME, hasMid, roundhouseMidVariants);
			LoadAuthoredKickPose(bones, ROUNDHOUSE_FINAL_POSE_NAME, hasFinal, roundhouseFinalVariants);
			hasRoundhousePoses = hasPrep && hasFinal;
			hasRoundhouseMidPose = hasRoundhousePoses && hasMid;
		}

		// Loads a saved full-body kick pose from user-pose.sexml the way the Low_kick contact pose is loaded: the limb bones become IK targets
		// (ankle, knee pole, foot orientation, hand, elbow pole, hand orientation) and the other bones keep their saved rotations. One variant per combat kicking leg, mirrored when that leg is not the authored kicking leg
		void LoadAuthoredKickPose(ArrayInternal<Geometry::Bone> bones, cstr wantedPoseName, bool& hasPose, LowKickKeyframeVariant* variants)
		{
			hasPose = false;
			int32 authoredLeg = 1; // 0 = left, 1 = right: the raised foot of the saved frame
			variants[0] = LowKickKeyframeVariant();
			variants[1] = LowKickKeyframeVariant();

			auto bodySkeleton = API::ForISkeletonComponent::Get(bodyId);
			auto* bodyPose = bodySkeleton ? bodySkeleton->DollPose() : nullptr;
			if (!bodyPose || !rig) return;

			struct SavedBoneAngle
			{
				HString boneName;
				float pitchDeg = 0.0f;
				float yawDeg = 0.0f;
				float rollDeg = 0.0f;
			};
			std::vector<SavedBoneAngle> savedBones;

			try
			{
				WideFilePath sysPath;
				platform.os.installation.ConvertPingPathToSysPath(USER_POSE_PING, OUT sysPath);
				if (!IO::IsFileExistant(sysPath))
				{
					return;
				}

				OS::LoadSXMLBySysPath(sysPath, [&savedBones, wantedPoseName](const Rococo::Sex::SEXML::ISEXMLDirectiveList& top)
				{
					for (size_t i = 0; i < top.NumberOfDirectives(); i++)
					{
						auto& root = top[i];
						if (!EqI(root.FQName(), "UserPoses")) continue;

						for (size_t p = 0; p < root.NumberOfChildren(); p++)
						{
							auto& pd = root.GetChild(p);
							if (!EqI(pd.FQName(), "Pose")) continue;
							const auto* nameAttr = pd.FindAttributeByName("Name");
							if (!nameAttr) continue;
							HString poseName = TrimPoseString(Rococo::Sex::SEXML::AsString(nameAttr->Value()).c_str());
							if (!EqI(poseName.c_str(), wantedPoseName)) continue;

							savedBones.clear();
							for (size_t c = 0; c < pd.NumberOfChildren(); c++)
							{
								auto& bd = pd.GetChild(c);
								if (!EqI(bd.FQName(), "Bone")) continue;
								const auto* bnAttr = bd.FindAttributeByName("Name");
								if (!bnAttr) continue;
								SavedBoneAngle ba;
								ba.boneName = TrimPoseString(Rococo::Sex::SEXML::AsString(bnAttr->Value()).c_str());
								if (ba.boneName.length() == 0) continue;
								ba.pitchDeg = ParsePoseFloatAttr(bd, "Pitch", 0.0f);
								ba.yawDeg = ParsePoseFloatAttr(bd, "Yaw", 0.0f);
								ba.rollDeg = ParsePoseFloatAttr(bd, "Roll", 0.0f);
								savedBones.push_back(ba);
							}
							break;
						}
					}
				});
			}
			catch (IException&)
			{
				return;
			}

			if (savedBones.empty()) return;

			int32 nBones = bodyPose->BoneCount();
			Vec3 fwd = NormalizeOr(config.doll.modelForward, Vec3{ 1, 0, 0 });
			Vec3 up{ 0.0f, 0.0f, 1.0f };
			Vec3 pitchAxis = NormalizeOr(Cross(fwd, up), Vec3{ 0, -1, 0 });

			// Model-agnostic left/right mirror map by bind-origin reflection across the (fwd, up) midline plane
			float midSide = 0.0f;
			if (hipBones[0] >= 0 && hipBones[0] < nBones && hipBones[1] >= 0 && hipBones[1] < nBones)
			{
				midSide = 0.5f * (Dot(bodyPose->BindOrigin(hipBones[0]), pitchAxis) + Dot(bodyPose->BindOrigin(hipBones[1]), pitchAxis));
			}
			std::vector<int32> mirrorMap((size_t)nBones, -1);
			for (int32 i = 0; i < nBones; i++)
			{
				Vec3 p = bodyPose->BindOrigin(i);
				float side = Dot(p, pitchAxis) - midSide;
				if (fabsf(side) < 0.004f)
				{
					mirrorMap[(size_t)i] = i;
					continue;
				}
				Vec3 pMir = p - pitchAxis * (2.0f * side);
				int32 best = i;
				float bestDist = 0.025f;
				for (int32 j = 0; j < nBones; j++)
				{
					if (j == i) continue;
					float d = Length(bodyPose->BindOrigin(j) - pMir);
					if (d < bestDist)
					{
						bestDist = d;
						best = j;
					}
				}
				mirrorMap[(size_t)i] = best;
			}

			auto isLimbOrFingerBone = [&](int32 bi) -> bool
			{
				for (int32 side = 0; side < 2; side++)
				{
					if (bi == hipBones[side] || bi == kneeBones[side] || bi == footBones[side]) return true;
					if (bi == shoulderBones[side] || bi == elbowBones[side] || bi == handBones[side]) return true;
				}
				int32 cur = bodyPose->Parent(bi);
				while (cur >= 0)
				{
					if (cur == handBones[0] || cur == handBones[1]) return true;
					cur = bodyPose->Parent(cur);
				}
				return false;
			};

			auto applySavedBones = [&](bool mirror, std::vector<AuthoredBoneRotation>* outNonLimb, int32 kickLegIdx, LowKickKeyframeVariant* outKickLeg)
			{
				bodyPose->ResetPose();
				bodyPose->ClearIKCorrections();
				poseLogIKClearCount++;
				if (outNonLimb) outNonLimb->clear();
				if (outKickLeg)
				{
					Quat idQ;
					Matrix4x4::GetRotationQuat(Matrix4x4::Identity(), idQ);
					outKickLeg->kickHipRotation = idQ;
					outKickLeg->kickKneeRotation = idQ;
					outKickLeg->kickFootRotation = idQ;
					outKickLeg->hasKickLegRotations = (kickLegIdx >= 0 && kickLegIdx < 2 && hipBones[kickLegIdx] >= 0 && kneeBones[kickLegIdx] >= 0 && footBones[kickLegIdx] >= 0);
				}

				PoseLocalAxes localAxes = DetectPoseLocalAxes(*bodyPose, config.doll.modelForward);
				for (const auto& ba : savedBones)
				{
					int32 srcBi = FindBoneIndex(bones, ba.boneName.c_str());
					if (srcBi < 0 || srcBi >= nBones) continue;

					int32 bi = mirror ? mirrorMap[(size_t)srcBi] : srcBi;
					if (bi < 0 || bi >= nBones) continue;

					if (fabsf(ba.pitchDeg) < 1.0e-4f && fabsf(ba.yawDeg) < 1.0e-4f && fabsf(ba.rollDeg) < 1.0e-4f)
					{
						continue;
					}

					Matrix4x4 rLocal = ComposeLocalBoneRotation(localAxes, ba.pitchDeg, ba.yawDeg, ba.rollDeg);
					if (mirror)
					{
						rLocal = MirrorLocalBoneRotation(*bodyPose, srcBi, bi, rLocal, pitchAxis);
					}
					bodyPose->SetRotation(bi, rLocal);

					if (outKickLeg && outKickLeg->hasKickLegRotations)
					{
						if (bi == hipBones[kickLegIdx]) Matrix4x4::GetRotationQuat(rLocal, outKickLeg->kickHipRotation);
						else if (bi == kneeBones[kickLegIdx]) Matrix4x4::GetRotationQuat(rLocal, outKickLeg->kickKneeRotation);
						else if (bi == footBones[kickLegIdx]) Matrix4x4::GetRotationQuat(rLocal, outKickLeg->kickFootRotation);
					}

					if (outNonLimb && !isLimbOrFingerBone(bi))
					{
						AuthoredBoneRotation abr;
						abr.bone = bi;
						Matrix4x4::GetRotationQuat(rLocal, abr.localRotation);
						outNonLimb->push_back(abr);
					}
				}
			};

			// Detect which leg is kicking in the authored pose: the raised foot
			applySavedBones(false, nullptr, -1, nullptr);
			float footZ0 = bodyPose->GetBoneWorld(footBones[0]).GetPosition().z;
			float footZ1 = bodyPose->GetBoneWorld(footBones[1]).GetPosition().z;
			authoredLeg = (footZ1 >= footZ0) ? 1 : 0;

			cstr legNames[2] = { config.doll.leftLeg.c_str(), config.doll.rightLeg.c_str() };
			cstr armNames[2] = { config.doll.leftArm.c_str(), config.doll.rightArm.c_str() };
			Matrix4x4 heading0 = Maths::GetHeadingMatrix(config.doll.modelForward, Degrees{ 0 }, Vec3{ 0, 0, 0 });

			for (int32 kickIdx = 0; kickIdx < 2; kickIdx++)
			{
				bool mirror = (kickIdx != authoredLeg);
				auto& v = variants[kickIdx];
				applySavedBones(mirror, &v.nonLimbRotations, kickIdx, &v);

				for (int32 side = 0; side < 2; side++)
				{
					float sideSign = side == 0 ? 1.0f : -1.0f;
					Vec3 hipPos = (heading0 * bodyPose->GetBoneWorld(hipBones[side] >= 0 ? hipBones[side] : footBones[side])).GetPosition();
					Vec3 kneePos = (heading0 * bodyPose->GetBoneWorld(kneeBones[side] >= 0 ? kneeBones[side] : footBones[side])).GetPosition();
					Matrix4x4 footWorld = heading0 * bodyPose->GetBoneWorld(footBones[side]);
					v.anklePos[side] = footWorld.GetPosition();
					v.kneePos[side] = kneePos;
					v.kickHipPos[side] = hipPos;
					Vec3 shin = v.anklePos[side] - kneePos;
					v.kickContact[side] = v.anklePos[side] + NormalizeOr(shin, Vec3{ 1, 0, 0 }) * KICK_CONTACT_PAST_ANKLE;
					v.kneePole[side] = ComputeAuthoredLimbPole(hipPos, kneePos, v.anklePos[side], Vec3{ 0.35f, sideSign * 0.15f, 0.10f });

					Matrix4x4 legEndFrame = rig->Limbs().LimbEndFrame(legNames[side]);
					TransformDirection(footWorld, Maths::GetColumn(legEndFrame, 0), v.footFingers[side]);
					TransformDirection(footWorld, Maths::GetColumn(legEndFrame, 1), v.footPalm[side]);
					v.footFingers[side] = NormalizeOr(v.footFingers[side], Vec3{ 1, 0, 0 });
					v.footPalm[side] = NormalizeOr(v.footPalm[side], Vec3{ 0, 0, 1 });

					Vec3 shoulderPos = (heading0 * bodyPose->GetBoneWorld(shoulderBones[side] >= 0 ? shoulderBones[side] : handBones[side])).GetPosition();
					Vec3 elbowPos = (heading0 * bodyPose->GetBoneWorld(elbowBones[side] >= 0 ? elbowBones[side] : handBones[side])).GetPosition();
					Matrix4x4 handWorld = heading0 * bodyPose->GetBoneWorld(handBones[side]);
					v.handPos[side] = handWorld.GetPosition();
					v.elbowPole[side] = ComputeAuthoredLimbPole(shoulderPos, elbowPos, v.handPos[side], Vec3{ -0.10f, sideSign * 0.25f, -0.25f });

					Matrix4x4 armEndFrame = rig->Limbs().LimbEndFrame(armNames[side]);
					TransformDirection(handWorld, Maths::GetColumn(armEndFrame, 0), v.handFingers[side]);
					TransformDirection(handWorld, Maths::GetColumn(armEndFrame, 1), v.handPalm[side]);
					v.handFingers[side] = NormalizeOr(v.handFingers[side], Vec3{ 1, 0, 0 });
					v.handPalm[side] = NormalizeOr(v.handPalm[side], Vec3{ 0, 0, 1 });
				}

				v.isValid = true;
			}

			bodyPose->ResetPose();
			bodyPose->ClearIKCorrections();
			poseLogIKClearCount++;
			hasPose = variants[0].isValid && variants[1].isValid;
		}

		// Jab-Final: every saved bone's local rotation, for the jabbing arm on the left (0) or on the right (1), mirrored when the saved pose punches with the other arm
		void LoadJabFinalPose(ArrayInternal<Geometry::Bone> bones)
		{
			hasJabPose = false;
			jabVariants[0].clear();
			jabVariants[1].clear();

			auto bodySkeleton = API::ForISkeletonComponent::Get(bodyId);
			auto* bodyPose = bodySkeleton ? bodySkeleton->DollPose() : nullptr;
			if (!bodyPose) return;

			struct SavedBoneAngle
			{
				HString boneName;
				float pitchDeg = 0.0f;
				float yawDeg = 0.0f;
				float rollDeg = 0.0f;
			};
			std::vector<SavedBoneAngle> savedBones;

			try
			{
				WideFilePath sysPath;
				platform.os.installation.ConvertPingPathToSysPath(USER_POSE_PING, OUT sysPath);
				if (!IO::IsFileExistant(sysPath))
				{
					return;
				}

				OS::LoadSXMLBySysPath(sysPath, [&savedBones](const Rococo::Sex::SEXML::ISEXMLDirectiveList& top)
				{
					for (size_t i = 0; i < top.NumberOfDirectives(); i++)
					{
						auto& root = top[i];
						if (!EqI(root.FQName(), "UserPoses")) continue;

						for (size_t p = 0; p < root.NumberOfChildren(); p++)
						{
							auto& pd = root.GetChild(p);
							if (!EqI(pd.FQName(), "Pose")) continue;
							const auto* nameAttr = pd.FindAttributeByName("Name");
							if (!nameAttr) continue;
							HString poseName = TrimPoseString(Rococo::Sex::SEXML::AsString(nameAttr->Value()).c_str());
							if (!EqI(poseName.c_str(), JAB_FINAL_POSE_NAME)) continue;

							savedBones.clear();
							for (size_t c = 0; c < pd.NumberOfChildren(); c++)
							{
								auto& bd = pd.GetChild(c);
								if (!EqI(bd.FQName(), "Bone")) continue;
								const auto* bnAttr = bd.FindAttributeByName("Name");
								if (!bnAttr) continue;
								SavedBoneAngle ba;
								ba.boneName = TrimPoseString(Rococo::Sex::SEXML::AsString(bnAttr->Value()).c_str());
								if (ba.boneName.length() == 0) continue;
								ba.pitchDeg = ParsePoseFloatAttr(bd, "Pitch", 0.0f);
								ba.yawDeg = ParsePoseFloatAttr(bd, "Yaw", 0.0f);
								ba.rollDeg = ParsePoseFloatAttr(bd, "Roll", 0.0f);
								savedBones.push_back(ba);
							}
							break;
						}
					}
				});
			}
			catch (IException&)
			{
				return;
			}

			if (savedBones.empty()) return;

			int32 nBones = bodyPose->BoneCount();
			Vec3 fwd = NormalizeOr(config.doll.modelForward, Vec3{ 1, 0, 0 });
			Vec3 up{ 0.0f, 0.0f, 1.0f };
			Vec3 pitchAxis = NormalizeOr(Cross(fwd, up), Vec3{ 0, -1, 0 });

			// Model-agnostic left/right mirror map by bind-origin reflection across the (fwd, up) midline plane, as the authored kicks mirror
			float midSide = 0.0f;
			if (hipBones[0] >= 0 && hipBones[0] < nBones && hipBones[1] >= 0 && hipBones[1] < nBones)
			{
				midSide = 0.5f * (Dot(bodyPose->BindOrigin(hipBones[0]), pitchAxis) + Dot(bodyPose->BindOrigin(hipBones[1]), pitchAxis));
			}
			std::vector<int32> mirrorMap((size_t)nBones, -1);
			for (int32 i = 0; i < nBones; i++)
			{
				Vec3 p = bodyPose->BindOrigin(i);
				float side = Dot(p, pitchAxis) - midSide;
				if (fabsf(side) < 0.004f)
				{
					mirrorMap[(size_t)i] = i;
					continue;
				}
				Vec3 pMir = p - pitchAxis * (2.0f * side);
				int32 best = i;
				float bestDist = 0.025f;
				for (int32 j = 0; j < nBones; j++)
				{
					if (j == i) continue;
					float d = Length(bodyPose->BindOrigin(j) - pMir);
					if (d < bestDist)
					{
						bestDist = d;
						best = j;
					}
				}
				mirrorMap[(size_t)i] = best;
			}

			auto applySavedBones = [&](bool mirror, std::vector<AuthoredBoneRotation>* outRotations)
			{
				bodyPose->ResetPose();
				bodyPose->ClearIKCorrections();
				poseLogIKClearCount++;
				if (outRotations) outRotations->clear();

				PoseLocalAxes localAxes = DetectPoseLocalAxes(*bodyPose, config.doll.modelForward);
				for (const auto& ba : savedBones)
				{
					int32 srcBi = FindBoneIndex(bones, ba.boneName.c_str());
					if (srcBi < 0 || srcBi >= nBones) continue;

					int32 bi = mirror ? mirrorMap[(size_t)srcBi] : srcBi;
					if (bi < 0 || bi >= nBones) continue;

					Matrix4x4 rLocal = Matrix4x4::Identity();
					if (fabsf(ba.pitchDeg) >= 1.0e-4f || fabsf(ba.yawDeg) >= 1.0e-4f || fabsf(ba.rollDeg) >= 1.0e-4f)
					{
						rLocal = ComposeLocalBoneRotation(localAxes, ba.pitchDeg, ba.yawDeg, ba.rollDeg);
						if (mirror)
						{
							rLocal = MirrorLocalBoneRotation(*bodyPose, srcBi, bi, rLocal, pitchAxis);
						}
					}
					bodyPose->SetRotation(bi, rLocal);

					if (outRotations)
					{
						AuthoredBoneRotation abr;
						abr.bone = bi;
						Matrix4x4::GetRotationQuat(rLocal, abr.localRotation);
						outRotations->push_back(abr);
					}
				}
			};

			// Which arm the saved pose punches with: the hand further forward of its shoulder, along her forward, in her facing space
			applySavedBones(false, nullptr);
			Matrix4x4 heading0 = Maths::GetHeadingMatrix(config.doll.modelForward, Degrees{ 0 }, Vec3{ 0, 0, 0 });
			float forwardReach[2] = { 0.0f, 0.0f };
			for (int32 side = 0; side < 2; side++)
			{
				if (shoulderBones[side] < 0 || handBones[side] < 0) continue;
				Vec3 shoulderPos = (heading0 * bodyPose->GetBoneWorld(shoulderBones[side])).GetPosition();
				Vec3 handPos = (heading0 * bodyPose->GetBoneWorld(handBones[side])).GetPosition();
				forwardReach[side] = handPos.x - shoulderPos.x;
			}
			int32 authoredArm = forwardReach[1] > forwardReach[0] ? 1 : 0;

			for (int32 armIdx = 0; armIdx < 2; armIdx++)
			{
				applySavedBones(armIdx != authoredArm, &jabVariants[armIdx]);
			}

			bodyPose->ResetPose();
			bodyPose->ClearIKCorrections();
			poseLogIKClearCount++;
			hasJabPose = !jabVariants[0].empty() && !jabVariants[1].empty();
		}

		const LowKickKeyframeVariant* RoundhouseKeyframeVariant(int32 leg, int32 frameIndex) const
		{
			if (frameIndex == 0) return &roundhousePrepVariants[leg];
			if (frameIndex == 1) return &roundhouseMidVariants[leg];
			return &roundhouseFinalVariants[leg];
		}

		// The authored kick pose driving her this frame: the Low_kick contact pose, or for the roundhouse one of its authored frames or a blend between two neighbouring ones
		const LowKickKeyframeVariant* AuthoredKickKeyframe(OUT LowKickKeyframeVariant& scratch) const
		{
			int32 leg = unarmedState.kickLeg;
			if (leg < 0 || leg > 1) return nullptr;
			if (unarmedState.useHighKickKeyframe)
			{
				// The high kick drives its kicking leg by the saved High-Kick-Better local rotations, as the roundhouse does between its authored frames
				scratch = highKickVariants[leg];
				scratch.useDirectKickLeg = scratch.hasKickLegRotations;
				return &scratch;
			}
			if (!unarmedState.useRoundhouseKeyframes)
			{
				return &lowKickVariants[leg];
			}

			int32 fromIdx = unarmedState.roundhouseFromFrame;
			int32 toIdx = unarmedState.roundhouseToFrame;
			const auto& from = *RoundhouseKeyframeVariant(leg, fromIdx);
			const auto& to = *RoundhouseKeyframeVariant(leg, toIdx);
			if (fromIdx == toIdx) return &from;

			float blend = clamp(unarmedState.roundhouseBlend, 0.0f, 1.0f);
			bool directKickSegment = ((fromIdx == 0 && toIdx == 1) || (fromIdx == 1 && toIdx == 2)) && from.hasKickLegRotations && to.hasKickLegRotations;
			if (blend <= 1.0e-5f)
			{
				if (!directKickSegment) return &from;
				scratch = from;
				scratch.useDirectKickLeg = true;
				return &scratch;
			}
			if (blend >= 1.0f - 1.0e-5f)
			{
				if (!directKickSegment) return &to;
				scratch = to;
				scratch.useDirectKickLeg = true;
				return &scratch;
			}

			scratch = from;
			for (int32 i = 0; i < 2; i++)
			{
				scratch.anklePos[i] = Lerp(from.anklePos[i], to.anklePos[i], blend);
				scratch.kneePole[i] = Lerp(from.kneePole[i], to.kneePole[i], blend);
				scratch.kneePos[i] = Lerp(from.kneePos[i], to.kneePos[i], blend);
				scratch.footFingers[i] = NormalizeOr(Lerp(from.footFingers[i], to.footFingers[i], blend), from.footFingers[i]);
				scratch.footPalm[i] = NormalizeOr(Lerp(from.footPalm[i], to.footPalm[i], blend), from.footPalm[i]);
				scratch.handPos[i] = Lerp(from.handPos[i], to.handPos[i], blend);
				scratch.elbowPole[i] = Lerp(from.elbowPole[i], to.elbowPole[i], blend);
				scratch.handFingers[i] = NormalizeOr(Lerp(from.handFingers[i], to.handFingers[i], blend), from.handFingers[i]);
				scratch.handPalm[i] = NormalizeOr(Lerp(from.handPalm[i], to.handPalm[i], blend), from.handPalm[i]);
			}
			// On the fallback two-keyframe path (prep straight to final without roundhouse-prep-to-final), a straight blend of the two
			// knee poles crosses the hip-to-ankle line and flips the knee, so rebuild the pole from the blended knee.
			// With roundhouse-prep-to-final in between, both neighbouring segments keep the knee pole clear of the chord.
			scratch.poleFromKnee = (fromIdx == 0 && toIdx == 2);
			scratch.hasKickLegRotations = from.hasKickLegRotations && to.hasKickLegRotations;
			if (scratch.hasKickLegRotations)
			{
				scratch.kickHipRotation = InterpolateRotations(from.kickHipRotation, to.kickHipRotation, blend);
				scratch.kickKneeRotation = InterpolateRotations(from.kickKneeRotation, to.kickKneeRotation, blend);
				scratch.kickFootRotation = InterpolateRotations(from.kickFootRotation, to.kickFootRotation, blend);
			}
			scratch.useDirectKickLeg = directKickSegment;

			// The saved rotations of the bones that are not limbs, turned from the earlier frame towards the later frame. A bone saved in only one frame turns from or to its bind rotation
			Quat idQ;
			Matrix4x4::GetRotationQuat(Matrix4x4::Identity(), idQ);
			scratch.nonLimbRotations.clear();
			for (const auto& fr : from.nonLimbRotations)
			{
				Quat target = idQ;
				for (const auto& tr : to.nonLimbRotations)
				{
					if (tr.bone == fr.bone) { target = tr.localRotation; break; }
				}
				AuthoredBoneRotation br;
				br.bone = fr.bone;
				br.localRotation = InterpolateRotations(fr.localRotation, target, blend);
				scratch.nonLimbRotations.push_back(br);
			}
			for (const auto& tr : to.nonLimbRotations)
			{
				bool inFrom = false;
				for (const auto& fr : from.nonLimbRotations)
				{
					if (tr.bone == fr.bone) { inFrom = true; break; }
				}
				if (inFrom) continue;
				AuthoredBoneRotation br;
				br.bone = tr.bone;
				br.localRotation = InterpolateRotations(idQ, tr.localRotation, blend);
				scratch.nonLimbRotations.push_back(br);
			}
			return &scratch;
		}

		// ---- The scene ----

		void RebuildSceneList()
		{
			if (host)
			{
				// Only the main stage owns the scene: it adds the floor and both fighters
				host->RebuildSceneList();
				return;
			}
			auto& sb = platform.graphics.scene.Builder();
			sb.Clear();
			if (floorId) sb.AddStatics(floorId);
			AddFighterBodies();
			if (opponent) opponent->AddFighterBodies();
			if (dummy && dummyId) sb.AddDynamicObject(dummyId);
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
			Vec3 chest = opponent ? Vec3{ cameraTarget.x, cameraTarget.y, CHEST_HEIGHT } : Vec3{ 0, 0, CHEST_HEIGHT }; // Between the two fighters of the Opponent mode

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

		void UpdateCamera(float dt)
		{
			auto& arena = Weapons().arena;
			float dummyAt = dummy ? dummy->Distance() : 0.0f;
			Vec3 focus{ 0.45f * dummyAt, 0, arena.cameraHeight }; // Between her and the dummy, so both are in view
			float spread = dummyAt;
			if (isDead && !opponent)
			{
				// Between where it looked and where she lies
				Vec3 lies = ragdoll ? ragdoll->PelvisInWorld() : Vec3{ 0, 0, 0 };
				focus = Vec3{ 0.5f * (focus.x + lies.x), 0.5f * (focus.y + lies.y), focus.z };
			}
			if (opponent)
			{
				// Between the two fighters as they move, and back as far as they are apart, so both stay in view. Dead, she is where her pelvis lies
				Vec3 a = isDead && ragdoll ? ragdoll->PelvisInWorld() : BaseInWorld();
				Vec3 b = opponent->BaseInWorld();
				focus = Vec3{ 0.5f * (a.x + b.x), 0.5f * (a.y + b.y), arena.cameraHeight };
				spread = Length(Vec3{ b.x - a.x, b.y - a.y, 0 });
			}

			if (!isCameraSettled || arena.cameraFollowHz <= 0)
			{
				cameraFocus = focus;
				cameraSpread = spread;
				cameraFocusRate = Vec3{ 0, 0, 0 };
				cameraSpreadRate = 0;
				isCameraSettled = true;
			}
			else if (dt > 0)
			{
				float hz = arena.cameraFollowHz;
				Maths::Physics::StepDampedSpring(cameraFocus.x, cameraFocusRate.x, focus.x, hz, 1.0f, 0.0f, dt);
				Maths::Physics::StepDampedSpring(cameraFocus.y, cameraFocusRate.y, focus.y, hz, 1.0f, 0.0f, dt);
				Maths::Physics::StepDampedSpring(cameraFocus.z, cameraFocusRate.z, focus.z, hz, 1.0f, 0.0f, dt);
				Maths::Physics::StepDampedSpring(cameraSpread, cameraSpreadRate, spread, hz, 1.0f, 0.0f, dt);
			}
			cameraTarget = cameraFocus;
			spread = cameraSpread;

			Radians yaw = Degrees{ arena.cameraYaw.degrees + viewYaw.degrees };
			Radians pitch = Degrees{ clamp(arena.cameraPitch.degrees + viewPitch.degrees, -10.0f, 85.0f) };
			float d = max(0.3f, (arena.cameraDistance + 0.35f * spread) * viewZoom);
			cameraEye = cameraTarget + Vec3{ d * Cos(pitch) * Cos(yaw), d * Cos(pitch) * Sin(yaw), d * Sin(pitch) };

			// Camera space: x right, y up, looking down -z. The camera's orientation is the rotation whose columns are those axes in world space
			Vec3 forward = NormalizeOr(cameraTarget - cameraEye, Vec3{ 1, 0, 0 });
			if (isFreeCamera)
			{
				forward = FreeForward();
			}
			Vec3 eye = isFreeCamera ? freeEye : cameraEye;
			if (!host && fpView != 0)
			{
				Vec3 fpEye{ 0, 0, 0 };
				Vec3 fpForward{ 1, 0, 0 };
				if (TryGetFirstPersonView(OUT fpEye, OUT fpForward))
				{
					eye = fpEye;
					forward = fpForward;
				}
			}
			PlaceCamera(eye, forward);
		}

		// The first person camera: at the fighter's eyes, looking along her head's forward. In dummy mode, FP from opponent looks from the dummy's head towards her
		bool TryGetFirstPersonView(OUT Vec3& eye, OUT Vec3& forward)
		{
			if (fpView == 2 && !opponent)
			{
				if (!dummy) return false;
				Matrix4x4 dummyToWorld = dummy->DummyToWorld();
				Vec3 head = TransformPosition(dummyToWorld, Vec3{ 0, 0, 1.63f });
				Combat::VulnerableSpot spot;
				Combat::TargetSpotIndex hi = Combat::FindSpot(*dummy, Combat::EVulnerableSpot::Head);
				if (dummy->TryGetSpot(hi, OUT spot)) head = spot.worldPosition;
				eye = head;
				forward = NormalizeOr(headWorldPosition - head, Vec3{ -1, 0, 0 });
				eye = head + forward * 0.03f; // Clear of the dummy's own head
				return true;
			}
			WeaponStage* who = fpView == 2 ? (WeaponStage*)opponent : this;
			if (!who || !who->hasDoll) return false;
			who->RestoreCollapsedHead(); // While paused the pose is not solved again: the eyes and head are read from the solved pose
			Matrix4x4 bodyToWorld = who->posedBodyToWorld;
			auto* pose = who->BodyPose();
			if (!pose || who->headBone < 0) return false;
			Matrix4x4 headWorld = bodyToWorld * pose->GetBoneWorld(who->headBone);
			Vec3 modelForward = NormalizeOr(who->config.doll.modelForward, Vec3{ 1, 0, 0 });
			// The skin matrix, bind to posed, turns the model's forward with the head. The bone's own axes need not be the model's
			forward = NormalizeOr(TransformDirection(bodyToWorld * pose->GetSkinMatrix(who->headBone), modelForward), Vec3{ 1, 0, 0 });
			eye = headWorld.GetPosition() + forward * 0.08f + Vec3{ 0, 0, 0.06f };
			if (who->eyeCount > 0)
			{
				Vec3 sum{ 0, 0, 0 };
				int32 n = 0;
				const Skinning::ISkeletonPose* eyePose = pose;
				if (who->eyeAppendage >= 0 && who->eyeAppendage < who->appendageEntityCount)
				{
					auto sk = API::ForISkeletonComponent::Get(who->appendageIds[who->eyeAppendage]);
					eyePose = sk ? sk->DollPose() : nullptr;
				}
				for (int32 i = 0; eyePose && i < who->eyeCount; i++)
				{
					if (who->eyeBones[i] < 0) continue;
					sum = sum + (bodyToWorld * eyePose->GetBoneWorld(who->eyeBones[i])).GetPosition();
					n++;
				}
				if (n > 0) eye = sum * (1.0f / (float)n) + forward * 0.02f;
			}
			who->CollapseHeadForFirstPerson();
			return true;
		}

		// Collapses the neck and head of the body mesh to a point, for drawing only: RestoreCollapsedHead puts the solved neck back before the pose is used again
		void CollapseHeadForFirstPerson()
		{
			auto* pose = BodyPose();
			int32 bone = neckRootBone >= 0 ? neckRootBone : headBone;
			if (isHeadCollapsed || !pose || bone < 0 || bone >= pose->BoneCount()) return;
			if (!pose->TryGetIKCorrection(bone, OUT headCorrectionBeforeCollapse)) headCorrectionBeforeCollapse = Matrix4x4::Identity();
			isHeadCollapsed = true;
			Matrix4x4 collapse = Matrix4x4::Scale(0.001f, 0.001f, 0.001f);
			pose->SetIKCorrection(bone, collapse);
			if (auto skeleton = API::ForISkeletonComponent::Get(bodyId)) skeleton->MarkPaletteStale();
		}

		// Puts back the neck as solved, if first person collapsed it and nothing has posed it since
		void RestoreCollapsedHead()
		{
			if (!isHeadCollapsed) return;
			isHeadCollapsed = false;
			auto* pose = BodyPose();
			int32 bone = neckRootBone >= 0 ? neckRootBone : headBone;
			if (!pose || bone < 0 || bone >= pose->BoneCount()) return;
			Matrix4x4 correction = Matrix4x4::Identity();
			if (!pose->TryGetIKCorrection(bone, OUT correction) || correction.row0.x > 0.0011f || correction.row0.x < 0.0009f) return;
			pose->SetIKCorrection(bone, headCorrectionBeforeCollapse);
			if (auto skeleton = API::ForISkeletonComponent::Get(bodyId)) skeleton->MarkPaletteStale();
		}

		// Camera space: x right, y up, looking down -z. The camera's orientation is the rotation whose columns are those axes in world space
		void PlaceCamera(cr_vec3 eye, cr_vec3 forward)
		{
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
			camera.SetRHProjection(config.stage.cameraFov, 0.05f, 500.0f);
			camera.SetPosition(eye);
			camera.SetOrientation(q);
		}

		// The unit direction the free camera looks
		Vec3 FreeForward() const
		{
			return Maths::Kinematics::GetDirectionInFrame(freeYaw.ToRadians(), freePitch.ToRadians(), Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 });
		}

		// Puts the free camera where the combat camera is, looking the same way, so switching to it or resetting it does not jump
		void SeedFreeCamera()
		{
			freeEye = cameraEye;
			Radians yaw{ 0 };
			Radians pitch{ 0 };
			Maths::Kinematics::GetYawPitchInFrame(cameraTarget - cameraEye, Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 }, OUT yaw, OUT pitch);
			freeYaw = Maths::WrapToFullTurn(Degrees(yaw));
			freePitch = Degrees{ clamp(Degrees(pitch).degrees, -FREE_CAMERA_PITCH_LIMIT_DEGREES, FREE_CAMERA_PITCH_LIMIT_DEGREES) };
		}

		void SetFirstPersonView(int32 view) override
		{
			if (host) return;
			RestoreCollapsedHead();
			if (opponent) ((WeaponStage*)opponent)->RestoreCollapsedHead();
			fpView = clamp(view, 0, 2);
			if (isActive)
			{
				RebuildSceneList();
				UpdateCamera(0);
			}
		}

		int32 FirstPersonView() const override
		{
			return fpView;
		}

		void SetFreeCamera(bool isFree) override
		{
			if (isFree && !isFreeCamera)
			{
				SeedFreeCamera();
			}
			isFreeCamera = isFree;
			if (isActive) UpdateCamera(0);
		}

		bool IsFreeCamera() const override
		{
			return isFreeCamera;
		}

		void MoveFreeCamera(float forward, float right, float up, float metresPerSecond, float realSeconds) override
		{
			if (!isFreeCamera || realSeconds <= 0) return;
			// Forward along the view, pitch included, so looking down and going forward goes down; right level; up vertical
			Vec3 look = FreeForward();
			Vec3 side = NormalizeOr(Cross(look, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
			Vec3 step = look * forward + side * right + Vec3{ 0, 0, up };
			float length = Length(step);
			if (length > 1.0f) step = step / length; // Two keys together move no faster than one
			freeEye = freeEye + step * (metresPerSecond * realSeconds);
		}

		void ApplyTransparency()
		{
			float transparency = showVolumes ? VOLUMES_TRANSPARENCY : 0.0f;
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body) body->SetTransparency(transparency);
			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
				if (appendage) appendage->SetTransparency(transparency);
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
			if (stance.lead != target.lead)
			{
				// The other lead: the feet keep their places, only their names, lead and rear, change
				Vec3 foot = stance.leadFoot;
				stance.leadFoot = stance.rearFoot;
				stance.rearFoot = foot;
				Degrees yaw = stance.leadFootYaw;
				stance.leadFootYaw = stance.rearFootYaw;
				stance.rearFootYaw = yaw;
			}
			stance.lead = target.lead;
		}

		// The stance between two, by u: the feet as left and right, keeping the lead of the stance she left until the end, when the new lead takes over with its feet where they are
		static WeaponStance BlendStances(const WeaponStance& from, const WeaponStance& to, float u)
		{
			bool fromLeft = from.lead == EWeaponHand::Left;
			bool toLeft = to.lead == EWeaponHand::Left;
			Vec3 left = Lerp(fromLeft ? from.leadFoot : from.rearFoot, toLeft ? to.leadFoot : to.rearFoot, u);
			Vec3 right = Lerp(fromLeft ? from.rearFoot : from.leadFoot, toLeft ? to.rearFoot : to.leadFoot, u);
			auto ease = [u](Degrees x, Degrees y) { return Degrees{ x.degrees + (y.degrees - x.degrees) * u }; };
			Degrees leftYaw = ease(fromLeft ? from.leadFootYaw : from.rearFootYaw, toLeft ? to.leadFootYaw : to.rearFootYaw);
			Degrees rightYaw = ease(fromLeft ? from.rearFootYaw : from.leadFootYaw, toLeft ? to.rearFootYaw : to.leadFootYaw);

			// Until the end she keeps the lead she left with, so the feet keep their names; at the end the new lead takes over, with each foot where it is
			EWeaponHand lead = u >= 1.0f ? to.lead : from.lead;
			bool leadIsLeft = lead == EWeaponHand::Left;
			WeaponStance r = from;
			r.lead = lead;
			r.leadFoot = leadIsLeft ? left : right;
			r.rearFoot = leadIsLeft ? right : left;
			r.leadFootYaw = leadIsLeft ? leftYaw : rightYaw;
			r.rearFootYaw = leadIsLeft ? rightYaw : leftYaw;
			r.hipYaw = ease(from.hipYaw, to.hipYaw);
			r.twist = ease(from.twist, to.twist);
			r.lean = ease(from.lean, to.lean);
			r.crouch = from.crouch + (to.crouch - from.crouch) * u;
			r.kneePole = from.kneePole + (to.kneePole - from.kneePole) * u;
			return r;
		}

		void AdvanceWeaponPose(float dt)
		{
			WeaponPose poseAtAdvanceStart = weaponPose;
			drawnUpdatedThisAdvance = false;
			// The rear foot brought forward by a rear-hand strike goes back to the stance if no follow-up jab comes, and a return eases it back
			if (rearFootReturnSeconds > 0)
			{
				rearFootReturnSeconds += max(0.0f, dt);
				if (rearFootReturnSeconds >= 0.25f)
				{
					rearFootReturnSeconds = 0;
					rearFootReturn = 0;
				}
			}
			if (rearFootHeld > 0 && !isSwinging)
			{
				rearFootHoldSeconds += max(0.0f, dt);
				if (rearFootHoldSeconds > 1.5f)
				{
					rearFootReturn = rearFootHeld;
					rearFootHeld = 0;
					rearFootReturnSeconds = 0.001f;
					rearFootHoldSeconds = 0;
				}
			}
			// Automatic guard parry removed: reactive physics-based defence with 33 ms reflex delay runs below once guardPose is known
			defenceCommand = Combat::DefenceCommand();
			if (isSwinging) reactiveDefence.isReplanBlending = false; // A swing starts from where her weapon is
			if (isParryPoseApplied)
			{
				weaponPose = guardedPose;
				isParryPoseApplied = false;
			}

			auto* guard = Guard();
			WeaponStance target = Weapons().stance;
			WeaponPose guardPose;
			bool hasGuardPose = false;
			if (guard)
			{
				ResolveGuardStance(Weapons(), *guard, target);
				hasGuardPose = TryGetGuardPose(*guard, target.crouch, guardPose);
				if (hasGuardPose && IsBucklerGuardActive())
				{
					// Sword-and-buckler guard: sword hand drawn back beside the same-side kidney, blade pointed forward and 10 degrees below horizontal
					auto* w = HeldWeapon();
					float sideSign = (w && w->gripCount == 1 && w->grips[0].hand == EWeaponHand::Left) ? 1.0f : -1.0f;
					// Lower the hold by the buckler radius plus a 3.5 cm gap, so the blade, still dipped 10 degrees, passes under the lower rim.
					// The blade of the forward guard crosses the disc near its centre, about one radius above that rim. The radius is 0.165 m at shield scale 1.
					float shieldScale = clamp(armourSettings.shieldScale, 0.6f, 1.6f);
					float bucklerRadius = 0.165f * shieldScale;
					float belowRim = bucklerRadius + 0.035f;
					Vec3 kidneyHold{ -0.08f, sideSign * 0.24f, 1.04f - belowRim - target.crouch };
					// Facing space: x ahead towards the opponent, z up. The blade runs straight ahead, dipped 10 degrees
					Radians bladeDip = Degrees{ -10.0f };
					Vec3 bladeForward{ Cos(bladeDip), 0.0f, Sin(bladeDip) };
					// The edges stay in the vertical plane, so the flats face to the sides as they did with the edge forward and the blade down
					Vec3 edgeUp{ 0.0f, 0.0f, 1.0f };
					hasGuardPose = TryMakeWeaponPose(kidneyHold, bladeForward, edgeUp, guardPose);
				}
			}

			float k = isSnapped ? Maths::Smoothing::GetEaseFraction(1.0f / GUARD_BLEND_SECONDS, dt) : 1.0f;
			if (!isSnapped)
			{
				stance = target;
				isGuardTransition = false;
			}
			else if (guardChoice != posedGuardChoice && !isSwinging)
			{
				// Another guard: leave from where she is now, the weapon, the stance and the feet, and arrive over a time that grows with the change
				guardTransitionFromPose = weaponPose;
				guardTransitionFromStance = stance;
				guardTransitionHoldVelocity = posedHoldVelocity;
				guardTransitionSpin = posedSpin;
				float moved = hasGuardPose ? Length(guardPose.hold - weaponPose.hold) : 0.0f;
				float turned = hasGuardPose ? Length(Maths::Physics::GetRotationVector(weaponPose.rotation, guardPose.rotation)) : 0.0f;
				guardTransitionDuration = clamp(GUARD_TRANSITION_SECONDS + 0.25f * moved + 0.06f * turned, GUARD_TRANSITION_SECONDS, GUARD_TRANSITION_MAX_SECONDS);
				// Unarmed guards blend over their own, longer eased time
				if (IsUnarmed())
				{
					guardTransitionDuration = max(0.05f, Weapons().fighter.unarmedGuardBlendSeconds);
					unarmedGuardFrom = posedGuardChoice;
				}
				guardTransitionSeconds = 0;
				isGuardTransition = true;
			}
			if (!isSwinging) posedGuardChoice = guardChoice;

			float guardU = 1.0f;
			if (isGuardTransition)
			{
				guardTransitionSeconds += max(0.0f, dt);
				guardU = Maths::SmoothStep01(guardTransitionSeconds / max(0.001f, guardTransitionDuration));
			}

			unarmedGuardBlend = isGuardTransition ? guardU : 1.0f;
			if (isGuardTransition) stance = BlendStances(guardTransitionFromStance, target, guardU);
			else EaseStance(target, k);

			auto* swing = Swing();
			if (isSwinging) isGuardTransition = false;   // A swing takes the weapon from where it is, and the guard it ends in follows
			if (isSwinging && swing)
			{
				SwingSample sample;
				// A jab that first brings its lead foot back holds the swing at its start until that foot is back
				float swingPoseSeconds = jabPrepSeconds > 0 ? max(0.0f, swingSeconds - jabPrepSeconds) : swingSeconds;
				SampleSwing(*swing, swingStart, hasSwingFrom ? &swingFrom : nullptr, hasSwingTo ? &swingTo : nullptr, stance.crouch, swingPoseSeconds, sample);
				if (isCrosspieceJab)
				{
					// Keep the sword in her guard pose so ApplyJabFinalPose + hand tracking drives the crosspiece straight out
					weaponPose = hasGuardPose ? guardPose : swingStart;
					isSwingMirrored = false;
					aimMirrorBlend = 0.0f;
				}
				else
				{
					weaponPose = sample.pose;
					ApplyMirrorBlendIfNeeded(*swing, swingPoseSeconds, weaponPose);
				}
				phase = sample.phase;
				bool lowKickKeyframed = IsUnarmed() && swing->unarmedMove == EUnarmedMove::LowKick && hasLowKickPose;
				bool roundhouseKeyframed = IsUnarmed() && swing->unarmedMove == EUnarmedMove::RoundhouseKick && hasRoundhousePoses;
				bool highKickKeyframed = IsUnarmed() && swing->unarmedMove == EUnarmedMove::HighKick && hasHighKickPose;
				if ((lowKickKeyframed || roundhouseKeyframed || highKickKeyframed) && !sample.isFinished)
				{
					float approachSec = hasSwingFrom ? max(0.0f, swing->approach) : 0.0f;
					float durSec = max(0.05f, swing->duration);
					float contactAt = approachSec + durSec;
					if (swingPoseSeconds <= contactAt)
					{
						float tNorm = clamp((swingPoseSeconds - approachSec) / durSec, 0.0f, 1.0f);
						// The roundhouse strikes from its prep frame on, the low kick from halfway through its Duration
						float strikeFrom = roundhouseKeyframed ? ROUNDHOUSE_PREP_SHARE : 0.5f;
						phase = tNorm < strikeFrom ? ESwingPhase::WindUp : ESwingPhase::Strike;
					}
					else
					{
						phase = ESwingPhase::Recovery;
					}
				}
				float oneTwoRate = 1.0f;
				if (oneTwoStep == EOneTwoStep::Jab) oneTwoRate = clamp(Weapons().fighter.unarmedOneTwoJabSpeed, 0.5f, 3.0f);
				swingSeconds += dt * swingSpeed * oneTwoRate;
				bool holdOneTwo = false;
				if (oneTwoStep == EOneTwoStep::Jab && sample.isFinished)
				{
					// The jab's swing is over before the cross has been launched: launch the cross and keep the swing open
					oneTwoStep = EOneTwoStep::Cross;
					oneTwoCrossSeconds = 0.0f;
					oneTwoForceScale = clamp(Weapons().fighter.unarmedOneTwoCrossForce, 0.2f, 3.0f);
					isStrikeResolved = false;
					holdOneTwo = true;
				}
				else if (oneTwoStep == EOneTwoStep::Cross)
				{
					float crossEnd = max(0.06f, Weapons().fighter.unarmedOneTwoCrossSeconds) + max(0.06f, Weapons().fighter.unarmedOneTwoCrossRecovery);
					if (oneTwoCrossSeconds < crossEnd) holdOneTwo = true;
				}
				if (sample.isFinished && !holdOneTwo)
				{
					if (oneTwoStep != EOneTwoStep::None)
					{
						oneTwoStep = EOneTwoStep::None;
						oneTwoForceScale = 1.0f;
					}
					if (rearStrikeAdvance > 0)
					{
						rearFootHeld = rearStrikeAdvance;
						rearFootHoldSeconds = 0;
						rearStrikeAdvance = 0;
					}
					if (jabFromParallelFeet && rearFootHeld > 0)
					{
						// The follow-up jab is over: the rear foot goes back to the stance
						rearFootReturn = rearFootHeld;
						rearFootHeld = 0;
						rearFootReturnSeconds = 0.001f;
						jabFromParallelFeet = false;
					}
					bool wasCrosspiece = isCrosspieceJab;
					isCrosspieceJab = false;
					isSwinging = false;
					phase = ESwingPhase::None;
					// An unarmed strike ends in the guard she holds, so her guard changes are not undone by every strike
					if (!wasCrosspiece && swing->to.length() > 0 && !IsUnarmed())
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
				else if (isGuardTransition)
				{
					weaponPose.hold = Lerp(guardTransitionFromPose.hold, guardPose.hold, guardU);
					weaponPose.rotation = InterpolateRotations(guardTransitionFromPose.rotation, guardPose.rotation, guardU);
					// Keep the velocity she had when the transition began, dying away over about a tenth of a second, so a swing stopped by a hit does not freeze on that frame
					float carry = guardTransitionSeconds * expf(-guardTransitionSeconds / 0.10f) * (1.0f - guardU);
					weaponPose.hold += guardTransitionHoldVelocity * carry;
					Vec3 spin = guardTransitionSpin * carry;
					float spinAngle = Length(spin);
					if (spinAngle > 1.0e-5f)
					{
						Matrix4x4 base = Matrix4x4::Identity();
						Matrix4x4::FromQuat(weaponPose.rotation, base);
						Matrix4x4 turned = PoseRotationAboutAxis(spin / spinAngle, Radians{ spinAngle }) * base;
						Matrix4x4::GetRotationQuat(turned, weaponPose.rotation);
					}
				}
				else
				{
					weaponPose.hold = Lerp(weaponPose.hold, guardPose.hold, k);
					weaponPose.rotation = InterpolateRotations(weaponPose.rotation, guardPose.rotation, k);
				}

				// Range taunt / unguarded weapon pose layer (blended smoothly over the guard)
				guardedPose = weaponPose;
				if (tauntState.isActive && tauntState.weight > 1.0e-4f)
				{
					ApplyTauntWeaponLayer(guardedPose, OUT weaponPose);
				}

				// Reactive physics-based defence: 33 ms human reflex delay, then physics-chosen parry or evade
				AdvanceReactiveDefence(dt, guardedPose, hasGuardPose);
				if (reactiveDefence.parryWeight > 1.0e-4f && reactiveDefence.hasTargetPose)
				{
					float pw = clamp(reactiveDefence.parryWeight, 0.0f, 1.0f);
					float sweepU = clamp((pw - 0.30f) / 0.70f, 0.0f, 1.0f);
					Vec3 targetHold = reactiveDefence.targetPose.hold + reactiveDefence.deflectDirFacing * (PARRY_SWEEP_THROUGH * sweepU);
					weaponPose.hold = Lerp(guardedPose.hold, targetHold, pw);
					weaponPose.rotation = InterpolateRotations(guardedPose.rotation, reactiveDefence.targetPose.rotation, pw);
					isParryPoseApplied = true;
				}
				if (reactiveDefence.isReplanBlending)
				{
					// She changed parry part way: the weapon travels from where it was, whether to the new parry or, if she has none, to her guard
					constexpr float REPLAN_BLEND_SECONDS = 0.12f;
					reactiveDefence.replanBlendSeconds += max(0.0f, dt);
					float u = isGuardTransition ? 1.0f : Maths::SmoothStep01(clamp(reactiveDefence.replanBlendSeconds / REPLAN_BLEND_SECONDS, 0.0f, 1.0f));
					weaponPose.hold = Lerp(reactiveDefence.replanFromPose.hold, weaponPose.hold, u);
					weaponPose.rotation = InterpolateRotations(reactiveDefence.replanFromPose.rotation, weaponPose.rotation, u);
					isParryPoseApplied = true;
					if (u >= 1.0f) reactiveDefence.isReplanBlending = false;
				}
				reactiveDefence.appliedPose = weaponPose;
			}
			else
			{
				phase = ESwingPhase::None;
				AdvanceReactiveDefence(dt, weaponPose, true);
			}

			// The lunge and the slide of a swing: in over the approach and the swing, peaking at full extension, and out over the recovery
			lunge = 0;
			swingExtension = 0;
			float newSlide = 0;
			float lungeF = 0;
			float staffLegF = 0;
			if (isSwinging && swing)
			{
				float toEnd = (hasSwingFrom ? max(0.0f, swing->approach) : 0.0f) + max(0.0f, swing->duration);
				float recovery = max(0.001f, swing->recovery);
				float f = swingSeconds < toEnd ? (toEnd > 0 ? swingSeconds / toEnd : 1.0f) : 1.0f - (swingSeconds - toEnd) / recovery;
				// The staff leg lunge moves twice as fast: out in the first half of the approach and swing, and back in the first half of the recovery
				staffLegF = swingSeconds < toEnd ? (toEnd > 0 ? swingSeconds / (0.5f * toEnd) : 1.0f) : 1.0f - (swingSeconds - toEnd) / (0.5f * recovery);
				staffLegF = Maths::SmoothStep01(clamp(staffLegF, 0.0f, 1.0f));
				f = Maths::SmoothStep01(f);
				lungeF = f;
				lunge = max(0.0f, swing->lunge) * f;
				swingExtension = f;
				newSlide = max(0.0f, swing->slide) * f;

				// A punch does not carry her forward: her feet stay where they are, and the hip twist brings the shoulder and the locked arm forward
				bool isPunch = IsUnarmed() && (swing->unarmedMove == EUnarmedMove::StraightJab || swing->unarmedMove == EUnarmedMove::Uppercut);
				if (isPunch || (IsUnarmed() && swing->unarmedMove == EUnarmedMove::LowKick && hasLowKickPose) || (IsUnarmed() && swing->unarmedMove == EUnarmedMove::RoundhouseKick && hasRoundhousePoses) || (IsUnarmed() && swing->unarmedMove == EUnarmedMove::HighKick && hasHighKickPose)) lunge = 0;

				// A staff thrust lunges by stepping the lead foot forward, the rear foot planted
				auto* heldForLunge = Weapon();
				isStaffLungeStep = heldForLunge && !heldForLunge->isUnarmed && heldForLunge->material == EWeaponMaterial::Wood && swing->slide > 0;
			}
			else if (!(isGuardTransition && !isSwinging))
			{
				isStaffLungeStep = false;
			}

			// A parried swing's lunge and slide ease out over the guard she is forced into, so her body does not jump back
			if (isGuardTransition && !isSwinging)
			{
				float rest = 1.0f - guardU;
				lunge = max(lunge, recoilLunge * rest);
				newSlide = max(newSlide, recoilSlide * rest);
				if (recoilLunge > 0 && lunge < recoilLunge) lungeF = clamp(lunge / recoilLunge, 0.0f, 1.0f);
				staffLegF = lungeF;
			}
			else
			{
				recoilLunge = recoilSlide = 0;
			}
			if (isStaffLungeStep && isSwinging) lungeF = staffLegF;
			staffLegLunge = isStaffLungeStep ? (isSwinging && swing ? max(0.0f, swing->lunge) * lungeF : lunge) : lunge;
			lungeLeadLift = isStaffLungeStep ? 0.06f * 4.0f * lungeF * (1.0f - lungeF) : 0.0f;
			lungeCrouch = isStaffLungeStep ? 0.22f * lungeF : 0.0f;

			slide = newSlide;
			if (fabsf(slide - builtSlide) > 1.0e-4f)
			{
				BuildWeaponMesh();
				builtSlide = slide;
			}

			if (dt > 1.0e-4f)
			{
				posedHoldVelocity = (weaponPose.hold - poseAtAdvanceStart.hold) / dt;
				float holdSpeed = Length(posedHoldVelocity);
				if (holdSpeed > 8.0f) posedHoldVelocity = posedHoldVelocity * (8.0f / holdSpeed);
				posedSpin = Maths::Physics::GetRotationVector(poseAtAdvanceStart.rotation, weaponPose.rotation) / dt;
				float spinSpeed = Length(posedSpin);
				constexpr float MAX_CARRIED_SPIN = 26.0f; // Radians per second, about 1500 degrees
				if (spinSpeed > MAX_CARRIED_SPIN) posedSpin = posedSpin * (MAX_CARRIED_SPIN / spinSpeed);
			}

			if (isGuardTransition && guardTransitionSeconds >= guardTransitionDuration) isGuardTransition = false;

			// Her guard is active once she has settled into it: not swinging, not changing guard, not taunting/unguarded, no parry out, and her weapon at the guard
			bool isTauntUnguarded = tauntState.isActive && tauntState.weight > 0.15f;
			isGuardActive = hasGuardPose && isSnapped && !isSwinging && !isGuardTransition && !isParryPoseApplied && !isTauntUnguarded && Length(weaponPose.hold - guardPose.hold) <= Weapons().parry.guardSettleDistance;

			isSnapped = true;
		}

		// Blends a range taunt or unguarded weapon pose over the current guard pose in facing space
		void ApplyTauntWeaponLayer(const WeaponPose& baseGuard, OUT WeaponPose& outPose) const
		{
			outPose = baseGuard;
			auto* weapon = HeldWeapon();
			if (!weapon || !tauntState.isActive || tauntState.weight <= 1.0e-4f) return;

			float w = clamp(tauntState.weight, 0.0f, 1.0f);
			Matrix4x4 frame = WeaponPoseMatrix(baseGuard);
			Vec3 guardPoint{ 0, 0, 1 };
			Vec3 guardEdge{ 1, 0, 0 };
			TransformDirection(frame, Vec3{ 0, 0, 1 }, guardPoint);
			TransformDirection(frame, Vec3{ 1, 0, 0 }, guardEdge);

			float sideSign = (weapon->gripCount > 0 && weapon->grips[0].hand == EWeaponHand::Left) ? 1.0f : -1.0f;
			Vec3 targetHold = baseGuard.hold;
			Vec3 targetPoint = guardPoint;
			Vec3 targetEdge = guardEdge;

			switch (tauntState.type)
			{
			case ETauntType::Flourish:
				{
					float ang = tauntState.elapsed * 7.2f;
					float ca = cosf(ang);
					float sa = sinf(ang);
					targetHold = baseGuard.hold + Vec3{ 0.08f, sideSign * 0.07f * ca, 0.06f + 0.05f * sa };
					targetPoint = NormalizeOr(Vec3{ 0.65f, sideSign * 0.55f * ca, 0.45f * sa + 0.25f }, guardPoint);
					targetEdge = NormalizeOr(Vec3{ 0.15f, -sideSign * sa, ca }, guardEdge);
				}
				break;
			case ETauntType::Point:
				{
					float bob = 0.015f * sinf(tauntState.elapsed * 5.0f);
					targetHold = baseGuard.hold + Vec3{ 0.16f, sideSign * 0.03f, 0.06f + bob };
					targetPoint = NormalizeOr(Vec3{ 0.99f, 0.0f, 0.08f }, guardPoint);
					targetEdge = Vec3{ 0.0f, 0.0f, 1.0f };
				}
				break;
			case ETauntType::OpenChest:
				{
					targetHold = baseGuard.hold + Vec3{ -0.06f, sideSign * 0.22f, -0.18f };
					targetPoint = NormalizeOr(Vec3{ 0.35f, sideSign * 0.75f, -0.55f }, guardPoint);
					targetEdge = NormalizeOr(Vec3{ 0.80f, -sideSign * 0.35f, 0.45f }, guardEdge);
				}
				break;
			case ETauntType::LowTip:
				{
					targetHold = baseGuard.hold + Vec3{ 0.04f, sideSign * 0.11f, -0.20f };
					targetPoint = NormalizeOr(Vec3{ 0.56f, sideSign * 0.14f, -0.82f }, guardPoint);
					targetEdge = Vec3{ 1.0f, 0.0f, 0.0f };
				}
				break;
			case ETauntType::Beckon:
			case ETauntType::ShoulderRoll:
				{
					targetHold = baseGuard.hold + Vec3{ -0.02f, sideSign * 0.05f, -0.06f };
					targetPoint = NormalizeOr(guardPoint + Vec3{ 0.0f, sideSign * 0.12f, -0.12f }, guardPoint);
				}
				break;
			default:
				return;
			}

			WeaponPose tauntPose;
			if (TryMakeWeaponPose(targetHold, targetPoint, targetEdge, OUT tauntPose) ||
				TryMakeWeaponPose(targetHold, targetPoint, guardEdge, OUT tauntPose))
			{
				outPose.hold = Lerp(baseGuard.hold, tauntPose.hold, w);
				outPose.rotation = InterpolateRotations(baseGuard.rotation, tauntPose.rotation, w);
			}
		}

		// Evaluates trapezoidal kinematic travel time for a hand moving distance d with max speed and acceleration
		static float KinematicMoveTime(float distance, float maxSpeed, float maxAccel)
		{
			if (distance <= 1.0e-4f) return 0.0f;
			float rampDist = (maxSpeed * maxSpeed) / max(1.0f, maxAccel);
			if (distance <= rampDist) return sqrtf(2.0f * distance / max(1.0f, maxAccel));
			return distance / maxSpeed + 0.5f * maxSpeed / max(1.0f, maxAccel);
		}

		// Builds a defending weapon pose that places MeetAlong at interceptFacing across strikeAxis with edge along deflectDir
		bool TryBuildDeflectPose(const WeaponPose& guard, cr_vec3 interceptFacing, cr_vec3 strikeAxis, cr_vec3 deflectDir, OUT WeaponPose& outPose) const
		{
			auto* weapon = HeldWeapon();
			if (!weapon) return false;
			auto& p = Weapons().parry;
			Matrix4x4 frame = WeaponPoseMatrix(guard);
			Vec3 guardPoint{ 0, 0, 1 };
			Vec3 guardEdge{ 1, 0, 0 };
			TransformDirection(frame, Vec3{ 0, 0, 1 }, guardPoint);
			TransformDirection(frame, Vec3{ 1, 0, 0 }, guardEdge);

			// Keep blade perpendicular to the incoming strike and roughly perpendicular to the deflection vector
			Vec3 point = Cross(strikeAxis, deflectDir);
			if (LengthSq(point) < 0.04f)
			{
				point = guardPoint - strikeAxis * Dot(guardPoint, strikeAxis);
			}
			point = NormalizeOr(point, guardPoint);
			if (Dot(point, guardPoint) < 0.0f) point = point * -1.0f;

			Vec3 edge = NormalizeOr(deflectDir - point * Dot(deflectDir, point), guardEdge);
			float meetMetres = clamp(p.meetAlong, 0.0f, 1.0f) * weapon->length;
			Vec3 hold = interceptFacing - point * (meetMetres - WeaponHoldAlong(*weapon));

			// Clamp hold within defender's weapon-parry reach envelope from guard
			float maxShift = max(p.maxReach, 0.48f);
			Vec3 shift = hold - guard.hold;
			float shiftLen = Length(shift);
			if (shiftLen > maxShift && shiftLen > 1.0e-5f)
			{
				hold = guard.hold + shift * (maxShift / shiftLen);
			}

			if (TryMakeWeaponPose(hold, point, edge, OUT outPose)) return true;
			return TryMakeWeaponPose(hold, point, guardEdge, OUT outPose);
		}

		// After the 33 ms reflex delay, predicts the incoming blade trajectory and evaluates parry (aside/high/low) vs evade (back/side) by time-to-contact and required deflection impulse
		// Unarmed defence, chosen after the reflex delay: block with a guard arm, slip or weave off the line, or dodge with a step.
		// Straight punches are slipped or blocked, rising punches blocked or slipped, kicks woven under, blocked or dodged, and sometimes answered
		// by a counter punch as the kicker recovers. Every choice is blended in from where she is by the parry weight
		void PlanUnarmedDefence()
		{
			auto* other = OtherFighter();
			auto& ai = Weapons().fighter;
			EUnarmedMove move = (other && other->unarmedState.isActive) ? other->unarmedState.move : EUnarmedMove::StraightJab;
			bool isKick = move == EUnarmedMove::LowKick || move == EUnarmedMove::RoundhouseKick || move == EUnarmedMove::HighKick;
			bool isUpper = move == EUnarmedMove::Uppercut && !(other && other->unarmedState.straightRearPunch);

			Vec3 inP = Lerp(reactiveDefence.inAFacing, reactiveDefence.inBFacing, 0.72f);
			float roll = Random::NextFloat(attackRng, 0.0f, 1.0f);
			float blockShare = clamp(isKick ? ai.unarmedKickBlockShare : (isUpper ? ai.unarmedUppercutBlockShare : ai.unarmedPunchBlockShare), 0.0f, 1.0f);
			float slipShare = clamp(isKick ? ai.unarmedKickWeaveShare : ai.unarmedPunchSlipShare, 0.0f, 1.0f - blockShare);

			reactiveDefence.elapsed = 0.0f;
			reactiveDefence.contactImpulseApplied = false;
			reactiveDefence.slipSide = inP.y >= 0.0f ? -1.0f : 1.0f; // Away from the side the strike comes on
			if (Random::NextFloat(attackRng, 0.0f, 1.0f) < 0.35f) reactiveDefence.slipSide = -reactiveDefence.slipSide;

			if (roll < blockShare)
			{
				reactiveDefence.phase = EReactiveDefencePhase::Parrying;
				reactiveDefence.option = EReactiveDefenceOption::Block;
				reactiveDefence.blockPointFacing = inP;
				// The arm on the side the strike comes to, the lead arm for a strike down the middle
				bool isLeftLead = stance.lead == EWeaponHand::Left;
				reactiveDefence.blockArm = inP.y > 0.04f ? 0 : (inP.y < -0.04f ? 1 : (isLeftLead ? 0 : 1));
				if (isKick && Random::NextFloat(attackRng, 0.0f, 1.0f) < clamp(ai.unarmedKickCounterChance, 0.0f, 1.0f))
				{
					reactiveDefence.kickCounterPending = true;
					reactiveDefence.kickCounterSeconds = 1.2f;
				}
				reactiveDefence.hasTargetPose = false;
				reactiveDefence.parryWeight = 0.0f;
				reactiveDefence.tContact = reactiveDefence.inRemainingStrikeSec;
				reactiveDefence.tIntercept = clamp(reactiveDefence.inRemainingStrikeSec * 0.8f, 0.06f, 0.20f);
				return;
			}
			if (roll < blockShare + slipShare)
			{
				reactiveDefence.phase = EReactiveDefencePhase::Parrying;
				reactiveDefence.option = isKick ? EReactiveDefenceOption::Weave : EReactiveDefenceOption::Slip;
				reactiveDefence.hasTargetPose = false;
				reactiveDefence.parryWeight = 0.0f;
				reactiveDefence.tContact = reactiveDefence.inRemainingStrikeSec;
				reactiveDefence.tIntercept = clamp(reactiveDefence.inRemainingStrikeSec * 0.8f, 0.06f, 0.20f);
				if (isKick && Random::NextFloat(attackRng, 0.0f, 1.0f) < clamp(ai.unarmedKickCounterChance, 0.0f, 1.0f))
				{
					reactiveDefence.kickCounterPending = true;
					reactiveDefence.kickCounterSeconds = 1.2f;
				}
				return;
			}

			// Dodge: a step back or to the side, as the armed evade does
			float travel = footwork && IsAIOn() ? footwork->Travel() : 0.0f;
			UNUSED(travel);
			int32 sideDir = reactiveDefence.slipSide >= 0.0f ? 1 : -1;
			bool side = isKick ? (move != EUnarmedMove::LowKick) : (Random::NextFloat(attackRng, 0.0f, 1.0f) < 0.5f);
			EReactiveDefenceOption evadeOpt = side ? EReactiveDefenceOption::EvadeSide : EReactiveDefenceOption::EvadeBack;
			reactiveDefence.phase = EReactiveDefencePhase::Idle;
			reactiveDefence.parryWeight = 0.0f;
			reactiveDefence.hasTargetPose = false;
			if (BeginEvade(evadeOpt, sideDir))
			{
				reactiveDefence.option = evadeOpt;
				if (isKick && Random::NextFloat(attackRng, 0.0f, 1.0f) < clamp(ai.unarmedKickCounterChance, 0.0f, 1.0f))
				{
					reactiveDefence.kickCounterPending = true;
					reactiveDefence.kickCounterSeconds = 1.2f;
				}
			}
			else
			{
				reactiveDefence.option = EReactiveDefenceOption::None;
			}
		}

		void PlanReactiveDefence(const WeaponPose& baseGuard)
		{
			if (IsUnarmed())
			{
				PlanUnarmedDefence();
				return;
			}
			float travel = footwork && IsAIOn() ? footwork->Travel() : 0.0f;
			Vec3 inA = reactiveDefence.inAFacing;
			Vec3 inB = reactiveDefence.inBFacing;
			Vec3 strikeAxis = NormalizeOr(inB - inA, Vec3{ 0, 0, 1 });
			Vec3 inP = Lerp(inA, inB, 0.72f);
			Vec3 inVel = Lerp(reactiveDefence.inVelAFacing, reactiveDefence.inVelBFacing, 0.72f);
			float inSpeed = Length(inVel);

			// Estimate time-to-contact against defender's body cylinder at (travel, 0, z)
			constexpr float BODY_SILHOUETTE_RADIUS = 0.28f;
			Vec3 bodyCentre{ travel, 0.0f, clamp(inP.z, 0.55f, 1.65f) };
			Vec3 toBody = bodyCentre - inP;
			float distToBody = max(0.02f, Length(toBody) - BODY_SILHOUETTE_RADIUS - reactiveDefence.inRadius);
			Vec3 toBodyDir = NormalizeOr(toBody, Vec3{ -1, 0, 0 });
			float closingSpeed = Dot(inVel, toBodyDir);
			float tContact = reactiveDefence.inRemainingStrikeSec;
			if (closingSpeed > 0.45f)
			{
				tContact = min(tContact, distToBody / closingSpeed);
			}
			tContact = clamp(tContact, 0.045f, 0.45f);
			float tIntercept = clamp(tContact * 0.72f, 0.035f, 0.32f);

			// Predict blade position at intercept and at body contact
			Vec3 predVel = (inSpeed > 0.35f) ? inVel : (toBodyDir * (distToBody / max(0.08f, tContact)));
			Vec3 threatAtContact = inP + predVel * tContact;
			Vec3 baseIntercept = inP + predVel * tIntercept;
			baseIntercept.x = clamp(baseIntercept.x, travel + 0.24f, travel + 0.62f);
			baseIntercept.y = clamp(baseIntercept.y, -0.45f, 0.45f);
			baseIntercept.z = clamp(baseIntercept.z, 0.48f, 1.85f);

			float mAtt = max(0.8f, reactiveDefence.inMass);
			auto* defWeapon = HeldWeapon();
			bool canParryWithWeapon = defWeapon != nullptr && !isSwinging && !isGuardTransition;
			float mDef = defWeapon ? ((defWeapon->mass > 0.0f ? defWeapon->mass : 1.2f) + Weapons().armPhysics.handMass) : 1.5f;
			float mEff = (mAtt * mDef) / max(0.1f, mAtt + mDef);
			float weaponSideSign = (defWeapon && defWeapon->gripCount > 0 && defWeapon->grips[0].hand == EWeaponHand::Left) ? 1.0f : -1.0f;

			EReactiveDefenceOption bestParry = EReactiveDefenceOption::None;
			float bestParryCost = 1.0e9f;
			WeaponPose bestPose = baseGuard;
			Vec3 bestIntercept = baseIntercept;
			Vec3 bestDeflectDir{ 0, 1, 0 };
			float bestReqImpulse = 0.0f;
			float bestAvailImpulse = 0.0f;

			if (canParryWithWeapon)
			{
				struct Candidate
				{
					EReactiveDefenceOption opt;
					Vec3 deflectDir;
					Vec3 interceptBias;
					float clearanceNeeded;
				};

				float lateralClearLeft = max(0.14f, (BODY_SILHOUETTE_RADIUS + 0.14f) - threatAtContact.y);
				float lateralClearRight = max(0.14f, (BODY_SILHOUETTE_RADIUS + 0.14f) + threatAtContact.y);
				float highClear = max(0.14f, 1.80f - threatAtContact.z);
				float lowClear = max(0.14f, threatAtContact.z - 0.52f);

				Candidate candidates[4] =
				{
					{ weaponSideSign > 0.0f ? EReactiveDefenceOption::ParryOutside : EReactiveDefenceOption::ParryInside,
					  Normalize(Vec3{ 0.15f, 1.0f, 0.08f }), Vec3{ 0.0f, 0.04f, 0.0f }, lateralClearLeft },
					{ weaponSideSign < 0.0f ? EReactiveDefenceOption::ParryOutside : EReactiveDefenceOption::ParryInside,
					  Normalize(Vec3{ 0.15f, -1.0f, 0.08f }), Vec3{ 0.0f, -0.04f, 0.0f }, lateralClearRight },
					{ EReactiveDefenceOption::ParryHigh,
					  Normalize(Vec3{ 0.18f, 0.0f, 1.0f }), Vec3{ 0.0f, 0.0f, 0.10f }, highClear },
					{ EReactiveDefenceOption::ParryLow,
					  Normalize(Vec3{ 0.12f, threatAtContact.y >= 0.0f ? 0.42f : -0.42f, -0.90f }), Vec3{ 0.0f, 0.0f, -0.08f }, lowClear }
				};

				float tAfter = max(0.055f, tContact - tIntercept);
				for (int32 i = 0; i < 4; i++)
				{
					const auto& c = candidates[i];
					Vec3 interceptPt = baseIntercept + c.interceptBias;
					interceptPt.z = clamp(interceptPt.z, 0.45f, 1.88f);
					WeaponPose candPose;
					if (!TryBuildDeflectPose(baseGuard, interceptPt, strikeAxis, c.deflectDir, OUT candPose)) continue;

					float dMove = Length(candPose.hold - weaponPose.hold);
					float tMove = KinematicMoveTime(dMove, MAX_PARRY_HAND_SPEED, MAX_PARRY_HAND_ACCEL);
					// Required velocity change along deflectDir to clear body silhouette in remaining time
					float oppSpeed = max(0.0f, -Dot(predVel, c.deflectDir));
					float dvReq = c.clearanceNeeded / tAfter + oppSpeed * 0.65f;
					float reqImpulse = mAtt * dvReq;

					float tBuild = max(0.025f, tIntercept - tMove * 0.65f);
					float vDefAvail = min(MAX_PARRY_HAND_SPEED, MAX_PARRY_HAND_ACCEL * tBuild);
					float availImpulse = mEff * (1.0f + PARRY_RESTITUTION) * (vDefAvail + oppSpeed + 1.4f);

					// Feasible if hand can reach intercept near tIntercept and generate enough deflection impulse
					if (tMove > tIntercept * 1.25f) continue;
					if (availImpulse < reqImpulse * 0.55f) continue;

					float timeRatio = tMove / max(0.04f, tIntercept);
					float impulseRatio = reqImpulse / max(0.5f, availImpulse);
					float cost = timeRatio + 0.85f * impulseRatio;
					if (cost < bestParryCost)
					{
						bestParryCost = cost;
						bestParry = c.opt;
						bestPose = candPose;
						bestIntercept = interceptPt;
						bestDeflectDir = c.deflectDir;
						bestReqImpulse = reqImpulse;
						bestAvailImpulse = availImpulse;
					}
				}
			}

			// Evaluate evade (step back or sidestep) if no parry is feasible, or if unarmed, or occasionally when a parry is marginal
			bool tryEvade = (bestParry == EReactiveDefenceOption::None) || (bestParryCost > 1.55f && Random::NextFloat(attackRng, 0.0f, 1.0f) < 0.35f);
			if (tryEvade && !isSwinging && tContact >= 0.085f)
			{
				// Prefer step back if there is room inside the floor and the strike comes straight; otherwise sidestep into available room
				constexpr float EVADE_BACK_ROOM_METRES = 0.45f; // Minimum room behind her to step back without leaving the floor
				constexpr float EVADE_SIDE_ROOM_METRES = 0.35f; // Minimum room sideways to sidestep without leaving the floor
				Vec3 curWorld = BaseInWorld();
				Vec3 backWorld = NormalizeOr(TransformDirection(placement, Vec3{ -1, 0, 0 }), Vec3{ -1, 0, 0 });
				backWorld.z = 0.0f;
				backWorld = NormalizeOr(backWorld, Vec3{ -1, 0, 0 });
				Vec3 leftWorld = NormalizeOr(TransformDirection(placement, Vec3{ 0, 1, 0 }), Vec3{ 0, 1, 0 });
				leftWorld.z = 0.0f;
				leftWorld = NormalizeOr(leftWorld, Vec3{ 0, 1, 0 });
				bool canStepBack = ArenaRoomAlong(curWorld, backWorld, 0.75f) >= EVADE_BACK_ROOM_METRES;
				int32 prefSide = (threatAtContact.y >= 0.0f) ? -1 : 1; // Step away from the side the blade threatens
				float roomPref = ArenaRoomAlong(curWorld, leftWorld * (float)prefSide, 0.75f);
				float roomOther = ArenaRoomAlong(curWorld, leftWorld * (float)(-prefSide), 0.75f);
				int32 sideDir = (roomPref < EVADE_SIDE_ROOM_METRES && roomOther > roomPref + 0.10f) ? -prefSide : prefSide;
				bool canSide = max(roomPref, roomOther) >= EVADE_SIDE_ROOM_METRES;
				bool hasEvadeRoom = canStepBack || canSide || bestParry == EReactiveDefenceOption::None;
				bool preferSide = !canStepBack || (canSide && fabsf(predVel.y) < 0.45f * max(0.5f, fabsf(predVel.x)) && Random::NextFloat(attackRng, 0.0f, 1.0f) < 0.50f);
				EReactiveDefenceOption evadeOpt = preferSide ? EReactiveDefenceOption::EvadeSide : EReactiveDefenceOption::EvadeBack;
				if (hasEvadeRoom && BeginEvade(evadeOpt, sideDir))
				{
					reactiveDefence.phase = EReactiveDefencePhase::Idle;
					reactiveDefence.option = evadeOpt;
					reactiveDefence.parryWeight = 0.0f;
					reactiveDefence.hasTargetPose = false;
					return;
				}
			}

			if (bestParry != EReactiveDefenceOption::None)
			{
				reactiveDefence.phase = EReactiveDefencePhase::Parrying;
				reactiveDefence.option = bestParry;
				reactiveDefence.elapsed = 0.0f;
				reactiveDefence.tContact = tContact;
				reactiveDefence.tIntercept = tIntercept;
				reactiveDefence.requiredImpulse = bestReqImpulse;
				reactiveDefence.estimatedAvailImpulse = bestAvailImpulse;
				reactiveDefence.interceptFacing = bestIntercept;
				reactiveDefence.deflectDirFacing = bestDeflectDir;
				reactiveDefence.deflectDirWorld = NormalizeOr(TransformDirection(placement, bestDeflectDir), Vec3{ 0, 1, 0 });
				reactiveDefence.incomingAxisFacing = strikeAxis;
				reactiveDefence.targetPose = bestPose;
				reactiveDefence.hasTargetPose = true;
				reactiveDefence.contactImpulseApplied = false;
				intentionClock = 0.0f;
				canSwitchIntention = false;
			}
			else
			{
				// Neither parry nor evade feasible in time: defender will take the hit
				reactiveDefence.phase = EReactiveDefencePhase::Idle;
				reactiveDefence.option = EReactiveDefenceOption::None;
				reactiveDefence.parryWeight = 0.0f;
				reactiveDefence.hasTargetPose = false;
			}
		}

		void AdvanceReactiveDefence(float dt, const WeaponPose& baseGuard, bool hasGuardPose)
		{
			if (reactiveDefence.failDisplayRemaining > 0.0f)
			{
				reactiveDefence.failDisplayRemaining = max(0.0f, reactiveDefence.failDisplayRemaining - max(0.0f, dt));
				if (reactiveDefence.failDisplayRemaining <= 0.0f && reactiveDefence.phase == EReactiveDefencePhase::Failed)
				{
					reactiveDefence.phase = EReactiveDefencePhase::Idle;
					reactiveDefence.option = EReactiveDefenceOption::None;
				}
			}

			if (!IsAIOn() || isDead || isHitRagdoll || isRagdollRising || isRagdollWalking || strafeState.isEvade)
			{
				reactiveDefence.parryWeight = 0.0f;
				return;
			}

			switch (reactiveDefence.phase)
			{
			case EReactiveDefencePhase::Idle:
			case EReactiveDefencePhase::Failed:
				reactiveDefence.parryWeight = 0.0f;
				if (reactiveDefence.strikeSeenThisFrame && hasGuardPose && !isSwinging)
				{
					float baseReflex = clamp(Root().defenceReactionSeconds, 0.0f, 0.25f);
					float delay = baseReflex;
					if (tauntState.isActive && tauntState.weight > 0.15f)
					{
						// Caught unguarded during a taunt: abort taunt and pay a reaction penalty
						tauntState.isAborting = true;
						delay = max(baseReflex * 2.5f, 0.075f);
					}
					else if (!isGuardActive)
					{
						delay = max(baseReflex * 2.0f, 0.065f);
					}
					reactiveDefence.phase = EReactiveDefencePhase::Reacting;
					reactiveDefence.option = EReactiveDefenceOption::None;
					reactiveDefence.elapsed = 0.0f;
					reactiveDefence.reactionDelay = delay;
					reactiveDefence.contactImpulseApplied = false;
					reactiveDefence.hasTargetPose = false;
					reactiveDefence.redirectSeconds = 0.0f;
					reactiveDefence.hasReplanned = false;
				}
				break;

			case EReactiveDefencePhase::Reacting:
				reactiveDefence.parryWeight = 0.0f;
				if (!reactiveDefence.strikeSeenThisFrame)
				{
					reactiveDefence.phase = EReactiveDefencePhase::Idle;
					break;
				}
				reactiveDefence.elapsed += max(0.0f, dt);
				if (reactiveDefence.elapsed >= reactiveDefence.reactionDelay)
				{
					PlanReactiveDefence(baseGuard);
				}
				break;

			case EReactiveDefencePhase::Parrying:
				reactiveDefence.elapsed += max(0.0f, dt);
				{
					float rampSec = clamp(reactiveDefence.tIntercept, 0.06f, 0.20f);
					reactiveDefence.parryWeight = Maths::SmoothStep01(clamp(reactiveDefence.elapsed / rampSec, 0.0f, 1.0f));
				}
				// If an incoming feint has broken off and clearly leaves the committed parry line, allow one re-plan after a human re-reaction delay. Any other attack keeps the parry she chose
				if (reactiveDefence.strikeSeenThisFrame && reactiveDefence.inHasBrokenOff && !reactiveDefence.hasReplanned && !reactiveDefence.contactImpulseApplied && reactiveDefence.elapsed >= 0.12f)
				{
					constexpr float FEINT_LINE_SHIFT_METRES = 0.40f;
					constexpr float FEINT_PREDICT_SECONDS = 0.12f;
					Vec3 livePt = Lerp(reactiveDefence.inAFacing, reactiveDefence.inBFacing, 0.72f);
					Vec3 liveVel = Lerp(reactiveDefence.inVelAFacing, reactiveDefence.inVelBFacing, 0.72f);
					Vec3 livePred = livePt + liveVel * FEINT_PREDICT_SECONDS;
					float dyShift = livePred.y - reactiveDefence.interceptFacing.y;
					float dzShift = livePred.z - reactiveDefence.interceptFacing.z;
					float lineShift = sqrtf(dyShift * dyShift + dzShift * dzShift);
					if (lineShift >= FEINT_LINE_SHIFT_METRES)
					{
						reactiveDefence.redirectSeconds += max(0.0f, dt);
						float baseReflex = clamp(Root().defenceReactionSeconds, 0.0f, 0.25f);
						float reReactDelay = max(0.11f, baseReflex * 3.5f);
						if (reactiveDefence.redirectSeconds >= reReactDelay)
						{
							reactiveDefence.hasReplanned = true;
							reactiveDefence.redirectSeconds = 0.0f;
							reactiveDefence.replanFromPose = reactiveDefence.appliedPose;
							reactiveDefence.replanBlendSeconds = 0.0f;
							reactiveDefence.isReplanBlending = true;
							PlanReactiveDefence(baseGuard);
							reactiveDefence.parryWeight = 0.0f; // The new parry, if any, ramps in from her guard under the blend
							break;
						}
					}
					else
					{
						reactiveDefence.redirectSeconds = max(0.0f, reactiveDefence.redirectSeconds - max(0.0f, dt));
					}
				}
				if (!reactiveDefence.strikeSeenThisFrame || reactiveDefence.elapsed > max(0.42f, reactiveDefence.tContact + 0.18f))
				{
					reactiveDefence.phase = EReactiveDefencePhase::Returning;
					reactiveDefence.returnStartWeight = reactiveDefence.parryWeight;
					reactiveDefence.elapsed = 0.0f;
				}
				break;

			case EReactiveDefencePhase::Binding:
				reactiveDefence.elapsed += max(0.0f, dt);
				reactiveDefence.parryWeight = 1.0f;
				if (reactiveDefence.elapsed >= PARRY_BIND_SECONDS)
				{
					reactiveDefence.phase = EReactiveDefencePhase::Returning;
					reactiveDefence.returnStartWeight = 1.0f;
					reactiveDefence.elapsed = 0.0f;
				}
				break;

			case EReactiveDefencePhase::Returning:
				reactiveDefence.elapsed += max(0.0f, dt);
				{
					float u = Maths::SmoothStep01(clamp(reactiveDefence.elapsed / PARRY_RETURN_SECONDS, 0.0f, 1.0f));
					reactiveDefence.parryWeight = reactiveDefence.returnStartWeight * (1.0f - u);
				}
				if (reactiveDefence.elapsed >= PARRY_RETURN_SECONDS)
				{
					reactiveDefence.phase = EReactiveDefencePhase::Idle;
					reactiveDefence.option = EReactiveDefenceOption::None;
					reactiveDefence.parryWeight = 0.0f;
					reactiveDefence.hasTargetPose = false;
				}
				break;

			default:
				break;
			}
		}

		// Her strike was parried: it stops, and she is forced into a guard, another if she was already guarding, over at least ParriedRecoverySeconds from where her weapon is.
		// Her guard is not active until she has settled into it, and she starts no attack before then, so a riposte has its window
		void ForceIntoGuard(bool wasGuarding)
		{
			recoilLunge = lunge;
			recoilSlide = slide;
			bool wasAttacking = isAttacking;
			isCrosspieceJab = false;
			isSwinging = false;
			phase = ESwingPhase::None;
			if (defence) defence->Cancel();
			reactiveDefence.phase = EReactiveDefencePhase::Idle;
			reactiveDefence.option = EReactiveDefenceOption::None;
			reactiveDefence.parryWeight = 0.0f;
			reactiveDefence.hasTargetPose = false;
			tauntState.isActive = false;
			tauntState.isAborting = false;
			tauntState.weight = 0.0f;
			if (isParryPoseApplied)
			{
				isParryPoseApplied = false; // weaponPose, blended, is where the transition starts
			}

			if (wasAttacking)
			{
				CancelAttack();
				if (gaze) gaze->Lock(Combat::TargetSpotIndex::Invalid());
				if (exchange) exchange->OnParried();
			}

			if (wasGuarding && guardCount > 1 && guardChoice >= 0)
			{
				int32 step = 1 + clamp((int32)(Random::NextFloat(attackRng, 0.0f, 1.0f) * (float)(guardCount - 1)), 0, guardCount - 2);
				guardChoice = (guardChoice + step) % guardCount;
			}
			if (guardChoice < 0 && guardCount > 0) guardChoice = 0;

			guardTransitionFromPose = weaponPose;
			guardTransitionFromStance = stance;
			guardTransitionHoldVelocity = posedHoldVelocity;
			guardTransitionSpin = posedSpin;
			guardTransitionSeconds = 0;
			guardTransitionDuration = max(Weapons().parry.parriedRecoverySeconds, GUARD_TRANSITION_SECONDS);
			isGuardTransition = true;
			posedGuardChoice = guardChoice;
			isGuardActive = false;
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
			Vec3 point = NormalizeOr(Maths::GetColumn(weaponFrame, 2), Vec3{ 0, 0, 1 });
			Vec3 toGrip = g.target - shoulder;
			Vec3 across = toGrip - point * Dot(toGrip, point);
			Vec3 sideways = NormalizeOr(Cross(point, Vec3{ 0, 0, 1 }), Vec3{ 1, 0, 0 });

			int32 i = (int32)grip.hand;
			auto& hr = handRigs[i];
			if (!hr.isBuilt)
			{
				// A hand without finger chains: the palm faces the grip from the shoulder's side
				g.palm = NormalizeOr(across, sideways);
				g.fingers = grip.hand == EWeaponHand::Right ? Cross(g.palm, point) : Cross(point, g.palm);
				return g;
			}

			// The grip direction runs from the index side, where the thumb is, so a thumb towards the point lays it towards the butt
			Vec3 d = weapon.thumbs[i] == EGripThumb::Butt ? point : point * -1.0f;
			Vec3 handE = Cross(hr.gripDirection, hr.palmNormal);
			float fingersOnE = Dot(hr.fingerDirection, handE);
			Vec3 e = NormalizeOr(across, sideways) * (fingersOnE < 0 ? -1.0f : 1.0f);
			Vec3 n = Cross(e, d);

			// A staff is held from below, both palms up under the shaft, the fingers closing over it. Taking the roll from the shoulder to the grip instead
			// put the rear hand on top of the shaft, palm down, fingers splayed over it, once that hand rose above its shoulder (Staff HighGuard), and rolled
			// the hands about the shaft on the way there, which turned the left arm round between MiddleWard and HighGuard
			if (weapon.material == EWeaponMaterial::Wood && weapon.gripCount >= 2)
			{
				Vec3 palmUp{ 0, 0, 1 };
				palmUp = palmUp - point * Dot(palmUp, point);
				if (TryNormalize(palmUp, palmUp))
				{
					n = palmUp;
					e = Cross(d, n);
				}
			}

			// The hand's rotation takes its (gripDirection, palmNormal, handE) to (d, n, e)
			Matrix4x4 endFrame = rig->Limbs().LimbEndFrame(ArmOf(grip.hand));
			Vec3 localFingers = Maths::GetColumn(endFrame, 0);
			Vec3 localPalm = Maths::GetColumn(endFrame, 1);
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
						c.flexAxes[j] = NormalizeOr(axisInBone, Vec3{ 1, 0, 0 });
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
				// A thumb that cannot reach the grip within its limit stays as it is: closing it to the limit bent it back on itself, as when the hand is off the grip
				if (solution.radians > 0 && (!isThumb || solution.touches))
				{
					TurnBone(pose, bone, world, axis, solution.radians);
				}
			}
		}

		// Swings the base of the thumb across the palm, so that the thumb runs round the grip rather than along it, by no more than the opposition limit
		void OpposeThumb(Skinning::ISkeletonPose& pose, const FingerChain& c, Degrees maxTurn, cr_vec3 gripPoint, cr_vec3 gripAxis)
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

			// The swing turns the thumb about its base on a sphere, so it can carry the thumb away from the grip, where it lay along the shaft:
			// a staff grip keeps the thumb along the shaft. Only swing it if the tip ends no further from the grip's axis than it is now
			Vec3 swung = Maths::Kinematics::RotatePointAboutAxis(tip, o, axis, angle);
			float before = Maths::Kinematics::GetDistanceFromPointToSegment(tip, gripPoint - gripAxis * 10.0f, gripPoint + gripAxis * 10.0f);
			float after = Maths::Kinematics::GetDistanceFromPointToSegment(swung, gripPoint - gripAxis * 10.0f, gripPoint + gripAxis * 10.0f);
			if (after > before + 0.001f) return;

			TurnBone(pose, root, world, axis, angle);
		}

		void CloseHandRoundGrip(Skinning::ISkeletonPose& pose, int32 handIndex, cr_vec3 gripPoint, cr_vec3 gripAxis, float gripRadius)
		{
			auto& hr = handRigs[handIndex];
			if (!hr.isBuilt) return;
			auto& h = config.doll.weaponRig.hands[handIndex];
			for (int32 f = 0; f < hr.fingerCount; f++)
			{
				CloseChain(pose, hr.fingers[f], h.fingerFlex, h.fingerRadius, gripPoint, gripAxis, gripRadius, false);
			}

			if (hr.hasThumb)
			{
				OpposeThumb(pose, hr.thumb, h.thumbOpposition, gripPoint, gripAxis);
				CloseChain(pose, hr.thumb, h.thumbFlex, h.fingerRadius, gripPoint, gripAxis, gripRadius, true);
			}
		}

		// The fingers and thumb of each gripping hand closed round the grip on the pose the rig solved, in the doll's model space
		void SolveGrasps(Skinning::ISkeletonPose& pose, cr_m4x4 model, const WeaponSettings* weapon)
		{
			if (weapon)
			{
				Matrix4x4 toModel = InvertMatrix(model);
				float gripRadius = WeaponGripRadius(*weapon);
				for (int32 i = 0; i < 2; i++)
				{
					if (!isOnGrip[i] || !handRigs[i].isBuilt) continue;

					const WeaponGrip* grip = nullptr;
					for (int32 j = 0; j < weapon->gripCount; j++)
					{
						if (weapon->grips[j].hand == (EWeaponHand)i) grip = &weapon->grips[j];
					}
					if (!grip) continue;

					Vec3 gripPoint{ 0, 0, 0 };
					TransformPosition(toModel, WeaponPointAt(*weapon, weaponFrame, grip->along), gripPoint);
					Vec3 gripAxis{ 0, 0, 0 };
					TransformDirection(toModel, Maths::GetColumn(weaponFrame, 2), gripAxis);
					if (!TryNormalize(gripAxis, gripAxis)) continue;

					CloseHandRoundGrip(pose, i, gripPoint, gripAxis, gripRadius);
				}
			}

			// Reuse the same sword grip algorithm to close the shield hand around the shield handle bar
			ShieldGrip sg;
			if (!host && armour && ShouldShowShield() && armour->TryGetShieldGrip(sg) &&
				sg.handSlot >= 0 && sg.handSlot < 2 && !isOnGrip[sg.handSlot] &&
				sg.handBone >= 0 && sg.handBone < pose.BoneCount())
			{
				Matrix4x4 handWorld = pose.GetBoneWorld(sg.handBone);
				Vec3 gripPoint{ 0, 0, 0 };
				Vec3 gripAxis{ 0, 0, 0 };
				TransformPosition(handWorld, sg.localCentre, gripPoint);
				TransformDirection(handWorld, sg.localAxis, gripAxis);
				if (TryNormalize(gripAxis, gripAxis))
				{
					CloseHandRoundGrip(pose, sg.handSlot, gripPoint, gripAxis, sg.radius);
				}
			}
		}

		// Straightens each unarmed wrist onto its solved forearm, and rolls the palm: towards her own face for an uppercut, down for a jab,
		// otherwise as the guard posed it. Only unarmed hands: a hand gripping a weapon keeps its grip
		void AlignUnarmedWrists(Skinning::ISkeletonPose& pose, cr_m4x4 model)
		{
			Matrix4x4 invModel = InvertMatrix(model);
			for (int32 i = 0; i < 2; i++)
			{
				auto& hr = handRigs[i];
				if (!hr.isBuilt || handBones[i] < 0 || elbowBones[i] < 0) continue;
				Vec3 elbow = (model * pose.GetBoneWorld(elbowBones[i])).GetPosition();
				Matrix4x4 handWorld = model * pose.GetBoneWorld(handBones[i]);
				Vec3 wrist = handWorld.GetPosition();
				Vec3 forearm = NormalizeOr(wrist - elbow, Vec3{ 1, 0, 0 });
				Vec3 fingers = NormalizeOr(TransformDirection(handWorld, hr.fingerDirection), forearm);
				Vec3 palm = NormalizeOr(TransformDirection(handWorld, hr.palmNormal), Vec3{ 0, 0, 1 });

				// Turn the hand so its fingers follow the forearm
				Vec3 axis = Cross(fingers, forearm);
				float axisLen = Length(axis);
				float angle = atan2f(axisLen, Dot(fingers, forearm));
				if (axisLen > 1.0e-5f && angle > 1.0e-4f)
				{
					TurnBoneInFacing(pose, handBones[i], model, invModel, axis * (1.0f / axisLen), angle);
					handWorld = model * pose.GetBoneWorld(handBones[i]);
					fingers = NormalizeOr(TransformDirection(handWorld, hr.fingerDirection), forearm);
					palm = NormalizeOr(TransformDirection(handWorld, hr.palmNormal), palm);
				}

				// Roll about the forearm towards the palm wanted for this punch
				bool isPunchingArm = unarmedState.isActive && unarmedState.punchArm == i && unarmedState.punchWeight > 1.0e-4f;
				if (!isPunchingArm) continue;
				Vec3 wanted{ 0, 0, 0 };
				if (unarmedState.move == EUnarmedMove::Uppercut) wanted = Vec3{ -1, 0, 0 };
				else if (unarmedState.move == EUnarmedMove::StraightJab) wanted = Vec3{ 0, 0, -1 };
				else continue;
				Vec3 palmFlat = palm - fingers * Dot(palm, fingers);
				Vec3 wantFlat = wanted - fingers * Dot(wanted, fingers);
				if (!TryNormalize(palmFlat, palmFlat) || !TryNormalize(wantFlat, wantFlat)) continue;
				float roll = atan2f(Dot(Cross(palmFlat, wantFlat), fingers), Dot(palmFlat, wantFlat));
				roll *= clamp(unarmedState.punchWeight, 0.0f, 1.0f);
				if (fabsf(roll) > 1.0e-4f)
				{
					TurnBoneInFacing(pose, handBones[i], model, invModel, fingers, roll);
				}
			}
		}

		// Turns a bone about an axis given in facing space, by an IK correction on top of its pose
		void TurnBoneInFacing(Skinning::ISkeletonPose& pose, int32 bone, cr_m4x4 model, cr_m4x4 invModel, cr_vec3 facingAxis, float radians)
		{
			UNUSED(model);
			Vec3 modelAxis = TransformDirection(invModel, facingAxis);
			Matrix4x4 world = pose.GetBoneWorld(bone);
			TurnBone(pose, bone, world, modelAxis, radians);
		}

		// Keeps each unarmed finger's bend at the knuckle within a closed fist's range: the proximal phalanx no more than FIST_PROXIMAL_MAX_DEG from the metacarpal
		void LimitUnarmedFingerBend(Skinning::ISkeletonPose& pose)
		{
			constexpr float FIST_PROXIMAL_MAX_DEG = 86.0f;
			for (int32 i = 0; i < 2; i++)
			{
				auto& hr = handRigs[i];
				if (!hr.isBuilt) continue;
				for (int32 f = 0; f < hr.fingerCount; f++)
				{
					const FingerChain& c = hr.fingers[f];
					if (c.count < 1) continue;
					int32 bone = c.bones[0];
					int32 parent = pose.Parent(bone);
					if (bone < 0 || parent < 0) continue;
					for (int32 it = 0; it < 3; it++)
					{
						Matrix4x4 world = pose.GetBoneWorld(bone);
						Vec3 o = world.GetPosition();
						Vec3 end = FingerJointEnd(pose, c, 0, world);
						Vec3 prev = o - pose.GetBoneWorld(parent).GetPosition();
						Vec3 seg = end - o;
						if (Length(prev) < 1.0e-5f || Length(seg) < 1.0e-5f) break;
						float bend = Degrees(Radians{ acosf(clamp(Dot(prev, seg) / (Length(prev) * Length(seg)), -1.0f, 1.0f)) }).degrees;
						if (bend <= FIST_PROXIMAL_MAX_DEG + 0.5f) break;
						Vec3 axis{ 0, 0, 0 };
						TransformDirection(world, c.flexAxes[0], axis);
						if (!TryNormalize(axis, axis)) break;
						TurnBone(pose, bone, world, axis, -Radians(Degrees{ bend - FIST_PROXIMAL_MAX_DEG }).radians);
					}
				}
			}
		}

		// Closes both hands into kickboxing fists using the doll's configured finger and thumb chains
		void SolveUnarmedFists(Skinning::ISkeletonPose& pose, cr_m4x4 /*model*/)
		{
			constexpr float FIST_CORE_RADIUS = 0.013f;
			for (int32 i = 0; i < 2; i++)
			{
				auto& hr = handRigs[i];
				if (!hr.isBuilt || handBones[i] < 0) continue;
				// The raised hand of the friendly gesture stays open
				if (sportState.gestureWeight > 0.3f && i == (stance.lead == EWeaponHand::Left ? 0 : 1)) continue;
				Matrix4x4 handWorld = pose.GetBoneWorld(handBones[i]);
				Vec3 localGrip = hr.gripOrigin + hr.palmNormal * FIST_CORE_RADIUS + hr.gripDirection * hr.gripHalfWidth;
				Vec3 gripPoint{ 0, 0, 0 };
				TransformPosition(handWorld, localGrip, gripPoint);
				Vec3 gripAxis{ 0, 0, 0 };
				TransformDirection(handWorld, hr.gripDirection, gripAxis);
				if (!TryNormalize(gripAxis, gripAxis)) continue;

				auto& h = config.doll.weaponRig.hands[i];
				for (int32 f = 0; f < hr.fingerCount; f++)
				{
					CloseChain(pose, hr.fingers[f], h.fingerFlex, h.fingerRadius, gripPoint, gripAxis, FIST_CORE_RADIUS, false);
				}
				if (hr.hasThumb)
				{
					OpposeThumb(pose, hr.thumb, h.thumbOpposition, gripPoint, gripAxis);
					CloseChain(pose, hr.thumb, h.thumbFlex, h.fingerRadius, gripPoint, gripAxis, FIST_CORE_RADIUS, true);
				}
			}
		}

		void ClearGrips()
		{
			for (int32 i = 0; i < 2; i++)
			{
				rig->Limbs().SetLimbEndOffset(ArmOf((EWeaponHand)i), Vec3{ 0, 0, 0 });
			}
			isGripSet = true;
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
					rig->Limbs().SetLimbEndOffset(arm, offset);
				}
				else
				{
					rig->Limbs().SetLimbEndOffset(arm, Vec3{ 0, 0, 0 });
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
			if (weapon.gripCount == 1)
			{
				int32 handIndex = (int32)weapon.grips[0].hand;
				if (!config.doll.weaponRig.hands[handIndex].isDefined) return;
				IK::LimbMeasure m = rig->Limbs().MeasureLimb(pose, model, ArmOf((EWeaponHand)handIndex));
				if (!(m.length > 0)) return;
				Vec3 gripPos = WeaponPointAt(weapon, frame, weapon.grips[0].along);
				Vec3 delta = gripPos - m.rootWorld;
				float dist = Length(delta);
				float maxReach = REACH_FRACTION * m.length;
				if (dist > maxReach && dist > 1.0e-5f)
				{
					Vec3 shift = (m.rootWorld + delta * (maxReach / dist)) - gripPos;
					frame.SetPosition(frame.GetPosition() + shift);
					poseLogGripClamp = true;
				}
				return;
			}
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
				IK::LimbMeasure m = rig->Limbs().MeasureLimb(pose, model, ArmOf((EWeaponHand)i));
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
					poseLogGripClamp = true;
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

		// How far behind its own shoulder a high grip of a staff is, in metres ahead: 0 if it is not. The same test as the high staff part of KeepWeaponGripsInFront
		float HighGripBehindShoulder(const WeaponSettings& weapon, cr_m4x4 frame) const
		{
			float shoulderZ = -1.0e30f;
			for (int32 i = 0; i < capsuleCount; i++)
			{
				auto& c = capsules[i];
				if (c.part == EBodyPart::UpperArm) shoulderZ = max(shoulderZ, max(c.a.z, c.b.z));
			}
			if (shoulderZ < -1.0e29f) return 0;

			float worst = 0;
			for (int32 j = 0; j < weapon.gripCount; j++)
			{
				Vec3 g = WeaponPointAt(weapon, frame, weapon.grips[j].along);
				if (!(g.z > shoulderZ - 0.40f)) continue;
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
				if (found) worst = max(worst, shoulderX + 0.12f - g.x);
			}
			return max(0.0f, worst);
		}

		// A staff pointing forward with its grips far apart, held at shoulder height, as at the end of a thrust: the lead hand, stretched out in front, is at the end of
		// its reach, and the rear grip 0.6 m back along the shaft is then behind the rear shoulder. Pushing the staff forward to bring the rear grip in front of its shoulder
		// puts the lead hand out of reach, and BringGripsWithinReach, which has the last word so that both hands stay on the shaft, pulls it back again: the two cannot both
		// be met while the grips are that far apart. So the staff slides forward through her hands, the lead grip moving back along it, until the grips are close enough
		// for both, as the hands of a thrust let the shaft slide. Each step shortens the grip spacing by a little more than the rear grip is behind, and the solve is run
		// again, so the spacing ends just close enough and changes smoothly with the pose
		void FitStaffGripSpacing(Matrix4x4& frame, const Skinning::ISkeletonPose& pose, cr_m4x4 model)
		{
			auto* base = Weapon();
			if (!base || base->material != EWeaponMaterial::Wood || base->gripCount < 2) return;

			for (int32 step = 0; step < 12; step++)
			{
				auto* weapon = HeldWeapon();
				if (!weapon) return;
				float behind = HighGripBehindShoulder(*weapon, frame);
				if (behind <= 1.0e-3f) return;

				int32 front = weapon->grips[0].along >= weapon->grips[1].along ? 0 : 1;
				int32 rear = 1 - front;
				float spacing = weapon->grips[front].along - weapon->grips[rear].along;
				if (spacing <= 0.15f + 1.0e-4f) return;

				Vec3 direction = NormalizeOr(Maths::GetColumn(frame, 2), Vec3{ 1, 0, 0 });
				float along = 2.0f * behind / max(0.35f, fabsf(direction.x)) + 0.005f;
				gripSlide += min(along, spacing - 0.15f);

				weapon = HeldWeapon();
				if (!weapon) return;
				ResolveWeaponCollisions(*weapon, frame, capsules, capsuleCount, 0.0f, Weapons().arena, nullptr, 0);
				KeepWeaponGripsInFront(*weapon, frame, capsules, capsuleCount, Weapons().arena.clearance);
				BringGripsWithinReach(*weapon, frame, pose, model);
			}
		}

		bool IsAIOn() const
		{
			return isAIMode && footwork && fighter;
		}

		bool IsPhysicsOn() const
		{
			return IsAIOn() || Weapons().armPhysics.inManualMode;
		}

		void ResetAIState()
		{
			ResetDummySpots();
			hasArmBody = false;
			armWeapon = -1;
			weaponLag = 0;
			substeps = 0;
			isMuscleLimited = false;
			counterTurn = counterTurnRate = 0;
			lastSpin = 0;
			hasLastSpin = false;
			balanceShift = Vec3{ 0, 0, 0 };
			areFeetKnown = false;
			lastMove = EFighterMove::Hold;
			intentionClock = intentionInterval;
			canSwitchIntention = true;
			currentIntention[0] = 0;
			bubbleIntention[0] = 0;
			hasBubbleIntention = false;
			bubbleFlash = 0.0f;
			senseLog = FighterSenseLog();
			ClearFootPoseTraced();
			CancelAttack();
			if (gaze) gaze->Lock(Combat::TargetSpotIndex::Invalid());
			if (exchange) exchange->Reset();
			if (defence) defence->Cancel();
			defenceSense = Combat::DefenceSense();
			defenceCommand = Combat::DefenceCommand();
			isGuardActive = false;
			isStrikeResolved = false;
			fleshEffectEmitted = false;
			clashEffectEmitted = false;
			hasParryLine = false;
			isParryPoseApplied = false;
			strafeState = StrafeState();
			tauntState = TauntState();
			sportState = SportState();
			reactiveDefence = ReactiveDefenceState();
			recoilLunge = recoilSlide = 0;
			isWithdrawing = false;
			isCrosspieceJab = false;
			restoringGuardSpacing = false;
			tooCloseSeconds = 0.0f;
			exchangeCommand = Combat::ExchangeCommand();
			if (footwork) footwork->Reset(Weapons().fighter.startFootwork);
			if (fighter) fighter->Reset();
			if (footwork)
			{
				UpdateFootworkTraced(0);
			}
		}

		void EnsureFighter()
		{
			if (!footwork) footwork = CreateBoxerFootwork(Weapons().footwork, Weapons().attack);
			if (!fighter) fighter = CreateFighterAI(Weapons().fighter);
		}

		// Her base on the floor and its velocity, as the closing of the distance senses them: her travel along +x
		Combat::ApproachSense ApproachSenseOf(cr_vec3 target) const
		{
			Combat::ApproachSense sense;
			float travel = footwork ? footwork->Travel() : 0.0f;
			sense.base = Vec3{ travel, 0, 0 };
			sense.velocity = Vec3{ footwork ? footwork->Speed() : 0.0f, 0, 0 };
			sense.facing = Vec3{ 1, 0, 0 };
			sense.target = target;
			sense.centreOfMassHeight = Weapons().attack.centreOfMassHeight;
			sense.supportAhead = Weapons().attack.supportAhead;
			return sense;
		}

		void CancelAttack()
		{
			isCrosspieceJab = false;
			isAttacking = false;
			isAttackLaunched = false;
			attackClock = 0;
			attackProfile = -1;
			attackSpot = Combat::TargetSpotIndex::Invalid();
			approachPhase = Combat::EApproachPhase::Idle;
			attackEntry = Combat::EAttackEntry::StandStill;
			aimShift = Vec3{ 0, 0, 0 };
			isRiposte = false;
			if (approach) approach->Cancel();
			if (footwork) footwork->SetCharge(0, 0, false);
		}

		// An attack is over, by its recovery or cut short: the exchange counts it, and her eyes go back to scanning
		void EndAttack()
		{
			bool wasAttacking = isAttacking;
			if (wasAttacking && IsDummySpotMode() && dummyChosenSpot >= 0 && dummyChosenSpot < MAX_DUMMY_SPOTS)
			{
				if (dummyAttackHit || dummySpotHit[dummyChosenSpot])
				{
					dummySpotMisses[dummyChosenSpot] = 0;
				}
				else if (++dummySpotMisses[dummyChosenSpot] >= 2)
				{
					// Missed twice running: the next choice passes it over for another red spot, and it can be picked again later
					dummySkipSpot = dummyChosenSpot;
					dummySpotMisses[dummyChosenSpot] = 0;
				}
				dummyChosenSpot = -1;
			}
			CancelAttack();
			if (gaze) gaze->Lock(Combat::TargetSpotIndex::Invalid());
			if (wasAttacking && exchange) exchange->OnAttackEnded();
		}

		Combat::CombatBalanceSettings AttackBalanceFor(int32 profileIndex) const
		{
			Combat::CombatBalanceSettings b = Weapons().attack.balance;
			// Steps and lunges follow her leg length: the sexml distances are for a leg of REFERENCE_LEG_LENGTH
			float stride = LegStrideScale();
			b.stepDistance *= stride;
			b.lungeDistance *= stride;
			if (IsUnarmed() && profileIndex >= 0 && profileIndex < profileCount)
			{
				const auto& sw = Weapons().swings[swingIndices[attackProfiles[profileIndex].id]];
				bool isKick = sw.unarmedMove == EUnarmedMove::LowKick || sw.unarmedMove == EUnarmedMove::RoundhouseKick || sw.unarmedMove == EUnarmedMove::HighKick;
				b.stepDistance = min(b.stepDistance, isKick ? 0.18f : 0.25f);
				b.lungeDistance = isKick ? 0.0f : min(b.lungeDistance, max(0.0f, sw.lunge));
			}
			return b;
		}

		// The AI's attack: on the spot her eyes are on, with the attack that suits it (the fighter's pick if it does, else a better one), and the closing of the distance to it,
		// from which the entry follows. Her eyes stay locked on the spot until the attack is over. False if there is nothing to attack with
		// Combat mode close-quarters strike: execute the unarmed StraightJab motion with the sword still in hand to strike with the crosspiece
		bool TryStartCrosspieceJab(IN OUT char(&attackResult)[32])
		{
			if (!IsFacingOpponentForAttack())
			{
				SafeFormat(attackResult, "Held: not facing opponent");
				return false;
			}
			auto* target = Target();
			if (!target || !HasSwordWithCrosspiece() || FindUnarmedJabSwingIndex() < 0)
			{
				SafeFormat(attackResult, "Failed: no crosspiece jab");
				return false;
			}
			Combat::VulnerableSpotSet upper = Combat::WithSpot(Combat::WithSpot(Combat::WithSpot(Combat::VulnerableSpotSet{}, Combat::EVulnerableSpot::Head), Combat::EVulnerableSpot::Throat), Combat::EVulnerableSpot::Chest);
			Combat::TargetSpotIndex spotIdx = Combat::PickSpot(*target, Random::NextFloat(attackRng, 0.0f, 1.0f), upper);
			Combat::VulnerableSpot spot;
			if (!target->TryGetSpot(spotIdx, OUT spot))
			{
				spotIdx = Combat::PickSpot(*target, Random::NextFloat(attackRng, 0.0f, 1.0f), Combat::AnySpots());
				if (!target->TryGetSpot(spotIdx, OUT spot))
				{
					SafeFormat(attackResult, "Failed: no target spot");
					return false;
				}
			}

			isCrosspieceJab = true;
			attackProfile = -1;
			attackSpot = spotIdx;
			isAttacking = true;
			isAttackLaunched = true;
			attackClock = 0.0f;
			auto sense = ApproachSenseOf(spot.worldPosition);
			targetDistance = Combat::GetDistanceAlongFacing(sense.base, spot.worldPosition, sense.facing);
			approachPhase = Combat::EApproachPhase::Ready;
			attackEntry = Combat::EAttackEntry::StandStill;
			aimShift = Vec3{ 0, 0, 0 };
			if (gaze) gaze->Lock(attackSpot);
			gazeSpot = attackSpot;
			isRiposte = exchangeCommand.isRiposte;
			if (isRiposte) score.ripostes++;
			if (exchange) exchange->OnAttackStarted();
			PlaySwing();
			SafeFormat(attackResult, "Crosspiece Jab");
			return true;
		}

		bool TryStartAttack(int32 candidate, IN OUT char(&attackResult)[32], bool mustUseCandidate = false)
		{
			attackResult[0] = 0;
			if (!IsFacingOpponentForAttack())
			{
				SafeFormat(attackResult, "Held: not facing opponent");
				return false;
			}
			auto* target = Target();
			if (!target)
			{
				SafeFormat(attackResult, "Failed: no target");
				return false;
			}
			if (!approach)
			{
				SafeFormat(attackResult, "Failed: no approach");
				return false;
			}
			if (profileCount <= 0)
			{
				SafeFormat(attackResult, "Failed: no attack profiles");
				return false;
			}
			Combat::VulnerableSpot spot;
			attackSpot = gazeSpot;
			// Dummy mode: the attack goes for a red spot, picked uniformly, and her eyes follow it
			if (IsDummySpotMode())
			{
				if (dummyFlashSeconds >= 0.0f)
				{
					SafeFormat(attackResult, "Held: spots flashing");
					return false;
				}
				Combat::TargetSpotIndex red = PickRedDummySpot();
				if (red) attackSpot = red;
				dummyChosenSpot = red ? red.value : -1;
				dummyAttackHit = false;
			}
			if (IsBucklerGuardActive() && exchangeCommand.isRiposte && hasParryLine && !IsDummySpotMode())
			{
				// After the buckler pushes the strike aside, riposte toward an unexpected opposite height/flank
				float parryMidZ = 0.5f * (parryLineA.z + parryLineB.z);
				float bestScore = -1.0e9f;
				Combat::TargetSpotIndex bestIdx = Combat::TargetSpotIndex::Invalid();
				bool foundBest = false;
				for (int32 si = 0; si < target->SpotCount(); si++)
				{
					Combat::TargetSpotIndex cand{ si };
					Combat::VulnerableSpot cs;
					if (!target->TryGetSpot(cand, OUT cs)) continue;
					float verticalSurprise = fabsf(cs.worldPosition.z - parryMidZ);
					float candScore = verticalSurprise + 0.15f * Random::NextFloat(attackRng, 0.0f, 1.0f);
					if (candScore > bestScore)
					{
						bestScore = candScore;
						bestIdx = cand;
						foundBest = true;
					}
				}
				if (foundBest) attackSpot = bestIdx;
			}
			if (!target->TryGetSpot(attackSpot, OUT spot))
			{
				attackSpot = Combat::PickSpot(*target, Random::NextFloat(attackRng, 0.0f, 1.0f), Combat::AnySpots());
				if (!target->TryGetSpot(attackSpot, OUT spot))
				{
					attackSpot = Combat::TargetSpotIndex::Invalid();
					SafeFormat(attackResult, "Failed: no target spot");
					return false;
				}
			}

			if (!IsDummySpotMode() && candidate >= 0 && candidate < profileCount)
			{
				auto& candSw = Weapons().swings[swingIndices[attackProfiles[candidate].id]];
				if (candSw.buttStrike && candSw.targets.bits != 0 && !Combat::HasSpot(candSw.targets, spot.spot))
				{
					Combat::TargetSpotIndex buttSpot = Combat::PickSpot(*target, Random::NextFloat(attackRng, 0.0f, 1.0f), candSw.targets);
					Combat::VulnerableSpot bs;
					if (target->TryGetSpot(buttSpot, OUT bs))
					{
						attackSpot = buttSpot;
						spot = bs;
					}
				}
			}
			auto sense = ApproachSenseOf(spot.worldPosition);
			float distance = Combat::GetDistanceAlongFacing(sense.base, spot.worldPosition, sense.facing);
			bool ignoredEffective = false; // Whether it suits the spot; the closest alternative is used when none does
			Combat::AttackProfile eligible[MAX_SWINGS];
			int32 eligibleMap[MAX_SWINGS] = { 0 };
			int32 eligibleCount = 0;
			int32 filteredCandidate = -1;
			for (int32 pi = 0; pi < profileCount; pi++)
			{
				auto& swCheck = Weapons().swings[swingIndices[attackProfiles[pi].id]];
				if (swCheck.maxRange > 0.0f && distance > swCheck.maxRange) continue;
				if (pi == candidate)
				{
					if (swCheck.frequency >= 0.999f || Random::NextFloat(attackRng, 0.0f, 1.0f) <= swCheck.frequency)
					{
						filteredCandidate = eligibleCount;
					}
				}
				eligible[eligibleCount] = attackProfiles[pi];
				eligibleMap[eligibleCount] = pi;
				eligibleCount++;
			}
			int32 k = -1;
			if (mustUseCandidate && candidate >= 0 && candidate < profileCount)
			{
				k = candidate; // At close range a butt strike is never swapped for a long thrust or blow
			}
			else if (eligibleCount > 0)
			{
				int32 ek = Combat::ChooseAttackForSpot(eligible, eligibleCount, filteredCandidate, spot.spot, spot.worldPosition.z, distance, Random::NextFloat(attackRng, 0.0f, 1.0f), Weapons().exchange.heightTolerance, Weapons().attack.balance, OUT ignoredEffective);
				if (ek >= 0) k = eligibleMap[ek];
			}
			if (k >= 0 && !mustUseCandidate)
			{
				float freq = Weapons().swings[swingIndices[attackProfiles[k].id]].frequency;
				if (freq < 0.999f && Random::NextFloat(attackRng, 0.0f, 1.0f) > freq)
				{
					Combat::AttackProfile common[MAX_SWINGS];
					int32 commonMap[MAX_SWINGS] = { 0 };
					int32 commonCount = 0;
					for (int32 ei = 0; ei < eligibleCount; ei++)
					{
						int32 pi = eligibleMap[ei];
						if (Weapons().swings[swingIndices[attackProfiles[pi].id]].frequency >= 0.999f)
						{
							common[commonCount] = attackProfiles[pi];
							commonMap[commonCount] = pi;
							commonCount++;
						}
					}
					if (commonCount > 0)
					{
						int32 ck = Combat::ChooseAttackForSpot(common, commonCount, -1, spot.spot, spot.worldPosition.z, distance, Random::NextFloat(attackRng, 0.0f, 1.0f), Weapons().exchange.heightTolerance, Weapons().attack.balance, OUT ignoredEffective);
						if (ck >= 0) k = commonMap[ck];
					}
				}
			}
			if (k < 0)
			{
				attackSpot = Combat::TargetSpotIndex::Invalid();
				SafeFormat(attackResult, "Failed: no attack for spot");
				return false;
			}

			// Unarmed: each move is judged on whether it can land on its own spot from here, the target's motion to contact included,
			// and one of those that can is picked by weight. If none can, she steps in when too far, or back to make room for a kick, then attacks
			if (IsUnarmed() && IsAIOn() && k >= 0)
			{
				int32 room = 0;
				Combat::TargetSpotIndex si = attackSpot;
				int32 chosen = ChooseUnarmedAttack(filteredCandidate >= 0 ? eligibleMap[filteredCandidate] : -1, attackSpot, OUT si, OUT room);
				if (chosen >= 0)
				{
					k = chosen;
					attackSpot = si;
					if (room < 0)
					{
						unarmedRoomProfile = k;
						unarmedRoomSpot = si;
						unarmedRoomDir = room;
						unarmedRoomSeconds = 0.0f;
						if (footwork && footwork->TryStart(EFighterMove::Retreat)) { lastMove = EFighterMove::Retreat; rootTrace.separation = true; }
						SafeFormat(attackResult, "Step back: make room");
						return false;
					}
				}
			}

			// Unarmed punches are thrown from the feet as they are. An uppercut does not depend on which foot is ahead, so it is never swapped for a jab

			attackProfile = k;
			swingChoice = attackProfiles[k].id;
			Combat::CombatBalanceSettings attackBalance = AttackBalanceFor(k);
			approach->SetSettings(attackBalance);
			approach->Start(ApproachProfileFor(k, spot.worldPosition), sense);
			isAttacking = true;
			isAttackLaunched = false;
			attackClock = 0;
			targetDistance = distance;
			approachPhase = approach->Phase();
			attackEntry = Combat::ChooseAttackEntry(distance, attackProfiles[k], attackBalance);
			if (gaze) gaze->Lock(attackSpot);
			gazeSpot = attackSpot;
			isRiposte = exchangeCommand.isRiposte;
			if (isRiposte) score.ripostes++;
			if (exchange) exchange->OnAttackStarted();
			SafeFormat(attackResult, "Attack Started");
			return true;
		}

		// The swing and its legwork from where she is: the step or lunge timed so that the lead foot lands with the strike
		void LaunchAttack(const Combat::ApproachCommand& command)
		{
			// The other fighter may have moved round her while she closed the distance: she swings only facing it, else the attack is given up and she turns
			if (!IsFacingOpponentForAttack())
			{
				EndAttack();
				return;
			}
			auto* swing = Swing();
			if (!swing)
			{
				EndAttack();
				return;
			}

			auto* guard = Guard();
			bool needsFrom = swing->from.length() > 0 && !(guard && Eq(guard->name.c_str(), swing->from.c_str()));
			float rate = max(0.1f, swingSpeed);
			float strikeTime = ((needsFrom ? max(0.0f, swing->approach) : 0.0f) + strikeKeyTimes[attackProfile]) / rate;
			float recovery = (max(0.0f, swing->duration - strikeKeyTimes[attackProfile]) + max(0.0f, swing->recovery)) / rate;

			// The reach gained is the travel of her body, which carries the weapon: all of a step's, a share of a lunge's
			auto& attack = Weapons().attack;
			float gain = command.entryTravel;
			float metres = gain;
			if (command.entry == Combat::EAttackEntry::Step) metres = gain / max(0.2f, attack.stepBodyShare);
			if (command.entry == Combat::EAttackEntry::Lunge) metres = min(1.2f, gain / max(0.2f, attack.lungeBodyShare));
			if (!footwork->TryStartAttackEntry(command.entry, metres, strikeTime, recovery))
			{
				return; // Her feet are still busy: try again next frame
			}

			if (!IsJabChinInReach()) return; // The chin is not yet in reach of the jab: close further first
			// The last gate before an unarmed swing: the strike, with only the travel this entry really makes, must reach the live spot, else she keeps closing
			if (IsUnarmed() && IsAIOn() && !UnarmedStrikeReaches(command.entry == Combat::EAttackEntry::Step || command.entry == Combat::EAttackEntry::Lunge ? command.entryTravel : 0.0f))
			{
				Combat::VulnerableSpot live;
				auto* liveTarget = Target();
				if (approach && liveTarget && liveTarget->TryGetSpot(attackSpot, OUT live)) approach->Start(ApproachProfileFor(attackProfile, live.worldPosition), ApproachSenseOf(live.worldPosition));
				return;
			}
			attackEntry = command.entry;
			PlaySwing();
			isAttackLaunched = true;
			if (approach) approach->Cancel();
			approachPhase = Combat::EApproachPhase::Ready;
		}

		// Whether an unarmed strike from where she stands, plus the travel this strike really makes, reaches the live spot of the attack
		bool UnarmedStrikeReaches(float extraTravel) const
		{
			auto* target = Target();
			Combat::VulnerableSpot spot;
			if (!target || attackProfile < 0 || attackProfile >= profileCount || !target->TryGetSpot(attackSpot, OUT spot)) return false;
			auto sense = ApproachSenseOf(spot.worldPosition);
			float distance = Combat::GetDistanceAlongFacing(sense.base, spot.worldPosition, sense.facing);
			float reach = ApproachProfileFor(attackProfile, spot.worldPosition).strikeReach;
			return distance <= reach + Weapons().attack.balance.rangeTolerance + max(0.0f, extraTravel);
		}

		// How far the aim correction has come in, 0 to 1: it grows from the start of the swing to the Strike key, stays full to the end of the swing,
		// and goes back to 0 over the recovery, so the strike is fully aimed when it lands rather than only at the end of the swing
		void ResetSwingAimState()
		{
			isSwingMirrored = false;
			hasSwingMirrorDecision = false;
			aimMirrorBlend = 0.0f;
			aimCrossOffset = Vec3{ 0, 0, 0 };
			hasAimCrossOffset = false;
			aimOffsetFrozen = false;
			aimPredCrossTime = -1.0f;
			aimPredCrossPos = Vec3{ 0, 0, 0 };
			aimCrossStrikeZ = 0.0f;
			aimArmDelay = 0.0f;
			aimIntentHistoryCount = 0;
			aimIntentHistoryHead = 0;
		}

		// Key moments on the swing clock (seconds): approach end, windup end, strike key, follow-through end, and recovery length
		void GetSwingTiming(const SwingSettings& sw, OUT float& approachSec, OUT float& windupEndSec, OUT float& strikeAtSec, OUT float& endSec, OUT float& recoverySec) const
		{
			approachSec = hasSwingFrom ? max(0.0f, sw.approach) : 0.0f;
			float durSec = max(0.05f, sw.duration);
			float strikeKeySec = 0.5f * durSec;
			for (int32 i = 0; i < profileCount; i++)
			{
				if (attackProfiles[i].id == swingChoice)
				{
					strikeKeySec = strikeKeyTimes[i];
					break;
				}
			}
			strikeAtSec = approachSec + max(0.0f, strikeKeySec);
			endSec = approachSec + durSec;
			recoverySec = max(0.001f, sw.recovery);
			float firstKeySec = sw.keyCount > 0 ? clamp(sw.keys[0].time, 0.0f, durSec) : 0.25f * durSec;
			constexpr float MIN_MIRROR_WINDUP_SECONDS = 0.05f;
			windupEndSec = approachSec + max(MIN_MIRROR_WINDUP_SECONDS, firstKeySec);
			if (strikeAtSec > MIN_MIRROR_WINDUP_SECONDS && windupEndSec > strikeAtSec) windupEndSec = strikeAtSec;
		}

		float StrikeAimWeight() const
		{
			auto* sw = Swing();
			if (!isSwinging || !sw) return 0.0f;
			float approachSec = 0.0f;
			float windupEndSec = 0.0f;
			float strikeAtSec = 0.0f;
			float endSec = 0.0f;
			float recoverySec = 0.001f;
			GetSwingTiming(*sw, OUT approachSec, OUT windupEndSec, OUT strikeAtSec, OUT endSec, OUT recoverySec);
			float f = 1.0f;
			if (swingSeconds < strikeAtSec) f = strikeAtSec > 1.0e-4f ? swingSeconds / strikeAtSec : 1.0f;
			else if (swingSeconds >= endSec) f = 1.0f - (swingSeconds - endSec) / recoverySec;
			return Maths::SmoothStep01(clamp(f, 0.0f, 1.0f));
		}

		// Metres along the weapon, from its butt, of the point a strike is aimed by: the butt of a butt strike, the tip of a thrust, and three quarters along the blade from the hold of a cut
		float AimedAlong(const WeaponSettings& wpn, const SwingSettings& sw) const
		{
			float holdAlong = WeaponHoldAlong(wpn);
			if (sw.buttStrike) return 0.0f;
			if (sw.kind == Combat::EAttackKind::Thrust) return wpn.length;
			return holdAlong + 0.75f * (wpn.length - holdAlong);
		}

		// Reflect a weapon pose across her middle (the facing xz plane), keeping it a rotation: the blade and the hold change sides, and the edge follows
		void MirrorPoseLaterally(WeaponPose& wpose) const
		{
			Matrix4x4 m = WeaponPoseMatrix(wpose);
			Vec3 ax = Maths::GetColumn(m, 0);
			Vec3 ay = Maths::GetColumn(m, 1);
			Vec3 az = Maths::GetColumn(m, 2);
			Vec3 hold = m.GetPosition();
			hold.y = -hold.y;
			ax.y = -ax.y;
			ay.y = -ay.y;
			az.y = -az.y;
			ay = -ay; // A reflection reverses handedness; turning the flat axis back makes a rotation again
			Matrix4x4 mirrored = Maths::FrameFromAxes(ax, ay, az, hold);
			wpose.hold = hold;
			Matrix4x4::GetRotationQuat(mirrored, wpose.rotation);
		}

		// Smoothly blend a pose into its lateral reflection by blend in [0, 1]
		void ApplyMirrorBlend(WeaponPose& wpose, float blend) const
		{
			if (blend <= 1.0e-5f) return;
			WeaponPose mirroredPose = wpose;
			MirrorPoseLaterally(mirroredPose);
			if (blend >= 1.0f - 1.0e-5f)
			{
				wpose = mirroredPose;
				return;
			}
			wpose.hold = Lerp(wpose.hold, mirroredPose.hold, blend);
			wpose.rotation = InterpolateRotations(wpose.rotation, mirroredPose.rotation, blend);
		}

		// How far into the mirrored swing the pose should be at time sec: 0 at the starting guard, 1 from windup through follow-through, and eased back to 0 over recovery
		float MirrorBlendAt(const SwingSettings& sw, float sec) const
		{
			if (!isSwingMirrored) return 0.0f;
			float approachSec = 0.0f;
			float windupEndSec = 0.0f;
			float strikeAtSec = 0.0f;
			float endSec = 0.0f;
			float recoverySec = 0.001f;
			GetSwingTiming(sw, OUT approachSec, OUT windupEndSec, OUT strikeAtSec, OUT endSec, OUT recoverySec);
			if (sec <= 0.0f) return 0.0f;
			if (sec < windupEndSec) return Maths::SmoothStep01(clamp(sec / max(1.0e-4f, windupEndSec), 0.0f, 1.0f));
			if (sec <= endSec) return 1.0f;
			return Maths::SmoothStep01(clamp(1.0f - (sec - endSec) / recoverySec, 0.0f, 1.0f));
		}

		// A sideways cut starts on the side of the spot she attacks, so its sweep meets that spot before it crosses the spots on the other side.
		// Decided once per swing from the authored keys, for any spot and either lead, and blended smoothly in during windup and back out during recovery.
		void ApplyMirrorBlendIfNeeded(const SwingSettings& sw, float sec, WeaponPose& wpose)
		{
			if (!isSwinging)
			{
				isSwingMirrored = false;
				hasSwingMirrorDecision = false;
				aimMirrorBlend = 0.0f;
				return;
			}
			auto* wpn = HeldWeapon();
			if (!wpn || wpn->isUnarmed || isCrosspieceJab || sw.kind != Combat::EAttackKind::Cut || sw.buttStrike || !isAttacking)
			{
				isSwingMirrored = false;
				aimMirrorBlend = 0.0f;
				return;
			}
			if (!hasSwingMirrorDecision)
			{
				hasSwingMirrorDecision = true;
				isSwingMirrored = false;
				auto* tgt = Target();
				Combat::VulnerableSpot spot;
				if (tgt && sw.keyCount >= 2 && tgt->TryGetSpot(attackSpot, OUT spot))
				{
					constexpr float SIDE_CUT_TRAVEL_METRES = 0.08f; // Least sideways travel of the striking point, first key to last, for the cut to count as sideways
					constexpr float SPOT_SIDE_BAND_METRES = 0.04f;  // A spot nearer her middle than this has no side, so the cut is left as authored
					float holdAlong = WeaponHoldAlong(*wpn);
					float along = AimedAlong(*wpn, sw);
					auto strikingY = [&](const SwingKey& key) -> float
					{
						Vec3 dir = NormalizeOr(key.point, Vec3{ 1, 0, 0 });
						return key.hold.y + dir.y * (along - holdAlong);
					};
					float startY = strikingY(sw.keys[0]);
					float endY = strikingY(sw.keys[sw.keyCount - 1]);
					float travel = endY - startY;
					Vec3 spotFacing{ 0, 0, 0 };
					TransformPosition(InvertMatrix(placement), spot.worldPosition, spotFacing);
					if (fabsf(travel) >= SIDE_CUT_TRAVEL_METRES && fabsf(spotFacing.y) >= SPOT_SIDE_BAND_METRES)
					{
						// The side the cut comes from: where its first key puts the striking point, or, if that is near her middle, the side opposite its travel
						float fromSide = fabsf(startY) >= SPOT_SIDE_BAND_METRES ? startY : -travel;
						isSwingMirrored = (fromSide > 0.0f) != (spotFacing.y > 0.0f);
					}
				}
			}
			aimMirrorBlend = MirrorBlendAt(sw, sec);
			ApplyMirrorBlend(wpose, aimMirrorBlend);
		}

		// Estimate how many seconds the drawn blade lags behind the intended swing during windup by matching the drawn striking point against recent intended points
		void UpdateArmDelayEstimate(float dt, float swingSecNow, cr_vec3 intentStrikeNow, cr_vec3 drawnStrikeNow, bool updateEstimate)
		{
			aimIntentHistoryPos[aimIntentHistoryHead] = intentStrikeNow;
			aimIntentHistoryTime[aimIntentHistoryHead] = swingSecNow;
			aimIntentHistoryHead = (aimIntentHistoryHead + 1) % AIM_INTENT_HISTORY;
			if (aimIntentHistoryCount < AIM_INTENT_HISTORY) aimIntentHistoryCount++;

			if (!updateEstimate || aimIntentHistoryCount < 2) return;

			int32 oldest = (aimIntentHistoryHead - aimIntentHistoryCount + AIM_INTENT_HISTORY) % AIM_INTENT_HISTORY;
			int32 newest = (aimIntentHistoryHead - 1 + AIM_INTENT_HISTORY) % AIM_INTENT_HISTORY;
			constexpr float MIN_MOTION_METRES_SQ = 0.02f * 0.02f; // Require noticeable motion before estimating time lag
			if (LengthSq(aimIntentHistoryPos[newest] - aimIntentHistoryPos[oldest]) < MIN_MOTION_METRES_SQ) return;

			float bestDistSq = 1.0e30f;
			float bestMatchSec = swingSecNow;
			for (int32 k = 0; k < aimIntentHistoryCount - 1; k++)
			{
				int32 i0 = (oldest + k) % AIM_INTENT_HISTORY;
				int32 i1 = (oldest + k + 1) % AIM_INTENT_HISTORY;
				Vec3 p0 = aimIntentHistoryPos[i0];
				Vec3 p1 = aimIntentHistoryPos[i1];
				Vec3 seg = p1 - p0;
				float segLenSq = LengthSq(seg);
				float u = segLenSq > 1.0e-8f ? clamp(Dot(drawnStrikeNow - p0, seg) / segLenSq, 0.0f, 1.0f) : 0.0f;
				Vec3 closest = p0 + seg * u;
				float dSq = LengthSq(closest - drawnStrikeNow);
				if (dSq < bestDistSq)
				{
					bestDistSq = dSq;
					bestMatchSec = aimIntentHistoryTime[i0] + (aimIntentHistoryTime[i1] - aimIntentHistoryTime[i0]) * u;
				}
			}

			constexpr float MAX_ARM_DELAY_SECONDS = 0.15f; // Upper bound on the estimated arm time lag, seconds
			constexpr float ARM_DELAY_SMOOTH_RATE = 10.0f; // Smoothing rate (1/s) during windup
			float rawDelay = clamp(swingSecNow - bestMatchSec, 0.0f, MAX_ARM_DELAY_SECONDS);
			float alpha = Maths::Smoothing::GetEaseFraction(ARM_DELAY_SMOOTH_RATE, max(dt, 1.0e-4f));
			aimArmDelay = clamp(aimArmDelay + (rawDelay - aimArmDelay) * alpha, 0.0f, MAX_ARM_DELAY_SECONDS);
		}

		// Sample the chosen (possibly mirrored) swing across its strike window, with footwork carry, to find where the striking segment comes closest to spotFacing,
		// then evaluate the striking point at (crossingTime - armDelaySec) so the drawn blade meets the spot at contact. Bounded stack-only loop, no allocations.
		void PredictAimCrossing(const SwingSettings& sw, const WeaponSettings& wpn, cr_vec3 spotFacing, cr_vec3 carryVec, float reachCarryNow,
			float approachSec, float windupEndSec, float endSec, float armDelaySec, OUT float& outCrossSec, OUT Vec3& outStrikeFacing) const
		{
			constexpr int32 CROSSING_SAMPLES = 16;
			float windowStart = min(windupEndSec, endSec);
			float windowEnd = max(windowStart, endSec);
			float holdAlong = WeaponHoldAlong(wpn);
			float outerHalfAlong = holdAlong + 0.5f * (wpn.length - holdAlong);
			bool isCut = !sw.buttStrike && sw.kind != Combat::EAttackKind::Thrust;
			float pointAlong = AimedAlong(wpn, sw);
			Vec3 carryPlusReach = carryVec + Vec3{ reachCarryNow, 0.0f, 0.0f };

			float bestDistSq = 1.0e30f;
			float bestCrossSec = windowEnd;
			const WeaponPose* fromPtr = hasSwingFrom ? &swingFrom : nullptr;
			const WeaponPose* toPtr = hasSwingTo ? &swingTo : nullptr;

			for (int32 i = 0; i < CROSSING_SAMPLES; i++)
			{
				float frac = CROSSING_SAMPLES > 1 ? (float)i / (float)(CROSSING_SAMPLES - 1) : 1.0f;
				float sampleSec = windowStart + (windowEnd - windowStart) * frac;
				SwingSample s;
				SampleSwing(sw, swingStart, fromPtr, toPtr, stance.crouch, sampleSec, s);
				ApplyMirrorBlend(s.pose, MirrorBlendAt(sw, sampleSec));
				Matrix4x4 f = Matrix4x4::Translate(carryPlusReach) * WeaponPoseMatrix(s.pose);

				Vec3 closestPt{ 0, 0, 0 };
				if (isCut)
				{
					Vec3 segA = WeaponPointAt(wpn, f, outerHalfAlong);
					Vec3 segB = WeaponPointAt(wpn, f, wpn.length);
					Vec3 segDir = segB - segA;
					float segLenSq = LengthSq(segDir);
					float projT = segLenSq > 1.0e-8f ? clamp(Dot(spotFacing - segA, segDir) / segLenSq, 0.0f, 1.0f) : 0.0f;
					closestPt = segA + segDir * projT;
				}
				else
				{
					closestPt = WeaponPointAt(wpn, f, pointAlong);
				}

				float dSq = LengthSq(closestPt - spotFacing);
				if (i == 0 || dSq < bestDistSq)
				{
					bestDistSq = dSq;
					bestCrossSec = sampleSec;
				}
			}

			outCrossSec = bestCrossSec;
			float delayedSec = max(approachSec, bestCrossSec - max(0.0f, armDelaySec));
			SwingSample ds;
			SampleSwing(sw, swingStart, fromPtr, toPtr, stance.crouch, delayedSec, ds);
			ApplyMirrorBlend(ds.pose, MirrorBlendAt(sw, delayedSec));
			Matrix4x4 df = Matrix4x4::Translate(carryPlusReach) * WeaponPoseMatrix(ds.pose);
			outStrikeFacing = WeaponPointAt(wpn, df, pointAlong);
		}

		// While the attack is under way: the distance is closed by the approach, braking before range, then the entry is launched, and the strike is aimed at the live spot
		void AdvanceAttack(float dt)
		{
			Combat::VulnerableSpot spot;
			auto* target = Target();
			if (!target || !target->TryGetSpot(attackSpot, OUT spot) || (!isCrosspieceJab && attackProfile < 0))
			{
				EndAttack();
				return;
			}

			attackClock += dt;
			auto sense = ApproachSenseOf(spot.worldPosition);
			targetDistance = Combat::GetDistanceAlongFacing(sense.base, spot.worldPosition, sense.facing);

			if (isCrosspieceJab)
			{
				aimShift = Vec3{ 0, 0, 0 };
			}
			else
			{
				// The strike meets the spot: raised, lowered or moved aside, live as the dummy moves
				Vec3 strike = strikePoints[attackProfile];
				if (!IsUnarmed() && !isCrosspieceJab)
				{
					// Armed: the full difference is kept, and clamped once when posed, after the footwork's dip is made up, by what her reach allows
					aimShift = Vec3{ 0, spot.worldPosition.y - strike.y, spot.worldPosition.z - strike.z };
				}
				else
				{
					float most = Weapons().attack.maxAimShift;
					aimShift = Vec3{ 0, clamp(spot.worldPosition.y - strike.y, -most, most), clamp(spot.worldPosition.z - strike.z, -most, most) };
				}
			}

			if (isAttackLaunched)
			{
				if (!isSwinging && !footwork->IsBusy())
				{
					EndAttack();
				}
				return;
			}

			// Unarmed strikes are short: throw from where she stands only once she has closed into actual standing strike range.
			if (IsUnarmed() && attackProfile >= 0 && Swing())
			{
				float reach = ApproachProfileFor(attackProfile, spot.worldPosition).strikeReach;
				float tol = Weapons().attack.balance.rangeTolerance;
				bool inStrikeRange = targetDistance <= reach + tol && IsJabChinInReach() && IsFacingOpponentForAttack();
				if (inStrikeRange)
				{
					if (footwork) footwork->SetCharge(0, 0, false);
					PlaySwing();
					isAttackLaunched = true;
					if (approach) approach->Cancel();
					approachPhase = Combat::EApproachPhase::Ready;
					return;
				}
			}

			if (attackClock > 8.0f)
			{
				EndAttack(); // A charge that never closes, such as on a dummy that keeps out of reach of the arena
				return;
			}

			Combat::ApproachCommand command = approach->Advance(dt, sense);
			approachPhase = command.phase;
			switch (command.phase)
			{
			case Combat::EApproachPhase::Charging:
				attackEntry = Combat::EAttackEntry::Charge;
				footwork->SetCharge(command.speed, command.deceleration, false);
				break;
			case Combat::EApproachPhase::StoppingCharge:
			case Combat::EApproachPhase::Planting:
				attackEntry = Combat::EAttackEntry::Charge;
				footwork->SetCharge(command.speed, command.deceleration, true);
				break;
			case Combat::EApproachPhase::Ready:
				footwork->SetCharge(0, 0, false);
				attackEntry = command.entry;
				if (command.entry == Combat::EAttackEntry::Charge)
				{
					approach->Start(ApproachProfileFor(attackProfile, spot.worldPosition), sense); // The dummy is still out of reach: charge again
				}
				else if (!footwork->IsBusy() || (isRiposte && command.entry == Combat::EAttackEntry::StandStill))
				{
					LaunchAttack(command); // A riposte in reach goes at once, whatever her feet are doing
				}
				break;
			default:
				EndAttack();
				break;
			}
		}

		// After a sequence: she backpedals out of measure at the exchange's speed, in retreat step-drags, until it has her at the stand off or she can go back no further
		// True while this fighter is down from a hit: in the ragdoll, the recovery walk or the rise, and not dead
		static bool IsDownFromHit(const WeaponStage& f)
		{
			return !f.isDead && (f.isHitRagdoll || f.isRagdollWalking || f.isRagdollRising);
		}

		// The safe distance the victor keeps while the other is down: out of both fighters' reach, the outer edge of the guard band,
		// GuardPacesMax paces beyond the longer measured reach, metres from base to base
		float SportSafeDistance() const
		{
			return PairGuardOuterDistance();
		}

		float FloorDistanceToOther() const
		{
			auto* other = OtherFighter();
			if (!other) return -1.0f;
			Vec3 d = other->BaseInWorld() - BaseInWorld();
			d.z = 0.0f;
			return Length(d);
		}

		void EndSportsmanship()
		{
			float downSeconds = sportState.downSeconds;
			bool wasDown = sportState.wasDown;
			Vec3 base = sportState.otherBaseAtDown;
			sportState = SportState();
			sportState.downSeconds = downSeconds;
			sportState.wasDown = wasDown;
			sportState.otherBaseAtDown = base;
		}

		// Runs the sportsmanship of the victor. True when it has taken this frame: she walks back, holds or gestures, and does nothing else
		bool AdvanceSportsmanship(float dt)
		{
			auto* other = OtherFighter();
			if (!other || !other->hasDoll || !IsAIOn() || (dummyMode != ESparringMode::Opponent && !host))
			{
				if (sportState.phase != ESportPhase::None) EndSportsmanship();
				return false;
			}
			float step = max(0.0f, dt);
			bool otherDown = IsDownFromHit(*other);
			if (otherDown && !sportState.wasDown)
			{
				sportState.downSeconds = 0.0f;
				sportState.otherBaseAtDown = other->BaseInWorld();
			}
			if (otherDown) sportState.downSeconds += step;
			sportState.wasDown = otherDown;

			// The gesture fades in and out over its time, and ends with the episode
			if (sportState.gestureActive)
			{
				sportState.gestureElapsed += step;
				float total = max(0.2f, Weapons().exchange.sportGestureSeconds);
				float u = sportState.gestureElapsed / total;
				if (u >= 1.0f)
				{
					sportState.gestureActive = false;
					sportState.gestureWeight = 0.0f;
				}
				else
				{
					constexpr float GESTURE_FADE = 0.25f; // Share of the gesture spent fading in, and again fading out
					sportState.gestureWeight = Maths::SmoothStep01(clamp(min(u, 1.0f - u) / GESTURE_FADE, 0.0f, 1.0f));
				}
			}

			if (sportState.phase == ESportPhase::None)
			{
				if (!otherDown || sportState.downSeconds <= Weapons().exchange.ragdollSportSeconds) return false;
				sportState.phase = ESportPhase::BackingOff;
				sportState.gestured = false;
				if (isAttacking) EndAttack();
				isWithdrawing = false;
				unarmedRoomProfile = -1;
				tauntState.isActive = false;
				tauntState.weight = 0.0f;
			}

			// The other is up again and takes her guard, or comes forward towards the victor: the fight goes on as before
			if (!otherDown)
			{
				constexpr float FORWARD_METRES = 0.15f; // The other moving this far towards the victor counts as coming forward, metres
				Vec3 toVictor = BaseInWorld() - sportState.otherBaseAtDown;
				toVictor.z = 0.0f;
				Vec3 moved = other->BaseInWorld() - sportState.otherBaseAtDown;
				moved.z = 0.0f;
				bool cameForward = Length(toVictor) > 1.0e-3f && Dot(moved, Normalize(toVictor)) >= FORWARD_METRES;
				if (other->isDead || other->isGuardActive || cameForward)
				{
					bool walkingBack = strafeState.isActive && strafeState.isSportBack;
					EndSportsmanship();
					sportState.wasDown = false;
					if (walkingBack) strafeState.duration = min(strafeState.duration, strafeState.elapsed); // Ends the walk back this frame
					return false;
				}
			}

			float distance = FloorDistanceToOther();
			float safe = SportSafeDistance();
			if (sportState.phase == ESportPhase::BackingOff && distance >= safe)
			{
				sportState.phase = ESportPhase::Holding;
			}
			if (sportState.phase == ESportPhase::Holding && otherDown && !sportState.gestured)
			{
				sportState.gestured = true;
				sportState.gestureActive = true;
				sportState.gestureElapsed = 0.0f;
				sportState.gestureWeight = 0.0f;
			}

			if (isAttacking) EndAttack();
			isWithdrawing = false;
			if (sportState.phase == ESportPhase::BackingOff && !strafeState.isActive && !footwork->IsBusy())
			{
				// A long walk back at a normal pace, ended by StepStrafe once she is at the safe distance
				constexpr float SPORT_BACK_MAX_SECONDS = 6.0f; // Longer than any walk back across the floor
				if (BeginStrafe(1, SPORT_BACK_MAX_SECONDS, max(0.5f, Weapons().exchange.sportWalkSpeed), true, true, false))
				{
					strafeState.isSportBack = true;
				}
			}
			UpdateFootworkTraced(dt);
			return true;
		}

		void AdvanceWithdrawal(float dt)
		{
			Combat::VulnerableSpot spot;
			auto* target = Target();
			Combat::TargetSpotIndex chest = target ? Combat::FindSpot(*target, Combat::EVulnerableSpot::Chest) : Combat::TargetSpotIndex::Invalid();
			float travel = footwork->Travel();
			float distance = target && target->TryGetSpot(chest, OUT spot) ? spot.worldPosition.x - travel : 0.0f;

			bool isSettled = !footwork->IsBusy() && !isSwinging;
			float behind = BehindTravelLimit();
			bool canWithdraw = travel > behind + 0.02f || !isSettled;
			bool quickWithdrawal = KeepArmedSpacing();
			exchangeCommand = exchange->Advance(dt, distance, canWithdraw);

			if (exchangeCommand.phase != Combat::EExchangePhase::Withdrawing)
			{
				isWithdrawing = false;
				approachPhase = Combat::EApproachPhase::Idle;
				return;
			}

			approachPhase = Combat::EApproachPhase::Withdrawing;
			if (isSettled && travel > behind + 0.02f && (canSwitchIntention || quickWithdrawal))
			{
				if (quickWithdrawal) footwork->SetFootwork(EFootworkSet::Arched);
				if (footwork->TryStart(EFighterMove::Retreat))
				{
					lastMove = EFighterMove::Retreat;
					intentionClock = 0.0f;
					canSwitchIntention = false;
				}
			}
		}

		// The fighter decides, and the footwork moves: before the weapon's pose is advanced, so a swing it starts begins this frame.
		// The exchange governs the attacks: a sequence of one or two, each on the spot she looks at, then a withdrawal, then a wait set by aggression
		// Unarmed: against a kick, once she has slipped, woven or dodged it, she steps in and punches while the kicker recovers on one leg or landing.
		// The exchange is given a riposte so the punch may start at once, and the kicker, still swinging, cannot defend it
		void AdvanceUnarmedKickCounter(float dt)
		{
			if (unarmedBlockRecoil > 0.0f) unarmedBlockRecoil = max(0.0f, unarmedBlockRecoil - max(0.0f, dt) / 0.18f);
			auto& rd = reactiveDefence;
			if (!rd.kickCounterPending) return;
			rd.kickCounterSeconds -= max(0.0f, dt);
			auto* other = OtherFighter();
			if (rd.kickCounterSeconds <= 0.0f || !other || !IsUnarmed() || !IsAIOn() || isDead || isSwinging || isAttacking)
			{
				if (rd.kickCounterSeconds <= 0.0f || !other || isSwinging || isAttacking) rd.kickCounterPending = false;
				return;
			}
			if (!other->isSwinging || other->phase != ESwingPhase::Recovery) return;
			auto* sw = other->Swing();
			if (!sw) return;
			EUnarmedMove move = sw->unarmedMove;
			if (move != EUnarmedMove::LowKick && move != EUnarmedMove::RoundhouseKick && move != EUnarmedMove::HighKick) return;
			rd.kickCounterPending = false;
			if (exchange) exchange->GrantRiposte();
			char result[32];
			result[0] = 0;
			if (TryStartAttack(-1, IN OUT result))
			{
				isRiposte = true;
				SafeFormat(Root().lastEvent, "%s counters the kick as %s recovers", FighterName(), other->FighterName());
			}
		}

		void AdvanceFighter(float dt)
		{
			AdvanceUnarmedKickCounter(dt);
			if (!IsAIOn())
			{
				ClearFootPoseTraced();
				if (isAttacking) EndAttack();
				if (gaze) gaze->Lock(Combat::TargetSpotIndex::Invalid());
				isWithdrawing = false;
				restoringGuardSpacing = false;
				return;
			}

			if (AdvanceSportsmanship(dt)) return;

			// Her opponent is dead: she attacks no more, and holds her guard where she stands
			if (host && host->isDead)
			{
				if (isAttacking) EndAttack();
				isWithdrawing = false;
				if (gaze) gaze->Lock(Combat::TargetSpotIndex::Invalid());
				UpdateFootworkTraced(dt);
				return;
			}

			// Unarmed guard changes are made by her guard motion, AdvanceUnarmedGuardMotion, before each blend reaches its guard

			// The guard band follows her measured reach, which changes with her morph and weapon, so the exchange's stand off is kept current
			if (exchange) SyncExchangeStandOff();

			// Intention switch clock runs in simulation time so slow motion slows AI reactions by the same factor
			intentionClock += max(0.0f, dt);
			canSwitchIntention = intentionClock >= intentionInterval;
			if (unarmedRoomProfile >= 0 && !isAttacking)
			{
				if (AdvanceUnarmedRoom(dt))
				{
					UpdateFootworkTraced(dt);
					return;
				}
			}
			if (strafeState.cooldown > 0.0f) strafeState.cooldown = max(0.0f, strafeState.cooldown - max(0.0f, dt));
			if (tauntState.cooldown > 0.0f) tauntState.cooldown = max(0.0f, tauntState.cooldown - max(0.0f, dt));
			timeSinceTaunt = min(timeSinceTaunt + max(0.0f, dt), 1.0e6f);

			// Check facing error to opponent: if off (e.g. after recovery or circling), strafe to correct direction smoothly, before anything else.
			// An attack still closing the distance, not yet swung, is given up so that she turns first. Not while the other fighter's strike is coming, so that she can parry or evade it
			float facingErr = FacingErrorToOpponentRadians();
			auto* facingOther = OtherFighter();
			bool otherStrikeComing = facingOther && facingOther->IsStrikeComing();
			if (fabsf(facingErr) > STRAFE_FORCE_FACING_ERROR_RAD && !isSwinging && !(isAttacking && isAttackLaunched) && !otherStrikeComing &&
				reactiveDefence.phase != EReactiveDefencePhase::Parrying)
			{
				if (isAttacking) EndAttack();
				isWithdrawing = false;
				tauntState.isActive = false;
				tauntState.weight = 0.0f;
				int32 turnDir = (facingErr >= 0.0f) ? 1 : -1;
				float dur = clamp(0.65f + fabsf(facingErr) / STRAFE_MAX_TURN_RATE_RAD, 0.70f, 1.55f);
				if (BeginStrafe(turnDir, dur, STRAFE_NORMAL_SPEED, false, false, true))
				{
					return;
				}
			}

			// She may close on the dummy or opponent up to her weapon-scaled rest stand-off when idle, or closer during a committed attack
			float maxTravel = Weapons().footwork.maxTravel;
			float post = 0.0f;
			bool hasPost = TryGetTargetPost(OUT post);
			float currentTravel = footwork->Travel();
			float baseDist = hasPost ? (post - currentTravel) : 1.0e9f;
			float minRestDist = PairMinRestDistance();
			float guardStandOff = PairGuardStandOffDistance();
			bool isTooClose = hasPost && (baseDist < minRestDist || IsRestWeaponPenetratingOpponent());
			if (isTooClose)
			{
				tooCloseSeconds += max(0.0f, dt);
			}
			else
			{
				tooCloseSeconds = max(0.0f, tooCloseSeconds - 2.0f * max(0.0f, dt));
			}

			float behindLimit = BehindTravelLimit();
			float attackStandOff = IsUnarmed() ? min(Weapons().attack.minStandOff, 0.45f) : ((isCrosspieceJab || IsButtStrikeSwing()) ? min(Weapons().attack.minStandOff, 0.65f) : Weapons().attack.minStandOff);
			float standOff = isAttacking ? attackStandOff : minRestDist;
			float ahead = hasPost ? max(behindLimit, post - standOff) : maxTravel;
			footwork->SetTravelLimits(behindLimit, ahead);
			bool hasTarget = Target() != nullptr;

			if (exchange && hasTarget)
			{
				if (isWithdrawing || exchange->Phase() == Combat::EExchangePhase::Withdrawing)
				{
					isWithdrawing = true;
					AdvanceWithdrawal(dt);
				}
				else
				{
					exchangeCommand = exchange->Advance(dt, 0, true);
				}
			}

			// Advance or abort active range taunt / unguarded stance
			if (tauntState.isActive)
			{
				auto* other = OtherFighter();
				bool opponentThreat = other && (other->isAttacking || other->IsStrikeComing());
				float abortDist = min(guardStandOff - 0.12f, WeaponTipAheadAtGuard() + 0.42f);
				if (IsUnarmed()) abortDist = max(abortDist, KickRangeLimit()); // Unarmed: no taunt inside the opponent's kick range
				if (opponentThreat || (hasPost && baseDist < abortDist) || fabsf(facingErr) > 0.45f ||
					isAttacking || isWithdrawing || isSwinging || reactiveDefence.phase != EReactiveDefencePhase::Idle)
				{
					tauntState.isAborting = true;
				}
				tauntState.elapsed += max(0.0f, dt);
				if (tauntState.isAborting)
				{
					tauntState.weight = max(0.0f, tauntState.weight - max(0.0f, dt) / 0.15f);
					if (tauntState.weight <= 0.0f)
					{
						tauntState.isActive = false;
						tauntState.isAborting = false;
						tauntState.type = ETauntType::None;
						tauntState.cooldown = TauntCooldownAfter(2.5f, 5.0f);
					}
				}
				else
				{
					float fadeIn = clamp(tauntState.elapsed / 0.20f, 0.0f, 1.0f);
					float fadeOut = clamp((tauntState.duration - tauntState.elapsed) / 0.22f, 0.0f, 1.0f);
					tauntState.weight = Maths::SmoothStep01(min(fadeIn, fadeOut));
					if (tauntState.elapsed >= tauntState.duration)
					{
						tauntState.isActive = false;
						tauntState.type = ETauntType::None;
						tauntState.weight = 0.0f;
						tauntState.cooldown = TauntCooldownAfter(3.2f, 6.2f);
					}
				}
			}

			// A hit or a parry ends the attack straight into waiting, without the exchange's withdrawal. In armed fighting she still goes back to the weapon's guard,
			// and does not chase an opponent who is going back. Unarmed fighting keeps its close range
			bool wasRestoring = restoringGuardSpacing;
			restoringGuardSpacing = false;
			if (exchange && hasTarget && hasPost && !isWithdrawing && KeepArmedSpacing())
			{
				const auto* other = OtherFighter();
				bool otherRestoring = other && (other->isWithdrawing || other->restoringGuardSpacing ||
					(other->exchange && other->exchange->Phase() == Combat::EExchangePhase::Withdrawing));
				bool insideGuard = baseDist < guardStandOff;

				if (insideGuard && otherRestoring && isAttacking && !isAttackLaunched && !isSwinging && !isCrosspieceJab && !isRiposte)
				{
					EndAttack();
					wasRestoring = true;
				}

				if (insideGuard && !isAttacking && !isSwinging && !exchangeCommand.isRiposte)
				{
					bool followUp = exchange->Phase() == Combat::EExchangePhase::Engaged;
					bool otherAttacking = other && other->isAttacking && !otherRestoring;
					if ((!followUp || wasRestoring || otherRestoring) && (!otherAttacking || wasRestoring))
					{
						bool roomBehind = currentTravel > behindLimit + 0.05f;
						bool otherRoomBehind = other && other->IsAIOn() && other->footwork->Travel() > other->BehindTravelLimit() + 0.05f;
						// With neither able to go back, at the arena's edge, the fight goes on where they are
						restoringGuardSpacing = roomBehind || otherRoomBehind || footwork->IsBusy();
					}
				}
			}

			if (isWithdrawing)
			{
				// Nothing else while she goes back
			}
			else if (restoringGuardSpacing)
			{
				if (!footwork->IsBusy() && currentTravel > behindLimit + 0.05f)
				{
					footwork->SetFootwork(EFootworkSet::Arched);
					if (footwork->TryStart(EFighterMove::Retreat)) { lastMove = EFighterMove::Retreat; rootTrace.separation = true; }
				}
				SafeFormat(senseLog.attackResult, "Retreat (restore spacing)");
			}
			else if (isAttacking)
			{
				AdvanceAttack(dt);
			}
			else
			{
				FighterSense sense;
				sense.travel = footwork->Travel();
				sense.maxTravel = max(maxTravel, ahead);
				// Hold pending FighterAI decisions while this fighter's intention interval has not elapsed
				sense.isFootworkBusy = footwork->IsBusy() || !canSwitchIntention;
				sense.isSwinging = isSwinging;
				sense.swingChoices = swingCount;
				sense.guardChoices = guardCount;
				FighterDecision decision = fighter->Think(dt, sense);
				senseLog.sense = sense;
				senseLog.decision = decision;
				senseLog.updates++;

				bool usesExchange = exchange && hasTarget && profileCount > 0;
				// No attack while she is on her way into a guard, as when her strike was parried; a riposte goes at once, whatever her feet are doing
				bool areFeetFree = !footwork->IsBusy() || exchangeCommand.isRiposte;
				bool canTryStartAttack = canSwitchIntention && usesExchange && exchangeCommand.mayStartAttack && areFeetFree && !isSwinging && !isGuardTransition;
				if (!canTryStartAttack)
				{
					if (!exchange) SafeFormat(senseLog.attackResult, "Not called: no exchange");
					else if (!hasTarget) SafeFormat(senseLog.attackResult, "Not called: no target");
					else if (profileCount <= 0) SafeFormat(senseLog.attackResult, "Not called: no profiles");
					else if (!exchangeCommand.mayStartAttack) SafeFormat(senseLog.attackResult, "Not called: exchange wait");
					else if (!areFeetFree) SafeFormat(senseLog.attackResult, "Not called: feet busy");
					else if (isSwinging) SafeFormat(senseLog.attackResult, "Not called: swinging");
					else if (isGuardTransition) SafeFormat(senseLog.attackResult, "Not called: guard change");
					else if (!canSwitchIntention)
					{
						if (!senseLog.attackResult[0]) SafeFormat(senseLog.attackResult, "Not called: AI dt wait");
					}
					else SafeFormat(senseLog.attackResult, "Not called");
				}
				constexpr float TOO_CLOSE_RETREAT_SECONDS = 0.45f;
				bool canRetreat = currentTravel > behindLimit + 0.05f;
				bool sustainedTooClose = isTooClose && tooCloseSeconds >= TOO_CLOSE_RETREAT_SECONDS;

				if (canTryStartAttack)
				{
					if (isTooClose && !IsUnarmed())
					{
						// Never stand and swing a long blade while penetrating at rest; allow close-range butt strike or crosspiece jab
						int32 buttProfile = FindButtStrikeProfile(baseDist);
						bool allowButtStrike = buttProfile >= 0;
						bool allowCrosspieceJab = !allowButtStrike && Root().combatRules == ECombatRulesMode::Combat && HasSwordWithCrosspiece();
						float retreatChance = allowButtStrike ? (sustainedTooClose ? 0.75f : 0.45f) : (sustainedTooClose ? 0.80f : 0.0f);
						bool preferRetreat = canRetreat && ((!allowButtStrike && !allowCrosspieceJab) || (retreatChance > 0.0f && Random::NextFloat(attackRng, 0.0f, 1.0f) < retreatChance));
						if (preferRetreat)
						{
							if (footwork->TryStart(EFighterMove::Retreat))
							{
								lastMove = EFighterMove::Retreat;
								rootTrace.separation = true;
								intentionClock = 0.0f;
								canSwitchIntention = false;
								SafeFormat(senseLog.attackResult, "Retreat (too close)");
							}
						}
						else if (allowButtStrike && TryStartAttack(buttProfile, IN OUT senseLog.attackResult, true))
						{
							lastMove = EFighterMove::Swing;
							intentionClock = 0.0f;
							canSwitchIntention = false;
						}
						else if (allowCrosspieceJab && TryStartCrosspieceJab(IN OUT senseLog.attackResult))
						{
							lastMove = EFighterMove::Swing;
							intentionClock = 0.0f;
							canSwitchIntention = false;
						}
						else if (canRetreat && footwork->TryStart(EFighterMove::Retreat))
						{
							lastMove = EFighterMove::Retreat;
							rootTrace.separation = true;
							intentionClock = 0.0f;
							canSwitchIntention = false;
							SafeFormat(senseLog.attackResult, "Retreat (too close)");
						}
					}
					else
					{
						// The wait is over, or a follow up of the sequence is due: the attack goes for the spot she looks at, the fighter's swing as the candidate
						int32 candidate = decision.move == EFighterMove::Swing ? decision.choice : -1;
						if (TryStartAttack(candidate, IN OUT senseLog.attackResult))
						{
							lastMove = EFighterMove::Swing;
							intentionClock = 0.0f;
							canSwitchIntention = false;
						}
					}
				}
				else if (canSwitchIntention)
				{
					// At range and idle in guard: occasionally strafe around the opponent or play a taunt / unguarded stance
					auto* other = OtherFighter();
					bool otherSafeForRangeAct = other && other->hasDoll && !other->isDead && !other->isAttacking && !other->IsStrikeComing();
					bool atRange = hasPost && baseDist >= max(minRestDist + 0.35f, WeaponTipAheadAtGuard() + 0.45f);
					if (otherSafeForRangeAct && !isTooClose && !tauntState.isActive && !isSwinging && (!isGuardTransition || IsUnarmed()) &&
						reactiveDefence.phase == EReactiveDefencePhase::Idle)
					{
						// Unarmed: in guard, outside the opponent's kick range, and at most once per UnarmedTauntMinSeconds
						bool guardSettled = IsUnarmed() ? (isSnapped && !unarmedMotion.isRelaxed && hasPost && baseDist > KickRangeLimit()) : (isGuardActive && !isGuardTransition);
						bool tauntRested = !IsUnarmed() || timeSinceTaunt >= max(0.0f, Weapons().fighter.unarmedTauntMinSeconds);
						if (atRange && tauntState.cooldown <= 0.0f && guardSettled && tauntRested)
						{
							float tauntChance = IsUnarmed() ? clamp(Weapons().fighter.unarmedTauntChance, 0.0f, 1.0f) : 0.30f;
							if (Random::NextFloat(attackRng, 0.0f, 1.0f) < tauntChance)
							{
								TryStartRangeTaunt();
								intentionClock = 0.0f;
								canSwitchIntention = false;
								UpdateFootworkTraced(dt);
								return;
							}
							else
							{
								tauntState.cooldown = IsUnarmed() ? TauntCooldownAfter(1.6f, 3.0f) : Random::NextFloat(attackRng, 1.6f, 3.0f);
							}
						}
						bool outsideFloor = IsOutsideArena(BaseInWorld(), 0.10f);
						if (strafeState.cooldown <= 0.0f && !footwork->IsBusy() && (outsideFloor || baseDist >= minRestDist + 0.15f))
						{
							if (outsideFloor || Random::NextFloat(attackRng, 0.0f, 1.0f) < 0.26f)
							{
								int32 dirSign = Random::NextFloat(attackRng, 0.0f, 1.0f) < 0.5f ? 1 : -1;
								float dur = Random::NextFloat(attackRng, 0.75f, 1.30f);
								if (BeginStrafe(dirSign, dur, STRAFE_NORMAL_SPEED, false, false, false))
								{
									intentionClock = 0.0f;
									canSwitchIntention = false;
									return;
								}
							}
							else
							{
								strafeState.cooldown = Random::NextFloat(attackRng, 1.2f, 2.4f);
							}
						}
					}

					EFighterMove chosenMove = decision.move;
					if (isTooClose && canRetreat)
					{
						// Sustained close range: generally retreat when choosing the next action
						bool forceRetreat = (Root().combatRules == ECombatRulesMode::Sport || !HasSwordWithCrosspiece());
						if (chosenMove == EFighterMove::Advance)
						{
							chosenMove = EFighterMove::Retreat;
						}
						else if (sustainedTooClose && (forceRetreat || Random::NextFloat(attackRng, 0.0f, 1.0f) < 0.80f))
						{
							chosenMove = EFighterMove::Retreat;
						}
					}
					else if (hasPost && baseDist <= guardStandOff && chosenMove == EFighterMove::Advance)
					{
						// Hold guard measure outside weapon reach until an attack steps in
						chosenMove = EFighterMove::Hold;
					}
					else if (hasPost && baseDist > PairGuardOuterDistance() && (chosenMove == EFighterMove::Retreat || chosenMove == EFighterMove::Hold))
					{
						// Beyond the guard band, one to two paces out of reach: she comes back in rather than backing further away or waiting there
						chosenMove = EFighterMove::Advance;
					}

					bool switched = false;
					switch (chosenMove)
					{
					case EFighterMove::Advance:
					case EFighterMove::Bob:
					case EFighterMove::WeaveLeft:
					case EFighterMove::WeaveRight:
						if (footwork->TryStart(chosenMove)) { lastMove = chosenMove; switched = true; }
						break;
					case EFighterMove::Retreat:
						// Between sequences she keeps her measure, and does not wander back out of it unless too close
						if (!isTooClose && usesExchange && exchange->Phase() == Combat::EExchangePhase::Waiting && exchange->WaitRemaining() <= 0) break;
						// Nor does she retreat past the further edge of the guard band
						if (!isTooClose && IsBeyondGuardBand()) break;
						if (footwork->TryStart(chosenMove)) { lastMove = chosenMove; switched = true; }
						break;
					case EFighterMove::SwitchFootwork:
						footwork->SetFootwork(footwork->Footwork() == EFootworkSet::Arched ? EFootworkSet::Planted : EFootworkSet::Arched);
						lastMove = decision.move;
						switched = true;
						break;
					case EFighterMove::Swing:
						// With the exchange, a swing waits for the exchange's turn. Without a dummy, a swing where she stands
						if (usesExchange)
						{
							break;
						}
						else if (decision.choice >= 0 && decision.choice < swingCount)
						{
							swingChoice = decision.choice;
							if (IsJabChinInReach() && IsFacingOpponentForAttack()) PlaySwing();
							lastMove = decision.move;
							switched = true;
						}
						break;
					case EFighterMove::ChangeGuard:
						// Unarmed guard changes are timed by her own switch interval instead
						if (decision.choice >= 0 && decision.choice < guardCount && !IsUnarmed())
						{
							guardChoice = decision.choice;
							lastMove = decision.move;
							switched = true;
						}
						break;
					default:
						break;
					}
					if (switched)
					{
						intentionClock = 0.0f;
						canSwitchIntention = false;
					}
				}
			}

			UpdateFootworkTraced(dt);
		}

		// The mass of the weapon, a rod and a lump that put its centre of mass at its balance, and of the gripping hands and forearms at the grips, in the weapon's frame (WeaponPoseMatrix)
		void BuildArmMass(const WeaponSettings& weapon)
		{
			using namespace Maths::Physics;
			armMass = MassProperties();
			const auto& physics = Weapons().armPhysics;
			float mass = weapon.mass > 0 ? weapon.mass : 1.2f;
			float length = max(0.01f, weapon.length);
			float balance = weapon.balanceAlong >= 0 ? min(weapon.balanceAlong, length) : length / 3.0f;
			Matrix4x4 identity = Matrix4x4::Identity();
			constexpr float ROD_SHARE = 0.6f; // Of the weapon's mass in the even rod, the rest in the lump
			AddSolidCylinder(armMass, mass * ROD_SHARE, WeaponPointAt(weapon, identity, 0), WeaponPointAt(weapon, identity, length), max(0.001f, weapon.radius));
			float lumpAlong = clamp((balance - ROD_SHARE * 0.5f * length) / (1.0f - ROD_SHARE), 0.0f, length);
			AddPointMass(armMass, mass * (1.0f - ROD_SHARE), WeaponPointAt(weapon, identity, lumpAlong));
			for (int32 j = 0; j < weapon.gripCount; j++)
			{
				AddPointMass(armMass, max(0.0f, physics.handMass), WeaponPointAt(weapon, identity, weapon.grips[j].along));
			}
		}

		// The weapon's frame from the body's centre of mass and orientation
		Matrix4x4 FrameOfArmBody() const
		{
			Matrix4x4 frame;
			Matrix4x4::FromQuat(armBody.orientation, frame);
			Vec3 offset{ 0, 0, 0 };
			TransformDirection(frame, armMass.centre, offset);
			frame.SetPosition(armBody.position - offset);
			return frame;
		}

		// The arms and weapon chase the intention, the frame the guard or swing and the solvers gave, as a rigid body driven by torque limited stable PD muscles at a fixed substep, with
		// gravity fed forward. The result is projected out of the floor and her body, in front of her trunk and within reach of both shoulders, and the velocity into those constraints taken out
		void StepArmPhysics(float dt, const WeaponSettings& weapon, Matrix4x4& frame, const Skinning::ISkeletonPose& pose, cr_m4x4 model)
		{
			using namespace Maths::Physics;
			const auto& physics = Weapons().armPhysics;
			BuildArmMass(weapon);

			Matrix4x4 intention = frame;
			if (!hasArmBody || armWeapon != weaponIndex)
			{
				simulatedFrame = intention;
				lastIntention = intention;
				armBody = RigidBodyState();
				hasArmBody = true;
				armWeapon = weaponIndex;
			}

			// The state from the frame it was left in, with the centre of mass of this frame's mass, which a slide through her hands moves
			TransformPosition(simulatedFrame, armMass.centre, armBody.position);
			Matrix4x4::GetRotationQuat(simulatedFrame, armBody.orientation);

			Vec3 fromCentre{ 0, 0, 0 };
			Vec3 toCentre{ 0, 0, 0 };
			TransformPosition(lastIntention, armMass.centre, fromCentre);
			TransformPosition(intention, armMass.centre, toCentre);
			Quat fromTurn;
			Quat toTurn;
			Matrix4x4::GetRotationQuat(lastIntention, fromTurn);
			Matrix4x4::GetRotationQuat(intention, toTurn);

			float feed = clamp(physics.velocityFeedForward, 0.0f, 1.0f) / max(dt, 1.0e-4f);
			RigidBodyDrive drive;
			drive.targetLinearVelocity = (toCentre - fromCentre) * feed;
			drive.targetAngularVelocity = GetRotationVector(fromTurn, toTurn) * feed;
			drive.muscle.frequencyHz = physics.frequencyHz;
			drive.muscle.dampingRatio = physics.dampingRatio;
			drive.muscle.maxForce = physics.maxForce;
			drive.muscle.maxTorque = physics.maxTorque;
			drive.gravityFeedForward = physics.gravityFeedForward;

			float rate = (float)clamp(physics.substepHz, 240, 1000);
			substeps = clamp((int32)ceilf(dt * rate), 1, 64);
			float h = dt / (float)substeps;
			isMuscleLimited = false;
			for (int32 k = 0; k < substeps; k++)
			{
				// The intention moves evenly through the frame, so the muscles see a smooth target at each substep
				float s = (float)(k + 1) / (float)substeps;
				drive.targetPosition = Lerp(fromCentre, toCentre, s);
				drive.targetOrientation = InterpolateRotations(fromTurn, toTurn, s);
				RigidBodyDriveResult result = StepDrivenRigidBody(armBody, armMass, drive, h);
				isMuscleLimited = isMuscleLimited || result.isForceLimited || result.isTorqueLimited;
			}

			Matrix4x4 projected = FrameOfArmBody();
			// The contacts the physics pose makes, which the lag of the arms can cause after the intention was solved clear: shown when the intention made none
			WeaponContact physicsContacts[MAX_CONTACTS];
			WeaponSolveResult physicsSolve = ResolveWeaponCollisions(weapon, projected, capsules, capsuleCount, 0.0f, Weapons().arena, physicsContacts, MAX_CONTACTS);
			KeepWeaponGripsInFront(weapon, projected, capsules, capsuleCount, Weapons().arena.clearance);
			BringGripsWithinReach(weapon, projected, pose, model);
			FitStaffGripSpacing(projected, pose, model);
			// The spacing may have changed, and with it the centre of mass
			if (auto* held = HeldWeapon())
			{
				BuildArmMass(*held);
			}

			Vec3 projectedCentre{ 0, 0, 0 };
			TransformPosition(projected, armMass.centre, projectedCentre);
			Quat projectedTurn;
			Matrix4x4::GetRotationQuat(projected, projectedTurn);
			ApplyPositionCorrection(armBody, projectedCentre, projectedTurn);

			if (solve.contactCount == 0 && physicsSolve.contactCount > 0)
			{
				solve = physicsSolve;
				for (int32 i = 0; i < physicsSolve.contactCount && i < MAX_CONTACTS; i++) contacts[i] = physicsContacts[i];
			}

			simulatedFrame = projected;
			lastIntention = intention;
			weaponLag = Length(projected.GetPosition() - intention.GetPosition());
			frame = projected;
		}

		// Her hips and lower torso turn against the change of the angular momentum of the arms and weapon about the vertical, through her pelvis, and spring back.
		// Her pelvis shifts so her centre of mass, her body at the pelvis and the arms and weapon, stays over the support polygon of her feet: the whole of each foot planted, the balls and toes arched
		void UpdateBalance(float dt, cr_m4x4 model)
		{
			using namespace Maths::Physics;
			const auto& b = Weapons().balance;
			if (!IsPhysicsOn() || !hasArmBody || !(dt > 0))
			{
				counterTurn = counterTurnRate = 0;
				hasLastSpin = false;
				balanceShift = Vec3{ 0, 0, 0 };
				return;
			}

			Vec3 pelvis = model.GetPosition() - balanceShift + Vec3{ 0, 0, b.pelvisHeight };
			float spin = GetAngularMomentum(armBody, armMass, pelvis).z;
			float reaction = hasLastSpin ? -(spin - lastSpin) / dt : 0.0f; // The torque the arms put on her trunk
			lastSpin = spin;
			hasLastSpin = true;
			float acceleration = b.trunkInertia > 0 ? reaction / b.trunkInertia : 0.0f;
			StepDampedSpring(counterTurn, counterTurnRate, 0.0f, b.counterFrequencyHz, b.counterDampingRatio, acceleration, dt);
			float maxTurn = fabsf(Radians(b.maxCounterTurn).radians);
			if (fabsf(counterTurn) > maxTurn)
			{
				counterTurn = counterTurn > 0 ? maxTurn : -maxTurn;
				counterTurnRate = 0;
			}

			if (!areFeetKnown) return;

			// The corners of the parts of her feet on the floor
			Vec2 corners[8];
			int32 n = 0;
			float heelLift = IsAIOn() ? footPose.heelLift : 0.0f;
			float back = heelLift > 0.005f ? -min(Weapons().footwork.ankleToBall - 0.02f, b.footLength - b.heelToAnkle) : b.heelToAnkle;
			float front = b.footLength - b.heelToAnkle;
			for (int32 i = 0; i < 2; i++)
			{
				Radians yaw = feetYaws[i];
				Vec2 ahead{ Cos(yaw), Sin(yaw) };
				Vec2 left{ -ahead.y, ahead.x };
				Vec2 a{ feetAnkles[i].x, feetAnkles[i].y };
				float w = 0.5f * b.footWidth;
				corners[n++] = Vec2{ a.x - ahead.x * back + left.x * w, a.y - ahead.y * back + left.y * w };
				corners[n++] = Vec2{ a.x - ahead.x * back - left.x * w, a.y - ahead.y * back - left.y * w };
				corners[n++] = Vec2{ a.x + ahead.x * front + left.x * w, a.y + ahead.y * front + left.y * w };
				corners[n++] = Vec2{ a.x + ahead.x * front - left.x * w, a.y + ahead.y * front - left.y * w };
			}
			Vec2 hull[9];
			int32 hullCount = GetConvexHull(corners, n, hull);

			Vec3 points[2] = { pelvis, armBody.position };
			float masses[2] = { max(1.0f, b.bodyMass), armMass.mass };
			Vec3 com = GetCentreOfMass(points, masses, 2);
			Vec2 comOnFloor{ com.x, com.y };
			Vec2 edge = GetClosestPointOfConvexPolygon(comOnFloor, hull, hullCount);

			// Moving her pelvis by s moves the centre of mass by s times her body's share of the mass
			float total = masses[0] + masses[1];
			Vec3 want{ (edge.x - comOnFloor.x) * total / masses[0], (edge.y - comOnFloor.y) * total / masses[0], 0 };
			float l = Length(want);
			float maxShift = max(0.0f, b.maxPelvisShift);
			if (l > maxShift && l > 0) want = want * (maxShift / l);
			float k = Maths::Smoothing::GetEaseFraction(b.pelvisShiftSeconds > 0 ? 1.0f / b.pelvisShiftSeconds : 0.0f, dt);
			balanceShift = Lerp(balanceShift, want, k);
		}

		[[nodiscard]] float WornHeelSlopeRad() const
		{
			if (!showSoles || solesSettings.upperStyle != Apparel::EShoeUpperStyle::HeeledShoe) return 0.0f;
			return Radians(Degrees{ clamp(solesSettings.heelSlope, 5.0f, 45.0f) }).radians;
		}

		[[nodiscard]] float HeelAnkleRise(int32 leg, float pitchRad) const
		{
			if (pitchRad <= 1.0e-4f) return 0.0f;
			float ballFwd = footBallForward[leg] > 1.0e-4f ? footBallForward[leg] : max(0.02f, Weapons().footwork.ankleToBall);
			return max(0.0f, ballFwd * sinf(pitchRad) - footAnkleZ[leg] * (1.0f - cosf(pitchRad)));
		}

		[[nodiscard]] float HeelAnkleForwardShift(int32 leg, float pitchRad) const
		{
			if (pitchRad <= 1.0e-4f) return 0.0f;
			float ballFwd = footBallForward[leg] > 1.0e-4f ? footBallForward[leg] : max(0.02f, Weapons().footwork.ankleToBall);
			return ballFwd * (1.0f - cosf(pitchRad)) + footAnkleZ[leg] * sinf(pitchRad);
		}

		[[nodiscard]] float WornHeelBodyRise() const
		{
			float heelRad = WornHeelSlopeRad();
			if (heelRad <= 1.0e-4f) return 0.0f;
			return 0.5f * (HeelAnkleRise(0, heelRad) + HeelAnkleRise(1, heelRad));
		}

		struct OneTwoJabTiming
		{
			float peak = 0.12f;       // Seconds into the swing at which the fist is fully out
			float retract = 0.135f;   // Seconds of the swing over which the fist then returns to the guard
		};

		bool IsQuickOneTwoJab() const
		{
			return oneTwoStep == EOneTwoStep::Jab && IsUnarmed() && !isCrosspieceJab;
		}

		// The one-two's lead jab snaps back to the guard as soon as it reaches its strike key, before the cross is thrown
		OneTwoJabTiming GetOneTwoJabTiming(const SwingSettings& sw) const
		{
			const auto& ai = Weapons().fighter;
			float dur = max(0.05f, sw.duration);
			OneTwoJabTiming t;
			t.peak = 0.55f * dur;
			for (int32 k = 0; k < sw.keyCount; k++)
			{
				if (sw.keys[k].phase == ESwingPhase::Strike)
				{
					t.peak = clamp(sw.keys[k].time, 0.0f, dur);
					break;
				}
			}
			t.peak += hasSwingFrom ? max(0.0f, sw.approach) : 0.0f;
			t.retract = clamp(ai.unarmedJabRetractSeconds, 0.04f, 0.40f) * clamp(ai.unarmedOneTwoJabSpeed, 0.5f, 3.0f);
			return t;
		}

		// The body of the authored jab. Her hips and shoulders turn in and her weight goes forward, the fist gathers speed all the way to the strike key and is still moving as it lands,
		// the locked arm stays in the target until the Duration ends, and the arm comes back ahead of the body over the Recovery
		void ComputeJabBodyDrive(UnarmedStrikeState& s, float poseSeconds, float strikeAt, float endAt, float recovery, int32 leadIdx, float leadSign) const
		{
			constexpr float HIP_TURN_DEG = 30.0f;
			constexpr float SPINE_TURN_DEG = 16.0f;
			constexpr float SHOULDER_TURN_DEG = 10.0f;
			constexpr float COIL_DEG = 8.0f;            // The hips wind up this far the other way while the lead foot is brought back
			constexpr float WEIGHT_FORWARD = 0.08f;     // Metres her pelvis moves into the punch
			constexpr float WEIGHT_BACK = 0.03f;        // Metres it sits back in the wind up
			constexpr float STEP_IN = 0.08f;            // Metres the lead foot lands ahead of the stance
			constexpr float HIPS_ARRIVE = 1.3f;         // The hips finish their turn at this multiple of the time to the strike, so they still drive the fist as it lands
			constexpr float ARM_BACK = 0.75f;           // The share of the recovery in which the arm is back in the guard, ahead of the body

			bool isStepping = jabBackStep > 0;
			float coil = isStepping ? Maths::SmoothStep01(swingSeconds / max(0.01f, jabPrepSeconds)) : 0.0f;
			float arm = 0.0f;
			float body = 0.0f;
			float foot = 0.0f;
			const bool quickOneTwo = IsQuickOneTwoJab();
			float retractionStart = quickOneTwo ? strikeAt : endAt;
			if (poseSeconds <= retractionStart)
			{
				float t = max(0.0f, poseSeconds / max(0.01f, strikeAt));
				arm = min(1.0f, t * t);
				body = Maths::SmoothStep01(t / HIPS_ARRIVE);
				foot = Maths::SmoothStep01(poseSeconds / max(0.01f, endAt));
				coil *= 1.0f - body;
			}
			else if (quickOneTwo && Swing() != nullptr)
			{
				// Back the whole way in UnarmedJabRetractSeconds, starting to return at once rather than easing out of the hold.
				// The body returns with the arm, so the cross starts from the guard
				float r = clamp((poseSeconds - retractionStart) / max(0.01f, GetOneTwoJabTiming(*Swing()).retract), 0.0f, 1.0f);
				float back = 1.0f - r;
				arm = back * back * (1.0f + r);
				float release = 1.0f - Maths::SmoothStep01(r);
				body = Maths::SmoothStep01(1.0f / HIPS_ARRIVE) * release;
				foot = Maths::SmoothStep01(retractionStart / max(0.01f, endAt)) * release;
				coil = 0.0f;
			}
			else
			{
				float r = clamp((poseSeconds - endAt) / max(0.01f, recovery), 0.0f, 1.0f);
				arm = 1.0f - Maths::SmoothStep01(r / ARM_BACK);
				body = 1.0f - Maths::SmoothStep01(r);
				foot = body;
				coil = 0.0f;
			}

			s.jabWeight = arm;
			s.hipYawDeg = leadSign * (COIL_DEG * coil - HIP_TURN_DEG * body);
			s.spineTwistDeg = -leadSign * SPINE_TURN_DEG * body;
			s.jabShoulderTurnDeg = -leadSign * SHOULDER_TURN_DEG * body;
			s.punchChestTurnDeg = s.hipYawDeg + s.spineTwistDeg;
			s.pelvisShiftX = WEIGHT_FORWARD * body - WEIGHT_BACK * coil;

			if (!isStepping) return;
			s.punchStepLeg = leadIdx;
			if (swingSeconds < jabPrepSeconds)
			{
				float back = Maths::SmoothStep01(swingSeconds / max(0.01f, jabPrepSeconds));
				s.punchStep = -jabBackStep * back;
				s.punchStepLift = 0.04f * sinf(3.14159265f * back);
			}
			else if (poseSeconds <= endAt)
			{
				s.punchStep = Lerp(-jabBackStep, STEP_IN, foot);
				s.punchStepLift = 0.04f * sinf(3.14159265f * foot);
			}
			else
			{
				s.punchStep = STEP_IN * foot;
				s.punchStepLift = 0.015f * sinf(3.14159265f * foot);
			}
		}

		static cstr OneTwoConfirmName(EOneTwoConfirm c)
		{
			switch (c)
			{
			case EOneTwoConfirm::Pending: return "Pending";
			case EOneTwoConfirm::Blocked: return "Blocked";
			case EOneTwoConfirm::Slipped: return "Slipped";
			case EOneTwoConfirm::GuardShift: return "GuardShift";
			case EOneTwoConfirm::Clean: return "Clean";
			case EOneTwoConfirm::Missed: return "Missed";
			default: return "None";
			}
		}

		// Watches the jab of a one-two, launches the cross part way through the jab's retraction, and ends the cross
		void AdvanceOneTwo(float dt)
		{
			if (oneTwoStep == EOneTwoStep::None) return;
			auto& ai = Weapons().fighter;
			if (oneTwoStep == EOneTwoStep::Jab)
			{
				if (opponent)
				{
					auto opt = opponent->reactiveDefence.option;
					if (opt == EReactiveDefenceOption::Block && opponent->reactiveDefence.parryWeight > 0.15f)
					{
						oneTwoConfirm = EOneTwoConfirm::Blocked;
						oneTwoBlockArm = opponent->reactiveDefence.blockArm;
					}
					else if (oneTwoConfirm == EOneTwoConfirm::Pending && (opt == EReactiveDefenceOption::Slip || opt == EReactiveDefenceOption::Weave || opt == EReactiveDefenceOption::EvadeBack || opt == EReactiveDefenceOption::EvadeSide))
					{
						oneTwoConfirm = EOneTwoConfirm::Slipped;
					}
					else if (oneTwoConfirm == EOneTwoConfirm::Pending && oneTwoOpponentGuard >= 0 && opponent->guardChoice != oneTwoOpponentGuard)
					{
						oneTwoConfirm = EOneTwoConfirm::GuardShift;
					}
					if (opponent->unarmedBlockRecoil > 0.2f && oneTwoConfirm != EOneTwoConfirm::Clean)
					{
						oneTwoConfirm = EOneTwoConfirm::Blocked;
						if (oneTwoBlockArm < 0) oneTwoBlockArm = opponent->reactiveDefence.blockArm;
					}
				}
				if (score.hits > oneTwoHitsAtStart) oneTwoConfirm = EOneTwoConfirm::Clean;

				auto* sw = Swing();
				if (sw && isSwinging)
				{
					float dur = max(0.05f, sw->duration);
					float rec = max(0.05f, sw->recovery);
					float share = clamp(ai.unarmedOneTwoCrossShare, 0.05f, 0.95f);
					float launchAt = dur + share * rec;
					if (IsQuickOneTwoJab())
					{
						// Throw the cross as the lead hand reaches the guard. The jab is back before the cross takes over, so it does not snap
						const OneTwoJabTiming timing = GetOneTwoJabTiming(*sw);
						float returnedAt = timing.peak + timing.retract;
						// A CrossShare above the default lets the cross wait a little longer
						constexpr float DEFAULT_CROSS_SHARE = 0.50f;   // Default of UnarmedOneTwoCrossShare
						launchAt = returnedAt + max(0.0f, share - DEFAULT_CROSS_SHARE) * timing.retract;
					}
					if (swingSeconds >= launchAt)
					{
						if (oneTwoConfirm == EOneTwoConfirm::Pending) oneTwoConfirm = EOneTwoConfirm::Missed;
						oneTwoStep = EOneTwoStep::Cross;
						oneTwoCrossSeconds = 0.0f;
						oneTwoForceScale = clamp(ai.unarmedOneTwoCrossForce, 0.2f, 3.0f);
						isStrikeResolved = false;
						oneTwoCrossAimSet = false;
					}
				}
			}
			else if (oneTwoStep == EOneTwoStep::Cross)
			{
				oneTwoCrossSeconds += max(0.0f, dt);
				float contactAt = max(0.06f, ai.unarmedOneTwoCrossSeconds);
				if (oneTwoCrossSeconds < contactAt * 0.45f) phase = ESwingPhase::WindUp;
				else if (oneTwoCrossSeconds <= contactAt + 0.04f) phase = ESwingPhase::Strike;
				else phase = ESwingPhase::Recovery;
				float crossEnd = max(0.06f, ai.unarmedOneTwoCrossSeconds) + max(0.06f, ai.unarmedOneTwoCrossRecovery);
				if (oneTwoCrossSeconds >= crossEnd)
				{
					oneTwoStep = EOneTwoStep::None;
					oneTwoForceScale = 1.0f;
					isSwinging = false;
					phase = ESwingPhase::None;
				}
			}
		}

		// Computes limb targets and body mechanics for an active unarmed kickboxing move
		UnarmedStrikeState ComputeUnarmedStrikeState(cr_vec3 carry, cr_vec3 aim) const
		{
			UnarmedStrikeState s;
			if ((!IsUnarmed() && !isCrosspieceJab) || !isSwinging) return s;
			auto* sw = Swing();
			if (!sw || sw->unarmedMove == EUnarmedMove::None) return s;
			float poseSeconds = jabPrepSeconds > 0 ? max(0.0f, swingSeconds - jabPrepSeconds) : swingSeconds;

			float dur = max(0.05f, sw->duration);
			float rec = max(0.05f, sw->recovery);
			float u = 0.0f;
			float tNorm = clamp(poseSeconds / dur, 0.0f, 1.0f);
			if (poseSeconds <= dur)
			{
				u = Maths::SmoothStep01(tNorm / 0.25f);
			}
			else
			{
				float r = clamp((poseSeconds - dur) / rec, 0.0f, 1.0f);
				u = 1.0f - Maths::SmoothStep01(r);
			}
			float strikePeak = poseSeconds <= dur ? sinf(tNorm * 3.14159265f) : 0.0f;

			// A punch's hip turn: in by the strike key, held through the follow-through, and out over the recovery with the arm
			float approachSecondsForPunch = hasSwingFrom ? max(0.0f, sw->approach) : 0.0f;
			float strikeAt = approachSecondsForPunch + 0.55f * dur;
			for (int32 k = 0; k < sw->keyCount; k++)
			{
				if (sw->keys[k].phase == ESwingPhase::Strike)
				{
					strikeAt = approachSecondsForPunch + clamp(sw->keys[k].time, 0.0f, dur);
					break;
				}
			}
			float punchDrive = 0.0f;
			if (poseSeconds <= dur)
			{
				punchDrive = Maths::SmoothStep01(poseSeconds / max(0.01f, strikeAt));
			}
			else
			{
				punchDrive = 1.0f - Maths::SmoothStep01(clamp((poseSeconds - dur) / rec, 0.0f, 1.0f));
			}

			bool isLeftLead = stance.lead == EWeaponHand::Left;
			float leadSign = isLeftLead ? 1.0f : -1.0f;
			int32 leadIdx = isLeftLead ? 0 : 1;
			int32 rearIdx = 1 - leadIdx;

			Vec3 hold = weaponPose.hold;
			// A kick's keys are the foot. After the last key the weapon hold returns to the guard, which is up by the hands,
			// so using it as the ankle target lifts the kicking leg into a high chamber instead of putting the foot down.
			// Keep the last key, and let the kick weight bring the foot back to the stance over the recovery.
			bool isKickMove = sw->unarmedMove == EUnarmedMove::LowKick || sw->unarmedMove == EUnarmedMove::RoundhouseKick || sw->unarmedMove == EUnarmedMove::HighKick;
			if (isKickMove && sw->keyCount > 0)
			{
				const auto& lastKey = sw->keys[sw->keyCount - 1];
				float approachSeconds = hasSwingFrom ? max(0.0f, sw->approach) : 0.0f;
				float lastKeyTime = approachSeconds + clamp(lastKey.time, 0.0f, max(0.0f, sw->duration));
				if (poseSeconds > lastKeyTime)
				{
					hold = lastKey.hold;
					hold.z -= stance.crouch;
				}
			}
			if (!isLeftLead) hold.y = -hold.y;
			Vec3 target = hold + carry + aim;

			s.isActive = true;
			s.move = sw->unarmedMove;
			switch (sw->unarmedMove)
			{
			case EUnarmedMove::StraightJab:
				{
					int32 jabArm = leadIdx;
					if (isCrosspieceJab)
					{
						if (auto* wep = Weapon())
						{
							float bestAlong = -1.0f;
							for (int32 gi = 0; gi < wep->gripCount; gi++)
							{
								if (wep->grips[gi].along > bestAlong)
								{
									bestAlong = wep->grips[gi].along;
									jabArm = (int32)wep->grips[gi].hand;
								}
							}
						}
					}
				if (hasJabPose && jabArm >= 0 && jabArm < 2 && !jabVariants[jabArm].empty())
				{
					// Guard to Jab-Final over the jab Duration, then Jab-Final back to the guard over the Recovery. The procedural jab's arm, hip and spine motion is left out, so the blend starts from the guard
					float approachSec = hasSwingFrom ? max(0.0f, sw->approach) : 0.0f;
					float contactAt = approachSec + dur;
					float ku = 0.0f;
					if (poseSeconds <= contactAt)
					{
						ku = Maths::SmoothStep01(clamp((poseSeconds - approachSec) / dur, 0.0f, 1.0f));
					}
					else
					{
						ku = 1.0f - Maths::SmoothStep01(clamp((poseSeconds - contactAt) / rec, 0.0f, 1.0f));
					}
					s.punchArm = jabArm;
					s.useJabKeyframe = true;
					if (!isCrosspieceJab)
					{
						ComputeJabBodyDrive(s, poseSeconds, strikeAt, contactAt, rec, leadIdx, leadSign);
						break;
					}
					s.jabWeight = ku;
					if (jabBackStep > 0)
					{
						// The lead foot brought back behind the rear foot first still steps back, and comes forward to the stance as the jab goes out
						s.punchStepLeg = leadIdx;
						if (swingSeconds < jabPrepSeconds)
						{
							float prepU = Maths::SmoothStep01(swingSeconds / max(0.01f, jabPrepSeconds));
							s.punchStep = -jabBackStep * prepU;
							s.punchStepLift = 0.04f * sinf(3.14159265f * clamp(prepU, 0.0f, 1.0f));
						}
						else if (poseSeconds <= dur)
						{
							s.punchStep = -jabBackStep * (1.0f - ku);
							s.punchStepLift = 0.04f * sinf(3.14159265f * clamp(ku, 0.0f, 1.0f));
						}
					}
					break;
				}
				s.punchArm = jabArm;
				if (IsAIOn() && TryGetTargetChin(s.chinAim)) s.hasChinAim = true;
				s.punchWeight = u;
				s.punchTarget = target;
				// The lead hip turns the lead shoulder forward: a turn to her right for a left lead
				s.hipYawDeg = -26.0f * leadSign * punchDrive;
				s.spineTwistDeg = -14.0f * leadSign * punchDrive;
				s.spineLeanDeg = 5.0f * punchDrive;
				s.punchLock = punchDrive;
				s.punchChestTurnDeg = s.hipYawDeg + s.spineTwistDeg;
				s.punchStepLeg = leadIdx;
				s.punchStep = 0.16f * punchDrive;
				s.punchStepLift = 0.035f * sinf(3.14159265f * clamp(punchDrive, 0.0f, 1.0f));
				if (jabBackStep > 0)
				{
					// The lead foot was brought back behind the rear foot first. It comes forward to the stance with the hip twist,
					// and stays there over the recovery
					if (swingSeconds < jabPrepSeconds)
					{
						float prepU = Maths::SmoothStep01(swingSeconds / max(0.01f, jabPrepSeconds));
						s.punchStep = -jabBackStep * prepU;
						s.punchStepLift = 0.04f * sinf(3.14159265f * clamp(prepU, 0.0f, 1.0f));
					}
					else if (poseSeconds <= dur)
					{
						s.punchStep = -jabBackStep * (1.0f - punchDrive);
						s.punchStepLift = 0.04f * sinf(3.14159265f * clamp(punchDrive, 0.0f, 1.0f));
					}
					else
					{
						s.punchStep = 0;
						s.punchStepLift = 0;
					}
				}
				}
				break;
			case EUnarmedMove::Uppercut:
				{
					// A rear-hand uppercut: the rear side loads with a short dip, then the legs and hips drive the body up and round through the hit.
					// The feet stay planted: the rear foot is not brought forward
					s.punchArm = rearIdx;
					s.punchWeight = u;
					s.punchTarget = target;
					float loadAt = 0.36f * strikeAt;
					for (int32 k = 0; k < sw->keyCount; k++)
					{
						if (sw->keys[k].phase == ESwingPhase::WindUp)
						{
							loadAt = approachSecondsForPunch + clamp(sw->keys[k].time, 0.01f, dur);
							break;
						}
					}
					if (loadAt >= strikeAt) loadAt = 0.5f * strikeAt;
					// The body and hips keep driving through the strike and finish at the follow-through, so nothing stops at the hit
					float followAt = -1.0f;
					for (int32 k = 0; k < sw->keyCount; k++)
					{
						if (sw->keys[k].phase == ESwingPhase::FollowThrough)
						{
							followAt = approachSecondsForPunch + clamp(sw->keys[k].time, 0.0f, dur);
							break;
						}
					}
					if (followAt <= strikeAt) followAt = strikeAt + 0.5f * max(0.01f, dur - strikeAt);
					float drive = 0.0f;
					if (poseSeconds <= followAt)
					{
						drive = Maths::SmoothStep01(poseSeconds / max(0.01f, followAt));
					}
					else if (poseSeconds <= dur)
					{
						drive = 1.0f;
					}
					else
					{
						drive = 1.0f - Maths::SmoothStep01(clamp((poseSeconds - dur) / rec, 0.0f, 1.0f));
					}
					constexpr float LOAD_CROUCH = 0.06f;   // How far the body dips as the rear side loads, metres
					constexpr float DRIVE_RISE = 0.05f;    // How far the legs drive the body up through the hit, above the stance, metres
					if (poseSeconds <= loadAt)
					{
						s.crouchDelta = LOAD_CROUCH * Maths::SmoothStep01(poseSeconds / max(0.01f, loadAt));
					}
					else if (poseSeconds <= followAt)
					{
						float rise = Maths::SmoothStep01((poseSeconds - loadAt) / max(0.01f, followAt - loadAt));
						s.crouchDelta = Lerp(LOAD_CROUCH, -DRIVE_RISE, rise);
					}
					else if (poseSeconds <= dur)
					{
						s.crouchDelta = -DRIVE_RISE;
					}
					else
					{
						float back = Maths::SmoothStep01(clamp((poseSeconds - dur) / rec, 0.0f, 1.0f));
						s.crouchDelta = -DRIVE_RISE * (1.0f - back);
					}
					// The rear hip turns the rear shoulder forward, and keeps turning through the hit
					s.hipYawDeg = 44.0f * leadSign * drive;
					s.spineTwistDeg = 26.0f * leadSign * drive;
					s.spineLeanDeg = -3.0f * drive;
					s.punchLock = 0.0f;
					s.punchChestTurnDeg = s.hipYawDeg + s.spineTwistDeg;
					s.punchStepLeg = -1;
					s.punchStep = 0.0f;
					s.punchStepLift = 0.0f;
				}
				break;
			case EUnarmedMove::LowKick:
				if (hasLowKickPose && lowKickVariants[rearIdx].isValid)
				{
					float approachSec = hasSwingFrom ? max(0.0f, sw->approach) : 0.0f;
					float contactAt = approachSec + dur;
					float ku = 0.0f;
					if (poseSeconds <= contactAt)
					{
						ku = IsAIOn() && isAttacking ? StrikeThroughTiming((poseSeconds - approachSec) / dur) : Maths::SmoothStep01(clamp((poseSeconds - approachSec) / dur, 0.0f, 1.0f));
					}
					else
					{
						ku = 1.0f - Maths::SmoothStep01(clamp((poseSeconds - contactAt) / rec, 0.0f, 1.0f));
					}
					s.kickLeg = rearIdx;
					s.supportLeg = leadIdx;
					s.kickWeight = ku;
					s.kickExtension = ku;
					s.useLowKickKeyframe = true;
					s.lowKickWeight = ku;
				}
				else
				{
					s.kickLeg = rearIdx;
					s.supportLeg = leadIdx;
					s.kickWeight = u;
					s.kickExtension = strikePeak;
					s.kickTarget = target;
					s.supportFootPivotDeg = 65.0f * leadSign * u;
					s.hipYawDeg = 62.0f * leadSign * u;
					s.pelvisShiftY = 0.10f * leadSign * u;
					s.spineTwistDeg = -22.0f * leadSign * u;
					s.spineRollLeftDeg = 18.0f * leadSign * u;
					s.spineLeanDeg = -5.0f * u;
					s.rearArmCounter = u;
				}
				break;
			case EUnarmedMove::RoundhouseKick:
				if (hasRoundhousePoses && roundhousePrepVariants[rearIdx].isValid && roundhouseFinalVariants[rearIdx].isValid)
				{
					// Guard to roundhouse-prep at 0.2 s, roundhouse-prep to roundhouse-prep-to-final at 0.25 s (when present),
					// roundhouse-prep-to-final to roundhouse-final at 0.3 s, then roundhouse-final back to the guard over the Recovery
					float approachSec = hasSwingFrom ? max(0.0f, sw->approach) : 0.0f;
					float contactAt = approachSec + dur;
					float prepAt = approachSec + ROUNDHOUSE_PREP_SHARE * dur;
					float midAt = approachSec + ROUNDHOUSE_MID_SHARE * dur;
					bool useMid = hasRoundhouseMidPose && roundhouseMidVariants[rearIdx].isValid;
					float ku = 0.0f;
					int32 fromFrame = 0;
					int32 toFrame = 0;
					float blend = 0.0f;
					if (poseSeconds <= prepAt)
					{
						ku = Maths::SmoothStep01(clamp((poseSeconds - approachSec) / max(0.001f, prepAt - approachSec), 0.0f, 1.0f));
						fromFrame = 0;
						toFrame = 0;
						blend = 0.0f;
					}
					else if (useMid && poseSeconds <= midAt)
					{
						ku = 1.0f;
						fromFrame = 0;
						toFrame = 1;
						blend = Maths::SmoothStep01(clamp((poseSeconds - prepAt) / max(0.001f, midAt - prepAt), 0.0f, 1.0f));
					}
					else if (useMid && poseSeconds <= contactAt)
					{
						ku = 1.0f;
						fromFrame = 1;
						toFrame = 2;
						blend = IsAIOn() && isAttacking ? StrikeThroughTiming((poseSeconds - midAt) / max(0.001f, contactAt - midAt)) : Maths::SmoothStep01(clamp((poseSeconds - midAt) / max(0.001f, contactAt - midAt), 0.0f, 1.0f));
					}
					else if (!useMid && poseSeconds <= contactAt)
					{
						ku = 1.0f;
						fromFrame = 0;
						toFrame = 2;
						blend = IsAIOn() && isAttacking ? StrikeThroughTiming((poseSeconds - prepAt) / max(0.001f, contactAt - prepAt)) : Maths::SmoothStep01(clamp((poseSeconds - prepAt) / max(0.001f, contactAt - prepAt), 0.0f, 1.0f));
					}
					else
					{
						ku = 1.0f - Maths::SmoothStep01(clamp((poseSeconds - contactAt) / rec, 0.0f, 1.0f));
						fromFrame = 2;
						toFrame = 2;
						blend = 0.0f;
					}
					s.kickLeg = rearIdx;
					s.supportLeg = leadIdx;
					s.kickWeight = ku;
					s.kickExtension = ku;
					s.useRoundhouseKeyframes = true;
					s.lowKickWeight = ku;
					s.roundhouseFromFrame = fromFrame;
					s.roundhouseToFrame = toFrame;
					s.roundhouseBlend = blend;
					break;
				}
				s.kickLeg = rearIdx;
				s.supportLeg = leadIdx;
				s.kickWeight = u;
				s.kickExtension = strikePeak;
				s.kickTarget = target;
				s.supportFootPivotDeg = 55.0f * leadSign * u;
				s.hipYawDeg = 48.0f * leadSign * u;
				s.pelvisShiftY = 0.09f * leadSign * u;
				s.spineRollLeftDeg = 18.0f * leadSign * u;
				s.spineLeanDeg = -4.0f * u;
				s.rearArmCounter = u;
				break;
			case EUnarmedMove::HighKick:
				if (hasHighKickPose && highKickVariants[rearIdx].isValid)
				{
					// Guard to High-Kick-Better over the swing Duration, then High-Kick-Better back to the guard over the Recovery
					float approachSec = hasSwingFrom ? max(0.0f, sw->approach) : 0.0f;
					float contactAt = approachSec + dur;
					float ku = 0.0f;
					if (poseSeconds <= contactAt)
					{
						ku = IsAIOn() && isAttacking ? StrikeThroughTiming((poseSeconds - approachSec) / dur) : Maths::SmoothStep01(clamp((poseSeconds - approachSec) / dur, 0.0f, 1.0f));
					}
					else
					{
						ku = 1.0f - Maths::SmoothStep01(clamp((poseSeconds - contactAt) / rec, 0.0f, 1.0f));
					}
					s.kickLeg = rearIdx;
					s.supportLeg = leadIdx;
					s.kickWeight = ku;
					s.kickExtension = ku;
					s.useHighKickKeyframe = true;
					s.lowKickWeight = ku;
					break;
				}
				s.kickLeg = rearIdx;
				s.supportLeg = leadIdx;
				s.kickWeight = u;
				s.kickExtension = strikePeak;
				s.kickTarget = target;
				s.supportFootPivotDeg = 65.0f * leadSign * u;
				s.hipYawDeg = 58.0f * leadSign * u;
				s.pelvisShiftY = 0.11f * leadSign * u;
				s.spineRollLeftDeg = 26.0f * leadSign * u;
				s.spineLeanDeg = -8.0f * u;
				s.rearArmCounter = u;
				break;
			default:
				s.isActive = false;
				break;
			}
			if (oneTwoStep == EOneTwoStep::Jab && s.isActive)
			{
				// Without the authored jab pose, the procedural jab returns on the same quick timing
				if (IsQuickOneTwoJab() && !s.useJabKeyframe && sw->unarmedMove == EUnarmedMove::StraightJab && poseSeconds > GetOneTwoJabTiming(*sw).peak)
				{
					const OneTwoJabTiming timing = GetOneTwoJabTiming(*sw);
					float r = clamp((poseSeconds - timing.peak) / max(0.01f, timing.retract), 0.0f, 1.0f);
					float back = 1.0f - r;
					s.punchWeight = back * back * (1.0f + r);
					float body = 1.0f - Maths::SmoothStep01(r);
					s.punchLock = body;
					s.hipYawDeg = -26.0f * leadSign * body;
					s.spineTwistDeg = -14.0f * leadSign * body;
					s.spineLeanDeg = 5.0f * body;
					s.punchChestTurnDeg = s.hipYawDeg + s.spineTwistDeg;
				}
				// The one-two jab is fast and weak: it does not drive the body as far as a plain jab
				float weak = clamp(Weapons().fighter.unarmedOneTwoJabForce, 0.05f, 1.0f);
				s.jabWeight *= Lerp(0.72f, 1.0f, weak);
				s.punchWeight *= Lerp(0.72f, 1.0f, weak);
				s.hipYawDeg *= weak;
				s.spineTwistDeg *= weak;
			}
			if (oneTwoStep == EOneTwoStep::Cross)
			{
				// Rear-hand cross: the rear heel pivots and the hips and shoulders turn through the blow
				bool crossLeftLead = stance.lead == EWeaponHand::Left;
				float crossLeadSign = crossLeftLead ? 1.0f : -1.0f;
				int32 crossRearIdx = crossLeftLead ? 1 : 0;
				float contact = max(0.06f, Weapons().fighter.unarmedOneTwoCrossSeconds);
				float recovery = max(0.06f, Weapons().fighter.unarmedOneTwoCrossRecovery);
				float drive = 0.0f;
				if (oneTwoCrossSeconds <= contact) drive = Maths::SmoothStep01(oneTwoCrossSeconds / contact);
				else drive = 1.0f - Maths::SmoothStep01(clamp((oneTwoCrossSeconds - contact) / recovery, 0.0f, 1.0f));
				s = UnarmedStrikeState();
				s.isActive = true;
				s.move = EUnarmedMove::StraightJab;
				s.punchArm = crossRearIdx;
				s.straightRearPunch = true;
				s.punchWeight = drive;
				s.punchLock = drive;
				s.punchTarget = target;
				// The rear hip turns the rear shoulder forward, the opposite way to the lead jab
				s.hipYawDeg = 38.0f * crossLeadSign * drive;
				s.spineTwistDeg = 22.0f * crossLeadSign * drive;
				s.spineLeanDeg = 4.0f * drive;
				s.punchChestTurnDeg = s.hipYawDeg + s.spineTwistDeg;
				s.supportLeg = crossRearIdx;
				s.supportFootPivotDeg = 42.0f * crossLeadSign * drive;
				s.pelvisShiftX = 0.06f * drive;
			}
			return s;
		}

		// How far the swing's lunge carries her body forward. A staff lunge steps the lead foot by the lunge and her body follows by a share of it
		float BodyLunge() const
		{
			return isStaffLungeStep ? staffLegLunge * 0.45f : lunge;
		}

		// Poses her legs, spine and arms for the weapon frame, and solves the rig. A preview does not advance the easing of the rig
		// The hand of unarmed guard choice g, from the kickboxing guard target already worked out for this arm
			Vec3 UnarmedGuardHand(int32 g, bool isLeadArm, cr_vec3 shoulder, cr_vec3 forward, cr_vec3 sideAxis, cr_vec3 kickboxing) const
			{
				if (g < 0 || g >= guardCount) return kickboxing;
				cstr name = Weapons().guards[guardIndices[g]].name.c_str();
				if (Eq(name, "BoxingHighGuard"))
				{
					// Both gloves up at the temples, elbows tucked in
					return isLeadArm
						? (shoulder + forward * 0.22f + sideAxis * 0.05f + Vec3{ 0.0f, 0.0f, 0.11f })
						: (shoulder + forward * 0.18f - sideAxis * 0.03f + Vec3{ 0.0f, 0.0f, 0.12f });
				}
				if (Eq(name, "PhillyShell"))
				{
					// Lead arm low across the body over the ribs, rear hand at the chin
					return isLeadArm
						? (shoulder + forward * 0.20f - sideAxis * 0.17f + Vec3{ 0.0f, 0.0f, -0.17f })
						: (shoulder + forward * 0.20f - sideAxis * 0.02f + Vec3{ 0.0f, 0.0f, 0.08f });
				}
				if (Eq(name, "LongGuard"))
				{
					// Lead arm stretched out toward the opponent's face, rear hand at the chin
					return isLeadArm
						? (shoulder + forward * 0.48f + sideAxis * 0.03f + Vec3{ 0.0f, 0.0f, 0.04f })
						: (shoulder + forward * 0.18f - sideAxis * 0.03f + Vec3{ 0.0f, 0.0f, 0.09f });
				}
				if (Eq(name, "PeekabooGuard"))
				{
					// Both gloves together in front of the cheeks, elbows tight to the ribs, chin tucked
					return isLeadArm
						? (shoulder + forward * 0.19f - sideAxis * 0.07f + Vec3{ 0.0f, 0.0f, 0.10f })
						: (shoulder + forward * 0.17f - sideAxis * 0.06f + Vec3{ 0.0f, 0.0f, 0.10f });
				}
				if (Eq(name, "CrossGuard"))
				{
					// Forearms crossed in front of the face, lead forearm outside, hands high
					return isLeadArm
						? (shoulder + forward * 0.24f - sideAxis * 0.12f + Vec3{ 0.0f, 0.0f, 0.09f })
						: (shoulder + forward * 0.20f - sideAxis * 0.10f + Vec3{ 0.0f, 0.0f, 0.05f });
				}
				if (Eq(name, "HandsDownGuard"))
				{
					// Lead hand low by the lead hip, inviting the attack, rear hand at the chin
					return isLeadArm
						? (shoulder + forward * 0.14f + sideAxis * 0.08f + Vec3{ 0.0f, 0.0f, -0.30f })
						: (shoulder + forward * 0.18f - sideAxis * 0.02f + Vec3{ 0.0f, 0.0f, 0.09f });
				}
				return kickboxing;
			}

			// The offset from her shoulder, facing space, of one unarmed guard hand: guard g, or the relaxed arms hanging by her sides for -1
			Vec3 UnarmedGuardOffset(int32 g, int32 arm, cr_vec3 shoulder, cr_vec3 forward, cr_vec3 sideAxis, bool isLeftLead) const
			{
				bool isLeadArm = (arm == 0) == isLeftLead;
				Vec3 kickboxing = isLeadArm
					? (forward * 0.34f + sideAxis * 0.02f + Vec3{ 0.0f, 0.0f, -0.02f })
					: (forward * 0.24f - sideAxis * 0.05f + Vec3{ 0.0f, 0.0f, -0.01f });
				if (g < 0)
				{
					// Relaxed: the arm hangs by her side, the hand a little ahead of the hip and out from the thigh
					constexpr float RELAXED_AHEAD = 0.05f;   // Metres ahead of the shoulder
					constexpr float RELAXED_OUT = 0.07f;     // Metres out from the shoulder
					constexpr float RELAXED_DROP = 0.50f;    // Metres below the shoulder, short of a straight arm
					return forward * RELAXED_AHEAD + sideAxis * RELAXED_OUT + Vec3{ 0.0f, 0.0f, -RELAXED_DROP };
				}
				return UnarmedGuardHand(g, isLeadArm, shoulder, forward, sideAxis, shoulder + kickboxing) - shoulder;
			}

			// Where her guard hand was drawn, as an offset from its shoulder, after every correction of the last frame
			bool TryGetDrawnHandOffset(int32 arm, OUT Vec3& offset) const
			{
				auto* pose = BodyPose();
				if (!pose || handBones[arm] < 0 || shoulderBones[arm] < 0 || handBones[arm] >= pose->BoneCount() || shoulderBones[arm] >= pose->BoneCount()) return false;
				Matrix4x4 modelToWorld = placement * lastModel;
				Matrix4x4 worldToFacing = InvertMatrix(modelToWorld);
				Vec3 shoulder = TransformPosition(worldToFacing, (modelToWorld * pose->GetBoneWorld(shoulderBones[arm])).GetPosition());
				Vec3 hand = TransformPosition(worldToFacing, (modelToWorld * pose->GetBoneWorld(handBones[arm])).GetPosition());
				offset = hand - shoulder;
				return true;
			}

			// The drawn hand offset is the difference of two bone positions in skeleton space. The guard offsets are applied in facing space,
			// which lastModel turns the skeleton into, so the drawn offset is turned the same way before it is used as a start.
			Vec3 DrawnOffsetInFacing(cr_vec3 skeletonOffset) const
			{
				return TransformDirection(lastModel, skeletonOffset);
			}

			// The distance to the opponent's post, less her travel, inside which the opponent could reach her with a kick: the opponent's standing reach
			// (kicks included) plus UnarmedRelaxKickMargin. She keeps her guard, and does not taunt, inside it
			float KickRangeLimit() const
			{
				auto* other = OtherFighter();
				float reach = (other && other->measuredReach > 0.0f) ? other->measuredReach : measuredReach;
				if (reach <= 0.0f) reach = 1.02f; // Metres, a standing reach before it is measured
				return reach + max(0.0f, Weapons().fighter.unarmedRelaxKickMargin);
			}

			// The next number, 0 to 1, of her own arm-timing sequence
			float NextArmRandom(UnarmedGuardMotion& m)
			{
				m.personalityRng = m.personalityRng * 1664525u + 1013904223u;
				return (float)(m.personalityRng >> 8) * (1.0f / 16777216.0f);
			}

			// Rolls her own timing once: how long she holds back a drop or raise of her arms, how far her relax distances move, and each arm's spring frequency
			void EnsureArmPersonality(UnarmedGuardMotion& m)
			{
				if (m.hasPersonality) return;
				auto& ai = Weapons().fighter;
				uint32 seed = ai.seed != 0 ? ai.seed : 0x5EED1234u;
				if (host) seed += OPPONENT_SEED_OFFSET; // The opponent's timing differs from hers even when the seed is 0
				m.personalityRng = seed * 2654435761u + 0x9E3779B9u;
				for (int32 k = 0; k < 4; k++) NextArmRandom(m);
				m.relaxDelay = max(0.0f, ai.unarmedFighterRelaxDelayMax) * NextArmRandom(m);
				float spread = max(0.0f, ai.unarmedFighterRelaxSpread);
				m.relaxOutShift = spread * (2.0f * NextArmRandom(m) - 1.0f);
				m.relaxInShift = spread * (2.0f * NextArmRandom(m) - 1.0f);
				float hzSpread = clamp(ai.unarmedArmSpringSpread, 0.0f, 0.6f);
				// One arm a little quicker than the base frequency and the other a little slower, so the two never settle alike
				float quicker = 0.5f + 0.5f * NextArmRandom(m);
				int32 fastArm = NextArmRandom(m) < 0.5f ? 0 : 1;
				m.armHzScale[fastArm] = 1.0f + hzSpread * quicker;
				m.armHzScale[1 - fastArm] = 1.0f - hzSpread * quicker;
				m.hasPersonality = true;
			}

			// A change of the guard motion's target: each arm sets off for it in its own time. One arm, chosen at random, goes at once or nearly so,
			// and the other follows after UnarmedArmLagMinSeconds to UnarmedArmLagMaxSeconds
			void ScheduleArmChanges(UnarmedGuardMotion& m)
			{
				auto& ai = Weapons().fighter;
				float lo = clamp(ai.unarmedArmLagMinSeconds, 0.0f, 1.0f);
				float hi = clamp(ai.unarmedArmLagMaxSeconds, lo, 1.0f);
				int32 first = NextArmRandom(m) < 0.5f ? 0 : 1;
				float firstDelay = 0.5f * lo * NextArmRandom(m);
				float secondDelay = lo + (hi - lo) * NextArmRandom(m);
				for (int32 i = 0; i < 2; i++)
				{
					if (m.armChase[i] == m.toGuard && !m.armWaiting[i]) continue;
					m.armDelay[i] = (i == first) ? firstDelay : secondDelay;
					m.armWaiting[i] = true;
				}
			}

			// Retargets her unarmed guard hands toward guard g, or the relaxed arms for -1.
			// fromDrawn: a punch, kick or taunt placed her hands, so take the spring from where they were drawn, in facing space.
			// Otherwise the hands stay where the guard motion has them, and keep their velocity, so a guard change does not snap.
			void BeginUnarmedGuardBlend(int32 g, bool fromDrawn)
			{
				auto& m = unarmedMotion;
				auto& ai = Weapons().fighter;
				if (fromDrawn)
				{
					for (int32 i = 0; i < 2; i++)
					{
						Vec3 drawn;
						if (m.hasDrawn && TryGetDrawnHandOffset(i, OUT drawn)) m.offset[i] = DrawnOffsetInFacing(drawn);
						else if (!m.isStarted) m.offset[i] = m.drawn[i];
						if (m.hasPrevDrawnFacing)
						{
							// Keep the velocity the drawn hand had, limited so a one-frame correction is not launched as a fling
							Vec3 v = m.velocity[i];
							float speed = Length(v);
							constexpr float MAX_RESUME_SPEED = 1.5f; // Metres per second
							if (speed > MAX_RESUME_SPEED) v = v * (MAX_RESUME_SPEED / speed);
							m.velocity[i] = v;
						}
					}
				}
				m.fromGuard = m.toGuard;
				m.toGuard = g;
				m.progress = 0.0f;
				float lo = clamp(ai.unarmedGuardSwitchMinShare, 0.10f, 0.99f);
				float hi = clamp(ai.unarmedGuardSwitchMaxShare, lo, 0.99f);
				m.switchAt = Random::NextFloat(attackRng, lo, hi);
				m.blendStartClock = m.clock;
				m.isStarted = true;
			}

			// Another of her unarmed guards than g, at random
			int32 OtherUnarmedGuard(int32 g)
			{
				if (guardCount <= 1) return guardCount > 0 ? 0 : -1;
				int32 step = 1 + clamp((int32)(Random::NextFloat(attackRng, 0.0f, 1.0f) * (float)(guardCount - 1)), 0, guardCount - 2);
				int32 base = (g >= 0 && g < guardCount) ? g : 0;
				return (base + step) % guardCount;
			}

			// Once a frame, before she is posed: advances her unarmed guard motion
			void AdvanceUnarmedGuardMotion(float dt)
			{
				if (!IsUnarmed() || guardCount <= 0) return;
				auto& m = unarmedMotion;
				auto& ai = Weapons().fighter;
				float step = max(0.0f, dt);
				if (step > 0.0f) m.lastStep = step;
				m.clock += step;

				// Out of range, with hysteresis so the boundary does not flicker: she relaxes beyond the guard distance plus a margin,
				// and takes her guard again once inside the guard distance
				EnsureArmPersonality(m);
				float post = 0.0f;
				bool hasPost = TryGetTargetPost(OUT post);
				if (IsAIOn() && hasPost)
				{
					float baseDist = post - footwork->Travel();
					float guardDist = PairGuardStandOffDistance();
					float margin = max(0.0f, ai.unarmedRelaxMargin);
					// Her own distances, kept apart so the hysteresis stays
					float kickLimit = KickRangeLimit();
					float relaxOut = max(kickLimit, max(guardDist + 0.05f, guardDist + margin + m.relaxOutShift));
					float relaxIn = clamp(max(guardDist + m.relaxInShift, kickLimit - 0.10f), 0.05f, relaxOut - 0.05f);
					bool wants = m.isRelaxed;
					if (!m.isRelaxed && baseDist > relaxOut) wants = true;
					else if (m.isRelaxed && baseDist < relaxIn) wants = false;
					// Her own timing holds the change back a little, and drops it if the distance changes its mind first
					if (wants != m.isRelaxed)
					{
						if (m.relaxPendingFor < 0.0f || m.relaxWanted != wants)
						{
							m.relaxPendingFor = 0.0f;
							m.relaxWanted = wants;
						}
						else
						{
							m.relaxPendingFor += step;
						}
						if (m.relaxPendingFor >= m.relaxDelay)
						{
							m.isRelaxed = wants;
							m.relaxPendingFor = -1.0f;
						}
					}
					else
					{
						m.relaxPendingFor = -1.0f;
					}
				}
				else
				{
					m.isRelaxed = false;
					m.relaxPendingFor = -1.0f;
				}
				float relaxRate = step / max(0.05f, ai.unarmedRelaxSeconds);
				m.relaxWeight = m.isRelaxed ? min(1.0f, m.relaxWeight + relaxRate) : max(0.0f, m.relaxWeight - relaxRate);

				if (guardChoice < 0 || guardChoice >= guardCount) guardChoice = 0;

				if (!m.isStarted)
				{
					// First pose: from the bind pose's arms, or from where she was drawn
					for (int32 i = 0; i < 2; i++)
					{
						Vec3 sideAxis{ 0, i == 0 ? 1.0f : -1.0f, 0 };
						m.drawn[i] = sideAxis * 0.08f + Vec3{ 0.0f, 0.0f, -0.52f }; // Hanging by her side, as the bind pose's arms
						m.offset[i] = m.drawn[i];
						m.velocity[i] = Vec3{ 0.0f, 0.0f, 0.0f };
					}
					m.hasDrawn = false;
					for (int32 i = 0; i < 2; i++) m.from[i] = m.drawn[i];
					m.toGuard = m.isRelaxed ? -1 : guardChoice;
					m.fromGuard = -1;
					m.progress = 0.0f;
					m.switchAt = Random::NextFloat(attackRng, clamp(ai.unarmedGuardSwitchMinShare, 0.10f, 0.99f), clamp(ai.unarmedGuardSwitchMaxShare, 0.10f, 0.99f));
					for (int32 k = 0; k < 6; k++) m.twitchPhase[k] = Random::NextFloat(attackRng, 0.0f, 6.2832f);
					m.blendStartClock = m.clock;
					m.isStarted = true;
					for (int32 i = 0; i < 2; i++)
					{
						m.armChase[i] = m.toGuard;
						m.armWaiting[i] = false;
						m.armDelay[i] = 0.0f;
						m.armArcSize[i] = 0.0f;
					}
				}
				else if (m.wasStriking && !StrikingOrTaunting())
				{
					// A punch, kick or taunt has just let go of her hands: carry on from where they were drawn, toward the guard she holds
					BeginUnarmedGuardBlend(m.isRelaxed ? -1 : guardChoice, true);
				}
				else if (m.isRelaxed != (m.toGuard < 0))
				{
					// Entering or leaving range: from where her hands are drawn, to a guard or down to the relaxed arms
					BeginUnarmedGuardBlend(m.isRelaxed ? -1 : guardChoice, false);
				}
				else if (!m.isRelaxed && guardChoice != m.toGuard)
				{
					// The guard changed elsewhere (a parry, the guard keys): blend to it from where her hands are drawn
					BeginUnarmedGuardBlend(guardChoice, false);
				}

				// The blend: a smoothstep over UnarmedGuardBlendSeconds, which never quite arrives before she sets off again
				float blendSeconds = max(0.05f, ai.unarmedGuardBlendSeconds);
				if (!StrikingOrTaunting()) m.progress = min(1.0f, m.progress + step / blendSeconds);

				float minSwitch = max(0.45f, ai.unarmedGuardMinSwitchSeconds);
				float blendElapsed = max(0.0f, m.clock - m.blendStartClock);
				if (!m.isRelaxed && IsAIOn() && guardCount > 1 && m.progress >= m.switchAt && blendElapsed >= minSwitch && !isSwinging && !unarmedState.isActive)
				{
					// In range: before the target guard is reached, set off for another, from where her hands are drawn
					int32 next = OtherUnarmedGuard(m.toGuard);
					guardChoice = next;
					BeginUnarmedGuardBlend(next, false);
				}
				else if (m.isRelaxed && m.progress >= 1.0f)
				{
					// Relaxed: stay down, the twitches keep her hands moving
				}

				bool isLeftLead = stance.lead == EWeaponHand::Left;

				// Each arm follows the target in its own time
				if (m.armChase[0] != m.toGuard || m.armChase[1] != m.toGuard || m.armWaiting[0] || m.armWaiting[1])
				{
					if ((m.armChase[0] != m.toGuard && !m.armWaiting[0]) || (m.armChase[1] != m.toGuard && !m.armWaiting[1]))
					{
						ScheduleArmChanges(m);
					}
				}
				constexpr float ARC_FULL_MOVE = 0.30f; // Metres of target movement that gives the full arc swing
				for (int32 i = 0; i < 2; i++)
				{
					Vec3 sideAxis{ 0, i == 0 ? 1.0f : -1.0f, 0 };
					Vec3 forward{ 1, 0, 0 };
					if (m.armWaiting[i])
					{
						if (m.armChase[i] == m.toGuard)
						{
							m.armWaiting[i] = false;
						}
						else
						{
							m.armDelay[i] -= step;
							if (m.armDelay[i] <= 0.0f)
							{
								Vec3 armOldTarget = UnarmedGuardOffset(m.armChase[i], i, Vec3{ 0, 0, 0 }, forward, sideAxis, isLeftLead);
								Vec3 newTarget = UnarmedGuardOffset(m.toGuard, i, Vec3{ 0, 0, 0 }, forward, sideAxis, isLeftLead);
								m.armChase[i] = m.toGuard;
								m.armArcSize[i] = clamp(Length(newTarget - armOldTarget) / ARC_FULL_MOVE, 0.0f, 1.0f);
								m.armArcTime[i] = 0.0f;
								m.armWaiting[i] = false;
								m.armDelay[i] = 0.0f;
							}
						}
					}
					else
					{
						m.armArcTime[i] += step;
					}

					Vec3 target = UnarmedGuardOffset(m.armChase[i], i, Vec3{ 0, 0, 0 }, forward, sideAxis, isLeftLead);
					m.armTarget[i] = target;
					// The guard she is moving to. The output spring, on the final hand target, carries the hand there without a jump
					Vec3 o = target;
					// An arc: while the arm travels, its target swings forward and inward, most at the middle of the swing, so the hand does not drop or rise in a straight line
					float arcSeconds = max(0.05f, ai.unarmedArmArcSeconds);
					if (m.armArcSize[i] > 0.0f && m.armArcTime[i] < arcSeconds)
					{
						float u = m.armArcTime[i] / arcSeconds;
						float swing = sinf(3.14159265f * u) * m.armArcSize[i];
						o += forward * (max(0.0f, ai.unarmedArmArcForward) * swing);
						o -= sideAxis * (max(0.0f, ai.unarmedArmArcInward) * swing);
					}
					m.offset[i] = o;
					poseLogRawGuard[i] = o; // Offset before the relaxed twitch; turned into a point when the hand is posed
					if (m.armChase[i] < 0 || m.relaxWeight > 0.0f)
					{
						// Small twitches of the relaxed hands, a few centimetres, each arm on its own phases
						constexpr float TWITCH_METRES = 0.025f;
						float amp = TWITCH_METRES * max(m.relaxWeight, m.armChase[i] < 0 ? 1.0f : 0.0f);
						float* ph = m.twitchPhase + i * 3;
						o.x += amp * sinf(m.clock * 2.3f + ph[0]);
						o.y += amp * 0.7f * sinf(m.clock * 3.1f + ph[1]);
						o.z += amp * sinf(m.clock * 1.7f + ph[2]);
					}
					m.posedDesired[i] = o; // Desired guard offset, twitch included; the output spring is applied to the final hand target
				}
			}

		// True while a punch, kick or taunt places her unarmed hands, so the guard motion waits and then resumes from where they were drawn
		bool StrikingOrTaunting() const
		{
			bool striking = unarmedState.isActive && (unarmedState.punchWeight > 0.02f || unarmedState.jabWeight > 0.02f || unarmedState.lowKickWeight > 0.02f || unarmedState.kickWeight > 0.02f);
			bool taunting = tauntState.isActive && tauntState.weight > 0.02f;
			return striking || taunting;
		}

		// After she is posed and corrected: where her unarmed guard hands ended up, and whether a punch, kick or taunt placed them
		void RememberUnarmedGuardHands()
		{
			if (!IsUnarmed()) return;
			auto& m = unarmedMotion;
			bool drawn = true;
			for (int32 i = 0; i < 2; i++)
			{
				Vec3 o;
				if (TryGetDrawnHandOffset(i, OUT o))
				{
					m.drawn[i] = o;
					Vec3 facing = DrawnOffsetInFacing(o);
					if (m.hasPrevDrawnFacing && m.wasStriking)
					{
						float dtDrawn = max(1.0f / 240.0f, m.lastStep);
						m.velocity[i] = (facing - m.prevDrawnFacing[i]) * (1.0f / dtDrawn);
					}
					m.prevDrawnFacing[i] = facing;
				}
				else drawn = false;
			}
			m.hasDrawn = drawn && m.isStarted;
			m.hasPrevDrawnFacing = drawn && m.isStarted;
			m.wasStriking = StrikingOrTaunting();
		}

		// Unit direction in which the elbow bends, across the line from the shoulder to the hand. Zero if the pole lies on that line
		static Vec3 ArmPoleDirection(cr_vec3 shoulderPos, cr_vec3 handPos, cr_vec3 polePos)
		{
			const Vec3 zero{ 0.0f, 0.0f, 0.0f };
			Vec3 axis = NormalizeOr(handPos - shoulderPos, zero);
			if (LengthSq(axis) < 0.5f) return zero;
			Vec3 poleOffset = polePos - (shoulderPos + handPos) * 0.5f;
			return NormalizeOr(poleOffset - axis * Dot(poleOffset, axis), zero);
		}

		void LogArmIK(int32 armIndex, cr_vec3 shoulderPos, cr_vec3 handPos, cr_vec3 polePos)
		{
			poseLogHandTarget[armIndex] = handPos;
			poseLogElbowPole[armIndex] = ArmPoleDirection(shoulderPos, handPos, polePos);
			poseLogHandTargetValid[armIndex] = true;
		}

		// Turn the unarmed elbow gradually around the shoulder-to-hand line. Guard elbows follow the smoothed hand; punches, defensive arms
		// and kicks keep their own poles once the handover to them has finished
		Vec3 BlendUnarmedPole(int32 armIndex, float stepSeconds, bool previewPose, int32 poleMode, cr_vec3 shoulderPos, cr_vec3 handPos, cr_vec3 polePos)
		{
			const Vec3 zero{ 0.0f, 0.0f, 0.0f };
			Vec3 axis = NormalizeOr(handPos - shoulderPos, zero);
			Vec3 wanted = ArmPoleDirection(shoulderPos, handPos, polePos);
			if (LengthSq(axis) < 0.5f) return polePos;

			const bool advance = !previewPose && stepSeconds > 0.0f;
			if (!hasUnarmedPole[armIndex])
			{
				if (advance && LengthSq(wanted) > 0.5f)
				{
					unarmedPoleDirection[armIndex] = wanted;
					unarmedPoleMode[armIndex] = poleMode;
					unarmedPoleBlendLeft[armIndex] = 0.0f;
					hasUnarmedPole[armIndex] = true;
				}
				return polePos;
			}

			constexpr float HANDOVER_SECONDS = 0.15f;       // Seconds to hand the elbow over to or between specialised poles
			constexpr float GUARD_POLE_RATE = 10.0f;        // Per second: how quickly a guard elbow follows changes of the guard pole
			constexpr float POLE_LENGTH_METRES = 0.3f;      // Metres from the middle of the shoulder-to-hand line to the blended pole
			Vec3 previous = unarmedPoleDirection[armIndex];
			previous = NormalizeOr(previous - axis * Dot(previous, axis), wanted);
			if (LengthSq(wanted) < 0.5f) wanted = previous;

			float blendLeft = unarmedPoleBlendLeft[armIndex];
			if (poleMode != unarmedPoleMode[armIndex]) blendLeft = HANDOVER_SECONDS;

			Vec3 resultPole = polePos;
			Vec3 resultDir = wanted;
			if (!advance)
			{
				if (poleMode == 0 || blendLeft > 0.0f)
				{
					resultDir = LengthSq(previous) > 0.5f ? previous : wanted;
					resultPole = (shoulderPos + handPos) * 0.5f + resultDir * POLE_LENGTH_METRES;
				}
			}
			else if (poleMode == 0 || blendLeft > 0.0f)
			{
				float fraction = 1.0f;
				if (poleMode == 0)
				{
					fraction = Maths::Smoothing::GetEaseFraction(GUARD_POLE_RATE, stepSeconds);
					blendLeft = max(0.0f, blendLeft - stepSeconds);
				}
				else
				{
					fraction = clamp(stepSeconds / blendLeft, 0.0f, 1.0f);
					blendLeft = max(0.0f, blendLeft - stepSeconds);
				}
				if (fraction < 1.0f && LengthSq(previous) > 0.5f)
				{
					// Turn around the arm rather than through it, even when the old and new elbows are on opposite sides
					float turn = atan2f(Dot(axis, Cross(previous, wanted)), Dot(previous, wanted)) * fraction;
					resultDir = NormalizeOr(previous * cosf(turn) + Cross(axis, previous) * sinf(turn), wanted);
					resultPole = (shoulderPos + handPos) * 0.5f + resultDir * POLE_LENGTH_METRES;
				}
			}
			if (advance)
			{
				unarmedPoleDirection[armIndex] = resultDir;
				unarmedPoleMode[armIndex] = poleMode;
				unarmedPoleBlendLeft[armIndex] = blendLeft;
			}
			return resultPole;
		}

		void PoseBody(float dt, cr_m4x4 model, bool preview)
		{
			auto* pose = BodyPose();
			auto* weapon = HeldWeapon();
			auto& doll = config.doll;
			if (!pose || !rig) return;
			pose->ResetPose();

			const bool authoredKickActive = unarmedState.isActive && (unarmedState.useLowKickKeyframe || unarmedState.useRoundhouseKeyframes || unarmedState.useHighKickKeyframe) && unarmedState.kickLeg >= 0 && unarmedState.kickLeg < 2 && (unarmedState.useHighKickKeyframe ? highKickVariants[unarmedState.kickLeg].isValid : (unarmedState.useRoundhouseKeyframes ? hasRoundhousePoses : lowKickVariants[unarmedState.kickLeg].isValid));
			LowKickKeyframeVariant authoredKickScratch;
			const LowKickKeyframeVariant* authoredKick = authoredKickActive ? AuthoredKickKeyframe(OUT authoredKickScratch) : nullptr;
			const bool useLowKickKF = authoredKick != nullptr && unarmedState.lowKickWeight > 1.0e-4f;
			if (useLowKickKF)
			{
				const auto& kf = *authoredKick;
				float ku = unarmedState.lowKickWeight;
				Quat idQ;
				Matrix4x4::GetRotationQuat(Matrix4x4::Identity(), idQ);
				for (const auto& br : kf.nonLimbRotations)
				{
					Quat q = InterpolateRotations(idQ, br.localRotation, ku);
					Matrix4x4 rMat = Matrix4x4::Identity();
					Matrix4x4::FromQuat(q, rMat);
					pose->SetRotation(br.bone, rMat);
				}
				if ((unarmedState.useRoundhouseKeyframes || unarmedState.useHighKickKeyframe) && kf.hasKickLegRotations)
				{
					int32 kl = unarmedState.kickLeg;
					int32 kickBones[3] = { hipBones[kl], kneeBones[kl], footBones[kl] };
					Quat kickRots[3] = { kf.kickHipRotation, kf.kickKneeRotation, kf.kickFootRotation };
					for (int32 kb = 0; kb < 3; kb++)
					{
						if (kickBones[kb] < 0) continue;
						Quat q = InterpolateRotations(idQ, kickRots[kb], ku);
						Matrix4x4 rMat = Matrix4x4::Identity();
						Matrix4x4::FromQuat(q, rMat);
						pose->SetRotation(kickBones[kb], rMat);
					}
				}
			}

			// The legs: the ankles at the stance, as high as at the bind pose (plus the ball-pivot rise of worn heeled shoes), the knees bent forward, and the feet turned
			bool isLeftLead = stance.lead == EWeaponHand::Left;
			bool isAI = IsAIOn();
			float heelRad = WornHeelSlopeRad();
			bool isHeeled = heelRad > 1.0e-4f;
			float ballDistance = max(0.02f, Weapons().footwork.ankleToBall);
			float aiPitch = (isAI && footPose.heelLift > 0) ? asinf(clamp(footPose.heelLift / ballDistance, 0.0f, 0.9f)) : 0.0f;
			float footPitch = isHeeled ? max(heelRad, aiPitch) : aiPitch;
			// An armed lunge must not split the legs past a realistic stance. The lead foot may go only so far ahead of the rear foot:
			// a stride of about one leg length, and about 60 to 75 degrees between the thighs. Any further lead-foot travel is matched by the rear foot,
			// a pass, so a wider guard or a long staff lunge does not open the split. Unarmed footwork is left as it is.
			float rearLungeFollow = 0.0f;
			float strideLeadX = stance.leadFoot.x;
			float strideRearX = stance.rearFoot.x;
			auto* heldForStride = Weapon();
			if (heldForStride && !heldForStride->isUnarmed)
			{
				float leadLunge = isStaffLungeStep ? staffLegLunge : lunge;
				float rearSwing = isStaffLungeStep ? 0.0f : lunge;
				float leadX = stance.leadFoot.x + leadLunge;
				float rearX = stance.rearFoot.x + rearSwing;
				float leadY = stance.leadFoot.y;
				float rearY = stance.rearFoot.y;
				if (isAI)
				{
					leadX += footPose.leadFootShift.x;
					rearX += footPose.rearFootShift.x;
					float leadOut = stance.leadFoot.y >= 0 ? 1.0f : -1.0f;
					float rearOut = stance.rearFoot.y >= 0 ? 1.0f : -1.0f;
					leadY += footPose.leadFootShift.y + leadOut * footPose.spread;
					rearY += footPose.rearFootShift.y + rearOut * footPose.spread;
				}
				float leg = 0.5f * (legLengths[0] + legLengths[1]);
				float maxStride = max(0.35f, leg); // About one leg length, inside 0.9 to 1.1
				float lateral = leadY - rearY;
				float maxForward = sqrtf(max(0.0f, maxStride * maxStride - lateral * lateral));
				float forward = leadX - rearX;
				if (forward > maxForward) rearLungeFollow = forward - maxForward;
				strideLeadX = leadX;
				strideRearX = rearX;
			}

			// A planted rear foot stays where it is. When the split asks it to move, it steps there with a lift.
			// While the lead foot is stepping back from a lunge the rear foot stays planted as the anchor, and only afterwards,
			// or before the lead foot would pass it, does it take a lifted step back if the stance gap is still off.
			// If the target reverses mid-step, the foot finishes that step down to the ground, then starts a new one.
			{
				constexpr float REAR_FOLLOW_STEP_SECONDS = 0.30f;   // Length of one follow or return step, about a footwork step
				constexpr float REAR_FOLLOW_STEP_METRES = 0.003f;   // A planted foot moves less than this, metres
				constexpr float REAR_FOLLOW_LIFT_SCALE = 1.5f;      // Of the footwork step lift, as the lead foot of a lunge
				constexpr float REAR_ANCHOR_GAP_MARGIN = 0.05f;     // The rear foot may step back once the lead foot is this close to the stance gap, metres
				float wanted = max(0.0f, rearLungeFollow);
				const bool advanceClock = !preview && dt > 0.0f;
				if (wanted + REAR_FOLLOW_STEP_METRES < rearFollowHeld)
				{
					const float stanceGap = stance.leadFoot.x - stance.rearFoot.x;
					const float gapNow = strideLeadX - (strideRearX + rearFollowHeld);
					const bool leadStillOut = isAI && footPose.entry == Combat::EAttackEntry::Lunge && footPose.isAttacking;
					const bool leadBack = !leadStillOut || gapNow <= stanceGap + REAR_ANCHOR_GAP_MARGIN;
					if (!leadBack)
					{
						wanted = rearFollowHeld; // The rear foot stays the anchor while the lead foot steps back
					}
				}

				if (rearFollowStepping && !rearFollowLanding)
				{
					const float stepDir = rearFollowTo - rearFollowFrom;
					const float wantDir = wanted - rearFollowHeld;
					if (stepDir * wantDir < 0.0f && fabsf(wantDir) > REAR_FOLLOW_STEP_METRES)
					{
						rearFollowLanding = true; // Reverse: land this step where it was going, then step the other way
					}
					else if (stepDir * (wanted - rearFollowTo) > 0.0f)
					{
						rearFollowTo = wanted; // The target moved further the same way: this step reaches it
					}
				}

				if (!rearFollowStepping && fabsf(wanted - rearFollowHeld) > REAR_FOLLOW_STEP_METRES)
				{
					rearFollowStepping = true;
					rearFollowLanding = false;
					rearFollowFrom = rearFollowHeld;
					rearFollowTo = wanted;
					rearFollowClock = 0.0f;
					rearFollowStride = fabsf(wanted - rearFollowHeld);
				}
				if (rearFollowStepping && advanceClock)
				{
					rearFollowClock += dt;
				}
				if (rearFollowStepping)
				{
					float t = clamp(rearFollowClock / REAR_FOLLOW_STEP_SECONDS, 0.0f, 1.0f);
					rearFollowPhase = t;
					rearFollowStride = max(rearFollowStride, fabsf(rearFollowTo - rearFollowFrom));
					rearFollowHeld = rearFollowFrom + (rearFollowTo - rearFollowFrom) * Maths::SmoothStep01(t);
					rearFollowLift = REAR_FOLLOW_LIFT_SCALE * max(0.0f, Weapons().footwork.stepLift) * sinf(3.14159265f * t);
					if (t >= 1.0f)
					{
						rearFollowHeld = rearFollowTo;
						rearFollowLift = 0.0f;
						rearFollowStepping = false;
						rearFollowLanding = false;
						rearFollowPhase = 1.0f;
					}
				}
				else
				{
					rearFollowLift = 0.0f;
				}
				rearLungeFollow = rearFollowHeld;
			}

			cstr legs[2] = { doll.leftLeg.c_str(), doll.rightLeg.c_str() };
			for (int32 i = 0; i < 2; i++)
			{
				bool isLead = (i == 0) == isLeftLead;
				Vec3 foot = isLead ? stance.leadFoot : stance.rearFoot;
				Degrees footYaw = isLead ? stance.leadFootYaw : stance.rearFootYaw;
				if (unarmedState.isActive && unarmedState.supportLeg == i)
				{
					footYaw = Degrees{ footYaw.degrees + unarmedState.supportFootPivotDeg };
				}
				Matrix4x4 bindFoot = pose->GetBindWorld(footBones[i]);
				// A staff lunge steps the lead foot forward and leaves the rear foot planted; otherwise the swing's lunge carries both feet with her
				float footLunge = isStaffLungeStep ? (isLead ? staffLegLunge : 0.0f) : lunge;
				Vec3 ankle{ foot.x + footLunge, foot.y, bindFoot.GetPosition().z };
				if (isStaffLungeStep && isLead)
				{
					ankle.z += lungeLeadLift;
				}
				// A punch: the foot on the punching side steps forward from the stance as the hips turn, and the other foot stays
				if (unarmedState.isActive && unarmedState.punchStepLeg == i)
				{
					ankle.x += unarmedState.punchStep;
					ankle.z += unarmedState.punchStepLift;
				}
				bool isRearLeg = isLead ? false : true;
				if (isRearLeg && !(unarmedState.isActive && unarmedState.punchStepLeg == i))
				{
					if (rearFootHeld > 0) ankle.x += rearFootHeld;
					else if (rearFootReturnSeconds > 0)
					{
						float back = 1.0f - Maths::SmoothStep01(clamp(rearFootReturnSeconds / 0.25f, 0.0f, 1.0f));
						ankle.x += rearFootReturn * back;
					}
				}
				if (isAI)
				{
					// The footwork: the travel and the step of each foot, each foot further out to its own side, the lift of a stepping foot and the heels raised on the balls of the feet
					Vec3 shift = isLead ? footPose.leadFootShift : footPose.rearFootShift;
					float outward = foot.y >= 0 ? 1.0f : -1.0f;
					ankle.x += shift.x;
					ankle.y += shift.y + outward * footPose.spread;
					ankle.z += shift.z + (isHeeled ? 0.0f : footPose.heelLift);
				}
				if (isRearLeg && rearLungeFollow > 0.0f) ankle.x += rearLungeFollow;
				if (isRearLeg && rearFollowLift > 0.0f) ankle.z += rearFollowLift;
				bool isKickingLeg = !useLowKickKF && unarmedState.isActive && unarmedState.kickLeg == i && unarmedState.kickWeight > 1.0e-4f;
				float localFootPitch = footPitch;
				Vec3 pole{ 0, 0, 0 };
				if (isKickingLeg)
				{
					float kw = unarmedState.kickWeight;
					Vec3 hipPos = (model * pose->GetBoneWorld(hipBones[i] >= 0 ? hipBones[i] : footBones[i])).GetPosition();
					Vec3 kickAnkle = Lerp(ankle, unarmedState.kickTarget, kw);
					Vec3 fromHip = kickAnkle - hipPos;
					float dist = Length(fromHip);
					if (unarmedState.move == EUnarmedMove::LowKick && dist > 1.0e-4f)
					{
						float minReach = legLengths[i] * (0.78f + 0.17f * unarmedState.kickExtension);
						if (dist < minReach)
						{
							float targetDist = Lerp(dist, minReach, kw);
							kickAnkle = hipPos + fromHip * (targetDist / dist);
							fromHip = kickAnkle - hipPos;
							dist = Length(fromHip);
						}
					}
					float maxReach = legLengths[i] * 0.96f;
					if (dist > maxReach && dist > 1.0e-4f)
					{
						kickAnkle = hipPos + fromHip * (maxReach / dist);
					}
					kickAnkle.z = max(kickAnkle.z, bindFoot.GetPosition().z);
					ankle = kickAnkle;
					float kickSideSign = i == 0 ? 1.0f : -1.0f;
					footYaw = Degrees{ footYaw.degrees - kickSideSign * 55.0f * kw };
					localFootPitch = max(localFootPitch, (unarmedState.move == EUnarmedMove::LowKick ? 0.75f : 0.55f) * kw);
					Vec3 aheadKick{ Cos(Radians(footYaw)), Sin(Radians(footYaw)), 0 };
					Vec3 stancePole = ankle + Vec3{ 0, 0, 0.45f } + aheadKick * stance.kneePole;
					Vec3 roundPole = unarmedState.move == EUnarmedMove::LowKick
						? ((hipPos + ankle) * 0.5f + Vec3{ 0.32f, kickSideSign * 0.22f, 0.04f })
						: ((hipPos + ankle) * 0.5f + Vec3{ 0.18f, kickSideSign * 0.42f, 0.24f });
					pole = Lerp(stancePole, roundPole, kw);
				}
				if (!preview)
				{
					feetAnkles[i] = ankle;
					feetYaws[i] = footYaw;
				}

				Matrix4x4 footTurn = Maths::GetHeadingMatrix(doll.modelForward, footYaw, Vec3{ 0, 0, 0 });
				Vec3 ahead{ Cos(Radians(footYaw)), Sin(Radians(footYaw)), 0 };
				Vec3 across{ -ahead.y, ahead.x, 0 };
				if (isHeeled && !isKickingLeg)
				{
					float forwardShift = HeelAnkleForwardShift(i, localFootPitch);
					ankle.x += ahead.x * forwardShift;
					ankle.y += ahead.y * forwardShift;
					ankle.z += HeelAnkleRise(i, localFootPitch);
				}
				if (!isKickingLeg)
				{
					pole = ankle + Vec3{ 0, 0, 0.45f } + ahead * stance.kneePole;
				}
				rig->Limbs().SetLimbTarget(legs[i], ankle, pole, 1.0f);

				Matrix4x4 endFrame = rig->Limbs().LimbEndFrame(legs[i]);
				Vec3 bindFingers{ 0, 0, 0 };
				Vec3 bindPalm{ 0, 0, 0 };
				TransformDirection(bindFoot, Maths::GetColumn(endFrame, 0), bindFingers);
				TransformDirection(bindFoot, Maths::GetColumn(endFrame, 1), bindPalm);
				Vec3 fingers{ 0, 0, 0 };
				Vec3 palm{ 0, 0, 0 };
				TransformDirection(footTurn, bindFingers, fingers);
				TransformDirection(footTurn, bindPalm, palm);
				if (localFootPitch > 1.0e-4f)
				{
					// Heels up, heeled shoes, or extended kick toes: the foot pitches toes down about the line across it
					fingers = Maths::Kinematics::RotatePointAboutAxis(fingers, Vec3{ 0, 0, 0 }, across, localFootPitch);
					palm = Maths::Kinematics::RotatePointAboutAxis(palm, Vec3{ 0, 0, 0 }, across, localFootPitch);
				}
				bool directKickLeg = false;
				if (useLowKickKF)
				{
					const auto& kf = *authoredKick;
					float ku = unarmedState.lowKickWeight;
					if (i == unarmedState.kickLeg && kf.useDirectKickLeg)
					{
						Vec3 kickAim = (isAI && isAttacking && isAttackLaunched) ? (aimShift * swingExtension) : Vec3{ 0, 0, 0 };
						Vec3 fkAnkle = (model * pose->GetBoneWorld(footBones[i])).GetPosition();
						if (kickAimUsable && KickAimWeight() > 1.0e-4f)
						{
							// The kick is aimed at the live spot: the leg is solved by IK to the aimed ankle
							Vec3 aimHip = (model * pose->GetBoneWorld(hipBones[i] >= 0 ? hipBones[i] : footBones[i])).GetPosition();
							Vec3 aimKnee = (model * pose->GetBoneWorld(kneeBones[i] >= 0 ? kneeBones[i] : footBones[i])).GetPosition();
							kickAim = AimKickAnkle(fkAnkle, aimKnee, aimHip, legLengths[i]) - fkAnkle;
						}
						if (Length(kickAim) <= 1.0e-4f)
						{
							directKickLeg = true;
							if (!preview)
							{
								feetAnkles[i] = fkAnkle;
							}
							rig->Limbs().SetLimbTarget(legs[i], fkAnkle, pole, 0.0f);
						}
						else
						{
							Vec3 hipPos = (model * pose->GetBoneWorld(hipBones[i] >= 0 ? hipBones[i] : footBones[i])).GetPosition();
							Vec3 fkKnee = (model * pose->GetBoneWorld(kneeBones[i] >= 0 ? kneeBones[i] : footBones[i])).GetPosition();
							Vec3 kfAnkle = fkAnkle + kickAim;
							Vec3 fromHip = kfAnkle - hipPos;
							float dist = Length(fromHip);
							float maxReach = legLengths[i] * 0.97f;
							if (dist > maxReach && dist > 1.0e-4f)
							{
								kfAnkle = hipPos + fromHip * (maxReach / dist);
							}
							kfAnkle.z = max(kfAnkle.z, bindFoot.GetPosition().z);
							float sideSign = i == 0 ? 1.0f : -1.0f;
							ankle = kfAnkle;
							pole = ComputeAuthoredLimbPole(hipPos, fkKnee, kfAnkle, Vec3{ 0.35f, sideSign * 0.15f, 0.10f });
							fingers = kf.footFingers[i];
							palm = kf.footPalm[i];
							if (!preview)
							{
								feetAnkles[i] = ankle;
							}
							rig->Limbs().SetLimbTarget(legs[i], ankle, pole, 1.0f);
						}
					}
					else
					{
						Vec3 kfAnkle = kf.anklePos[i] + unarmedState.lowKickModelOffset;
						if (i == unarmedState.kickLeg && kickAimUsable)
						{
							Vec3 aimHip = (model * pose->GetBoneWorld(hipBones[i] >= 0 ? hipBones[i] : footBones[i])).GetPosition();
							Vec3 aimKnee = kf.kneePos[i] + unarmedState.lowKickModelOffset;
							kfAnkle = AimKickAnkle(kfAnkle, aimKnee, aimHip, legLengths[i]);
						}
						else if (i == unarmedState.kickLeg && isAI && isAttacking && isAttackLaunched)
						{
							kfAnkle = kfAnkle + aimShift * swingExtension;
							Vec3 hipPos = (model * pose->GetBoneWorld(hipBones[i] >= 0 ? hipBones[i] : footBones[i])).GetPosition();
							Vec3 fromHip = kfAnkle - hipPos;
							float dist = Length(fromHip);
							float maxReach = legLengths[i] * 0.97f;
							if (dist > maxReach && dist > 1.0e-4f)
							{
								kfAnkle = hipPos + fromHip * (maxReach / dist);
							}
						}
						kfAnkle.z = max(kfAnkle.z, bindFoot.GetPosition().z);
						ankle = Lerp(ankle, kfAnkle, ku);
						Vec3 kfPole = kf.kneePole[i];
						if (kf.poleFromKnee)
						{
							Vec3 hipPos = (model * pose->GetBoneWorld(hipBones[i] >= 0 ? hipBones[i] : footBones[i])).GetPosition();
							float sideSign = i == 0 ? 1.0f : -1.0f;
							kfPole = ComputeAuthoredLimbPole(hipPos, kf.kneePos[i] + unarmedState.lowKickModelOffset, kfAnkle, Vec3{ 0.35f, sideSign * 0.15f, 0.10f }) - unarmedState.lowKickModelOffset;
						}
						pole = Lerp(pole, kfPole + unarmedState.lowKickModelOffset, ku);
						fingers = NormalizeOr(Lerp(fingers, kf.footFingers[i], ku), kf.footFingers[i]);
						palm = NormalizeOr(Lerp(palm, kf.footPalm[i], ku), kf.footPalm[i]);
						if (!preview)
						{
							feetAnkles[i] = ankle;
						}
						rig->Limbs().SetLimbTarget(legs[i], ankle, pole, 1.0f);
					}
				}
				rig->Limbs().SetLimbEndOrientation(legs[i], fingers, palm, directKickLeg ? 0.0f : 1.0f);
				float ballHeelRad = (useLowKickKF && i == unarmedState.kickLeg) ? heelRad * (1.0f - unarmedState.lowKickWeight) : heelRad;
				rig->Feet().SetFootBallTurn(legs[i], across, isHeeled ? Degrees(Radians{ -ballHeelRad }) : Degrees{ 0 });
			}

			// The counter turn of her hips is taken back out of her spine, so her lower body turns against the swing and her chest keeps its line
			Degrees counter = Radians{ counterTurn };
			float spineScale = useLowKickKF ? (1.0f - unarmedState.lowKickWeight) : 1.0f;
			rig->Spine().SetBodyTwist(Degrees{ (stance.twist.degrees - stance.hipYaw.degrees * 0.5f - counter.degrees + unarmedState.spineTwistDeg) * spineScale });
			if (isAI)
			{
				rig->Spine().SetBodyLean(Degrees{ (stance.lean.degrees + footPose.leanForward.degrees + unarmedState.spineLeanDeg + UnarmedDefenceLean()) * spineScale }, Degrees{ (footPose.rollLeft.degrees + unarmedState.spineRollLeftDeg + UnarmedDefenceRoll()) * spineScale });
			}
			else
			{
				rig->Spine().SetBodyLean(Degrees{ (stance.lean.degrees + unarmedState.spineLeanDeg) * spineScale }, Degrees{ unarmedState.spineRollLeftDeg * spineScale });
			}

		// The arms: each gripping hand to its grip, the free hand to its rest (or kickboxing guard/punches when unarmed)
			gripsHeld = 0;
			if (!areHandFramesBuilt) BuildHandFrames(*pose);
			if (!isGripSet)
			{
				if (weapon) SetGrips(*weapon);
				else ClearGrips();
			}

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
					// The hand goes to its grip on the shaft. Pushing the target out of her trunk instead took the hand off the shaft
					// (the rear grip of the staff sunk in her chest sent the right hand up to her chin), so the grip itself is the target
					float across = i == 0 ? -g.target.y : g.target.y;
					Vec3 elbowPole = GripElbowPole(shoulder, g.target, forward, sideAxis, across);
					rig->Limbs().SetLimbTarget(arm, g.target, elbowPole, 1.0f);
					LogArmIK(i, shoulder, g.target, elbowPole);
					rig->Limbs().SetLimbEndOrientation(arm, g.fingers, g.palm, 1.0f);
					gripsOf[i] = g;
					isOnGrip[i] = true;
					gripsHeld++;
				}
				else
				{
					isOnGrip[i] = false;
					if (ShouldShowShield() && i == 0)
					{
						const bool isBuckler = armourSettings.shieldType == ArmourSettings::EShieldType::Buckler;
						Vec3 shieldTarget = isBuckler
							? (shoulder + forward * 0.36f - sideAxis * 0.16f + Vec3{ 0.0f, 0.0f, -0.06f })
							: (shoulder + forward * 0.30f - sideAxis * 0.12f + Vec3{ 0.0f, 0.0f, -0.08f });
						Vec3 faceOut = isBuckler ? forward : Normalize(forward * 0.90f + sideAxis * 0.44f);
						if (isBuckler && IsBucklerGuardActive())
						{
							// Straight buckler arm: put the wrist past full reach along the same guard line, so the two-bone IK
							// straightens the arm toward that line and stops a millimetre short of locking the elbow.
							// armLengths is this model's bind shoulder-to-hand chain, so the reach stays model-agnostic.
							Vec3 guardOffset = shieldTarget - shoulder;
							float guardLen = Length(guardOffset);
							float straightReach = armLengths[i] * 1.08f;
							if (guardLen > 1.0e-4f && straightReach > guardLen)
							{
								shieldTarget = shoulder + guardOffset * (straightReach / guardLen);
							}
						}
						if (IsBucklerGuardActive() && reactiveDefence.parryWeight > 0.01f && hasParryLine)
						{
							float pw = clamp(reactiveDefence.parryWeight, 0.0f, 1.0f);
							Vec3 strikeMid = (parryLineA + parryLineB) * 0.5f;
							Vec3 pushTarget = strikeMid - sideAxis * (0.18f * pw) + forward * 0.06f;
							shieldTarget = Lerp(shieldTarget, pushTarget, pw);
							faceOut = Normalize(forward * 0.80f - sideAxis * (0.55f * pw));
						}
						shieldTarget = PushOutOfTrunk(shieldTarget, 0.05f);
						Vec3 elbowPole = (shoulder + shieldTarget) * 0.5f + sideAxis * 0.30f + Vec3{ 0.0f, 0.0f, -0.18f };
						// Outer shield face is on the dorsal side (-palmNormal), so palm faces -faceOut and fingers follow the forearm across (-sideAxis)
						Vec3 fingersDir = NormalizeOr(-sideAxis - faceOut * Dot(-sideAxis, faceOut), -sideAxis);
						rig->Limbs().SetLimbTarget(arm, shieldTarget, elbowPole, 1.0f);
						LogArmIK(i, shoulder, shieldTarget, elbowPole);
						rig->Limbs().SetLimbEndOrientation(arm, fingersDir, -faceOut, 1.0f);
					}
					else if (IsUnarmed())
					{
						bool isLeadArm = (i == 0) == isLeftLead;
						float sideSign = i == 0 ? 1.0f : -1.0f;
						Vec3 guardTarget = isLeadArm
							? (shoulder + forward * 0.34f + sideAxis * 0.02f + Vec3{ 0.0f, 0.0f, -0.02f })
							: (shoulder + forward * 0.24f - sideAxis * 0.05f + Vec3{ 0.0f, 0.0f, -0.01f });
						Vec3 handFingers = Normalize(Vec3{ 0.25f, -sideSign * 0.25f, 0.94f });
						Vec3 handPalm = Normalize(Vec3{ -0.35f, -sideSign * 0.92f, 0.15f });
						if (unarmedState.isActive && unarmedState.kickLeg >= 0 && unarmedState.rearArmCounter > 1.0e-4f)
						{
							float kw = unarmedState.rearArmCounter;
							if (isLeadArm)
							{
								Vec3 highGuard = shoulder + forward * 0.24f - sideAxis * 0.06f + Vec3{ 0.0f, 0.0f, 0.06f };
								guardTarget = Lerp(guardTarget, highGuard, kw);
							}
							else
							{
								Vec3 lowFrame = shoulder + forward * 0.34f - sideAxis * 0.04f + Vec3{ 0.0f, 0.0f, -0.20f };
								guardTarget = Lerp(guardTarget, lowFrame, kw);
								handFingers = Normalize(Lerp(handFingers, Normalize(Vec3{ 0.85f, -sideSign * 0.15f, -0.50f }), kw));
								handPalm = Normalize(Lerp(handPalm, Normalize(Vec3{ 0.50f, -sideSign * 0.30f, 0.81f }), kw));
							}
						}

						// The defensive arm of a punch stays in its guard relative to the chest, so it turns with the body instead of
						// staying put in facing space while the chest twists into it
						bool isDefensivePunchArm = unarmedState.isActive && unarmedState.punchArm >= 0 && unarmedState.punchArm != i && fabsf(unarmedState.punchChestTurnDeg) > 1.0e-3f;
						if (isDefensivePunchArm)
						{
							float turn = unarmedState.punchChestTurnDeg * 3.14159265f / 180.0f;
							float c = cosf(turn);
							float sn = sinf(turn);
							Vec3 offset = guardTarget - shoulder;
							guardTarget = shoulder + Vec3{ offset.x * c - offset.y * sn, offset.x * sn + offset.y * c, offset.z };
							handFingers = Vec3{ handFingers.x * c - handFingers.y * sn, handFingers.x * sn + handFingers.y * c, handFingers.z };
							handPalm = Vec3{ handPalm.x * c - handPalm.y * sn, handPalm.x * sn + handPalm.y * c, handPalm.z };
						}

						// Her unarmed guard hands follow the guard motion, which eases from where they were drawn toward the guard she is moving to,
						// or hangs relaxed by her sides out of range. Punches, kicks and taunts below blend from this
						if (unarmedMotion.isStarted)
						{
							Vec3 motionOffset = unarmedMotion.posedDesired[i];
							if (isDefensivePunchArm)
							{
								// The defensive arm stays in its guard relative to the chest, so it turns with the chest
								float turn = unarmedState.punchChestTurnDeg * 3.14159265f / 180.0f;
								float c = cosf(turn);
								float sn = sinf(turn);
								motionOffset = Vec3{ motionOffset.x * c - motionOffset.y * sn, motionOffset.x * sn + motionOffset.y * c, motionOffset.z };
							}
							guardTarget = shoulder + motionOffset;
						}
						else
						{
							Vec3 heldTarget = UnarmedGuardHand(guardChoice, isLeadArm, shoulder, forward, sideAxis, guardTarget);
							if (unarmedGuardBlend < 1.0f && unarmedGuardFrom >= 0)
							{
								Vec3 fromTarget = UnarmedGuardHand(unarmedGuardFrom, isLeadArm, shoulder, forward, sideAxis, guardTarget);
								heldTarget = Lerp(fromTarget, heldTarget, unarmedGuardBlend);
							}
							guardTarget = heldTarget;
						}

						Vec3 handTarget = guardTarget;
						poseLogAfterTwitch[i] = guardTarget;
						poseLogRawGuard[i] = shoulder + poseLogRawGuard[i];
						Vec3 elbowPole = (shoulder + handTarget) * 0.5f + sideAxis * 0.16f + Vec3{ 0.0f, 0.0f, -0.28f };
						if (isDefensivePunchArm)
						{
							float turn = unarmedState.punchChestTurnDeg * 3.14159265f / 180.0f;
							float c = cosf(turn);
							float sn = sinf(turn);
							Vec3 poleOffset = elbowPole - shoulder;
							elbowPole = shoulder + Vec3{ poleOffset.x * c - poleOffset.y * sn, poleOffset.x * sn + poleOffset.y * c, poleOffset.z };
						}

						const Vec3 baseGuardPole = elbowPole; // Guard or defensive pole before a punch or kick takes over
						if (unarmedState.isActive && unarmedState.punchArm == i && unarmedState.punchWeight > 1.0e-4f)
						{
							float pw = unarmedState.punchWeight;
							// Drive the fist forward from the shoulder to nearly full reach. The swing's weapon hold stays near the guard
							// for much of a punch, and using it as the fist target left the arm in the guard.
							// At the point of contact the punching arm is locked: the jab goes out to nearly the full length of the arm
							float lock = clamp(unarmedState.punchLock, 0.0f, 1.0f);
							bool isJab = unarmedState.move == EUnarmedMove::StraightJab;
							float reach = armLengths[i] * (isJab ? Lerp(0.94f, 0.99f, lock) : 0.94f);
							Vec3 punch = shoulder + forward * reach;
							bool isUppercut = unarmedState.move == EUnarmedMove::Uppercut && !unarmedState.straightRearPunch;
							if (isUppercut)
							{
								punch = shoulder + forward * (reach * 0.70f) + Vec3{ 0.0f, 0.0f, 0.16f };
							}
							else
							{
								punch.z = shoulder.z + 0.02f;
							}
							// Keep a little of the authored aim, but never let it pull the fist back into the guard
							punch.y = Lerp(punch.y, unarmedState.punchTarget.y, 0.35f);
							punch.z = Lerp(punch.z, unarmedState.punchTarget.z, 0.35f);
							if (punch.x < shoulder.x + reach * 0.75f) punch.x = shoulder.x + reach * 0.75f;
							// AI jab: the strike point is the chin, so the fist goes to the chin. If the chin is beyond the locked arm's reach,
							// or more than 40 degrees off straight ahead, the IK is beyond sane bounds: the fist goes straight ahead only as far
							// as the arm reaches, and the punch misses instead of stretching or snapping to an impossible pose
							if (punchAimUsable)
							{
								// The live spot, led by its motion: the fist goes there, as far as the arm reaches and within the aiming angle
								punch = LimitPunchAim(shoulder, punchAimPoint, armLengths[i]);
							}
							else if (isJab && unarmedState.hasChinAim)
							{
								Vec3 toChin = unarmedState.chinAim - shoulder;
								float chinDistance = Length(toChin);
								float maxArm = armLengths[i] * 0.995f;
								bool sane = chinDistance > 1.0e-4f && chinDistance <= maxArm && toChin.x > 0 && toChin.x >= chinDistance * cosf(40.0f * 3.14159265f / 180.0f);
								if (sane)
								{
									punch = unarmedState.chinAim;
								}
								else
								{
									punch = shoulder + forward * (armLengths[i] * 0.94f);
									punch.z = shoulder.z + 0.02f;
								}
							}
							handTarget = Lerp(guardTarget, punch, pw);
							Vec3 fromShoulder = handTarget - shoulder;
							float dist = Length(fromShoulder);
							float maxReach = armLengths[i] * (isJab ? Lerp(0.96f, 0.995f, lock) : 0.96f);
							if (dist > maxReach && dist > 1.0e-4f)
							{
								handTarget = shoulder + fromShoulder * (maxReach / dist);
							}
							if (isUppercut)
							{
								handFingers = Normalize(Lerp(handFingers, Normalize(Vec3{ 0.55f, 0.0f, 0.83f }), pw));
								handPalm = Normalize(Lerp(handPalm, Normalize(Vec3{ -0.83f, 0.0f, 0.55f }), pw));
								elbowPole = (shoulder + handTarget) * 0.5f + forward * 0.10f + Vec3{ 0.0f, 0.0f, -0.35f };
							}
							else
							{
								handFingers = Normalize(Lerp(handFingers, forward, pw));
								handPalm = Normalize(Lerp(handPalm, Vec3{ 0.0f, 0.0f, -1.0f }, pw));
								elbowPole = (shoulder + handTarget) * 0.5f + sideAxis * 0.18f + Vec3{ 0.0f, 0.0f, -0.16f };
							}
						}

						if (unarmedState.isActive && unarmedState.punchArm == i && unarmedState.move == EUnarmedMove::Uppercut)
						{
							// The uppercut's own path: the live aim shapes only the end of the arc
							handTarget = UppercutWristPath(guardTarget, shoulder, armLengths[i], sideAxis);
							elbowPole = shoulder + forward * 0.06f + sideAxis * 0.10f + Vec3{ 0.0f, 0.0f, -0.45f };
						}

						if (tauntState.isActive && tauntState.weight > 1.0e-4f && !unarmedState.isActive)
						{
							float tw = tauntState.weight;
							if (tauntState.type == ETauntType::Beckon && isLeadArm)
							{
								float wave = 0.06f * sinf(tauntState.elapsed * 9.0f);
								Vec3 beckonTarget = shoulder + forward * (0.34f - wave) + sideAxis * 0.04f + Vec3{ 0.0f, 0.0f, 0.08f + 0.03f * wave };
								handTarget = Lerp(handTarget, beckonTarget, tw);
								handPalm = NormalizeOr(Lerp(handPalm, forward * -1.0f, tw), handPalm);
								handFingers = NormalizeOr(Lerp(handFingers, Vec3{ 0.0f, 0.0f, 1.0f }, tw), handFingers);
							}
							else if (tauntState.type == ETauntType::Point && isLeadArm)
							{
								Vec3 pointTarget = shoulder + forward * (armLengths[i] * 0.88f) + Vec3{ 0.0f, 0.0f, 0.04f };
								handTarget = Lerp(handTarget, pointTarget, tw);
								handFingers = NormalizeOr(Lerp(handFingers, forward, tw), handFingers);
							}
							else if (tauntState.type == ETauntType::OpenChest)
							{
								Vec3 openTarget = shoulder + sideAxis * 0.30f - forward * 0.04f + Vec3{ 0.0f, 0.0f, -0.10f };
								handTarget = Lerp(handTarget, openTarget, tw);
							}
							else if (tauntState.type == ETauntType::GloveTap)
							{
								// Both gloves meet in front of the chest and tap together
								float tap = 0.035f * (0.5f + 0.5f * sinf(tauntState.elapsed * 11.0f));
								Vec3 tapTarget = shoulder + forward * 0.30f - sideAxis * (0.13f + tap) + Vec3{ 0.0f, 0.0f, -0.04f };
								handTarget = Lerp(handTarget, tapTarget, tw);
								handPalm = NormalizeOr(Lerp(handPalm, -sideAxis, tw), handPalm);
							}
							else if (tauntState.type == ETauntType::BoxingBeckon && isLeadArm)
							{
								// The lead glove comes down and forward a little from the guard, turns palm up, and curls "come on" twice.
								// The rear glove stays at the chin in its guard, so her guard never drops
								constexpr float CURL_SECONDS = 0.25f;  // Seconds of one "come on" curl
								constexpr float CURL_START = 0.30f;    // Seconds into the taunt when the first curl starts, after the glove has turned up
								float curl = 0.0f;
								float curlTime = tauntState.elapsed - CURL_START;
								if (curlTime > 0.0f && curlTime < 2.0f * CURL_SECONDS)
								{
									curl = 0.5f - 0.5f * cosf(curlTime * (2.0f * 3.14159265f / CURL_SECONDS));
								}
								Vec3 beckonTarget = guardTarget - forward * (0.04f * curl) + Vec3{ 0.0f, 0.0f, -0.10f + 0.05f * curl };
								handTarget = Lerp(handTarget, beckonTarget, tw);
								handPalm = NormalizeOr(Lerp(handPalm, Vec3{ 0.0f, 0.0f, 1.0f }, tw), handPalm);
								Vec3 curledFingers = NormalizeOr(forward * (1.0f - 0.8f * curl) + Vec3{ 0.0f, 0.0f, 0.9f * curl }, forward);
								handFingers = NormalizeOr(Lerp(handFingers, curledFingers, tw), handFingers);
							}
						}
						// Unarmed block: the blocking hand moves from her guard to the strike, by the parry weight, and gives a little after a strike lands on her arms
						if (reactiveDefence.option == EReactiveDefenceOption::Block && reactiveDefence.parryWeight > 1.0e-4f && reactiveDefence.blockArm == i && !unarmedState.isActive)
						{
							float bw = clamp(reactiveDefence.parryWeight, 0.0f, 1.0f);
							Vec3 meet = reactiveDefence.blockPointFacing;
							meet.x = clamp(meet.x, shoulder.x + 0.12f, shoulder.x + armLengths[i] * 0.80f);
							meet.z = clamp(meet.z, shoulder.z - 0.30f, shoulder.z + 0.22f);
							handTarget = Lerp(handTarget, meet, bw);
						}
						poseLogAfterBlock[i] = handTarget;
						if (unarmedBlockRecoil > 1.0e-4f && !unarmedState.isActive)
						{
							handTarget = handTarget - forward * (0.04f * unarmedBlockRecoil);
						}
						poseLogAfterRecoil[i] = handTarget;
						handTarget = PushOutOfTrunk(handTarget, 0.04f);
						poseLogAfterTrunk[i] = handTarget;
						if (useLowKickKF)
						{
							const auto& kf = *authoredKick;
							float ku = unarmedState.lowKickWeight;
							handTarget = Lerp(handTarget, kf.handPos[i] + unarmedState.lowKickModelOffset, ku);
							elbowPole = Lerp(elbowPole, kf.elbowPole[i] + unarmedState.lowKickModelOffset, ku);
							handFingers = NormalizeOr(Lerp(handFingers, kf.handFingers[i], ku), kf.handFingers[i]);
							handPalm = NormalizeOr(Lerp(handPalm, kf.handPalm[i], ku), kf.handPalm[i]);
						}
						if (sportState.gestureWeight > 1.0e-4f && i == (stance.lead == EWeaponHand::Left ? 0 : 1) && !unarmedState.isActive)
						{
							// Friendly gesture: the lead hand, holding nothing, raised before her chest, fingers up and palm towards the other fighter
							float gw = sportState.gestureWeight;
							Vec3 openHand = shoulder + forward * 0.30f + sideAxis * 0.06f + Vec3{ 0.0f, 0.0f, 0.10f };
							handTarget = Lerp(handTarget, openHand, gw);
							handFingers = NormalizeOr(Lerp(handFingers, Vec3{ 0.0f, 0.0f, 1.0f }, gw), handFingers);
							handPalm = NormalizeOr(Lerp(handPalm, forward, gw), handPalm);
						}
						// Smooth the final unarmed hand target relative to its shoulder, so a guard restart, a block, a neutralised push
						// or any later adjustment cannot move the hand in one frame. A punch, kick or taunt on this hand is left alone,
						// and the spring takes over from wherever that strike left the hand.
						if (unarmedMotion.isStarted)
						{
							bool handDriven = (unarmedState.isActive && unarmedState.punchArm == i && (unarmedState.punchWeight > 0.02f || unarmedState.jabWeight > 0.02f))
								|| (tauntState.isActive && tauntState.weight > 0.02f)
								|| useLowKickKF;
							if (!preview)
							{
								poseLogSpringIn[i] = handTarget;
								poseLogStagesValid[i] = true;
							}
							Vec3 desired = handTarget - shoulder;
							if (preview)
							{
								// The preview pose only builds the capsules, and it is called with dt 0. Snapping the spring here put the hand on the target before the real pose, so a guard change jumped
								if (!unarmedMotion.hasShown[i])
								{
									unarmedMotion.shown[i] = desired;
									unarmedMotion.hasShown[i] = true;
								}
							}
							else if (!unarmedMotion.hasShown[i] || handDriven)
							{
								unarmedMotion.shown[i] = desired;
								unarmedMotion.hasShown[i] = true;
							}
							else if (dt <= 0.0f)
							{
								// A zero-dt repose keeps the spring where it is, unless a live strike is driving this hand
							}
							else
							{
								float outHz = clamp(Weapons().fighter.unarmedGuardSpringHz * unarmedMotion.armHzScale[i], 0.4f, 6.0f);
								Maths::Physics::StepDampedSpring(unarmedMotion.shown[i].x, unarmedMotion.shownVelocity[i].x, desired.x, outHz, 1.0f, 0.0f, dt);
								Maths::Physics::StepDampedSpring(unarmedMotion.shown[i].y, unarmedMotion.shownVelocity[i].y, desired.y, outHz, 1.0f, 0.0f, dt);
								Maths::Physics::StepDampedSpring(unarmedMotion.shown[i].z, unarmedMotion.shownVelocity[i].z, desired.z, outHz, 1.0f, 0.0f, dt);
							}
							handTarget = shoulder + unarmedMotion.shown[i];
						}
						// The hands' spring smooths the hand, so the guard elbow follows that same hand. Punches and kicks keep their own poles;
						// a kick that is still blending starts from the guard pole of the smoothed hand
						{
							constexpr float GUARD_POLE_OUT_METRES = 0.16f;   // Metres the guard elbow pole lies out to the arm's own side
							constexpr float GUARD_POLE_DOWN_METRES = 0.28f;  // Metres the guard elbow pole lies below the middle of the arm
							bool polePunch = unarmedState.isActive && unarmedState.punchArm == i && unarmedState.punchWeight > 1.0e-4f;
							bool poleUppercut = unarmedState.isActive && unarmedState.punchArm == i && unarmedState.move == EUnarmedMove::Uppercut;
							Vec3 smoothedGuardPole = (shoulder + handTarget) * 0.5f + sideAxis * GUARD_POLE_OUT_METRES + Vec3{ 0.0f, 0.0f, -GUARD_POLE_DOWN_METRES };
							if (isDefensivePunchArm)
							{
								float defensiveTurn = unarmedState.punchChestTurnDeg * 3.14159265f / 180.0f;
								float dc = cosf(defensiveTurn);
								float ds = sinf(defensiveTurn);
								Vec3 defensiveOffset = smoothedGuardPole - shoulder;
								smoothedGuardPole = shoulder + Vec3{ defensiveOffset.x * dc - defensiveOffset.y * ds, defensiveOffset.x * ds + defensiveOffset.y * dc, defensiveOffset.z };
							}
							if (!polePunch && !poleUppercut)
							{
								if (useLowKickKF)
								{
									float kickShare = unarmedState.lowKickWeight;
									elbowPole = elbowPole + (smoothedGuardPole - baseGuardPole) * (1.0f - kickShare);
								}
								else
								{
									elbowPole = smoothedGuardPole;
								}
							}
							// Each bit names a specialised pole, so a change of any of them starts a handover blend
							int32 poleMode = (polePunch ? 1 : 0) | (poleUppercut ? 2 : 0) | (isDefensivePunchArm ? 4 : 0) | (useLowKickKF ? 8 : 0);
							elbowPole = BlendUnarmedPole(i, dt, preview, poleMode, shoulder, handTarget, elbowPole);
						}
						rig->Limbs().SetLimbTarget(arm, handTarget, elbowPole, 1.0f);
						LogArmIK(i, shoulder, handTarget, elbowPole);
						rig->Limbs().SetLimbEndOrientation(arm, handFingers, handPalm, 1.0f);
					}
					else
					{
						Vec3 rest = h.isDefined ? h.rest : Vec3{ 0.05f, i == 0 ? 0.2f : -0.2f, 0.95f };
						rest.z += WornHeelBodyRise() - stance.crouch;
						if (isAI) rest = rest + footPose.bodyShift;
						float armWeight = 0.6f;
						float orientWeight = 0.0f;
						Vec3 fingersDir = forward;
						Vec3 palmDir = sideAxis * -1.0f;
						if (tauntState.isActive && tauntState.weight > 1.0e-4f)
						{
							float tw = tauntState.weight;
							if (tauntState.type == ETauntType::Beckon)
							{
								float wave = 0.06f * sinf(tauntState.elapsed * 9.0f);
								Vec3 beckon = shoulder + forward * (0.36f - wave) + sideAxis * 0.04f + Vec3{ 0.0f, 0.0f, 0.08f + 0.03f * wave };
								rest = Lerp(rest, beckon, tw);
								armWeight = Lerp(0.6f, 1.0f, tw);
								orientWeight = tw;
								fingersDir = Vec3{ 0.0f, 0.0f, 1.0f };
								palmDir = forward * -1.0f;
							}
							else if (tauntState.type == ETauntType::OpenChest)
							{
								Vec3 open = shoulder + sideAxis * 0.34f - forward * 0.06f + Vec3{ 0.0f, 0.0f, -0.06f };
								rest = Lerp(rest, open, tw);
								armWeight = Lerp(0.6f, 1.0f, tw);
							}
						}
						if (sportState.gestureWeight > 1.0e-4f && i == (stance.lead == EWeaponHand::Left ? 0 : 1))
						{
							// Friendly gesture: the free lead hand raised before her chest, fingers up and palm towards the other fighter.
							// A hand on a grip or a shield is not moved, so a staff stays in both hands
							float gw = sportState.gestureWeight;
							Vec3 openHand = shoulder + forward * 0.30f + sideAxis * 0.06f + Vec3{ 0.0f, 0.0f, 0.10f };
							rest = Lerp(rest, openHand, gw);
							armWeight = Lerp(armWeight, 1.0f, gw);
							orientWeight = max(orientWeight, gw);
							fingersDir = NormalizeOr(Lerp(fingersDir, Vec3{ 0.0f, 0.0f, 1.0f }, gw), fingersDir);
							palmDir = NormalizeOr(Lerp(palmDir, forward, gw), palmDir);
						}
						Vec3 elbowPole = (shoulder + rest) * 0.5f + sideAxis * 0.3f - forward * 0.2f;
						rig->Limbs().SetLimbTarget(arm, rest, elbowPole, armWeight);
						LogArmIK(i, shoulder, rest, elbowPole);
						rig->Limbs().SetLimbEndOrientation(arm, fingersDir, palmDir, orientWeight);
					}
				}
			}

			AimHead(*pose, model, useLowKickKF ? (1.0f - unarmedState.lowKickWeight) : 1.0f);

			IK::DollSurroundings surroundings;
			rig->Solve(*pose, model, preview ? 0.0f : dt, surroundings);
			poseLogSolveCount++;

		}

		// Pose variation: the limb segments it turns. The arms, the legs, the clavicles and the spine, and the bones between them, but never the pelvis, never the neck/head chain and never the fingers
		void CollectVariationBones(ArrayInternal<Geometry::Bone> bones)
		{
			variationBones.clear();
			auto bodySkeleton = API::ForISkeletonComponent::Get(bodyId);
			auto* bodyPose = bodySkeleton ? bodySkeleton->DollPose() : nullptr;
			if (!bodyPose) return;
			int32 nBones = bodyPose->BoneCount();
			auto& doll = config.doll;
			std::vector<char> marked((size_t)nBones, 0);
			std::vector<char> headExcluded((size_t)nBones, 0);

			auto markChainInto = [&](cstr chain, std::vector<char>& dest)
			{
				cstr p = chain;
				while (p && *p)
				{
					while (*p == ' ' || *p == ',' || *p == '\t') p++;
					cstr start = p;
					while (*p && *p != ' ' && *p != ',' && *p != '\t') p++;
					if (p > start)
					{
						char name[128] = { 0 };
						size_t n = (size_t)(p - start);
						if (n < sizeof(name))
						{
							memcpy(name, start, n);
							int32 bi = FindBoneIndex(bones, name);
							if (bi >= 0 && bi < nBones) dest[(size_t)bi] = 1;
						}
					}
				}
			};

			markChainInto(doll.leftArm.c_str(), marked);
			markChainInto(doll.rightArm.c_str(), marked);
			markChainInto(doll.leftLeg.c_str(), marked);
			markChainInto(doll.rightLeg.c_str(), marked);
			markChainInto(doll.spine.c_str(), marked);
			for (int32 i = 0; i < 2; i++)
			{
				markChainInto(doll.weaponRig.hands[i].clavicle.c_str(), marked);
			}

			// Exclude the head chain (neck and head) and any descendants of it
			markChainInto(doll.gaze.headChain.c_str(), headExcluded);
			if (headBone >= 0 && headBone < nBones) headExcluded[(size_t)headBone] = 1;
			std::vector<char> excluded = headExcluded;
			for (int32 i = 0; i < nBones; i++)
			{
				int32 cur = bodyPose->Parent(i);
				while (cur >= 0 && cur < nBones)
				{
					if (headExcluded[(size_t)cur])
					{
						excluded[(size_t)i] = 1;
						break;
					}
					cur = bodyPose->Parent(cur);
				}
			}
			if (pelvisBone >= 0 && pelvisBone < nBones) excluded[(size_t)pelvisBone] = 1;

			// Bones between the marked ones, such as a spine bone the spine chain leaves out, up to but not including the pelvis
			for (int32 i = 0; i < nBones; i++)
			{
				if (!marked[(size_t)i] || excluded[(size_t)i]) continue;
				int32 cur = bodyPose->Parent(i);
				while (cur >= 0 && cur < nBones && !excluded[(size_t)cur] && !marked[(size_t)cur])
				{
					marked[(size_t)cur] = 1;
					cur = bodyPose->Parent(cur);
				}
			}

			for (int32 i = 0; i < nBones; i++)
			{
				if (marked[(size_t)i] && !excluded[(size_t)i]) variationBones.push_back(i);
			}
		}

		// Chooses a new random variant for each limb segment, into variationTargets
		void RollPoseVariation()
		{
			int32 n = (int32)variationBones.size();
			variationTargets.assign((size_t)n, Quat{ { 0.0f, 0.0f, 0.0f }, 1.0f });
			for (int32 i = 0; i < n; i++)
			{
				Vec3 axis = Random::NextNormalVector(variationRng);
				if (!TryNormalize(axis, axis)) axis = Vec3{ 0, 0, 1 };
				float degrees = Random::NextFloat(variationRng, 0.0f, clamp(poseVariationRangeDeg, 1.0f, 4.0f));
				Matrix4x4 m = PoseRotationAboutAxis(axis, Degrees{ degrees }.ToRadians());
				Matrix4x4::GetRotationQuat(m, variationTargets[(size_t)i]);
			}
		}

		const WeaponStage& VariationSettings() const
		{
			return host ? *host : *this;
		}

		// Starts a blend from the offset shown now to a newly chosen variant. The blend lasts the Variation period as it is now,
		// and keeps that length if the slider moves while it runs, so the shown offset never jumps
		void BeginVariationBlend(float period)
		{
			int32 n = (int32)variationBones.size();
			variationBlendFrom.assign((size_t)n, Quat{ { 0.0f, 0.0f, 0.0f }, 1.0f });
			if (variationOffsets.size() == (size_t)n)
			{
				variationBlendFrom = variationOffsets;
			}
			else
			{
				variationOffsets = variationBlendFrom;
			}
			RollPoseVariation();
			variationBlendElapsed = 0.0f;
			variationBlendSeconds = clamp(period, 0.1f, 0.4f);
			isVariationBlending = true;
		}

		// Advances the blend with a smoothstep, so each limb leaves and reaches its offsets gently.
		// inGuard: when the blend finishes, the next variant is chosen and blended to over the current period, carrying any time left over
		void AdvanceVariationBlend(float dt, float period, bool inGuard)
		{
			int32 n = (int32)variationBones.size();
			if (variationBlendFrom.size() != (size_t)n || variationTargets.size() != (size_t)n || variationOffsets.size() != (size_t)n)
			{
				BeginVariationBlend(period);
			}

			variationBlendElapsed += max(0.0f, dt);
			int32 blends = 0;
			while (isVariationBlending && variationBlendElapsed >= variationBlendSeconds && blends < 8)
			{
				float leftover = variationBlendElapsed - variationBlendSeconds;
				variationOffsets = variationTargets;
				isVariationBlending = false;
				blends++;
				if (!inGuard) break;
				BeginVariationBlend(period);
				variationBlendElapsed = leftover;
			}
			if (blends >= 8 && variationBlendElapsed >= variationBlendSeconds)
			{
				variationBlendElapsed = 0.0f;
			}

			if (isVariationBlending)
			{
				float u = variationBlendSeconds > 1.0e-6f ? clamp(variationBlendElapsed / variationBlendSeconds, 0.0f, 1.0f) : 1.0f;
				float smooth = u * u * (3.0f - 2.0f * u);
				for (int32 i = 0; i < n; i++)
				{
					variationOffsets[(size_t)i] = InterpolateRotations(variationBlendFrom[(size_t)i], variationTargets[(size_t)i], smooth);
				}
			}
		}

		void ClearPoseVariation()
		{
			variationOffsets.clear();
			variationBlendFrom.clear();
			variationTargets.clear();
			variationBlendElapsed = 0.0f;
			isVariationBlending = false;
			variationWasSwinging = false;
			variationGuardClock = 0.0f;
		}

		// Advances the variation blends and picks the variants. Guard: when a blend to a variant finishes, the next variant is chosen and blended to over the period.
		// A swing or a shown keyframe: one variant per key frame, blended to from the offset shown when the swing reaches it, then held.
		// Discrete combat keyframes: one orientation per shown keyframe. None of this touches the stance, the guard transition or the swing clock
		void UpdatePoseVariation(float dt)
		{
			const WeaponStage& s = VariationSettings();
			if (!s.isPoseVariationOn || isDead || variationBones.empty())
			{
				ClearPoseVariation();
				return;
			}

			float period = clamp(s.poseVariationPeriod, 0.1f, 0.4f);

			if (isKeyframeMode)
			{
				int32 key = 1000 + keyframeIndex * 16 + swingChoice;
				if (key != variationHeldKey || variationOffsets.empty())
				{
					variationHeldKey = key;
					BeginVariationBlend(period);
				}
				variationWasSwinging = false;
				AdvanceVariationBlend(dt, period, false);
				return;
			}

			if (isSwinging)
			{
				auto* sw = Swing();
				int32 segment = 0;
				if (sw)
				{
					float approachSec = hasSwingFrom ? max(0.0f, sw->approach) : 0.0f;
					float swingT = swingSeconds - approachSec;
					for (int32 k = 0; k < sw->keyCount; k++)
					{
						if (swingT >= sw->keys[k].time) segment = k + 1;
					}
					if (swingT > max(0.0f, sw->duration)) segment = sw->keyCount + 1; // The recovery
				}
				int32 key = segment;
				if (!variationWasSwinging || key != variationHeldKey || variationOffsets.empty())
				{
					variationHeldKey = key;
					BeginVariationBlend(period);
				}
				variationWasSwinging = true;
				variationGuardClock = 0.0f;
				AdvanceVariationBlend(dt, period, false);
				return;
			}

			// Guard, including a guard to guard transition, which carries on undisturbed while the offset blends
			if (variationWasSwinging || variationOffsets.empty())
			{
				variationWasSwinging = false;
				variationGuardClock = 0.0f;
				BeginVariationBlend(period);
			}
			AdvanceVariationBlend(dt, period, true);
		}

		// Turns each limb segment by its small random offset, on top of the pose combat gave it. The pelvis is never in the list
		void ApplyPoseVariation(Skinning::ISkeletonPose& pose)
		{
			if (variationOffsets.size() != variationBones.size()) return;
			int32 nBones = pose.BoneCount();
			for (size_t i = 0; i < variationBones.size(); i++)
			{
				int32 bone = variationBones[i];
				if (bone < 0 || bone >= nBones || bone == pelvisBone) continue;
				Quat current = DisplayedLocalRotation(pose, bone);
				Matrix4x4 currentM = Matrix4x4::Identity();
				Matrix4x4 offsetM = Matrix4x4::Identity();
				Matrix4x4::FromQuat(current, currentM);
				Matrix4x4::FromQuat(variationOffsets[i], offsetM);
				Quat turned;
				Matrix4x4::GetRotationQuat(currentM * offsetM, turned);
				SetDisplayedLocalRotation(pose, bone, turned);
			}
		}

		struct HandVariationSnapshot
		{
			int32 count = 0;
			int32 handBone[2] = { -1, -1 };
			float along[2] = { 0.0f, 0.0f };
			Matrix4x4 handBefore[2] = { Matrix4x4::Identity(), Matrix4x4::Identity() };
		};

		// Captures each gripping hand's transform in facing space right before ApplyPoseVariation or a keyframed crosspiece jab runs
		HandVariationSnapshot CaptureGrippingHands(const Skinning::ISkeletonPose& pose, cr_m4x4 model, const WeaponSettings* weapon, bool ignoreVariation = false, int32 onlyHand = -1) const
		{
			HandVariationSnapshot snap;
			if (!weapon || (!ignoreVariation && (variationBones.empty() || variationOffsets.size() != variationBones.size()))) return snap;
			int32 nBones = pose.BoneCount();
			for (int32 i = 0; i < 2; i++)
			{
				if (onlyHand >= 0 && i != onlyHand) continue;
				if (!isOnGrip[i]) continue;
				int32 hb = handBones[i];
				if (hb < 0 || hb >= nBones) continue;
				const WeaponGrip* grip = nullptr;
				for (int32 j = 0; j < weapon->gripCount; j++)
				{
					if (weapon->grips[j].hand == (EWeaponHand)i) grip = &weapon->grips[j];
				}
				if (!grip) continue;
				snap.handBone[snap.count] = hb;
				snap.along[snap.count] = grip->along;
				snap.handBefore[snap.count] = model * pose.GetBoneWorld(hb);
				snap.count++;
			}
			return snap;
		}

		// Moves weaponFrame to follow the hand motion introduced by ApplyPoseVariation.
		// One gripping hand carries the weapon rigidly; two gripping hands align the shaft through both moved grip points.
		void AdjustWeaponFrameForVariation(const Skinning::ISkeletonPose& pose, cr_m4x4 model, const WeaponSettings& weapon, const HandVariationSnapshot& snap)
		{
			if (snap.count <= 0) return;

			Matrix4x4 delta[2] = { Matrix4x4::Identity(), Matrix4x4::Identity() };
			for (int32 k = 0; k < snap.count; k++)
			{
				Matrix4x4 handAfter = model * pose.GetBoneWorld(snap.handBone[k]);
				delta[k] = handAfter * InvertMatrix(snap.handBefore[k]);
			}

			if (snap.count == 1)
			{
				weaponFrame = delta[0] * weaponFrame;
				return;
			}

			Vec3 g0Before = WeaponPointAt(weapon, weaponFrame, snap.along[0]);
			Vec3 g1Before = WeaponPointAt(weapon, weaponFrame, snap.along[1]);
			Vec3 g0After{ 0, 0, 0 };
			Vec3 g1After{ 0, 0, 0 };
			TransformPosition(delta[0], g0Before, g0After);
			TransformPosition(delta[1], g1Before, g1After);

			float alongSpan = snap.along[1] - snap.along[0];
			Vec3 oldZ = Maths::GetColumn(weaponFrame, 2);
			Vec3 newZ{ 0, 0, 1 };
			if (fabsf(alongSpan) > 1.0e-4f)
			{
				Vec3 span = (g1After - g0After) * (alongSpan > 0.0f ? 1.0f : -1.0f);
				if (!TryNormalize(span, newZ))
				{
					TransformDirection(delta[0], oldZ, newZ);
					newZ = NormalizeOr(newZ, Vec3{ 0, 0, 1 });
				}
			}
			else
			{
				TransformDirection(delta[0], oldZ, newZ);
				newZ = NormalizeOr(newZ, Vec3{ 0, 0, 1 });
			}

			Vec3 oldX = Maths::GetColumn(weaponFrame, 0);
			Vec3 x0{ 0, 0, 0 };
			Vec3 x1{ 0, 0, 0 };
			TransformDirection(delta[0], oldX, x0);
			TransformDirection(delta[1], oldX, x1);
			Vec3 avgX = x0 + x1;
			Vec3 newX = avgX - newZ * Dot(avgX, newZ);
			if (!TryNormalize(newX, newX))
			{
				newX = x0 - newZ * Dot(x0, newZ);
				if (!TryNormalize(newX, newX))
				{
					Vec3 fallback = fabsf(newZ.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
					newX = NormalizeOr(fallback - newZ * Dot(fallback, newZ), Vec3{ 1, 0, 0 });
				}
			}
			Vec3 newY = Cross(newZ, newX);

			float midAlong = 0.5f * (snap.along[0] + snap.along[1]);
			float holdAlong = WeaponHoldAlong(weapon);
			Vec3 midAfter = (g0After + g1After) * 0.5f;
			Vec3 newHold = midAfter + newZ * (holdAlong - midAlong);
			weaponFrame = Maths::FrameFromAxes(newX, newY, newZ, newHold);
		}

		// The bind-pose local rotation of a bone, from the bind world transforms
		Matrix4x4 BindLocalRotation(const Skinning::ISkeletonPose& pose, int32 bone) const
		{
			Matrix4x4 bindWorld = PoseExtractPureRotation(pose.GetBindWorld(bone));
			int32 parent = pose.Parent(bone);
			if (parent < 0) return bindWorld;
			Matrix4x4 parentBind = PoseExtractPureRotation(pose.GetBindWorld(parent));
			return PoseTranspose3x3(parentBind) * bindWorld;
		}

		// The rotation a bone has now relative to its bind pose, IK correction included
		Quat DisplayedLocalRotation(const Skinning::ISkeletonPose& pose, int32 bone) const
		{
			Matrix4x4 bindLocal = BindLocalRotation(pose, bone);
			Matrix4x4 local = PoseExtractPureRotation(pose.GetBoneLocal(bone));
			Matrix4x4 correction = Matrix4x4::Identity();
			if (pose.TryGetIKCorrection(bone, OUT correction))
			{
				local = local * PoseExtractPureRotation(correction);
			}
			Quat q;
			Matrix4x4::GetRotationQuat(PoseTranspose3x3(bindLocal) * local, q);
			return q;
		}

		// Gives a bone a rotation relative to its bind pose, dropping its IK correction so the rig's solve does not stay on top of it
		void SetDisplayedLocalRotation(Skinning::ISkeletonPose& pose, int32 bone, const Quat& rotation) const
		{
			Matrix4x4 r = Matrix4x4::Identity();
			Matrix4x4::FromQuat(rotation, r);
			pose.SetRotation(bone, r);
			pose.SetIKCorrection(bone, Matrix4x4::Identity());
		}

		// The authored jab: each saved bone of Jab-Final, the pelvis excepted, turns from where the guard posed it towards its saved local rotation by the jab weight
		void ApplyJabFinalPose(Skinning::ISkeletonPose& pose)
		{
			if (!unarmedState.isActive || !unarmedState.useJabKeyframe || !hasJabPose) return;
			int32 arm = unarmedState.punchArm;
			if (arm < 0 || arm > 1) return;
			float ku = clamp(unarmedState.jabWeight, 0.0f, 1.0f);
			if (ku <= 1.0e-4f) return;
			int32 nBones = pose.BoneCount();
			float guardLine = PunchLineRadians(pose, arm);
			for (const auto& br : jabVariants[arm])
			{
				if (br.bone < 0 || br.bone >= nBones) continue;
				if (br.bone == pelvisBone) continue;
				// Her hips turn under the jab, and legs held at saved angles to them would swing her feet round, so the legs stay as solved to her footing
				if (!isCrosspieceJab && IsLegBone(pose, br.bone)) continue;
				Quat from = DisplayedLocalRotation(pose, br.bone);
				Quat q = InterpolateRotations(from, br.localRotation, ku);
				SetDisplayedLocalRotation(pose, br.bone, q);
			}
			if (!isCrosspieceJab) TurnShouldersIntoJab(pose, arm, ku, guardLine);
		}

		// True if the bone is a hip joint or hangs from one
		bool IsLegBone(const Skinning::ISkeletonPose& pose, int32 bone) const
		{
			for (int32 b = bone; b >= 0 && b < pose.BoneCount(); b = pose.Parent(b))
			{
				if (b == hipBones[0] || b == hipBones[1]) return true;
			}
			return false;
		}

		// The way the arm points, from the shoulder to the hand, seen from above in her facing space: 0 is straight ahead, to her left positive
		float PunchLineRadians(const Skinning::ISkeletonPose& pose, int32 arm) const
		{
			int32 nBones = pose.BoneCount();
			if (shoulderBones[arm] < 0 || shoulderBones[arm] >= nBones || handBones[arm] < 0 || handBones[arm] >= nBones) return 0.0f;
			Vec3 line = (lastModel * pose.GetBoneWorld(handBones[arm])).GetPosition() - (lastModel * pose.GetBoneWorld(shoulderBones[arm])).GetPosition();
			return (line.x * line.x + line.y * line.y) > 1.0e-6f ? atan2f(line.y, line.x) : 0.0f;
		}

		// Turns a bone, and all that hangs from it, about the vertical through its joint, to her left positive
		// Unarmed slip and weave: the spine turns and leans the head off the line, by the parry weight, which ramps in and out smoothly
		void ApplyUnarmedDefenceBodyLayer(Skinning::ISkeletonPose& pose) const
		{
			if (!IsUnarmed() || reactiveDefence.parryWeight <= 1.0e-4f) return;
			bool slip = reactiveDefence.option == EReactiveDefenceOption::Slip;
			bool weave = reactiveDefence.option == EReactiveDefenceOption::Weave;
			if (!slip && !weave) return;
			float w = clamp(reactiveDefence.parryWeight, 0.0f, 1.0f);
			const auto& ai = Weapons().fighter;
			float side = reactiveDefence.slipSide;
			float turnDeg = (slip ? ai.unarmedSlipDegrees : ai.unarmedWeaveTurnDegrees) * side * w;
			int32 n = (int32)getUpSpineBones.size();
			if (n <= 0) return;
			const int32* spine = getUpSpineBones.data();
			for (int32 k = 0; k < n; k++)
			{
				TurnBoneAboutUp(pose, spine[k], turnDeg / (float)n);
			}
		}

		// Unarmed slip or weave: how far she leans forward, degrees, by the defence weight
		float UnarmedDefenceLean() const
		{
			if (!IsUnarmed() || reactiveDefence.parryWeight <= 1.0e-4f) return 0.0f;
			float w = clamp(reactiveDefence.parryWeight, 0.0f, 1.0f);
			if (reactiveDefence.option == EReactiveDefenceOption::Weave) return Weapons().fighter.unarmedWeaveLeanDegrees * w;
			if (reactiveDefence.option == EReactiveDefenceOption::Slip) return Weapons().fighter.unarmedSlipLeanDegrees * w;
			return 0.0f;
		}

		// Unarmed slip: how far her torso rolls to the side, degrees to her left positive, carrying her head off the line
		float UnarmedDefenceRoll() const
		{
			if (!IsUnarmed() || reactiveDefence.parryWeight <= 1.0e-4f || reactiveDefence.option != EReactiveDefenceOption::Slip) return 0.0f;
			return Weapons().fighter.unarmedSlipDegrees * 0.5f * reactiveDefence.slipSide * clamp(reactiveDefence.parryWeight, 0.0f, 1.0f);
		}

		// How far a weave lowers her pelvis, metres, so her knees bend as she dips under the strike
		float UnarmedWeaveDrop() const
		{
			if (!IsUnarmed() || reactiveDefence.option != EReactiveDefenceOption::Weave) return 0.0f;
			return max(0.0f, Weapons().fighter.unarmedWeaveDrop) * clamp(reactiveDefence.parryWeight, 0.0f, 1.0f);
		}

		void TurnBoneAboutUp(Skinning::ISkeletonPose& pose, int32 bone, float degrees) const
		{
			Matrix4x4 world = PoseExtractPureRotation(pose.GetBoneWorld(bone));
			Matrix4x4 turn = PoseTranspose3x3(world) * Matrix4x4::RotateRHAnticlockwiseZ(Degrees{ degrees }) * world;
			Matrix4x4 local = Matrix4x4::Identity();
			Matrix4x4::FromQuat(DisplayedLocalRotation(pose, bone), local);
			Quat q;
			Matrix4x4::GetRotationQuat(local * turn, q);
			SetDisplayedLocalRotation(pose, bone, q);
		}

		// Jab-Final sets the spine square to the hips, so the turn of the chest and of the punching shoulder is put back on top of it, by the jab weight.
		// The punching arm is then steered from the line it had in the guard to straight ahead, so the fist does not swerve as the chest turns, and the head is turned back to keep looking at her target.
		// guardLine is the PunchLineRadians of the guard
		void TurnShouldersIntoJab(Skinning::ISkeletonPose& pose, int32 arm, float weight, float guardLine) const
		{
			constexpr int32 MAX_CHAIN = 16;
			constexpr float REAR_GUARD_SHARE = 0.5f; // The share of the chest's turn taken back out of the other arm, so its hand stays by the chin
			int32 nBones = pose.BoneCount();
			auto isBone = [nBones](int32 bone) { return bone >= 0 && bone < nBones; };
			if (!isBone(headBone) || !isBone(shoulderBones[0]) || !isBone(shoulderBones[1])) return;

			auto isAbove = [&pose, &isBone](int32 ancestor, int32 bone)
			{
				for (int32 b = pose.Parent(bone); isBone(b); b = pose.Parent(b))
				{
					if (b == ancestor) return true;
				}
				return false;
			};

			// The spine is what the head and the shoulder both hang from, the neck what only the head does, and the clavicle what only the shoulder does
			int32 spine[MAX_CHAIN];
			int32 spineCount = 0;
			int32 neck[MAX_CHAIN];
			int32 neckCount = 0;
			for (int32 b = headBone; isBone(b) && b != pelvisBone; b = pose.Parent(b))
			{
				if (isAbove(pelvisBone, b) && isAbove(b, shoulderBones[arm]))
				{
					if (spineCount < MAX_CHAIN) spine[spineCount++] = b;
				}
				else if (!isAbove(b, shoulderBones[arm]) && neckCount < MAX_CHAIN)
				{
					neck[neckCount++] = b;
				}
			}
			int32 clavicle = pose.Parent(shoulderBones[arm]);
			bool hasClavicle = isBone(clavicle) && !isAbove(clavicle, headBone);

			float chestTurn = unarmedState.hipYawDeg * weight;
			if (spineCount > 0)
			{
				float twist = unarmedState.spineTwistDeg * weight;
				for (int32 i = spineCount - 1; i >= 0; i--) TurnBoneAboutUp(pose, spine[i], twist / (float)spineCount);
				chestTurn += twist;
			}
			if (hasClavicle) TurnBoneAboutUp(pose, clavicle, unarmedState.jabShoulderTurnDeg * weight);
			float steer = guardLine * (1.0f - weight) - PunchLineRadians(pose, arm);
			TurnBoneAboutUp(pose, shoulderBones[arm], Degrees(Radians{ atan2f(sinf(steer), cosf(steer)) }).degrees);
			TurnBoneAboutUp(pose, shoulderBones[1 - arm], -chestTurn * REAR_GUARD_SHARE);
			for (int32 i = neckCount - 1; i >= 0; i--) TurnBoneAboutUp(pose, neck[i], -chestTurn / (float)neckCount);
		}

		// Spread a sudden jump of the drawn weapon, relative to her pelvis, over the following frames while she is not swinging.
		// A constraint that moves the staff several centimetres in one frame otherwise snaps both arms. Swings are left alone, and so is
		// ordinary guard motion, which stays under the jump threshold. Both gripping hands are solved back onto the shaft afterwards.
		void SpreadDrawnWeaponJump(float dt, cr_m4x4 model)
		{
			auto* pose = BodyPose();
			auto* weapon = HeldWeapon();
			if (!pose || !weapon || pelvisBone < 0 || dt <= 1.0e-4f || isDead || isWeaponDropped)
			{
				hasDrawnWeapon = false;
				isSpreadingDrawnJump = false;
				return;
			}

			Matrix4x4 pelvisInPlacement = model * pose->GetBoneWorld(pelvisBone);
			Matrix4x4 toPelvis = InvertMatrix(pelvisInPlacement);
			Matrix4x4 relative = toPelvis * weaponFrame;
			Vec3 target = relative.GetPosition();

			if (!drawnUpdatedThisAdvance)
			{
				previousDrawnHold = lastDrawnHold;
				previousDrawnVelocity = drawnHoldVelocity;
			}

			Vec3 output = target;
			if (hasDrawnWeapon && !isSwinging)
			{
				Vec3 predicted = previousDrawnHold + previousDrawnVelocity * dt;
				float unexpected = Length(target - predicted) / dt;
				constexpr float JUMP_SPEED = 6.0f; // Metres per second beyond the motion predicted from the previous frame
				if (unexpected > JUMP_SPEED) isSpreadingDrawnJump = true;

				if (isSpreadingDrawnJump)
				{
					Vec3 toTarget = target - previousDrawnHold;
					float distance = Length(toTarget);
					constexpr float SPREAD_SPEED = 3.0f; // Metres per second the drawn hold may close on the jumped target
					float maxStep = SPREAD_SPEED * dt;
					if (distance > maxStep && distance > 1.0e-6f)
					{
						output = previousDrawnHold + toTarget * (maxStep / distance);
					}
					else
					{
						output = target;
						isSpreadingDrawnJump = false;
					}
				}
			}
			else
			{
				isSpreadingDrawnJump = false;
			}

			if (LengthSq(output - target) > 1.0e-10f)
			{
				poseLogSpreadPull = Length(target - output);
				relative.SetPosition(output);
				weaponFrame = pelvisInPlacement * relative;
				if (EnforceWeaponGrips(*pose, model)) SolveGrasps(*pose, model, weapon);
				simulatedFrame = weaponFrame;
			}

			if (hasDrawnWeapon)
			{
				drawnHoldVelocity = (output - previousDrawnHold) / dt;
			}
			else
			{
				drawnHoldVelocity = { 0, 0, 0 };
			}
			lastDrawnHold = output;
			hasDrawnWeapon = true;
			drawnUpdatedThisAdvance = true;
		}

		void PoseDoll(float dt)
		{
			bustPoseDt = dt;
			bustFlareApplied[0] = false;
			bustFlareApplied[1] = false;
			UpdatePoseVariation(dt);
			auto* pose = BodyPose();
			auto* weapon = HeldWeapon();
			if (!pose || !rig) return;

			auto& doll = config.doll;
			// The AI mode carries her body and the weapon's intention by the footwork, turns her hips against the swing and shifts her pelvis over her feet
			Vec3 carry = IsAIOn() ? footPose.bodyShift : Vec3{ 0, 0, 0 };
			carry.z += WornHeelBodyRise();
			Vec3 aim{ 0, 0, 0 };
			aimCarryApplied = 0.0f;
			aimWeightApplied = 0.0f;
			auto* aimSwing = Swing();
			bool armedAim = isAttacking && isAttackLaunched && !IsUnarmed() && !isCrosspieceJab && aimSwing;
			bool thrustAim = armedAim && aimSwing->kind == Combat::EAttackKind::Thrust && !aimSwing->buttStrike;
			// Any armed strike, cut or thrust, is angled about the grip toward its spot, so a spot from the ground to above her head can be met
			bool pivotAim = armedAim && !aimSwing->buttStrike;
			aimStrikeZ = 0.0f;
			aimLimit = 0.0f;
			logAimY = 0.0f;
			logAimZ = 0.0f;
			logTargetY = 0.0f;
			logSwingPos = Vec3{ 0, 0, 0 };
			logSwingBlade = Vec3{ 1, 0, 0 };
			if (!isSwinging)
			{
				ResetSwingAimState();
			}
			if (isAttacking && isAttackLaunched)
			{
				if (armedAim)
				{
					// An armed strike uses one smoothly varying offset computed from where the (possibly mirrored) swing, carried by the footwork,
					// crosses or comes closest to the spot, shifted back by the smoothed arm delay estimated during windup.
					// Heavily smoothed during windup, frozen from the Strike key through FollowThrough, then eased back to 0 in Recovery.
					float w = StrikeAimWeight();
					aimWeightApplied = w;
					float carryZ = IsAIOn() ? footPose.bodyShift.z : 0.0f;
					auto& attackSettings = Weapons().attack;
					float mostZ = 0.5f * (armLengths[0] + armLengths[1]) + stance.crouch + max(0.0f, attackSettings.lungeCrouch) + max(0.0f, attackSettings.brakeCrouch);
					auto* aimWeapon = HeldWeapon();
					if (aimWeapon)
					{
						float holdAlong = WeaponHoldAlong(*aimWeapon);
						mostZ += aimSwing->kind == Combat::EAttackKind::Thrust && !aimSwing->buttStrike ? aimWeapon->length - holdAlong : 0.75f * (aimWeapon->length - holdAlong);
					}
					bool hasPredicted = false;
					auto* aimTarget = Target();
					Combat::VulnerableSpot aimSpot;
					if (aimWeapon && aimTarget && aimTarget->TryGetSpot(attackSpot, OUT aimSpot))
					{
						float reachCarryNow = StrikeReachCarry();
						Matrix4x4 sampledFrame = Matrix4x4::Translate(carry + Vec3{ reachCarryNow, 0.0f, 0.0f }) * WeaponPoseMatrix(weaponPose);
						Matrix4x4 sampledWorld = placement * sampledFrame;
						logSwingPos = sampledWorld.GetPosition();
						logSwingBlade = NormalizeOr(Maths::GetColumn(sampledWorld, 2), Vec3{ 1, 0, 0 });
						logTargetY = aimSpot.worldPosition.y;

						float swingPoseSec = jabPrepSeconds > 0 ? max(0.0f, swingSeconds - jabPrepSeconds) : swingSeconds;
						float approachSec = 0.0f;
						float windupEndSec = 0.0f;
						float strikeAtSec = 0.0f;
						float endSec = 0.0f;
						float recoverySec = 0.001f;
						GetSwingTiming(*aimSwing, OUT approachSec, OUT windupEndSec, OUT strikeAtSec, OUT endSec, OUT recoverySec);
						bool pastStrike = swingPoseSec >= strikeAtSec;

						if (!pastStrike || !hasAimCrossOffset)
						{
							Vec3 spotFacing{ 0, 0, 0 };
							TransformPosition(InvertMatrix(placement), aimSpot.worldPosition, spotFacing);
							float crossSec = -1.0f;
							Vec3 contactStrike{ 0, 0, 0 };
							PredictAimCrossing(*aimSwing, *aimWeapon, spotFacing, carry, reachCarryNow, approachSec, windupEndSec, endSec, aimArmDelay, OUT crossSec, OUT contactStrike);
							aimPredCrossTime = crossSec;
							TransformPosition(placement, contactStrike, aimPredCrossPos);
							aimCrossStrikeZ = contactStrike.z;

							Vec3 rawOffset{ 0.0f, clamp(spotFacing.y - contactStrike.y, -mostZ, mostZ), clamp(spotFacing.z - contactStrike.z, -mostZ, mostZ) };
							if (!hasAimCrossOffset)
							{
								aimCrossOffset = rawOffset;
								hasAimCrossOffset = true;
							}
							else
							{
								constexpr float AIM_OFFSET_SMOOTH_RATE = 6.0f; // Heavy smoothing during windup (time constant ~0.17 s)
								float alpha = Maths::Smoothing::GetEaseFraction(AIM_OFFSET_SMOOTH_RATE, max(dt, 1.0e-4f));
								aimCrossOffset = Lerp(aimCrossOffset, rawOffset, alpha);
							}
						}

						aimOffsetFrozen = pastStrike && swingPoseSec < endSec;
						aim.y = clamp(aimCrossOffset.y * w, -mostZ, mostZ);
						aim.z = clamp(aimCrossOffset.z * w, -mostZ, mostZ);
						aimStrikeZ = aimCrossStrikeZ;
						hasPredicted = true;
					}
					if (!hasPredicted)
					{
						float comp = -carryZ * w;
						aim.y = clamp(aimShift.y * w, -mostZ, mostZ);
						aim.z = clamp(aimShift.z * w + comp, -mostZ, mostZ);
						if (attackProfile >= 0 && attackProfile < profileCount) aimStrikeZ = strikePoints[attackProfile].z + carryZ;
					}
					aimCarryApplied = -carryZ * w;
					aimLimit = mostZ;
				}
				else
				{
					aim = aimShift * swingExtension;
					aimWeightApplied = swingExtension;
				}
			}
			TrackPunchSpot(dt);
			AdvanceOneTwo(dt);
			unarmedState = ComputeUnarmedStrikeState(carry, aim);
			AdvanceUnarmedGuardMotion(dt);
			UpdatePunchAim(dt);
			if (oneTwoStep == EOneTwoStep::Jab && punchAimUsable) oneTwoJabAim = punchAimPoint;
			if (oneTwoStep == EOneTwoStep::Cross && punchAimUsable)
			{
				if (!oneTwoCrossAimSet)
				{
					oneTwoCrossAim = punchAimPoint;
					float opening = max(0.0f, Weapons().fighter.unarmedOneTwoOpeningMetres);
					if (oneTwoConfirm == EOneTwoConfirm::Blocked || oneTwoConfirm == EOneTwoConfirm::Slipped || oneTwoConfirm == EOneTwoConfirm::GuardShift)
					{
						// The jab moved her guard: aim the cross past the arm that moved, on the side that arm left open
						float side = 1.0f;
						if (oneTwoConfirm == EOneTwoConfirm::Blocked && oneTwoBlockArm == 0) side = -1.0f;
						if (oneTwoConfirm == EOneTwoConfirm::Blocked && oneTwoBlockArm == 1) side = 1.0f;
						oneTwoCrossAim.y += side * opening;
						cstr name = oneTwoConfirm == EOneTwoConfirm::Blocked ? "PastBlock" : (oneTwoConfirm == EOneTwoConfirm::Slipped ? "PastSlip" : "PastGuardShift");
						CopyFixedText(oneTwoOpening, sizeof(oneTwoOpening), name);
					}
					else
					{
						CopyFixedText(oneTwoOpening, sizeof(oneTwoOpening), "Straight");
					}
					oneTwoCrossAimSet = true;
				}
				punchAimPoint = oneTwoCrossAim;
			}
			UpdateKickAim(dt);
			Degrees counter = Radians{ counterTurn };
			Degrees hipYaw{ stance.hipYaw.degrees + counter.degrees + unarmedState.hipYawDeg };
			Vec3 modelPos{ BodyLunge() + carry.x + balanceShift.x + unarmedState.pelvisShiftX, carry.y + balanceShift.y + unarmedState.pelvisShiftY, -stance.crouch - unarmedState.crouchDelta - lungeCrouch + carry.z - UnarmedWeaveDrop() };
			{
				RootNormalParts& trace = rootTrace.next;
				trace.ai = IsAIOn();
				trace.footwork = trace.ai ? footPose.bodyShift : Vec3{ 0, 0, 0 };
				trace.lunge = Vec3{ BodyLunge(), 0, 0 };
				trace.balance = Vec3{ balanceShift.x, balanceShift.y, 0 };
				trace.unarmed = Vec3{ unarmedState.pelvisShiftX, unarmedState.pelvisShiftY, 0 };
				trace.posture = Vec3{ 0, 0, -stance.crouch - unarmedState.crouchDelta - lungeCrouch + carry.z - trace.footwork.z - UnarmedWeaveDrop() };
				trace.kick = Vec3{ 0, 0, 0 };
			}
			if (unarmedState.isActive && (unarmedState.useLowKickKeyframe || unarmedState.useRoundhouseKeyframes || unarmedState.useHighKickKeyframe) && unarmedState.kickLeg >= 0 && unarmedState.kickLeg < 2 && unarmedState.supportLeg >= 0 && unarmedState.supportLeg < 2 && (unarmedState.useHighKickKeyframe ? highKickVariants[unarmedState.kickLeg].isValid : (unarmedState.useRoundhouseKeyframes ? hasRoundhousePoses : lowKickVariants[unarmedState.kickLeg].isValid)))
			{
				int32 sup = unarmedState.supportLeg;
				bool isLeftLead = stance.lead == EWeaponHand::Left;
				bool isLead = (sup == 0) == isLeftLead;
				Vec3 foot = isLead ? stance.leadFoot : stance.rearFoot;
				Matrix4x4 bindFoot = pose->GetBindWorld(footBones[sup]);
				float heelRad = WornHeelSlopeRad();
				bool isHeeled = heelRad > 1.0e-4f;
				Vec3 guardSupportAnkle{ foot.x, foot.y, bindFoot.GetPosition().z };
				if (IsAIOn())
				{
					Vec3 shift = isLead ? footPose.leadFootShift : footPose.rearFootShift;
					float outward = foot.y >= 0 ? 1.0f : -1.0f;
					guardSupportAnkle.x += shift.x;
					guardSupportAnkle.y += shift.y + outward * footPose.spread;
					guardSupportAnkle.z += shift.z + (isHeeled ? 0.0f : footPose.heelLift);
				}
				if (isHeeled)
				{
					guardSupportAnkle.z += HeelAnkleRise(sup, heelRad);
				}
				LowKickKeyframeVariant authoredKickScratch;
				const LowKickKeyframeVariant* authoredKick = AuthoredKickKeyframe(OUT authoredKickScratch);
				const auto& kf = authoredKick ? *authoredKick : lowKickVariants[unarmedState.kickLeg];
				unarmedState.lowKickModelOffset = guardSupportAnkle - kf.anklePos[sup];
				float ku = unarmedState.lowKickWeight;
				hipYaw = Degrees{ (stance.hipYaw.degrees + counter.degrees) * (1.0f - ku) };
				modelPos = Lerp(modelPos, unarmedState.lowKickModelOffset, ku);
				rootTrace.next.kick = modelPos - (rootTrace.next.footwork + rootTrace.next.lunge + rootTrace.next.balance + rootTrace.next.unarmed + rootTrace.next.posture);
			}
			Matrix4x4 model = Maths::GetHeadingMatrix(doll.modelForward, hipYaw, modelPos);
			lastModel = model;

			// The capsules of the body as it is posed for this frame's target weapon, not of the last frame's result: the body is posed once to the
			// target, without advancing the rig's easing, and its capsules taken, so the collision solve starts from the same state every frame and settles the same way
			// An AI attack aims its strike at the live spot, by as much as the swing is extended
			lastCarry = carry;
			if (dt > 0.0f)
			{
				Maths::Physics::StepDampedSpring(weaponRecoilOffset.x, weaponRecoilVelocity.x, 0.0f, 6.0f, 0.85f, 0.0f, dt);
				Maths::Physics::StepDampedSpring(weaponRecoilOffset.y, weaponRecoilVelocity.y, 0.0f, 6.0f, 0.85f, 0.0f, dt);
				Maths::Physics::StepDampedSpring(weaponRecoilOffset.z, weaponRecoilVelocity.z, 0.0f, 6.0f, 0.85f, 0.0f, dt);
			}
			// A thrust raises the hand only part of the way and turns the blade about the grip for the rest, so the point goes to the spot
			constexpr float PIVOT_HAND_AIM_SHARE = 0.5f; // Share of the aim correction taken by moving the hand; the blade turns about the grip for the rest
			logAimY = aim.y;
			logAimZ = aim.z;
			Vec3 handAim = pivotAim ? aim * PIVOT_HAND_AIM_SHARE : aim;
			weaponFrame = Matrix4x4::Translate(carry + handAim) * WeaponPoseMatrix(weaponPose);
			// A weapon strike whose target is further than its authored strike, but within her arms' reach, is carried forward to meet it,
			// as far as her arms allow, in step with the swing. BringGripsWithinReach still holds it back if a grip would leave its arm
			float reachCarry = StrikeReachCarry();
			if (reachCarry != 0.0f) weaponFrame.SetPosition(weaponFrame.GetPosition() + Vec3{ reachCarry, 0.0f, 0.0f });
			if (pivotAim && LengthSq(aim) > 1.0e-8f)
			{
				auto* aimWeapon = HeldWeapon();
				if (aimWeapon)
				{
					Vec3 hold = weaponFrame.GetPosition();
					Vec3 bladeDir = NormalizeOr(Maths::GetColumn(weaponFrame, 2), Vec3{ 1, 0, 0 });
					// A thrust is aimed by its point, a cut by its striking point, three quarters along the blade from the hold
					float holdAlong = WeaponHoldAlong(*aimWeapon);
					float tipAlong = thrustAim ? aimWeapon->length - holdAlong : 0.75f * (aimWeapon->length - holdAlong); // Metres from the hold to the aimed point
					Vec3 tip = hold + bladeDir * tipAlong;
					Vec3 wantedTip = tip + aim * (1.0f - PIVOT_HAND_AIM_SHARE);
					Vec3 wantedDir = wantedTip - hold;
					if (tipAlong > 1.0e-3f && LengthSq(wantedDir) > 1.0e-8f)
					{
						wantedDir = NormalizeOr(wantedDir, bladeDir);
						// Keep the turn within AimAngleDegrees, so the strike keeps its character and a two handed weapon's grips stay near their hands
						float maxTurn = max(0.0f, (float)Weapons().attack.aimAngle.ToRadians());
						float turn = acosf(clamp(Dot(bladeDir, wantedDir), -1.0f, 1.0f));
						if (turn > maxTurn && turn > 1.0e-4f)
						{
							Vec3 axis = Cross(bladeDir, wantedDir);
							if (LengthSq(axis) > 1.0e-10f)
							{
								wantedDir = NormalizeOr(TransformDirection(Maths::Kinematics::RotationAboutAxis(NormalizeOr(axis, Vec3{ 0, 1, 0 }), maxTurn), bladeDir), wantedDir);
							}
						}
						weaponFrame = Maths::Kinematics::RotationBetween(bladeDir, wantedDir) * weaponFrame;
						weaponFrame.SetPosition(hold);
					}
				}
			}
			pose->ClearIKCorrections();
			poseLogIKClearCount++;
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

			// A staff held high whose rear grip the reach solve left behind its shoulder slides forward through her hands until both can be met
			gripSlide = 0;
			if (weapon)
			{
				FitStaffGripSpacing(weaponFrame, *pose, model);
				weapon = HeldWeapon();
			}

			// Procedural fallback if a crosspiece jab runs without an authored Jab-Final pose
			if (weapon && isCrosspieceJab && unarmedState.isActive && !unarmedState.useJabKeyframe && unarmedState.punchWeight > 1.0e-4f)
			{
				weaponFrame.SetPosition(weaponFrame.GetPosition() + Vec3{ 0.35f * unarmedState.punchWeight, 0.0f, 0.12f * unarmedState.punchWeight });
				BringGripsWithinReach(*weapon, weaponFrame, *pose, model);
			}

			// The intention the arms chase, before they lag behind it
			{
				Matrix4x4 intentWorld = placement * weaponFrame;
				logIntentPos = intentWorld.GetPosition();
				logIntentBlade = NormalizeOr(Maths::GetColumn(intentWorld, 2), Vec3{ 1, 0, 0 });
				auto* lagSwing = Swing();
				if (weapon && lagSwing && !weapon->isUnarmed)
				{
					aimIntentStrike = WeaponPointAt(*weapon, weaponFrame, AimedAlong(*weapon, *lagSwing));
				}
			}

			// The arms and weapon chase that, the intention, with inertia (disabled in discrete Keyframes mode and keyframed crosspiece jabs)
			if (weapon && IsPhysicsOn() && !isKeyframeMode && !isCrosspieceJab)
			{
				StepArmPhysics(dt, *weapon, weaponFrame, *pose, model);
			}
			else
			{
				hasArmBody = false;
				weaponLag = 0;
				substeps = 0;
				isMuscleLimited = false;
				if (weapon && !isKeyframeMode && LengthSq(weaponRecoilOffset) > 1.0e-8f)
				{
					weaponFrame.SetPosition(weaponFrame.GetPosition() + weaponRecoilOffset);
					BringGripsWithinReach(*weapon, weaponFrame, *pose, model);
				}
			}
			{
				auto* lagSwing = Swing();
				if (weapon && lagSwing && !weapon->isUnarmed && isSwinging)
				{
					aimDrawnStrike = WeaponPointAt(*weapon, weaponFrame, AimedAlong(*weapon, *lagSwing));
					float swingPoseSec = jabPrepSeconds > 0 ? max(0.0f, swingSeconds - jabPrepSeconds) : swingSeconds;
					float approachSec = 0.0f;
					float windupEndSec = 0.0f;
					float strikeAtSec = 0.0f;
					float endSec = 0.0f;
					float recoverySec = 0.001f;
					GetSwingTiming(*lagSwing, OUT approachSec, OUT windupEndSec, OUT strikeAtSec, OUT endSec, OUT recoverySec);
					bool inWindup = armedAim && swingPoseSec < strikeAtSec;
					UpdateArmDelayEstimate(dt, swingPoseSec, aimIntentStrike, aimDrawnStrike, inWindup);
				}
			}

			// The solver's slide, after the intention and the physics pose have both had their say: taken at once when it grows, so the rear hand is never left behind
			// its shoulder, and eased back when it shrinks, so the spacing does not jump or flicker from frame to frame as the pose moves about the solver's threshold
			auto* base = Weapon();
			if (!base || base->material != EWeaponMaterial::Wood || base->gripCount < 2) gripSlide = heldGripSlide = 0;
			if (isKeyframeMode || gripSlide >= heldGripSlide)
			{
				heldGripSlide = gripSlide;
			}
			else
			{
				heldGripSlide += (gripSlide - heldGripSlide) * Maths::Smoothing::GetEaseFraction(1.0f / GRIP_SLIDE_RELEASE_SECONDS, dt);
				if (heldGripSlide - gripSlide < 1.0e-4f) heldGripSlide = gripSlide;
			}
			gripSlide = heldGripSlide;
			weapon = HeldWeapon();


			pose->ClearIKCorrections();
			poseLogIKClearCount++;
			PoseBody(dt, model, false);
			areFeetKnown = true;
			SolveGrasps(*pose, model, weapon);
			if (!weapon && IsUnarmed())
			{
				AlignUnarmedWrists(*pose, model);
				AlignUnarmedWrists(*pose, model);
				SolveUnarmedFists(*pose, model);
				LimitUnarmedFingerBend(*pose);
				LimitUnarmedFingerBend(*pose);
			}
			HandVariationSnapshot jabHandSnap;
			if (weapon && isCrosspieceJab && unarmedState.isActive && unarmedState.useJabKeyframe)
			{
				jabHandSnap = CaptureGrippingHands(*pose, model, weapon, true, unarmedState.punchArm);
			}
			ApplyJabFinalPose(*pose);
			AimAuthoredJabByIK(*pose);
			if (weapon && isCrosspieceJab && jabHandSnap.count > 0)
			{
				AdjustWeaponFrameForVariation(*pose, model, *weapon, jabHandSnap);
			}
			HandVariationSnapshot handSnap = CaptureGrippingHands(*pose, model, weapon);
			ApplyPoseVariation(*pose);
			if (weapon && handSnap.count > 0) AdjustWeaponFrameForVariation(*pose, model, *weapon, handSnap);
			if (sportState.gestureWeight > 1.0e-4f)
			{
				// A small nod: the head dips and rises once over the gesture
				constexpr float NOD_RADIANS = 0.22f; // About 12 degrees down at the bottom of the nod
				float total = max(0.2f, Weapons().exchange.sportGestureSeconds);
				float dip = 0.5f - 0.5f * cosf(2.0f * 3.14159265f * clamp(sportState.gestureElapsed / total, 0.0f, 1.0f));
				if (headBone >= 0 && headBone < pose->BoneCount())
				{
					Quat cur = DisplayedLocalRotation(*pose, headBone);
					Matrix4x4 curM = Matrix4x4::Identity();
					Matrix4x4::FromQuat(cur, curM);
					Matrix4x4 deltaM = PoseRotationAboutAxis(Vec3{ 0, 1, 0 }, Radians{ NOD_RADIANS * dip * sportState.gestureWeight });
					Quat turned;
					Matrix4x4::GetRotationQuat(curM * deltaM, turned);
					SetDisplayedLocalRotation(*pose, headBone, turned);
				}
			}
			ApplyUnarmedDefenceBodyLayer(*pose);
			if (tauntState.isActive && tauntState.weight > 1.0e-4f)
			{
				HandVariationSnapshot tauntSnap = CaptureGrippingHands(*pose, model, weapon, true);
				ApplyTauntBodyLayer(*pose);
				if (weapon && tauntSnap.count > 0) AdjustWeaponFrameForVariation(*pose, model, *weapon, tauntSnap);
			}
			if (weapon && EnforceWeaponGrips(*pose, model)) SolveGrasps(*pose, model, weapon);
			SpreadDrawnWeaponJump(dt, model);
			UpdateBalance(dt, model);

			KeepArmsOutOfBust(*pose);

			if (eyeAppendage == -1) AimEyes(*pose, model, dt);

			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			if (skeleton) skeleton->MarkPaletteStale();

			// She is posed in her facing space; her placement puts her bodies in the world
			Matrix4x4 bodyToWorld = placement * model;
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body)
			{
				rootTrace.next.placement = placement;
				LogNormalRootWrite(body->Model().GetPosition(), bodyToWorld);
				body->SetModelMatrix(bodyToWorld);
			}
			if (headBone >= 0)
			{
				Matrix4x4 headWorld = bodyToWorld * pose->GetBoneWorld(headBone);
				headWorldPosition = headWorld.GetPosition();
				hasHeadWorldPosition = true;
				if (customHairActive && customHairEntityId)
				{
					auto hairBody = API::ForIBodyComponent::Get(customHairEntityId);
					if (hairBody) hairBody->SetModelMatrix(headWorld);
				}
			}
			else
			{
				float travel = footwork ? footwork->Travel() : 0.0f;
				headWorldPosition = TransformPosition(placement, Vec3{ travel, 0.0f, 1.65f });
				hasHeadWorldPosition = true;
			}

			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
				if (appendage) appendage->SetModelMatrix(bodyToWorld);
				auto appendageSkeleton = API::ForISkeletonComponent::Get(appendageIds[i]);
				auto* appendagePose = appendageSkeleton ? appendageSkeleton->DollPose() : nullptr;
				if (appendagePose && !appendageMaps[i].empty())
				{
					appendagePose->ClearIKCorrections();
					IK::FollowLeaderPose(*pose, *appendagePose, ArrayInternal<int32>{ appendageMaps[i].data(), appendageMaps[i].size() });
					if (eyeAppendage == i) AimEyes(*appendagePose, model, dt);
					appendageSkeleton->MarkPaletteStale();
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
				Matrix4x4 endFrame = rig->Limbs().LimbEndFrame(ArmOf((EWeaponHand)i));
				Vec3 palmPoint{ 0, 0, 0 };
				TransformPosition(model * pose->GetBoneWorld(handBones[i]), endFrame.GetPosition(), palmPoint);
				gripGap = max(gripGap, Length(palmPoint - WeaponPointAt(*weapon, weaponFrame, grip->along)));
			}

			if (fabsf(gripSlide - builtGripSlide) > 1.0e-4f || fabsf(slide - builtSlide) > 1.0e-4f)
			{
				BuildWeaponMesh();
				builtGripSlide = gripSlide;
				builtSlide = slide;
			}

			auto weaponBody = API::ForIBodyComponent::Get(weaponId);
			if (weaponBody) weaponBody->SetModelMatrix(placement * weaponFrame);

			if (showVolumes)
			{
				BuildVolumesMesh();
				auto volumesBody = API::ForIBodyComponent::Get(volumesId);
				if (volumesBody) volumesBody->SetModelMatrix(placement);
			}

			// Her spots where she now stands, for the other fighter
			dollTarget->Update(*pose, bodyToWorld);

			// Where she and her weapon are, for her ragdoll and the weapon she drops if she is killed
			posedBodyToWorld = bodyToWorld;
			lastWeaponWorld = hasWeaponWorld ? weaponWorld : placement * weaponFrame;
			weaponWorld = placement * weaponFrame;
			weaponWorldDt = dt;
			hasWeaponWorld = true;
			if (!weapon && IsUnarmed() && unarmedState.isActive)
			{
				Vec3 ua{ 0, 0, 0 };
				Vec3 ub{ 0, 0, 0 };
				float ur = 0.0f;
				if (TryGetWorldRod(OUT ua, OUT ub, OUT ur))
				{
					lastUnarmedTipWorld = hasUnarmedTipWorld ? unarmedTipWorld : ub;
					unarmedTipWorld = ub;
					unarmedTipDt = dt;
					hasUnarmedTipWorld = true;
				}
			}
			else
			{
				hasUnarmedTipWorld = false;
			}

			RememberUnarmedGuardHands();
		}

		// ---- Kill and revive ----

		// Her doll goes limp from the pose she is in, her knees buckling and her upper body tipping back, and her weapon drops from her hands. She stops fighting, and the opponent stops attacking her
		void Kill()
		{
			auto* pose = BodyPose();
			if (!pose || !ragdoll)
			{
				SafeFormat(Root().lastEvent, "No ragdoll: %s", ragdollError.length() > 0 ? ragdollError.c_str() : "she has no doll");
				return;
			}

			Vec3 facing = NormalizeOr(TransformDirection(placement, Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
			Vec3 left = Cross(Vec3{ 0, 0, 1 }, facing);
			Ragdoll::RagdollStart start;
			start.modelToWorld = posedBodyToWorld;
			float speed = footwork && IsAIOn() ? footwork->Speed() : 0.0f;
			start.velocity = facing * clamp(speed, -3.0f, 3.0f);
			start.kneeBuckleSpeed = 0.7f;
			start.upperBodyPush = facing * -0.35f + left * Random::NextFloat(attackRng, -0.25f, 0.25f);
			try
			{
				ragdoll->Start(*pose, start);
			}
			catch (IException& ex)
			{
				SafeFormat(Root().lastEvent, "Ragdoll: %s", ex.Message());
				return;
			}

			ClearPhysicalCombatState();
			isDead = true;
			deadSeconds = 0;
			deadFaceSeed = Random::Next(attackRng);
			DropWeapon();
			isSwinging = false;
			phase = ESwingPhase::None;
			swingSeconds = 0;
			EndAttack();
			isWithdrawing = false;
			if (defence) defence->Cancel();
			defenceSense = Combat::DefenceSense();
			defenceCommand = Combat::DefenceCommand();
			isGuardActive = false;
			isGuardTransition = false;
			hasParryLine = false;
			isParryPoseApplied = false;
			ClearFootPoseTraced();
			solve = WeaponSolveResult();
			if (gaze) gaze->Lock(Combat::TargetSpotIndex::Invalid());
			gazeSpot = Combat::TargetSpotIndex::Invalid();
			if (opponent) opponent->OnTargetDown();
			SafeFormat(Root().lastEvent, "%s is dead", FighterName());
		}

		// The fighter she fought is dead: her swing breaks off into her guard, and her exchange starts again
		void OnTargetDown()
		{
			if (isSwinging || isAttacking) ForceIntoGuard(false);
			CancelAttack();
			isWithdrawing = false;
			if (exchange) exchange->Reset();
			if (defence) defence->Cancel();
			defenceSense = Combat::DefenceSense();
			hasParryLine = false;
		}

		// Back to life where she started, in the stance of her guard, her weapon in her hands, her footwork, exchange and defence afresh
		void Revive()
		{
			ClearCombatEffects();
			isDead = false;
			ClearPhysicalCombatState();
			if (ragdoll) ragdoll->Stop();
			ClearDeadFace();
			isWeaponDropped = false;
			hasWeaponWorld = false;
			lunge = 0;
			slide = 0;
			gripSlide = heldGripSlide = 0;
			recoilLunge = recoilSlide = 0;
			isGuardTransition = false;
			if (guardChoice < 0 && guardCount > 0) guardChoice = 0;
			ResetToStance();
			if (opponent && opponent->exchange) opponent->exchange->Reset();
			SafeFormat(Root().lastEvent, "%s is alive again", FighterName());
		}

		// Her face slackened in death, by the nodes of her Face, easing in as she falls. Put on each frame after her Face follows her body
		void MakeDeadFace(Dolls::Skinning::ISkeletonPose& facePose)
		{
			if (deadFaceNodes.empty()) return;
			Rococo::Face::FaceAnguish anguish;
			anguish.seed = deadFaceSeed;
			anguish.weight = Maths::SmoothStep01(deadSeconds / DEAD_FACE_EASE_SECONDS);
			Rococo::Face::MakeAnguished(facePose, deadFaceNodes.data(), (int32)deadFaceNodes.size(), anguish);
		}

		// The corrections of the bones of her dead face taken off, before her Face follows her body again
		void UndoDeadFace(Dolls::Skinning::ISkeletonPose& facePose)
		{
			for (auto& node : deadFaceNodes)
			{
				if (node.bone >= 0 && node.bone < facePose.BoneCount()) facePose.SetIKCorrection(node.bone, Matrix4x4::Identity());
			}
		}

		// Her living face back: the corrections of her Face, the dead face among them, cleared, to be set again by the next frame of her alive
		void ClearDeadFace()
		{
			deadSeconds = 0;
			if (deadFaceAppendage < 0 || deadFaceAppendage >= appendageEntityCount) return;
			auto appendageSkeleton = API::ForISkeletonComponent::Get(appendageIds[deadFaceAppendage]);
			auto* appendagePose = appendageSkeleton ? appendageSkeleton->DollPose() : nullptr;
			if (!appendagePose) return;
			appendagePose->ClearIKCorrections();
			appendageSkeleton->MarkPaletteStale();
		}

		// A frame of her dead: the ragdoll falls and settles, the appendages keep to her body, and the weapon falls where it was dropped
		void StepDead(float dt)
		{
			auto* pose = BodyPose();
			if (!pose || !ragdoll) return;

			deadSeconds += dt;
			ragdoll->Advance(dt);
			ragdoll->Apply(*pose);
			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			if (skeleton) skeleton->MarkPaletteStale();
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body)
			{
				LogPathRootWrite(body->Model().GetPosition(), posedBodyToWorld, ERootShift::Ragdoll, ERootPath::Ragdoll);
				body->SetModelMatrix(posedBodyToWorld);
			}

			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
				if (appendage) appendage->SetModelMatrix(posedBodyToWorld);
				auto appendageSkeleton = API::ForISkeletonComponent::Get(appendageIds[i]);
				auto* appendagePose = appendageSkeleton ? appendageSkeleton->DollPose() : nullptr;
				if (appendagePose && !appendageMaps[i].empty())
				{
					if (i == deadFaceAppendage) UndoDeadFace(*appendagePose); // The dead face is put on afresh each frame, not on top of the last; the other corrections, as those of her eyes, are kept
					IK::FollowLeaderPose(*pose, *appendagePose, ArrayInternal<int32>{ appendageMaps[i].data(), appendageMaps[i].size() });
					if (i == deadFaceAppendage) MakeDeadFace(*appendagePose);
					appendageSkeleton->MarkPaletteStale();
				}
			}

			Matrix4x4 worldToFacing = InvertMatrix(placement);
			AdvanceDroppedWeapon(dt);
			if (isWeaponDropped)
			{
				weaponFrame = worldToFacing * droppedFrame;
				auto weaponBody = API::ForIBodyComponent::Get(weaponId);
				if (weaponBody) weaponBody->SetModelMatrix(droppedFrame);
			}

			if (showVolumes)
			{
				UpdateCapsules(*pose, worldToFacing * posedBodyToWorld);
				solve = WeaponSolveResult();
				BuildVolumesMesh();
				auto volumesBody = API::ForIBodyComponent::Get(volumesId);
				if (volumesBody) volumesBody->SetModelMatrix(placement);
			}

			dollTarget->Update(*pose, posedBodyToWorld);
			if (headBone >= 0)
			{
				headWorldPosition = (posedBodyToWorld * pose->GetBoneWorld(headBone)).GetPosition();
				hasHeadWorldPosition = true;
			}
		}

		// Her grip lets go: the weapon is a rod of two particles, its butt and point, moving as it moved in her hands
		void DropWeapon()
		{
			isWeaponDropped = false;
			auto* weapon = HeldWeapon();
			if (!weapon) return;

			Matrix4x4 world = placement * weaponFrame;
			droppedHold = WeaponHoldAlong(*weapon);
			Vec3 ends[2] = { Vec3{ 0, 0, -droppedHold }, Vec3{ 0, 0, weapon->length - droppedHold } };
			float radii[2] = { max(weapon->radius * 1.15f, weapon->pommelRadius), max(0.004f, weapon->tipRadius > 0 ? weapon->tipRadius : 0.5f * weapon->radius) };
			for (int32 i = 0; i < 2; i++)
			{
				auto& p = droppedEnds[i];
				p = Maths::Physics::PhysicsParticle();
				p.position = p.previous = TransformPosition(world, ends[i]);
				p.radius = radii[i];
				p.inverseMass = 1.0f;
				droppedVelocities[i] = Vec3{ 0, 0, 0 };
				if (hasWeaponWorld && weaponWorldDt > 1.0e-3f)
				{
					Vec3 before = TransformPosition(lastWeaponWorld, ends[i]);
					Vec3 v = (p.position - before) * (1.0f / weaponWorldDt);
					float speed = Length(v);
					droppedVelocities[i] = speed > 6.0f ? v * (6.0f / speed) : v; // A swing at full speed, not a jump of the pose
				}
			}

			droppedLink.a = 0;
			droppedLink.b = 1;
			droppedLink.length = Length(droppedEnds[1].position - droppedEnds[0].position);
			droppedFrame = world;
			droppedAxis = NormalizeOr(droppedEnds[1].position - droppedEnds[0].position, Vec3{ 0, 0, 1 });
			droppedStillSeconds = 0;
			isDroppedAsleep = false;
			hasDroppedVelocity = true;
			isWeaponDropped = true;
		}

		// The dropped weapon under gravity, onto the floor with no bounce, friction and damping, until it rests. Its frame turns by the least turn of its rod, rolled flat once it lies on the floor, so a cross lies on it
		void AdvanceDroppedWeapon(float dt)
		{
			if (!isWeaponDropped || isDroppedAsleep) return;
			dt = min(dt, 1.0f / 30.0f);
			if (!(dt > 0)) return;

			constexpr int32 SUBSTEPS = 8;
			float h = dt / (float)SUBSTEPS;
			if (hasDroppedVelocity)
			{
				for (int32 i = 0; i < 2; i++) Maths::Physics::SetParticleVelocity(droppedEnds[i], droppedVelocities[i], h);
				hasDroppedVelocity = false;
			}

			Maths::Physics::ParticleFloor floor;
			floor.height = 0;
			floor.friction = 0.6f;
			float fastest = 0;
			for (int32 s = 0; s < SUBSTEPS; s++)
			{
				Maths::Physics::IntegrateParticles(droppedEnds, 2, Vec3{ 0, 0, -9.81f }, h);
				for (int32 pass = 0; pass < 2; pass++)
				{
					Maths::Physics::SolveParticleLinks(droppedEnds, 2, &droppedLink, 1);
					Maths::Physics::SolveParticleFloor(droppedEnds, 2, floor.height);
				}
				Maths::Physics::ApplyParticleFloorFriction(droppedEnds, 2, floor, h);
				Maths::Physics::DampParticleMotion(droppedEnds, 2, 0.1f, 0.8f, h);
				fastest = max(fastest, Maths::Physics::GetMaxParticleSpeed(droppedEnds, 2, h));
			}

			Vec3 axis = droppedAxis;
			if (TryNormalize(droppedEnds[1].position - droppedEnds[0].position, OUT axis, 1.0e-5f))
			{
				Matrix4x4 turn = IK::RotationBetween(droppedAxis, axis);
				Vec3 at = droppedFrame.GetPosition();
				droppedFrame.SetPosition(Vec3{ 0, 0, 0 });
				droppedFrame = turn * droppedFrame;
				droppedAxis = axis;

				// On the floor it rolls flat: its x axis, the cross, eases into the floor's plane
				bool isOnFloor = droppedEnds[0].floorPush > 0 || droppedEnds[1].floorPush > 0 || min(droppedEnds[0].position.z - droppedEnds[0].radius, droppedEnds[1].position.z - droppedEnds[1].radius) < 0.01f;
				if (isOnFloor)
				{
					Vec3 x{ droppedFrame.row0.x, droppedFrame.row1.x, droppedFrame.row2.x };
					Vec3 flat = Cross(axis, Vec3{ 0, 0, 1 });
					if (Dot(flat, x) < 0) flat = -flat;
					Vec3 flatUnit{ 0, 0, 0 };
					if (TryNormalize(flat, OUT flatUnit, 0.05f))
					{
						float roll = Maths::Kinematics::TwistAbout(Maths::Kinematics::RotationBetween(x, flatUnit), axis);
						float k = Maths::Smoothing::GetEaseFraction(6.0f, dt);
						droppedFrame = Maths::Kinematics::RotationAboutAxis(axis, roll * k) * droppedFrame;
					}
				}
				droppedFrame.SetPosition(at);
			}
			droppedFrame.SetPosition(droppedEnds[0].position + droppedAxis * droppedHold);

			droppedStillSeconds = fastest < 0.03f ? droppedStillSeconds + dt : 0.0f;
			if (droppedStillSeconds > 0.5f) isDroppedAsleep = true;
		}

		// ---- Parries and hits, judged after both fighters are posed, on their weapons and bodies in the world ----

		cstr FighterName() const
		{
			return host ? "Fighter 2" : "Fighter 1";
		}

		// The stage the app made, which keeps the last event for the panel
		WeaponStage& Root()
		{
			return host ? *host : *this;
		}

		const WeaponStage& Root() const
		{
			return host ? *host : *this;
		}

		// Dominant (main) gripping hand of a weapon: Right when present (upper grip on two-hand swords and staffs, sole grip on one-hand swords), else the first grip
		static EWeaponHand MainHandOf(const WeaponSettings& weapon)
		{
			for (int32 i = 0; i < weapon.gripCount; i++)
			{
				if (weapon.grips[i].hand == EWeaponHand::Right) return EWeaponHand::Right;
			}
			return weapon.gripCount > 0 ? weapon.grips[0].hand : EWeaponHand::Right;
		}

		// Keeps a weapon dragged by the main hand from clipping through the floor (z = 0) by pivoting minimally about the grip
		static void KeepDraggedWeaponAboveFloor(const WeaponSettings& weapon, cr_vec3 pivotWorld, Matrix4x4& heldWorld)
		{
			Vec3 butt = WeaponPointAt(weapon, heldWorld, 0.0f);
			Vec3 tip = WeaponPointAt(weapon, heldWorld, weapon.length);
			float floorZ = max(0.015f, weapon.radius);
			float minZ = min(butt.z, tip.z);
			if (minZ >= floorZ) return;

			Vec3 lowEnd = butt.z < tip.z ? butt : tip;
			Vec3 v = lowEnd - pivotWorld;
			float len = Length(v);
			float horiz = sqrtf(v.x * v.x + v.y * v.y);
			if (len <= 0.05f || horiz <= 0.02f) return;

			float targetDz = floorZ - pivotWorld.z;
			if (targetDz <= v.z) return;

			Vec3 axis{ 0, 0, 0 };
			if (!TryNormalize(Cross(v, Vec3{ 0, 0, 1 }), OUT axis, 1.0e-5f)) return;

			float sinA = clamp(v.z / len, -1.0f, 1.0f);
			float sinB = clamp(targetDz / len, -1.0f, 1.0f);
			float angle = asinf(sinB) - asinf(sinA);
			if (angle <= 1.0e-4f) return;

			float half = 0.5f * angle;
			Quat q{ axis * sinf(half), cosf(half) };
			Matrix4x4 rot = Matrix4x4::Identity();
			Matrix4x4::FromQuat(q, rot);
			heldWorld = Matrix4x4::Translate(pivotWorld) * rot * Matrix4x4::Translate(pivotWorld * -1.0f) * heldWorld;
		}

		// Drags the held weapon along with the fighter's main hand during ragdoll and walking recovery
		void UpdateDraggedWeapon(const Skinning::ISkeletonPose& pose, cr_m4x4 bodyToWorld, float dt)
		{
			if (hitRagdollHandBone < 0 || hitRagdollHandBone >= pose.BoneCount()) return;
			Matrix4x4 handWorld = bodyToWorld * pose.GetBoneWorld(hitRagdollHandBone);
			Matrix4x4 heldWorld = handWorld * hitRagdollWeaponLocal;
			if (auto* weapon = HeldWeapon())
			{
				KeepDraggedWeaponAboveFloor(*weapon, handWorld.GetPosition(), heldWorld);
			}
			Matrix4x4 worldToFacing = InvertMatrix(placement);
			weaponFrame = worldToFacing * heldWorld;
			auto weaponBody = API::ForIBodyComponent::Get(weaponId);
			if (weaponBody) weaponBody->SetModelMatrix(heldWorld);
			lastWeaponWorld = weaponWorld;
			weaponWorld = heldWorld;
			weaponWorldDt = dt;
		}

		// Keeps every bone's displayed model-space transform so a short handoff blend can transition seamlessly into the walk or guard
		void CaptureRagdollPose(const Skinning::ISkeletonPose& pose, cr_m4x4 captureModelToWorld, float blendSeconds = RAGDOLL_HANDOFF_BLEND_SECONDS)
		{
			int32 nBones = pose.BoneCount();
			ragdollRecoverFrom.assign((size_t)nBones, Matrix4x4::Identity());
			for (int32 b = 0; b < nBones; b++)
			{
				ragdollRecoverFrom[(size_t)b] = pose.GetBoneWorld(b);
			}
			ragdollCaptureModelToWorld = captureModelToWorld;
			hasRagdollRecoverStart = false;
			ragdollCaptureWeaponWorld = weaponWorld; // Every caller captures the pose as last drawn, together with this weapon
			hasRagdollCaptureWeapon = HeldWeapon() != nullptr && hasWeaponWorld && !isWeaponDropped && fabsf(Determinant(weaponWorld)) > 1.0e-12f;
			ragdollCaptureWasOnGrip[0] = isOnGrip[0];
			ragdollCaptureWasOnGrip[1] = isOnGrip[1];
			ragdollRecoverDuration = max(0.05f, blendSeconds);
			ragdollRecoverWeight = 1.0f;
		}

		// Blends smoothly from the captured pose into the pose solved this frame (used for the short handoff from get-up or upright stagger into walk/guard)
		void BlendRagdollRecovery(Skinning::ISkeletonPose& pose, cr_m4x4 bodyToWorld, float dt)
		{
			if (ragdollRecoverWeight <= 1.0e-4f || ragdollRecoverFrom.empty())
			{
				poseLogBlendSkipCount++;
				return;
			}
			if (!hasRagdollRecoverStart)
			{
				ragdollRecoverStartBodyToWorld = bodyToWorld;
				hasRagdollRecoverStart = true;
			}
			if (dt > 0.0f)
			{
				ragdollRecoverWeight = max(0.0f, ragdollRecoverWeight - dt / max(0.05f, ragdollRecoverDuration));
			}
			float w = Maths::SmoothStep01(ragdollRecoverWeight);
			if (w <= 1.0e-4f)
			{
				poseLogBlendSkipCount++;
				ragdollRecoverFrom.clear();
				ragdollRecoverWeight = 0.0f;
				return;
			}
			poseLogBlendApplyCount++;

			int32 nBones = min(pose.BoneCount(), (int32)ragdollRecoverFrom.size());
			if (nBones <= 0) return;
			Matrix4x4 capturedToModel = InvertMatrix(ragdollRecoverStartBodyToWorld) * ragdollCaptureModelToWorld;
			std::vector<Matrix4x4> fromModel((size_t)nBones, Matrix4x4::Identity());
			std::vector<Matrix4x4> fromLocal((size_t)nBones, Matrix4x4::Identity());
			std::vector<Matrix4x4> targetLocal((size_t)nBones, Matrix4x4::Identity());
			for (int32 b = 0; b < nBones; b++)
			{
				fromModel[(size_t)b] = capturedToModel * ragdollRecoverFrom[(size_t)b];
			}
			for (int32 b = 0; b < nBones; b++)
			{
				int32 parent = pose.Parent(b);
				if (parent >= 0 && parent < nBones)
				{
					const Matrix4x4& fromParent = fromModel[(size_t)parent];
					fromLocal[(size_t)b] = fabsf(Determinant(fromParent)) > 1.0e-12f ? InvertMatrix(fromParent) * fromModel[(size_t)b] : fromModel[(size_t)b];
					Matrix4x4 targetParent = pose.GetBoneWorld(parent);
					targetLocal[(size_t)b] = fabsf(Determinant(targetParent)) > 1.0e-12f ? InvertMatrix(targetParent) * pose.GetBoneWorld(b) : pose.GetBoneWorld(b);
				}
				else
				{
					fromLocal[(size_t)b] = fromModel[(size_t)b];
					targetLocal[(size_t)b] = pose.GetBoneWorld(b);
				}
			}

			float rise = 1.0f - w;
			for (int32 b = 0; b < nBones; b++)
			{
				const Matrix4x4& from = fromLocal[(size_t)b];
				const Matrix4x4& target = targetLocal[(size_t)b];
				Quat qFrom = Quat{ Vec3{ 0, 0, 0 }, 1.0f };
				Quat qTo = Quat{ Vec3{ 0, 0, 0 }, 1.0f };
				Matrix4x4::GetRotationQuat(from, qFrom);
				Matrix4x4::GetRotationQuat(target, qTo);
				Quat qBlend = InterpolateRotations(qFrom, qTo, rise);
				Matrix4x4 blended = Matrix4x4::Identity();
				Matrix4x4::FromQuat(qBlend, blended);
				blended.SetPosition(Lerp(from.GetPosition(), target.GetPosition(), rise));
				Matrix4x4 underlying = pose.GetBoneLocal(b);
				if (!(fabsf(Determinant(underlying)) > 1.0e-12f)) continue;
				pose.SetIKCorrection(b, InvertMatrix(underlying) * blended);
			}
		}

		// Enters brief Combat-mode hit ragdoll driven by the swing impulse, dragging the weapon along with the main hand
		void StartHitRagdoll(cr_vec3 impulseDir, float impulseMagnitude, EBodyPart hitPart)
		{
			float duration = Root().hitRagdollDuration;
			isRagdollRising = false;
			ragdollRiseElapsed = 0.0f;
			ragdollGetUp = RagdollGetUpState();
			isRagdollGuardHandoff = false;
			ragdollGuardHandoffFresh = false;
			if (isRagdollWalking)
			{
				if (walker) walker->Stop();
				isRagdollWalking = false;
				ragdollWalkElapsed = 0.0f;
				ragdollWalkDuration = 0.0f;
			}
			isSwinging = false;
			phase = ESwingPhase::None;
			swingSeconds = 0.0f;
			if (isAttacking) CancelAttack();
			// A strafe or evade that was under way when she was hit is given up. Left active, it carried on once her recovery walk
			// had finished and moved placement to where she stood, and the walker, still holding the offset it had walked in the old
			// placement, was applied again in the new one, so she jumped by that offset, often backwards
			if (strafeState.isActive && walker) walker->Stop();
			strafeState = StrafeState();
			isWithdrawing = false;
			if (defence) defence->Cancel();
			isGuardActive = false;
			isGuardTransition = false;
			isParryPoseApplied = false;
			hasParryLine = false;
			isInCounterAttackWindow = false;
			counterAttackWindowRemaining = 0.0f;

			auto* pose = BodyPose();
			if (duration <= 1.0e-4f || !pose || !ragdoll)
			{
				ForceIntoGuard(false);
				return;
			}

			float wholeSpeed = clamp(impulseMagnitude / 55.0f, 0.18f, 1.8f);
			float upperSpeed = clamp(impulseMagnitude / 14.0f, 0.45f, 3.6f);
			float kneeBuckle = 0.35f;
			if (hitPart == EBodyPart::Pelvis)
			{
				wholeSpeed = min(wholeSpeed * 1.25f, 2.0f);
				upperSpeed *= 0.70f;
				kneeBuckle = 0.55f;
			}
			else if (hitPart == EBodyPart::Thigh || hitPart == EBodyPart::Shin)
			{
				upperSpeed *= 0.40f;
				kneeBuckle = clamp(0.65f + wholeSpeed * 0.6f, 0.65f, 1.4f);
			}

			Ragdoll::RagdollStart start;
			start.modelToWorld = posedBodyToWorld;
			start.velocity = impulseDir * wholeSpeed;
			start.upperBodyPush = impulseDir * upperSpeed;
			start.kneeBuckleSpeed = kneeBuckle;

			try
			{
				ragdoll->Start(*pose, start);
			}
			catch (IException&)
			{
				ForceIntoGuard(false);
				return;
			}

			isHitRagdoll = true;
			hitRagdollRemaining = duration;
			hitRagdollElapsed = 0.0f;
			hitRagdollStartPelvis = ragdoll->PelvisInWorld();
			hitRagdollImpulseDir = impulseDir;
			hitRagdollImpulseMag = impulseMagnitude;
			ragdollRecoverWeight = 0.0f;
			ragdollRecoverFrom.clear();

			// Attach the weapon to her main hand so it is dragged along through ragdoll and walking recovery
			hitRagdollMainHand = -1;
			hitRagdollHandBone = -1;
			hitRagdollWeaponLocal = Matrix4x4::Identity();
			if (auto* weapon = HeldWeapon())
			{
				int32 mainHand = (int32)MainHandOf(*weapon);
				if (mainHand >= 0 && mainHand < 2 && handBones[mainHand] >= 0 && handBones[mainHand] < pose->BoneCount())
				{
					hitRagdollMainHand = mainHand;
					hitRagdollHandBone = handBones[mainHand];
					Matrix4x4 handWorld = posedBodyToWorld * pose->GetBoneWorld(hitRagdollHandBone);
					hitRagdollWeaponLocal = InvertMatrix(handWorld) * (placement * weaponFrame);
				}
			}
		}

		// Launches procedural walking recovery along the throw direction instead of snapping back into a guard pose
		bool StartRagdollWalk(Skinning::ISkeletonPose& pose, cr_vec3 startPosFacing, cr_vec3 throwDirWorld, float launchSpeed)
		{
			if (!walker || !rig) return false;

			Matrix4x4 worldToFacing = InvertMatrix(placement);
			Vec3 dirFacing = TransformDirection(worldToFacing, throwDirWorld);
			dirFacing.z = 0.0f;
			dirFacing = NormalizeOr(dirFacing, Vec3{ -1.0f, 0.0f, 0.0f });

			ragdollThrowDirWorld = NormalizeOr(Vec3{ throwDirWorld.x, throwDirWorld.y, 0.0f }, NormalizeOr(TransformDirection(placement, Vec3{ -1, 0, 0 }), Vec3{ -1, 0, 0 }));
			ragdollThrowDirFacing = dirFacing;
			ragdollWalkSpeed = clamp(launchSpeed, 0.75f, 1.40f);
			ragdollWalkDuration = clamp(1.30f + ragdollWalkSpeed * 0.40f, 1.40f, 2.00f);
			ragdollWalkElapsed = 0.0f;

			float heelDeg = WornHeelSlopeRad() * (180.0f / 3.14159265f);
			walker->SetHeelPitch(Degrees{ clamp(heelDeg, 0.0f, 45.0f) });
			walker->SetArmBusy(EWalkSide::Left, false);
			walker->SetArmBusy(EWalkSide::Right, false);

			pose.ResetPose();
			pose.ClearIKCorrections();
			poseLogIKClearCount++;
			Matrix4x4 startModel = Maths::GetHeadingMatrix(config.doll.modelForward, Degrees{ 0.0f }, Vec3{ startPosFacing.x, startPosFacing.y, 0.0f });
			try
			{
				walker->StartMoving(pose, startModel, nullptr, ragdollThrowDirFacing * ragdollWalkSpeed);
			}
			catch (IException&)
			{
				return false;
			}

			isRagdollWalking = true;
			isGuardActive = false;
			isGuardTransition = false;
			return true;
		}

		// Commits the fighter's walked-out world position to placement, resets footwork to that spot, and enters a guard pose
		void FinishRagdollWalk(cr_m4x4 finalBodyToWorld)
		{
			// Keep the pose this recovery ended on, in the body matrix it was drawn with, so the guard can be blended in from it
			auto* finishedPose = BodyPose();
			Matrix4x4 finishedBodyToWorld = posedBodyToWorld;
			bool canBlendToGuard = finishedPose != nullptr;
			if (canBlendToGuard)
			{
				CaptureRagdollPose(*finishedPose, finishedBodyToWorld, RAGDOLL_GUARD_HANDOFF_SECONDS);
			}
			// Keep placement where her recovered body actually stands, so the guard handoff does not teleport her base or weapon
			Vec3 endWorld = finalBodyToWorld.GetPosition();
			endWorld.z = 0.0f;

			// Preserve the fighter's actual recovered world heading rather than snapping to the opponent;
			// any remaining facing error is corrected smoothly via strafing
			Vec3 oldFacing = NormalizeOr(TransformDirection(placement, Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
			Vec3 newFacing = oldFacing;
			if (walker)
			{
				Vec3 walkerFwd = TransformDirection(placement, walker->Report().forward);
				walkerFwd.z = 0.0f;
				if (LengthSq(walkerFwd) > 1.0e-4f) newFacing = Normalize(walkerFwd);
			}
			float yawDeg = atan2f(newFacing.y, newFacing.x) * (180.0f / 3.14159265f);
			placement = Maths::GetHeadingMatrix(Vec3{ 1, 0, 0 }, Degrees{ yawDeg }, endWorld);
			rootTrace.handoff = true;

			if (walker) walker->Stop();
			if (footwork) footwork->Reset(footwork->Footwork());
			ClearFootPoseTraced();
			lastCarry = Vec3{ 0, 0, 0 };

			isRagdollWalking = false;
			ragdollWalkElapsed = 0.0f;
			ragdollWalkDuration = 0.0f;
			hitRagdollHandBone = -1;
			hitRagdollMainHand = -1;
			if (!canBlendToGuard)
			{
				ragdollRecoverFrom.clear();
				ragdollRecoverWeight = 0.0f;
			}
			isRagdollGuardHandoff = canBlendToGuard && !ragdollRecoverFrom.empty();
			ragdollGuardHandoffFresh = isRagdollGuardHandoff;

			// Re-express the carried weapon in the new facing space so ForceIntoGuard raises it smoothly from where the hand left it
			weaponFrame = InvertMatrix(placement) * weaponWorld;
			weaponPose.hold = weaponFrame.GetPosition();
			Matrix4x4::GetRotationQuat(weaponFrame, weaponPose.rotation);
			simulatedFrame = weaponFrame;
			lastIntention = weaponFrame;
			armBody.linearVelocity = Vec3{ 0, 0, 0 };
			armBody.angularVelocity = Vec3{ 0, 0, 0 };
			if (exchange) exchange->Reset();
			ForceIntoGuard(false);
		}

		// Steps one frame of locomotion-driven ragdoll recovery: walks along the throw direction (typically backwards while facing the opponent) for 1.4-2.0 s, then enters guard
		void StepRagdollWalk(float dt)
		{
			auto* pose = BodyPose();
			if (!pose || !rig || !walker)
			{
				isRagdollWalking = false;
				if (pose && rig && !ragdollRecoverFrom.empty())
				{
					// Rise from the captured ragdoll pose into the guard instead of snapping to it
					isRagdollRising = true;
					return;
				}
				ForceIntoGuard(false);
				return;
			}

			ragdollWalkElapsed += max(0.0f, dt);

			// Keep facing the opponent while walking along the direction thrown (so a frontal hit produces backwards steps)
			Matrix4x4 worldToFacing = InvertMatrix(placement);
			Vec3 curWorldPos = TransformPosition(placement, walker->Model().GetPosition());
			Vec3 facingTarget{ 1.0f, 0.0f, 0.0f };
			if (auto* other = OtherFighter())
			{
				Vec3 toOtherWorld = other->BaseInWorld() - curWorldPos;
				toOtherWorld.z = 0.0f;
				if (Length(toOtherWorld) > 0.05f)
				{
					facingTarget = NormalizeOr(TransformDirection(worldToFacing, toOtherWorld), Vec3{ 1.0f, 0.0f, 0.0f });
					facingTarget.z = 0.0f;
					facingTarget = NormalizeOr(facingTarget, Vec3{ 1.0f, 0.0f, 0.0f });
				}
			}

			// Walk along the throw direction for the first ~72% of recovery, then decelerate to 0 so the walker settles both feet
			float halfFloor = max(1.0f, Weapons().arena.floorSize * 0.45f);
			bool atFloorEdge =
				(curWorldPos.x >= halfFloor && ragdollThrowDirWorld.x > 0.0f) ||
				(curWorldPos.x <= -halfFloor && ragdollThrowDirWorld.x < 0.0f) ||
				(curWorldPos.y >= halfFloor && ragdollThrowDirWorld.y > 0.0f) ||
				(curWorldPos.y <= -halfFloor && ragdollThrowDirWorld.y < 0.0f);

			float activePhase = ragdollWalkDuration * 0.72f;
			float desiredSpeed = 0.0f;
			if (!atFloorEdge && ragdollWalkElapsed < activePhase && activePhase > 1.0e-4f)
			{
				float u = clamp(ragdollWalkElapsed / activePhase, 0.0f, 1.0f);
				desiredSpeed = ragdollWalkSpeed * Lerp(1.0f, 0.55f, u);
			}

			IK::WalkIntent intent;
			intent.direction = ragdollThrowDirFacing;
			intent.speed = desiredSpeed;
			intent.facing = facingTarget;
			walker->SetIntent(intent);

			pose->ResetPose();
			pose->ClearIKCorrections();
			poseLogIKClearCount++;
			walker->Advance(dt, *pose, nullptr);
			Matrix4x4 model = walker->Model();
			lastModel = model;
			IK::DollSurroundings surroundings;
			rig->Solve(*pose, model, dt, surroundings);
			poseLogSolveCount++;
			Matrix4x4 bodyToWorld = placement * model;
			BlendRagdollRecovery(*pose, bodyToWorld, dt);

			UpdateDraggedWeapon(*pose, bodyToWorld, dt);

			// A two handed weapon stays in both hands through the recovery walk, held in front of her; a one handed weapon stays in the main hand
			auto* weapon = HeldWeapon();
			if (weapon && hitRagdollMainHand >= 0 && hitRagdollMainHand < 2)
			{
				isOnGrip[0] = (hitRagdollMainHand == 0);
				isOnGrip[1] = (hitRagdollMainHand == 1);
				HoldTwoHandedGripsDuringRecovery(*pose, model, bodyToWorld);
				SolveGrasps(*pose, model, weapon);
			}
			else if (!weapon && IsUnarmed())
			{
				AlignUnarmedWrists(*pose, model);
				SolveUnarmedFists(*pose, model);
				LimitUnarmedFingerBend(*pose);
			}

			KeepArmsOutOfBust(*pose);

			if (eyeAppendage == -1) AimEyes(*pose, model, dt);

			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			if (skeleton) skeleton->MarkPaletteStale();
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body)
			{
				LogPathRootWrite(body->Model().GetPosition(), bodyToWorld, ERootShift::Locomotion, ERootPath::Locomotion);
				body->SetModelMatrix(bodyToWorld);
			}

			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
				if (appendage) appendage->SetModelMatrix(bodyToWorld);
				auto appendageSkeleton = API::ForISkeletonComponent::Get(appendageIds[i]);
				auto* appendagePose = appendageSkeleton ? appendageSkeleton->DollPose() : nullptr;
				if (appendagePose && !appendageMaps[i].empty())
				{
					appendagePose->ClearIKCorrections();
					IK::FollowLeaderPose(*pose, *appendagePose, ArrayInternal<int32>{ appendageMaps[i].data(), appendageMaps[i].size() });
					if (eyeAppendage == i) AimEyes(*appendagePose, model, dt);
					appendageSkeleton->MarkPaletteStale();
				}
			}

			UpdateCapsules(*pose, model);
			if (showVolumes)
			{
				solve = WeaponSolveResult();
				BuildVolumesMesh();
				auto volumesBody = API::ForIBodyComponent::Get(volumesId);
				if (volumesBody) volumesBody->SetModelMatrix(placement);
			}
			dollTarget->Update(*pose, bodyToWorld);
			posedBodyToWorld = bodyToWorld;
			if (headBone >= 0 && headBone < pose->BoneCount())
			{
				headWorldPosition = (bodyToWorld * pose->GetBoneWorld(headBone)).GetPosition();
				hasHeadWorldPosition = true;
			}

			if (ragdollWalkElapsed >= ragdollWalkDuration)
			{
				FinishRagdollWalk(bodyToWorld);
			}
		}

		// The cooldown set when a taunt ends or is aborted, seconds at random between armedMin and armedMax. Unarmed fighters wait UnarmedTauntCooldownMin to UnarmedTauntCooldownMax instead
		float TauntCooldownAfter(float armedMin, float armedMax)
		{
			if (!IsUnarmed()) return Random::NextFloat(attackRng, armedMin, armedMax);
			float lo = max(0.0f, Weapons().fighter.unarmedTauntCooldownMin);
			float hi = max(lo, Weapons().fighter.unarmedTauntCooldownMax);
			return Random::NextFloat(attackRng, lo, hi);
		}

		// Starts a range taunt or deliberately unguarded look using the seeded attack RNG
		void TryStartRangeTaunt()
		{
			auto* weapon = HeldWeapon();
			ETauntType pool[6];
			int32 count = 0;
			if (!weapon)
			{
				pool[count++] = ETauntType::Beckon;
				pool[count++] = ETauntType::OpenChest;
				pool[count++] = ETauntType::Point;
				pool[count++] = ETauntType::ShoulderRoll;
				pool[count++] = ETauntType::GloveTap;
				pool[count++] = ETauntType::BoxingBeckon;
			}
			else if (weapon->gripCount <= 1)
			{
				pool[count++] = ETauntType::Flourish;
				pool[count++] = ETauntType::Point;
				pool[count++] = ETauntType::Beckon;
				pool[count++] = ETauntType::OpenChest;
				pool[count++] = ETauntType::LowTip;
				pool[count++] = ETauntType::ShoulderRoll;
			}
			else
			{
				pool[count++] = ETauntType::Flourish;
				pool[count++] = ETauntType::Point;
				pool[count++] = ETauntType::OpenChest;
				pool[count++] = ETauntType::LowTip;
				pool[count++] = ETauntType::ShoulderRoll;
			}
			int32 pick = clamp((int32)(Random::NextFloat(attackRng, 0.0f, 1.0f) * (float)count), 0, count - 1);
			if (count > 1 && pool[pick] == lastTauntType)
			{
				// Never the same taunt twice in a row: step on to another of the pool
				int32 step = 1 + clamp((int32)(Random::NextFloat(attackRng, 0.0f, 1.0f) * (float)(count - 1)), 0, count - 2);
				pick = (pick + step) % count;
			}
			lastTauntType = pool[pick];
			timeSinceTaunt = 0.0f;
			tauntState.isActive = true;
			tauntState.isAborting = false;
			tauntState.type = pool[pick];
			tauntState.elapsed = 0.0f;
			tauntState.duration = Random::NextFloat(attackRng, 1.25f, 2.05f);
			tauntState.weight = 0.0f;
		}

		// Applies kinematic spine, head and shoulder rotation deltas for the active taunt (model-agnostic)
		void ApplyTauntBodyLayer(Skinning::ISkeletonPose& pose) const
		{
			if (!tauntState.isActive || tauntState.weight <= 1.0e-4f) return;
			float w = clamp(tauntState.weight, 0.0f, 1.0f);
			int32 nBones = pose.BoneCount();

			auto rotateBoneLocal = [&](int32 bone, cr_vec3 axis, float rad)
			{
				if (bone < 0 || bone >= nBones || fabsf(rad) < 1.0e-5f) return;
				Quat cur = DisplayedLocalRotation(pose, bone);
				Matrix4x4 curM = Matrix4x4::Identity();
				Matrix4x4::FromQuat(cur, curM);
				Matrix4x4 deltaM = PoseRotationAboutAxis(axis, Radians{ rad });
				Quat turned;
				Matrix4x4::GetRotationQuat(curM * deltaM, turned);
				SetDisplayedLocalRotation(pose, bone, turned);
			};

			float spinePitch = 0.0f;
			float spineYaw = 0.0f;
			float headPitch = 0.0f;
			float headRoll = 0.0f;
			float shoulderRoll = 0.0f;

			switch (tauntState.type)
			{
			case ETauntType::OpenChest:
				spinePitch = -0.14f * w;
				headPitch = -0.10f * w;
				shoulderRoll = -0.16f * w;
				break;
			case ETauntType::ShoulderRoll:
				shoulderRoll = 0.18f * sinf(tauntState.elapsed * 5.2f) * w;
				headRoll = 0.16f * sinf(tauntState.elapsed * 3.1f) * w;
				break;
			case ETauntType::Flourish:
			case ETauntType::Point:
				spineYaw = 0.12f * w;
				headRoll = 0.09f * w;
				break;
			case ETauntType::Beckon:
				headPitch = -0.07f * w;
				headRoll = -0.10f * w;
				break;
			case ETauntType::LowTip:
				spinePitch = 0.07f * w;
				headRoll = 0.11f * w;
				break;
			case ETauntType::GloveTap:
				headPitch = 0.06f * w;
				break;
			case ETauntType::BoxingBeckon:
			{
				// A small chin-up nod with each curl
				constexpr float CURL_SECONDS = 0.25f;
				constexpr float CURL_START = 0.30f;
				float curl = 0.0f;
				float curlTime = tauntState.elapsed - CURL_START;
				if (curlTime > 0.0f && curlTime < 2.0f * CURL_SECONDS)
				{
					curl = 0.5f - 0.5f * cosf(curlTime * (2.0f * 3.14159265f / CURL_SECONDS));
				}
				headPitch = -(0.05f + 0.05f * curl) * w;
				break;
			}
			default:
				return;
			}

			if (!getUpSpineBones.empty())
			{
				float share = 1.0f / (float)getUpSpineBones.size();
				for (int32 b : getUpSpineBones)
				{
					rotateBoneLocal(b, Vec3{ 0, 1, 0 }, spinePitch * share);
					rotateBoneLocal(b, Vec3{ 0, 0, 1 }, spineYaw * share);
				}
			}
			rotateBoneLocal(headBone, Vec3{ 0, 1, 0 }, headPitch);
			rotateBoneLocal(headBone, Vec3{ 1, 0, 0 }, headRoll);
			if (fabsf(shoulderRoll) > 1.0e-4f)
			{
				rotateBoneLocal(shoulderBones[0], Vec3{ 1, 0, 0 }, shoulderRoll);
				rotateBoneLocal(shoulderBones[1], Vec3{ 1, 0, 0 }, -shoulderRoll);
			}
		}

		// Starts walker-driven strafing (or quick evade step) in placement space; facing turns smoothly toward opponent during strafing
		// The combat floor is flat, at z 0 of the placement. The walker is told so when a strafe starts: with no floor it takes each foot's floor from the ankle as animated,
		// and a strafe that starts while a kick holds a foot in the air, as the sportsmanship walk back after a knockdown does, took the raised foot for the floor and walked her off above the other fighter
		struct FlatCombatFloor : IK::IDollFloorQuery
		{
			[[nodiscard]] bool TryGetFloor(cr_vec3 footWorldPos, Metres searchUp, Metres searchDown, OUT IK::FloorHit& outHit) const override
			{
				UNUSED(footWorldPos);
				UNUSED(searchUp);
				UNUSED(searchDown);
				outHit.height = 0.0f;
				outHit.normal = Vec3{ 0.0f, 0.0f, 1.0f };
				return true;
			}
		};

		bool BeginStrafe(int32 dirSign, float duration, float speed, bool isEvade, bool isEvadeBack, bool isFacingCorrection)
		{
			auto* pose = BodyPose();
			if (!pose || !rig || !walker) return false;

			// She starts from where her body is drawn, not from her footwork's base: at the end of a lunge her body is still well ahead of the base,
			// and starting from the base would drag her back to it within the handoff blend
			float travel = footwork && IsAIOn() ? footwork->Travel() : 0.0f;
			Vec3 startPosFacing{ travel, 0.0f, 0.0f };
			if (isSnapped)
			{
				constexpr float MAX_BODY_OFFSET = 1.5f; // Metres from the base, beyond any lunge: further is a body that is not posed in this placement
				Vec3 drawn = TransformPosition(InvertMatrix(placement), posedBodyToWorld.GetPosition());
				drawn.z = 0.0f;
				if (Length(drawn - startPosFacing) <= MAX_BODY_OFFSET) startPosFacing = drawn;
			}
			Matrix4x4 startModel = Maths::GetHeadingMatrix(config.doll.modelForward, 0.0_degrees, startPosFacing);

			Vec3 curFacingWorld = NormalizeOr(TransformDirection(placement, Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
			curFacingWorld.z = 0.0f;
			curFacingWorld = NormalizeOr(curFacingWorld, Vec3{ 1, 0, 0 });

			Vec3 moveDirFacing{ 0.0f, (float)(dirSign >= 0 ? 1 : -1), 0.0f };
			if (isEvade && isEvadeBack)
			{
				moveDirFacing = Vec3{ -1.0f, 0.0f, 0.0f };
			}
			Vec3 moveDirWorld = NormalizeOr(TransformDirection(placement, moveDirFacing), curFacingWorld * -1.0f);
			moveDirWorld.z = 0.0f;
			moveDirWorld = NormalizeOr(moveDirWorld, Vec3{ -1, 0, 0 });

			strafeState.isFirstStep = true;
			strafeState.isWeaponTakeover = false;
			strafeState.isActive = true;
			restoringGuardSpacing = false;
			strafeState.isEvade = isEvade;
			strafeState.isEvadeBack = isEvadeBack;
			strafeState.isFacingCorrection = isFacingCorrection;
			strafeState.isSportBack = false;
			strafeState.dirSign = dirSign >= 0 ? 1 : -1;
			strafeState.elapsed = 0.0f;
			strafeState.duration = max(0.25f, duration);
			strafeState.speed = max(0.5f, speed);
			strafeState.facingWorld = curFacingWorld;
			strafeState.evadeDirWorld = moveDirWorld;

			auto* weapon = HeldWeapon();
			walker->SetArmBusy(EWalkSide::Left, weapon != nullptr || ShouldShowShield());
			walker->SetArmBusy(EWalkSide::Right, weapon != nullptr);
			try
			{
				FlatCombatFloor flatFloor;
				walker->StartMoving(*pose, startModel, &flatFloor, moveDirFacing * (speed * 0.75f));
			}
			catch (IException&)
			{
				strafeState.isActive = false;
				strafeState.isWeaponTakeover = false;
				return false;
			}
			return true;
		}

		// The seconds to blend from the pose last drawn into the strafe's walk. Short from a stance, and longer the wider her feet are apart, as after a lunge,
		// so that the feet are gathered at a speed legs can manage
		float StrafeHandoffSeconds(const Skinning::ISkeletonPose& pose) const
		{
			constexpr float SHORTEST_SECONDS = 0.14f;
			constexpr float LONGEST_SECONDS = 0.40f;
			constexpr float STANCE_REACH = 0.35f;            // Metres from her base to an ankle, along the floor, that the shortest blend is for
			constexpr float GATHER_METRES_PER_SECOND = 2.0f;

			Vec3 base = posedBodyToWorld.GetPosition();
			float reach = 0.0f;
			for (int32 foot : footBones)
			{
				if (foot < 0 || foot >= pose.BoneCount()) continue;
				Vec3 toAnkle = (posedBodyToWorld * pose.GetBoneWorld(foot)).GetPosition() - base;
				toAnkle.z = 0.0f;
				reach = max(reach, Length(toAnkle));
			}
			return clamp(SHORTEST_SECONDS + max(0.0f, reach - STANCE_REACH) / GATHER_METRES_PER_SECOND, SHORTEST_SECONDS, LONGEST_SECONDS);
		}

		bool BeginEvade(EReactiveDefenceOption opt, int32 sideDir)
		{
			if (opt == EReactiveDefenceOption::EvadeBack)
			{
				return BeginStrafe(1, 0.42f, EVADE_BACK_SPEED, true, true, false);
			}
			if (opt == EReactiveDefenceOption::EvadeSide)
			{
				return BeginStrafe(sideDir >= 0 ? 1 : -1, 0.46f, EVADE_SIDE_SPEED, true, false, false);
			}
			return false;
		}

		void FinishStrafe(cr_m4x4 finalBodyToWorld, bool abortedForAttack)
		{
			auto* finishedPose = BodyPose();
			bool canBlend = finishedPose != nullptr;
			if (canBlend)
			{
				CaptureRagdollPose(*finishedPose, posedBodyToWorld, 0.20f);
			}

			// Keep placement where her body actually stands at the end of the strafe, so the guard pose and weapon do not teleport
			Vec3 endWorld = finalBodyToWorld.GetPosition();
			endWorld.z = 0.0f;

			Vec3 oldFacing = NormalizeOr(TransformDirection(placement, Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
			Vec3 newFacing = oldFacing;
			if (walker)
			{
				Vec3 wf = TransformDirection(placement, walker->Report().forward);
				wf.z = 0.0f;
				if (LengthSq(wf) > 1.0e-4f) newFacing = Normalize(wf);
			}
			float yawDeg = atan2f(newFacing.y, newFacing.x) * (180.0f / 3.14159265f);
			placement = Maths::GetHeadingMatrix(Vec3{ 1, 0, 0 }, Degrees{ yawDeg }, endWorld);
			rootTrace.handoff = true;

			if (walker) walker->Stop();
			if (footwork) footwork->Reset(footwork->Footwork());
			ClearFootPoseTraced();
			lastCarry = Vec3{ 0, 0, 0 };

			strafeState.isActive = false;
			strafeState.isWeaponTakeover = false;
			strafeState.isEvade = false;
			strafeState.isEvadeBack = false;
			strafeState.isFacingCorrection = false;
			strafeState.elapsed = 0.0f;
			strafeState.cooldown = abortedForAttack ? 0.35f : Random::NextFloat(attackRng, 2.2f, 4.4f);

			if (!canBlend)
			{
				ragdollRecoverFrom.clear();
				ragdollRecoverWeight = 0.0f;
			}
			isRagdollGuardHandoff = canBlend && !ragdollRecoverFrom.empty();
			ragdollGuardHandoffFresh = isRagdollGuardHandoff;

			weaponFrame = InvertMatrix(placement) * weaponWorld;
			weaponPose.hold = weaponFrame.GetPosition();
			Matrix4x4::GetRotationQuat(weaponFrame, weaponPose.rotation);
			simulatedFrame = weaponFrame;
			lastIntention = weaponFrame;
		}

		// Steps one frame of circling strafe or quick evade using IDollWalker while rotating body/pelvis yaw smoothly toward the opponent
		void StepStrafe(float dt)
		{
			auto* pose = BodyPose();
			if (!pose || !rig || !walker)
			{
				strafeState.isActive = false;
				strafeState.isWeaponTakeover = false;
				return;
			}

			strafeState.elapsed += max(0.0f, dt);
			Matrix4x4 worldToFacing = InvertMatrix(placement);
			bool tookOverWeapon = false;
			if (strafeState.isFirstStep)
			{
				strafeState.isFirstStep = false;
				CaptureRagdollPose(*pose, posedBodyToWorld, StrafeHandoffSeconds(*pose));
				if (HeldWeapon() && hasWeaponWorld)
				{
					// The strafe holds the weapon relative to the walker, so it is taken over from where it is drawn and eases into the guard from there
					Vec3 walkerPos = walker->Model().GetPosition();
					Matrix4x4 headingToPlacement = Maths::GetHeadingMatrix(Vec3{ 1, 0, 0 }, walker->Report().heading, Vec3{ walkerPos.x, walkerPos.y, 0.0f });
					Matrix4x4 heldFrame = InvertMatrix(placement * headingToPlacement) * weaponWorld;
					weaponPose.hold = heldFrame.GetPosition();
					Matrix4x4::GetRotationQuat(heldFrame, weaponPose.rotation);
					// The guard draws the weapon offset by its carry, which the strafe path does not add, so ease from the weapon as drawn
					strafeState.weaponDrawn = InvertMatrix(placement) * weaponWorld;
					strafeState.isWeaponTakeover = true;
					tookOverWeapon = true;
					strafeState.weaponTakeoverStart = strafeState.elapsed;
					strafeState.weaponTakeoverSeconds = max(0.05f, StrafeHandoffSeconds(*pose));
				}
			}
			Vec3 curWorldPos = TransformPosition(placement, walker->Model().GetPosition());
			curWorldPos.z = 0.0f;

			Vec3 toOtherDirWorld = strafeState.facingWorld;
			float distToOther = PairGuardStandOffDistance();
			auto* other = OtherFighter();
			if (other && other->hasDoll && !other->isDead)
			{
				Vec3 toOther = other->BaseInWorld() - curWorldPos;
				toOther.z = 0.0f;
				float len = Length(toOther);
				if (len > 0.05f)
				{
					toOtherDirWorld = toOther * (1.0f / len);
					distToOther = len;
				}
			}

			// Rotate strafeState.facingWorld toward opponent at bounded angular speed (no snapping)
			Vec3 curFwd = NormalizeOr(strafeState.facingWorld, Vec3{ 1, 0, 0 });
			Vec3 curLeft{ -curFwd.y, curFwd.x, 0.0f };
			float yawErr = atan2f(Dot(toOtherDirWorld, curLeft), Dot(toOtherDirWorld, curFwd));
			float maxTurn = STRAFE_MAX_TURN_RATE_RAD * max(0.0f, dt);
			float stepYaw = clamp(yawErr, -maxTurn, maxTurn);
			float cs = cosf(stepYaw);
			float sn = sinf(stepYaw);
			strafeState.facingWorld = NormalizeOr(curFwd * cs + curLeft * sn, toOtherDirWorld);

			Vec3 travelWorld = strafeState.evadeDirWorld;
			if (!strafeState.isEvade)
			{
				// Circle around opponent left (+1) or right (-1), with gentle radial pull toward guard stand-off
				Vec3 tangent{ -toOtherDirWorld.y * (float)strafeState.dirSign, toOtherDirWorld.x * (float)strafeState.dirSign, 0.0f };
				float radialErr = clamp(distToOther - PairGuardStandOffDistance(), -0.6f, 0.6f);
				travelWorld = NormalizeOr(tangent + toOtherDirWorld * (radialErr * 0.45f), tangent);
			}

			// Ease down as she approaches the arena edge, and if already outside (e.g. knock-back), steer inward so she walks back onto the floor
			constexpr float EDGE_EASE_METRES = 0.60f;      // Distance from the arena edge over which strafe speed eases to zero
			constexpr float INWARD_TARGET_MARGIN = 0.25f;  // Metres inside the edge that an outside fighter steers toward
			constexpr float INWARD_PULL_WEIGHT = 1.25f;    // Inward bias added to travelWorld when outside the arena
			float halfFloor = ArenaHalfFloor();
			float edgeScale = 1.0f;
			if (IsOutsideArena(curWorldPos))
			{
				if (curWorldPos.x > halfFloor && travelWorld.x > 0.0f) travelWorld.x = 0.0f;
				if (curWorldPos.x < -halfFloor && travelWorld.x < 0.0f) travelWorld.x = 0.0f;
				if (curWorldPos.y > halfFloor && travelWorld.y > 0.0f) travelWorld.y = 0.0f;
				if (curWorldPos.y < -halfFloor && travelWorld.y < 0.0f) travelWorld.y = 0.0f;
				float inner = max(0.5f, halfFloor - INWARD_TARGET_MARGIN);
				Vec3 targetIn{ clamp(curWorldPos.x, -inner, inner), clamp(curWorldPos.y, -inner, inner), 0.0f };
				Vec3 inward = NormalizeOr(targetIn - curWorldPos, Vec3{ 0, 0, 0 });
				travelWorld = NormalizeOr(travelWorld + inward * INWARD_PULL_WEIGHT, inward);
			}
			else
			{
				float room = ArenaRoomAlong(curWorldPos, travelWorld, EDGE_EASE_METRES);
				edgeScale = Maths::SmoothStep01(room / EDGE_EASE_METRES);
			}

			// She strafes until activeEnd, easing from her speed to STRAFE_END_SPEED_FRACTION of it, then slows to a stop by the end of the strafe.
			// Dropping the speed to 0 at activeEnd moved the swinging foot's landing back in one frame, and the foot flicked backwards
			constexpr float STRAFE_ACTIVE_FRACTION = 0.78f;      // Share of the strafe spent moving, the rest slowing to a stop
			constexpr float STRAFE_END_SPEED_FRACTION = 0.72f;   // Share of the strafe speed still asked for at activeEnd
			float activeEnd = strafeState.duration * STRAFE_ACTIVE_FRACTION;
			float desiredSpeed = 0.0f;
			if (activeEnd > 1.0e-4f)
			{
				if (strafeState.elapsed < activeEnd)
				{
					float u = clamp(strafeState.elapsed / activeEnd, 0.0f, 1.0f);
					desiredSpeed = strafeState.speed * Lerp(1.0f, STRAFE_END_SPEED_FRACTION, u);
				}
				else if (strafeState.elapsed < strafeState.duration && strafeState.duration > activeEnd)
				{
					float u = clamp((strafeState.elapsed - activeEnd) / (strafeState.duration - activeEnd), 0.0f, 1.0f);
					desiredSpeed = strafeState.speed * STRAFE_END_SPEED_FRACTION * (1.0f - u);
				}
				desiredSpeed *= edgeScale;
			}

			Vec3 dirFacing = NormalizeOr(TransformDirection(worldToFacing, travelWorld), Vec3{ 0, 1, 0 });
			dirFacing.z = 0.0f;
			dirFacing = NormalizeOr(dirFacing, Vec3{ 0, 1, 0 });

			Vec3 faceTarget = NormalizeOr(TransformDirection(worldToFacing, strafeState.facingWorld), Vec3{ 1, 0, 0 });
			faceTarget.z = 0.0f;
			faceTarget = NormalizeOr(faceTarget, Vec3{ 1, 0, 0 });

			IK::WalkIntent intent;
			intent.direction = dirFacing;
			intent.speed = desiredSpeed;
			intent.facing = faceTarget;
			walker->SetIntent(intent);

			// Advance guard weapon pose in local heading space so weapon stays ready while strafing
			AdvanceWeaponPose(dt);
			pose->ResetPose();
			pose->ClearIKCorrections();
			poseLogIKClearCount++;
			walker->Advance(dt, *pose, nullptr);
			Matrix4x4 model = walker->Model();
			lastModel = model;

			Vec3 modelPos = model.GetPosition();
			Matrix4x4 localHeadingToPlacement = Maths::GetHeadingMatrix(Vec3{ 1, 0, 0 }, walker->Report().heading, Vec3{ modelPos.x, modelPos.y, 0.0f });
			Matrix4x4 localWeaponFrame = WeaponPoseMatrix(weaponPose);
			Matrix4x4 placementWeaponFrame = localHeadingToPlacement * localWeaponFrame;
			if (strafeState.isWeaponTakeover)
			{
				// Carry the drawn weapon with the body, as BlendRagdollRecovery carries the captured pose, and ease it into the strafe path
				float u = clamp((strafeState.elapsed - strafeState.weaponTakeoverStart) / max(0.05f, strafeState.weaponTakeoverSeconds), 0.0f, 1.0f);
				u = Maths::SmoothStep01(u);
				if (u >= 1.0f - 1.0e-4f)
				{
					strafeState.isWeaponTakeover = false;
				}
				else if (tookOverWeapon)
				{
					strafeState.weaponStartModel = model;
					placementWeaponFrame = strafeState.weaponDrawn;
				}
				else
				{
					Matrix4x4 drawnNow = model * InvertMatrix(strafeState.weaponStartModel) * strafeState.weaponDrawn;
					placementWeaponFrame = BlendRigid(drawnNow, placementWeaponFrame, u);
				}
			}

			auto* weapon = HeldWeapon();
			if (weapon)
			{
				Vec3 headingFwd = NormalizeOr(walker->Report().forward, Vec3{ 1, 0, 0 });
				Vec3 headingLeft{ -headingFwd.y, headingFwd.x, 0.0f };
				for (int32 i = 0; i < 2; i++)
				{
					const WeaponGrip* grip = nullptr;
					for (int32 j = 0; j < weapon->gripCount; j++)
					{
						if (weapon->grips[j].hand == (EWeaponHand)i) grip = &weapon->grips[j];
					}
					auto arm = ArmOf((EWeaponHand)i);
					Vec3 shoulder = (model * pose->GetBoneWorld(shoulderBones[i])).GetPosition();
					Vec3 sideAxis = i == 0 ? headingLeft : (headingLeft * -1.0f);
					if (grip)
					{
						Vec3 gripPt = WeaponPointAt(*weapon, placementWeaponFrame, grip->along);
						Vec3 shaftDir{ 0, 0, 1 };
						Vec3 edgeDir{ 1, 0, 0 };
						TransformDirection(placementWeaponFrame, Vec3{ 0, 0, 1 }, shaftDir);
						TransformDirection(placementWeaponFrame, Vec3{ 1, 0, 0 }, edgeDir);
						Vec3 palm = NormalizeOr(Cross(shaftDir, edgeDir) * (i == 0 ? -1.0f : 1.0f), sideAxis * -1.0f);
						Vec3 fingers = NormalizeOr(edgeDir, headingFwd);
						Vec3 elbowPole = GripElbowPole(shoulder, gripPt, headingFwd, sideAxis, 0.0f);
						rig->Limbs().SetLimbTarget(arm, gripPt, elbowPole, 1.0f);
						LogArmIK(i, shoulder, gripPt, elbowPole);
						rig->Limbs().SetLimbEndOrientation(arm, fingers, palm, 1.0f);
						isOnGrip[i] = true;
					}
					else
					{
						isOnGrip[i] = false;
						Vec3 freeRest = shoulder + headingFwd * 0.22f + sideAxis * 0.14f + Vec3{ 0, 0, -0.22f };
						Vec3 elbowPole = (shoulder + freeRest) * 0.5f + sideAxis * 0.25f - headingFwd * 0.15f;
						rig->Limbs().SetLimbTarget(arm, freeRest, elbowPole, 0.65f);
						LogArmIK(i, shoulder, freeRest, elbowPole);
					}
				}
			}

			// Unarmed, the strafe's walk swings her arms down by her sides, which left her in an A pose inside strike range.
			// Hold her guard hands where the guard motion has them, as the guard pose does, so the strafe keeps her guard.
			// Out of range the guard motion holds the relaxed arms, so she still walks with her arms down there
			if (!weapon && IsUnarmed() && unarmedMotion.isStarted)
			{
				for (int32 i = 0; i < 2; i++)
				{
					if (shoulderBones[i] < 0 || shoulderBones[i] >= pose->BoneCount()) continue;
					Vec3 shoulder = (model * pose->GetBoneWorld(shoulderBones[i])).GetPosition();
					Vec3 sideAxis{ 0.0f, i == 0 ? 1.0f : -1.0f, 0.0f };
					Vec3 handTarget = shoulder + unarmedMotion.posedDesired[i];
					Vec3 elbowPole = (shoulder + handTarget) * 0.5f + sideAxis * 0.16f + Vec3{ 0.0f, 0.0f, -0.28f };
					elbowPole = BlendUnarmedPole(i, dt, false, 0, shoulder, handTarget, elbowPole);
					rig->Limbs().SetLimbTarget(ArmOf((EWeaponHand)i), handTarget, elbowPole, 1.0f);
					LogArmIK(i, shoulder, handTarget, elbowPole);
				}
			}

			AimHead(*pose, model, 1.0f);
			IK::DollSurroundings surroundings;
			rig->Solve(*pose, model, dt, surroundings);
			poseLogSolveCount++;
			Matrix4x4 bodyToWorld = placement * model;
			std::vector<Matrix4x4> solvedWorld;
			if (weapon && ragdollRecoverWeight > 1.0e-4f && !ragdollRecoverFrom.empty())
			{
				solvedWorld.resize((size_t)pose->BoneCount(), Matrix4x4::Identity());
				for (int32 b = 0; b < pose->BoneCount(); b++) solvedWorld[(size_t)b] = pose->GetBoneWorld(b);
			}
			BlendRagdollRecovery(*pose, bodyToWorld, dt);

			if (weapon)
			{
				weaponFrame = placementWeaponFrame;
				HoldGripsThroughBlend(*pose, model, solvedWorld);
				EnforceWeaponGrips(*pose, model);
				KeepGrippingArmsOutOfTorso(*pose);
				SolveGrasps(*pose, model, weapon);
			}
			else if (IsUnarmed())
			{
				AlignUnarmedWrists(*pose, model);
				SolveUnarmedFists(*pose, model);
				LimitUnarmedFingerBend(*pose);
			}

			KeepArmsOutOfBust(*pose);

			if (eyeAppendage == -1) AimEyes(*pose, model, dt);

			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			if (skeleton) skeleton->MarkPaletteStale();
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body)
			{
				LogPathRootWrite(body->Model().GetPosition(), bodyToWorld, ERootShift::Strafe, ERootPath::Strafe);
				body->SetModelMatrix(bodyToWorld);
			}

			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
				if (appendage) appendage->SetModelMatrix(bodyToWorld);
				auto appendageSkeleton = API::ForISkeletonComponent::Get(appendageIds[i]);
				auto* appendagePose = appendageSkeleton ? appendageSkeleton->DollPose() : nullptr;
				if (appendagePose && !appendageMaps[i].empty())
				{
					appendagePose->ClearIKCorrections();
					IK::FollowLeaderPose(*pose, *appendagePose, ArrayInternal<int32>{ appendageMaps[i].data(), appendageMaps[i].size() });
					if (eyeAppendage == i) AimEyes(*appendagePose, model, dt);
					appendageSkeleton->MarkPaletteStale();
				}
			}

			Matrix4x4 newWeaponWorld = placement * weaponFrame;
			if (auto weaponBody = API::ForIBodyComponent::Get(weaponId))
			{
				weaponBody->SetModelMatrix(newWeaponWorld);
			}
			lastWeaponWorld = hasWeaponWorld ? weaponWorld : newWeaponWorld;
			weaponWorld = newWeaponWorld;
			weaponWorldDt = dt;
			hasWeaponWorld = true;

			UpdateCapsules(*pose, model);
			if (showVolumes)
			{
				solve = WeaponSolveResult();
				BuildVolumesMesh();
				auto volumesBody = API::ForIBodyComponent::Get(volumesId);
				if (volumesBody) volumesBody->SetModelMatrix(placement);
			}
			dollTarget->Update(*pose, bodyToWorld);
			posedBodyToWorld = bodyToWorld;
			if (headBone >= 0 && headBone < pose->BoneCount())
			{
				headWorldPosition = (bodyToWorld * pose->GetBoneWorld(headBone)).GetPosition();
				hasHeadWorldPosition = true;
			}

			float liveFacingErr = fabsf(FacingErrorToOpponentRadians());
			// A facing correction gives way to the other fighter's strike, so that her defence, which runs while she is not strafing, can parry or evade it
			bool abortForIncoming = !strafeState.isEvade && other && other->IsStrikeComing() && (strafeState.isFacingCorrection || liveFacingErr < 1.15f);
			bool facingDone = strafeState.isFacingCorrection && !strafeState.isEvade && strafeState.elapsed >= 0.45f && liveFacingErr < 0.14f;
			// A step back out of a strike stops at the further edge of the guard band, rather than carrying her well out of reach
			bool evadeBackAtBand = strafeState.isEvade && strafeState.isEvadeBack && !strafeState.isSportBack && IsBeyondGuardBand();
			// The victor's walk back ends at the safe distance, or when the sportsmanship is over
			bool sportBackDone = strafeState.isSportBack && (sportState.phase != ESportPhase::BackingOff || FloorDistanceToOther() >= SportSafeDistance());
			if (abortForIncoming || facingDone || evadeBackAtBand || sportBackDone || strafeState.elapsed >= strafeState.duration)
			{
				FinishStrafe(bodyToWorld, abortForIncoming);
			}
		}

		static bool IsBoneDescendantOf(const Skinning::ISkeletonPose& pose, int32 bone, int32 ancestor)
		{
			for (int32 p = pose.Parent(bone); p >= 0; p = pose.Parent(p))
			{
				if (p == ancestor) return true;
			}
			return false;
		}

		static void SetBoneWorldWithDescendants(const Skinning::ISkeletonPose& pose, std::vector<Matrix4x4>& world, int32 bone, cr_m4x4 newWorld)
		{
			int32 nBones = (int32)world.size();
			if (bone < 0 || bone >= nBones) return;
			const Matrix4x4 oldWorld = world[(size_t)bone];
			if (!(fabsf(Determinant(oldWorld)) > 1.0e-12f)) return;
			Matrix4x4 delta = newWorld * InvertMatrix(oldWorld);
			world[(size_t)bone] = newWorld;
			for (int32 b = 0; b < nBones; b++)
			{
				if (b != bone && IsBoneDescendantOf(pose, b, bone))
				{
					world[(size_t)b] = delta * world[(size_t)b];
				}
			}
		}

		static void RotateBoneWorldWithDescendants(const Skinning::ISkeletonPose& pose, std::vector<Matrix4x4>& world, int32 bone, cr_m4x4 rotation)
		{
			int32 nBones = (int32)world.size();
			if (bone < 0 || bone >= nBones) return;
			const Matrix4x4 current = world[(size_t)bone];
			Matrix4x4 rotated = rotation * current;
			rotated.SetPosition(current.GetPosition());
			SetBoneWorldWithDescendants(pose, world, bone, rotated);
		}

		static void SolveTwoBoneInWorld(const Skinning::ISkeletonPose& pose, std::vector<Matrix4x4>& world, int32 rootBone, int32 midBone, int32 endBone, cr_vec3 targetWorld, cr_vec3 poleWorld, float weight)
		{
			int32 nBones = (int32)world.size();
			if (weight <= 1.0e-4f || rootBone < 0 || midBone < 0 || endBone < 0 || rootBone >= nBones || midBone >= nBones || endBone >= nBones) return;
			Vec3 a = world[(size_t)rootBone].GetPosition();
			Vec3 b = world[(size_t)midBone].GetPosition();
			Vec3 c = world[(size_t)endBone].GetPosition();
			Vec3 effectiveTarget = Lerp(c, targetWorld, clamp(weight, 0.0f, 1.0f));
			IK::TwoBoneSolution sol = IK::SolveTwoBone(a, b, c, effectiveTarget, poleWorld);
			RotateBoneWorldWithDescendants(pose, world, rootBone, IK::RotationBetween(b - a, sol.mid - a));
			Vec3 midNow = world[(size_t)midBone].GetPosition();
			Vec3 endNow = world[(size_t)endBone].GetPosition();
			RotateBoneWorldWithDescendants(pose, world, midBone, IK::RotationBetween(endNow - midNow, sol.end - midNow));
		}

		bool HasAllGetUpBones(int32 nBones) const
		{
			if (pelvisBone < 0 || pelvisBone >= nBones) return false;
			for (int32 i = 0; i < 2; i++)
			{
				if (hipBones[i] < 0 || hipBones[i] >= nBones) return false;
				if (kneeBones[i] < 0 || kneeBones[i] >= nBones) return false;
				if (footBones[i] < 0 || footBones[i] >= nBones) return false;
				if (shoulderBones[i] < 0 || shoulderBones[i] >= nBones) return false;
				if (elbowBones[i] < 0 || elbowBones[i] >= nBones) return false;
				if (handBones[i] < 0 || handBones[i] >= nBones) return false;
			}
			return true;
		}

		// Returns true when the ragdoll dropped or tilted the fighter enough to need the 3-stage floor get-up
		bool ShouldUseStagedGetUp(const Skinning::ISkeletonPose& pose) const
		{
			int32 nBones = pose.BoneCount();
			if (!HasAllGetUpBones(nBones)) return false;

			Vec3 pelvisPos = (posedBodyToWorld * pose.GetBoneWorld(pelvisBone)).GetPosition();
			float standPelvisZ = max(0.35f, pose.BindOrigin(pelvisBone).z);
			Vec3 sh0 = (posedBodyToWorld * pose.GetBoneWorld(shoulderBones[0])).GetPosition();
			Vec3 sh1 = (posedBodyToWorld * pose.GetBoneWorld(shoulderBones[1])).GetPosition();
			Vec3 torsoUp = NormalizeOr((sh0 + sh1) * 0.5f - pelvisPos, Vec3{ 0, 0, 1 });
			return pelvisPos.z < standPelvisZ * 0.88f || torsoUp.z < 0.85f;
		}

		// Captures the ragdoll pose and plans the 3-stage IK get-up (gather legs -> planted-hand arm lift -> extend legs to stand)
		bool BeginStagedRagdollGetUp(const Skinning::ISkeletonPose& pose, cr_vec3 throwDirWorld, float launchSpeed)
		{
			int32 nBones = pose.BoneCount();
			if (!HasAllGetUpBones(nBones)) return false;

			RagdollGetUpState s;
			s.isActive = true;
			s.elapsed = 0.0f;
			s.bodyToWorld = posedBodyToWorld;
			s.throwDirWorld = throwDirWorld;
			s.launchSpeed = launchSpeed;

			Matrix4x4 pelvisStartMat = s.bodyToWorld * pose.GetBoneWorld(pelvisBone);
			s.pelvisStartWorld = pelvisStartMat.GetPosition();
			Matrix4x4::GetRotationQuat(pelvisStartMat, s.pelvisStartRot);

			Matrix4x4 pelvisBindWorld = pose.GetBindWorld(pelvisBone);
			if (fabsf(Determinant(pelvisBindWorld)) > 1.0e-12f)
			{
				s.pelvisBindLocalForward = NormalizeOr(TransformDirection(InvertMatrix(pelvisBindWorld), config.doll.modelForward), Vec3{ 0, 1, 0 });
			}

			Vec3 shoulderStartWorld[2]{ { 0, 0, 0 }, { 0, 0, 0 } };
			for (int32 i = 0; i < 2; i++)
			{
				s.footStartWorld[i] = (s.bodyToWorld * pose.GetBoneWorld(footBones[i])).GetPosition();
				s.handStartWorld[i] = (s.bodyToWorld * pose.GetBoneWorld(handBones[i])).GetPosition();
				shoulderStartWorld[i] = (s.bodyToWorld * pose.GetBoneWorld(shoulderBones[i])).GetPosition();
			}

			Vec3 pelvisXY{ s.pelvisStartWorld.x, s.pelvisStartWorld.y, 0.0f };
			Vec3 standFwd = NormalizeOr(TransformDirection(placement, Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
			standFwd.z = 0.0f;
			standFwd = NormalizeOr(standFwd, Vec3{ 1, 0, 0 });
			if (auto* other = OtherFighter())
			{
				Vec3 toOther = other->BaseInWorld() - pelvisXY;
				toOther.z = 0.0f;
				if (Length(toOther) > 0.05f) standFwd = Normalize(toOther);
			}
			s.standForwardWorld = standFwd;
			s.standLeftWorld = NormalizeOr(Cross(Vec3{ 0, 0, 1 }, standFwd), Vec3{ 0, 1, 0 });

			Vec3 feetMidXY{ 0.5f * (s.footStartWorld[0].x + s.footStartWorld[1].x), 0.5f * (s.footStartWorld[0].y + s.footStartWorld[1].y), 0.0f };
			Vec3 toFeet = feetMidXY - pelvisXY;
			float distToFeet = Length(toFeet);
			float avgLegLen = 0.5f * (legLengths[0] + legLengths[1]);
			Vec3 gatherOffset = (distToFeet > 0.05f)
				? (toFeet * (min(distToFeet, 0.34f * avgLegLen) / distToFeet))
				: (standFwd * (0.18f * avgLegLen));
			float halfFloor = max(1.0f, Weapons().arena.floorSize * 0.45f);
			s.standBaseWorld = Vec3{
				clamp(pelvisXY.x + gatherOffset.x, -halfFloor, halfFloor),
				clamp(pelvisXY.y + gatherOffset.y, -halfFloor, halfFloor),
				0.0f
			};

			float yawDeg = atan2f(standFwd.y, standFwd.x) * (180.0f / 3.14159265f);
			s.standModelToWorld = Maths::GetHeadingMatrix(config.doll.modelForward, Degrees{ yawDeg }, s.standBaseWorld);

			Matrix4x4 pelvisStandMat = s.standModelToWorld * pelvisBindWorld;
			s.pelvisStandWorld = pelvisStandMat.GetPosition();
			Matrix4x4::GetRotationQuat(pelvisStandMat, s.pelvisStandRot);

			Vec3 bindFoot0 = pose.BindOrigin(footBones[0]);
			Vec3 bindFoot1 = pose.BindOrigin(footBones[1]);
			float halfFootSep = clamp(0.5f * Length(Vec3{ bindFoot0.x - bindFoot1.x, bindFoot0.y - bindFoot1.y, 0.0f }), 0.08f, 0.16f);
			for (int32 i = 0; i < 2; i++)
			{
				float sideSign = (i == 0) ? 1.0f : -1.0f;
				float ankleZ = max(0.05f, footAnkleZ[i]);
				s.footGatherWorld[i] = s.standBaseWorld + s.standLeftWorld * (sideSign * halfFootSep) + Vec3{ 0, 0, ankleZ };
				Matrix4x4::GetRotationQuat(s.standModelToWorld * pose.GetBindWorld(footBones[i]), s.footStandRot[i]);
			}

			bool hasWeapon = (HeldWeapon() != nullptr && hitRagdollMainHand >= 0 && hitRagdollMainHand < 2);
			if (hasWeapon)
			{
				s.useSupportArm[0] = (hitRagdollMainHand != 0);
				s.useSupportArm[1] = (hitRagdollMainHand != 1);
			}
			else
			{
				s.useSupportArm[0] = true;
				s.useSupportArm[1] = true;
			}

			float standPelvisZ = max(0.45f, s.pelvisStandWorld.z);
			Vec3 bindShoulderMid = (pose.BindOrigin(shoulderBones[0]) + pose.BindOrigin(shoulderBones[1])) * 0.5f;
			float torsoLen = max(0.25f, Length(bindShoulderMid - pose.BindOrigin(pelvisBone)));
			float supportArmLen = s.useSupportArm[0] ? armLengths[0] : armLengths[1];
			constexpr float HAND_FLOOR_Z = 0.045f;

			s.pelvisStage1EndWorld = Vec3{
				Lerp(s.pelvisStartWorld.x, s.standBaseWorld.x, 0.15f),
				Lerp(s.pelvisStartWorld.y, s.standBaseWorld.y, 0.15f),
				max(0.16f, s.pelvisStartWorld.z)
			};

			// Crouch apex of the arm lift: high enough to lift the torso clearly off the floor while keeping the support hand in arm reach
			float crouchZFromArm = HAND_FLOOR_Z + supportArmLen * 0.92f - torsoLen * 0.50f;
			float crouchZ = clamp(max(s.pelvisStartWorld.z + 0.14f, crouchZFromArm), standPelvisZ * 0.38f, standPelvisZ * 0.56f);
			Vec3 stage1XY{ s.pelvisStage1EndWorld.x, s.pelvisStage1EndWorld.y, 0.0f };
			Vec3 crouchXY = Lerp(stage1XY, s.standBaseWorld - standFwd * 0.08f, 0.70f);
			s.pelvisCrouchWorld = Vec3{ crouchXY.x, crouchXY.y, crouchZ };

			// Pitch the upright pelvis forward about the body's left axis into an athletic crouch over the knees
			Matrix4x4 crouchPitchMat = IK::RotationAboutAxis(s.standLeftWorld, 0.61f) * pelvisStandMat;
			Matrix4x4::GetRotationQuat(crouchPitchMat, s.pelvisCrouchRot);

			for (int32 i = 0; i < 2; i++)
			{
				float sideSign = (i == 0) ? 1.0f : -1.0f;
				Vec3 shStartXY{ shoulderStartWorld[i].x, shoulderStartWorld[i].y, 0.0f };
				Vec3 pelvisSideXY = stage1XY - standFwd * 0.16f + s.standLeftWorld * (sideSign * 0.28f);
				Vec3 plantXY = Lerp(shStartXY, pelvisSideXY, 0.55f);
				Vec3 anchorRef = crouchXY + s.standLeftWorld * (sideSign * 0.18f);
				Vec3 rel = plantXY - anchorRef;
				float relLen = Length(rel);
				float maxReachXY = max(0.18f, 0.55f * armLengths[i]);
				if (relLen > maxReachXY)
				{
					plantXY = anchorRef + rel * (maxReachXY / relLen);
				}
				s.handPlantWorld[i] = Vec3{
					clamp(plantXY.x, -halfFloor, halfFloor),
					clamp(plantXY.y, -halfFloor, halfFloor),
					HAND_FLOOR_Z
				};
			}

			s.fromLocal.assign((size_t)nBones, Matrix4x4::Identity());
			s.standLocal.assign((size_t)nBones, Matrix4x4::Identity());
			for (int32 b = 0; b < nBones; b++)
			{
				int32 parent = pose.Parent(b);
				if (parent >= 0 && parent < nBones)
				{
					Matrix4x4 fromParent = pose.GetBoneWorld(parent);
					s.fromLocal[(size_t)b] = fabsf(Determinant(fromParent)) > 1.0e-12f ? InvertMatrix(fromParent) * pose.GetBoneWorld(b) : pose.GetBoneWorld(b);
					Matrix4x4 bindParent = pose.GetBindWorld(parent);
					s.standLocal[(size_t)b] = fabsf(Determinant(bindParent)) > 1.0e-12f ? InvertMatrix(bindParent) * pose.GetBindWorld(b) : pose.GetBindWorld(b);
				}
				else
				{
					s.fromLocal[(size_t)b] = pose.GetBoneWorld(b);
					s.standLocal[(size_t)b] = pose.GetBindWorld(b);
				}
			}

			ragdollGetUp = std::move(s);
			isRagdollRising = true;
			ragdollRiseElapsed = 0.0f;
			return true;
		}

		// Solves one frame of the 3-stage IK get-up on pose, writing the result as IK corrections in ragdollGetUp.bodyToWorld's model space
		void SolveStagedRagdollGetUp(Skinning::ISkeletonPose& pose, float dt)
		{
			auto& g = ragdollGetUp;
			int32 nBones = pose.BoneCount();
			if (!g.isActive || nBones <= 0 || (int32)g.fromLocal.size() != nBones || (int32)g.standLocal.size() != nBones) return;

			g.elapsed += max(0.0f, dt);

			constexpr float T1 = RAGDOLL_GETUP_GATHER_SECONDS;
			constexpr float T2 = RAGDOLL_GETUP_ARM_LIFT_SECONDS;
			constexpr float T3 = RAGDOLL_GETUP_STAND_SECONDS;
			float t = g.elapsed;

			Vec3 pelvisPos = g.pelvisStandWorld;
			Quat pelvisRot = g.pelvisStandRot;
			float torsoBlend = 1.0f;
			float spineCrouchCurl = 0.0f;
			Vec3 footTarget[2] = { g.footGatherWorld[0], g.footGatherWorld[1] };
			float footIKWeight[2] = { 1.0f, 1.0f };
			float footFlatWeight[2] = { 1.0f, 1.0f };
			Vec3 armTarget[2] = { g.handPlantWorld[0], g.handPlantWorld[1] };
			float armIKWeight[2] = { 0.0f, 0.0f };
			float weaponLiftWeight = 0.0f;

			if (t <= T1)
			{
				float u1 = Maths::SmoothStep01(clamp(t / T1, 0.0f, 1.0f));
				pelvisPos = Lerp(g.pelvisStartWorld, g.pelvisStage1EndWorld, u1);
				pelvisRot = InterpolateRotations(g.pelvisStartRot, g.pelvisCrouchRot, 0.12f * u1);
				torsoBlend = 0.10f * u1;
				spineCrouchCurl = 0.0f;
				for (int32 i = 0; i < 2; i++)
				{
					footTarget[i] = Lerp(g.footStartWorld[i], g.footGatherWorld[i], u1);
					float dHoriz = Length(Vec3{ g.footGatherWorld[i].x - g.footStartWorld[i].x, g.footGatherWorld[i].y - g.footStartWorld[i].y, 0.0f });
					if (dHoriz > 0.08f)
					{
						footTarget[i].z += min(0.07f, dHoriz * 0.18f) * sinf(3.14159265f * u1);
					}
					footIKWeight[i] = u1;
					footFlatWeight[i] = u1;
					if (g.useSupportArm[i])
					{
						armTarget[i] = Lerp(g.handStartWorld[i], g.handPlantWorld[i], u1);
						armIKWeight[i] = u1;
					}
				}
				weaponLiftWeight = 0.25f * u1;
			}
			else if (t <= T1 + T2)
			{
				float u2 = Maths::SmoothStep01(clamp((t - T1) / T2, 0.0f, 1.0f));
				pelvisPos = Lerp(g.pelvisStage1EndWorld, g.pelvisCrouchWorld, u2);
				pelvisRot = InterpolateRotations(g.pelvisStartRot, g.pelvisCrouchRot, Lerp(0.12f, 1.0f, u2));
				torsoBlend = Lerp(0.10f, 0.80f, u2);
				spineCrouchCurl = 0.35f * sinf(3.14159265f * u2 * 0.85f);
				for (int32 i = 0; i < 2; i++)
				{
					footTarget[i] = g.footGatherWorld[i];
					footIKWeight[i] = 1.0f;
					footFlatWeight[i] = 1.0f;
					if (g.useSupportArm[i])
					{
						armTarget[i] = g.handPlantWorld[i];
						armIKWeight[i] = 1.0f;
					}
				}
				weaponLiftWeight = Lerp(0.25f, 1.0f, u2);
			}
			else
			{
				float u3 = Maths::SmoothStep01(clamp((t - T1 - T2) / T3, 0.0f, 1.0f));
				pelvisPos = Lerp(g.pelvisCrouchWorld, g.pelvisStandWorld, u3);
				pelvisRot = InterpolateRotations(g.pelvisCrouchRot, g.pelvisStandRot, u3);
				torsoBlend = Lerp(0.80f, 1.0f, u3);
				spineCrouchCurl = 0.16f * (1.0f - u3);
				float handRelease = Maths::SmoothStep01(clamp(u3 / 0.55f, 0.0f, 1.0f));
				for (int32 i = 0; i < 2; i++)
				{
					footTarget[i] = g.footGatherWorld[i];
					footIKWeight[i] = 1.0f;
					footFlatWeight[i] = 1.0f;
					if (g.useSupportArm[i])
					{
						armTarget[i] = g.handPlantWorld[i];
						armIKWeight[i] = 1.0f - handRelease;
					}
				}
				weaponLiftWeight = 1.0f - u3;
			}

			// 1. Build blended local transforms for the whole skeleton
			std::vector<Matrix4x4> blendedLocal((size_t)nBones, Matrix4x4::Identity());
			for (int32 b = 0; b < nBones; b++)
			{
				Quat qFrom{ { 0, 0, 0 }, 1.0f };
				Quat qTo{ { 0, 0, 0 }, 1.0f };
				Matrix4x4::GetRotationQuat(g.fromLocal[(size_t)b], qFrom);
				Matrix4x4::GetRotationQuat(g.standLocal[(size_t)b], qTo);
				Quat qBlend = InterpolateRotations(qFrom, qTo, torsoBlend);
				Matrix4x4 m = Matrix4x4::Identity();
				Matrix4x4::FromQuat(qBlend, m);
				m.SetPosition(Lerp(g.fromLocal[(size_t)b].GetPosition(), g.standLocal[(size_t)b].GetPosition(), torsoBlend));
				blendedLocal[(size_t)b] = m;
			}

			// 2. Forward kinematics into world space (independent of bone parent ordering)
			std::vector<Matrix4x4> world((size_t)nBones, Matrix4x4::Identity());
			std::vector<uint8> done((size_t)nBones, 0);
			auto evalWorld = [&](auto& self, int32 b) -> const Matrix4x4&
			{
				if (done[(size_t)b]) return world[(size_t)b];
				int32 parent = pose.Parent(b);
				if (parent >= 0 && parent < nBones)
				{
					world[(size_t)b] = self(self, parent) * blendedLocal[(size_t)b];
				}
				else
				{
					world[(size_t)b] = g.bodyToWorld * blendedLocal[(size_t)b];
				}
				done[(size_t)b] = 1;
				return world[(size_t)b];
			};
			for (int32 b = 0; b < nBones; b++) evalWorld(evalWorld, b);

			// 3. Drive pelvis along the 3-stage path
			Matrix4x4 targetPelvis = Matrix4x4::Identity();
			Matrix4x4::FromQuat(pelvisRot, targetPelvis);
			targetPelvis.SetPosition(pelvisPos);
			SetBoneWorldWithDescendants(pose, world, pelvisBone, targetPelvis);

			// 4. Add gentle forward torso curl during the arm-lift crouch
			if (spineCrouchCurl > 1.0e-4f && !getUpSpineBones.empty())
			{
				float perBone = spineCrouchCurl / (float)getUpSpineBones.size();
				Matrix4x4 step = IK::RotationAboutAxis(g.standLeftWorld, perBone);
				for (int32 sb : getUpSpineBones)
				{
					if (sb >= 0 && sb < nBones)
					{
						RotateBoneWorldWithDescendants(pose, world, sb, step);
					}
				}
			}

			// 5. Solve two-bone leg IK onto the gathered/planted feet and flatten soles on the floor
			Vec3 pelvisFwd = NormalizeOr(TransformDirection(world[(size_t)pelvisBone], g.pelvisBindLocalForward), g.standForwardWorld);
			for (int32 i = 0; i < 2; i++)
			{
				float sideSign = (i == 0) ? 1.0f : -1.0f;
				Vec3 hipPos = world[(size_t)hipBones[i]].GetPosition();
				Vec3 kneeDir = NormalizeOr(pelvisFwd * 0.55f + Vec3{ 0, 0, 0.45f } + g.standForwardWorld * 0.30f + g.standLeftWorld * (sideSign * 0.14f), Vec3{ 0, 0, 1 });
				Vec3 kneePole = (hipPos + footTarget[i]) * 0.5f + kneeDir * 0.65f;
				SolveTwoBoneInWorld(pose, world, hipBones[i], kneeBones[i], footBones[i], footTarget[i], kneePole, footIKWeight[i]);

				if (footFlatWeight[i] > 1.0e-4f)
				{
					Matrix4x4 curFoot = world[(size_t)footBones[i]];
					Quat qCur{ { 0, 0, 0 }, 1.0f };
					Matrix4x4::GetRotationQuat(curFoot, qCur);
					Quat qFlat = InterpolateRotations(qCur, g.footStandRot[i], clamp(footFlatWeight[i], 0.0f, 1.0f));
					Matrix4x4 flatMat = Matrix4x4::Identity();
					Matrix4x4::FromQuat(qFlat, flatMat);
					flatMat.SetPosition(curFoot.GetPosition());
					SetBoneWorldWithDescendants(pose, world, footBones[i], flatMat);
				}
			}

			// 6. Solve two-bone arm IK for planted support arm(s), and keep the weapon hand off the floor
			for (int32 i = 0; i < 2; i++)
			{
				float sideSign = (i == 0) ? 1.0f : -1.0f;
				if (g.useSupportArm[i] && armIKWeight[i] > 1.0e-4f)
				{
					Vec3 shPos = world[(size_t)shoulderBones[i]].GetPosition();
					Vec3 elbowDir = NormalizeOr(g.standForwardWorld * -0.55f + g.standLeftWorld * (sideSign * 0.40f) + Vec3{ 0, 0, 0.25f }, Vec3{ 0, 0, 1 });
					Vec3 elbowPole = (shPos + armTarget[i]) * 0.5f + elbowDir * 0.50f;
					SolveTwoBoneInWorld(pose, world, shoulderBones[i], elbowBones[i], handBones[i], armTarget[i], elbowPole, armIKWeight[i]);
				}
				else if (!g.useSupportArm[i] && weaponLiftWeight > 1.0e-4f)
				{
					Vec3 handPos = world[(size_t)handBones[i]].GetPosition();
					constexpr float MIN_WEAPON_HAND_Z = 0.24f;
					if (handPos.z < MIN_WEAPON_HAND_Z)
					{
						Vec3 lifted{ handPos.x, handPos.y, MIN_WEAPON_HAND_Z };
						Vec3 shPos = world[(size_t)shoulderBones[i]].GetPosition();
						Vec3 elbowDir = NormalizeOr(g.standForwardWorld * -0.35f + g.standLeftWorld * (sideSign * 0.55f) + Vec3{ 0, 0, -0.25f }, Vec3{ 0, 0, -1 });
						Vec3 elbowPole = (shPos + lifted) * 0.5f + elbowDir * 0.45f;
						SolveTwoBoneInWorld(pose, world, shoulderBones[i], elbowBones[i], handBones[i], lifted, elbowPole, weaponLiftWeight);
					}
				}
			}

			// 7. Write the world-space bone transforms into pose IK corrections in bodyToWorld's model space
			pose.ResetPose();
			pose.ClearIKCorrections();
			poseLogIKClearCount++;
			Matrix4x4 worldToModel = InvertMatrix(g.bodyToWorld);
			std::vector<Matrix4x4> modelWorld((size_t)nBones, Matrix4x4::Identity());
			for (int32 b = 0; b < nBones; b++)
			{
				modelWorld[(size_t)b] = worldToModel * world[(size_t)b];
			}
			for (int32 b = 0; b < nBones; b++)
			{
				int32 parent = pose.Parent(b);
				Matrix4x4 desiredLocal = modelWorld[(size_t)b];
				if (parent >= 0 && parent < nBones)
				{
					const Matrix4x4& pMat = modelWorld[(size_t)parent];
					if (fabsf(Determinant(pMat)) > 1.0e-12f)
					{
						desiredLocal = InvertMatrix(pMat) * modelWorld[(size_t)b];
					}
				}
				Matrix4x4 underlying = pose.GetBoneLocal(b);
				if (!(fabsf(Determinant(underlying)) > 1.0e-12f)) continue;
				pose.SetIKCorrection(b, InvertMatrix(underlying) * desiredLocal);
			}
		}

		// After the recovery walk (or a get-up with no walker) has entered the guard, blends the pose the recovery ended on into the guard pose solved this frame.
		// The captured pose is mapped through the world into the guard's body matrix, so the first blended frame is exactly the pose that was showing.
		void BlendRecoveryIntoGuard(float dt)
		{
			auto* pose = BodyPose();
			if (!pose || ragdollRecoverFrom.empty() || ragdollRecoverWeight <= 1.0e-4f)
			{
				poseLogBlendSkipCount++;
				isRagdollGuardHandoff = false;
				ragdollGuardHandoffFresh = false;
				ragdollRecoverFrom.clear();
				ragdollRecoverWeight = 0.0f;
				return;
			}

			Matrix4x4 bodyToWorld = posedBodyToWorld;
			Matrix4x4 model = InvertMatrix(placement) * bodyToWorld;
			std::vector<Matrix4x4> solvedWorld;
			auto* held = HeldWeapon();
			if (held && ragdollRecoverWeight > 1.0e-4f && !ragdollRecoverFrom.empty())
			{
				solvedWorld.resize((size_t)pose->BoneCount(), Matrix4x4::Identity());
				for (int32 b = 0; b < pose->BoneCount(); b++) solvedWorld[(size_t)b] = pose->GetBoneWorld(b);
			}
			BlendRagdollRecovery(*pose, bodyToWorld, dt);
			if (held)
			{
				HoldGripsThroughBlend(*pose, model, solvedWorld);
				if (EnforceWeaponGrips(*pose, model))
				{
					Matrix4x4 newWeaponWorld = placement * weaponFrame;
					if (auto weaponBody = API::ForIBodyComponent::Get(weaponId)) weaponBody->SetModelMatrix(newWeaponWorld);
					weaponWorld = newWeaponWorld;
				}
				KeepGrippingArmsOutOfTorso(*pose);
				SolveGrasps(*pose, model, held);
				UpdateCapsules(*pose, model);
			}

			KeepArmsOutOfBust(*pose);

			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			if (skeleton) skeleton->MarkPaletteStale();

			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				auto appendageSkeleton = API::ForISkeletonComponent::Get(appendageIds[i]);
				auto* appendagePose = appendageSkeleton ? appendageSkeleton->DollPose() : nullptr;
				if (appendagePose && !appendageMaps[i].empty())
				{
					appendagePose->ClearIKCorrections();
					IK::FollowLeaderPose(*pose, *appendagePose, ArrayInternal<int32>{ appendageMaps[i].data(), appendageMaps[i].size() });
					appendageSkeleton->MarkPaletteStale();
				}
			}

			if (ragdollRecoverWeight <= 1.0e-4f || ragdollRecoverFrom.empty())
			{
				isRagdollGuardHandoff = false;
				ragdollGuardHandoffFresh = false;
			}
		}

		// Steps the 3-stage IK get-up (or fallback blend rise into guard when bones are unavailable), then hands off to the recovery walk or guard
		void StepRagdollRise(float dt)
		{
			auto* pose = BodyPose();
			if (!pose || !rig)
			{
				isRagdollRising = false;
				ragdollGetUp = RagdollGetUpState();
				ForceIntoGuard(false);
				return;
			}

			ragdollRiseElapsed += max(0.0f, dt);
			Matrix4x4 bodyToWorld = ragdollGetUp.isActive ? ragdollGetUp.bodyToWorld : posedBodyToWorld;
			Matrix4x4 model = InvertMatrix(placement) * bodyToWorld;

			if (ragdollGetUp.isActive)
			{
				SolveStagedRagdollGetUp(*pose, dt);
			}
			else
			{
				pose->ClearIKCorrections();
				poseLogIKClearCount++;
				PoseBody(0.0f, model, false);
				BlendRagdollRecovery(*pose, bodyToWorld, dt);
			}
			UpdateDraggedWeapon(*pose, bodyToWorld, dt);

			auto* weapon = HeldWeapon();
			if (weapon && hitRagdollMainHand >= 0 && hitRagdollMainHand < 2)
			{
				isOnGrip[0] = (hitRagdollMainHand == 0);
				isOnGrip[1] = (hitRagdollMainHand == 1);
				// Once she is on her feet, both hands of a two handed weapon hold it in front of her. On the floor the free arm helps her up
				if (!ragdollGetUp.isActive) HoldTwoHandedGripsDuringRecovery(*pose, model, bodyToWorld);
				SolveGrasps(*pose, model, weapon);
			}
			else if (!weapon && IsUnarmed())
			{
				AlignUnarmedWrists(*pose, model);
				SolveUnarmedFists(*pose, model);
				LimitUnarmedFingerBend(*pose);
			}

			KeepArmsOutOfBust(*pose);

			if (eyeAppendage == -1) AimEyes(*pose, model, dt);

			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			if (skeleton) skeleton->MarkPaletteStale();
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body)
			{
				LogPathRootWrite(body->Model().GetPosition(), bodyToWorld, ERootShift::GetUp, ERootPath::GetUp);
				body->SetModelMatrix(bodyToWorld);
			}

			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
				if (appendage) appendage->SetModelMatrix(bodyToWorld);
				auto appendageSkeleton = API::ForISkeletonComponent::Get(appendageIds[i]);
				auto* appendagePose = appendageSkeleton ? appendageSkeleton->DollPose() : nullptr;
				if (appendagePose && !appendageMaps[i].empty())
				{
					appendagePose->ClearIKCorrections();
					IK::FollowLeaderPose(*pose, *appendagePose, ArrayInternal<int32>{ appendageMaps[i].data(), appendageMaps[i].size() });
					if (eyeAppendage == i) AimEyes(*appendagePose, model, dt);
					appendageSkeleton->MarkPaletteStale();
				}
			}

			UpdateCapsules(*pose, model);
			if (showVolumes)
			{
				solve = WeaponSolveResult();
				BuildVolumesMesh();
				auto volumesBody = API::ForIBodyComponent::Get(volumesId);
				if (volumesBody) volumesBody->SetModelMatrix(placement);
			}
			dollTarget->Update(*pose, bodyToWorld);
			if (headBone >= 0 && headBone < pose->BoneCount())
			{
				headWorldPosition = (bodyToWorld * pose->GetBoneWorld(headBone)).GetPosition();
				hasHeadWorldPosition = true;
			}

			constexpr float TOTAL_GETUP_SECONDS = RAGDOLL_GETUP_GATHER_SECONDS + RAGDOLL_GETUP_ARM_LIFT_SECONDS + RAGDOLL_GETUP_STAND_SECONDS;
			if (ragdollGetUp.isActive)
			{
				if (ragdollGetUp.elapsed >= TOTAL_GETUP_SECONDS)
				{
					Vec3 standBase = ragdollGetUp.standBaseWorld;
					Vec3 throwDir = ragdollGetUp.throwDirWorld;
					float launchSpd = ragdollGetUp.launchSpeed;
					Matrix4x4 finishedBodyToWorld = ragdollGetUp.bodyToWorld;
					Matrix4x4 standFrame = ragdollGetUp.standModelToWorld;

					// Capture the standing get-up pose for a short seamless handoff into the recovery walk (or guard)
					CaptureRagdollPose(*pose, finishedBodyToWorld, RAGDOLL_HANDOFF_BLEND_SECONDS);
					isRagdollRising = false;
					ragdollRiseElapsed = 0.0f;
					ragdollGetUp = RagdollGetUpState();

					Matrix4x4 worldToFacing = InvertMatrix(placement);
					Vec3 startPosFacing = TransformPosition(worldToFacing, standBase);
					startPosFacing.z = 0.0f;
					if (StartRagdollWalk(*pose, startPosFacing, throwDir, launchSpd))
					{
						StepRagdollWalk(0.0f);
					}
					else
					{
						FinishRagdollWalk(standFrame);
					}
				}
			}
			else if (ragdollRecoverWeight <= 1.0e-4f || ragdollRiseElapsed >= ragdollRecoverDuration)
			{
				isRagdollRising = false;
				ragdollRiseElapsed = 0.0f;
				hitRagdollHandBone = -1;
				hitRagdollMainHand = -1;
				ragdollRecoverFrom.clear();
				ragdollRecoverWeight = 0.0f;
				hasRagdollRecoverStart = false;
				weaponPose.hold = weaponFrame.GetPosition() - lastCarry;
				Matrix4x4::GetRotationQuat(weaponFrame, weaponPose.rotation);
				simulatedFrame = weaponFrame;
				lastIntention = weaponFrame;
				armBody.linearVelocity = Vec3{ 0, 0, 0 };
				armBody.angularVelocity = Vec3{ 0, 0, 0 };
				ForceIntoGuard(false);
			}
		}

		// Steps one frame of Combat-mode hit ragdoll, dragging the weapon with the main hand, then launches locomotion walking recovery along the throw direction
		void StepHitRagdoll(float dt)
		{
			auto* pose = BodyPose();
			if (!pose || !ragdoll)
			{
				isHitRagdoll = false;
				hitRagdollRemaining = 0.0f;
				return;
			}

			hitRagdollElapsed += max(0.0f, dt);
			ragdoll->Advance(dt);
			ragdoll->Apply(*pose);
			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			if (skeleton) skeleton->MarkPaletteStale();
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body)
			{
				LogPathRootWrite(body->Model().GetPosition(), posedBodyToWorld, ERootShift::Ragdoll, ERootPath::Ragdoll);
				body->SetModelMatrix(posedBodyToWorld);
			}

			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
				if (appendage) appendage->SetModelMatrix(posedBodyToWorld);
				auto appendageSkeleton = API::ForISkeletonComponent::Get(appendageIds[i]);
				auto* appendagePose = appendageSkeleton ? appendageSkeleton->DollPose() : nullptr;
				if (appendagePose && !appendageMaps[i].empty())
				{
					IK::FollowLeaderPose(*pose, *appendagePose, ArrayInternal<int32>{ appendageMaps[i].data(), appendageMaps[i].size() });
					appendageSkeleton->MarkPaletteStale();
				}
			}

			Matrix4x4 worldToFacing = InvertMatrix(placement);
			UpdateDraggedWeapon(*pose, posedBodyToWorld, dt);

			UpdateCapsules(*pose, worldToFacing * posedBodyToWorld);
			if (showVolumes)
			{
				solve = WeaponSolveResult();
				BuildVolumesMesh();
				auto volumesBody = API::ForIBodyComponent::Get(volumesId);
				if (volumesBody) volumesBody->SetModelMatrix(placement);
			}
			dollTarget->Update(*pose, posedBodyToWorld);
			if (headBone >= 0 && headBone < pose->BoneCount())
			{
				headWorldPosition = (posedBodyToWorld * pose->GetBoneWorld(headBone)).GetPosition();
				hasHeadWorldPosition = true;
			}

			hitRagdollRemaining -= dt;
			if (hitRagdollRemaining <= 0.0f)
			{
				// Determine the horizontal direction she was actually thrown (pelvis displacement blended with hit impulse)
				Vec3 pelvisEnd = ragdoll->PelvisInWorld();
				Vec3 pelvisDelta = pelvisEnd - hitRagdollStartPelvis;
				pelvisDelta.z = 0.0f;
				Vec3 impulseFlat{ hitRagdollImpulseDir.x, hitRagdollImpulseDir.y, 0.0f };
				Vec3 backWorld = NormalizeOr(TransformDirection(placement, Vec3{ -1, 0, 0 }), Vec3{ -1, 0, 0 });
				Vec3 throwDirWorld = backWorld;
				float pelvisMove = Length(pelvisDelta);
				float impulseLen = Length(impulseFlat);
				if (pelvisMove > 0.02f && impulseLen > 1.0e-4f)
				{
					Vec3 pDir = pelvisDelta * (1.0f / pelvisMove);
					Vec3 iDir = impulseFlat * (1.0f / impulseLen);
					throwDirWorld = NormalizeOr(pDir * 0.7f + iDir * 0.3f, pDir);
				}
				else if (pelvisMove > 0.02f)
				{
					throwDirWorld = pelvisDelta * (1.0f / pelvisMove);
				}
				else if (impulseLen > 1.0e-4f)
				{
					throwDirWorld = impulseFlat * (1.0f / impulseLen);
				}

				Vec3 startPelvisFacing = TransformPosition(worldToFacing, hitRagdollStartPelvis);
				Vec3 endPelvisFacing = TransformPosition(worldToFacing, pelvisEnd);
				Vec3 baseFacing = TransformPosition(worldToFacing, posedBodyToWorld.GetPosition());
				Vec3 startPosFacing{ baseFacing.x + (endPelvisFacing.x - startPelvisFacing.x), baseFacing.y + (endPelvisFacing.y - startPelvisFacing.y), 0.0f };

				float pelvisSpeed = hitRagdollElapsed > 0.02f ? (pelvisMove / hitRagdollElapsed) : 0.0f;
				float impulseSpeed = clamp(hitRagdollImpulseMag / 42.0f, 0.75f, 1.35f);
				float launchSpeed = clamp(max(pelvisSpeed * 0.85f, impulseSpeed), 0.75f, 1.40f);

				bool useStaged = ShouldUseStagedGetUp(*pose);
				if (useStaged && BeginStagedRagdollGetUp(*pose, throwDirWorld, launchSpeed))
				{
					ragdoll->Stop();
					isHitRagdoll = false;
					hitRagdollRemaining = 0.0f;
					// Solve frame 0 of the 3-stage IK get-up immediately so there is no flash frame
					StepRagdollRise(0.0f);
				}
				else
				{
					CaptureRagdollPose(*pose, posedBodyToWorld, RAGDOLL_HANDOFF_BLEND_SECONDS);
					ragdoll->Stop();
					isHitRagdoll = false;
					hitRagdollRemaining = 0.0f;

					if (StartRagdollWalk(*pose, startPosFacing, throwDirWorld, launchSpeed))
					{
						// Solve the walker pose immediately on the transition frame so the skeleton never flashes the reset bind pose
						StepRagdollWalk(0.0f);
					}
					else
					{
						// No walker: blend smoothly into the guard where she stands
						isRagdollRising = true;
						ragdollRiseElapsed = 0.0f;
						StepRagdollRise(0.0f);
					}
				}
			}
		}

		// Equal and opposite impulse through the attacker's weapon: kicks the rigid-body arm physics (driven onto the limbs by 2-bone IK)
		// and the damped-spring recoil offset (for manual swings without arm physics or unarmed strikes)
		void ApplyWeaponRecoilImpulse(cr_vec3 impulseFacing, cr_vec3 contactPointFacing)
		{
			if (hasArmBody && armMass.mass > 1.0e-3f)
			{
				Vec3 dv = impulseFacing * (1.0f / armMass.mass);
				float dvLen = Length(dv);
				constexpr float MAX_RECOIL_SPEED = 5.5f;
				if (dvLen > MAX_RECOIL_SPEED) dv = dv * (MAX_RECOIL_SPEED / dvLen);
				armBody.linearVelocity = armBody.linearVelocity + dv;

				Vec3 rCom = contactPointFacing - armBody.position;
				Vec3 angImpulse = Cross(rCom, impulseFacing);
				Maths::Physics::SymmetricMatrix3 worldI = Maths::Physics::RotateTensor(armMass.inertia, FrameOfArmBody());
				float effI = max(0.06f, (worldI.xx + worldI.yy + worldI.zz) / 3.0f);
				Vec3 dOmega = angImpulse * (1.0f / effI);
				float omegaLen = Length(dOmega);
				constexpr float MAX_RECOIL_OMEGA = 10.0f;
				if (omegaLen > MAX_RECOIL_OMEGA) dOmega = dOmega * (MAX_RECOIL_OMEGA / omegaLen);
				armBody.angularVelocity = armBody.angularVelocity + dOmega;
			}

			float springMass = 2.5f;
			if (auto* w = HeldWeapon()) springMass = max(1.0f, (w->mass > 0 ? w->mass : 1.2f) + Weapons().armPhysics.handMass);
			Vec3 sv = impulseFacing * (0.45f / springMass);
			float svLen = Length(sv);
			if (svLen > 3.0f) sv = sv * (3.0f / svLen);
			weaponRecoilVelocity = weaponRecoilVelocity + sv;

			if (IsAIOn())
			{
				counterTurnRate = clamp(counterTurnRate - impulseFacing.y * 0.15f, -4.0f, 4.0f);
			}
		}

		// World linear velocity of the striking weapon (or unarmed limb tip) at a world contact point
		bool TryGetContactVelocity(cr_vec3 contactWorld, OUT Vec3& velWorld) const
		{
			velWorld = Vec3{ 0, 0, 0 };
			if (HeldWeapon())
			{
				if (!hasWeaponWorld || weaponWorldDt <= 1.0e-5f) return false;
				Vec3 localPt = TransformPosition(InvertMatrix(weaponWorld), contactWorld);
				Vec3 prevWorld = TransformPosition(lastWeaponWorld, localPt);
				velWorld = (contactWorld - prevWorld) * (1.0f / weaponWorldDt);
				return true;
			}
			if (hasUnarmedTipWorld && unarmedTipDt > 1.0e-5f)
			{
				velWorld = (unarmedTipWorld - lastUnarmedTipWorld) * (1.0f / unarmedTipDt);
				return true;
			}
			return false;
		}

		// Position lerped and rotation slerped between two rigid transforms given in the same space
		static Matrix4x4 BlendRigid(cr_m4x4 from, cr_m4x4 to, float t)
		{
			if (t <= 0.0f) return from;
			if (t >= 1.0f) return to;
			Quat qFrom = Quat{ Vec3{ 0, 0, 0 }, 1.0f };
			Quat qTo = Quat{ Vec3{ 0, 0, 0 }, 1.0f };
			Matrix4x4::GetRotationQuat(from, qFrom);
			Matrix4x4::GetRotationQuat(to, qTo);
			Matrix4x4 blended = Matrix4x4::Identity();
			Matrix4x4::FromQuat(InterpolateRotations(qFrom, qTo, t), blended);
			blended.SetPosition(Lerp(from.GetPosition(), to.GetPosition(), t));
			return blended;
		}

		[[nodiscard]] bool IsGrippingArm(const Skinning::ISkeletonPose& pose, const WeaponSettings& weapon, int32 arm) const
		{
			if (!isOnGrip[arm]) return false; // A free hand or a shield hand stays as it was posed
			const int32 chain[3] = { shoulderBones[arm], elbowBones[arm], handBones[arm] };
			for (int32 b : chain)
			{
				if (b < 0 || b >= pose.BoneCount()) return false;
			}
			for (int32 j = 0; j < weapon.gripCount; j++)
			{
				if (weapon.grips[j].hand == (EWeaponHand)arm) return true;
			}
			return false;
		}

		// Moves one gripping arm so its hand takes handInModel, both in the pose's model space, keeping the elbow on its current side
		void SolveArmToHand(Skinning::ISkeletonPose& pose, int32 arm, cr_m4x4 handInModel)
		{
			const int32 chain[3] = { shoulderBones[arm], elbowBones[arm], handBones[arm] };
			int32 nBones = pose.BoneCount();
			std::vector<Matrix4x4> world((size_t)nBones, Matrix4x4::Identity());
			for (int32 b = 0; b < nBones; b++) world[(size_t)b] = pose.GetBoneWorld(b);
			SolveTwoBoneInWorld(pose, world, chain[0], chain[1], chain[2], handInModel.GetPosition(), world[(size_t)chain[1]].GetPosition(), 1.0f);
			Matrix4x4 wanted = handInModel;
			wanted.SetPosition(world[(size_t)chain[2]].GetPosition()); // Out of reach, the hand stays where the solver clamped it
			world[(size_t)chain[2]] = wanted;

			// Parents first. Fingers and other descendants inherit these three corrections unchanged
			for (int32 k = 0; k < 3; k++)
			{
				int32 b = chain[k];
				int32 parent = pose.Parent(b);
				Matrix4x4 local = world[(size_t)b];
				if (parent >= 0 && parent < nBones) local = InvertMatrix(world[(size_t)parent]) * world[(size_t)b];
				Matrix4x4 underlying = pose.GetBoneLocal(b);
				if (fabsf(Determinant(underlying)) > 1.0e-12f) pose.SetIKCorrection(b, InvertMatrix(underlying) * local);
			}
		}

		// Distance between two segments, metres
		static float SegmentSegmentDistance(cr_vec3 p1, cr_vec3 q1, cr_vec3 p2, cr_vec3 q2)
		{
			Vec3 d1 = q1 - p1;
			Vec3 d2 = q2 - p2;
			Vec3 r = p1 - p2;
			float a = Dot(d1, d1);
			float e = Dot(d2, d2);
			float f = Dot(d2, r);
			float s = 0.0f;
			float t = 0.0f;
			if (a <= 1.0e-12f && e <= 1.0e-12f) return Length(r);
			if (a <= 1.0e-12f)
			{
				t = clamp(f / e, 0.0f, 1.0f);
			}
			else
			{
				float c = Dot(d1, r);
				if (e <= 1.0e-12f)
				{
					s = clamp(-c / a, 0.0f, 1.0f);
				}
				else
				{
					float b = Dot(d1, d2);
					float denom = a * e - b * b;
					s = denom > 1.0e-12f ? clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
					t = (b * s + f) / e;
					if (t < 0.0f) { t = 0.0f; s = clamp(-c / a, 0.0f, 1.0f); }
					else if (t > 1.0f) { t = 1.0f; s = clamp((b - c) / a, 0.0f, 1.0f); }
				}
			}
			return Length((p1 + d1 * s) - (p2 + d2 * t));
		}

		// Her forward and left, in model space, from the line between her shoulders. False if the shoulders are unknown
		bool BodyAxesInModel(const Skinning::ISkeletonPose& pose, OUT Vec3& forward, OUT Vec3& left) const
		{
			int32 nBones = pose.BoneCount();
			if (shoulderBones[0] < 0 || shoulderBones[1] < 0 || shoulderBones[0] >= nBones || shoulderBones[1] >= nBones) return false;
			Vec3 across = pose.GetBoneWorld(shoulderBones[0]).GetPosition() - pose.GetBoneWorld(shoulderBones[1]).GetPosition();
			across.z = 0.0f;
			if (!TryNormalize(across, left)) return false;
			forward = Cross(left, Vec3{ 0, 0, 1 });
			return TryNormalize(forward, forward);
		}

		// How far, metres, the deeper of an arm's upper arm and forearm sinks into her torso and pelvis capsules, in model space.
		// Zero or less when the arm is clear. The shoulder sits in the chest capsule, so the upper arm always reads a little inside
		float ArmTorsoPenetration(const Skinning::ISkeletonPose& pose, int32 arm) const
		{
			constexpr float UPPER_ARM_RADIUS = 0.045f; // Metres, as the doll file's upper arm capsule
			constexpr float FOREARM_RADIUS = 0.035f;   // Metres, as the doll file's forearm capsule
			int32 nBones = pose.BoneCount();
			const int32 chain[3] = { shoulderBones[arm], elbowBones[arm], handBones[arm] };
			for (int32 b : chain) if (b < 0 || b >= nBones) return 0.0f;
			Vec3 pts[3] = { pose.GetBoneWorld(chain[0]).GetPosition(), pose.GetBoneWorld(chain[1]).GetPosition(), pose.GetBoneWorld(chain[2]).GetPosition() };
			auto& rigSettings = config.doll.weaponRig;
			float worst = -1.0e3f;
			for (int32 i = 0; i < rigSettings.capsuleCount; i++)
			{
				auto& c = rigSettings.capsules[i];
				auto& cb = capsuleBones[i];
				if (c.part != EBodyPart::Pelvis && c.part != EBodyPart::Torso) continue;
				if (cb.from < 0 || cb.to < 0 || cb.from >= nBones || cb.to >= nBones) continue;
				Vec3 a = pose.GetBoneWorld(cb.from).GetPosition() + c.fromOffset;
				Vec3 z = pose.GetBoneWorld(cb.to).GetPosition() + c.toOffset;
				float upper = c.radius + UPPER_ARM_RADIUS - SegmentSegmentDistance(pts[0], pts[1], a, z);
				float fore = c.radius + FOREARM_RADIUS - SegmentSegmentDistance(pts[1], pts[2], a, z);
				worst = max(worst, max(upper, fore));
			}
			return worst > -1.0e2f ? worst : 0.0f;
		}

		// Moves one gripping arm so its hand takes handInModel, with the elbow bent towards poleInModel, both in model space
		void SolveArmToHandPole(Skinning::ISkeletonPose& pose, int32 arm, cr_m4x4 handInModel, cr_vec3 poleInModel)
		{
			const int32 chain[3] = { shoulderBones[arm], elbowBones[arm], handBones[arm] };
			int32 nBones = pose.BoneCount();
			std::vector<Matrix4x4> world((size_t)nBones, Matrix4x4::Identity());
			for (int32 b = 0; b < nBones; b++) world[(size_t)b] = pose.GetBoneWorld(b);
			SolveTwoBoneInWorld(pose, world, chain[0], chain[1], chain[2], handInModel.GetPosition(), poleInModel, 1.0f);
			Matrix4x4 wanted = handInModel;
			wanted.SetPosition(world[(size_t)chain[2]].GetPosition());
			world[(size_t)chain[2]] = wanted;
			for (int32 k = 0; k < 3; k++)
			{
				int32 b = chain[k];
				int32 parent = pose.Parent(b);
				Matrix4x4 local = world[(size_t)b];
				if (parent >= 0 && parent < nBones) local = InvertMatrix(world[(size_t)parent]) * world[(size_t)b];
				Matrix4x4 underlying = pose.GetBoneLocal(b);
				if (fabsf(Determinant(underlying)) > 1.0e-12f) pose.SetIKCorrection(b, InvertMatrix(underlying) * local);
			}
		}

		// The elbow pole, model space, that bends this arm round the front and outside of her body
		Vec3 FrontElbowPole(const Skinning::ISkeletonPose& pose, int32 arm, cr_vec3 forward, cr_vec3 left) const
		{
			constexpr float POLE_FORWARD = 0.45f; // Metres ahead of the shoulder
			constexpr float POLE_OUTWARD = 0.35f; // Metres out to the arm's own side
			constexpr float POLE_DOWN = 0.20f;    // Metres below the shoulder
			Vec3 shoulder = pose.GetBoneWorld(shoulderBones[arm]).GetPosition();
			Vec3 outward = arm == 0 ? left : left * -1.0f;
			return shoulder + forward * POLE_FORWARD + outward * POLE_OUTWARD - Vec3{ 0, 0, POLE_DOWN };
		}

		// If a gripping arm passes through her torso, bend its elbow round the front, keeping the hand where it is
		void KeepArmOutOfTorso(Skinning::ISkeletonPose& pose, int32 arm, cr_vec3 forward, cr_vec3 left)
		{
			constexpr float UPPER_ARM_NORMAL_OVERLAP = 0.075f; // Metres the upper arm may read inside the chest capsule at the shoulder in a normal guard
			constexpr float FOREARM_TOLERANCE = 0.005f;        // Metres of forearm overlap ignored
			float before = ArmTorsoPenetration(pose, arm);
			if (before <= UPPER_ARM_NORMAL_OVERLAP + FOREARM_TOLERANCE) return;
			Matrix4x4 hand = pose.GetBoneWorld(handBones[arm]);
			SolveArmToHandPole(pose, arm, hand, FrontElbowPole(pose, arm, forward, left));
		}

		// The hand bone transform, model space, that puts this hand's palm point on gripModel with the hand turned as it is now
		Matrix4x4 HandOnGrip(const Skinning::ISkeletonPose& pose, int32 arm, cr_vec3 gripModel) const
		{
			Matrix4x4 hand = pose.GetBoneWorld(handBones[arm]);
			Vec3 endPos = rig ? rig->Limbs().LimbEndFrame(ArmOf((EWeaponHand)arm)).GetPosition() : Vec3{ 0, 0, 0 };
			Vec3 palm{ 0, 0, 0 };
			TransformPosition(hand, endPos, palm);
			hand.SetPosition(hand.GetPosition() + (gripModel - palm));
			return hand;
		}

		// Where this hand's grip is on weaponFrame, in model space
		bool GripInModel(const WeaponSettings& weapon, int32 arm, cr_m4x4 model, OUT Vec3& gripModel) const
		{
			for (int32 j = 0; j < weapon.gripCount; j++)
			{
				if (weapon.grips[j].hand != (EWeaponHand)arm) continue;
				Vec3 inPlacement = WeaponPointAt(weapon, weaponFrame, weapon.grips[j].along);
				TransformPosition(InvertMatrix(model), inPlacement, gripModel);
				return true;
			}
			return false;
		}

		// During the recovery walk and the upright rise, a two handed weapon is held by both hands in front of her, not dragged one handed
		// beside or behind her hip. The weapon keeps its orientation and moves forward until both grips are in front of her chest, then both arms
		// take their grips with the elbows bent round the front
		void HoldTwoHandedGripsDuringRecovery(Skinning::ISkeletonPose& pose, cr_m4x4 model, cr_m4x4 bodyToWorld)
		{
			auto* weapon = HeldWeapon();
			if (!weapon || weapon->gripCount < 2 || isWeaponDropped || !rig) return;
			if (hitRagdollMainHand < 0 || hitRagdollMainHand > 1) return;
			Vec3 forward{ 1, 0, 0 };
			Vec3 left{ 0, 1, 0 };
			if (!BodyAxesInModel(pose, OUT forward, OUT left)) return;

			weaponFrame = InvertMatrix(placement) * weaponWorld;

			constexpr float GRIP_FRONT_CLEARANCE = 0.20f; // Metres ahead of the shoulder midpoint that both grips of a two handed weapon stay during recovery
			Vec3 chest = (pose.GetBoneWorld(shoulderBones[0]).GetPosition() + pose.GetBoneWorld(shoulderBones[1]).GetPosition()) * 0.5f;
			float shift = 0.0f;
			int32 grips = 0;
			for (int32 i = 0; i < 2; i++)
			{
				Vec3 g{ 0, 0, 0 };
				if (!GripInModel(*weapon, i, model, OUT g)) continue;
				grips++;
				shift = max(shift, GRIP_FRONT_CLEARANCE - Dot(g - chest, forward));
			}
			if (grips < 2) return;

			if (shift > 0.0f)
			{
				Vec3 shiftPlacement{ 0, 0, 0 };
				TransformDirection(model, forward * shift, shiftPlacement);
				weaponFrame.SetPosition(weaponFrame.GetPosition() + shiftPlacement);
				weaponWorld = placement * weaponFrame;
				if (auto weaponBody = API::ForIBodyComponent::Get(weaponId)) weaponBody->SetModelMatrix(weaponWorld);
			}

			for (int32 i = 0; i < 2; i++)
			{
				Vec3 g{ 0, 0, 0 };
				if (!GripInModel(*weapon, i, model, OUT g)) continue;
				if (shoulderBones[i] < 0 || elbowBones[i] < 0 || handBones[i] < 0) continue;
				Matrix4x4 wanted = HandOnGrip(pose, i, g);
				SolveArmToHandPole(pose, i, wanted, FrontElbowPole(pose, i, forward, left));
				isOnGrip[i] = true;
			}
			// Keep the drag relative to the main hand where it now holds the weapon, so the next frame starts from here
			Matrix4x4 mainHandWorld = bodyToWorld * pose.GetBoneWorld(handBones[hitRagdollMainHand]);
			hitRagdollWeaponLocal = InvertMatrix(mainHandWorld) * weaponWorld;
		}



		// Horizontal bind distance, metres, from spine_05 to this breast's pec bone. Bulk moves the pec bone out, so this scales the breast
		float BreastScale(const Skinning::ISkeletonPose& pose, int32 breast) const
		{
			if (breast < 0 || breast > 1 || pecBones[breast] < 0 || bustSpineBone < 0) return 0.0f;
			if (pecBones[breast] >= pose.BoneCount() || bustSpineBone >= pose.BoneCount()) return 0.0f;
			Vec3 pec = pose.BindOrigin(pecBones[breast]);
			Vec3 spine = pose.BindOrigin(bustSpineBone);
			float dx = pec.x - spine.x;
			float dy = pec.y - spine.y;
			return sqrtf(dx * dx + dy * dy);
		}

		// How far, metres, a point is inside the breast box about the pec bone, in her forward, outward and up axes.
		// The box is the unmorphed MarySue breast, measured from vertices weighted to the pec bone, scaled by BreastScale.
		// Zero when the point is outside
		float PointBustDepth(cr_vec3 p, cr_vec3 pec, int32 breast, float scale, cr_vec3 forward, cr_vec3 left) const
		{
			constexpr float FRONT = 0.157f; // Forward of the pec bone, as a fraction of BreastScale. The pec bone sits near the front of the breast
			constexpr float BACK = 0.506f;
			constexpr float OUTER = 0.202f;
			constexpr float INNER = 0.513f;
			constexpr float UP = 0.466f;
			constexpr float DOWN = 0.533f;
			if (scale < 0.04f) return 0.0f;
			Vec3 v = p - pec;
			float f = Dot(v, forward);
			float l = Dot(v, left);
			float u = v.z;
			float outward = breast == 1 ? -l : l;
			float fmin = -BACK * scale;
			float fmax = FRONT * scale;
			float omin = -OUTER * scale;
			float omax = INNER * scale;
			float umin = -DOWN * scale;
			float umax = UP * scale;
			if (f < fmin || f > fmax || outward < omin || outward > omax || u < umin || u > umax) return 0.0f;
			return min(min(f - fmin, fmax - f), min(min(outward - omin, omax - outward), min(u - umin, umax - u)));
		}

		// Deepest amount, metres, that this arm's forearm or hand bone is inside either breast. The upper arm is left out: it passes beside the chest in a normal guard.
		// A shallow overlap, under the clearance below, is the forearm resting against the breast in an unmorphed guard
		float ArmBustPenetration(const Skinning::ISkeletonPose& pose, int32 arm, cr_vec3 forward, cr_vec3 left) const
		{
			int32 nBones = pose.BoneCount();
			if (elbowBones[arm] < 0 || handBones[arm] < 0 || elbowBones[arm] >= nBones || handBones[arm] >= nBones) return 0.0f;
			Vec3 elbow = pose.GetBoneWorld(elbowBones[arm]).GetPosition();
			Vec3 hand = pose.GetBoneWorld(handBones[arm]).GetPosition();
			float worst = 0.0f;
			for (int32 breast = 0; breast < 2; breast++)
			{
				if (pecBones[breast] < 0 || pecBones[breast] >= nBones) continue;
				float scale = BreastScale(pose, breast);
				Vec3 pec = pose.GetBoneWorld(pecBones[breast]).GetPosition();
				for (int32 k = 0; k <= 8; k++)
				{
					float s = (float)k / 8.0f;
					Vec3 p = elbow + (hand - elbow) * s;
					worst = max(worst, PointBustDepth(p, pec, breast, scale, forward, left));
				}
			}
			return worst;
		}

		// Elbow pole, model space, out to the arm's own side and a little forward, so the forearm swings off the breast
		Vec3 BustElbowPole(const Skinning::ISkeletonPose& pose, int32 arm, cr_vec3 forward, cr_vec3 left, float outwardScale) const
		{
			Vec3 shoulder = pose.GetBoneWorld(shoulderBones[arm]).GetPosition();
			Vec3 outward = arm == 0 ? left : left * -1.0f;
			return shoulder + forward * 0.28f + outward * (0.55f * outwardScale) - Vec3{ 0, 0, 0.12f };
		}

		// Moves a free hand forward and out, away from the breasts. Gripping hands are not passed here
		void PushFreeHandOutOfBust(Skinning::ISkeletonPose& pose, int32 arm, cr_vec3 forward, cr_vec3 left, float depth)
		{
			if (handBones[arm] < 0 || handBones[arm] >= pose.BoneCount()) return;
			Matrix4x4 hand = pose.GetBoneWorld(handBones[arm]);
			Vec3 outward = arm == 0 ? left : left * -1.0f;
			float push = depth + 0.012f;
			hand.SetPosition(hand.GetPosition() + forward * push + outward * (0.45f * push));
			SolveArmToHandPole(pose, arm, hand, BustElbowPole(pose, arm, forward, left, 1.0f));
		}

		// Distance, metres, from a point to this breast's box, in her forward, outward and up axes. Negative when the point is inside, and then it is minus the depth
		float PointBustGap(cr_vec3 p, cr_vec3 pec, int32 breast, float scale, cr_vec3 forward, cr_vec3 left) const
		{
			constexpr float FRONT = 0.157f; // As PointBustDepth: the unmorphed MarySue breast box about the pec bone, as fractions of BreastScale
			constexpr float BACK = 0.506f;
			constexpr float OUTER = 0.202f;
			constexpr float INNER = 0.513f;
			constexpr float UP = 0.466f;
			constexpr float DOWN = 0.533f;
			if (scale < 0.04f) return 1.0e3f;
			Vec3 v = p - pec;
			float f = Dot(v, forward);
			float outward = breast == 1 ? -Dot(v, left) : Dot(v, left);
			float u = v.z;
			float lo[3] = { -BACK * scale, -OUTER * scale, -DOWN * scale };
			float hi[3] = { FRONT * scale, INNER * scale, UP * scale };
			float c[3] = { f, outward, u };
			float d2 = 0.0f;
			bool inside = true;
			for (int32 k = 0; k < 3; k++)
			{
				if (c[k] < lo[k]) { d2 += (lo[k] - c[k]) * (lo[k] - c[k]); inside = false; }
				else if (c[k] > hi[k]) { d2 += (c[k] - hi[k]) * (c[k] - hi[k]); inside = false; }
			}
			if (!inside) return sqrtf(d2);
			float depth = 1.0e3f;
			for (int32 k = 0; k < 3; k++) depth = min(depth, min(c[k] - lo[k], hi[k] - c[k]));
			return -depth;
		}

		// How far, metres, this arm's upper arm flesh is inside either breast: its flesh radius less the gap from the shoulder-to-elbow bone to the breast box.
		// Zero or less when the flesh is clear. The shoulder end is left out, as the shoulder always sits beside the chest
		float UpperArmBustPenetration(const Skinning::ISkeletonPose& pose, cr_vec3 shoulder, cr_vec3 elbow, cr_vec3 forward, cr_vec3 left) const
		{
			constexpr float UPPER_ARM_FLESH_RADIUS = 0.052f; // Metres, the median radius of MarySue's upper arm about its bone, measured from her mesh
			constexpr int32 SAMPLES = 10;                    // Samples along the upper arm, from a tenth of the way down to the elbow
			int32 nBones = pose.BoneCount();
			float worst = -1.0e3f;
			for (int32 breast = 0; breast < 2; breast++)
			{
				if (pecBones[breast] < 0 || pecBones[breast] >= nBones) continue;
				float scale = BreastScale(pose, breast);
				Vec3 pec = pose.GetBoneWorld(pecBones[breast]).GetPosition();
				for (int32 k = 1; k <= SAMPLES; k++)
				{
					float t = (float)k / (float)SAMPLES;
					Vec3 p = shoulder + (elbow - shoulder) * t;
					worst = max(worst, UPPER_ARM_FLESH_RADIUS - PointBustGap(p, pec, breast, scale, forward, left));
				}
			}
			return worst;
		}

		// How far, metres, this arm's upper arm bone is inside either breast box, the depth PointBustDepth gives. Zero when it is outside
		float UpperArmBoneBustDepth(const Skinning::ISkeletonPose& pose, cr_vec3 shoulder, cr_vec3 elbow, cr_vec3 forward, cr_vec3 left) const
		{
			constexpr int32 SAMPLES = 10;
			int32 nBones = pose.BoneCount();
			float worst = 0.0f;
			for (int32 breast = 0; breast < 2; breast++)
			{
				if (pecBones[breast] < 0 || pecBones[breast] >= nBones) continue;
				float scale = BreastScale(pose, breast);
				Vec3 pec = pose.GetBoneWorld(pecBones[breast]).GetPosition();
				for (int32 k = 1; k <= SAMPLES; k++)
				{
					float t = (float)k / (float)SAMPLES;
					worst = max(worst, PointBustDepth(shoulder + (elbow - shoulder) * t, pec, breast, scale, forward, left));
				}
			}
			return worst;
		}

		// Turns a direction about a unit axis by an angle, radians
		static Vec3 RotateAboutAxis(cr_vec3 v, cr_vec3 axis, float angle)
		{
			return v * cosf(angle) + Cross(axis, v) * sinf(angle) + axis * (Dot(axis, v) * (1.0f - cosf(angle)));
		}

		// SolveArmToHandPole without allocating: the scratch buffer is kept between calls
		void SolveArmToHandPoleNoAlloc(Skinning::ISkeletonPose& pose, int32 arm, cr_m4x4 handInModel, cr_vec3 poleInModel)
		{
			const int32 chain[3] = { shoulderBones[arm], elbowBones[arm], handBones[arm] };
			int32 nBones = pose.BoneCount();
			if ((int32)bustSolveWorld.size() != nBones) bustSolveWorld.assign((size_t)nBones, Matrix4x4::Identity());
			for (int32 b = 0; b < nBones; b++) bustSolveWorld[(size_t)b] = pose.GetBoneWorld(b);
			SolveTwoBoneInWorld(pose, bustSolveWorld, chain[0], chain[1], chain[2], handInModel.GetPosition(), poleInModel, 1.0f);
			Matrix4x4 wanted = handInModel;
			wanted.SetPosition(bustSolveWorld[(size_t)chain[2]].GetPosition());
			bustSolveWorld[(size_t)chain[2]] = wanted;
			for (int32 k = 0; k < 3; k++)
			{
				int32 b = chain[k];
				int32 parent = pose.Parent(b);
				Matrix4x4 local = bustSolveWorld[(size_t)b];
				if (parent >= 0 && parent < nBones) local = InvertMatrix(bustSolveWorld[(size_t)parent]) * bustSolveWorld[(size_t)b];
				Matrix4x4 underlying = pose.GetBoneLocal(b);
				if (fabsf(Determinant(underlying)) > 1.0e-12f) pose.SetIKCorrection(b, InvertMatrix(underlying) * local);
			}
		}

		// Swings the elbow of one arm outward about the shoulder-to-hand line, keeping the hand where it is, so the upper arm leaves her breast.
		// The flare is eased in and out over frames, and bounded. If no angle within the bound clears the breast, the best angle within it is taken
		void FlareElbowOutOfBust(Skinning::ISkeletonPose& pose, int32 arm, cr_vec3 forward, cr_vec3 left)
		{
			constexpr float ALLOWED_OVERLAP = 0.015f;      // Metres of upper arm flesh inside a breast left alone, so light contact is not fought
			constexpr float MAX_FLARE = 1.2217f;           // Radians, 70 degrees: the furthest the elbow is swung outward
			constexpr int32 FLARE_STEPS = 7;               // Trial angles from none to the bound
			constexpr float FLARE_RATE = 8.0f;             // Per second: how quickly the applied flare follows the wanted flare
			constexpr float OUTWARD_PROBE = 0.0873f;       // Radians, 5 degrees, used to find which way round the arm is outward
			const Vec3 zero{ 0.0f, 0.0f, 0.0f };
			Vec3 shoulder = pose.GetBoneWorld(shoulderBones[arm]).GetPosition();
			Vec3 elbow = pose.GetBoneWorld(elbowBones[arm]).GetPosition();
			Vec3 hand = pose.GetBoneWorld(handBones[arm]).GetPosition();
			Vec3 axis = NormalizeOr(hand - shoulder, zero);
			Vec3 radial = elbow - shoulder;
			radial = radial - axis * Dot(radial, axis);
			float wanted = 0.0f;
			if (LengthSq(axis) > 0.5f && LengthSq(radial) > 1.0e-6f)
			{
				radial = NormalizeOr(radial, zero);
				Vec3 outward = arm == 0 ? left : left * -1.0f;
				Vec3 probe = RotateAboutAxis(radial, axis, OUTWARD_PROBE);
				float sign = Dot(probe - radial, outward) >= 0.0f ? 1.0f : -1.0f;
				float bestPen = 1.0e3f;
				for (int32 k = 0; k <= FLARE_STEPS; k++)
				{
					float angle = MAX_FLARE * (float)k / (float)FLARE_STEPS;
					Vec3 trial = shoulder + RotateAboutAxis(elbow - shoulder, axis, sign * angle);
					float pen = UpperArmBustPenetration(pose, shoulder, trial, forward, left);
					if (pen < bestPen - 1.0e-4f)
					{
						bestPen = pen;
						wanted = angle;
					}
					if (pen <= ALLOWED_OVERLAP) break;
				}
			}
			float applied = bustFlare[arm];
			if (bustPoseDt > 0.0f)
			{
				float fraction = Maths::Smoothing::GetEaseFraction(FLARE_RATE, bustPoseDt);
				applied += (wanted - applied) * fraction;
				if (fabsf(applied) < 1.0e-4f) applied = 0.0f;
				bustFlare[arm] = applied;
			}
			poseLogBustFlare[arm] = applied;
			if (applied > 1.0e-4f && LengthSq(axis) > 0.5f && LengthSq(radial) > 0.5f)
			{
				Vec3 outward = arm == 0 ? left : left * -1.0f;
				Vec3 probe = RotateAboutAxis(radial, axis, OUTWARD_PROBE);
				float sign = Dot(probe - radial, outward) >= 0.0f ? 1.0f : -1.0f;
				Vec3 pole = (shoulder + hand) * 0.5f + RotateAboutAxis(radial, axis, sign * applied) * 0.3f;
				Matrix4x4 handWorld = pose.GetBoneWorld(handBones[arm]);
				SolveArmToHandPoleNoAlloc(pose, arm, handWorld, pole);
			}
		}

		// Keeps both forearms and hands out of her morphed breasts. A gripping hand stays on the weapon: only the elbow is bent outward.
		// A free hand is moved forward and out. Runs on the drawn pose, so a blend that cuts through the bust is corrected too
		void KeepArmsOutOfBust(Skinning::ISkeletonPose& pose)
		{
			if (isHitRagdoll) return;
			if (pecBones[0] < 0 && pecBones[1] < 0) return;
			Vec3 forward{ 1, 0, 0 };
			Vec3 left{ 0, 1, 0 };
			if (!BodyAxesInModel(pose, OUT forward, OUT left)) return;
			auto* weapon = HeldWeapon();
			constexpr float CLEAR = 0.018f; // Metres of forearm bone inside the breast box left alone, the contact of an unmorphed guard
			// The upper arm is flared only when its bone is inside a breast box by more than this. In ordinary guards the upper arm bone passes
			// beside or just inside the top of the breast box, by up to about 1.3 cm, while its flesh lies against the breast
			constexpr float UPPER_BONE_CLEAR = 0.015f; // Metres of upper arm bone inside the breast box left alone
			for (int32 arm = 0; arm < 2; arm++)
			{
				if (shoulderBones[arm] < 0 || elbowBones[arm] < 0 || handBones[arm] < 0) continue;
				Vec3 shoulderNow = pose.GetBoneWorld(shoulderBones[arm]).GetPosition();
				Vec3 elbowNow = pose.GetBoneWorld(elbowBones[arm]).GetPosition();
				poseLogBustPenUpper[arm] = UpperArmBustPenetration(pose, shoulderNow, elbowNow, forward, left);
				float before = ArmBustPenetration(pose, arm, forward, left);
				poseLogBustPenFore[arm] = before;
				if (before > CLEAR)
				{
				bool gripping = weapon && IsGrippingArm(pose, *weapon, arm);
				if (!gripping) PushFreeHandOutOfBust(pose, arm, forward, left, before);
				for (int32 pass = 0; pass < 3; pass++)
				{
					float now = ArmBustPenetration(pose, arm, forward, left);
					if (now <= CLEAR) break;
					Matrix4x4 hand = pose.GetBoneWorld(handBones[arm]);
					SolveArmToHandPole(pose, arm, hand, BustElbowPole(pose, arm, forward, left, 1.0f + 0.45f * (float)pass));
					if (!gripping && ArmBustPenetration(pose, arm, forward, left) > CLEAR)
					{
						Vec3 outward = arm == 0 ? left : left * -1.0f;
						hand = pose.GetBoneWorld(handBones[arm]);
						hand.SetPosition(hand.GetPosition() + forward * 0.025f + outward * 0.035f);
						SolveArmToHandPole(pose, arm, hand, BustElbowPole(pose, arm, forward, left, 1.4f + 0.4f * (float)pass));
					}
				}
				}

				// Then swing the elbow outward if the upper arm bone goes into a breast, keeping the hand where the forearm correction left it
				shoulderNow = pose.GetBoneWorld(shoulderBones[arm]).GetPosition();
				elbowNow = pose.GetBoneWorld(elbowBones[arm]).GetPosition();
				if (bustFlareApplied[arm])
				{
					// Already flared in this pose: keep that flare and report it
					poseLogBustFlare[arm] = bustFlare[arm];
				}
				else if (UpperArmBoneBustDepth(pose, shoulderNow, elbowNow, forward, left) > UPPER_BONE_CLEAR || bustFlare[arm] > 0.0f)
				{
					FlareElbowOutOfBust(pose, arm, forward, left);
					bustFlareApplied[arm] = true;
				}
				else
				{
					poseLogBustFlare[arm] = 0.0f;
				}
				shoulderNow = pose.GetBoneWorld(shoulderBones[arm]).GetPosition();
				elbowNow = pose.GetBoneWorld(elbowBones[arm]).GetPosition();
				poseLogBustPenUpperAfter[arm] = UpperArmBustPenetration(pose, shoulderNow, elbowNow, forward, left);
				if (poseLogHandTargetValid[arm])
				{
					Vec3 handNow = pose.GetBoneWorld(handBones[arm]).GetPosition();
					poseLogElbowPole[arm] = ArmPoleDirection(shoulderNow, handNow, elbowNow);
				}
			}
		}

		// After a recovery blend, bend any gripping arm that passes through her torso round the front, keeping its hand on the weapon
		void KeepGrippingArmsOutOfTorso(Skinning::ISkeletonPose& pose)
		{
			auto* weapon = HeldWeapon();
			if (!weapon) return;
			Vec3 forward{ 1, 0, 0 };
			Vec3 left{ 0, 1, 0 };
			if (!BodyAxesInModel(pose, OUT forward, OUT left)) return;
			for (int32 i = 0; i < 2; i++)
			{
				if (!IsGrippingArm(pose, *weapon, i)) continue;
				KeepArmOutOfTorso(pose, i, forward, left);
			}
		}

		// Keeps each gripping hand on the drawn weapon during a handoff blend. The hand's transform in weapon space eases from its transform
		// relative to the captured weapon into its transform relative to this frame's weapon in the unblended solve.
		// model and solvedWorld describe the body in placement space and the pose in model space before the blend.
		void HoldGripsThroughBlend(Skinning::ISkeletonPose& pose, cr_m4x4 model, const std::vector<Matrix4x4>& solvedWorld)
		{
			auto* weapon = HeldWeapon();
			if (!weapon || solvedWorld.empty()) return;
			if (ragdollRecoverWeight <= 1.0e-4f || ragdollRecoverFrom.empty()) return;
			int32 nBones = min(pose.BoneCount(), (int32)ragdollRecoverFrom.size());
			if ((int32)solvedWorld.size() < pose.BoneCount()) return;

			float t = 1.0f - Maths::SmoothStep01(ragdollRecoverWeight); // 0 at the captured pose, 1 when the blend has finished
			Matrix4x4 drawnWeapon = placement * weaponFrame;
			Matrix4x4 bodyToWorld = placement * model;
			Matrix4x4 toPose = InvertMatrix(bodyToWorld);

			for (int32 i = 0; i < 2; i++)
			{
				if (!IsGrippingArm(pose, *weapon, i)) continue;
				int32 hand = handBones[i];
				if (hand >= nBones) continue;
				Matrix4x4 rel1 = InvertMatrix(drawnWeapon) * bodyToWorld * solvedWorld[(size_t)hand];
				Matrix4x4 wanted = Matrix4x4::Identity();
				if (hasRagdollCaptureWeapon && ragdollCaptureWasOnGrip[i])
				{
					// Hand held the weapon at capture: keep it on the weapon in weapon space throughout the blend
					Matrix4x4 rel0 = InvertMatrix(ragdollCaptureWeaponWorld) * ragdollCaptureModelToWorld * ragdollRecoverFrom[(size_t)hand];
					wanted = toPose * drawnWeapon * BlendRigid(rel0, rel1, t);
				}
				else
				{
					// Off-hand that was free at capture, from an older recovery: take it to its grip round the front of her body, not across behind her
					Vec3 forward{ 1, 0, 0 };
					Vec3 left{ 0, 1, 0 };
					Vec3 grip{ 0, 0, 0 };
					if (!BodyAxesInModel(pose, OUT forward, OUT left) || !GripInModel(*weapon, i, model, OUT grip)) continue;
					Matrix4x4 capturedToModel = InvertMatrix(ragdollRecoverStartBodyToWorld) * ragdollCaptureModelToWorld;
					Vec3 start = (capturedToModel * ragdollRecoverFrom[(size_t)hand]).GetPosition();
					Vec3 chest = (pose.GetBoneWorld(shoulderBones[0]).GetPosition() + pose.GetBoneWorld(shoulderBones[1]).GetPosition()) * 0.5f;
					constexpr float WAYPOINT_FRONT = 0.30f;   // Metres ahead of the shoulder midpoint of the point the free hand passes in front of her chest
					constexpr float WAYPOINT_OUTWARD = 0.10f; // Metres to the hand's own side of that point
					Vec3 outward = i == 0 ? left : left * -1.0f;
					Vec3 waypoint = chest + forward * WAYPOINT_FRONT + outward * WAYPOINT_OUTWARD;
					Vec3 target = t < 0.5f ? Lerp(start, waypoint, Maths::SmoothStep01(t / 0.5f)) : Lerp(waypoint, grip, Maths::SmoothStep01((t - 0.5f) / 0.5f));
					wanted = HandOnGrip(pose, i, target);
					SolveArmToHandPole(pose, i, wanted, FrontElbowPole(pose, i, forward, left));
					continue;
				}
				SolveArmToHand(pose, i, wanted);
			}
		}

		// Final grip invariant shared by every upright armed pose path: every hand meant to hold the weapon ends with its palm on the shaft.
		// If an arm cannot reach its grip on weaponFrame (e.g. after blend or opponent push-out), weaponFrame moves to the hands and for a
		// two-handed weapon fits directly through both palms, so the grip always wins over a gap. Returns true if pose or weaponFrame changed.
		bool EnforceWeaponGrips(Skinning::ISkeletonPose& pose, cr_m4x4 model)
		{
			auto* weapon = HeldWeapon();
			if (!weapon || !rig || isDead || isWeaponDropped || isHitRagdoll || isRagdollWalking || isRagdollRising) return false;

			int32 arms[2] = { -1, -1 };
			float alongs[2] = { 0.0f, 0.0f };
			Vec3 endPos[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
			int32 count = 0;

			for (int32 i = 0; i < 2; i++)
			{
				if (!IsGrippingArm(pose, *weapon, i)) continue;
				if (!config.doll.weaponRig.hands[i].isDefined) continue;
				// Exempt an off-hand that was deliberately released during ragdoll drag while it eases back onto the grip
				if (ragdollRecoverWeight > 1.0e-4f && !ragdollRecoverFrom.empty() && !ragdollCaptureWasOnGrip[i]) continue;
				const WeaponGrip* grip = nullptr;
				for (int32 j = 0; j < weapon->gripCount; j++)
				{
					if (weapon->grips[j].hand == (EWeaponHand)i) grip = &weapon->grips[j];
				}
				if (!grip) continue;
				arms[count] = i;
				alongs[count] = grip->along;
				endPos[count] = rig->Limbs().LimbEndFrame(ArmOf((EWeaponHand)i)).GetPosition();
				count++;
			}
			if (count <= 0) return false;

			constexpr float GRIP_SEAT_TOLERANCE = 0.002f; // Metres of palm-to-grip error below which the hand is already seated
			float maxErr = 0.0f;
			for (int32 k = 0; k < count; k++)
			{
				Matrix4x4 handInPlacement = model * pose.GetBoneWorld(handBones[arms[k]]);
				Vec3 palmNow{ 0, 0, 0 };
				TransformPosition(handInPlacement, endPos[k], palmNow);
				maxErr = max(maxErr, Length(palmNow - WeaponPointAt(*weapon, weaponFrame, alongs[k])));
			}
			if (maxErr <= GRIP_SEAT_TOLERANCE) return false;
			poseLogGripClamp = true;

			// First bring weaponFrame within pure arm reach of the current shoulders (no collision push-back: grip wins)
			Matrix4x4 oldWeaponFrame = weaponFrame;
			if (count == 1)
			{
				IK::LimbMeasure m = rig->Limbs().MeasureLimb(pose, model, ArmOf((EWeaponHand)arms[0]));
				if (m.length > 0.0f)
				{
					Vec3 gripPos = WeaponPointAt(*weapon, weaponFrame, alongs[0]);
					Vec3 delta = gripPos - m.rootWorld;
					float dist = Length(delta);
					float maxReach = REACH_FRACTION * m.length;
					if (dist > maxReach && dist > 1.0e-5f)
					{
						weaponFrame.SetPosition(weaponFrame.GetPosition() + (m.rootWorld + delta * (maxReach / dist)) - gripPos);
					}
				}
			}
			else
			{
				IK::LimbMeasure m0 = rig->Limbs().MeasureLimb(pose, model, ArmOf((EWeaponHand)arms[0]));
				IK::LimbMeasure m1 = rig->Limbs().MeasureLimb(pose, model, ArmOf((EWeaponHand)arms[1]));
				if (m0.length > 0.0f && m1.length > 0.0f)
				{
					Maths::Kinematics::TwoPointReachProblem problem;
					problem.centreA = m0.rootWorld;
					problem.radiusA = REACH_FRACTION * m0.length;
					problem.centreB = m1.rootWorld;
					problem.radiusB = REACH_FRACTION * m1.length;
					problem.pointA = WeaponPointAt(*weapon, weaponFrame, alongs[0]);
					problem.pointB = WeaponPointAt(*weapon, weaponFrame, alongs[1]);
					problem.passes = 8;
					bool isOut = Maths::Kinematics::GetDistanceOutsideBall(problem.pointA, problem.centreA, problem.radiusA) > 1.0e-5f
						|| Maths::Kinematics::GetDistanceOutsideBall(problem.pointB, problem.centreB, problem.radiusB) > 1.0e-5f;
					if (isOut)
					{
						Maths::Kinematics::RigidMotion motion = Maths::Kinematics::SolveTwoPointReach(problem);
						Maths::Kinematics::ApplyRigidMotion(motion, weaponFrame);
					}
				}
			}

			// Solve each gripping arm so its palm lands on its grip point on weaponFrame
			Matrix4x4 frameDelta = weaponFrame * InvertMatrix(oldWeaponFrame);
			Matrix4x4 toPose = InvertMatrix(model);
			for (int32 k = 0; k < count; k++)
			{
				Matrix4x4 handNow = model * pose.GetBoneWorld(handBones[arms[k]]);
				Matrix4x4 wanted = frameDelta * handNow;
				Vec3 palmOffset{ 0, 0, 0 };
				TransformDirection(wanted, endPos[k], palmOffset);
				wanted.SetPosition(WeaponPointAt(*weapon, weaponFrame, alongs[k]) - palmOffset);
				SolveArmToHand(pose, arms[k], toPose * wanted);
			}

			// Guarantee zero perpendicular gap: if any arm still clamped short of its grip, fit weaponFrame directly to the solved palms
			Vec3 palmAfter[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
			float residual = 0.0f;
			for (int32 k = 0; k < count; k++)
			{
				TransformPosition(model * pose.GetBoneWorld(handBones[arms[k]]), endPos[k], palmAfter[k]);
				residual = max(residual, Length(palmAfter[k] - WeaponPointAt(*weapon, weaponFrame, alongs[k])));
			}

			constexpr float FIT_TOLERANCE = 0.001f; // Metres of residual palm-to-grip error above which the weapon fits to the palms
			if (residual > FIT_TOLERANCE)
			{
				if (count == 1)
				{
					Vec3 gripPos = WeaponPointAt(*weapon, weaponFrame, alongs[0]);
					weaponFrame.SetPosition(weaponFrame.GetPosition() + (palmAfter[0] - gripPos));
				}
				else
				{
					float alongSpan = alongs[1] - alongs[0];
					Vec3 oldZ = NormalizeOr(Maths::GetColumn(weaponFrame, 2), Vec3{ 0, 0, 1 });
					Vec3 newZ = oldZ;
					Vec3 span = (palmAfter[1] - palmAfter[0]) * (alongSpan >= 0.0f ? 1.0f : -1.0f);
					if (Length(span) > 0.02f) newZ = Normalize(span);

					Vec3 oldX = Maths::GetColumn(weaponFrame, 0);
					Vec3 newX = oldX - newZ * Dot(oldX, newZ);
					if (!TryNormalize(newX, newX))
					{
						Vec3 fallback = fabsf(newZ.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
						newX = NormalizeOr(fallback - newZ * Dot(fallback, newZ), Vec3{ 1, 0, 0 });
					}
					Vec3 newY = Cross(newZ, newX);

					float midAlong = 0.5f * (alongs[0] + alongs[1]);
					float holdAlong = WeaponHoldAlong(*weapon);
					Vec3 midPalm = (palmAfter[0] + palmAfter[1]) * 0.5f;
					Vec3 newHold = midPalm + newZ * (holdAlong - midAlong);
					weaponFrame = Maths::FrameFromAxes(newX, newY, newZ, newHold);
				}
			}
			return true;
		}

		// Moves the gripping arms with the weapon after weaponFrame was adjusted in Sport mode, so the rendered frame never shows weapon penetration.
		// previousWeaponFrame is the frame this frame's pose was made with, in placement space like weaponFrame.
		// The legs, hips, root and spine stay as this frame's pose path left them, including a strafe walk and a handoff blend: re-posing the guard here
		// discarded those, and the hips and feet jumped for the frames the weapon was held out.
		// An unarmed fighter's caller has just returned her to guard, so she is posed into the guard.
		void ReposeAfterWeaponAdjust(cr_m4x4 previousWeaponFrame)
		{
			auto* pose = BodyPose();
			auto* weapon = HeldWeapon();
			if (!pose || !rig) return;
			poseLogStrikeRepose = true;
			poseLogPath = (int32)ECombatPosePath::StrikeRepose;

			if (!weapon)
			{
				pose->ClearIKCorrections();
				poseLogIKClearCount++;
				PoseBody(0.0f, lastModel, false);
				SolveGrasps(*pose, lastModel, weapon);
				if (IsUnarmed())
				{
					AlignUnarmedWrists(*pose, lastModel);
					SolveUnarmedFists(*pose, lastModel);
					LimitUnarmedFingerBend(*pose);
				}
			}
			else
			{
				// The drawn body, in placement space: recovery and ragdoll paths need not draw her at lastModel
				Matrix4x4 drawnBody = placement * lastModel;
				if (auto drawn = API::ForIBodyComponent::Get(bodyId)) drawnBody = drawn->Model();
				Matrix4x4 model = InvertMatrix(placement) * drawnBody;
				Matrix4x4 delta = weaponFrame * InvertMatrix(previousWeaponFrame);

				constexpr float SAME_WEAPON_MATRIX_TOLERANCE = 1.0e-6f; // Matrix element difference below which the weapon counts as unmoved
				const Vec4 rows[4] = { delta.row0, delta.row1, delta.row2, delta.row3 };
				bool moved = false;
				for (int32 r = 0; r < 4; r++)
				{
					const float v[4] = { rows[r].x, rows[r].y, rows[r].z, rows[r].w };
					for (int32 c = 0; c < 4; c++)
					{
						if (fabsf(v[c] - (r == c ? 1.0f : 0.0f)) > SAME_WEAPON_MATRIX_TOLERANCE) moved = true;
					}
				}

				if (moved)
				{
					Matrix4x4 toPose = InvertMatrix(model);
					for (int32 i = 0; i < 2; i++)
					{
						if (!IsGrippingArm(*pose, *weapon, i)) continue; // A free hand or a shield hand stays as it was posed
						// Carry the whole hand with the weapon, so the wrist keeps its offset from the shaft and its turn about it
						Matrix4x4 handNow = model * pose->GetBoneWorld(handBones[i]);
						Matrix4x4 wanted = toPose * delta * handNow;
						SolveArmToHand(*pose, i, wanted);
					}
				}
				if (EnforceWeaponGrips(*pose, model))
				{
					SolveGrasps(*pose, model, weapon);
					weaponPose.hold = weaponFrame.GetPosition() - lastCarry;
					Matrix4x4::GetRotationQuat(weaponFrame, weaponPose.rotation);
					simulatedFrame = weaponFrame;
					lastIntention = weaponFrame;
				}
			}
			{
				Matrix4x4 drawnBody = placement * lastModel;
				if (auto drawn = API::ForIBodyComponent::Get(bodyId)) drawnBody = drawn->Model();
				SpreadDrawnWeaponJump(weaponWorldDt, InvertMatrix(placement) * drawnBody);
			}
			KeepArmsOutOfBust(*pose);

			if (eyeAppendage == -1) AimEyes(*pose, lastModel, 0.0f);

			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			if (skeleton) skeleton->MarkPaletteStale();

			Matrix4x4 bodyToWorld = placement * lastModel;
			if (auto body = API::ForIBodyComponent::Get(bodyId))
			{
				if (weapon) bodyToWorld = body->Model(); // Keep the body where this frame's pose path drew it
				else
				{
					LogWeaponRepose(body->Model().GetPosition(), bodyToWorld);
					body->SetModelMatrix(bodyToWorld);
				}
			}

			for (int32 i = 0; i < appendageEntityCount; i++)
			{
				auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
				if (appendage) appendage->SetModelMatrix(bodyToWorld);
				auto appendageSkeleton = API::ForISkeletonComponent::Get(appendageIds[i]);
				auto* appendagePose = appendageSkeleton ? appendageSkeleton->DollPose() : nullptr;
				if (appendagePose && !appendageMaps[i].empty())
				{
					appendagePose->ClearIKCorrections();
					IK::FollowLeaderPose(*pose, *appendagePose, ArrayInternal<int32>{ appendageMaps[i].data(), appendageMaps[i].size() });
					if (eyeAppendage == i) AimEyes(*appendagePose, lastModel, 0.0f);
					appendageSkeleton->MarkPaletteStale();
				}
			}

			auto weaponBody = API::ForIBodyComponent::Get(weaponId);
			if (weaponBody) weaponBody->SetModelMatrix(placement * weaponFrame);

			UpdateCapsules(*pose, lastModel);
			if (showVolumes)
			{
				BuildVolumesMesh();
				auto volumesBody = API::ForIBodyComponent::Get(volumesId);
				if (volumesBody) volumesBody->SetModelMatrix(placement);
			}

			dollTarget->Update(*pose, bodyToWorld);
			posedBodyToWorld = bodyToWorld;
			weaponWorld = placement * weaponFrame;
			UpdateDresser(0.0f);
		}

		// Sport mode pre-render penetration solver: pushes/rotates attacker's weaponFrame cleanly outside all of defender's body capsules
		// and immediately re-poses the attacker's arms via 2-bone IK before rendering
		static void ResolveWeaponAgainstOpponent(WeaponStage& attacker, const WeaponStage& defender)
		{
			auto* weapon = attacker.HeldWeapon();
			if (!weapon || defender.capsuleCount <= 0) return;
			const Matrix4x4 previousWeaponFrame = attacker.weaponFrame; // The frame the current pose holds, before this push-out

			Matrix4x4 defenderToAttacker = InvertMatrix(attacker.placement) * defender.placement;
			BodyCapsule oppCaps[MAX_BODY_CAPSULES];
			int32 oppCount = min(defender.capsuleCount, (int32)MAX_BODY_CAPSULES);
			for (int32 i = 0; i < oppCount; i++)
			{
				oppCaps[i] = defender.capsules[i];
				oppCaps[i].a = TransformPosition(defenderToAttacker, defender.capsules[i].a);
				oppCaps[i].b = TransformPosition(defenderToAttacker, defender.capsules[i].b);
			}

			constexpr float SPORT_CLEARANCE = 0.005f;
			constexpr int32 MAX_ITERS = 16;
			bool adjusted = false;

			for (int32 iter = 0; iter < MAX_ITERS; iter++)
			{
				WeaponSegment segs[3];
				int32 segCount = GetWeaponSegments(*weapon, attacker.weaponFrame, segs, 3);
				float worstDepth = 0.0f;
				Vec3 worstNormal{ -1, 0, 0 };
				Vec3 worstPoint{ 0, 0, 0 };

				for (int32 si = 0; si < segCount; si++)
				{
					const auto& s = segs[si];
					for (int32 ci = 0; ci < oppCount; ci++)
					{
						Vec3 onW{ 0, 0, 0 };
						Vec3 onC{ 0, 0, 0 };
						Maths::Kinematics::GetClosestPointsOfSegments(s.a, s.b, oppCaps[ci].a, oppCaps[ci].b, OUT onW, OUT onC);
						Vec3 diff = onW - onC;
						float dist = Length(diff);
						float minSep = s.radius + oppCaps[ci].radius + SPORT_CLEARANCE;
						float depth = minSep - dist;
						if (depth > worstDepth)
						{
							worstDepth = depth;
							worstPoint = onW;
							if (!TryNormalize(diff, OUT worstNormal, 1.0e-5f))
							{
								worstNormal = Vec3{ -1, 0, 0 };
							}
						}
					}
				}

				if (worstDepth <= 1.0e-4f) break;
				adjusted = true;

				Vec3 hold = attacker.weaponFrame.GetPosition();
				Vec3 lever = worstPoint - hold;
				float leverLen = Length(lever);
				Vec3 rotAxis{ 0, 0, 1 };
				bool canRotate = iter < MAX_ITERS / 2 && leverLen > 0.15f && TryNormalize(Cross(lever, worstNormal), OUT rotAxis, 1.0e-4f);
				if (canRotate)
				{
					float turn = min(0.35f, worstDepth / leverLen);
					Matrix4x4 rot = Maths::Kinematics::RotationAboutAxis(rotAxis, turn);
					Vec3 rx{ 0, 0, 0 };
					Vec3 ry{ 0, 0, 0 };
					Vec3 rz{ 0, 0, 0 };
					TransformDirection(rot, Maths::GetColumn(attacker.weaponFrame, 0), rx);
					TransformDirection(rot, Maths::GetColumn(attacker.weaponFrame, 1), ry);
					TransformDirection(rot, Maths::GetColumn(attacker.weaponFrame, 2), rz);
					attacker.weaponFrame = Matrix4x4::Identity();
					attacker.weaponFrame.row0 = Vec4{ rx.x, ry.x, rz.x, hold.x };
					attacker.weaponFrame.row1 = Vec4{ rx.y, ry.y, rz.y, hold.y };
					attacker.weaponFrame.row2 = Vec4{ rx.z, ry.z, rz.z, hold.z };
				}
				else
				{
					attacker.weaponFrame.SetPosition(hold + worstNormal * worstDepth);
				}
			}

			if (adjusted)
			{
				if (auto* pose = attacker.BodyPose())
				{
					attacker.BringGripsWithinReach(*weapon, attacker.weaponFrame, *pose, attacker.lastModel);
				}
				attacker.weaponPose.hold = attacker.weaponFrame.GetPosition() - attacker.lastCarry;
				Matrix4x4::GetRotationQuat(attacker.weaponFrame, attacker.weaponPose.rotation);
				attacker.simulatedFrame = attacker.weaponFrame;
				attacker.lastIntention = attacker.weaponFrame;
				attacker.armBody.linearVelocity = Vec3{ 0, 0, 0 };
				attacker.armBody.angularVelocity = Vec3{ 0, 0, 0 };
				attacker.ReposeAfterWeaponAdjust(previousWeaponFrame);
			}
		}

		// The rod of her weapon in the world, as posed this frame: butt to point and its radius. When unarmed and swinging, returns the striking forearm/fist or shin/foot segment
		bool TryGetWorldRod(OUT Vec3& a, OUT Vec3& b, OUT float& radius) const
		{
			if (!hasDoll) return false;
			auto* weapon = HeldWeapon();
			if (!weapon)
			{
				if (!IsUnarmed() || !unarmedState.isActive) return false;
				auto* pose = BodyPose();
				if (!pose) return false;
				int32 fromBone = -1;
				int32 toBone = -1;
				float ext = 0.0f;
				if (unarmedState.punchArm >= 0 && unarmedState.punchArm < 2)
				{
					fromBone = elbowBones[unarmedState.punchArm];
					toBone = handBones[unarmedState.punchArm];
					ext = 0.06f;
					radius = 0.065f;
				}
				else if (unarmedState.kickLeg >= 0 && unarmedState.kickLeg < 2)
				{
					fromBone = kneeBones[unarmedState.kickLeg];
					toBone = footBones[unarmedState.kickLeg];
					ext = 0.10f;
					radius = 0.075f;
				}
				if (fromBone < 0 || toBone < 0 || fromBone >= pose->BoneCount() || toBone >= pose->BoneCount()) return false;
				Matrix4x4 bodyToWorld = placement * lastModel;
				a = (bodyToWorld * pose->GetBoneWorld(fromBone)).GetPosition();
				b = (bodyToWorld * pose->GetBoneWorld(toBone)).GetPosition();
				Vec3 dir{ 0, 0, 0 };
				if (TryNormalize(b - a, OUT dir, 1.0e-4f)) b = b + dir * ext;
				return true;
			}
			WeaponSegment segments[3];
			int32 n = GetWeaponSegments(*weapon, placement * weaponFrame, segments, 3);
			if (isCrosspieceJab && weapon->crossLength > 0.0f)
			{
				for (int32 i = 0; i < n; i++)
				{
					if (segments[i].part == EWeaponPart::Cross)
					{
						a = segments[i].a;
						b = segments[i].b;
						radius = max(segments[i].radius, 0.035f);
						return true;
					}
				}
			}
			for (int32 i = 0; i < n; i++)
			{
				if (segments[i].part == EWeaponPart::Rod)
				{
					a = segments[i].a;
					b = segments[i].b;
					radius = segments[i].radius;
					return true;
				}
			}
			return false;
		}

		bool IsButtStrikeSwing() const
		{
			auto* sw = Swing();
			return sw && sw->buttStrike;
		}

		int32 FindButtStrikeProfile(float distance) const
		{
			for (int32 pi = 0; pi < profileCount; pi++)
			{
				auto& sw = Weapons().swings[swingIndices[attackProfiles[pi].id]];
				if (!sw.buttStrike) continue;
				if (sw.maxRange > 0.0f && distance > sw.maxRange) continue;
				return pi;
			}
			return -1;
		}

		// Striking segment in world space: for a butt strike, hold-to-butt so only the butt end scores hits and reactive parry tracks the butt; otherwise the full rod
		bool TryGetStrikingWorldRod(OUT Vec3& a, OUT Vec3& b, OUT float& radius) const
		{
			if (IsButtStrikeSwing())
			{
				auto* weapon = HeldWeapon();
				if (weapon && hasDoll)
				{
					Matrix4x4 worldFrame = placement * weaponFrame;
					float holdAlong = WeaponHoldAlong(*weapon);
					a = WeaponPointAt(*weapon, worldFrame, holdAlong);
					b = WeaponPointAt(*weapon, worldFrame, 0.0f);
					radius = weapon->radius;
					return true;
				}
			}
			return TryGetWorldRod(OUT a, OUT b, OUT radius);
		}

		// Her swing is coming: from its wind up to its follow through, not yet parried and not yet a hit
		bool IsStrikeComing() const
		{
			return isSwinging && !isStrikeResolved && (phase == ESwingPhase::WindUp || phase == ESwingPhase::Strike || phase == ESwingPhase::FollowThrough);
		}

		// A feint is a swing with a Strike key that a WindUp key follows: it breaks off at that Strike key, and its real strike starts at the last such WindUp key.
		// Both are seconds into the swing. False for any other swing
		bool TryGetFeintSeconds(OUT float& breakOffSeconds, OUT float& realStrikeSeconds) const
		{
			breakOffSeconds = realStrikeSeconds = 0.0f;
			auto* sw = HeldWeapon() ? Swing() : nullptr;
			if (!sw) return false;
			float start = hasSwingFrom ? max(0.0f, sw->approach) : 0.0f;
			bool isFeint = false;
			for (int32 i = 1; i < sw->keyCount; i++)
			{
				if (sw->keys[i].phase != ESwingPhase::WindUp || sw->keys[i - 1].phase != ESwingPhase::Strike) continue;
				if (!isFeint) breakOffSeconds = start + sw->keys[i - 1].time;
				realStrikeSeconds = start + sw->keys[i].time;
				isFeint = true;
			}
			return isFeint;
		}

		bool HasFeintBrokenOff() const
		{
			float breakOff, realStrike;
			return isSwinging && TryGetFeintSeconds(OUT breakOff, OUT realStrike) && swingSeconds >= breakOff;
		}

		// Her swing can connect: its strike and follow through, not yet parried and not yet a hit. The first line of a feint stops short, so it neither hits nor is parried
		bool IsStrikeLive() const
		{
			float breakOff, realStrike;
			if (isSwinging && TryGetFeintSeconds(OUT breakOff, OUT realStrike) && swingSeconds < realStrike) return false;
			return isSwinging && !isStrikeResolved && (phase == ESwingPhase::Strike || phase == ESwingPhase::FollowThrough);
		}

		struct BodyContactInfo
		{
			float gap = 1.0e9f;
			EBodyPart part = EBodyPart::Torso;
			Vec3 pointOnWeapon{ 0, 0, 0 };
			Vec3 pointOnCapsule{ 0, 0, 0 };
			Vec3 outwardNormal{ 1, 0, 0 };
			int32 capsule = -1; // The body capsule touched, an index into her capsules, or -1
		};

		// Detailed contact between a world weapon segment a-b (radius) and her body capsules
		BodyContactInfo FindBodyContact(cr_vec3 a, cr_vec3 b, float radius) const
		{
			BodyContactInfo best;
			for (int32 i = 0; i < capsuleCount; i++)
			{
				auto& c = capsules[i];
				Vec3 ca = TransformPosition(placement, c.a);
				Vec3 cb = TransformPosition(placement, c.b);
				Vec3 onW{ 0, 0, 0 };
				Vec3 onC{ 0, 0, 0 };
				Maths::Kinematics::GetClosestPointsOfSegments(a, b, ca, cb, OUT onW, OUT onC);
				Vec3 diff = onW - onC;
				float dist = Length(diff);
				float gap = dist - c.radius - radius;
				if (gap < best.gap)
				{
					best.gap = gap;
					best.part = c.part;
					best.capsule = i;
					best.pointOnWeapon = onW;
					best.pointOnCapsule = onC;
					if (!TryNormalize(diff, OUT best.outwardNormal, 1.0e-5f))
					{
						best.outwardNormal = NormalizeOr(TransformDirection(placement, Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
					}
				}
			}
			return best;
		}

		// Unarmed defence only: the shoulder, arm or hand an unarmed strike landed on, or null if it landed elsewhere.
		// The doll's capsules cover the upper arms and forearms. The shoulders, from the outer clavicle to the upper arm root,
		// and the hands, just past the forearms, are tested here without adding capsules, so armed contacts are unchanged
		cstr NeutralisedUnarmedRegion(cr_vec3 a, cr_vec3 b, float radius, const BodyContactInfo& body) const
		{
			constexpr float SHOULDER_RADIUS = 0.090f;     // Metres around the outer clavicle and the upper arm root
			constexpr float SHOULDER_INWARD_SHARE = 0.16f; // Share of the distance to the other shoulder, from this shoulder toward the neck
			constexpr float HAND_RADIUS = 0.060f;          // Metres around the hand
			constexpr float HAND_LENGTH = 0.085f;          // Metres from the hand bone past the forearm end to the fist
			const BodyCapsule* cs = capsules;
			const int32 count = capsuleCount;
			if (body.gap <= 0.0f && (body.part == EBodyPart::UpperArm || body.part == EBodyPart::Forearm))
			{
				return BodyPartName(body.part);
			}

			const BodyCapsule* upperArms[2] = { nullptr, nullptr };
			int32 upperArmCount = 0;
			for (int32 i = 0; i < count; i++)
			{
				if (cs[i].part == EBodyPart::UpperArm && upperArmCount < 2) upperArms[upperArmCount++] = cs + i;
			}

			cstr found = nullptr;
			float foundGap = 1.0e9f;
			for (int32 i = 0; i < count; i++)
			{
				const BodyCapsule& c = cs[i];
				if (c.part != EBodyPart::UpperArm && c.part != EBodyPart::Forearm) continue;
				Vec3 from = TransformPosition(placement, c.a);
				Vec3 to = TransformPosition(placement, c.b);
				Vec3 regionA{ 0, 0, 0 };
				Vec3 regionB{ 0, 0, 0 };
				float regionRadius = 0.0f;
				const bool isShoulder = c.part == EBodyPart::UpperArm;
				if (isShoulder)
				{
					regionA = from;
					regionB = from;
					for (int32 k = 0; k < upperArmCount; k++)
					{
						if (upperArms[k] != cs + i)
						{
							regionA = Lerp(from, TransformPosition(placement, upperArms[k]->a), SHOULDER_INWARD_SHARE);
						}
					}
					regionRadius = SHOULDER_RADIUS;
				}
				else
				{
					regionA = to;
					regionB = to + NormalizeOr(to - from, Vec3{ 0, 0, 0 }) * HAND_LENGTH;
					regionRadius = HAND_RADIUS;
				}

				Vec3 onW{ 0, 0, 0 };
				Vec3 onR{ 0, 0, 0 };
				Maths::Kinematics::GetClosestPointsOfSegments(a, b, regionA, regionB, OUT onW, OUT onR);
				float gap = Length(onW - onR) - regionRadius - radius;
				if (gap > 0.0f) continue;

				// The region neutralises a strike that touches nothing else, or that touches it at least as closely as another part of her body.
				// A torso contact at the shoulder is a contact on the shoulder, where the chest capsule reaches the upper arm root
				bool isNearest = body.gap > 0.0f || gap <= body.gap;
				if (!isNearest && isShoulder && body.part == EBodyPart::Torso)
				{
					Vec3 segment = regionB - regionA;
					float lenSq = Dot(segment, segment);
					float along = lenSq > 1.0e-8f ? clamp(Dot(body.pointOnCapsule - regionA, segment) / lenSq, 0.0f, 1.0f) : 0.0f;
					Vec3 nearest = regionA + segment * along;
					isNearest = Length(body.pointOnCapsule - nearest) <= SHOULDER_RADIUS;
				}
				if (isNearest && gap < foundGap)
				{
					foundGap = gap;
					found = isShoulder ? "shoulder" : "hand";
				}
			}
			return found;
		}

		// Vulnerable areas: head, torso, pelvis, thighs, shins, or any contact within a bound dollTarget vulnerable spot (covering shoulders on UpperArm)
		bool IsVulnerableContact(EBodyPart part, cr_vec3 contactWorld, float weaponRadius) const
		{
			if (part == EBodyPart::Head || part == EBodyPart::Torso || part == EBodyPart::Pelvis || part == EBodyPart::Thigh || part == EBodyPart::Shin)
			{
				return true;
			}
			if (dollTarget)
			{
				for (int32 i = 0; i < dollTarget->SpotCount(); i++)
				{
					Combat::VulnerableSpot spot;
					if (!dollTarget->TryGetSpot(Combat::TargetSpotIndex{ i }, OUT spot)) continue;
					if (Length(contactWorld - spot.worldPosition) <= spot.radius + weaponRadius + 0.08f)
					{
						return true;
					}
				}
			}
			return false;
		}

	public:
		bool TryGetBoneToWorld(int32 fighterIndex, int32 bone, OUT Matrix4x4& boneToWorld) const override
		{
			const WeaponStage* who = fighterIndex == 0 ? this : (const WeaponStage*)opponent;
			if (host || !who || !who->hasDoll) return false;
			auto skel = API::ForISkeletonComponent::Get(who->bodyId);
			auto* pose = skel ? skel->DollPose() : nullptr;
			if (!pose || bone < 0 || bone >= pose->BoneCount()) return false;
			boneToWorld = who->DrawnBodyToWorld() * pose->GetBoneWorld(bone);
			return true;
		}

	private:
		void SubmitCombatEffects()
		{
			if (host || !combatEffects) return;
			combatEffects->SetSettings(config.effects);
			Vec3 eye{ 0, 0, 0 };
			Matrix4x4 worldToScreen, world, proj;
			Vec4 eye4{ 0, 0, 0, 0 }, viewDir{ 0, 0, 0, 0 };
			platform.graphics.scene.GetCamera(OUT worldToScreen, OUT world, OUT proj, OUT eye4, OUT viewDir);
			eye = Vec3{ eye4.x, eye4.y, eye4.z };
			combatEffects->Submit(platform.graphics.renderer.Particles(), *this, eye);
		}

		void ClearCombatEffects()
		{
			auto& root = Root();
			root.cutTracks[0] = CombatCutTrack();
			root.cutTracks[1] = CombatCutTrack();
			if (root.combatEffects) root.combatEffects->AddClear();
		}

	public:
		// ---- Combat effects: sparks, blood and cut lines. Only the host stage owns them; the opponent's calls go to its host ----

		ICombatEffects* Effects()
		{
			return Root().combatEffects;
		}

		int32 FighterIndex() const
		{
			return host ? 1 : 0;
		}

		Matrix4x4 DrawnBodyToWorld() const
		{
			if (auto body = API::ForIBodyComponent::Get(bodyId)) return body->Model();
			return posedBodyToWorld;
		}

		// Her body mesh in its pose, in model space, skinned on the CPU at most once a frame and only in a frame that needs it. The arrays keep their size, so only the first use allocates
		mutable std::vector<Vec3> posedSkin;
		mutable std::vector<Matrix4x4> posedSkinMatrices;
		mutable bool isPosedSkinCurrent = false;

		void PoseSkin(Skinning::ISkeletonPose& pose, const Geometry::Vertex* vertices, size_t vertexCount) const
		{
			if (isPosedSkinCurrent && posedSkin.size() == vertexCount) return;
			int32 boneCount = pose.BoneCount();
			posedSkinMatrices.resize((size_t)max(boneCount, 1));
			for (int32 b = 0; b < boneCount; b++) posedSkinMatrices[(size_t)b] = pose.GetSkinMatrix(b);
			posedSkin.resize(vertexCount);
			for (size_t i = 0; i < vertexCount; i++)
			{
				const auto& v = vertices[i];
				Vec3 sum{ 0, 0, 0 };
				float weightSum = 0.0f;
				for (int32 j = 0; j < Geometry::Vertex::MAX_INFLUENCES; j++)
				{
					int32 b = v.influences[j].boneId;
					if (v.influences[j].weight <= 0 || b < 0 || b >= boneCount) continue;
					float w = (float)v.influences[j].weight;
					sum += TransformPosition(posedSkinMatrices[(size_t)b], v.position) * w;
					weightSum += w;
				}
				posedSkin[i] = weightSum > 0.0f ? sum * (1.0f / weightSum) : v.position;
			}
			isPosedSkinCurrent = true;
		}

		// The point of her skin nearest a world point, with the bone that moves it most. False if she has no mesh or none of it is near
		bool ProjectToSkin(cr_vec3 world, OUT Vec3& surfaceWorld, OUT Vec3& normalWorld, OUT int32& bone) const
		{
			constexpr float SEARCH_RADIUS = 0.10f;    // Metres. Skin further off than this is not looked for
			constexpr float LONGEST_EDGE = 0.06f;     // Metres. A triangle whose first corner is further than this plus the best so far cannot be nearer
			auto skel = API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skel ? skel->DollPose() : nullptr;
			auto* subModel = skel ? skel->DollSubModel() : nullptr;
			if (!pose || !subModel || subModel->GetLODCount() <= 0) return false;
			const auto& lod = subModel->Lod(0);
			auto verts = lod.GetVertexArray();
			if (verts.nElements == 0) return false;
			PoseSkin(*pose, verts.data, verts.nElements);

			Matrix4x4 bodyToWorld = DrawnBodyToWorld();
			Vec3 target = TransformPosition(InvertMatrix(bodyToWorld), world);

			float best = SEARCH_RADIUS;
			float rejectSq = (best + LONGEST_EDGE) * (best + LONGEST_EDGE);
			bool found = false;
			Vec3 bestPoint{ 0, 0, 0 };
			Vec3 bestNormal{ 0, 0, 1 };
			int32 bestVertex = -1;
			int32 vertexCount = (int32)verts.nElements;

			for (int32 s = 0; s < lod.GetSectionCount(); s++)
			{
				auto tris = lod.GetSection(s).GetTriangleArray();
				for (size_t ti = 0; ti < tris.nElements; ti++)
				{
					const auto& t = tris.data[ti];
					if (t.A < 0 || t.B < 0 || t.C < 0 || t.A >= vertexCount || t.B >= vertexCount || t.C >= vertexCount) continue;
					const Vec3& a = posedSkin[(size_t)t.A];
					if (LengthSq(a - target) > rejectSq) continue;
					const Vec3& b = posedSkin[(size_t)t.B];
					const Vec3& c = posedSkin[(size_t)t.C];
					Vec3 weights{ 0, 0, 0 };
					Vec3 q = Maths::Physics::GetClosestPointOnTriangle(target, a, b, c, OUT weights);
					float d = Length(q - target);
					if (d >= best) continue;
					best = d;
					rejectSq = (best + LONGEST_EDGE) * (best + LONGEST_EDGE);
					bestPoint = q;
					bestNormal = Cross(b - a, c - a);
					bestVertex = weights.x >= weights.y && weights.x >= weights.z ? t.A : (weights.y >= weights.z ? t.B : t.C);
					found = true;
				}
			}
			if (!found) return false;

			int32 heaviestBone = -1;
			int32 heaviest = 0;
			const auto& nearest = verts.data[bestVertex];
			for (int32 j = 0; j < Geometry::Vertex::MAX_INFLUENCES; j++)
			{
				if (nearest.influences[j].weight > heaviest)
				{
					heaviest = nearest.influences[j].weight;
					heaviestBone = nearest.influences[j].boneId;
				}
			}
			if (heaviestBone < 0) return false;
			surfaceWorld = TransformPosition(bodyToWorld, bestPoint);
			normalWorld = NormalizeOr(TransformDirection(bodyToWorld, bestNormal), Vec3{ 0, 0, 1 }); // Either way round: the caller turns it outwards
			bone = heaviestBone;
			return true;
		}

		// True when a skin point is close enough to the blade segment to be where the blade meets her
		static bool IsSkinNearBlade(cr_vec3 skinWorld, cr_vec3 bladeA, cr_vec3 bladeB, float bladeRadius)
		{
			constexpr float CUT_SKIN_SLACK = 0.03f; // Metres. Skin further from the blade surface than this is not where the blade cuts
			return Maths::Kinematics::GetDistanceFromPointToSegment(skinWorld, bladeA, bladeB) <= bladeRadius + CUT_SKIN_SLACK;
		}

		// Where the blade meets her skin, found from the blade point of the contact. False if no skin is near the blade, so the caller drops the point rather than putting it in the air
		bool SkinContactPoint(const BodyContactInfo& contact, cr_vec3 bladeA, cr_vec3 bladeB, float bladeRadius, OUT Vec3& surfaceWorld, OUT Vec3& normalWorld, OUT int32& bone) const
		{
			surfaceWorld = contact.pointOnWeapon;
			normalWorld = contact.outwardNormal;
			bone = -1;

			Vec3 skinPoint{ 0, 0, 0 };
			Vec3 skinNormal{ 0, 0, 1 };
			int32 skinBone = -1;
			if (!ProjectToSkin(contact.pointOnWeapon, OUT skinPoint, OUT skinNormal, OUT skinBone)) return false;
			if (!IsSkinNearBlade(skinPoint, bladeA, bladeB, bladeRadius)) return false;

			surfaceWorld = skinPoint;
			if (Dot(skinNormal, contact.outwardNormal) < 0.0f) skinNormal = skinNormal * -1.0f;
			normalWorld = skinNormal;
			bone = skinBone;
			return bone >= 0;
		}

		bool BoneToLocal(int32 bone, cr_vec3 world, OUT Vec3& local) const
		{
			auto skel = API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skel ? skel->DollPose() : nullptr;
			if (!pose || bone < 0 || bone >= pose->BoneCount()) return false;
			Matrix4x4 boneToWorld = DrawnBodyToWorld() * pose->GetBoneWorld(bone);
			local = TransformPosition(InvertMatrix(boneToWorld), world);
			return true;
		}

		bool BoneDirectionToLocal(int32 bone, cr_vec3 world, OUT Vec3& local) const
		{
			auto skel = API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skel ? skel->DollPose() : nullptr;
			if (!pose || bone < 0 || bone >= pose->BoneCount()) return false;
			Matrix4x4 boneToWorld = DrawnBodyToWorld() * pose->GetBoneWorld(bone);
			local = TransformDirection(InvertMatrix(boneToWorld), world);
			return true;
		}

		// Sparks when the two held weapons meet while either fighter is swinging, including a swing that is not yet a live strike or has already been resolved
		void NoteBladeMeeting()
		{
			if (!opponent || !opponent->hasDoll || !hasDoll) return;
			if (isDead || opponent->isDead) return;
			if (!isSwinging && !opponent->isSwinging) return;
			auto* aw = HeldWeapon();
			auto* dw = opponent->HeldWeapon();
			if (!aw || !dw) return;

			Vec3 a{ 0, 0, 0 };
			Vec3 b{ 0, 0, 0 };
			float r = 0.0f;
			Vec3 da{ 0, 0, 0 };
			Vec3 db{ 0, 0, 0 };
			float dr = 0.0f;
			if (!TryGetWorldRod(OUT a, OUT b, OUT r) || !opponent->TryGetWorldRod(OUT da, OUT db, OUT dr)) return;

			Vec3 ptAtt{ 0, 0, 0 };
			Vec3 ptDef{ 0, 0, 0 };
			Maths::Kinematics::GetClosestPointsOfSegments(a, b, da, db, OUT ptAtt, OUT ptDef);
			float instantWeaponGap = Length(ptAtt - ptDef) - r - dr;
			Vec3 a0 = a, b0 = b, da0 = da, db0 = db;
			if (hasPrevWeaponRod && Length(a - prevRodA) < 1.5f && Length(b - prevRodB) < 1.5f) { a0 = prevRodA; b0 = prevRodB; }
			if (opponent->hasPrevWeaponRod && Length(da - opponent->prevRodA) < 1.5f && Length(db - opponent->prevRodB) < 1.5f) { da0 = opponent->prevRodA; db0 = opponent->prevRodB; }
			SweepHit bladeSweep = SweepSegmentSegment(a0, b0, a, b, r, da0, db0, da, db, dr, Weapons().parry.contactRadius);
			float weaponGap = bladeSweep.hit ? min(bladeSweep.gap, Weapons().parry.contactRadius) : bladeSweep.gap;
			if (bladeSweep.hit)
			{
				ptAtt = bladeSweep.point;
				ptDef = bladeSweep.other;
				sweepTest = 3;
				sweepFraction = bladeSweep.fraction;
				sweepMissedInstant = instantWeaponGap > Weapons().parry.contactRadius ? 1 : 0;
			}
			if (weaponGap > Weapons().parry.contactRadius) return;

			bool already = (isSwinging && clashEffectEmitted) || (opponent->isSwinging && opponent->clashEffectEmitted);
			if (already) return;
			// A fighter who is not swinging keeps the latch of her last swing, which must not stop the swing of the other
			if (!isSwinging) clashEffectEmitted = false;
			if (!opponent->isSwinging) opponent->clashEffectEmitted = false;

			Vec3 velAtt{ 0, 0, 0 };
			Vec3 velDef{ 0, 0, 0 };
			TryGetContactVelocity(ptAtt, OUT velAtt);
			opponent->TryGetContactVelocity(ptDef, OUT velDef);
			float attMass = (aw->mass > 0.0f ? aw->mass : 1.2f) + Weapons().armPhysics.handMass;
			float defMass = (dw->mass > 0.0f ? dw->mass : 1.2f) + opponent->Weapons().armPhysics.handMass;
			NoteWeaponClash(*opponent, ptAtt, ptDef, (attMass * defMass) / max(0.1f, attMass + defMass) * Length(velAtt - velDef));
		}

		// A held weapon of hers met the other fighter's held weapon. Sparks only if both are steel
		void NoteWeaponClash(WeaponStage& defender, cr_vec3 ptAtt, cr_vec3 ptDef, float impulseJ)
		{
			auto* effects = Effects();
			auto* aw = HeldWeapon();
			auto* dw = defender.HeldWeapon();
			if (!effects || !aw || !dw || clashEffectEmitted) return;
			clashEffectEmitted = true;
			defender.clashEffectEmitted = true; // When both are striking it is one meeting of blades, so one burst
			if (aw->material == EWeaponMaterial::Wood || dw->material == EWeaponMaterial::Wood) return;
			effects->AddSparks((ptAtt + ptDef) * 0.5f, impulseJ);
		}

		// Her held weapon hit the defender's flesh
		void NoteFleshHit(WeaponStage& defender, const BodyContactInfo& contact)
		{
			auto* effects = Effects();
			auto* weapon = HeldWeapon();
			if (!effects || !weapon) return; // No blood from unarmed blows, and the dummy is never passed here
			if (fleshEffectEmitted) return;
			fleshEffectEmitted = true;

			bool blunt = weapon->material == EWeaponMaterial::Wood || isCrosspieceJab || IsButtStrikeSwing();
			float share = blunt ? Root().config.effects.bloodBluntShare : 1.0f;

			Vec3 bladeA{ 0, 0, 0 };
			Vec3 bladeB{ 0, 0, 0 };
			float bladeRadius = 0.0f;
			if (!TryGetStrikingWorldRod(OUT bladeA, OUT bladeB, OUT bladeRadius)) return;

			Vec3 surface{ 0, 0, 0 };
			Vec3 normal{ 0, 0, 1 };
			int32 bone = -1;
			if (!defender.SkinContactPoint(contact, bladeA, bladeB, bladeRadius, OUT surface, OUT normal, OUT bone)) return; // No skin near the blade: no blood and no cut in the air

			Vec3 vel{ 0, 0, 0 };
			bool hasVel = TryGetContactVelocity(contact.pointOnWeapon, OUT vel);
			Vec3 bladeDir = hasVel ? NormalizeOr(vel, normal) : normal;
			Vec3 spray = NormalizeOr(normal * 0.7f + bladeDir * 0.5f, normal);
			effects->AddBlood(surface, spray, share);

			// Combat rules: an edged blade that stays in her leaves a cut line, followed from here
			CombatCutTrack& track = Root().cutTracks[FighterIndex()];
			track = CombatCutTrack();
			if (Root().combatRules != ECombatRulesMode::Combat || blunt || bone < 0) return;

			Vec3 local{ 0, 0, 0 };
			Vec3 localNormal{ 0, 0, 1 };
			if (!defender.BoneToLocal(bone, surface, OUT local) || !defender.BoneDirectionToLocal(bone, normal, OUT localNormal)) return;

			auto* sw = Swing();
			bool thrust = sw && sw->kind == Dolls::Combat::EAttackKind::Thrust;
			if (thrust)
			{
				effects->AddCluster(defender.FighterIndex(), bone, local, localNormal);
				return; // A thrust leaves a cluster, not a line
			}
			effects->AddCutPoint(defender.FighterIndex(), bone, local, localNormal);
			track.active = true;
			track.defender = defender.FighterIndex();
			track.bone = bone;
			track.lastLocal = local;
			track.sinceSample = 0.0f;
		}

		// Follows the cut this fighter's blade is making, after strikes are resolved: new points every CutSpacing metres along her, while the blade is still in her
		void UpdateCutTrack()
		{
			auto& root = Root();
			CombatCutTrack& track = root.cutTracks[FighterIndex()];
			if (!track.active) return;
			ICombatEffects* effects = root.combatEffects;
			WeaponStage* defender = track.defender == 0 ? static_cast<WeaponStage*>(&root) : (WeaponStage*)root.opponent;
			if (!effects || !defender || !HeldWeapon() || isDead || defender->isDead || !isSwinging)
			{
				track.active = false;
				return;
			}

			Vec3 a{ 0, 0, 0 };
			Vec3 b{ 0, 0, 0 };
			float r = 0.0f;
			if (!TryGetWorldRod(OUT a, OUT b, OUT r))
			{
				track.active = false;
				return;
			}
			BodyContactInfo contact = defender->FindBodyContact(a, b, r);
			constexpr float CUT_CONTACT_SLACK = 0.01f; // Metres. The blade still cuts while it is this close to her, or inside her
			if (contact.gap > CUT_CONTACT_SLACK)
			{
				track.active = false;
				return;
			}

			Vec3 surface{ 0, 0, 0 };
			Vec3 normal{ 0, 0, 1 };
			int32 bone = -1;
			if (!defender->SkinContactPoint(contact, a, b, r, OUT surface, OUT normal, OUT bone)) return; // The blade is not on her skin this frame, so no point is laid

			// Travel measured on her, in the bone of the last point, so her own movement does not add points
			Vec3 nowInLast{ 0, 0, 0 };
			if (!defender->BoneToLocal(track.bone, surface, OUT nowInLast))
			{
				track.active = false;
				return;
			}
			Vec3 from = track.lastLocal;
			float moved = Length(nowInLast - from);
			float spacing = max(0.003f, root.config.effects.cutSpacing);
			if (moved < 1.0e-5f) return;

			float nextAt = spacing - track.sinceSample; // Distance along this step to the next point
			float lastLaid = -1.0f;
			while (nextAt <= moved)
			{
				float f = clamp(nextAt / moved, 0.0f, 1.0f);
				// Interpolate in the last bone's space, then take it to the world through that bone, and onto her skin there
				Vec3 localSample = from + (nowInLast - from) * f;
				auto skel = API::ForISkeletonComponent::Get(defender->bodyId);
				auto* pose = skel ? skel->DollPose() : nullptr;
				if (pose && track.bone >= 0 && track.bone < pose->BoneCount())
				{
					Vec3 worldSample = TransformPosition(defender->DrawnBodyToWorld() * pose->GetBoneWorld(track.bone), localSample);
					Vec3 s2{ 0, 0, 0 };
					Vec3 n2{ 0, 0, 1 };
					int32 b2 = -1;
					bool onSkin = defender->ProjectToSkin(worldSample, OUT s2, OUT n2, OUT b2) && IsSkinNearBlade(s2, a, b, r);
					if (onSkin)
					{
						// Dropped when no skin is here, or when the nearest skin is not where the blade is, rather than left in the air
						if (Dot(n2, normal) < 0.0f) n2 = n2 * -1.0f;
						Vec3 lp{ 0, 0, 0 };
						Vec3 ln{ 0, 0, 1 };
						if (defender->BoneToLocal(b2, s2, OUT lp) && defender->BoneDirectionToLocal(b2, n2, OUT ln))
						{
							effects->AddCutPoint(track.defender, b2, lp, ln);
						}
					}
				}
				lastLaid = nextAt;
				nextAt += spacing;
			}
			if (lastLaid >= 0.0f) track.sinceSample = moved - lastLaid;
			else track.sinceSample += moved;

			Vec3 localNow{ 0, 0, 0 };
			if (defender->BoneToLocal(bone, surface, OUT localNow))
			{
				track.bone = bone;
				track.lastLocal = localNow;
			}
		}

		// One fighter's strike against the other this frame: what the defender sees coming, for her parry next frame, then whether her parry meets it (Parried) or it connects with her body (Hit)
		static void ResolveStrike(WeaponStage& attacker, WeaponStage& defender, bool defenderHadAttackInProgress)
		{
			defender.defenceSense.isStrikeIncoming = false;
			defender.defenceSense.incomingDistance = 1.0e9f;
			if (!attacker.IsStrikeComing()) return;

			Vec3 a{ 0, 0, 0 };
			Vec3 b{ 0, 0, 0 };
			float r = 0;
			if (!attacker.TryGetStrikingWorldRod(OUT a, OUT b, OUT r)) return;

			BodyContactInfo bodyContact = defender.FindBodyContact(a, b, r);
			float instantBodyGap = bodyContact.gap;
			Vec3 sweepA0 = a;
			Vec3 sweepB0 = b;
			if (attacker.hasPrevStrikeRod && Length(a - attacker.prevStrikeA) < 1.5f && Length(b - attacker.prevStrikeB) < 1.5f)
			{
				sweepA0 = attacker.prevStrikeA;
				sweepB0 = attacker.prevStrikeB;
			}
			float sweptBodyFraction = 1.0f;
			if (defender.prevCapsuleCount == defender.capsuleCount && defender.prevCapsuleCount > 0)
			{
				float bestGap = 1.0e9f;
				for (int32 ci = 0; ci < defender.capsuleCount; ci++)
				{
					auto& c = defender.capsules[ci];
					Vec3 ca1 = TransformPosition(defender.placement, c.a);
					Vec3 cb1 = TransformPosition(defender.placement, c.b);
					SweepHit sh = SweepSegmentCapsule(sweepA0, sweepB0, a, b, r, defender.prevCapsuleA[ci], defender.prevCapsuleB[ci], ca1, cb1, c.radius);
					if (sh.gap < bestGap)
					{
						bestGap = sh.gap;
						sweptBodyFraction = sh.fraction;
						bodyContact.gap = sh.gap;
						bodyContact.part = c.part;
						bodyContact.capsule = ci;
						bodyContact.pointOnWeapon = sh.point;
						bodyContact.pointOnCapsule = sh.other;
					}
				}
			}
			if (instantBodyGap <= 0.0f && bodyContact.gap > 0.0f)
			{
				bodyContact = defender.FindBodyContact(a, b, r);
			}
			float bodyGap = bodyContact.gap;
			attacker.sweepTest = attacker.IsUnarmed() ? 4 : 2;
			attacker.sweepFraction = sweptBodyFraction;
			attacker.sweepMissedInstant = (bodyGap <= 0.0f && instantBodyGap > 0.0f) ? 1 : 0;
			EBodyPart part = bodyContact.part;
			defender.defenceSense.isStrikeIncoming = true;
			defender.defenceSense.incomingDistance = bodyGap;
			Matrix4x4 worldToDefender = InvertMatrix(defender.placement);
			defender.parryLineA = TransformPosition(worldToDefender, a);
			defender.parryLineB = TransformPosition(worldToDefender, b);
			defender.hasParryLine = true;

			// Feed live blade trajectory & velocity into defender's 33 ms reactive physics defence
			Vec3 velAWorld{ 0, 0, 0 };
			Vec3 velBWorld{ 0, 0, 0 };
			attacker.TryGetContactVelocity(a, OUT velAWorld);
			attacker.TryGetContactVelocity(b, OUT velBWorld);
			float attMass = 3.5f;
			if (auto* aw = attacker.HeldWeapon())
			{
				attMass = (aw->mass > 0.0f ? aw->mass : 1.2f) + attacker.Weapons().armPhysics.handMass;
			}
			float remStrikeSec = 0.22f;
			if (auto* sw = attacker.Swing())
			{
				float totalStrike = (attacker.hasSwingFrom ? max(0.0f, sw->approach) : 0.0f) + max(0.05f, sw->duration);
				remStrikeSec = clamp(totalStrike - attacker.swingSeconds, 0.05f, 0.45f);
			}
			defender.reactiveDefence.strikeSeenThisFrame = true;
			defender.reactiveDefence.inHasBrokenOff = attacker.HasFeintBrokenOff();
			defender.reactiveDefence.inAFacing = defender.parryLineA;
			defender.reactiveDefence.inBFacing = defender.parryLineB;
			defender.reactiveDefence.inVelAFacing = TransformDirection(worldToDefender, velAWorld);
			defender.reactiveDefence.inVelBFacing = TransformDirection(worldToDefender, velBWorld);
			defender.reactiveDefence.inRadius = r;
			defender.reactiveDefence.inMass = attMass;
			defender.reactiveDefence.inBodyGap = bodyGap;
			defender.reactiveDefence.inRemainingStrikeSec = remStrikeSec;

			if (!attacker.IsStrikeLive()) return;

			auto& root = attacker.Root();

			// Physical weapon-vs-weapon collision & impulse deflection (replaces automatic guard parry)
			Vec3 da{ 0, 0, 0 };
			Vec3 db{ 0, 0, 0 };
			float dr = 0.0f;
			if (defender.HeldWeapon() && defender.TryGetWorldRod(OUT da, OUT db, OUT dr))
			{
				Vec3 ptAtt{ 0, 0, 0 };
				Vec3 ptDef{ 0, 0, 0 };
				Maths::Kinematics::GetClosestPointsOfSegments(a, b, da, db, OUT ptAtt, OUT ptDef);
				float instantWeaponGap = Length(ptAtt - ptDef) - r - dr;
				Vec3 da0 = da, db0 = db;
				if (defender.hasPrevWeaponRod && Length(da - defender.prevRodA) < 1.5f && Length(db - defender.prevRodB) < 1.5f)
				{
					da0 = defender.prevRodA;
					db0 = defender.prevRodB;
				}
				SweepHit bladeSweep = SweepSegmentSegment(sweepA0, sweepB0, a, b, r, da0, db0, da, db, dr, attacker.Weapons().parry.contactRadius);
				float weaponGap = bladeSweep.hit ? min(bladeSweep.gap, attacker.Weapons().parry.contactRadius) : bladeSweep.gap;
				if (bladeSweep.hit)
				{
					ptAtt = bladeSweep.point;
					ptDef = bladeSweep.other;
					attacker.sweepTest = 3;
					attacker.sweepFraction = bladeSweep.fraction;
					attacker.sweepMissedInstant = instantWeaponGap > attacker.Weapons().parry.contactRadius ? 1 : 0;
				}
				if (weaponGap <= attacker.Weapons().parry.contactRadius && !attacker.clashEffectEmitted)
				{
					// Every swing that meets a weapon makes its sparks once, whether or not she was parrying, by the speed at which the two meet
					Vec3 velAtt{ 0, 0, 0 };
					Vec3 velDef{ 0, 0, 0 };
					attacker.TryGetContactVelocity(ptAtt, OUT velAtt);
					defender.TryGetContactVelocity(ptDef, OUT velDef);
					float defMass = (defender.HeldWeapon()->mass > 0.0f ? defender.HeldWeapon()->mass : 1.2f) + defender.Weapons().armPhysics.handMass;
					attacker.NoteWeaponClash(defender, ptAtt, ptDef, (attMass * defMass) / max(0.1f, attMass + defMass) * Length(velAtt - velDef));
				}
				if (weaponGap <= attacker.Weapons().parry.contactRadius && !defender.reactiveDefence.contactImpulseApplied)
				{
					Vec3 velAtt{ 0, 0, 0 };
					Vec3 velDef{ 0, 0, 0 };
					attacker.TryGetContactVelocity(ptAtt, OUT velAtt);
					defender.TryGetContactVelocity(ptDef, OUT velDef);

					bool isActiveParry = (defender.reactiveDefence.phase == EReactiveDefencePhase::Parrying ||
						defender.reactiveDefence.phase == EReactiveDefencePhase::Binding);
					Vec3 nDeflect = isActiveParry
						? NormalizeOr(defender.reactiveDefence.deflectDirWorld, Vec3{ 0, 1, 0 })
						: NormalizeOr(ptAtt - ptDef, TransformDirection(defender.placement, Vec3{ 1, 0, 0 }));

					float defMass = (defender.HeldWeapon()->mass > 0.0f ? defender.HeldWeapon()->mass : 1.2f) + defender.Weapons().armPhysics.handMass;
					float mEff = (attMass * defMass) / max(0.1f, attMass + defMass);
					float vRel = Dot(velDef - velAtt, nDeflect);
					float braceSpeed = isActiveParry ? 1.4f : 0.35f;
					float impulseJ = mEff * (1.0f + PARRY_RESTITUTION) * max(0.0f, vRel + braceSpeed);

					// Apply equal and opposite physical impulses to both weapons through their arms
					Matrix4x4 worldToAttacker = InvertMatrix(attacker.placement);
					attacker.ApplyWeaponRecoilImpulse(TransformDirection(worldToAttacker, nDeflect * impulseJ), TransformPosition(worldToAttacker, ptAtt));
					defender.ApplyWeaponRecoilImpulse(TransformDirection(worldToDefender, nDeflect * -impulseJ), TransformPosition(worldToDefender, ptDef));
					defender.reactiveDefence.contactImpulseApplied = true;

					float minRequiredJ = isActiveParry
						? max(1.8f, defender.reactiveDefence.requiredImpulse * 0.55f)
						: max(3.5f, attMass * 2.2f);

					if (isActiveParry && impulseJ >= minRequiredJ && bodyGap > 0.0f)
					{
						bool wasGuarding = attacker.isGuardActive;
						defender.reactiveDefence.phase = EReactiveDefencePhase::Binding;
						defender.reactiveDefence.elapsed = 0.0f;
						defender.score.parries++;
						attacker.score.parried++;
						attacker.isStrikeResolved = true;
						attacker.isInCounterAttackWindow = false;
						attacker.counterAttackWindowRemaining = 0.0f;
						attacker.ForceIntoGuard(wasGuarding);
						bool isRiposte = !wasGuarding && defender.exchange && defender.IsAIOn() && !defender.isAttacking;
						if (isRiposte) defender.exchange->GrantRiposte();
						SafeFormat(root.lastEvent, "%s %s %s (%.1f N*s)%s", defender.FighterName(), ReactiveDefenceLabel(defender.reactiveDefence.option), attacker.FighterName(), impulseJ, isRiposte ? ", riposte" : "");
						return;
					}
					else if (isActiveParry)
					{
						// Parry impulse was too weak to deflect the strike; strike continues through
						defender.reactiveDefence.phase = EReactiveDefencePhase::Failed;
						defender.reactiveDefence.failDisplayRemaining = PARRY_FAILED_DISPLAY_SECONDS;
						defender.score.failedParries++;
					}
				}
			}

			// Unarmed: a strike that lands on the defender's shoulders, arms or hands is neutralised: no damage and no hit reaction, at most a small push of her blocking arm
			cstr neutralisedRegion = nullptr;
			if (attacker.IsUnarmed() && !attacker.isCrosspieceJab && defender.IsUnarmed())
			{
				Vec3 regionA = sweepA0 + (a - sweepA0) * attacker.sweepFraction;
				Vec3 regionB = sweepB0 + (b - sweepB0) * attacker.sweepFraction;
				neutralisedRegion = defender.NeutralisedUnarmedRegion(regionA, regionB, r, bodyContact);
			}
			if (neutralisedRegion)
			{
				attacker.isStrikeResolved = true;
				defender.unarmedBlockRecoil = 1.0f;
				defender.score.parries++;
				attacker.score.parried++;
				SafeFormat(root.lastEvent, "%s neutralised %s's strike on the %s", defender.FighterName(), attacker.FighterName(), neutralisedRegion);
				return;
			}

			if (bodyGap <= 0.0f)
			{
				{
					bool hadFailedParry = (defender.reactiveDefence.phase == EReactiveDefencePhase::Parrying ||
						defender.reactiveDefence.phase == EReactiveDefencePhase::Reacting ||
						defender.reactiveDefence.phase == EReactiveDefencePhase::Failed);
					if (defender.reactiveDefence.phase == EReactiveDefencePhase::Parrying ||
						defender.reactiveDefence.phase == EReactiveDefencePhase::Reacting)
					{
						defender.reactiveDefence.phase = EReactiveDefencePhase::Failed;
						defender.reactiveDefence.failDisplayRemaining = PARRY_FAILED_DISPLAY_SECONDS;
						defender.score.failedParries++;
					}
					bool wasCounterAttack = attacker.isInCounterAttackWindow;
					if (root.combatRules == ECombatRulesMode::Sport)
					{
						// Sport mode: prevent weapon penetration before rendering
						ResolveWeaponAgainstOpponent(attacker, defender);
						bool isVulnerable = defender.IsVulnerableContact(part, bodyContact.pointOnWeapon, r);
						if (!isVulnerable)
						{
							// Non-vulnerable contact (e.g. forearm): still prevent penetration, do not score a vulnerable-area hit
							attacker.NoteFleshHit(defender, bodyContact);
							return;
						}
						attacker.isStrikeResolved = true;
						attacker.isInCounterAttackWindow = false;
						attacker.counterAttackWindowRemaining = 0.0f;
						attacker.score.hits++;
						defender.score.hitsTaken++;
						bool hasFailedParry = hadFailedParry;
						// An unarmed AI strike carries on through the spot to its through point. Other strikes stop dead and return to guard from the adjusted non-penetrating pose
						bool carriesThrough = attacker.IsAIOn() && attacker.IsUnarmed() && !attacker.isCrosspieceJab && !attacker.HeldWeapon();
						if (!carriesThrough)
						{
							attacker.ForceIntoGuard(false);
							if (!attacker.HeldWeapon())
							{
								attacker.unarmedState = UnarmedStrikeState();
								attacker.ReposeAfterWeaponAdjust(attacker.weaponFrame);
							}
						}
						// If defender already had an attack in progress before being hit, allow 200 ms for it to land; being hit never triggers a new counterattack
						if (defenderHadAttackInProgress && !defender.isStrikeResolved)
						{
							defender.isInCounterAttackWindow = true;
							defender.counterAttackWindowRemaining = COUNTER_ATTACK_WINDOW_SECONDS;
						}
						attacker.NoteFleshHit(defender, bodyContact);
						SafeFormat(root.lastEvent, "%s hit %s (Sport): %s%s%s%s", attacker.FighterName(), defender.FighterName(), BodyPartName(part), hasFailedParry ? ", parry failed" : "", attacker.isRiposte ? ", riposte" : "", wasCounterAttack ? ", counterattack" : "");
					}
					else
					{
						// Combat mode: penetration occurs, defender receives swing-power impulse + ragdoll, attacker receives equal and opposite impulse through weapon
						attacker.isStrikeResolved = true;
						attacker.isInCounterAttackWindow = false;
						attacker.counterAttackWindowRemaining = 0.0f;
						attacker.score.hits++;
						defender.score.hitsTaken++;
						bool hasFailedParry = hadFailedParry;

						Vec3 velWorld{ 0, 0, 0 };
						bool hasVel = attacker.TryGetContactVelocity(bodyContact.pointOnWeapon, OUT velWorld);
						float rawSpeed = hasVel ? Length(velWorld) : 0.0f;
						Vec3 impulseDir{ 0, 0, 0 };
						if (rawSpeed > 0.25f)
						{
							impulseDir = velWorld * (1.0f / rawSpeed);
						}
						else if (!TryNormalize(bodyContact.outwardNormal * -1.0f, OUT impulseDir, 1.0e-5f))
						{
							impulseDir = NormalizeOr(TransformDirection(attacker.placement, Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
						}

						float strikeMass = 3.5f;
						if (auto* w = attacker.HeldWeapon())
						{
							strikeMass = (w->mass > 0.0f ? w->mass : 1.2f) + attacker.Weapons().armPhysics.handMass;
						}
						float impactSpeed = clamp(max(rawSpeed, 2.0f), 1.5f, 14.0f);
						float impulseMag = strikeMass * impactSpeed * attacker.oneTwoForceScale;

						// Equal and opposite impulse on the attacker through the weapon
						Matrix4x4 worldToAttacker = InvertMatrix(attacker.placement);
						Vec3 attackerImpulseFacing = TransformDirection(worldToAttacker, impulseDir * -impulseMag);
						Vec3 contactAttackerFacing = TransformPosition(worldToAttacker, bodyContact.pointOnWeapon);
						attacker.ApplyWeaponRecoilImpulse(attackerImpulseFacing, contactAttackerFacing);

						// Queue defender hit ragdoll until after both fighters' same-frame strikes are resolved
						defender.pendingHitRagdoll.active = true;
						defender.pendingHitRagdoll.impulseDir = impulseDir;
						defender.pendingHitRagdoll.impulseMagnitude = impulseMag;
						defender.pendingHitRagdoll.hitPart = part;

						attacker.NoteFleshHit(defender, bodyContact);
						SafeFormat(root.lastEvent, "%s hit %s (Combat, %.1f m/s): %s%s%s%s", attacker.FighterName(), defender.FighterName(), impactSpeed, BodyPartName(part), attacker.isCrosspieceJab ? ", crosspiece" : "", hasFailedParry ? ", parry failed" : "", attacker.isRiposte ? ", riposte" : "", wasCounterAttack ? ", counterattack" : "");
					}
				}
			}
		}

		// Her live strike against the dummy, which cannot parry: a hit when her weapon touches one of its spots
		void ResolveDummyStrike()
		{
			sweepTest = 0;
			sweepFraction = 1.0f;
			sweepMissedInstant = 0;
			if (!dummy || !IsStrikeLive()) return;
			Vec3 a{ 0, 0, 0 };
			Vec3 b{ 0, 0, 0 };
			float r = 0;
			if (!TryGetStrikingWorldRod(OUT a, OUT b, OUT r)) return;
			Vec3 a0 = a;
			Vec3 b0 = b;
			if (hasPrevStrikeRod && Length(a - prevStrikeA) < 1.5f && Length(b - prevStrikeB) < 1.5f)
			{
				a0 = prevStrikeA;
				b0 = prevStrikeB;
			}
			int32 best = -1;
			float bestFraction = 2.0f;
			bool bestInstant = false;
			Combat::VulnerableSpot bestSpot;
			for (int32 i = 0; i < dummy->SpotCount(); i++)
			{
				Combat::VulnerableSpot spot;
				if (!dummy->TryGetSpot(Combat::TargetSpotIndex{ i }, OUT spot)) continue;
				Vec3 c0 = spot.worldPosition;
				if (i < prevDummySpotCount) c0 = prevDummySpot[i];
				float instant = Maths::Kinematics::GetDistanceFromPointToSegment(spot.worldPosition, a, b) - r - spot.radius;
				SweepHit sweep = SweepSegmentSphere(a0, b0, a, b, r, c0, spot.worldPosition, spot.radius);
				if (instant <= 0.0f && sweep.fraction > 0.999f) sweep.fraction = 1.0f;
				if (instant <= 0.0f)
				{
					float startGap = Maths::Kinematics::GetDistanceFromPointToSegment(c0, a0, b0) - r - spot.radius;
					if (startGap <= 0.0f) sweep.fraction = 0.0f;
				}
				if (!sweep.hit && instant <= 0.0f)
				{
					sweep.hit = true;
					sweep.fraction = 1.0f;
				}
				if (sweep.hit && sweep.fraction < bestFraction)
				{
					best = i;
					bestFraction = sweep.fraction;
					bestInstant = instant <= 0.0f;
					bestSpot = spot;
				}
			}
			sweepTest = IsUnarmed() ? 4 : 1;
			if (best >= 0)
			{
				sweepFraction = bestFraction;
				sweepMissedInstant = bestInstant ? 0 : 1;
				isStrikeResolved = true;
				score.hits++;
				NoteDummySpotHit(best);
				SafeFormat(lastEvent, "%s hit the dummy: %s", FighterName(), Combat::VulnerableSpotName(bestSpot.spot));
			}
		}

		// After both fighters are posed: each one's strike against the other, or hers against the dummy

		void ResetSweepHistory()
		{
			hasPrevStrikeRod = false;
			hasPrevWeaponRod = false;
			prevCapsuleCount = 0;
			prevDummySpotCount = 0;
		}

		void RememberSweepPose()
		{
			Vec3 a{ 0, 0, 0 };
			Vec3 b{ 0, 0, 0 };
			float r = 0.0f;
			if (TryGetStrikingWorldRod(OUT a, OUT b, OUT r))
			{
				prevStrikeA = a;
				prevStrikeB = b;
				prevStrikeR = r;
				hasPrevStrikeRod = true;
			}
			else hasPrevStrikeRod = false;
			if (TryGetWorldRod(OUT a, OUT b, OUT r))
			{
				prevRodA = a;
				prevRodB = b;
				prevRodR = r;
				hasPrevWeaponRod = true;
			}
			else hasPrevWeaponRod = false;
			prevCapsuleCount = capsuleCount;
			for (int32 i = 0; i < capsuleCount && i < MAX_BODY_CAPSULES; i++)
			{
				prevCapsuleA[i] = TransformPosition(placement, capsules[i].a);
				prevCapsuleB[i] = TransformPosition(placement, capsules[i].b);
			}
			if (dummy)
			{
				prevDummySpotCount = min(dummy->SpotCount(), MAX_DUMMY_SPOTS);
				for (int32 i = 0; i < prevDummySpotCount; i++)
				{
					Combat::VulnerableSpot spot;
					if (dummy->TryGetSpot(Combat::TargetSpotIndex{ i }, OUT spot)) prevDummySpot[i] = spot.worldPosition;
				}
			}
		}

		void ResolveStrikes()
		{
			defenceSense.isStrikeIncoming = false;
			defenceSense.incomingDistance = 1.0e9f;
			reactiveDefence.strikeSeenThisFrame = false;
			if (opponent) opponent->reactiveDefence.strikeSeenThisFrame = false;
			if (isDead)
			{
				// Nothing strikes her or is struck by her while she is dead
				if (opponent) opponent->defenceSense = Combat::DefenceSense();
				ResetSweepHistory();
				if (opponent) opponent->ResetSweepHistory();
				return;
			}
			if (opponent && opponent->hasDoll && hasDoll)
			{
				bool f1Attacking = IsStrikeComing();
				bool f2Attacking = opponent->IsStrikeComing();
				pendingHitRagdoll.active = false;
				opponent->pendingHitRagdoll.active = false;
				ResolveStrike(*this, *opponent, f2Attacking);
				ResolveStrike(*opponent, *this, f1Attacking);
				NoteBladeMeeting();
				if (Root().combatRules == ECombatRulesMode::Sport)
				{
					auto keepOutAtRest = [](WeaponStage& holder, const WeaponStage& other)
					{
						if (holder.isDead || other.isDead || holder.IsStrikeLive() || !holder.HeldWeapon()) return;
						Vec3 a{ 0, 0, 0 };
						Vec3 b{ 0, 0, 0 };
						float r = 0.0f;
						if (holder.TryGetWorldRod(OUT a, OUT b, OUT r) && other.FindBodyContact(a, b, r).gap < 0.0f)
						{
							ResolveWeaponAgainstOpponent(holder, other);
						}
					};
					keepOutAtRest(*this, *opponent);
					keepOutAtRest(*opponent, *this);
				}
				if (pendingHitRagdoll.active && !isDead)
				{
					auto p = pendingHitRagdoll;
					pendingHitRagdoll.active = false;
					StartHitRagdoll(p.impulseDir, p.impulseMagnitude, p.hitPart);
				}
				if (opponent->pendingHitRagdoll.active && !opponent->isDead)
				{
					auto p = opponent->pendingHitRagdoll;
					opponent->pendingHitRagdoll.active = false;
					opponent->StartHitRagdoll(p.impulseDir, p.impulseMagnitude, p.hitPart);
				}
			}
			else
			{
				ResolveDummyStrike();
			}
			RememberSweepPose();
			if (opponent) opponent->RememberSweepPose();
		}

		void ResetToStance()
		{
			ResetAIState();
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
			ClearPhysicalCombatState();
			// The physics and balance start from the settled stance, at rest
			hasArmBody = false;
			counterTurn = counterTurnRate = 0;
			hasLastSpin = false;
			balanceShift = Vec3{ 0, 0, 0 };
			RecordIntention();
			bubbleFlash = 0.0f;
		}

		struct AttackKeyframe
		{
			WeaponPose pose;
			float swingSeconds = 0.0f;
			ESwingPhase phase = ESwingPhase::None;
			bool isSwingingPose = false;
			cstr label = "Start";
		};

		int32 BuildAttackKeyframes(OUT AttackKeyframe* outKeys, int32 capacity, OUT WeaponStance& outStance, OUT bool& outHasFrom) const
		{
			outStance = Weapons().stance;
			outHasFrom = false;
			auto* swing = Swing();
			auto* guard = Guard();
			if (!swing || capacity <= 0) return 0;

			WeaponPose startGuard;
			bool hasStartGuard = false;
			if (guard)
			{
				ResolveGuardStance(Weapons(), *guard, outStance);
				hasStartGuard = TryGetGuardPose(*guard, outStance.crouch, startGuard);
			}
			if (!hasStartGuard) startGuard = weaponPose;

			WeaponPose fromPose;
			bool hasFrom = swing->from.length() > 0 && !(guard && Eq(guard->name.c_str(), swing->from.c_str())) && TryGetPoseOfGuard(swing->from.c_str(), fromPose);
			outHasFrom = hasFrom;

			WeaponPose toPose;
			bool hasTo = swing->to.length() > 0 && TryGetPoseOfGuard(swing->to.c_str(), toPose);

			int32 n = 0;
			auto pushKey = [&](const WeaponPose& p, float t, ESwingPhase ph, bool swingingPose, cstr lbl)
			{
				if (n >= capacity) return;
				outKeys[n].pose = p;
				outKeys[n].swingSeconds = t;
				outKeys[n].phase = ph;
				outKeys[n].isSwingingPose = swingingPose;
				outKeys[n].label = lbl;
				n++;
			};

			pushKey(startGuard, 0.0f, ESwingPhase::None, false, "Start");

			float start = 0.0f;
			if (hasFrom)
			{
				start = max(0.0f, swing->approach);
				pushKey(fromPose, start, ESwingPhase::Approach, true, "Approach");
			}

			if (IsUnarmed() && swing->unarmedMove == EUnarmedMove::StraightJab && hasJabPose)
			{
				float dur = max(0.05f, swing->duration);
				float rec = max(0.05f, swing->recovery);
				pushKey(hasTo ? toPose : startGuard, start + dur, ESwingPhase::Strike, true, "Jab-Final");
				pushKey(hasTo ? toPose : startGuard, start + dur + rec, ESwingPhase::Recovery, false, "Recovery");
				return n;
			}

			if (IsUnarmed() && swing->unarmedMove == EUnarmedMove::LowKick && hasLowKickPose)
			{
				float dur = max(0.05f, swing->duration);
				float rec = max(0.05f, swing->recovery);
				pushKey(hasTo ? toPose : startGuard, start + dur, ESwingPhase::Strike, true, "Low_kick");
				pushKey(hasTo ? toPose : startGuard, start + dur + rec, ESwingPhase::Recovery, false, "Recovery");
				return n;
			}

			if (IsUnarmed() && swing->unarmedMove == EUnarmedMove::HighKick && hasHighKickPose)
			{
				float dur = max(0.05f, swing->duration);
				float rec = max(0.05f, swing->recovery);
				pushKey(hasTo ? toPose : startGuard, start + dur, ESwingPhase::Strike, true, "High-Kick-Better");
				pushKey(hasTo ? toPose : startGuard, start + dur + rec, ESwingPhase::Recovery, false, "Recovery");
				return n;
			}

			if (IsUnarmed() && swing->unarmedMove == EUnarmedMove::RoundhouseKick && hasRoundhousePoses)
			{
				float dur = max(0.05f, swing->duration);
				float rec = max(0.05f, swing->recovery);
				pushKey(hasTo ? toPose : startGuard, start + ROUNDHOUSE_PREP_SHARE * dur, ESwingPhase::Strike, true, "roundhouse-prep");
				if (hasRoundhouseMidPose)
				{
					pushKey(hasTo ? toPose : startGuard, start + ROUNDHOUSE_MID_SHARE * dur, ESwingPhase::Strike, true, "roundhouse-prep-to-final");
				}
				pushKey(hasTo ? toPose : startGuard, start + dur, ESwingPhase::Strike, true, "roundhouse-final");
				pushKey(hasTo ? toPose : startGuard, start + dur + rec, ESwingPhase::Recovery, false, "Recovery");
				return n;
			}

			float lastTime = start;
			for (int32 i = 0; i < swing->keyCount && i < MAX_SWING_KEYS; i++)
			{
				const auto& k = swing->keys[i];
				WeaponPose p;
				Vec3 hold = k.hold;
				hold.z -= outStance.crouch;
				if (!TryMakeWeaponPose(hold, k.point, k.edge, p)) continue;
				float t = start + clamp(k.time, 0.0f, max(0.0f, swing->duration));
				if (t <= lastTime) t = lastTime + 0.001f;
				pushKey(p, t, k.phase, true, SwingPhaseName(k.phase));
				lastTime = t;
			}

			float end = max(lastTime + 0.001f, start + max(0.0f, swing->duration));
			pushKey(hasTo ? toPose : startGuard, end, swing->keyCount > 0 ? ESwingPhase::FollowThrough : ESwingPhase::Strike, true, "End");
			pushKey(hasTo ? toPose : startGuard, end + max(0.001f, swing->recovery), ESwingPhase::Recovery, false, "Recovery");
			return n;
		}

		void ApplyDiscreteKeyframe()
		{
			enum { MAX_ATTACK_KEYFRAMES = MAX_SWING_KEYS + 4 };
			AttackKeyframe keys[MAX_ATTACK_KEYFRAMES];
			WeaponStance targetStance = Weapons().stance;
			bool hasFrom = false;
			keyframeCount = BuildAttackKeyframes(OUT keys, MAX_ATTACK_KEYFRAMES, OUT targetStance, OUT hasFrom);
			if (keyframeCount <= 0 || !hasDoll || isDead)
			{
				keyframeIndex = -1;
				keyframeLabel = "";
				return;
			}

			keyframeIndex = ((keyframeIndex % keyframeCount) + keyframeCount) % keyframeCount;
			const AttackKeyframe& kf = keys[keyframeIndex];

			stance = targetStance;
			posedGuardChoice = guardChoice;
			isGuardTransition = false;
			isParryPoseApplied = false;
			isStrikeResolved = false;
			fleshEffectEmitted = false;
			clashEffectEmitted = false;
			isGuardActive = false;
			hasSwingFrom = hasFrom;
			jabPrepSeconds = 0.0f;
			jabBackStep = 0.0f;
			recoilLunge = 0.0f;
			recoilSlide = 0.0f;
			hasArmBody = false;

			weaponPose = kf.pose;
			phase = kf.phase;
			swingSeconds = kf.swingSeconds;
			isSwinging = kf.isSwingingPose;
			keyframeLabel = kf.label;

			// Compute lunge and slide directly at this exact keyframe time (no time stepping)
			lunge = 0.0f;
			swingExtension = 0.0f;
			float newSlide = 0.0f;
			float lungeF = 0.0f;
			float staffLegF = 0.0f;
			auto* swing = Swing();
			if (isSwinging && swing)
			{
				float toEnd = (hasSwingFrom ? max(0.0f, swing->approach) : 0.0f) + max(0.0f, swing->duration);
				float recovery = max(0.001f, swing->recovery);
				float f = swingSeconds < toEnd ? (toEnd > 0 ? swingSeconds / toEnd : 1.0f) : 1.0f - (swingSeconds - toEnd) / recovery;
				staffLegF = swingSeconds < toEnd ? (toEnd > 0 ? swingSeconds / (0.5f * toEnd) : 1.0f) : 1.0f - (swingSeconds - toEnd) / (0.5f * recovery);
				staffLegF = Maths::SmoothStep01(clamp(staffLegF, 0.0f, 1.0f));
				f = Maths::SmoothStep01(clamp(f, 0.0f, 1.0f));
				lungeF = f;
				lunge = max(0.0f, swing->lunge) * f;
				swingExtension = f;
				newSlide = max(0.0f, swing->slide) * f;

				bool isPunch = IsUnarmed() && (swing->unarmedMove == EUnarmedMove::StraightJab || swing->unarmedMove == EUnarmedMove::Uppercut);
				if (isPunch || (IsUnarmed() && swing->unarmedMove == EUnarmedMove::LowKick && hasLowKickPose) || (IsUnarmed() && swing->unarmedMove == EUnarmedMove::RoundhouseKick && hasRoundhousePoses) || (IsUnarmed() && swing->unarmedMove == EUnarmedMove::HighKick && hasHighKickPose)) lunge = 0.0f;

				auto* heldForLunge = Weapon();
				isStaffLungeStep = heldForLunge && !heldForLunge->isUnarmed && heldForLunge->material == EWeaponMaterial::Wood && swing->slide > 0;
			}
			else
			{
				isStaffLungeStep = false;
			}

			if (isStaffLungeStep && isSwinging) lungeF = staffLegF;
			staffLegLunge = isStaffLungeStep ? (isSwinging && swing ? max(0.0f, swing->lunge) * lungeF : lunge) : lunge;
			lungeLeadLift = isStaffLungeStep ? 0.06f * 4.0f * lungeF * (1.0f - lungeF) : 0.0f;
			lungeCrouch = isStaffLungeStep ? 0.22f * lungeF : 0.0f;

			slide = newSlide;
			if (fabsf(slide - builtSlide) > 1.0e-4f)
			{
				BuildWeaponMesh();
				builtSlide = slide;
			}

			isSnapped = true;
			PoseDoll(0.0f);
			UpdateDresser(0.0f);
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
			if (!host)
			{
				fighterHairstyles[0] = config.mainHairstyle;
				fighterHairstyles[1] = config.opponentHairstyle;
			}
			footwork = nullptr; // Made again from the new settings when the AI mode next runs
			fighter = nullptr;
			if (isAIMode) EnsureFighter();
			error = "";
			weaponIndex = -1;
			opponentWeaponIndex = -1;
			guardCount = swingCount = 0;
			guardChoice = swingChoice = -1;
			if (wasActive) Activate();
		}

		void Activate() override
		{
			DestroyEntities();
			isActive = true;
			if (!host) ClearCombatEffects(); // A new scene or a reset fight starts without the cuts of the last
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

			if (!host)
			{
				BuildFloorMesh();
				floorId = CreateBody(Matrix4x4::Identity(), FLOOR_MESH);
			}

			int32 keep = weaponIndex >= 0 ? weaponIndex : 0;
			int32 keepGuard = guardChoice;
			int32 keepSwing = swingChoice;
			ChooseWeapon(keep);
			if (keepGuard >= 0 && keepGuard < guardCount) guardChoice = keepGuard;
			if (keepSwing >= 0 && keepSwing < swingCount) swingChoice = keepSwing;
			weaponId = CreateBody(Matrix4x4::Identity(), weaponMesh);
			platform.graphics.meshes.SetShadowCasting(to_fstring(weaponMesh), true);

			capsuleCount = 0;
			solve = WeaponSolveResult();
			BuildVolumesMesh();
			volumesId = CreateBody(placement, volumesMesh);
			platform.graphics.meshes.SetShadowCasting(to_fstring(volumesMesh), false);

			if (!host && !hasDummyModeSet) dummyMode = Weapons().dummy.mode;
			CreateDummy();
			PlaceFighters();
			gaze = Combat::CreateGazeScheduler(Weapons().gaze);
			approach = Combat::CreateCombatApproach(Weapons().attack.balance);
			exchange = Combat::CreateCombatExchange(Weapons().exchange);
			if (aggression >= 0) exchange->SetAggression(aggression);
			SyncExchangeStandOff();
			defence = Combat::CreateCombatDefence(Weapons().parry);
			score = Combat::CombatScore();
			lastEvent[0] = 0;
			isWithdrawing = false;
			restoringGuardSpacing = false;
			exchangeCommand = Combat::ExchangeCommand();
			if (Weapons().fighter.seed != 0) attackRng.Seed(Weapons().fighter.seed + 1);
			gazeSpot = Combat::TargetSpotIndex::Invalid();

			if (config.doll.path.length() > 0)
			{
				CreateDoll();
			}
			else if (error.length() == 0)
			{
				error = "The config has no doll";
				if (!isHotReloadingDoll) Throw(0, "%s", error.c_str());
			}

			ApplyTransparency();
			ResetToStance();
			GiveDollToDresser();
			UpdateDresser();
			RebuildArmour();
			RebuildCustomHair();
			if (!host)
			{
				if (dummyMode == ESparringMode::Opponent) CreateOpponent();
				UpdateTargetView();
				RebuildSceneList();
				isCameraSettled = false; // The new scene: the camera starts where it frames her
				UpdateCamera(0);
				SetLights();
			}
		}

		void Deactivate() override
		{
			DestroyEntities();
			isActive = false;
			if (!host) platform.graphics.renderer.Particles().ClearPlasma();
			isKeyframeMode = false;
			keyframeIndex = 0;
			keyframeCount = 0;
			keyframeLabel = "";
		}

		bool IsActive() const override
		{
			return isActive;
		}

		void Update(Seconds dt) override
		{
			if (!isActive) return;
			isPosedSkinCurrent = false;
			if (opponent) opponent->isPosedSkinCurrent = false;
			float realDt = clamp((float)dt, 0.0f, 0.1f);
			float simDt = realDt * clamp(timeScale, 0.0f, 1.0f);
			RestoreCollapsedHead();
			if (opponent) opponent->RestoreCollapsedHead();
			if (bubbleFlash > 0.0f) bubbleFlash = max(0.0f, bubbleFlash - realDt * 1.8f);
			if (opponent && opponent->bubbleFlash > 0.0f) opponent->bubbleFlash = max(0.0f, opponent->bubbleFlash - realDt * 1.8f);
			if (!isKeyframeMode && simDt > 0.0f)
			{
				if (!host && combatEffects) combatEffects->SetSettings(config.effects); // So the points made this frame already use the FX settings, MaxParticles included
				if (dummy)
				{
					dummy->Advance(simDt);
					auto dummyBody = API::ForIBodyComponent::Get(dummyId);
					if (dummyBody) dummyBody->SetModelMatrix(dummy->DummyToWorld());
				}
				StepFighter(simDt);
				if (opponent) opponent->StepFighter(simDt);
				ResolveStrikes();
				if (!host && opponent && opponent->hasDoll)
				{
					UpdateCutTrack();
					opponent->UpdateCutTrack();
				}
				if (!host && combatEffects) combatEffects->Advance(simDt, *this);
				if (!host && combatEffects && !(combatRecorder && combatRecorder->IsRecording())) combatEffects->DiscardNewEvents();
				if (!host && combatRecorder && combatRecorder->IsRecording())
				{
					CaptureRecordedFrame(simDt);
				}
			}
			// Strikes can start a ragdoll after both fighters were posed. Put the carried hair on the final pose before the first person camera collapses the head
			if (!host && editorHair.kind != EHairEditorCarry::None) PlaceCustomHair();
			UpdateCamera(realDt);
			UpdateLights();
			SubmitCombatEffects();
		}

		// Her weapon, or the opponent's: the new weapon's guards and swings, its attack under way and its parry dropped, and its guard taken at once
		void ChangeWeapon(int32 index)
		{
			if (isAttacking) EndAttack();
			ResetDummySpots();
			if (defence) defence->Cancel();
			isGuardActive = false;
			isParryPoseApplied = false;
			isStrikeResolved = false;
			fleshEffectEmitted = false;
			clashEffectEmitted = false;
			isGuardTransition = false;
			isCrosspieceJab = false;
			tooCloseSeconds = 0.0f;
			ChooseWeapon(index);
			Root().SyncSpacingForWeapons();
			if (isActive) Root().RebuildSceneList();
			isSnapped = false;
		}

		// Her weapon alone; in the Opponent mode the opponent keeps its own (CycleOpponentWeapon)
		void CycleWeapon(int32 delta) override
		{
			if (isKeyframeMode || Weapons().weaponCount == 0) return;
			ChangeWeapon(weaponIndex + delta);
		}

		void CycleOpponentWeapon(int32 delta) override
		{
			if (host || !opponent || Weapons().weaponCount == 0) return;
			opponent->ChangeWeapon(opponent->weaponIndex + delta);
			opponentWeaponIndex = opponent->weaponIndex;
		}

		void ToggleKill() override
		{
			if (host || !isActive || isKeyframeMode) return;
			if (isDead) Revive();
			else Kill();
		}

		void CycleGuard(int32 delta) override
		{
			if (isKeyframeMode) return;
			isSwinging = false;
			guardChoice = Cycle(guardChoice, guardCount, delta);
		}

		void CycleSwing(int32 delta) override
		{
			if (isKeyframeMode) return;
			isSwinging = false;
			swingChoice = Cycle(swingChoice, swingCount, delta);
		}


		// ---- Unarmed attack choice, punch tracking and footwork for a better attack (RD-118) ----

		static constexpr float PUNCH_LEAD_MAX_SECONDS = 0.35f;    // The most of the target's motion ahead that a punch leads
		static constexpr float PUNCH_LEAD_MAX_METRES = 0.30f;     // And the most it leads it by
		static constexpr float PUNCH_AIM_SPEED = 3.0f;            // Metres a second the punch's aim may move, so the fist never swerves
		static constexpr float DUMMY_FLASH_COLOUR_SECONDS = 0.25f; // Each colour of the flash when every dummy spot is green
		static constexpr float KICK_CONTACT_PAST_ANKLE = 0.10f;    // The scored kick segment runs from the knee to this far past the ankle, along the shin
		static constexpr float KICK_AIM_MAX_SHIFT = 0.30f;        // The furthest the kicking ankle is moved from its authored pose to reach the spot, metres
		static constexpr float KICK_AIM_START_SHARE = 0.45f;      // The aim starts this far through the swing, as a share of the time to the strike
		static constexpr float KICK_AIM_FULL_SHARE = 0.80f;       // And is fully applied this far through, before the aim commits
		static constexpr float KICK_RANGE_MARGIN = 0.04f;         // Short of her furthest reach, so the kick lands with a little to spare
		static constexpr float KICK_MIN_DISTANCE = 0.30f;         // Nearer than this to its spot a kick has no room
		static constexpr float PUNCH_COMMIT_SECONDS = 0.04f;      // The aim stops correcting this long before contact, so a late dodge can still make the punch miss
		static constexpr float PUNCH_MAX_OFF_LINE_DEG = 40.0f;    // The furthest off straight ahead a punch is aimed
		static constexpr float STRIKE_THROUGH_METRES = 0.10f;      // An unarmed strike aims this far past the spot, along its attack vector
		static constexpr float PUNCH_KNUCKLE_AHEAD = 0.07f;       // From the wrist to the knuckles of the closed fist, along the forearm
		static constexpr float PUNCH_MAX_EXTENSION = 0.985f;      // Of the arm's length: the elbow never locks straight
		static constexpr float PUNCH_SHOULDER_AIM_DEG = 12.0f;    // The most the chest turns to bring the shoulder behind a punch aimed off the line
		static constexpr float UNARM_MAKE_ROOM_FOR_KICK = 0.15f;   // The chance, when a punch can land but a kick is only too close, that she steps back to make room for the kick
		static constexpr float UNARM_ROOM_MAX_SECONDS = 0.7f;     // The longest she steps back or in to make room for a chosen attack before she attacks with what she can
		static constexpr float UNARM_ROOM_MARGIN = 0.04f;         // Room past the least distance of an attack before she stops stepping back for it
		static constexpr float UNARM_ANGLE_MARGIN_DEG = 6.0f;     // And degrees inside its widest angle
		static constexpr float UNARM_MAX_OFF_ANGLE_DEG = 45.0f;   // A target further off her facing than this is not attacked

		struct UnarmedMoveRange
		{
			float weight = 1.0f;       // How often the move is picked among those that can land
			float minDistance = 0.0f;  // Nearer than this to its spot, the move has no room
			float reachBonus = 0.0f;   // Past the swing's Reach, by the step or lunge into it
			float maxAngleDeg = 35.0f; // The furthest off her facing the spot may be
		};

		static UnarmedMoveRange UnarmedRangeOf(EUnarmedMove move)
		{
			switch (move)
			{
			case EUnarmedMove::StraightJab:     return UnarmedMoveRange{ 2.4f, 0.25f, 0.14f, 35.0f };
			case EUnarmedMove::Uppercut:        return UnarmedMoveRange{ 1.5f, 0.16f, 0.0f, 30.0f };
			case EUnarmedMove::LowKick:         return UnarmedMoveRange{ 1.6f, KICK_MIN_DISTANCE, 0.0f, 35.0f };
			case EUnarmedMove::RoundhouseKick:  return UnarmedMoveRange{ 1.8f, KICK_MIN_DISTANCE, 0.0f, 40.0f };
			case EUnarmedMove::HighKick:        return UnarmedMoveRange{ 0.7f, KICK_MIN_DISTANCE, 0.0f, 35.0f };
			default:                            return UnarmedMoveRange{ 0.0f, 0.0f, 0.0f, 0.0f };
			}
		}

		static bool IsUnarmedKickMove(EUnarmedMove move)
		{
			return move == EUnarmedMove::LowKick || move == EUnarmedMove::RoundhouseKick || move == EUnarmedMove::HighKick;
		}

		enum class EUnarmedFit : int32 { Fits, TooFar, TooClose, OffAngle, NoSpot };

		// The spot a move goes for: the one she looks at if the move is meant for it, else the nearest of the spots it is meant for
		bool TryGetUnarmedMoveSpot(int32 profile, Combat::TargetSpotIndex gazeIdx, OUT Combat::TargetSpotIndex& spotIndex, OUT Combat::VulnerableSpot& spot) const
		{
			auto* target = Target();
			if (!target || profile < 0 || profile >= profileCount) return false;
			const auto& targets = attackProfiles[profile].targets;
			Combat::VulnerableSpot g;
			if (target->TryGetSpot(gazeIdx, OUT g) && (targets.bits == 0 || Combat::HasSpot(targets, g.spot)))
			{
				spotIndex = gazeIdx;
				spot = g;
				return true;
			}
			if (IsDummySpotMode() && target->TryGetSpot(gazeIdx, OUT g))
			{
				// The chosen red spot stays the target: a move not meant for it is not used, unless no move is meant for that spot,
				// when the move whose own spot is nearest to it is used and still aimed at it
				if (AnyAttackMeantFor(g.spot)) return false;
				spotIndex = gazeIdx;
				spot = g;
				return true;
			}
			float best = 1.0e9f;
			bool found = false;
			float travel = footwork ? footwork->Travel() : 0.0f;
			for (int32 si = 0; si < target->SpotCount(); si++)
			{
				Combat::TargetSpotIndex cand{ si };
				Combat::VulnerableSpot cs;
				if (!target->TryGetSpot(cand, OUT cs)) continue;
				if (targets.bits != 0 && !Combat::HasSpot(targets, cs.spot)) continue;
				float dx = cs.worldPosition.x - travel;
				float d = dx * dx + cs.worldPosition.y * cs.worldPosition.y;
				if (d < best)
				{
					best = d;
					spotIndex = cand;
					spot = cs;
					found = true;
				}
			}
			return found;
		}

		bool IsDummySpotMode() const
		{
			return !host && dummy != nullptr && dummyMode == ESparringMode::Dummy;
		}

		void ResetDummySpots()
		{
			for (int32 i = 0; i < MAX_DUMMY_SPOTS; i++)
			{
				dummySpotHit[i] = false;
				dummySpotMisses[i] = 0;
			}
			dummyFlashSeconds = -1.0f;
			dummySkipSpot = -1;
			dummyChosenSpot = -1;
			dummyAttackHit = false;
			dummySpotMeshDirty = true;
		}

		// Advances the flash on simulation time: three red and green flashes, 0.25 s a colour, then every spot is red again
		void AdvanceDummySpotFlash(float dt)
		{
			if (dummySpotMeshDirty)
			{
				dummySpotMeshDirty = false;
				if (dummy) BuildDummyMesh();
			}
			if (dummyFlashSeconds < 0.0f) return;
			int32 before = (int32)(dummyFlashSeconds / DUMMY_FLASH_COLOUR_SECONDS);
			dummyFlashSeconds += max(0.0f, dt);
			if (dummyFlashSeconds >= 6.0f * DUMMY_FLASH_COLOUR_SECONDS)
			{
				ResetDummySpots();
				dummySpotMeshDirty = false;
				if (dummy) BuildDummyMesh();
				return;
			}
			if ((int32)(dummyFlashSeconds / DUMMY_FLASH_COLOUR_SECONDS) != before && dummy) BuildDummyMesh();
		}

		// A scored hit on the dummy: the spot it landed on turns green, whichever was aimed at
		void NoteDummySpotHit(int32 spotIndex)
		{
			if (!IsDummySpotMode() || spotIndex < 0 || spotIndex >= MAX_DUMMY_SPOTS) return;
			dummyAttackHit = true;
			if (dummyChosenSpot >= 0 && dummyChosenSpot < MAX_DUMMY_SPOTS) dummySpotMisses[dummyChosenSpot] = 0;
			if (!dummySpotHit[spotIndex])
			{
				dummySpotHit[spotIndex] = true;
				if (dummy) BuildDummyMesh();
			}
			bool allHit = true;
			for (int32 i = 0; dummy && i < dummy->SpotCount() && i < MAX_DUMMY_SPOTS; i++)
			{
				if (!dummySpotHit[i]) allHit = false;
			}
			if (allHit && dummyFlashSeconds < 0.0f) dummyFlashSeconds = 0.0f;
		}

		// Whether any attack of hers, armed or unarmed, is meant for this spot
		bool AnyAttackMeantFor(Combat::EVulnerableSpot spot) const
		{
			for (int32 pi = 0; pi < profileCount; pi++)
			{
				const auto& targets = attackProfiles[pi].targets;
				if (targets.bits == 0 || Combat::HasSpot(targets, spot)) return true;
			}
			return false;
		}

		// Dummy mode: a red spot, picked uniformly, passed over if it was missed twice running and another red spot is left
		Combat::TargetSpotIndex PickRedDummySpot()
		{
			if (!dummy) return Combat::TargetSpotIndex::Invalid();
			int32 red[MAX_DUMMY_SPOTS];
			int32 count = 0;
			int32 allRed[MAX_DUMMY_SPOTS];
			int32 allCount = 0;
			for (int32 i = 0; i < dummy->SpotCount() && i < MAX_DUMMY_SPOTS; i++)
			{
				if (dummySpotHit[i]) continue;
				allRed[allCount++] = i;
				if (i != dummySkipSpot) red[count++] = i;
			}
			if (count == 0)
			{
				for (int32 i = 0; i < allCount; i++) red[count++] = allRed[i];
			}
			dummySkipSpot = -1;
			if (count == 0) return Combat::TargetSpotIndex::Invalid();
			int32 pick = (int32)(Random::NextFloat(attackRng, 0.0f, 1.0f) * (float)count);
			if (pick >= count) pick = count - 1;
			return Combat::TargetSpotIndex{ red[pick] };
		}

		// The authored final pose of an unarmed kick, for the rear leg that kicks, or null if it is not loaded
		const LowKickKeyframeVariant* KickFinalPose(EUnarmedMove move, OUT int32& kickLeg, OUT int32& supportLeg) const
		{
			bool isLeftLead = stance.lead == EWeaponHand::Left;
			int32 leadIdx = isLeftLead ? 0 : 1;
			kickLeg = 1 - leadIdx;
			supportLeg = leadIdx;
			if (move == EUnarmedMove::LowKick) return hasLowKickPose && lowKickVariants[kickLeg].isValid ? &lowKickVariants[kickLeg] : nullptr;
			if (move == EUnarmedMove::HighKick) return hasHighKickPose && highKickVariants[kickLeg].isValid ? &highKickVariants[kickLeg] : nullptr;
			if (move == EUnarmedMove::RoundhouseKick) return hasRoundhousePoses && roundhouseFinalVariants[kickLeg].isValid ? &roundhouseFinalVariants[kickLeg] : nullptr;
			return nullptr;
		}

		// Where the kick's contact point is in her facing space when the authored final pose is placed with its support ankle on her stance support foot
		bool TryGetKickAuthoredContact(EUnarmedMove move, OUT Vec3& contact, OUT Vec3& hip) const
		{
			int32 kickLeg = 0;
			int32 supportLeg = 0;
			const LowKickKeyframeVariant* kf = KickFinalPose(move, OUT kickLeg, OUT supportLeg);
			if (!kf) return false;
			bool isLeftLead = stance.lead == EWeaponHand::Left;
			Vec3 foot = isLeftLead ? stance.leadFoot : stance.rearFoot;
			if (IsAIOn())
			{
				float outward = foot.y >= 0 ? 1.0f : -1.0f;
				foot.x += footPose.leadFootShift.x;
				foot.y += footPose.leadFootShift.y + outward * footPose.spread;
			}
			Vec3 offset = foot - kf->anklePos[supportLeg];
			// The support ankle is placed at its bind height, as the kick pose is placed when it is drawn
			auto* bodyPose = BodyPose();
			offset.z = (bodyPose && footBones[supportLeg] >= 0 ? bodyPose->GetBindWorld(footBones[supportLeg]).GetPosition().z : 0.0f) - kf->anklePos[supportLeg].z;
			contact = kf->kickContact[kickLeg] + offset;
			hip = kf->kickHipPos[kickLeg] + offset;
			// The support foot's shift carries her travel, so the contact is ahead of where she was placed. Her reach is measured from where she is now,
			// as the distance to the spot is, so take her travel off: otherwise her reach grew as she closed and a kick started from far away
			float travel = footwork ? footwork->Travel() : 0.0f;
			contact.x -= travel;
			hip.x -= travel;
			return true;
		}

		// The furthest ahead of her origin the kick's contact can reach on a spot, from the authored pose moved by at most KICK_AIM_MAX_SHIFT,
		// and with the leg no longer than its length: model-derived from the loaded pose and the leg
		float KickForwardReach(EUnarmedMove move, cr_vec3 spot) const
		{
			Vec3 contact{ 0, 0, 0 };
			Vec3 hip{ 0, 0, 0 };
			if (!TryGetKickAuthoredContact(move, OUT contact, OUT hip)) return -1.0f;
			int32 kickLeg = 0;
			int32 supportLeg = 0;
			KickFinalPose(move, OUT kickLeg, OUT supportLeg);
			// The contact is a little past the ankle, so the hip can put it this far away
			float legReach = legLengths[kickLeg] * 0.97f + KICK_CONTACT_PAST_ANKLE;
			float dy = spot.y - hip.y;
			float dz = spot.z - hip.z;
			float across = dy * dy + dz * dz;
			float ahead = across < legReach * legReach ? sqrtf(legReach * legReach - across) : 0.0f;
			float byLeg = hip.x + ahead;
			// The authored contact, plus the aim's shift towards the spot, but never beyond the leg
			Vec3 toSpot = spot - contact;
			float len = Length(toSpot);
			Vec3 shifted = contact;
			if (len > 1.0e-4f) shifted = contact + toSpot * (min(len, KICK_AIM_MAX_SHIFT) / len);
			float byPose = shifted.x;
			return min(byLeg, max(byPose, contact.x)) - KICK_RANGE_MARGIN;
		}

		// The unit direction of an unarmed strike at the spot, in her facing space: forward if it is degenerate
		Vec3 StrikeVector(EUnarmedMove move, cr_vec3 spot) const
		{
			const Vec3 forward{ 1, 0, 0 };
			Vec3 v = forward;
			auto* bodyPose = BodyPose();
			if (move == EUnarmedMove::StraightJab || move == EUnarmedMove::Uppercut)
			{
				int32 leadIdx = stance.lead == EWeaponHand::Left ? 0 : 1;
				int32 arm = move == EUnarmedMove::StraightJab ? leadIdx : 1 - leadIdx;
				if (isSwinging && unarmedState.isActive && unarmedState.move == move && unarmedState.punchArm >= 0 && unarmedState.punchArm < 2) arm = unarmedState.punchArm;
				if (bodyPose && shoulderBones[arm] >= 0 && shoulderBones[arm] < bodyPose->BoneCount())
				{
					Vec3 shoulder = (lastModel * bodyPose->GetBoneWorld(shoulderBones[arm])).GetPosition();
					if (move == EUnarmedMove::StraightJab)
					{
						v = spot - shoulder;
					}
					else
					{
						// The uppercut's arc arrives along the line from its loaded position below to the spot: mostly up and slightly forward
						float loadZ = max(shoulder.z - 0.34f, min(shoulder.z - 0.22f, spot.z - 0.20f));
						float rise = max(0.20f, spot.z - loadZ);
						float ahead = clamp(spot.x - (shoulder.x + 0.10f), 0.0f, 0.35f * rise);
						v = Vec3{ ahead, 0.0f, rise };
					}
				}
			}
			else if (IsUnarmedKickMove(move))
			{
				int32 kickLeg = 0;
				int32 supportLeg = 0;
				const LowKickKeyframeVariant* fin = KickFinalPose(move, OUT kickLeg, OUT supportLeg);
				Vec3 finalRel{ 0, 0, 0 };
				Vec3 startRel{ 0, 0, 0 };
				bool have = false;
				if (fin)
				{
					finalRel = fin->kickContact[kickLeg] - fin->kickHipPos[kickLeg];
					if (move == EUnarmedMove::RoundhouseKick && roundhousePrepVariants[kickLeg].isValid)
					{
						const auto& prep = roundhousePrepVariants[kickLeg];
						startRel = prep.kickContact[kickLeg] - prep.kickHipPos[kickLeg];
						Vec3 chord = finalRel - startRel;
						Vec3 radial = NormalizeOr(finalRel, forward);
						// The tangent of the sweep round her hip where it arrives: across and forward
						v = chord - radial * Dot(chord, radial);
						have = true;
					}
					else if (bodyPose && hipBones[kickLeg] >= 0 && kneeBones[kickLeg] >= 0 && footBones[kickLeg] >= 0)
					{
						// A kick saved as one pose rises from the stance: the way from the bind-pose foot to the authored final contact
						Vec3 ankle = bodyPose->BindOrigin(footBones[kickLeg]);
						Vec3 knee = bodyPose->BindOrigin(kneeBones[kickLeg]);
						Matrix4x4 heading = Maths::GetHeadingMatrix(config.doll.modelForward, Degrees{ 0 }, Vec3{ 0, 0, 0 });
						Vec3 start = ankle + NormalizeOr(ankle - knee, Vec3{ 1, 0, 0 }) * KICK_CONTACT_PAST_ANKLE - bodyPose->BindOrigin(hipBones[kickLeg]);
						startRel = TransformDirection(heading, start);
						v = finalRel - startRel;
						have = true;
					}
				}
				if (!have) v = forward;
			}
			float len = Length(v);
			return len > 1.0e-4f ? v * (1.0f / len) : forward;
		}

		// How much nearer she must be to reach the point behind the spot: the forward part of the strike through it. Shared by the fit check, the approach and the last gate
		float StrikeThroughForward(EUnarmedMove move, cr_vec3 spot) const
		{
			if (!IsAIOn() || !IsUnarmed() || move == EUnarmedMove::None) return 0.0f;
			return max(0.0f, StrikeVector(move, spot).x) * STRIKE_THROUGH_METRES;
		}

		// The attack profile the approach closes to: for an unarmed kick, its reach is the kick's own, from its authored pose and leg.
		// Every AI unarmed strike closes far enough to reach past the spot to its through point
		Combat::AttackProfile ApproachProfileFor(int32 k, cr_vec3 spot) const
		{
			Combat::AttackProfile p = attackProfiles[k];
			if (IsUnarmed() && k >= 0 && k < profileCount)
			{
				auto move = Weapons().swings[swingIndices[attackProfiles[k].id]].unarmedMove;
				if (IsUnarmedKickMove(move))
				{
					float kickReach = KickForwardReach(move, spot);
					if (kickReach > 0.0f) p.strikeReach = kickReach;
				}
				p.strikeReach = max(0.05f, p.strikeReach - StrikeThroughForward(move, spot));
			}
			return p;
		}

		// Progress of an unarmed strike to its through point: speeding up over the first 80% of the time, so it crosses the spot fast,
		// then slowing only over the last part as it arrives at the through point
		static float StrikeThroughTiming(float u)
		{
			u = clamp(u, 0.0f, 1.0f);
			constexpr float SPLIT = 0.80f;
			if (u <= SPLIT) return u * u / SPLIT;
			float rest = (1.0f - u) / (1.0f - SPLIT);
			return 1.0f - (1.0f - SPLIT) * rest * rest;
		}

		// Whether the move can land on its spot from where she stands, judging where the spot will be when the strike arrives
		EUnarmedFit UnarmedMoveFit(int32 profile, cr_vec3 spot, bool relaxed) const
		{
			const auto& sw = Weapons().swings[swingIndices[attackProfiles[profile].id]];
			UnarmedMoveRange range = UnarmedRangeOf(sw.unarmedMove);
			float travel = footwork ? footwork->Travel() : 0.0f;
			Vec3 predicted = spot;
			if (hasPunchSpotSample)
			{
				float lead = clamp(attackProfiles[profile].commitSeconds, 0.0f, PUNCH_LEAD_MAX_SECONDS);
				Vec3 ahead = punchSpotVelocity * lead;
				float len = Length(ahead);
				if (len > PUNCH_LEAD_MAX_METRES) ahead = ahead * (PUNCH_LEAD_MAX_METRES / len);
				predicted = predicted + ahead;
			}
			float dx = predicted.x - travel;
			float dy = predicted.y;
			float distance = sqrtf(dx * dx + dy * dy);
			float angle = fabsf(Degrees(Radians{ atan2f(dy, dx) }).degrees);
			float slack = relaxed ? UNARM_ROOM_MARGIN : 0.0f;
			float angleSlack = relaxed ? UNARM_ANGLE_MARGIN_DEG : 0.0f;
			if (dx <= 0.0f || angle > min(UNARM_MAX_OFF_ANGLE_DEG, range.maxAngleDeg) + angleSlack) return EUnarmedFit::OffAngle;
			float reach = attackProfiles[profile].strikeReach + range.reachBonus + Weapons().attack.balance.rangeTolerance;
			if (IsUnarmedKickMove(sw.unarmedMove))
			{
				float kickReach = KickForwardReach(sw.unarmedMove, predicted);
				if (kickReach > 0.0f) reach = kickReach;
			}
			reach -= StrikeThroughForward(sw.unarmedMove, predicted);
			if (distance > reach + slack) return EUnarmedFit::TooFar;
			if (distance < range.minDistance - slack) return EUnarmedFit::TooClose;
			return EUnarmedFit::Fits;
		}

		// Picks an unarmed attack by weight among those that can land from here. If none can, picks one to make room for:
		// roomToMake is +1 to step in (too far), -1 to step back (too close or too far round), 0 if nothing can be made to land.
		// Returns the profile, or -1
		int32 ChooseUnarmedAttack(int32 candidate, Combat::TargetSpotIndex gazeIdx, OUT Combat::TargetSpotIndex& spotIndex, OUT int32& roomToMake)
		{
			roomToMake = 0;
			int32 fits[MAX_SWINGS];
			float fitWeight[MAX_SWINGS];
			int32 fitCount = 0;
			float fitTotal = 0.0f;
			int32 roomProfile = -1;
			Combat::TargetSpotIndex roomSpot = Combat::TargetSpotIndex::Invalid();
			float roomWeight = -1.0f;
			int32 roomDir = 0;
			int32 crampedKick = -1;          // A kick that only lacks room, the likeliest of them
			Combat::TargetSpotIndex crampedSpot = Combat::TargetSpotIndex::Invalid();
			float crampedWeight = 0.0f;
			float travel = footwork ? footwork->Travel() : 0.0f;
			bool canStepBack = travel > BehindTravelLimit() + 0.05f;

			for (int32 pi = 0; pi < profileCount; pi++)
			{
				const auto& sw = Weapons().swings[swingIndices[attackProfiles[pi].id]];
				UnarmedMoveRange range = UnarmedRangeOf(sw.unarmedMove);
				if (range.weight <= 0.0f) continue;
				Combat::TargetSpotIndex si = Combat::TargetSpotIndex::Invalid();
				Combat::VulnerableSpot spot;
				if (!TryGetUnarmedMoveSpot(pi, gazeIdx, OUT si, OUT spot)) continue;
				float w = range.weight * clamp(sw.frequency, 0.0f, 1.0f);
				if (pi == candidate) w *= 1.5f; // The fighter's own pick is favoured a little
				EUnarmedFit fit = UnarmedMoveFit(pi, spot.worldPosition, false);
				if (fit == EUnarmedFit::Fits)
				{
					fits[fitCount] = pi;
					fitWeight[fitCount] = w;
					fitCount++;
					fitTotal += w;
					continue;
				}
				if (fit == EUnarmedFit::NoSpot) continue;
				int32 dir = fit == EUnarmedFit::TooFar ? 1 : -1;
				if (dir < 0 && !canStepBack) continue;
				if (fit == EUnarmedFit::TooClose && IsUnarmedKickMove(sw.unarmedMove))
				{
					if (w > crampedWeight) { crampedWeight = w; crampedKick = pi; crampedSpot = si; }
				}
				float dx = spot.worldPosition.x - travel;
				float distance = sqrtf(dx * dx + spot.worldPosition.y * spot.worldPosition.y);
				float gap = fit == EUnarmedFit::TooFar ? distance - (attackProfiles[pi].strikeReach + range.reachBonus) : (fit == EUnarmedFit::TooClose ? range.minDistance - distance : 0.5f);
				// The attack she can most nearly make room for, weighted by how often it is wanted
				float roomScore = w / (0.25f + max(0.0f, gap));
				if (roomScore > roomWeight)
				{
					roomWeight = roomScore;
					roomProfile = pi;
					roomSpot = si;
					roomDir = dir;
				}
			}

			// Even when a punch can land, she sometimes steps back to make room for a kick that is only too close, so kicks come up in a bout
			if (fitCount > 0 && crampedKick >= 0 && canStepBack && Random::NextFloat(attackRng, 0.0f, 1.0f) < UNARM_MAKE_ROOM_FOR_KICK)
			{
				roomToMake = -1;
				spotIndex = crampedSpot;
				return crampedKick;
			}

			if (fitCount > 0)
			{
				float pick = Random::NextFloat(attackRng, 0.0f, 1.0f) * fitTotal;
				int32 chosen = fits[fitCount - 1];
				for (int32 i = 0; i < fitCount; i++)
				{
					if (pick <= fitWeight[i]) { chosen = fits[i]; break; }
					pick -= fitWeight[i];
				}
				Combat::VulnerableSpot spot;
				if (TryGetUnarmedMoveSpot(chosen, gazeIdx, OUT spotIndex, OUT spot)) return chosen;
			}
			if (roomProfile >= 0)
			{
				roomToMake = roomDir;
				spotIndex = roomSpot;
				return roomProfile;
			}
			return -1;
		}

		// Steps back to make room for the chosen attack, until there is room, the time is up, or she can go back no further. True while she is still making room
		bool AdvanceUnarmedRoom(float dt)
		{
			if (unarmedRoomProfile < 0) return false;
			unarmedRoomSeconds += max(0.0f, dt);
			auto* target = Target();
			Combat::VulnerableSpot spot;
			bool haveSpot = target && unarmedRoomProfile < profileCount && target->TryGetSpot(unarmedRoomSpot, OUT spot);
			bool done = !haveSpot || !IsUnarmed() || unarmedRoomSeconds >= UNARM_ROOM_MAX_SECONDS || isSwinging;
			if (!done)
			{
				EUnarmedFit fit = UnarmedMoveFit(unarmedRoomProfile, spot.worldPosition, true);
				if (fit == EUnarmedFit::Fits) done = true;
				else if (unarmedRoomDir > 0) done = true; // Too far: the attack's own approach closes the distance
				else if (footwork->Travel() <= BehindTravelLimit() + 0.05f) done = true;
				else if (IsBeyondGuardBand()) done = true; // Making room never takes her back past the guard band
			}
			if (!done)
			{
				if (!footwork->IsBusy() && canSwitchIntention)
				{
					if (footwork->TryStart(EFighterMove::Retreat))
					{
						lastMove = EFighterMove::Retreat;
						rootTrace.separation = true;
						intentionClock = 0.0f;
						canSwitchIntention = false;
					}
				}
				return true;
			}

			int32 profile = unarmedRoomProfile;
			Combat::TargetSpotIndex si = unarmedRoomSpot;
			unarmedRoomProfile = -1;
			unarmedRoomSeconds = 0.0f;
			if (!haveSpot || isSwinging || isAttacking) return false;
			if (UnarmedMoveFit(profile, spot.worldPosition, true) != EUnarmedFit::Fits)
			{
				// Still no room for it: take whatever lands from here
				int32 room = 0;
				profile = ChooseUnarmedAttack(-1, gazeSpot, OUT si, OUT room);
				if (profile < 0 || room != 0) return false;
			}
			char result[32] = "";
			StartUnarmedAttack(profile, si, IN OUT result);
			return false;
		}

		// Starts the attack of a profile on a spot, as TryStartAttack does once it has chosen
		void StartUnarmedAttack(int32 k, Combat::TargetSpotIndex si, IN OUT char(&attackResult)[32])
		{
			auto* target = Target();
			Combat::VulnerableSpot spot;
			if (!target || !approach || k < 0 || k >= profileCount || !target->TryGetSpot(si, OUT spot))
			{
				SafeFormat(attackResult, "Failed: no target spot");
				return;
			}
			attackSpot = si;
			attackProfile = k;
			swingChoice = attackProfiles[k].id;
			auto sense = ApproachSenseOf(spot.worldPosition);
			float distance = Combat::GetDistanceAlongFacing(sense.base, spot.worldPosition, sense.facing);
			Combat::CombatBalanceSettings attackBalance = AttackBalanceFor(k);
			approach->SetSettings(attackBalance);
			approach->Start(ApproachProfileFor(k, spot.worldPosition), sense);
			isAttacking = true;
			isAttackLaunched = false;
			attackClock = 0;
			targetDistance = distance;
			approachPhase = approach->Phase();
			attackEntry = Combat::ChooseAttackEntry(distance, attackProfiles[k], attackBalance);
			if (gaze) gaze->Lock(attackSpot);
			gazeSpot = attackSpot;
			isRiposte = exchangeCommand.isRiposte;
			if (isRiposte) score.ripostes++;
			if (exchange) exchange->OnAttackStarted();
			punchAimActive = false;
			SafeFormat(attackResult, "Attack Started");
		}

		// Follows the live spot of the attack, for the lead of a punch and for judging where a moving target will be
		void TrackPunchSpot(float dt)
		{
			auto* target = Target();
			Combat::VulnerableSpot spot;
			if (!IsAIOn() || !IsUnarmed() || !target || !target->TryGetSpot(isAttacking ? attackSpot : gazeSpot, OUT spot))
			{
				hasPunchSpotSample = false;
				punchSpotVelocity = Vec3{ 0, 0, 0 };
				return;
			}
			if (hasPunchSpotSample && dt > 1.0e-4f && punchSpotSampleIndex == (isAttacking ? attackSpot : gazeSpot))
			{
				Vec3 v = (spot.worldPosition - punchSpotSample) * (1.0f / dt);
				float speed = Length(v);
				if (speed > 6.0f) v = v * (6.0f / speed);
				float blend = clamp(dt / 0.08f, 0.0f, 1.0f);
				punchSpotVelocity = Lerp(punchSpotVelocity, v, blend);
			}
			else
			{
				punchSpotVelocity = Vec3{ 0, 0, 0 };
			}
			punchSpotSample = spot.worldPosition;
			punchSpotSampleIndex = isAttacking ? attackSpot : gazeSpot;
			hasPunchSpotSample = true;
		}


		// The rear wrist's path in an uppercut, in her facing space: from the guard it dips to about lower-rib height as the rear side loads,
		// then drives up in an arc, bowing forward, to the live aim, arriving at the strike key at speed with the elbow bent about 90 degrees and tucked under the fist.
		// It follows through a little above, and goes back to the guard over the recovery
		Vec3 UppercutWristPath(cr_vec3 guard, cr_vec3 shoulder, float armLength, cr_vec3 sideAxis) const
		{
			auto* sw = Swing();
			if (!sw) return guard;
			float poseSeconds = jabPrepSeconds > 0 ? max(0.0f, swingSeconds - jabPrepSeconds) : swingSeconds;
			float dur = max(0.05f, sw->duration);
			float rec = max(0.05f, sw->recovery);
			float approachSec = hasSwingFrom ? max(0.0f, sw->approach) : 0.0f;
			float strikeAt = approachSec + 0.55f * dur;
			float loadAt = -1.0f;
			float followAt = -1.0f;
			for (int32 k = 0; k < sw->keyCount; k++)
			{
				float keyAt = approachSec + clamp(sw->keys[k].time, 0.0f, dur);
				if (sw->keys[k].phase == ESwingPhase::Strike) strikeAt = keyAt;
				else if (sw->keys[k].phase == ESwingPhase::WindUp && loadAt < 0) loadAt = keyAt;
				else if (sw->keys[k].phase == ESwingPhase::FollowThrough && followAt < 0) followAt = keyAt;
			}
			if (loadAt <= approachSec || loadAt >= strikeAt) loadAt = approachSec + 0.36f * (strikeAt - approachSec);
			if (followAt <= strikeAt) followAt = strikeAt + 0.5f * max(0.01f, dur - strikeAt);

			// The wrist stops short of the aim by the knuckles, which lead it upwards
			Vec3 contact = shoulder + Vec3{ 0.20f, 0.0f, 0.24f };
			if (punchAimUsable)
			{
				contact = punchAimPoint - Vec3{ 0.0f, 0.0f, PUNCH_KNUCKLE_AHEAD };
			}
			// The elbow stays bent between about 70 and 110 degrees
			Vec3 fromShoulder = contact - shoulder;
			float dist = Length(fromShoulder);
			float nearest = armLength * 0.57f;
			float furthest = armLength * 0.80f;
			if (dist > 1.0e-4f)
			{
				float use = clamp(dist, nearest, furthest);
				contact = shoulder + fromShoulder * (use / dist);
			}
			if (contact.x < shoulder.x + 0.10f) contact.x = shoulder.x + 0.10f;

			Vec3 load = guard;
			load.x = guard.x - 0.03f;
			load.z = shoulder.z - 0.22f;
			if (load.z > contact.z - 0.20f) load.z = contact.z - 0.20f;
			if (load.z < shoulder.z - 0.34f) load.z = shoulder.z - 0.34f;
			Vec3 above = contact + Vec3{ 0.01f, 0.0f, 0.07f };
			if (punchAimUsable)
			{
				// Cross the spot near the strike key and finish at the through point, then hold there until recovery
				float throughAt = strikeAt + 0.5f * (followAt - strikeAt);
				if (poseSeconds > loadAt)
				{
					float f = StrikeThroughTiming((poseSeconds - loadAt) / max(0.01f, throughAt - loadAt));
					Vec3 on = Lerp(load, contact, f);
					float bow = f * (1.0f - f) * (1.0f - f);
					on.x += 0.24f * bow;
					on.y += (shoulder.y + sideAxis.y * 0.02f - on.y) * 0.6f * bow;
					if (poseSeconds > dur) return Lerp(contact, guard, Maths::SmoothStep01(clamp((poseSeconds - dur) / rec, 0.0f, 1.0f)));
					return on;
				}
			}

			if (poseSeconds <= loadAt)
			{
				return Lerp(guard, load, Maths::SmoothStep01(poseSeconds / max(0.01f, loadAt)));
			}
			if (poseSeconds <= strikeAt)
			{
				float u = clamp((poseSeconds - loadAt) / max(0.01f, strikeAt - loadAt), 0.0f, 1.0f);
				float f = u * u; // Speeding up all the way, fastest at the strike
				Vec3 on = Lerp(load, contact, f);
				float bow = f * (1.0f - f) * (1.0f - f);
				on.x += 0.24f * bow;
				on.y += (shoulder.y + sideAxis.y * 0.02f - on.y) * 0.6f * bow;
				return on;
			}
			if (poseSeconds <= followAt)
			{
				float u = clamp((poseSeconds - strikeAt) / max(0.01f, followAt - strikeAt), 0.0f, 1.0f);
				return Lerp(contact, above, 1.0f - (1.0f - u) * (1.0f - u));
			}
			if (poseSeconds <= dur) return above;
			float back = Maths::SmoothStep01(clamp((poseSeconds - dur) / rec, 0.0f, 1.0f));
			return Lerp(above, guard, back);
		}

		// The point an unarmed kick is aimed at, in her facing space: the live spot, led by its motion over the time left to contact.
		// The aim follows it at a limited speed and stops correcting just before contact, so a late dodge can still make the kick miss
		void UpdateKickAim(float dt)
		{
			kickAimUsable = false;
			auto* sw = Swing();
			if (!IsAIOn() || !IsUnarmed() || !isSwinging || !sw || !IsUnarmedKickMove(sw->unarmedMove))
			{
				kickAimActive = false;
				return;
			}
			auto* target = Target();
			Combat::VulnerableSpot spot;
			if (!target || !target->TryGetSpot(attackSpot, OUT spot))
			{
				kickAimActive = false;
				return;
			}
			float approachSec = hasSwingFrom ? max(0.0f, sw->approach) : 0.0f;
			float strikeAt = approachSec + max(0.05f, sw->duration);
			float throughStart = approachSec;
			if (sw->unarmedMove == EUnarmedMove::RoundhouseKick && hasRoundhousePoses)
			{
				int32 kickLeg = 0;
				int32 supportLeg = 0;
				KickFinalPose(sw->unarmedMove, OUT kickLeg, OUT supportLeg);
				bool useMid = hasRoundhouseMidPose && roundhouseMidVariants[kickLeg].isValid;
				throughStart = approachSec + (useMid ? ROUNDHOUSE_MID_SHARE : ROUNDHOUSE_PREP_SHARE) * max(0.05f, sw->duration);
			}
			// The foot crosses the spot at about 80% of its way to the through point
			float toContact = throughStart + 0.80f * (strikeAt - throughStart) - swingSeconds;
			if (!kickAimActive)
			{
				kickAimActive = true;
				kickAimCommitted = false;
				const Vec3 kickStrikeVector = StrikeVector(sw->unarmedMove, spot.worldPosition);
				kickAimPoint = spot.worldPosition + kickStrikeVector * STRIKE_THROUGH_METRES;
			}
			if (toContact <= PUNCH_COMMIT_SECONDS) kickAimCommitted = true;
			if (!kickAimCommitted)
			{
				float lead = clamp(toContact, 0.0f, PUNCH_LEAD_MAX_SECONDS);
				Vec3 ahead = punchSpotVelocity * lead;
				float len = Length(ahead);
				if (len > PUNCH_LEAD_MAX_METRES) ahead = ahead * (PUNCH_LEAD_MAX_METRES / len);
				const Vec3 kickStrikeVector = StrikeVector(sw->unarmedMove, spot.worldPosition + ahead);
				Vec3 wanted = spot.worldPosition + ahead + kickStrikeVector * STRIKE_THROUGH_METRES;
				Vec3 step = wanted - kickAimPoint;
				float stepLen = Length(step);
				float most = PUNCH_AIM_SPEED * max(0.0f, dt);
				if (stepLen > most && stepLen > 1.0e-5f) step = step * (most / stepLen);
				kickAimPoint = kickAimPoint + step;
			}
			kickAimUsable = true;
		}

		// How far through its aim a kick is: 0 before KICK_AIM_START_SHARE of the way to the strike, 1 from KICK_AIM_FULL_SHARE, smooth between
		float KickAimWeight() const
		{
			auto* sw = Swing();
			if (!sw) return 0.0f;
			float approachSec = hasSwingFrom ? max(0.0f, sw->approach) : 0.0f;
			float strikeAt = approachSec + max(0.05f, sw->duration);
			float from = approachSec + KICK_AIM_START_SHARE * (strikeAt - approachSec);
			float full = approachSec + KICK_AIM_FULL_SHARE * (strikeAt - approachSec);
			return Maths::SmoothStep01(clamp((swingSeconds - from) / max(0.01f, full - from), 0.0f, 1.0f));
		}

		// Moves a kicking ankle from where the authored pose puts it towards the aim, by at most KICK_AIM_MAX_SHIFT, keeping the leg within its length
		Vec3 AimKickAnkle(cr_vec3 ankle, cr_vec3 knee, cr_vec3 hip, float legLength) const
		{
			if (!kickAimUsable) return ankle;
			float w = KickAimWeight();
			if (w <= 1.0e-4f) return ankle;
			Vec3 contact = ankle + NormalizeOr(ankle - knee, Vec3{ 1, 0, 0 }) * KICK_CONTACT_PAST_ANKLE;
			Vec3 shift = kickAimPoint - contact;
			float len = Length(shift);
			if (len > KICK_AIM_MAX_SHIFT && len > 1.0e-5f) shift = shift * (KICK_AIM_MAX_SHIFT / len);
			Vec3 aimed = ankle + shift * w;
			Vec3 fromHip = aimed - hip;
			float dist = Length(fromHip);
			float maxReach = legLength * 0.97f;
			if (dist > maxReach && dist > 1.0e-4f) aimed = hip + fromHip * (maxReach / dist);
			return aimed;
		}

		// The point the punching fist is aimed at, in her facing space: the live spot of the attack, led by its motion over the time left to contact.
		// The aim follows that point at a limited speed, and stops correcting just before contact, so a late dodge can still make the punch miss
		void UpdatePunchAim(float dt)
		{
			punchAimUsable = false;
			if (!IsAIOn() || !IsUnarmed() || isCrosspieceJab || !isSwinging || !unarmedState.isActive)
			{
				punchAimActive = false;
				return;
			}
			auto* sw = Swing();
			if (!sw || (sw->unarmedMove != EUnarmedMove::StraightJab && sw->unarmedMove != EUnarmedMove::Uppercut))
			{
				punchAimActive = false;
				return;
			}
			auto* target = Target();
			Combat::VulnerableSpot spot;
			if (!target || !target->TryGetSpot(attackSpot, OUT spot))
			{
				punchAimActive = false;
				return;
			}

			float poseSeconds = jabPrepSeconds > 0 ? max(0.0f, swingSeconds - jabPrepSeconds) : swingSeconds;
			float dur = max(0.05f, sw->duration);
			float approachSec = hasSwingFrom ? max(0.0f, sw->approach) : 0.0f;
			float strikeAt = approachSec + 0.55f * dur;
			for (int32 k = 0; k < sw->keyCount; k++)
			{
				if (sw->keys[k].phase == ESwingPhase::Strike)
				{
					strikeAt = approachSec + clamp(sw->keys[k].time, 0.0f, dur);
					break;
				}
			}
			float toContact = strikeAt - poseSeconds;
			bool committed = toContact <= PUNCH_COMMIT_SECONDS;

			if (!punchAimActive)
			{
				punchAimActive = true;
				punchAimCommitted = false;
				const Vec3 punchStrikeVector = StrikeVector(sw->unarmedMove, spot.worldPosition);
				punchAimPoint = spot.worldPosition + punchStrikeVector * STRIKE_THROUGH_METRES;
			}
			if (committed) punchAimCommitted = true;
			if (!punchAimCommitted)
			{
				float lead = clamp(toContact, 0.0f, PUNCH_LEAD_MAX_SECONDS);
				Vec3 ahead = punchSpotVelocity * lead;
				float len = Length(ahead);
				if (len > PUNCH_LEAD_MAX_METRES) ahead = ahead * (PUNCH_LEAD_MAX_METRES / len);
				const Vec3 punchStrikeVector = StrikeVector(sw->unarmedMove, spot.worldPosition + ahead);
				Vec3 wanted = spot.worldPosition + ahead + punchStrikeVector * STRIKE_THROUGH_METRES;
				Vec3 step = wanted - punchAimPoint;
				float stepLen = Length(step);
				float most = PUNCH_AIM_SPEED * max(0.0f, dt);
				if (stepLen > most && stepLen > 1.0e-5f) step = step * (most / stepLen);
				punchAimPoint = punchAimPoint + step;
			}
			punchAimUsable = true;
		}

		// Limits a punch's aim to what the arm can reach from the shoulder without locking the elbow, and to within PUNCH_MAX_OFF_LINE_DEG of straight ahead
		Vec3 LimitPunchAim(cr_vec3 shoulder, cr_vec3 aim, float armLength) const
		{
			Vec3 to = aim - shoulder;
			float dist = Length(to);
			if (dist < 1.0e-4f) return shoulder + Vec3{ 0.2f, 0, 0 };
			float flat = sqrtf(to.x * to.x + to.y * to.y);
			float angle = atan2f(to.y, to.x);
			float most = PUNCH_MAX_OFF_LINE_DEG * 3.14159265f / 180.0f;
			if (to.x <= 0.0f || fabsf(angle) > most)
			{
				float limited = clamp(angle, -most, most);
				if (to.x <= 0.0f) limited = angle >= 0.0f ? most : -most;
				to.x = flat * cosf(limited);
				to.y = flat * sinf(limited);
			}
			dist = Length(to);
			float maxReach = armLength * PUNCH_MAX_EXTENSION + PUNCH_KNUCKLE_AHEAD;
			float minReach = armLength * 0.45f;
			float use = clamp(dist, minReach, maxReach);
			return shoulder + to * (use / max(dist, 1.0e-4f));
		}

		// The authored jab: after Jab-Final and the shoulder turn have posed the arm, the punching arm is solved by IK so the knuckles go to the aim,
		// blended in by the jab weight. The chest turns a little to bring the shoulder behind an aim off the line
		void AimAuthoredJabByIK(Skinning::ISkeletonPose& pose)
		{
			if (!punchAimUsable || !unarmedState.useJabKeyframe || isCrosspieceJab) return;
			int32 arm = unarmedState.punchArm;
			if (arm < 0 || arm > 1) return;
			float w = clamp(unarmedState.jabWeight, 0.0f, 1.0f);
			if (w <= 1.0e-3f) return;
			// The fist reaches the spot near the strike key and carries on fast to the through point; her body keeps its own jab timing
			if (auto* jabSwing = Swing())
			{
				float poseSeconds = jabPrepSeconds > 0 ? max(0.0f, swingSeconds - jabPrepSeconds) : swingSeconds;
				float dur = max(0.05f, jabSwing->duration);
				float strikeAt = 0.55f * dur;
				for (int32 k = 0; k < jabSwing->keyCount; k++)
				{
					if (jabSwing->keys[k].phase == ESwingPhase::Strike)
					{
						strikeAt = clamp(jabSwing->keys[k].time, 0.0f, dur);
						break;
					}
				}
				float approachSec = hasSwingFrom ? max(0.0f, jabSwing->approach) : 0.0f;
				if (poseSeconds <= approachSec + dur)
				{
					// The one-two jab is fully out at its strike key, so it can start back at once
					float throughAt = IsQuickOneTwoJab() ? approachSec + strikeAt : min(dur, strikeAt / 0.80f);
					w = min(w, StrikeThroughTiming(poseSeconds / max(0.01f, throughAt)));
				}
			}
			int32 nBones = pose.BoneCount();
			int32 sb = shoulderBones[arm];
			int32 eb = elbowBones[arm];
			int32 hb = handBones[arm];
			if (sb < 0 || eb < 0 || hb < 0 || sb >= nBones || eb >= nBones || hb >= nBones) return;

			Vec3 shoulder = (lastModel * pose.GetBoneWorld(sb)).GetPosition();
			Vec3 aim = LimitPunchAim(shoulder, punchAimPoint, armLengths[arm]);

			// The chest turns towards an aim off straight ahead, a share of the angle, limited
			Vec3 toAim = aim - shoulder;
			float offDeg = Degrees(Radians{ atan2f(toAim.y, max(0.05f, toAim.x)) }).degrees;
			float chestTurn = clamp(0.35f * offDeg, -PUNCH_SHOULDER_AIM_DEG, PUNCH_SHOULDER_AIM_DEG) * w;
			if (fabsf(chestTurn) > 0.05f && pelvisBone >= 0)
			{
				int32 spine = pose.Parent(sb);
				for (int32 b = sb; b >= 0 && b < nBones; b = pose.Parent(b))
				{
					// The first bone above the shoulder that the head also hangs from
					bool headAbove = false;
					for (int32 h = headBone; h >= 0 && h < nBones; h = pose.Parent(h))
					{
						if (h == b) { headAbove = true; break; }
					}
					if (headAbove && b != sb)
					{
						spine = b;
						break;
					}
				}
				if (spine >= 0 && spine < nBones && spine != pelvisBone)
				{
					TurnBoneAboutUp(pose, spine, chestTurn);
					shoulder = (lastModel * pose.GetBoneWorld(sb)).GetPosition();
					aim = LimitPunchAim(shoulder, punchAimPoint, armLengths[arm]);
				}
			}

			std::vector<Matrix4x4> world((size_t)nBones, Matrix4x4::Identity());
			for (int32 b = 0; b < nBones; b++) world[(size_t)b] = lastModel * pose.GetBoneWorld(b);

			Vec3 hand = world[(size_t)hb].GetPosition();
			// The knuckles are ahead of the wrist along the forearm, so the wrist stops short of the aim by that much
			Vec3 dir = NormalizeOr(aim - shoulder, Vec3{ 1, 0, 0 });
			Vec3 wristAim = aim - dir * PUNCH_KNUCKLE_AHEAD;
			Vec3 wristTarget = Lerp(hand, wristAim, w);

			float sideSign = arm == 0 ? 1.0f : -1.0f;
			Vec3 pole = (shoulder + wristTarget) * 0.5f + Vec3{ 0.0f, sideSign * 0.18f, -0.16f };
			SolveTwoBoneInWorld(pose, world, sb, eb, hb, wristTarget, pole, 1.0f);

			// Write the shoulder and elbow back as IK corrections; the hand and fingers keep their local rotations and follow
			int32 solveBones[2] = { sb, eb };
			for (int32 si = 0; si < 2; si++)
			{
				int32 b = solveBones[si];
				Matrix4x4 desiredModel = InvertMatrix(lastModel) * world[(size_t)b];
				int32 parent = pose.Parent(b);
				Matrix4x4 desiredLocal = desiredModel;
				if (parent >= 0 && parent < nBones)
				{
					Matrix4x4 parentModel = InvertMatrix(lastModel) * world[(size_t)parent];
					if (fabsf(Determinant(parentModel)) > 1.0e-12f) desiredLocal = InvertMatrix(parentModel) * desiredModel;
				}
				Matrix4x4 underlying = pose.GetBoneLocal(b);
				if (!(fabsf(Determinant(underlying)) > 1.0e-12f)) continue;
				pose.SetIKCorrection(b, InvertMatrix(underlying) * desiredLocal);
			}
		}

		// The chin of her target, in her facing space: the Head spot, which is on the front of the head, lowered towards the chin
		// by the spot's own size. False if she has no target or it has no Head spot
		bool TryGetTargetChin(Vec3& chin) const
		{
			auto* target = Target();
			if (!target) return false;
			Combat::TargetSpotIndex head = Combat::FindSpot(*target, Combat::EVulnerableSpot::Head);
			Combat::VulnerableSpot spot;
			if (!target->TryGetSpot(head, OUT spot)) return false;
			chin = spot.worldPosition;
			chin.z -= 1.6f * max(0.03f, spot.radius);
			return true;
		}

		// AI mode: a jab starts only when the target's chin is within the jab's standing reach, else she would punch air
		bool IsJabChinInReach() const
		{
			if (!IsAIOn() || !IsUnarmed()) return true;
			auto* swing = Swing();
			if (!swing || swing->unarmedMove != EUnarmedMove::StraightJab) return true;
			Vec3 chin{ 0, 0, 0 };
			if (!TryGetTargetChin(chin)) return true;
			float reach = 0.78f;
			for (int32 pi = 0; pi < profileCount; pi++)
			{
				if (attackProfiles[pi].id == swingChoice) reach = ApproachProfileFor(pi, chin).strikeReach;
			}
			float travel = footwork ? footwork->Travel() : 0.0f;
			float distance = chin.x - travel;
			return distance <= reach + Weapons().attack.balance.rangeTolerance;
		}

		void PlaySwing() override
		{
			if (isKeyframeMode) return;
			auto* swing = Swing();
			auto* guard = Guard();
			if (!swing || !hasDoll || isDead) return;

			swingStart = weaponPose;
			hasSwingFrom = !isCrosspieceJab && swing->from.length() > 0 && !(guard && Eq(guard->name.c_str(), swing->from.c_str())) && TryGetPoseOfGuard(swing->from.c_str(), swingFrom);
			hasSwingTo = !isCrosspieceJab && swing->to.length() > 0 && TryGetPoseOfGuard(swing->to.c_str(), swingTo);
			swingSeconds = 0;
			ResetSwingAimState();
			isSwinging = true;
			isStrikeResolved = false;
			fleshEffectEmitted = false;
			clashEffectEmitted = false;
			isGuardActive = false;
			isParryPoseApplied = false; // The swing starts from where the parry left the weapon

			// A jab: look at where the feet are. If the lead (jab-side) foot is ahead of the rear foot, step it back first,
			// to just behind the line of the rear foot, so the hips have more to twist from. Then the swing begins
			jabPrepSeconds = 0;
			jabBackStep = 0;
			if (IsUnarmed() && swing->unarmedMove == EUnarmedMove::StraightJab)
			{
				Vec3 leadNow = stance.leadFoot;
				Vec3 rearNow = stance.rearFoot;
				if (IsAIOn())
				{
					leadNow = leadNow + footPose.leadFootShift;
					rearNow = rearNow + footPose.rearFootShift;
				}
				// A rear-hand strike may have brought the rear foot forward, so the feet are where it left them
				rearNow.x += rearFootHeld;
				jabFromParallelFeet = rearFootHeld > 0 && leadNow.x <= rearNow.x + JAB_PARALLEL_TOLERANCE;
				rearFootReturnSeconds = 0;
				constexpr float JAB_FEET_TOGETHER = 0.03f;  // The lead foot is taken as already back if it is no further ahead than this
				constexpr float JAB_BACK_BEHIND = 0.06f;    // How far behind the rear foot the lead foot is brought
				if (leadNow.x > rearNow.x + JAB_FEET_TOGETHER)
				{
					jabBackStep = leadNow.x - (rearNow.x - JAB_BACK_BEHIND);
					jabPrepSeconds = clamp(jabBackStep / 2.0f, 0.12f, 0.30f);
				}
			}
			// An uppercut keeps both feet planted, so the rear foot is not brought forward
			rearStrikeAdvance = 0;
			if (swing->unarmedMove != EUnarmedMove::StraightJab && swing->unarmedMove != EUnarmedMove::Uppercut && rearFootHeld > 0)
			{
				// Another move: the rear foot goes back to the stance
				rearFootReturn = rearFootHeld;
				rearFootHeld = 0;
				rearFootReturnSeconds = 0.001f;
			}
			// One-two: sometimes the AI's jab is the first blow of a jab and a rear-hand cross. The jab has no lead-foot wind-up, and is thrown faster
			oneTwoStep = EOneTwoStep::None;
			oneTwoConfirm = EOneTwoConfirm::None;
			oneTwoCrossSeconds = 0.0f;
			oneTwoForceScale = 1.0f;
			oneTwoCrossAimSet = false;
			oneTwoOpening[0] = 0;
			if (IsUnarmed() && IsAIOn() && !isCrosspieceJab && swing->unarmedMove == EUnarmedMove::StraightJab)
			{
				float chance = clamp(Weapons().fighter.unarmedOneTwoChance, 0.0f, 1.0f);
				if (chance > 0.0f && Random::NextFloat(attackRng, 0.0f, 1.0f) < chance)
				{
					oneTwoStep = EOneTwoStep::Jab;
					oneTwoConfirm = EOneTwoConfirm::Pending;
					oneTwoForceScale = clamp(Weapons().fighter.unarmedOneTwoJabForce, 0.05f, 1.0f);
					oneTwoHitsAtStart = score.hits;
					oneTwoOpponentGuard = opponent ? opponent->guardChoice : -1;
					oneTwoBlockArm = -1;
					jabPrepSeconds = 0.0f;
					jabBackStep = 0.0f;
				}
			}
			if (defence) defence->Cancel();
		}

		void SetPoseVariation(bool isOn) override

		{

			isPoseVariationOn = isOn;

		}



		void SetPoseVariationRange(float degrees) override

		{

			poseVariationRangeDeg = clamp(degrees, 1.0f, 4.0f);

		}



		void SetPoseVariationPeriod(float seconds) override

		{

			poseVariationPeriod = clamp(seconds, 0.1f, 0.4f);

		}


		void SetSwingSpeed(float speed) override
		{
			swingSpeed = clamp(speed, 0.1f, 2.0f);
			if (opponent) opponent->SetSwingSpeed(swingSpeed);
		}

		void SetShowVolumes(bool isShown) override
		{
			if (showVolumes == isShown) return;
			showVolumes = isShown;
			if (isActive)
			{
				if (showVolumes) BuildVolumesMesh();
				ApplyTransparency();
			}
			UpdateDresser(); // Showing the volumes makes her body see through, which changes whether the garments hide the body triangles they cover
			if (opponent) opponent->SetShowVolumes(isShown);
			if (isActive && !host) RebuildSceneList();
		}

		void SetPaintedTriangles(Apparel::EGarmentPaintTarget target, const Apparel::TriangleColourOverride* overrides, int32 count) override
		{
			if (dresser) dresser->SetPaintedTriangles(target, overrides, count);
		}

		void SetShirtSettings(const ShirtSettings& settings, bool showIfOff) override
		{
			if (ApparelGoesToOpponent() && opponent) { opponent->SetShirtSettings(settings, showIfOff); RememberOpponentCostume(); return; }
			else if (ApparelGoesToOpponent()) return;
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
			if (!isActive || !hasDoll) return;
			// The doll dresser makes the shirt again only when its shape changed, and otherwise puts the new colours, gloss, weave and mesh density on the existing shirt
			UpdateDresser();
			if (geometryChanged || !wasCreated) RebuildSceneList();
		}

		void SetShowShirt(bool isShown) override
		{
			if (ApparelGoesToOpponent() && opponent) { opponent->SetShowShirt(isShown); RememberOpponentCostume(); return; }
			else if (ApparelGoesToOpponent()) return;
			if (showShirt == isShown) return;
			showShirt = isShown;
			if (isActive && hasDoll)
			{
				UpdateDresser();
				RebuildSceneList();
			}
		}

		void SetTrouserSkinLinkDebug(int32 mode) override
		{
			if (ApparelGoesToOpponent() && opponent) { opponent->SetTrouserSkinLinkDebug(mode); return; }
			else if (ApparelGoesToOpponent()) return;
			trouserSkinLinkDebug = clamp(mode, 0, 2);
			if (!host) trousers->SetLinkDebugMode((ESkinLinkDebug)trouserSkinLinkDebug);
			UpdateDresser();
			RebuildSceneList();
		}

		void SetShowSoles(bool isShown) override
		{
			if (ApparelGoesToOpponent() && opponent) { opponent->SetShowSoles(isShown); RememberOpponentCostume(); return; }
			else if (ApparelGoesToOpponent()) return;
			if (showSoles == isShown) return;
			bool wasWellington = showSoles && solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington;
			showSoles = isShown;
			bool isWellington = showSoles && solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington;
			if (isActive && hasDoll && !isDead) PoseAt(0.0f);
			UpdateDresser();
			if (wasWellington != isWellington && armourSettings.mailType != ArmourSettings::EMailType::None) RebuildArmour();
			if (isActive) RebuildSceneList();
		}

		void SetSolesSettings(const ShoeSettings& settings) override
		{
			if (ApparelGoesToOpponent() && opponent) { opponent->SetSolesSettings(settings); RememberOpponentCostume(); return; }
			else if (ApparelGoesToOpponent()) return;
			// The doll dresser decides from the settings whether the soles are made again or only given their new appearance
			bool wasWellington = showSoles && solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington;
			float oldBootHeight = solesSettings.bootHeight;
			float oldHeelElevation = solesSettings.heelElevation;
			solesSettings = settings;
			bool isWellington = showSoles && solesSettings.upperStyle == Apparel::EShoeUpperStyle::Wellington;
			bool mailClipChanged = (wasWellington != isWellington) ||
				(isWellington && (fabsf(solesSettings.bootHeight - oldBootHeight) > 1.0e-5f || fabsf(solesSettings.heelElevation - oldHeelElevation) > 1.0e-5f));
			if (isActive && hasDoll && !isDead) PoseAt(0.0f);
			UpdateDresser();
			if (mailClipChanged && armourSettings.mailType != ArmourSettings::EMailType::None) RebuildArmour();
			if (isActive) RebuildSceneList();
		}

		void SetShowTights(bool isShown) override
		{
			if (ApparelGoesToOpponent() && opponent) { opponent->SetShowTights(isShown); RememberOpponentCostume(); return; }
			else if (ApparelGoesToOpponent()) return;
			if (showTights == isShown) return;
			showTights = isShown;
			if (isActive && hasDoll)
			{
				UpdateDresser();
				RebuildSceneList();
			}
		}

		void SetTightsSettings(const TightsSettings& settings, bool showIfOff) override
		{
			if (ApparelGoesToOpponent() && opponent) { opponent->SetTightsSettings(settings, showIfOff); RememberOpponentCostume(); return; }
			else if (ApparelGoesToOpponent()) return;
			tightsSettings = settings;
			if (!showTights)
			{
				if (showIfOff) SetShowTights(true);
				return;
			}
			if (!isActive || !hasDoll) return;
			UpdateDresser();
			RebuildSceneList();
		}

		void SetShowBodywear(bool isShown) override
		{
			if (ApparelGoesToOpponent() && opponent) { opponent->SetShowBodywear(isShown); RememberOpponentCostume(); return; }
			else if (ApparelGoesToOpponent()) return;
			if (showBodywear == isShown) return;
			showBodywear = isShown;
			if (isActive && hasDoll)
			{
				UpdateDresser();
				RebuildSceneList();
			}
		}

		void SetBodywearSettings(const BodywearSettings& settings, bool showIfOff) override
		{
			if (ApparelGoesToOpponent() && opponent) { opponent->SetBodywearSettings(settings, showIfOff); RememberOpponentCostume(); return; }
			else if (ApparelGoesToOpponent()) return;
			bodywearSettings = settings;
			if (!showBodywear)
			{
				if (showIfOff) SetShowBodywear(true);
				return;
			}
			if (!isActive || !hasDoll) return;
			UpdateDresser();
			RebuildSceneList();
		}

		void SetShowTrousers(bool isShown) override
		{
			if (ApparelGoesToOpponent() && opponent) { opponent->SetShowTrousers(isShown); RememberOpponentCostume(); return; }
			else if (ApparelGoesToOpponent()) return;
			if (showTrousers == isShown) return;
			showTrousers = isShown;
			if (isActive && hasDoll)
			{
				UpdateDresser();
				RebuildSceneList();
			}
		}

		void SetTrousersSettings(const TrousersSettings& settings, bool showIfOff) override
		{
			if (ApparelGoesToOpponent() && opponent) { opponent->SetTrousersSettings(settings, showIfOff); RememberOpponentCostume(); return; }
			else if (ApparelGoesToOpponent()) return;
			bool geometryChanged = settings.length != trousersSettings.length || fabsf(settings.fit - trousersSettings.fit) > 1.0e-4f;
			bool wasCreated = IsTrousersCreated();
			trousersSettings = settings;
			if (!showTrousers)
			{
				if (showIfOff) SetShowTrousers(true);
				return;
			}
			if (!isActive || !hasDoll) return;
			UpdateDresser();
			if (geometryChanged || !wasCreated) RebuildSceneList();
		}

		// The Opponent mode: this fighter, the opponent or the host's own, is drawn from a copy of the doll model with a morph of its own
		bool UsesOwnMorphModel() const
		{
			return host != nullptr || dummyMode == ESparringMode::Opponent;
		}

		WeaponStage& HostStage()
		{
			return host ? *host : *this;
		}

		int32 PartyIndex() const
		{
			return host ? 1 : 0;
		}

		// The morph this fighter shows in the Opponent mode: the one assigned to it, or none
		DollMorphSettings AssignedMorph()
		{
			auto& h = HostStage();
			int32 party = PartyIndex();
			return h.hasAssignedMorph[party] ? h.assignedMorph[party] : DollMorphSettings();
		}

		void ApplyMorphToModel(IdDollModel modelId, const DollMorphSettings& morph)
		{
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
			platform.world.dollHouseSupervisor.ApplyDollMorph(modelId, landmarks, morph);
		}

		// The copy of the shared model this fighter is drawn from in the Opponent mode, made the first time and then kept.
		// Its skin is folded as the track's stage folded the shared model's, before any body is bound to it
		IdDollModel PrepareMorphClone(IdDollModel sharedId)
		{
			auto& dolls = platform.world.dollHouse;
			auto& doll = config.doll;
			int32 party = PartyIndex();
			cstr cloneName = party == 0 ? "animatrix.opponent.main" : "animatrix.opponent.fighter";
			IdDollModel cloneId = platform.world.dollHouseSupervisor.CloneUnmorphedDoll(sharedId, to_fstring(cloneName));

			auto& h = HostStage();
			if (!h.morphCloneReady[party])
			{
				for (int32 i = 0; i < doll.skinFoldCount; i++)
				{
					auto& f = doll.skinFolds[i];
					dolls.FoldSkinWeights(cloneId, to_fstring(f.subModel), to_fstring(f.helperBones));
				}
				h.morphCloneReady[party] = true;
			}
			return cloneId;
		}

		// Binds this fighter's bodies to the doll model it is drawn from again, so their poses take its bind pose as it is now, and makes her clothes again from it
		void RebindDollModel(IdDollModel modelId)
		{
			if (!isActive || !hasDoll || !bodyId) return;
			auto& doll = config.doll;
			auto& dolls = platform.world.dollHouse;
			// Bind first: the body's pose copies the model's bind pose when it is bound, so measuring before the bind read the bind pose of the model before the morph
			dolls.BindSkinnedBody(bodyId, modelId, to_fstring(doll.body));
			// The new model may be morphed differently: measure her limbs and shoulders again, and her reach from them
			MeasureBodyReach();
			BuildAttackProfiles();
			for (int32 i = 0; i < appendageEntityCount && i < doll.appendageCount; i++)
			{
				dolls.BindSkinnedBody(appendageIds[i], modelId, to_fstring(doll.appendages[i]));
			}
			if (dresserBodyGiven)
			{
				Apparel::DollDescription description;
				ToDollDescription(config.doll, OUT description);
				dresser->SetDollDescription(description);
				RebuildArmour();
				if (!isDead) PoseAt(0.0f);
				UpdateDresser();
				RebuildCustomHair();
				RebuildSceneList();
			}
			else
			{
				if (!isDead) PoseAt(0.0f);
				RebuildCustomHair();
				HostStage().RebuildSceneList();
			}
		}

		// Gives this fighter, in the Opponent mode, the morph settings, which it keeps while the Opponent mode lasts
		void ApplyAssignedMorph(const DollMorphSettings& morph)
		{
			if (!UsesOwnMorphModel() || !boundModelId) return;
			auto& h = HostStage();
			int32 party = PartyIndex();
			h.assignedMorph[party] = morph;
			h.hasAssignedMorph[party] = true;
			ApplyMorphToModel(boundModelId, morph);
			RebindDollModel(boundModelId);
		}

		void ApplyFighterMorph(int32 fighterIndex, const DollMorphSettings& morph, cstr name) override
		{
			if (host) return;
			int32 party = fighterIndex == 1 ? 1 : 0;
			CopyFixedText(fighterMorphNames[party], sizeof(fighterMorphNames[party]), name ? name : "");
			if (dummyMode == ESparringMode::Opponent)
			{
				if (party == 1)
				{
					if (opponent) opponent->ApplyAssignedMorph(morph);
					else
					{
						assignedMorph[1] = morph;
						hasAssignedMorph[1] = true;
					}
				}
				else
				{
					ApplyAssignedMorph(morph);
				}
				return;
			}
			// Outside the Opponent mode both fighters share the stage's model, which the app morphs
			assignedMorph[party] = morph;
			hasAssignedMorph[party] = true;
		}

		static bool CheckEntityBonePalette(Components::ROID id, cstr fighterName, cstr meshName, OUT char* warning, size_t capacity)
		{
			if (!id) return false;
			auto sk = Components::API::ForISkeletonComponent::Get(id);
			if (!sk) return false;
			const Matrix4x4* palette = nullptr;
			uint32 nMatrices = 0;
			bool ok = sk->TryGetBonePalette(OUT palette, OUT nMatrices) && palette != nullptr && nMatrices > 0;
			if (ok)
			{
				auto* pose = sk->DollPose();
				auto* sub = sk->DollSubModel();
				if (!pose || (sub && pose->BoneCount() != (int32)sub->GetBoneArray().nElements))
				{
					ok = false;
				}
			}
			if (!ok)
			{
				if (warning && capacity > 0)
				{
					SafeFormat(warning, capacity, "Missing bone palette: %s (%s)", fighterName, meshName);
				}
#ifdef _DEBUG
				static bool trippedWeaponPalette = false;
				if (!trippedWeaponPalette)
				{
					trippedWeaponPalette = true;
					OS::TripDebugger();
				}
#endif
				return true;
			}
			return false;
		}

		bool CheckFighterPalettes(cstr fighterName, OUT char* warning, size_t capacity) const
		{
			if (!isActive || !hasDoll) return false;
			if (CheckEntityBonePalette(bodyId, fighterName, "body", OUT warning, capacity)) return true;
			for (int32 i = 0; i < appendageEntityCount && i < config.doll.appendageCount; i++)
			{
				if (CheckEntityBonePalette(appendageIds[i], fighterName, config.doll.appendages[i].c_str(), OUT warning, capacity)) return true;
			}
			if (dresserBodyGiven && dresser)
			{
				if (CheckEntityBonePalette(dresser->TightsEntityId(), fighterName, "tights", OUT warning, capacity)) return true;
				if (CheckEntityBonePalette(dresser->BodywearEntityId(), fighterName, "bodywear", OUT warning, capacity)) return true;
				if (CheckEntityBonePalette(dresser->SolesEntityId(), fighterName, "soles", OUT warning, capacity)) return true;
			}
			return false;
		}

		bool CheckMissingBonePalette(OUT char* warning, size_t capacity) const override
		{
			if (CheckFighterPalettes("Main combatant", OUT warning, capacity)) return true;
			if (opponent && opponent->CheckFighterPalettes("Opposition", OUT warning, capacity)) return true;
			return false;
		}

		void OnDollMorphed() override
		{
			// In the Opponent mode each fighter keeps the morph assigned to it: moving the sliders changes the settings, not the fighters
			// The track's stage has just rebuilt its own scene list for the new morph, which replaces this stage's scene, so this stage puts its scene back, with both fighters
			if (UsesOwnMorphModel())
			{
				if (!host && isActive) RebuildSceneList();
				return;
			}
			if (opponent) opponent->OnDollMorphed();
			if (!isActive || !hasDoll || !bodyId) return;
			IdDollModel modelId = platform.world.dollHouse.LoadDoll(to_fstring(config.doll.path));
			boundModelId = modelId;
			RebindDollModel(modelId);
		}


		void SetArmourSettings(const ArmourSettings& settings) override
		{
			if (ApparelGoesToOpponent() && opponent) { opponent->SetArmourSettings(settings); RememberOpponentCostume(); return; }
			else if (ApparelGoesToOpponent()) return;
			armourSettings = settings;
			if (isActive && hasDoll && bodyId)
			{
				RebuildArmour();
				RebuildSceneList();
			}
		}

		void SetAIMode(bool isOn) override
		{
			if (isKeyframeMode || isAIMode == isOn) return;
			isAIMode = isOn;
			if (isAIMode) EnsureFighter();
			isSwinging = false;
			phase = ESwingPhase::None;
			ResetAIState();
		}

		void SetDummyDistance(float metres) override
		{
			auto& s = Weapons().dummy;
			dummyDistance = clamp(metres, s.minDistance, max(s.minDistance, s.maxDistance));
			if (dummy) dummy->SetDistance(dummyDistance);
			if (opponent) PlaceFighters(); // Both move apart or together about the middle, each keeping its travel
		}

		void SetDummyMode(ESparringMode mode) override
		{
			if (host || (int32)mode < 0 || mode >= ESparringMode::Count) return;
			bool isChange = mode != dummyMode || !hasDummyModeSet;
			dummyMode = mode;
			hasDummyModeSet = true;
			if (mode == ESparringMode::Opponent && !isAIMode)
			{
				// Two dolls that fight each other: her AI goes on with the opponent's, so they fight at once. The panel's AI turns hers off again
				isAIMode = true;
				EnsureFighter();
			}

			if (isChange && isActive)
			{
				// The scene is made again with her new target, or none: her stance, the AI's exchange, the dummy and the opponent start afresh
				Deactivate();
				Activate();
			}
		}

		void SetAggression(float value) override
		{
			aggression = clamp(value, 0.0f, 1.0f);
			if (exchange) exchange->SetAggression(aggression);
			if (opponent) opponent->SetAggression(aggression);
		}

		void SetTimeScale(float scale) override
		{
			timeScale = clamp(scale, 0.0f, 1.0f);
		}

		void SetCombatRulesMode(ECombatRulesMode mode) override
		{
			combatRules = mode;
			if (opponent) opponent->combatRules = mode;
		}

		void SetHitRagdollDuration(float seconds) override
		{
			hitRagdollDuration = clamp(seconds, 0.0f, 2.0f);
			if (opponent) opponent->hitRagdollDuration = hitRagdollDuration;
		}

		void SetDefenceReactionSeconds(float seconds) override
		{
			defenceReactionSeconds = clamp(seconds, 0.0f, 0.25f);
			if (opponent) opponent->defenceReactionSeconds = defenceReactionSeconds;
		}

		void SetIntentionInterval(bool forOpponent, float seconds) override
		{
			float clamped = clamp(seconds, 0.03f, 0.30f);
			if (forOpponent)
			{
				opponentIntentionInterval = clamped;
				if (opponent)
				{
					opponent->intentionInterval = clamped;
					opponent->intentionClock = min(opponent->intentionClock, clamped);
				}
			}
			else
			{
				intentionInterval = clamped;
				intentionClock = min(intentionClock, clamped);
			}
		}

		int32 GetIntentionBubbles(CombatIntentionBubble* outBubbles, int32 capacity) const override
		{
			if (!outBubbles || capacity <= 0 || timeScale >= 0.2f) return 0;
			int32 written = 0;
			auto emit = [&](const WeaponStage& fighterStage)
			{
				if (written >= capacity || !fighterStage.hasDoll || !fighterStage.hasBubbleIntention || !fighterStage.bubbleIntention[0]) return;
				auto& b = outBubbles[written++];
				b.isVisible = true;
				Vec3 head = fighterStage.hasHeadWorldPosition ? fighterStage.headWorldPosition : TransformPosition(fighterStage.placement, Vec3{ 0.0f, 0.0f, 1.65f });
				b.worldAnchor = head + Vec3{ 0.0f, 0.0f, 0.26f };
				b.fighterName = fighterStage.FighterName();
				b.intention = fighterStage.bubbleIntention;
				b.flash = fighterStage.bubbleFlash;
			};
			emit(*this);
			if (opponent) emit(*opponent);
			return written;
		}

		void SetDummyMoving(bool isMoving) override
		{
			isDummyMoving = isMoving;
			hasDummyMotionSet = true;
			if (dummy) dummy->SetMoving(isMoving);
		}

		void DragView(int32 dx, int32 dy) override
		{
			if (!host && fpView != 0) return; // First person: the head drives the view, and free look comes back as it was left
			if (isFreeCamera)
			{
				// Looks about the free camera where it is. Dragged to the right, the view turns to the right (the yaw is anticlockwise from +x seen from above, so it decreases)
				freeYaw = Maths::WrapToFullTurn(Degrees{ freeYaw.degrees - FREE_LOOK_DEGREES_PER_PIXEL * dx });
				freePitch = Degrees{ clamp(freePitch.degrees - FREE_LOOK_DEGREES_PER_PIXEL * dy, -FREE_CAMERA_PITCH_LIMIT_DEGREES, FREE_CAMERA_PITCH_LIMIT_DEGREES) };
				return;
			}
			RotateViewBy(Degrees{ DRAG_DEGREES_PER_PIXEL * dx });
			viewPitch = Degrees{ clamp(viewPitch.degrees + DRAG_DEGREES_PER_PIXEL * dy, -60.0f, 60.0f) };
		}

		void ZoomBy(int32 clicks) override
		{
			if (isFreeCamera)
			{
				// The wheel moves the free camera along its view, forward as it zooms the combat camera in
				freeEye = freeEye + FreeForward() * (FREE_CAMERA_WHEEL_METRES * clicks);
				return;
			}
			viewZoom = clamp(viewZoom * powf(0.9f, (float)clicks), 0.25f, 8.0f);
		}

		void RotateViewBy(Degrees turn) override
		{
			if (!host && fpView != 0) return;
			if (isFreeCamera)
			{
				freeYaw = Maths::WrapToFullTurn(Degrees{ freeYaw.degrees + turn.degrees });
				return;
			}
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
			if (isFreeCamera)
			{
				isCameraSettled = false;
				UpdateCamera(0);
				SeedFreeCamera();
			}
		}

		void SetKeyframeMode(bool isOn) override
		{
			if (isKeyframeMode == isOn) return;
			if (isOn)
			{
				isKeyframeMode = true;
				keyframeIndex = 0;
				ApplyDiscreteKeyframe();
			}
			else
			{
				isKeyframeMode = false;
				isSwinging = false;
				phase = ESwingPhase::None;
				swingSeconds = 0.0f;
				keyframeCount = 0;
				keyframeLabel = "";
				hasArmBody = false;
			}
		}

		void CycleKeyframe(int32 delta) override
		{
			if (!isKeyframeMode) return;
			keyframeIndex += delta;
			ApplyDiscreteKeyframe();
		}

		const Skinning::ISkeletonPose* GetBodyPose() const override
		{
			return BodyPose();
		}

		void ApplyHairEditorSnapshot(const HairEditorSnapshot& snapshot) override
		{
			if (host || snapshot.kind == EHairEditorCarry::None) return;
			editorHair = snapshot;
			if (isActive)
			{
				RebuildCustomHair();
				RebuildSceneList();
			}
		}

		void SetFighterHairstyle(int32 fighterIndex, cstr fileName) override
		{
			if (host) return;
			int32 idx = fighterIndex == 1 ? 1 : 0;
			if (idx == 0) editorHair = HairEditorSnapshot{}; // A hairstyle chosen here replaces the one carried from the hair editor
			fighterHairstyles[idx] = (fileName && *fileName) ? fileName : "";
			if (idx == 0) config.mainHairstyle = fighterHairstyles[0];
			else config.opponentHairstyle = fighterHairstyles[1];
			if (isActive)
			{
				if (idx == 0) RebuildCustomHair();
				else if (opponent) opponent->RebuildCustomHair();
				RebuildSceneList();
			}
		}

		cstr FighterHairstyle(int32 fighterIndex) const override
		{
			const WeaponStage& h = host ? *host : *this;
			int32 idx = fighterIndex == 1 ? 1 : 0;
			return h.fighterHairstyles[idx].c_str();
		}

		static void CopyFixedText(OUT char* dst, size_t cap, cstr src)
		{
			if (!dst || cap == 0) return;
			if (!src) { dst[0] = 0; return; }
			size_t i = 0;
			while (src[i] && i + 1 < cap) { dst[i] = src[i]; ++i; }
			dst[i] = 0;
		}

		static Quat QuatFromRotMatrix(const Matrix4x4& m)
		{
			// Orthonormalize upper-left 3x3 columns before extracting quaternion
			Vec3 c0 = NormalizeOr(Vec3{ m.row0.x, m.row1.x, m.row2.x }, Vec3{ 1, 0, 0 });
			Vec3 c1 = Vec3{ m.row0.y, m.row1.y, m.row2.y };
			c1 = NormalizeOr(c1 - c0 * Dot(c0, c1), Vec3{ 0, 1, 0 });
			Vec3 c2 = NormalizeOr(Cross(c0, c1), Vec3{ 0, 0, 1 });
			float r00 = c0.x, r01 = c1.x, r02 = c2.x;
			float r10 = c0.y, r11 = c1.y, r12 = c2.y;
			float r20 = c0.z, r21 = c1.z, r22 = c2.z;
			float trace = r00 + r11 + r22;
			Quat q{ { 0.0f, 0.0f, 0.0f }, 1.0f };
			if (trace > 0.0f)
			{
				float s = sqrtf(trace + 1.0f) * 2.0f;
				q.s = 0.25f * s;
				q.v.x = (r21 - r12) / s;
				q.v.y = (r02 - r20) / s;
				q.v.z = (r10 - r01) / s;
			}
			else if (r00 > r11 && r00 > r22)
			{
				float s = sqrtf(max(1.0e-8f, 1.0f + r00 - r11 - r22)) * 2.0f;
				q.s = (r21 - r12) / s;
				q.v.x = 0.25f * s;
				q.v.y = (r01 + r10) / s;
				q.v.z = (r02 + r20) / s;
			}
			else if (r11 > r22)
			{
				float s = sqrtf(max(1.0e-8f, 1.0f + r11 - r00 - r22)) * 2.0f;
				q.s = (r02 - r20) / s;
				q.v.x = (r01 + r10) / s;
				q.v.y = 0.25f * s;
				q.v.z = (r12 + r21) / s;
			}
			else
			{
				float s = sqrtf(max(1.0e-8f, 1.0f + r22 - r00 - r11)) * 2.0f;
				q.s = (r10 - r01) / s;
				q.v.x = (r02 + r20) / s;
				q.v.y = (r12 + r21) / s;
				q.v.z = 0.25f * s;
			}
			float lenSq = q.v.x * q.v.x + q.v.y * q.v.y + q.v.z * q.v.z + q.s * q.s;
			if (lenSq > 1.0e-12f)
			{
				float inv = 1.0f / sqrtf(lenSq);
				q.v.x *= inv; q.v.y *= inv; q.v.z *= inv; q.s *= inv;
			}
			else
			{
				q = Quat{ { 0.0f, 0.0f, 0.0f }, 1.0f };
			}
			return q;
		}

		void FillCombatEquipment(OUT CombatFighterEquipment& eq) const
		{
			// Copied whole from a static, whose padding is zero, as the recorder compares the bytes of the struct to find changes
			static const CombatFighterEquipment blank;
			memcpy(&eq, &blank, sizeof(eq));
			const WeaponStage& h = host ? *host : *this;
			int32 party = host ? 1 : 0;
			CopyFixedText(eq.dollName, sizeof(eq.dollName), config.doll.path.c_str());
			auto* wp = HeldWeapon();
			CopyFixedText(eq.weaponName, sizeof(eq.weaponName), wp ? wp->name.c_str() : "");
			CopyFixedText(eq.hairstyle, sizeof(eq.hairstyle), h.fighterHairstyles[party].c_str());
			eq.showShirt = showShirt;
			eq.showTrousers = showTrousers;
			eq.showSoles = showSoles;
			eq.showTights = showTights;
			eq.showBodywear = showBodywear;
			eq.shirtSettings = shirtSettings;
			eq.trousersSettings = trousersSettings;
			eq.solesSettings = solesSettings;
			eq.tightsSettings = tightsSettings;
			eq.bodywearSettings = bodywearSettings;
			eq.armourSettings = armourSettings;
			eq.hasMorph = h.hasAssignedMorph[party];
			CopyFixedText(eq.morphName, sizeof(eq.morphName), h.fighterMorphNames[party]);
			if (eq.hasMorph) eq.morphSettings = h.assignedMorph[party];
			eq.reachArmLength = 0.5f * (armLengths[0] + armLengths[1]);
			eq.reachLegLength = 0.5f * (legLengths[0] + legLengths[1]);
			eq.reachStanding = measuredReach;
			eq.reachStep = Weapons().attack.balance.stepDistance * LegStrideScale();
			eq.reachLunge = Weapons().attack.balance.lungeDistance * LegStrideScale();
			eq.reachMeasured = reachFromBody;
		}

		void FillCombatFighterFrame(OUT CombatFighterFrame& ff, OUT CombatBonePose* outBones, int32 maxBones) const
		{
			ff = CombatFighterFrame{};
			if (!hasDoll || !bodyId) return;
			ff.isPresent = 1;

			Matrix4x4 bodyMat = lastModel;
			if (auto body = API::ForIBodyComponent::Get(bodyId))
			{
				bodyMat = body->Model();
			}
			ff.bodyToWorld = bodyMat;

			auto* wp = HeldWeapon();
			if (weaponId && wp)
			{
				ff.hasWeapon = 1;
				if (auto wb = API::ForIBodyComponent::Get(weaponId))
				{
					ff.weaponWorld = wb->Model();
				}
				else
				{
					ff.weaponWorld = weaponWorld;
				}
			}

			auto skel = API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skel ? skel->DollPose() : nullptr;

			ShieldGrip sg;
			if (!host && armour && ShouldShowShield() && armour->TryGetShieldGrip(sg) && pose && sg.handBone >= 0 && sg.handBone < pose->BoneCount())
			{
				ff.hasShield = 1;
				ff.shieldWorld = bodyMat * pose->GetBoneWorld(sg.handBone);
			}

			if (pose && outBones && maxBones > 0)
			{
				int32 nBones = min(maxBones, pose->BoneCount());
				for (int32 b = 0; b < nBones; ++b)
				{
					int32 parent = pose->Parent(b);
					Matrix4x4 worldB = pose->GetBoneWorld(b);
					Matrix4x4 localB = (parent >= 0 && parent < nBones) ? (InvertMatrix(pose->GetBoneWorld(parent)) * worldB) : worldB;
					outBones[b].localPos = localB.GetPosition();
					outBones[b].localRot = QuatFromRotMatrix(localB);
				}
			}

			auto* guard = Guard();
			auto* swing = Swing();
			auto* target = Target();
			Combat::VulnerableSpot spot;

			ff.isDead = isDead ? 1 : 0;
			ff.isHitRagdoll = isHitRagdoll ? 1 : 0;
			ff.isAI = IsAIOn() ? 1 : 0;
			ff.isPhysics = (IsPhysicsOn() && hasArmBody) ? 1 : 0;
			ff.isAttacking = isAttacking ? 1 : 0;
			ff.isAttackLaunched = isAttackLaunched ? 1 : 0;
			ff.isSwinging = isSwinging ? 1 : 0;
			ff.isGuardActive = isGuardActive ? 1 : 0;
			ff.isWithdrawing = isWithdrawing ? 1 : 0;
			ff.isCharging = footPose.isCharging ? 1 : 0;
			ff.isBraking = footPose.isBraking ? 1 : 0;
			ff.isFootworkBusy = (footwork && footwork->IsBusy()) ? 1 : 0;
			ff.hasExchange = exchange ? 1 : 0;
			ff.mayStartAttack = (exchange && exchangeCommand.mayStartAttack) ? 1 : 0;
			ff.isExchangeAttackUnderWay = (exchange && exchange->IsAttackUnderWay()) ? 1 : 0;

			ff.weaponIndex = weaponIndex;
			ff.guardChoice = guardChoice;
			ff.swingChoice = swingChoice;
			ff.swingPhase = (int32)phase;
			ff.attackEntry = (int32)attackEntry;
			ff.approachPhase = (int32)approachPhase;
			ff.exchangePhase = (int32)(exchange && IsAIOn() ? exchange->Phase() : Combat::EExchangePhase::Waiting);
			ff.defencePhase = (int32)(defence ? defence->Phase() : Combat::EDefencePhase::Open);
			ff.footworkMode = (int32)(footwork ? footwork->Footwork() : Weapons().fighter.startFootwork);
			ff.lastMove = (int32)(!IsAIOn() ? EFighterMove::Hold : isSwinging ? EFighterMove::Swing : footPose.move != EFighterMove::Hold ? footPose.move : lastMove);
			ff.attacksInSequence = exchange ? exchange->AttacksInSequence() : 0;
			ff.sequenceLength = exchange ? exchange->SequenceLength() : 0;
			ff.scoreHits = score.hits;
			ff.scoreParries = score.parries;
			ff.scoreHitsTaken = score.hitsTaken;

			ff.swingSeconds = swingSeconds;
			ff.swingSpeed = swingSpeed;
			ff.slide = slide;
			ff.gripSlide = heldGripSlide;
			ff.lunge = lunge;
			ff.travel = (footwork && IsAIOn()) ? footwork->Travel() : 0.0f;
			ff.targetDistance = targetDistance;
			ff.chargeSpeed = (footwork && IsAIOn()) ? footwork->Speed() : 0.0f;
			ff.waitRemaining = exchange ? exchange->WaitRemaining() : 0.0f;
			ff.aggression = exchange ? exchange->Aggression() : (aggression >= 0 ? aggression : Weapons().exchange.aggression);
			ff.weaponLag = weaponLag;
			ff.balanceShift = Length(balanceShift);
			ff.sense = senseLog.sense;
			ff.decision = senseLog.decision;

			CopyFixedText(ff.weaponName, sizeof(ff.weaponName), wp ? wp->name.c_str() : "");
			CopyFixedText(ff.guardName, sizeof(ff.guardName), guard ? guard->name.c_str() : "");
			CopyFixedText(ff.swingName, sizeof(ff.swingName), swing ? swing->name.c_str() : "");
			CopyFixedText(ff.attackSpot, sizeof(ff.attackSpot), (target && isAttacking && target->TryGetSpot(attackSpot, OUT spot)) ? Combat::VulnerableSpotName(spot.spot) : "");
			CopyFixedText(ff.gazeSpot, sizeof(ff.gazeSpot), (target && target->TryGetSpot(gazeSpot, OUT spot)) ? Combat::VulnerableSpotName(spot.spot) : "");
			CopyFixedText(ff.attackResult, sizeof(ff.attackResult), senseLog.attackResult);
			CopyFixedText(ff.lastEvent, sizeof(ff.lastEvent), lastEvent);
			CopyFixedText(ff.intention, sizeof(ff.intention), bubbleIntention);

			ff.posePath = poseLogPath;
			ff.poseSolveCount = poseLogSolveCount;
			ff.ikClearCount = poseLogIKClearCount;
			ff.blendApplyCount = poseLogBlendApplyCount;
			ff.blendSkipCount = poseLogBlendSkipCount;
			ff.strikeRepose = poseLogStrikeRepose ? 1 : 0;
			ff.strafeActive = strafeState.isActive ? 1 : 0;
			ff.strafeEvade = strafeState.isEvade ? 1 : 0;
			ff.strafeEvadeBack = strafeState.isEvadeBack ? 1 : 0;
			ff.strafeFacingCorrection = strafeState.isFacingCorrection ? 1 : 0;
			ff.strafeFirstStep = strafeState.isFirstStep ? 1 : 0;
			ff.strafeFinishedThisFrame = poseLogStrafeFinished ? 1 : 0;
			ff.strafeDirSign = strafeState.dirSign;
			ff.strafeElapsed = strafeState.elapsed;
			ff.strafeDuration = strafeState.duration;
			ff.guardHandoff = isRagdollGuardHandoff ? 1 : 0;
			ff.guardHandoffFresh = ragdollGuardHandoffFresh ? 1 : 0;
			ff.recoverHasStart = hasRagdollRecoverStart ? 1 : 0;
			ff.recoverWeight = ragdollRecoverWeight;
			ff.recoverDuration = ragdollRecoverDuration;
			ff.guardTransition = isGuardTransition ? 1 : 0;
			ff.guardTransitionSeconds = guardTransitionSeconds;
			ff.guardTransitionDuration = guardTransitionDuration;
			ff.stanceLeadHand = (int32)stance.lead;
			ff.stanceCrouch = stance.crouch;
			ff.stanceLeadFoot = stance.leadFoot;
			ff.stanceRearFoot = stance.rearFoot;
			ff.reactiveDefencePhase = (int32)reactiveDefence.phase;
			ff.reactiveDefenceOption = (int32)reactiveDefence.option;
			ff.bodyAfterStep = poseLogBodyAfterStep;
			ff.placementToWorld = placement;
			ff.lastModelToPlacement = lastModel;
			ff.recoverStartBody = ragdollRecoverStartBodyToWorld;
			for (int32 i = 0; i < 2; i++)
			{
				ff.onGrip[i] = isOnGrip[i] ? 1 : 0;
				ff.captureWasOnGrip[i] = ragdollCaptureWasOnGrip[i] ? 1 : 0;
			}
			ff.poseBodyAnkles[0] = feetAnkles[0];
			ff.poseBodyAnkles[1] = feetAnkles[1];

			if (pose)
			{
				if (pose->BoneCount() > 0)
				{
					ff.rootLocalUncorrected = pose->GetBoneLocal(0);
					Matrix4x4 corr = Matrix4x4::Identity();
					if (pose->TryGetIKCorrection(0, OUT corr))
					{
						ff.hasRootCorrection = 1;
						ff.rootCorrection = corr;
					}
				}
				if (pelvisBone >= 0 && pelvisBone < pose->BoneCount())
				{
					ff.pelvisLocalUncorrected = pose->GetBoneLocal(pelvisBone);
					Matrix4x4 corr = Matrix4x4::Identity();
					if (pose->TryGetIKCorrection(pelvisBone, OUT corr))
					{
						ff.hasPelvisCorrection = 1;
						ff.pelvisCorrection = corr;
					}
				}
			}

			// Unarmed arm diagnostics
			ff.spreadActive = isSpreadingDrawnJump ? 1 : 0;
			ff.spreadPull = poseLogSpreadPull;
			ff.gripClampActive = poseLogGripClamp ? 1 : 0;
			ff.neutralisedPush = unarmedBlockRecoil;
			ff.defenceChoice = (int32)reactiveDefence.option;
			ff.defenceWeight = reactiveDefence.parryWeight;
			ff.strikePhase = (int32)phase;
			ff.strikeWeight = max(max(unarmedState.punchWeight, unarmedState.jabWeight), max(unarmedState.kickWeight, unarmedState.lowKickWeight));
			switch (reactiveDefence.option)
			{
			case EReactiveDefenceOption::None: CopyFixedText(ff.defenceChoiceName, sizeof(ff.defenceChoiceName), "None"); break;
			case EReactiveDefenceOption::ParryOutside: CopyFixedText(ff.defenceChoiceName, sizeof(ff.defenceChoiceName), "ParryOutside"); break;
			case EReactiveDefenceOption::ParryInside: CopyFixedText(ff.defenceChoiceName, sizeof(ff.defenceChoiceName), "ParryInside"); break;
			case EReactiveDefenceOption::ParryHigh: CopyFixedText(ff.defenceChoiceName, sizeof(ff.defenceChoiceName), "ParryHigh"); break;
			case EReactiveDefenceOption::ParryLow: CopyFixedText(ff.defenceChoiceName, sizeof(ff.defenceChoiceName), "ParryLow"); break;
			case EReactiveDefenceOption::EvadeBack: CopyFixedText(ff.defenceChoiceName, sizeof(ff.defenceChoiceName), "DodgeBack"); break;
			case EReactiveDefenceOption::EvadeSide: CopyFixedText(ff.defenceChoiceName, sizeof(ff.defenceChoiceName), "DodgeSide"); break;
			case EReactiveDefenceOption::Block: CopyFixedText(ff.defenceChoiceName, sizeof(ff.defenceChoiceName), "Block"); break;
			case EReactiveDefenceOption::Slip: CopyFixedText(ff.defenceChoiceName, sizeof(ff.defenceChoiceName), "Slip"); break;
			case EReactiveDefenceOption::Weave: CopyFixedText(ff.defenceChoiceName, sizeof(ff.defenceChoiceName), "Weave"); break;
			default: CopyFixedText(ff.defenceChoiceName, sizeof(ff.defenceChoiceName), "Unknown"); break;
			}
			switch (phase)
			{
			case ESwingPhase::None: CopyFixedText(ff.strikePhaseName, sizeof(ff.strikePhaseName), "None"); break;
			case ESwingPhase::Approach: CopyFixedText(ff.strikePhaseName, sizeof(ff.strikePhaseName), "Approach"); break;
			case ESwingPhase::WindUp: CopyFixedText(ff.strikePhaseName, sizeof(ff.strikePhaseName), "WindUp"); break;
			case ESwingPhase::Strike: CopyFixedText(ff.strikePhaseName, sizeof(ff.strikePhaseName), "Strike"); break;
			case ESwingPhase::FollowThrough: CopyFixedText(ff.strikePhaseName, sizeof(ff.strikePhaseName), "FollowThrough"); break;
			case ESwingPhase::Recovery: CopyFixedText(ff.strikePhaseName, sizeof(ff.strikePhaseName), "Recovery"); break;
			default: CopyFixedText(ff.strikePhaseName, sizeof(ff.strikePhaseName), "Unknown"); break;
			}
			if (IsUnarmed() && unarmedMotion.isStarted)
			{
				ff.unarmedMotionLogged = 1;
				ff.unarmedRelaxed = unarmedMotion.isRelaxed ? 1 : 0;
				ff.unarmedBlendProgress = unarmedMotion.progress;
				ff.unarmedSwitchShare = unarmedMotion.switchAt;
				ff.unarmedBlendStart = unarmedMotion.blendStartClock;
				ff.unarmedBlendElapsed = max(0.0f, unarmedMotion.clock - unarmedMotion.blendStartClock);
				ff.unarmedRelaxWeight = unarmedMotion.relaxWeight;
				if (unarmedMotion.toGuard < 0)
				{
					CopyFixedText(ff.unarmedTargetGuard, sizeof(ff.unarmedTargetGuard), "Relaxed");
				}
				else if (unarmedMotion.toGuard < guardCount)
				{
					CopyFixedText(ff.unarmedTargetGuard, sizeof(ff.unarmedTargetGuard), Weapons().guards[guardIndices[unarmedMotion.toGuard]].name.c_str());
				}
				float post = 0.0f;
				if (TryGetTargetPost(OUT post))
				{
					ff.unarmedDistance = post - ((footwork && IsAIOn()) ? footwork->Travel() : 0.0f);
				}
				float guardDist = PairGuardStandOffDistance();
				float kickLimit = KickRangeLimit();
				float relaxOut = max(kickLimit, max(guardDist + 0.05f, guardDist + max(0.0f, Weapons().fighter.unarmedRelaxMargin) + unarmedMotion.relaxOutShift));
				ff.unarmedRelaxIn = clamp(max(guardDist + unarmedMotion.relaxInShift, kickLimit - 0.10f), 0.05f, relaxOut - 0.05f);
				ff.unarmedRelaxOut = relaxOut;
				float arcSeconds = max(0.05f, Weapons().fighter.unarmedArmArcSeconds);
				float baseHz = clamp(Weapons().fighter.unarmedGuardSpringHz, 0.4f, 6.0f);
				for (int32 i = 0; i < 2; i++)
				{
					ff.armChase[i] = unarmedMotion.armChase[i];
					ff.armDelay[i] = unarmedMotion.armWaiting[i] ? max(0.0f, unarmedMotion.armDelay[i]) : 0.0f;
					ff.armPhase[i] = clamp(unarmedMotion.armArcTime[i] / arcSeconds, 0.0f, 1.0f);
					ff.armHz[i] = clamp(baseHz * unarmedMotion.armHzScale[i], 0.4f, 6.0f);
					ff.armTarget[i] = unarmedMotion.armTarget[i];
				}
				ff.relaxDelay = unarmedMotion.relaxDelay;
				ff.relaxPendingFor = unarmedMotion.relaxPendingFor;
			}
			CopyFixedText(ff.tauntKind, sizeof(ff.tauntKind), TauntKindName(tauntState.isActive ? tauntState.type : ETauntType::None));
			ff.tauntWeight = tauntState.isActive ? tauntState.weight : 0.0f;
			ff.tauntSince = timeSinceTaunt;
			ff.handStagesLogged = (poseLogStagesValid[0] || poseLogStagesValid[1]) ? 1 : 0;
			ff.lastModelYawDeg = atan2f(lastModel.row0.y, lastModel.row0.x) * 57.2957795f;
			for (int32 i = 0; i < 2; i++)
			{
				ff.handRawGuard[i] = poseLogRawGuard[i];
				ff.handAfterTwitch[i] = poseLogAfterTwitch[i];
				ff.handAfterBlock[i] = poseLogAfterBlock[i];
				ff.handAfterRecoil[i] = poseLogAfterRecoil[i];
				ff.handAfterTrunk[i] = poseLogAfterTrunk[i];
				ff.handSpringIn[i] = poseLogSpringIn[i];
				ff.handSpringPos[i] = unarmedMotion.shown[i];
				ff.handSpringVel[i] = unarmedMotion.shownVelocity[i];
				ff.drawnSkeleton[i] = unarmedMotion.drawn[i];
				ff.drawnFacing[i] = TransformDirection(lastModel, unarmedMotion.drawn[i]);
			}
			ff.comboStep = (int32)oneTwoStep;
			CopyFixedText(ff.comboStepName, sizeof(ff.comboStepName), oneTwoStep == EOneTwoStep::Jab ? "Jab" : (oneTwoStep == EOneTwoStep::Cross ? "Cross" : "None"));
			CopyFixedText(ff.comboConfirm, sizeof(ff.comboConfirm), OneTwoConfirmName(oneTwoConfirm));
			CopyFixedText(ff.comboOpening, sizeof(ff.comboOpening), oneTwoOpening[0] ? oneTwoOpening : "None");
			ff.comboJabAim = oneTwoJabAim;
			ff.comboCrossAim = oneTwoCrossAim;

			for (int32 i = 0; i < 2; i++)
			{
				ff.handTarget[i] = poseLogHandTarget[i];
				ff.handTargetValid[i] = poseLogHandTargetValid[i] ? 1 : 0;
				ff.elbowPole[i] = poseLogElbowPole[i];
				ff.bustPenUpper[i] = poseLogBustPenUpper[i];
				ff.bustPenFore[i] = poseLogBustPenFore[i];
				ff.bustFlare[i] = poseLogBustFlare[i];
				ff.bustPenUpperAfter[i] = poseLogBustPenUpperAfter[i];
				if (pose && handBones[i] >= 0 && handBones[i] < pose->BoneCount())
				{
					ff.handSolved[i] = (lastModel * pose->GetBoneWorld(handBones[i])).GetPosition();
				}
			}

			if (walker)
			{
				const auto& report = walker->Report();
				ff.walkerFeetValid = 1;
				for (int32 i = 0; i < 2; ++i)
				{
					ff.walkerAnkles[i] = report.feet[i].ankle;
					ff.walkerPlanted[i] = report.feet[i].isPlanted ? 1 : 0;
				}
			}
		}

		void BuildCombatSessionHeader(OUT CombatSessionHeader& hdr)
		{
			hdr = CombatSessionHeader{};
			hdr.combatRules = Root().combatRules;
			hdr.dummyMode = hasDummyModeSet || isActive ? dummyMode : Weapons().dummy.mode;
			hdr.initialFighterCount = (opponent && opponent->hasDoll) ? 2 : 1;

			auto skel = API::ForISkeletonComponent::Get(bodyId);
			const auto* sub = skel ? skel->DollSubModel() : nullptr;
			auto* pose = skel ? skel->DollPose() : nullptr;
			if (sub && pose)
			{
				auto bones = sub->GetBoneArray();
				int32 nBones = min(COMBAT_LOG_MAX_BONES, min((int32)bones.nElements, pose->BoneCount()));
				hdr.boneCount = nBones;
				for (int32 i = 0; i < nBones; ++i)
				{
					CopyFixedText(hdr.boneNames[i], sizeof(hdr.boneNames[i]), bones.data[i].boneName);
				}
			}

			RefreshReachForLog();
			FillCombatEquipment(OUT hdr.fighters[0]);
			if (opponent && opponent->hasDoll)
			{
				opponent->RefreshReachForLog();
				opponent->FillCombatEquipment(OUT hdr.fighters[1]);
			}
		}

		void CaptureRecordedFrame(float simDt)
		{
			if (!combatRecorder || !combatRecorder->IsRecording()) return;
			int32 fCount = (opponent && opponent->hasDoll) ? 2 : 1;
			CombatFighterFrame ff[COMBAT_LOG_MAX_FIGHTERS];
			CombatFighterEquipment eq[COMBAT_LOG_MAX_FIGHTERS];
			const CombatBonePose* bonePtrs[COMBAT_LOG_MAX_FIGHTERS] = { recordScratchBones[0], recordScratchBones[1] };

			FillCombatFighterFrame(OUT ff[0], recordScratchBones[0], COMBAT_LOG_MAX_BONES);
			CaptureRootShift(OUT ff[0]);
			RefreshReachForLog();
			FillCombatEquipment(OUT eq[0]);
			if (opponent && opponent->hasDoll)
			{
				opponent->FillCombatFighterFrame(OUT ff[1], recordScratchBones[1], COMBAT_LOG_MAX_BONES);
				opponent->CaptureRootShift(OUT ff[1]);
				opponent->RefreshReachForLog();
				opponent->FillCombatEquipment(OUT eq[1]);
			}
			else
			{
				bonePtrs[1] = nullptr;
			}

			combatRecorder->RecordFrame(simDt, fCount, ff, bonePtrs, eq);
			if (combatEffects)
			{
				CombatEffectEvent events[256];
				for (;;)
				{
					int32 n = combatEffects->TakeNewEvents(events, 256);
					if (n > 0) combatRecorder->RecordEffectEvents(events, n);
					if (n < 256) break;
				}
			}
		}

		void SetCombatEffects(const CombatEffectsSettings& effects) override
		{
			Root().config.effects = effects;
		}

		CombatEffectsSettings CombatEffects() const override
		{
			return Root().config.effects;
		}

		void SetRecordBufferMB(int32 megabytes) override
		{
			if (host) return;
			if (combatRecorder && combatRecorder->IsRecording()) return; // Locked while recording
			recordBufferMB = clamp(megabytes, 16, 1024);
		}

		bool ToggleRecording(OUT char* outStatus, size_t outStatusCapacity) override
		{
			if (host) return false;
			if (!combatRecorder) combatRecorder = CreateCombatRecorder();
			if (combatRecorder->IsRecording())
			{
				combatRecorder->Stop();
				if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Recording stopped; buffer freed.");
				return true;
			}
			if (!hasDoll || !bodyId)
			{
				if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Cannot record: no doll loaded on Weapons stage.");
				return false;
			}
			CombatSessionHeader hdr;
			BuildCombatSessionHeader(OUT hdr);
			RestartRootCapture();
			if (opponent) opponent->RestartRootCapture();
			return combatRecorder->Start(recordBufferMB, hdr, outStatus, outStatusCapacity);
		}

		bool IsRecording() const override
		{
			return !host && combatRecorder && combatRecorder->IsRecording();
		}

		bool SnapshotRecording(OUT char* outSavedFileName, size_t outFileNameCapacity, OUT char* outStatus, size_t outStatusCapacity) override
		{
			if (host || !combatRecorder) return false;
			return combatRecorder->SnapshotToSEXML(platform, outSavedFileName, outFileNameCapacity, outStatus, outStatusCapacity);
		}

		void FillApparel(StageTelemetry& a) const
		{
			a.showShirt = showShirt;
			a.showTrousers = showTrousers;
			a.showTights = showTights;
			a.tights = tightsSettings;
			a.showBodywear = showBodywear;
			a.bodywear = bodywearSettings;
			a.showSoles = showSoles;
			a.soles = solesSettings;
			a.trousers = trousersSettings;
			a.shirt = shirtSettings;
			a.armour = armourSettings;
			const WeaponStage& h = host ? *host : *this;
			int32 party = PartyIndex();
			a.modelMorph = h.hasAssignedMorph[party] ? h.assignedMorph[party] : DollMorphSettings{};
		}

		void SetApparelToOpponent(bool forOpponent) override
		{
			apparelToOpponent = forOpponent;
		}

		void GetFighterApparel(int32 fighterIndex, StageTelemetry& outApparel) const override
		{
			const WeaponStage& h = host ? *host : *this;
			if (fighterIndex != 1)
			{
				h.FillApparel(outApparel);
				return;
			}
			if (h.opponent)
			{
				h.opponent->FillApparel(outApparel);
				return;
			}
			outApparel.showShirt = h.opponentShowShirt;
			outApparel.showTrousers = h.opponentShowTrousers;
			outApparel.showTights = h.opponentShowTights;
			outApparel.tights = h.opponentTights;
			outApparel.showBodywear = h.opponentShowBodywear;
			outApparel.bodywear = h.opponentBodywear;
			outApparel.showSoles = h.opponentShowSoles;
			outApparel.soles = h.opponentSoles;
			outApparel.trousers = h.opponentTrousers;
			outApparel.shirt = h.opponentShirt;
			outApparel.armour = h.opponentArmour;
			outApparel.modelMorph = h.hasAssignedMorph[1] ? h.assignedMorph[1] : DollMorphSettings{};
		}

		void GetTelemetry(WeaponTelemetry& t) const override
		{
			auto* weapon = HeldWeapon();
			auto* guard = Guard();
			auto* swing = Swing();
			t.hasDoll = hasDoll;
			t.error = error.c_str();
			const WeaponStage& h = host ? *host : *this;
			t.mainHairstyle = h.fighterHairstyles[0].c_str();
			t.opponentHairstyle = h.fighterHairstyles[1].c_str();
			t.isKeyframeMode = isKeyframeMode;
			t.keyframeIndex = isKeyframeMode ? keyframeIndex : -1;
			t.keyframeCount = isKeyframeMode ? keyframeCount : 0;
			t.keyframeLabel = isKeyframeMode && keyframeLabel ? keyframeLabel : "";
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
			t.isPoseVariationOn = isPoseVariationOn;
			t.poseVariationRangeDeg = poseVariationRangeDeg;
			t.poseVariationPeriod = poseVariationPeriod;
			t.combatRules = Root().combatRules;
			t.hitRagdollDuration = Root().hitRagdollDuration;
			t.defenceReactionSeconds = Root().defenceReactionSeconds;
			t.isHitRagdoll = isHitRagdoll;
			t.showVolumes = showVolumes;
			t.showShirt = showShirt;
			t.contacts = solve.contactCount;
			t.firstDepth = solve.firstDepth;
			t.residualDepth = solve.residualDepth;
			t.lowestPoint = weapon ? WeaponLowestPoint(*weapon, weaponFrame) : 0;
			t.gripGap = gripGap;
			t.grips = gripsHeld;
			t.isAI = IsAIOn();
			t.isPhysics = IsPhysicsOn() && hasArmBody;
			t.footwork = footwork ? footwork->Footwork() : Weapons().fighter.startFootwork;
			t.move = !IsAIOn() ? EFighterMove::Hold : isSwinging ? EFighterMove::Swing : footPose.move != EFighterMove::Hold ? footPose.move : lastMove; // The move under way, else the last decision
			t.travel = footwork && IsAIOn() ? footwork->Travel() : 0.0f;
			t.weaponLag = weaponLag;
			t.counterTurn = Radians{ counterTurn };
			t.balanceShift = Length(balanceShift);
			t.substeps = substeps;
			t.isMuscleLimited = isMuscleLimited;
			auto* target = Target();
			t.hasDummy = target != nullptr;
			t.dummyMode = hasDummyModeSet || isActive ? dummyMode : Weapons().dummy.mode;
			t.dummyDistance = dummy ? dummy->Distance() : (dummyDistance >= 0 ? dummyDistance : Weapons().dummy.distance);
			t.isDummyMoving = dummy ? dummy->IsMoving() : (hasDummyMotionSet ? isDummyMoving : Weapons().dummy.isMoving);
			Combat::VulnerableSpot spot;
			t.attackSpot = target && isAttacking && target->TryGetSpot(attackSpot, OUT spot) ? Combat::VulnerableSpotName(spot.spot) : "";
			t.gazeSpot = target && target->TryGetSpot(gazeSpot, OUT spot) ? Combat::VulnerableSpotName(spot.spot) : "";
			t.gazePicks = gaze ? gaze->Picks() : 0;
			t.entry = attackEntry;
			t.approach = approachPhase;
			t.isAttacking = isAttacking;
			t.aggression = exchange ? exchange->Aggression() : (aggression >= 0 ? aggression : Weapons().exchange.aggression);
			t.exchange = exchange && IsAIOn() ? exchange->Phase() : Combat::EExchangePhase::Waiting;
			t.waitRemaining = exchange ? exchange->WaitRemaining() : 0.0f;
			t.attacksInSequence = exchange ? exchange->AttacksInSequence() : 0;
			t.sequenceLength = exchange ? exchange->SequenceLength() : 0;
			t.targetDistance = targetDistance;
			if (!isAttacking && target)
			{
				Combat::TargetSpotIndex chest = Combat::FindSpot(*target, Combat::EVulnerableSpot::Chest);
				float travel = footwork && IsAIOn() ? footwork->Travel() : 0.0f;
				t.targetDistance = target->TryGetSpot(chest, OUT spot) ? spot.worldPosition.x - travel : 0.0f;
			}
			t.chargeSpeed = footwork && IsAIOn() ? footwork->Speed() : 0.0f;
			t.score = score;
			t.hasOpponent = opponent && opponent->hasDoll;
			t.opponentScore = t.hasOpponent ? opponent->score : Combat::CombatScore();
			t.isGuardActive = isGuardActive;
			t.defence = defence ? defence->Phase() : Combat::EDefencePhase::Open;
			t.lastEvent = lastEvent;
			auto* opponentWeapon = opponent ? opponent->Weapon() : nullptr;
			t.opponentWeapon = opponentWeapon ? opponentWeapon->name.c_str() : "";
			t.opponentWeaponIndex = opponent ? opponent->weaponIndex : -1;
			t.isDead = isDead;
			t.hasRagdoll = ragdoll != nullptr;
			t.isRagdollAsleep = isDead && ragdoll && ragdoll->IsAsleep();
			t.isFreeCamera = isFreeCamera;
			t.fpView = fpView;
			t.timeScale = timeScale;
			t.intentionInterval = intentionInterval;
			t.opponentIntentionInterval = opponent ? opponent->intentionInterval : opponentIntentionInterval;
			t.fighterSense = senseLog;
			t.opponentSense = opponent ? opponent->senseLog : FighterSenseLog();
			t.fighterState = BuildAttackStateLog();
			t.opponentState = opponent ? opponent->BuildAttackStateLog() : FighterAttackStateLog();
			const WeaponStage& recHost = host ? *host : *this;
			t.isRecording = recHost.combatRecorder && recHost.combatRecorder->IsRecording();
			t.recordBufferMB = recHost.recordBufferMB;
			t.effects = recHost.config.effects;
			t.recordedFrames = t.isRecording ? recHost.combatRecorder->FrameCount() : 0;
			t.totalRecordedFrames = t.isRecording ? recHost.combatRecorder->TotalFramesCaptured() : 0;
			t.recordedSeconds = t.isRecording ? recHost.combatRecorder->SecondsHeld() : 0.0f;
			t.recordBytesUsed = t.isRecording ? recHost.combatRecorder->BytesUsed() : 0;
			t.recordBytesCapacity = t.isRecording ? recHost.combatRecorder->BytesCapacity() : 0;
		}

		FighterAttackStateLog BuildAttackStateLog() const
		{
			FighterAttackStateLog s;
			s.isAttacking = isAttacking;
			s.isAttackLaunched = isAttackLaunched;
			s.isSwinging = isSwinging;
			s.isWithdrawing = isWithdrawing;
			s.isFootworkBusy = footwork && footwork->IsBusy();
			s.isCharging = footPose.isCharging;
			s.isBraking = footPose.isBraking;
			s.hasExchange = exchange != nullptr;
			if (exchange)
			{
				s.exchangePhase = exchange->Phase();
				s.mayStartAttack = exchangeCommand.mayStartAttack;
				s.isExchangeAttackUnderWay = exchange->IsAttackUnderWay();
			}
			return s;
		}
	};
}

namespace Rococo::Animatrix
{
	void SlideForwardGrip(Dolls::Weapons::WeaponSettings& weapon, float slideMetres)
	{
		if (weapon.gripCount < 2) return;
		int32 front = weapon.grips[0].along >= weapon.grips[1].along ? 0 : 1;
		int32 rear = 1 - front;
		weapon.grips[front].along = max(weapon.grips[rear].along + 0.15f, weapon.grips[front].along - slideMetres);
	}

	IWeaponStage* CreateWeaponStage(Platform& platform)
	{
		return new WeaponStage(platform);
	}
}
