// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// rococo.tailor: trousers drafted from the pelvis, thigh and shin capsules of a body, as four pattern pieces (front and back of each leg),
// sewn at the centre front rise, the centre back seat, the outseams and the inseams, and wrapped round the pelvis and the legs in the bind pose.
// No bone names, no doll system: only capsules and their parts
#include <rococo.tailor.h>
#include <rococo.maths.h>
#include <vector>
#include <math.h>
#include <float.h>

using namespace Rococo;
using namespace Rococo::Tailor;
using namespace Rococo::Graphics;

namespace
{
	constexpr float TROUSER_PI = 3.14159265f;
	constexpr int32 RISE_POINTS = 9;

	float HeightOf(const TailorMeasurements& m, cr_vec3 p) { return Dot(p, m.up); }

	int32 SegmentsFor(float length, float edge, int32 minimum)
	{
		int32 n = (int32)floorf(length / max(edge, 0.001f) + 0.5f);
		return max(minimum, n);
	}

	float PolylineLength(const std::vector<Vec2>& pts)
	{
		float length = 0;
		for (size_t i = 1; i < pts.size(); i++) length += Length(pts[i] - pts[i - 1]);
		return length;
	}

	bool MeasureTrousers(const ITailoringBody& body, const TailorMeasurements& m, OUT TrousersMeasurements& t)
	{
		t = TrousersMeasurements();
		t.body = m;
		// The bottom of the torso capsules is the top of the pelvis, low on the hips: the natural waist is a little way up the torso
		t.waistHeight = m.waistHeight + 0.15f * max(0.0f, m.neckBaseHeight - m.waistHeight);

		float pelvisLow = FLT_MAX;
		float pelvisRadius = 0;
		bool hasThigh[2] = { false, false };
		bool hasShin[2] = { false, false };
		int32 count = body.BodyCapsuleCount();
		for (int32 i = 0; i < count; i++)
		{
			TailorCapsule c = body.GetBodyCapsule(i);
			if (c.part == ETailorBodyPart::Pelvis)
			{
				pelvisLow = min(pelvisLow, min(HeightOf(m, c.a), HeightOf(m, c.b)) - c.radius);
				pelvisRadius = max(pelvisRadius, c.radius);
			}
		}

		for (int32 i = 0; i < count; i++)
		{
			TailorCapsule c = body.GetBodyCapsule(i);
			if (c.part != ETailorBodyPart::Thigh) continue;
			Vec3 high = HeightOf(m, c.a) >= HeightOf(m, c.b) ? c.a : c.b;
			Vec3 low = HeightOf(m, c.a) >= HeightOf(m, c.b) ? c.b : c.a;
			int32 s = Dot(high - m.torsoAxis, m.left) >= 0 ? 0 : 1;
			t.legs[s].hip = high;
			t.legs[s].knee = low;
			t.legs[s].thighRadius = max(t.legs[s].thighRadius, c.radius);
			hasThigh[s] = true;
		}

		for (int32 i = 0; i < count; i++)
		{
			TailorCapsule c = body.GetBodyCapsule(i);
			if (c.part != ETailorBodyPart::Shin) continue;
			Vec3 high = HeightOf(m, c.a) >= HeightOf(m, c.b) ? c.a : c.b;
			Vec3 low = HeightOf(m, c.a) >= HeightOf(m, c.b) ? c.b : c.a;
			int32 s = Dot((high + low) * 0.5f - m.torsoAxis, m.left) >= 0 ? 0 : 1;
			t.legs[s].ankle = low;
			t.legs[s].kneeRadius = max(t.legs[s].kneeRadius, c.radius);
			t.legs[s].ankleRadius = max(t.legs[s].ankleRadius, 0.72f * c.radius);
			hasShin[s] = true;
		}

		t.hasLegs = hasThigh[0] && hasThigh[1];
		if (!t.hasLegs) return false;
		for (int32 s = 0; s < 2; s++)
		{
			if (!hasShin[s])
			{
				Vec3 down = NormalizeOr(t.legs[s].knee - t.legs[s].hip, -m.up);
				t.legs[s].ankle = t.legs[s].knee + down * Length(t.legs[s].knee - t.legs[s].hip);
			}
			if (t.legs[s].kneeRadius <= 0) t.legs[s].kneeRadius = 0.75f * t.legs[s].thighRadius;
			if (t.legs[s].ankleRadius <= 0) t.legs[s].ankleRadius = 0.55f * t.legs[s].thighRadius;
		}

		t.hipRadius = pelvisRadius > 0 ? pelvisRadius : m.halfDepth;
		float thighTop = min(HeightOf(m, t.legs[0].hip), HeightOf(m, t.legs[1].hip));
		float kneeLow = min(HeightOf(m, t.legs[0].knee), HeightOf(m, t.legs[1].knee));
		t.crotchHeight = pelvisLow < FLT_MAX ? pelvisLow : thighTop - 0.5f * t.legs[0].thighRadius;
		t.crotchHeight = clamp(t.crotchHeight, 0.5f * (thighTop + kneeLow), t.waistHeight - 0.04f);
		return true;
	}

