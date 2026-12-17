// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// rococo.tailor.dll: ITailor. A body is measured from its capsules (IDollTailoring), a T-shirt with drop shoulders is drafted to the measurements as four pattern pieces, cut and sewn by
// IClothTesselator, and placed round the body: the bodices on an elliptic cylinder about the torso, folded over the shoulders to meet on top, the sleeves on cones about the upper arms.
// The rest lengths of the cloth are the pattern's, so the shirt settles to the shape of its cut. No bone names, no doll system: only capsules and their parts
#include <rococo.tailor.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <vector>
#include <math.h>
#include <float.h>

using namespace Rococo;
using namespace Rococo::Tailor;
using namespace Rococo::Graphics;
using namespace Rococo::Maths::Physics;

namespace
{
	constexpr float PI = 3.14159265f;

	float HeightOf(const TailorMeasurements& m, cr_vec3 p)
	{
		return Dot(p, m.up);
	}

	Vec3 Horizontal(const TailorMeasurements& m, cr_vec3 p)
	{
		return p - m.up * Dot(p, m.up);
	}

	int32 SegmentsFor(float length, float edge, int32 minimum)
	{
		int32 n = (int32)floorf(length / max(edge, 0.001f) + 0.5f);
		return max(minimum, n);
	}

	// Where the pattern of the shirt goes round the body: an IClothPanelWrap for the tesselator's Build
	class ShirtWrap final : public IClothPanelWrap
	{
	public:
		TailorMeasurements m;
		float a = 0;            // The half width of the ellipse of the bodices
		float b = 0;            // Its half depth, and the radius of the fold over the shoulders
		float hemHeight = 0;
		float foldBase = 0;     // The height where the fold over the shoulders starts
		float straightLength = 0; // Of the pattern, from the hem to the fold
		float quarter = 0;      // Of the perimeter of the ellipse, the half width of a bodice in the pattern

		// The sleeves, left then right
		Vec3 capCentre[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
		Vec3 along[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };          // Down the arm
		Vec3 top[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };            // Perpendicular to along, up
		Vec3 side[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };           // Cross(top, along)
		float sleeveLength = 0;
		float capWidth = 0;
		float cuffWidth = 0;

		enum { ARC_SAMPLES = 128 };
		float arcs[ARC_SAMPLES + 1] = { 0 }; // The arc length of the ellipse from its front, at angles 0 to pi/2

		void MakeArcTable()
		{
			arcs[0] = 0;
			Vec2 last{ 0, b };
			for (int32 i = 1; i <= ARC_SAMPLES; i++)
			{
				float t = 0.5f * PI * i / (float)ARC_SAMPLES;
				Vec2 p{ a * sinf(t), b * cosf(t) };
				Vec2 d = p - last;
				arcs[i] = arcs[i - 1] + sqrtf(Dot(d, d));
				last = p;
			}
			quarter = arcs[ARC_SAMPLES];
		}

		// The angle round the ellipse from its front at the signed arc length x
		float AngleOfArc(float x) const
		{
			float s = fabsf(x);
			float angle = 0.5f * PI;
			if (s < quarter)
			{
				for (int32 i = 1; i <= ARC_SAMPLES; i++)
				{
					if (arcs[i] >= s)
					{
						float span = arcs[i] - arcs[i - 1];
						float f = span > 0 ? (s - arcs[i - 1]) / span : 0.0f;
						angle = 0.5f * PI * ((i - 1) + f) / (float)ARC_SAMPLES;
						break;
					}
				}
			}
			return x < 0 ? -angle : angle;
		}

		float PatternHeight() const
		{
			return straightLength + 0.5f * PI * b;
		}

		// The height of the pattern, from the hem, at the body height
		float PatternYOfHeight(float h) const
		{
			if (h <= foldBase) return h - hemHeight;
			float s = clamp((h - foldBase) / b, 0.0f, 1.0f);
			return straightLength + b * asinf(s);
		}

		Vec3 PlaceBodice(bool isFront, Vec2 p) const
		{
			float theta = AngleOfArc(p.x) + (isFront ? 0.0f : PI);
			float h = 0;
			float fold = 1.0f;
			if (p.y <= straightLength)
			{
				h = hemHeight + p.y;
			}
			else
			{
				float phi = min((p.y - straightLength) / b, 0.5f * PI);
				h = foldBase + b * sinf(phi);
				fold = cosf(phi);
			}
			return m.torsoAxis + m.up * h + m.left * (a * sinf(theta)) + m.forward * (b * cosf(theta) * fold);
		}

		Vec3 PlaceSleeve(int32 i, Vec2 p) const
		{
			float f = sleeveLength > 0 ? clamp(p.y / sleeveLength, 0.0f, 1.0f) : 1.0f;
			float width = cuffWidth + (capWidth - cuffWidth) * f;
			float radius = width / (2.0f * PI);
			float psi = width > 0 ? 2.0f * PI * p.x / width : 0.0f;
			return capCentre[i] + along[i] * (sleeveLength - p.y) + (top[i] * cosf(psi) + side[i] * sinf(psi)) * radius;
		}

		Vec3 PlacePatternPoint(ID_CLOTH_PANEL panel, Vec2 p) const override
		{
			switch ((EShirtPanel)panel.value)
			{
			case EShirtPanel::Front:
				return PlaceBodice(true, p);
			case EShirtPanel::Back:
				return PlaceBodice(false, p);
			case EShirtPanel::LeftSleeve:
				return PlaceSleeve(0, p);
			case EShirtPanel::RightSleeve:
				return PlaceSleeve(1, p);
			default:
				return m.torsoAxis;
			}
		}
	};