	// Where the pattern of the trousers goes round the pelvis and the legs. Pattern x is measured from the outseam toward the inner seam on every panel
	class TrouserWrap final : public IClothPanelWrap
	{
	public:
		TrousersMeasurements t;
		ID_CLOTH_PANEL panels[4];
		float ease = 0.018f;
		float waistY = 0;
		float crotchY = 0;
		float hemHeight = 0;
		float waistHeight = 0;
		float riseX[2] = { 0, 0 };   // Pattern x of the centre seam at the waist, front then back
		float ext[2] = { 0, 0 };    // The crotch extension beyond it, front then back
		float hemX[2] = { 0, 0 };   // Pattern x of the inner seam at the hem, front then back

		void LegSection(int32 leg, float height, OUT Vec3& centre, OUT float& radius) const
		{
			const auto& L = t.legs[leg];
			const auto& m = t.body;
			float hipH = HeightOf(m, L.hip);
			float kneeH = HeightOf(m, L.knee);
			float ankleH = HeightOf(m, L.ankle);
			if (height >= hipH)
			{
				float u = clamp((height - hipH) / max(waistHeight - hipH, 0.01f), 0.0f, 1.0f);
				Vec3 onAxis = m.torsoAxis + m.up * (height - HeightOf(m, m.torsoAxis));
				Vec3 straight = L.hip + m.up * (height - hipH);
				centre = straight + (onAxis - straight) * (0.55f * u);
				radius = L.thighRadius + (t.hipRadius - L.thighRadius) * u;
			}
			else if (height >= kneeH)
			{
				float u = (hipH - height) / max(hipH - kneeH, 0.01f);
				centre = L.hip + (L.knee - L.hip) * u;
				radius = L.thighRadius + (L.kneeRadius - L.thighRadius) * u;
			}
			else
			{
				float u = clamp((kneeH - height) / max(kneeH - ankleH, 0.01f), 0.0f, 1.0f);
				centre = L.knee + (L.ankle - L.knee) * u;
				radius = L.kneeRadius + (L.ankleRadius - L.kneeRadius) * u;
			}
			radius += ease;
		}

		// Pattern x of the inner edge at pattern y. side 0 front, 1 back
		float InnerXAt(float y, int32 side) const
		{
			if (y >= crotchY)
			{
				float u = clamp((waistY - y) / max(waistY - crotchY, 0.001f), 0.0f, 1.0f);
				return riseX[side] + ext[side] * u * u;
			}
			float u = clamp((crotchY - y) / max(crotchY, 0.001f), 0.0f, 1.0f);
			float crotchX = riseX[side] + ext[side];
			return crotchX + (hemX[side] - crotchX) * u;
		}

		Vec3 PlacePatternPoint(ID_CLOTH_PANEL panel, Vec2 p) const override
		{
			int32 index = 0;
			for (int32 i = 0; i < 4; i++)
			{
				if (panels[i] == panel) index = i;
			}
			bool isFront = index == (int32)ETrousersPanel::FrontLeft || index == (int32)ETrousersPanel::FrontRight;
			int32 leg = (index == (int32)ETrousersPanel::FrontLeft || index == (int32)ETrousersPanel::BackLeft) ? 0 : 1;
			int32 sideIndex = isFront ? 0 : 1;
			float side = leg == 0 ? 1.0f : -1.0f;
			const auto& m = t.body;

			float height = hemHeight + p.y;
			Vec3 centre{ 0, 0, 0 };
			float radius = 0.1f;
			LegSection(leg, height, centre, radius);

			float across = clamp(p.x / max(InnerXAt(p.y, sideIndex), 0.001f), 0.0f, 1.5f);

			// Below the crotch a panel spans half the leg, from the outseam to the inseam. Above it, a quarter of the pelvis, from the side to the centre seam,
			// and the crotch extension carries on round toward the inseam
			float thetaFromOuter = 0;
			if (p.y >= crotchY)
			{
				thetaFromOuter = across <= 1.0f ? across * 0.5f * TROUSER_PI : 0.5f * TROUSER_PI + (across - 1.0f) * TROUSER_PI;
			}
			else
			{
				thetaFromOuter = across * TROUSER_PI;
			}

			float theta = 0.5f * TROUSER_PI - thetaFromOuter;
			Vec3 outward = m.left * side;
			Vec3 front = NormalizeOr(m.forward - m.up * Dot(m.forward, m.up), m.forward);
			// Front panels face forward, back panels face backward: the back panels are wound clockwise in the pattern so their normals still point out
			Vec3 radial = isFront ? front * cosf(theta) + outward * sinf(theta) : front * -cosf(theta) + outward * sinf(theta);
			return centre + radial * radius;
		}
	};