	class TailorImpl final : public ITailorSupervisor
	{
		ShirtWrap wrap;

		// A bodice, front or back: the hem, the side, the armhole, the shoulder, the neckline, the other shoulder, armhole and side, anticlockwise seen from outside
		ID_CLOTH_PANEL AddBodice(IClothTesselator& tess, cstr name, float neckDepth, float neckHalfWidth, float underarmY, const int32 segments[5])
		{
			float q = wrap.quarter;
			float top = wrap.PatternHeight();
			ID_CLOTH_PANEL id = tess.BeginPanel(name);
			Vec2 hem{ -q, 0 };
			tess.AddEdge(&hem, 1, segments[0]);
			Vec2 side{ q, 0 };
			tess.AddEdge(&side, 1, segments[1]);
			Vec2 armhole{ q, underarmY };
			tess.AddEdge(&armhole, 1, segments[2]);
			Vec2 shoulder{ q, top };
			tess.AddEdge(&shoulder, 1, segments[3]);

			constexpr int32 NECK_POINTS = 12;
			Vec2 neck[NECK_POINTS];
			for (int32 k = 0; k < NECK_POINTS; k++)
			{
				float t = PI * k / (float)NECK_POINTS;
				neck[k] = Vec2{ neckHalfWidth * cosf(t), top - neckDepth * sinf(t) };
			}
			tess.AddEdge(neck, NECK_POINTS, segments[4]);

			Vec2 otherShoulder{ -neckHalfWidth, top };
			tess.AddEdge(&otherShoulder, 1, segments[3]);
			Vec2 otherArmhole{ -q, top };
			tess.AddEdge(&otherArmhole, 1, segments[2]);
			Vec2 otherSide{ -q, underarmY };
			tess.AddEdge(&otherSide, 1, segments[1]);
			tess.EndPanel();

			ClothPanelPlacement placement;
			placement.wrap = EClothWrap::Custom;
			tess.SetPlacement(id, placement);
			return id;
		}

		// A sleeve, a tube cut open along its underside: the cuff, an underarm side, the two halves of the cap, the other underarm side
		ID_CLOTH_PANEL AddSleeve(IClothTesselator& tess, cstr name, int32 cuffSegments, int32 underarmSegments, int32 capSegments)
		{
			float l = wrap.sleeveLength;
			float halfCap = 0.5f * wrap.capWidth;
			float halfCuff = 0.5f * wrap.cuffWidth;
			ID_CLOTH_PANEL id = tess.BeginPanel(name);
			Vec2 cuff{ -halfCuff, 0 };
			tess.AddEdge(&cuff, 1, cuffSegments);
			Vec2 underarm{ halfCuff, 0 };
			tess.AddEdge(&underarm, 1, underarmSegments);
			Vec2 capA{ halfCap, l };
			tess.AddEdge(&capA, 1, capSegments);
			Vec2 capB{ 0, l };
			tess.AddEdge(&capB, 1, capSegments);
			Vec2 otherUnderarm{ -halfCap, l };
			tess.AddEdge(&otherUnderarm, 1, underarmSegments);
			tess.EndPanel();

			ClothPanelPlacement placement;
			placement.wrap = EClothWrap::Custom;
			tess.SetPlacement(id, placement);
			return id;
		}

	public:
		void Free() override
		{
			delete this;
		}

		bool TryMeasure(const IDollTailoring& body, TailorMeasurements& m) const override
		{
			m = TailorMeasurements();
			Vec3 forward{ 1, 0, 0 };
			Vec3 up{ 0, 0, 1 };
			body.GetBodyFrame(forward, up);
			m.up = NormalizeOr(up, Vec3{ 0, 0, 1 });
			m.forward = NormalizeOr(forward - m.up * Dot(forward, m.up), Vec3{ 1, 0, 0 });
			m.left = Cross(m.up, m.forward);

			int32 count = body.BodyCapsuleCount();
			Vec3 axisSum{ 0, 0, 0 };
			int32 axisCount = 0;
			float torsoRadius = 0;
			float lowest = FLT_MAX;
			float highest = -FLT_MAX;
			for (int32 i = 0; i < count; i++)
			{
				TailorCapsule c = body.GetBodyCapsule(i);
				if (c.part == ETailorBodyPart::Torso)
				{
					axisSum = axisSum + Horizontal(m, c.a) + Horizontal(m, c.b);
					axisCount += 2;
					lowest = min(lowest, min(HeightOf(m, c.a), HeightOf(m, c.b)));
					highest = max(highest, max(HeightOf(m, c.a), HeightOf(m, c.b)));
				}
				if (c.part == ETailorBodyPart::Torso || c.part == ETailorBodyPart::Pelvis)
				{
					torsoRadius = max(torsoRadius, c.radius);
				}
			}

			if (axisCount == 0) return false;

			m.torsoAxis = axisSum * (1.0f / (float)axisCount);
			m.waistHeight = lowest;
			m.neckBaseHeight = highest;
			m.neckRadius = 0.4f * torsoRadius;

			bool hasSide[2] = { false, false };
			for (int32 i = 0; i < count; i++)
			{
				TailorCapsule c = body.GetBodyCapsule(i);
				if (c.part == ETailorBodyPart::Head)
				{
					m.neckRadius = max(m.neckRadius, 0.5f * c.radius);
				}
				else if (c.part == ETailorBodyPart::UpperArm)
				{
					float da = Length(Horizontal(m, c.a) - m.torsoAxis);
					float db = Length(Horizontal(m, c.b) - m.torsoAxis);
					Vec3 shoulder = da <= db ? c.a : c.b;
					Vec3 elbow = da <= db ? c.b : c.a;
					int32 s = Dot(shoulder - m.torsoAxis, m.left) >= 0 ? 0 : 1;
					m.shoulders[s] = shoulder;
					m.elbows[s] = elbow;
					m.armRadius = max(m.armRadius, c.radius);
					hasSide[s] = true;
				}
			}

			m.hasArms = hasSide[0] && hasSide[1];
			float shoulderReach = 0;
			if (m.hasArms)
			{
				shoulderReach = max(fabsf(Dot(m.shoulders[0] - m.torsoAxis, m.left)), fabsf(Dot(m.shoulders[1] - m.torsoAxis, m.left)));
				m.shoulderTopHeight = max(HeightOf(m, m.shoulders[0]), HeightOf(m, m.shoulders[1])) + m.armRadius;
			}
			else
			{
				m.shoulderTopHeight = m.neckBaseHeight;
			}

			m.halfWidth = max(torsoRadius, shoulderReach);
			m.halfDepth = torsoRadius;
			return true;
		}