	TrouserWrap g_trouserWrap;
}

namespace Rococo::Tailor
{
	ROCOCO_TAILOR_API bool TryMeasureTrousers(const ITailoringBody& body, const TailorMeasurements& measurements, OUT TrousersMeasurements& trousers)
	{
		return MeasureTrousers(body, measurements, trousers);
	}

	ROCOCO_TAILOR_API void DraftTrousers(const TrousersMeasurements& t, const TrousersStyle& spec, IClothTesselator& tess, OUT TrousersDraft& draft)
	{
		if (!t.hasLegs) Throw(0, "%s: the body has no legs to put trousers on", __FUNCTION__);

		const auto& m = t.body;
		float edge = max(0.01f, spec.edgeLength);
		float fit = clamp(spec.fit, -1.0f, 1.0f);
		float easeAmount = max(0.004f, spec.ease + (fit >= 0 ? -0.012f * fit : -0.035f * fit));

		auto& w = g_trouserWrap;
		w = TrouserWrap();
		w.t = t;
		w.ease = easeAmount;
		w.waistHeight = t.waistHeight + spec.waistRise;

		float kneeH = min(HeightOf(m, t.legs[0].knee), HeightOf(m, t.legs[1].knee));
		float ankleH = min(HeightOf(m, t.legs[0].ankle), HeightOf(m, t.legs[1].ankle));
		switch (spec.length)
		{
		case ETrousersLength::Shorts: w.hemHeight = t.crotchHeight - 0.45f * (t.crotchHeight - kneeH); break;
		case ETrousersLength::Knee:   w.hemHeight = kneeH - 0.05f; break;
		case ETrousersLength::Capri:  w.hemHeight = 0.5f * (kneeH + ankleH); break;
		default:                     w.hemHeight = ankleH + 0.03f; break;
		}
		w.hemHeight = min(w.hemHeight, t.crotchHeight - 0.05f);

		w.crotchY = t.crotchHeight - w.hemHeight;
		w.waistY = w.waistHeight - w.hemHeight;

		float flare = clamp(spec.hemFlare, -1.0f, 1.0f);
		float thighR = 0.5f * (t.legs[0].thighRadius + t.legs[1].thighRadius) + easeAmount;
		float hemR = 0;
		for (int32 s = 0; s < 2; s++)
		{
			Vec3 c{ 0, 0, 0 };
			float r = 0;
			w.LegSection(s, w.hemHeight, c, r);
			hemR += 0.5f * r;
		}
		hemR *= 1.0f + 0.35f * flare;

		// Each leg panel is half the leg round, from outseam to inseam. Above the crotch it narrows to a quarter of the pelvis, from the side to the centre seam
		float pelvisQuarter = 0.5f * TROUSER_PI * (t.hipRadius + easeAmount);
		w.hemX[0] = w.hemX[1] = TROUSER_PI * hemR;
		w.riseX[0] = pelvisQuarter;
		w.riseX[1] = pelvisQuarter;
		w.ext[0] = 0.65f * thighR;
		w.ext[1] = 1.05f * thighR;

		tess.Clear();
		tess.SetInteriorSpacing(edge);
		tess.SetCustomWrap(&w);

		int32 outseamSegments = SegmentsFor(w.waistY, edge, 4);
		int32 hemSegments[2] = { SegmentsFor(w.hemX[0], edge, 3), SegmentsFor(w.hemX[1], edge, 3) };

		std::vector<Vec2> rise[2];
		std::vector<Vec2> inseam[2];
		for (int32 s = 0; s < 2; s++)
		{
			for (int32 k = 0; k < RISE_POINTS; k++)
			{
				float u = k / (float)(RISE_POINTS - 1);
				rise[s].push_back(Vec2{ w.riseX[s] + w.ext[s] * u * u, w.waistY - (w.waistY - w.crotchY) * u });
			}
			constexpr int32 INSEAM_POINTS = 7;
			for (int32 k = 0; k < INSEAM_POINTS; k++)
			{
				float u = k / (float)(INSEAM_POINTS - 1);
				inseam[s].push_back(Vec2{ w.InnerXAt(w.crotchY * (1.0f - u), s), w.crotchY * (1.0f - u) });
			}
		}
		int32 riseSegments[2] = { SegmentsFor(PolylineLength(rise[0]), edge, 3), SegmentsFor(PolylineLength(rise[1]), edge, 3) };
		int32 inseamSegments[2] = { SegmentsFor(PolylineLength(inseam[0]), edge, 3), SegmentsFor(PolylineLength(inseam[1]), edge, 3) };
		int32 waistSegments[2] = { SegmentsFor(w.riseX[0], edge, 2), SegmentsFor(w.riseX[1], edge, 2) };

		cstr names[4] = { "Front Left", "Front Right", "Back Left", "Back Right" };
		for (int32 i = 0; i < 4; i++)
		{
			bool isFront = i < 2;
			int32 s = isFront ? 0 : 1;
			ID_CLOTH_PANEL id = tess.BeginPanel(names[i]);
			if (isFront)
			{
				// Anticlockwise seen from the front: up the outseam, across the waist, down the rise and the inseam, back along the hem
				Vec2 hemOuter{ 0, 0 };
				tess.AddEdge(&hemOuter, 1, outseamSegments);
				Vec2 waistOuter{ 0, w.waistY };
				tess.AddEdge(&waistOuter, 1, waistSegments[s]);
				tess.AddEdge(rise[s].data(), (int32)rise[s].size() - 1, riseSegments[s]);
				tess.AddEdge(inseam[s].data(), (int32)inseam[s].size() - 1, inseamSegments[s]);
				Vec2 hemInner{ w.hemX[s], 0 };
				tess.AddEdge(&hemInner, 1, hemSegments[s]);
			}
			else
			{
				// Clockwise in the pattern, so that placed on the back of the body the normals point out: along the hem to the inner seam, up the inseam and the rise,
				// across the waist to the outseam, and down the outseam
				Vec2 hemOuter{ 0, 0 };
				tess.AddEdge(&hemOuter, 1, hemSegments[s]);
				std::vector<Vec2> inseamUp(inseam[s].rbegin(), inseam[s].rend());
				tess.AddEdge(inseamUp.data(), (int32)inseamUp.size() - 1, inseamSegments[s]);
				std::vector<Vec2> riseUp(rise[s].rbegin(), rise[s].rend());
				tess.AddEdge(riseUp.data(), (int32)riseUp.size() - 1, riseSegments[s]);
				Vec2 waistInner{ w.riseX[s], w.waistY };
				tess.AddEdge(&waistInner, 1, waistSegments[s]);
				Vec2 waistOuter{ 0, w.waistY };
				tess.AddEdge(&waistOuter, 1, outseamSegments);
			}
			tess.EndPanel();
			ClothPanelPlacement placement;
			placement.wrap = EClothWrap::Custom;
			tess.SetPlacement(id, placement);
			w.panels[i] = id;
			draft.panels[i] = id;
		}

		ID_CLOTH_PANEL fl = draft.panels[(int32)ETrousersPanel::FrontLeft];
		ID_CLOTH_PANEL fr = draft.panels[(int32)ETrousersPanel::FrontRight];
		ID_CLOTH_PANEL bl = draft.panels[(int32)ETrousersPanel::BackLeft];
		ID_CLOTH_PANEL br = draft.panels[(int32)ETrousersPanel::BackRight];

		// Front edges: 0 outseam hem to waist, 1 waist, 2 rise waist to crotch, 3 inseam crotch to hem, 4 hem
		// Back edges: 0 hem outer to inner, 1 inseam hem to crotch, 2 rise crotch to waist, 3 waist, 4 outseam waist to hem
		tess.AddSeam(fl, 2, fr, 2, false); // Centre front rise: both run from the waist down to the crotch
		tess.AddSeam(bl, 2, br, 2, false); // Centre back seat: both run from the crotch up to the waist
		tess.AddSeam(fl, 0, bl, 4, true);  // Left outseam
		tess.AddSeam(fr, 0, br, 4, true);  // Right outseam
		tess.AddSeam(fl, 3, bl, 1, true);  // Left inseam
		tess.AddSeam(fr, 3, br, 1, true);  // Right inseam

		// The waist is held up: the top edge of every panel is a pinned boundary, as the neckline of the shirt is, so settling never drops it.
		// Its corners are the ends of the outseams and the centre seams, so the pinned waist holds all four panels
		for (int32 i = 0; i < 4; i++) tess.PinEdge(draft.panels[i], i < 2 ? 1 : 3);

		try
		{
			tess.Build();
		}
		catch (...)
		{
			tess.SetCustomWrap(nullptr);
			throw;
		}
		tess.SetCustomWrap(nullptr);
	}
}