		void DraftShirt(const TailorMeasurements& m, const ShirtStyle& style, IClothTesselator& tess) override
		{
			if (!m.hasArms) Throw(0, "%s: the body has no arms to put sleeves on", __FUNCTION__);

			float edge = max(0.01f, style.edgeLength);
			auto& w = wrap;
			w.m = m;
			w.a = m.halfWidth + style.ease;
			w.b = m.halfDepth + style.ease;
			w.MakeArcTable();

			float topHeight = m.shoulderTopHeight + style.ease;
			w.hemHeight = m.waistHeight - style.lengthBelowWaist;
			w.foldBase = topHeight - w.b;
			w.straightLength = max(0.05f, w.foldBase - w.hemHeight);
			w.foldBase = w.hemHeight + w.straightLength;
			float patternHeight = w.PatternHeight();

			// The sleeves start where the arms leave the side of the bodice
			float underarmHeight = FLT_MAX;
			for (int32 i = 0; i < 2; i++)
			{
				float sign = i == 0 ? 1.0f : -1.0f;
				Vec3 s = m.shoulders[i];
				Vec3 d = NormalizeOr(m.elbows[i] - s, m.left * sign);
				float armLength = Length(m.elbows[i] - s);
				float lateral = sign * Dot(s - m.torsoAxis, m.left);
				float outward = sign * Dot(d, m.left);
				float t = outward > 0.05f ? clamp((w.a - lateral) / outward, 0.0f, 0.5f * armLength) : 0.0f;
				w.capCentre[i] = s + d * t;
				w.along[i] = d;
				w.top[i] = NormalizeOr(m.up - d * Dot(m.up, d), m.forward);
				w.side[i] = Cross(w.top[i], d);
				underarmHeight = min(underarmHeight, min(HeightOf(m, w.capCentre[i]), HeightOf(m, s)) - m.armRadius - 0.03f);
			}

			float underarmY = clamp(w.PatternYOfHeight(underarmHeight), 0.25f * patternHeight, patternHeight - 0.08f);
			float armhole = patternHeight - underarmY;
			w.capWidth = 2.0f * armhole;
			w.cuffWidth = max(2.0f * PI * (m.armRadius + style.ease + 0.01f), 0.75f * w.capWidth);
			w.cuffWidth = min(w.cuffWidth, w.capWidth);

			float upperArm = 0.5f * (Length(m.elbows[0] - w.capCentre[0]) + Length(m.elbows[1] - w.capCentre[1]));
			w.sleeveLength = max(0.05f, style.sleeveLength * upperArm);

			float neckHalfWidth = min(m.neckRadius + style.neckEase, 0.8f * w.quarter);

			int32 segments[5];
			segments[0] = SegmentsFor(2.0f * w.quarter, edge, 4);                 // Hem
			segments[1] = SegmentsFor(underarmY, edge, 2);                        // Side
			segments[2] = SegmentsFor(armhole, edge, 3);                          // Armhole
			segments[3] = SegmentsFor(w.quarter - neckHalfWidth, edge, 2);        // Shoulder
			segments[4] = SegmentsFor(PI * 0.5f * (neckHalfWidth + style.frontNeckDepth), edge, 4); // Neckline, about half the ellipse

			float sleeveSide = sqrtf(w.sleeveLength * w.sleeveLength + 0.25f * (w.capWidth - w.cuffWidth) * (w.capWidth - w.cuffWidth));
			int32 cuffSegments = SegmentsFor(w.cuffWidth, edge, 4);
			int32 underarmSegments = SegmentsFor(sleeveSide, edge, 2);

			tess.Clear();
			tess.SetInteriorSpacing(edge);
			tess.SetCustomWrap(&wrap);

			ID_CLOTH_PANEL front = AddBodice(tess, "Front Bodice", style.frontNeckDepth, neckHalfWidth, underarmY, segments);
			ID_CLOTH_PANEL back = AddBodice(tess, "Back Bodice", style.backNeckDepth, neckHalfWidth, underarmY, segments);
			ID_CLOTH_PANEL sleeves[2];
			sleeves[0] = AddSleeve(tess, "Left Sleeve", cuffSegments, underarmSegments, segments[2]);
			sleeves[1] = AddSleeve(tess, "Right Sleeve", cuffSegments, underarmSegments, segments[2]);

			// The edges of a bodice: 0 hem, 1 side and 2 armhole of the right of the pattern, 3 shoulder, 4 neckline, 5 shoulder, 6 armhole and 7 side of the left. Seen from outside, the right
			// of the front is the body's left, the right of the back the body's right
			tess.AddSeam(front, 1, back, 7, true); // Side seams
			tess.AddSeam(front, 7, back, 1, true);
			tess.AddSeam(front, 3, back, 5, true); // Shoulder seams
			tess.AddSeam(front, 5, back, 3, true);

			// Armholes to the halves of the caps. Cap A (edge 2) runs from the underarm to the top of the shoulder, cap B (edge 3) back down; the front armhole of the body's left runs up (edge 2),
			// of its right down (edge 6), and the back's the other way
			for (int32 i = 0; i < 2; i++)
			{
				bool isCapAFront = Dot(w.side[i], m.forward) > 0;
				int32 frontArmhole = i == 0 ? 2 : 6;
				int32 backArmhole = i == 0 ? 6 : 2;
				bool isFrontArmholeUp = frontArmhole == 2;
				bool isBackArmholeUp = backArmhole == 2;
				int32 frontCap = isCapAFront ? 2 : 3;
				int32 backCap = isCapAFront ? 3 : 2;
				bool isFrontCapUp = frontCap == 2;
				bool isBackCapUp = backCap == 2;
				tess.AddSeam(front, frontArmhole, sleeves[i], frontCap, isFrontArmholeUp != isFrontCapUp);
				tess.AddSeam(back, backArmhole, sleeves[i], backCap, isBackArmholeUp != isBackCapUp);
				tess.AddSeam(sleeves[i], 1, sleeves[i], 4, true); // The underarm seam closes the tube
			}

			try
			{
				tess.Build();
			}
			catch (IException&)
			{
				tess.SetCustomWrap(nullptr);
				throw;
			}
			tess.SetCustomWrap(nullptr);
		}

		int32 GetGarmentColliders(const IDollTailoring& body, const TailorMeasurements& m, ParticleCapsule* colliders, int32 capacity) const override
		{
			if (colliders == nullptr || capacity <= 0) return 0;
			int32 written = 0;
			auto add = [&](cr_vec3 a, cr_vec3 b, float radius)
			{
				if (written < capacity) colliders[written++] = ParticleCapsule{ a, b, radius };
			};

			Vec3 headBase = m.torsoAxis + m.up * (m.neckBaseHeight + 0.1f);
			bool hasHead = false;
			int32 count = body.BodyCapsuleCount();
			for (int32 i = 0; i < count; i++)
			{
				TailorCapsule c = body.GetBodyCapsule(i);
				if (c.part == ETailorBodyPart::Torso)
				{
					// The dome of a torso capsule over the shoulders lifts a garment off them: its top end is brought down along its axis until the dome is level with the shoulders
					Vec3 low = HeightOf(m, c.a) <= HeightOf(m, c.b) ? c.a : c.b;
					Vec3 high = HeightOf(m, c.a) <= HeightOf(m, c.b) ? c.b : c.a;
					float hLow = HeightOf(m, low);
					float hHigh = HeightOf(m, high);
					float limit = m.shoulderTopHeight - c.radius;
					if (hHigh > limit && hHigh > hLow)
					{
						float t = clamp((limit - hLow) / (hHigh - hLow), 0.0f, 1.0f);
						high = low + (high - low) * t;
					}
					add(low, high, c.radius);
				}
				else
				{
					if (c.part == ETailorBodyPart::Head && !hasHead)
					{
						hasHead = true;
						headBase = HeightOf(m, c.a) <= HeightOf(m, c.b) ? c.a : c.b;
					}
					add(c.a, c.b, c.radius);
				}
			}

			if (m.hasArms)
			{
				// Over the shoulders, from the neck to the arm sockets
				for (int32 i = 0; i < 2; i++)
				{
					Vec3 neck = m.torsoAxis + m.up * HeightOf(m, m.shoulders[i]);
					add(neck, m.shoulders[i], m.armRadius);
				}
			}

			// The neck, from the shoulders to the head
			Vec3 neckLow = m.torsoAxis + m.up * (m.shoulderTopHeight - m.neckRadius);
			add(neckLow, headBase, m.neckRadius);
			return written;
		}
	};
}

namespace Rococo::Tailor
{
	ROCOCO_TAILOR_API ITailorSupervisor* CreateTailor()
	{
		return new TailorImpl();
	}
}
