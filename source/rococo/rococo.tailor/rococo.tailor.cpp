// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// rococo.tailor.dll: ITailor. A body is measured from its capsules (ITailoringBody), a T-shirt with drop shoulders is drafted to the measurements as four pattern pieces, cut and sewn by
// IClothTesselator, and placed round the body: the bodices on an elliptic cylinder about the torso, folded over the shoulders to meet on top, the sleeves on cones about the upper arms.
// The rest lengths of the cloth are the pattern's, so the shirt settles to the shape of its cut. No bone names, no doll system: only capsules and their parts
#include <rococo.tailor.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <vector>
#include <algorithm>
#include <math.h>
#include <float.h>

using namespace Rococo;
using namespace Rococo::Tailor;
using namespace Rococo::Graphics;
using namespace Rococo::Maths::Physics;

namespace
{
	constexpr float PI = 3.14159265f;
	constexpr int32 SIDE_POINTS = 9; // Of the polyline of each side seam of a bodice, from the hem to the underarm
	constexpr int32 ARMHOLE_POINTS = 15; // Of the polyline of each armhole of a bodice, from the underarm to the shoulder's outer end
	constexpr int32 CAP_POINTS = 16;    // Of the polyline of each half of a sleeve cap, from the underarm to the crown
	constexpr int32 SLEEVE_SIDE_POINTS = 9; // Of the polyline of each underarm seam of a sleeve, from the cuff to the cap
	constexpr int32 PRINCESS_POINTS = 12;   // Of the polyline of each princess seam, from the hem to mid-armhole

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
		float neckHalfWidth = 0; // Of the neckline, in the pattern: the shoulders are outside it

		// The sleeves, left then right
		Vec3 capCentre[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
		Vec3 along[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };          // Down the upper arm
		Vec3 top[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };            // Perpendicular to along, up
		Vec3 side[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };           // Cross(top, along)
		Vec3 forearmAlong[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };   // Down the forearm from the elbow
		Vec3 forearmTop[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };     // Parallel-transported top across the elbow
		Vec3 forearmSide[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };    // Cross(forearmTop, forearmAlong)
		float upperArmDist[2] = { 0, 0 };                              // Distance from capCentre to elbow along the upper arm
		float sleeveLength = 0;
		float capHeight = 0;       // Of the sleeve crown above the underarm corners in the pattern
		float underarmSleeveY = 0; // Of the sleeve's underarm corners from the cuff in the pattern
		float midSleeveY = 0;      // Y of the upper-arm/elbow taper station in the sleeve pattern
		float capWidth = 0;
		float upperArmWidth = 0;   // Circumference at midSleeveY
		float cuffWidth = 0;
		float cuffBand = 0;        // Metres of the turned cuff band down the arm from the sleeve's end, 0 for no cuffs
		float cuffLip = 0;         // Metres the turned-in lip of the cuff folds inward from the cuff's mouth toward the arm
		EShirtCollar collarStyle = EShirtCollar::None;
		ID_CLOTH_PANEL collarPanel;
		ID_CLOTH_PANEL lipPanels[2]; // The turned-in lips of the cuffs, placed as the cuffs are
		ID_CLOTH_PANEL cuffPanels[2]; // The cuff bands: the left lip panel comes between them, so the right band is not EShirtPanel::RightCuff
		float frontNeckDepth = 0.08f;
		float backNeckDepth = 0.045f;
		float collarHalfLen = 0.0f;
		bool isOpenFront = false;
		float openFrontX = 0.0f;
		ID_CLOTH_PANEL frontPanels[4];
		int32 frontPanelCount = 0;
		ID_CLOTH_PANEL backPanels[3];
		int32 backPanelCount = 0;
		ID_CLOTH_PANEL sleevePanels[2];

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

		// The arc length from the front of the ellipse to the point whose lateral distance from the axis is the given fraction of a, at most the quarter
		float ArcOfLateral(float lateral) const
		{
			float theta = asinf(clamp(lateral / max(a, 0.001f), 0.0f, 1.0f));
			float f = theta / (0.5f * PI) * (float)ARC_SAMPLES;
			int32 i = min((int32)f, ARC_SAMPLES - 1);
			return arcs[i] + (arcs[i + 1] - arcs[i]) * (f - (float)i);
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
			float px = p.x;
			if (isFront && isOpenFront)
			{
				// Gently part the open front edges laterally around the torso ellipse toward the hem so the two front panels start cleanly separated and drape open without overlapping
				float patH = max(PatternHeight(), 1.0e-4f);
				float yFrac = clamp(p.y / patH, 0.0f, 1.0f);
				float hT = clamp((0.88f - yFrac) / 0.88f, 0.0f, 1.0f);
				float heightWeight = hT * hT * (3.0f - 2.0f * hT);
				float frontWeight = clamp(1.0f - fabsf(px) / max(quarter * 0.75f, 1.0e-4f), 0.0f, 1.0f);
				frontWeight *= frontWeight;
				float sideSign = px >= 0.0f ? 1.0f : -1.0f;
				constexpr float OPEN_DRAPE_SHIFT = 0.032f; // Metres of lateral parting at the hem along the front opening
				px += sideSign * OPEN_DRAPE_SHIFT * heightWeight * frontWeight;
			}
			float theta = AngleOfArc(px) + (isFront ? 0.0f : PI);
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
			return ClearOfUpperArms(m.torsoAxis + m.up * h + m.left * (a * sinf(theta)) + m.forward * (b * cosf(theta) * fold));
		}

		// The elliptic cylinder of the bodices is wider than the torso where the arms leave it, so near the armholes, the back ones most, bodice points can be placed inside an upper arm.
		// The first collision step would push such a point out of the arm on whichever side it is nearer, and one pushed out on the arm's side stays in a pinched pocket.
		// So a point inside an upper arm capsule, plus the cloth's clearance, is moved out of it towards the torso: along the way from the arm's axis to the point if that way leads
		// towards the torso axis, else straight towards the torso axis. Only the initial placement changes; the rest lengths stay those of the pattern
		Vec3 ClearOfUpperArms(cr_vec3 placed) const
		{
			constexpr float CLEARANCE = 0.008f; // Metres, the radius of the shirt's particles
			if (!m.hasArms) return placed;
			Vec3 p = placed;
			for (int32 pass = 0; pass < 2; pass++)
			{
				for (int32 i = 0; i < 2; i++)
				{
					Vec3 onPoint{ 0, 0, 0 };
					Vec3 onArm{ 0, 0, 0 };
					Maths::Kinematics::GetClosestPointsOfSegments(p, p, m.shoulders[i], m.elbows[i], onPoint, onArm);
					float clear = m.armRadius + CLEARANCE;
					Vec3 away = p - onArm;
					float distance = Length(away);
					if (distance >= clear) continue;

					// The shoulder end of the upper arm is inside the shoulder, where the bodice over the shoulder is placed: a point whose nearest place on the arm is the shoulder
					// itself, or within the arm's radius of it along the arm, is left where it is, as moving it towards the torso there buries it in the shoulder and upper back
					if (Length(onArm - m.shoulders[i]) < m.armRadius) continue;

					Vec3 axisPoint = m.torsoAxis + m.up * Dot(onArm - m.torsoAxis, m.up);
					Vec3 toTorso = axisPoint - onArm;
					Vec3 dir = distance > 1.0e-5f ? away * (1.0f / distance) : Vec3{ 0, 0, 0 };
					if (Dot(dir, toTorso) <= 0.0f) dir = NormalizeOr(toTorso, dir);
					if (Dot(dir, dir) < 0.5f) continue;

					// Step out along dir until the point is clear of the capsule. Along the radial way one step of the depth does it; towards the axis it can take more
					for (int32 k = 0; k < 64; k++)
					{
						Maths::Kinematics::GetClosestPointsOfSegments(p, p, m.shoulders[i], m.elbows[i], onPoint, onArm);
						float depth = clear - Length(p - onArm);
						if (depth <= 0.0f) break;
						p = p + dir * max(0.0005f, depth);
					}
				}
			}
			return p;
		}

		// The shoulder fold closes front and back onto one line across the top, which runs through the neck opening. So the neckline, the neck ends of the shoulder seams and the bodice
		// near them are drafted inside the opening, up to 8 cm under the body's surface, and the collider mesh does not always find them there: with the appendage triangles inside the body
		// dropped, the outer neck is nearer to some of them than the body, and they stay in the opening. From there they sink through the opening and the shirt is pulled off the shoulders,
		// and while they sit in it they jitter against the neck.
		float SleeveWidthAt(float y) const
		{
			if (underarmSleeveY <= 0.0f) return capWidth;
			float clampedY = clamp(y, 0.0f, underarmSleeveY);
			if (midSleeveY > 0.0f && midSleeveY < underarmSleeveY)
			{
				if (clampedY <= midSleeveY)
				{
					float f = clampedY / midSleeveY;
					return cuffWidth + (upperArmWidth - cuffWidth) * f;
				}
				float f = (clampedY - midSleeveY) / (underarmSleeveY - midSleeveY);
				return upperArmWidth + (capWidth - upperArmWidth) * f;
			}
			float f = clampedY / underarmSleeveY;
			return cuffWidth + (capWidth - cuffWidth) * f;
		}

		Vec3 PlaceSleeve(int32 i, Vec2 p) const
		{
			float width = SleeveWidthAt(p.y);
			float radius = width / (2.0f * PI);
			float psi = width > 0 ? 2.0f * PI * p.x / width : 0.0f;
			float midCapY = underarmSleeveY + 0.5f * capHeight;
			float s = midCapY - p.y;
			Vec3 centre{ 0, 0, 0 };
			Vec3 frameTop = top[i];
			Vec3 frameSide = side[i];
			if (m.hasForearms && s > upperArmDist[i])
			{
				float fs = s - upperArmDist[i];
				centre = capCentre[i] + along[i] * upperArmDist[i] + forearmAlong[i] * fs;
				frameTop = forearmTop[i];
				frameSide = forearmSide[i];
			}
			else
			{
				centre = capCentre[i] + along[i] * s;
			}
			return centre + (frameTop * cosf(psi) + frameSide * sinf(psi)) * radius;
		}

		// A turned cuff: from the sleeve's end (y = 0) down the arm to the cuff's mouth (y = -cuffBand), a band at the sleeve's cuff radius, as a turned-back cuff
		// stands a little proud of the sleeve. From the mouth on, the hem lip turns inward, toward the arm's axis, by cuffLip at its return edge (y = -cuffBand - lip),
		// which is pinned, so the lip closes onto the arm and hides the thin edge of the cloth
		Vec3 PlaceCuff(int32 i, Vec2 p) const
		{
			Vec3 surface = PlaceSleeve(i, p);
			float lipStart = -cuffBand;
			if (p.y >= lipStart || cuffLip <= 0.0f) return surface;

			// The axis of the arm at p: the middle of two opposite points of the sleeve's placement there
			Vec3 oppositeA = PlaceSleeve(i, Vec2{ 0.0f, p.y });
			Vec3 oppositeB = PlaceSleeve(i, Vec2{ 0.5f * cuffWidth, p.y });
			Vec3 centre = (oppositeA + oppositeB) * 0.5f;
			Vec3 radial = surface - centre;
			float radius = Length(radial);
			if (radius < 1.0e-5f) return surface;

			// A quarter turn of the lip: it leaves the mouth along the arm and ends turned in, so its normals curve round the fold
			float lipT = clamp((lipStart - p.y) / cuffLip, 0.0f, 1.0f);
			float inward = min(cuffLip, 0.6f * radius) * (1.0f - cosf(0.5f * PI * lipT));
			// Straight on down the arm, so the lip continues the cuff's lines and the pinned return edge stays a ring parallel to the mouth:
			// turned back up inside the cuff, the lip folded over the mouth and pulled the loose cuff mouth into a sharp point at the underarm
			return centre + radial * ((radius - inward) / radius);
		}

		// A turned-down shirt collar or notched collar-and-lapel around the neckline.
		// Pattern x runs from -collarHalfLen (right front tip) through -neckHalfWidth (right shoulder), 0 (centre back), +neckHalfWidth (left shoulder) to +collarHalfLen (left front tip).
		// Pattern y runs from 0 at the neckline/roll seam outward to the collar/lapel hem.
		Vec3 PlaceCollar(Vec2 p) const
		{
			float patH = PatternHeight();
			float absX = fabsf(p.x);
			bool isBack = absX <= neckHalfWidth;

			if (isBack)
			{
				// Matches back edge 4 exactly at p.y == 0 (body's right at -neckHalfWidth, body's left at +neckHalfWidth)
				float u = 0.5f + 0.5f * (p.x / max(neckHalfWidth, 1.0e-4f));
				Vec2 backNeck{ -p.x, patH - backNeckDepth * 0.5f * (1.0f - cosf(2.0f * PI * u)) };
				Vec3 base = PlaceBodice(false, backNeck);
				Vec3 horiz = Horizontal(m, base - m.torsoAxis);
				float baseR = Length(horiz);
				Vec3 radial = NormalizeOr(horiz, -m.forward);
				float extraR = max(0.0f, (neckHalfWidth + 0.004f) - baseR);

				float standH = collarStyle == EShirtCollar::Lapel ? 0.018f : 0.020f;
				float foldW = collarStyle == EShirtCollar::Lapel ? 0.042f : 0.048f;
				if (p.y <= standH)
				{
					float t = p.y / standH;
					return base + m.up * (standH * t) + radial * ((extraR + 0.005f) * t);
				}
				float t = clamp((p.y - standH) / foldW, 0.0f, 1.0f);
				float out = extraR + 0.005f + 0.016f * sinf(0.5f * PI * min(1.0f, t * 1.4f)) + 0.014f * t;
				float upOff = standH + 0.006f * sinf(PI * min(1.0f, t * 1.6f)) - (foldW * 0.85f) * t;
				return base + m.up * upOff + radial * out;
			}

			float sideSign = p.x >= 0.0f ? 1.0f : -1.0f; // +1 body left, -1 body right
			float span = max(collarHalfLen - neckHalfWidth, 1.0e-4f);
			float s = clamp((absX - neckHalfWidth) / span, 0.0f, 1.0f); // 0 at shoulder-neck corner, 1 at centre-front tip

			if (collarStyle == EShirtCollar::Collar)
			{
				// Front collar is sewn directly to the front neckline from shoulder-neck corner (s == 0) to centre-front (s == 1)
				float frontU = 0.5f * s;
				float xStart = isOpenFront ? openFrontX : 0.0f;
				float xFront = sideSign * (xStart + (neckHalfWidth - xStart) * cosf(PI * frontU));
				float yFront = patH - frontNeckDepth * 0.5f * (1.0f - cosf(2.0f * PI * frontU));
				Vec3 base = PlaceBodice(true, Vec2{ xFront, yFront });
				Vec3 horiz = Horizontal(m, base - m.torsoAxis);
				float baseR = Length(horiz);
				Vec3 radial = NormalizeOr(horiz, m.forward);
				float extraR = max(0.0f, (neckHalfWidth + 0.004f) - baseR);

				float standH = 0.020f * (1.0f - 0.35f * s);
				float foldW = 0.048f;
				if (p.y <= standH)
				{
					float t = p.y / max(standH, 1.0e-4f);
					float standSpread = sideSign * 0.002f * s * s * t;
					return base + m.up * (standH * t) + radial * ((extraR + 0.005f) * t) + m.left * standSpread;
				}
				float t = clamp((p.y - standH) / foldW, 0.0f, 1.0f);
				float out = extraR + 0.005f + 0.016f * sinf(0.5f * PI * min(1.0f, t * 1.4f)) + 0.014f * t;
				float upOff = standH + 0.006f * sinf(PI * min(1.0f, t * 1.6f)) - (foldW * 0.85f) * t;
				// Spread the left and right folded collar points apart laterally at centre-front so they form a clean V-opening over the chest
				float tipSpread = sideSign * (0.002f + 0.035f * t) * s * s;
				return base + m.up * upOff + radial * out + m.left * tipSpread;
			}

			// Lapel: roll line sweeps down the upper chest from shoulder-neck corner to sternum V-bottom,
			// folding outward into flat, chest-hugging notched lapels
			float tipX = min(0.014f, 0.5f * neckHalfWidth);
			float xFront = sideSign * (neckHalfWidth + (tipX - neckHalfWidth) * s);
			float yRollEnd = max(0.25f * patH, patH - frontNeckDepth - 0.13f);
			// Straight in the pattern from the shoulder-neck corner to the sternum tip, so that its arc-length fraction is s, as on the straight roll edge of the collar panel:
			// the front bodice is cut along this line and sewn to that edge vertex for vertex
			float yFront = patH + (yRollEnd - patH) * s;
			Vec3 base = PlaceBodice(true, Vec2{ xFront, yFront }) + m.forward * 0.006f;

			// Blend from collar-stand geometry at the shoulder (s == 0) to flat outward chest lapel (s >= 0.20)
			float lapelBlend = clamp(s / 0.20f, 0.0f, 1.0f);
			Vec3 radial = NormalizeOr(Horizontal(m, base - m.torsoAxis), m.forward);

			float standH = 0.018f;
			float foldW = 0.042f;
			Vec3 collarPos{ 0, 0, 0 };
			if (p.y <= standH)
			{
				float t = p.y / standH;
				collarPos = base + m.up * (standH * t) + radial * (0.005f * t);
			}
			else
			{
				float t = clamp((p.y - standH) / foldW, 0.0f, 1.0f);
				float out = 0.005f + 0.016f * sinf(0.5f * PI * min(1.0f, t * 1.4f)) + 0.014f * t;
				float upOff = standH + 0.006f * sinf(PI * min(1.0f, t * 1.6f)) - (foldW * 0.85f) * t;
				collarPos = base + m.up * upOff + radial * out;
			}

			// Flat lapel leaf: extends laterally outward from the V-roll line along the chest surface, staying ~8 mm proud
			float lapelX = xFront + sideSign * p.y * 0.92f;
			float lapelY = yFront + p.y * 0.28f;
			Vec3 lapelSurface = PlaceBodice(true, Vec2{ clamp(lapelX, -quarter * 0.95f, quarter * 0.95f), clamp(lapelY, 0.02f, patH) });
			Vec3 lapelOut = NormalizeOr(Horizontal(m, lapelSurface - m.torsoAxis), m.forward);
			Vec3 lapelPos = lapelSurface + lapelOut * (0.007f + 0.004f * clamp(p.y / 0.06f, 0.0f, 1.0f));

			// The roll seam (p.y == 0) lies on the bodice itself, where the cut front edge is, so the sewn roll line neither lifts off the chest nor averages two placements
			if (p.y <= 0.0f) return PlaceBodice(true, Vec2{ xFront, yFront });

			return collarPos + (lapelPos - collarPos) * lapelBlend;
		}

		Vec3 PlacePatternPoint(ID_CLOTH_PANEL panel, Vec2 p) const override
		{
			if (panel == collarPanel) return PlaceCollar(p);
			for (int32 i = 0; i < frontPanelCount; i++)
			{
				if (panel == frontPanels[i]) return PlaceBodice(true, p);
			}
			for (int32 i = 0; i < backPanelCount; i++)
			{
				if (panel == backPanels[i]) return PlaceBodice(false, p);
			}
			for (int32 i = 0; i < 2; i++)
			{
				if (sleevePanels[i] && panel == sleevePanels[i]) return PlaceSleeve(i, p);
				if (cuffPanels[i] && panel == cuffPanels[i]) return PlaceCuff(i, p);
				if (lipPanels[i] && panel == lipPanels[i]) return PlaceCuff(i, p);
			}
			return m.torsoAxis;
		}
	};

	class TailorImpl final : public ITailorSupervisor
	{
		ShirtWrap wrap;

		// The length of a polyline
		static float PolylineLength(const Vec2* points, int32 count)
		{
			float length = 0;
			for (int32 i = 1; i < count; i++) length += Length(points[i] - points[i - 1]);
			return length;
		}

		// The arc length of one half of the raised-cosine sleeve cap, from its underarm corner to the crown
		static float HalfCapLength(float capWidth, float capHeight)
		{
			float halfCap = 0.5f * capWidth;
			Vec2 pts[CAP_POINTS + 1];
			for (int32 k = 0; k <= CAP_POINTS; k++)
			{
				float t = k / (float)CAP_POINTS;
				pts[k] = Vec2{ halfCap * (1.0f - t), 0.5f * capHeight * (1.0f - cosf(PI * t)) };
			}
			return PolylineLength(pts, CAP_POINTS + 1);
		}

		// A bodice, front or back: the hem, the side, the armhole, the shoulder, the neckline, the other shoulder, armhole and side, anticlockwise seen from outside.
		// The sides curve in to the waist, the shoulders slope down from the neckline to the armholes, and the neckline is a rounded crew that meets the shoulders smoothly
		// neckSplit: 0 keeps the crew neckline as one edge, 4.
		// 1, for a shirt collar, splits the front neckline at centre-front into two half-neckline edges, 4 and 5, and splitSegments is the segment count of each half.
		// 2, for a notched lapel, cuts the front along the lapel roll lines, and splitSegments is the segment count of each roll edge, matching the collar panel's front base edges.
		// The neckline is then three edges: 4 the body's left roll line, 5 the short bridge across the bottom of the V, 6 the body's right roll line.
		// The edges after the neckline move up by the number of edges the neckline gained: one for a shirt collar, two for a lapel
		ID_CLOTH_PANEL AddBodice(IClothTesselator& tess, cstr name, float neckDepth, float neckHalfWidth, const Vec2* side, int32 sideCount, const Vec2* armhole, int32 armholeCount, const int32 segments[5], int32 neckSplit = 0, int32 splitSegments = 0)
		{
			float top = wrap.PatternHeight();
			ID_CLOTH_PANEL id = tess.BeginPanel(name);
			Vec2 hem{ -side[0].x, 0 };
			tess.AddEdge(&hem, 1, segments[0]);
			tess.AddEdge(side, sideCount - 1, segments[1]); // Up to the underarm, which starts the armhole edge
			tess.AddEdge(armhole, armholeCount - 1, segments[2]); // From the underarm, scooping into the bodice, to the shoulder's outer end, which starts the shoulder edge
			Vec2 armholeTop = armhole[armholeCount - 1]; // The armhole's points run from the underarm to the shoulder's outer end, which starts the shoulder edge
			tess.AddEdge(&armholeTop, 1, segments[3]);

			// A raised cosine: flat where it leaves each shoulder and round at the bottom, so there is no corner at the neck
			constexpr int32 NECK_POINTS = 16;
			Vec2 neck[NECK_POINTS];
			for (int32 k = 0; k < NECK_POINTS; k++)
			{
				float u = k / (float)NECK_POINTS;
				neck[k] = Vec2{ neckHalfWidth * cosf(PI * u), top - neckDepth * 0.5f * (1.0f - cosf(2.0f * PI * u)) };
			}
			if (neckSplit == 1 && splitSegments > 0)
			{
				// Split at centre-front (k = NECK_POINTS / 2, u = 0.5) so left and right halves of a shirt collar can sew directly onto the front neckline
				tess.AddEdge(neck, NECK_POINTS / 2, splitSegments);
				tess.AddEdge(neck + NECK_POINTS / 2, NECK_POINTS / 2, splitSegments);
			}
			else if (neckSplit == 2 && splitSegments > 0)
			{
				// The lapel is the front folded back along its roll line, so the front is cut away inside the roll lines: from the body's left shoulder-neck corner straight down
				// to the left sternum tip, across to the right sternum tip, and straight up to the body's right shoulder-neck corner. The same lines PlaceCollar uses for the roll seam
				float tipX = min(0.014f, 0.5f * neckHalfWidth);
				float yRollEnd = max(0.25f * top, top - neckDepth - 0.13f);
				Vec2 leftRoll{ neckHalfWidth, top };
				tess.AddEdge(&leftRoll, 1, splitSegments);
				Vec2 bridge{ tipX, yRollEnd };
				tess.AddEdge(&bridge, 1, 1);
				Vec2 rightRoll{ -tipX, yRollEnd };
				tess.AddEdge(&rightRoll, 1, splitSegments);
			}
			else
			{
				tess.AddEdge(neck, NECK_POINTS, segments[4]);
			}

			Vec2 otherShoulder{ -neckHalfWidth, top };
			tess.AddEdge(&otherShoulder, 1, segments[3]);
			Vec2 otherArmhole[ARMHOLE_POINTS];
			for (int32 i = 0; i < armholeCount - 1; i++) otherArmhole[i] = Vec2{ -armhole[armholeCount - 1 - i].x, armhole[armholeCount - 1 - i].y };
			tess.AddEdge(otherArmhole, armholeCount - 1, segments[2]); // Down to the underarm, which starts the side edge

			// The other side, from the underarm down to the hem, the mirror of the first
			Vec2 otherSide[SIDE_POINTS]; // From the underarm down, without the hem corner, which starts the hem edge
			for (int32 i = 0; i < sideCount - 1; i++) otherSide[i] = Vec2{ -side[sideCount - 1 - i].x, side[sideCount - 1 - i].y };
			tess.AddEdge(otherSide, sideCount - 1, segments[1]);
			tess.EndPanel();

			ClothPanelPlacement placement;
			placement.wrap = EClothWrap::Custom;
			tess.SetPlacement(id, placement);
			return id;
		}

		// Helper: add a symmetric princess-line centre panel (Closed front or Back): hem, +x princess, +x upper armhole, +x shoulder, neckline, -x shoulder, -x upper armhole, -x princess
		ID_CLOTH_PANEL AddPrincessCentreBodice(
			IClothTesselator& tess, cstr name, float neckDepth, float neckHalfWidth,
			const Vec2* princess, int32 princessCount,
			const Vec2* armhole, int32 armholeCount, int32 midArmIdx,
			int32 centreHemSegs, int32 princessSegs, int32 upperArmSegs, int32 shoulderSegs, int32 neckSegs,
			int32 neckSplit = 0, int32 splitSegments = 0)
		{
			float top = wrap.PatternHeight();
			ID_CLOTH_PANEL id = tess.BeginPanel(name);
			Vec2 hem{ -princess[0].x, 0.0f };
			tess.AddEdge(&hem, 1, centreHemSegs);
			tess.AddEdge(princess, princessCount - 1, princessSegs);
			tess.AddEdge(armhole + midArmIdx, armholeCount - 1 - midArmIdx, upperArmSegs);
			Vec2 armholeTop = armhole[armholeCount - 1];
			tess.AddEdge(&armholeTop, 1, shoulderSegs);

			constexpr int32 NECK_POINTS = 16;
			Vec2 neck[NECK_POINTS];
			for (int32 k = 0; k < NECK_POINTS; k++)
			{
				float u = k / (float)NECK_POINTS;
				neck[k] = Vec2{ neckHalfWidth * cosf(PI * u), top - neckDepth * 0.5f * (1.0f - cosf(2.0f * PI * u)) };
			}
			if (neckSplit == 1 && splitSegments > 0)
			{
				tess.AddEdge(neck, NECK_POINTS / 2, splitSegments);
				tess.AddEdge(neck + NECK_POINTS / 2, NECK_POINTS / 2, splitSegments);
			}
			else if (neckSplit == 2 && splitSegments > 0)
			{
				float tipX = min(0.014f, 0.5f * neckHalfWidth);
				float yRollEnd = max(0.25f * top, top - neckDepth - 0.13f);
				Vec2 leftRoll{ neckHalfWidth, top };
				tess.AddEdge(&leftRoll, 1, splitSegments);
				Vec2 bridge{ tipX, yRollEnd };
				tess.AddEdge(&bridge, 1, 1);
				Vec2 rightRoll{ -tipX, yRollEnd };
				tess.AddEdge(&rightRoll, 1, splitSegments);
			}
			else
			{
				tess.AddEdge(neck, NECK_POINTS, neckSegs);
			}

			Vec2 otherShoulder{ -neckHalfWidth, top };
			tess.AddEdge(&otherShoulder, 1, shoulderSegs);
			Vec2 otherUpperArm[ARMHOLE_POINTS];
			int32 upperCount = armholeCount - 1 - midArmIdx;
			for (int32 i = 0; i < upperCount; i++)
			{
				const Vec2& pt = armhole[armholeCount - 1 - i];
				otherUpperArm[i] = Vec2{ -pt.x, pt.y };
			}
			tess.AddEdge(otherUpperArm, upperCount, upperArmSegs);

			Vec2 otherPrincess[PRINCESS_POINTS];
			for (int32 i = 0; i < princessCount - 1; i++)
			{
				const Vec2& pt = princess[princessCount - 1 - i];
				otherPrincess[i] = Vec2{ -pt.x, pt.y };
			}
			tess.AddEdge(otherPrincess, princessCount - 1, princessSegs);
			tess.EndPanel();

			ClothPanelPlacement placement;
			placement.wrap = EClothWrap::Custom;
			tess.SetPlacement(id, placement);
			return id;
		}

		// Helper: add a princess-line side panel (+x side when isPosX is true, -x mirror otherwise).
		// +x panel edges: 0 hem, 1 side (up), 2 lower armhole (up), 3 princess (down).
		// -x panel edges: 0 hem, 1 princess (up), 2 lower armhole (down), 3 side (down).
		ID_CLOTH_PANEL AddPrincessSidePanel(
			IClothTesselator& tess, cstr name, bool isPosX,
			const Vec2* side, int32 sideCount,
			const Vec2* armhole, int32 midArmIdx,
			const Vec2* princess, int32 princessCount,
			int32 sideHemSegs, int32 sideSegs, int32 lowerArmSegs, int32 princessSegs)
		{
			ID_CLOTH_PANEL id = tess.BeginPanel(name);
			if (isPosX)
			{
				Vec2 hem{ princess[0].x, 0.0f };
				tess.AddEdge(&hem, 1, sideHemSegs);
				tess.AddEdge(side, sideCount - 1, sideSegs);
				tess.AddEdge(armhole, midArmIdx, lowerArmSegs);
				Vec2 pDown[PRINCESS_POINTS];
				for (int32 i = 0; i < princessCount - 1; i++) pDown[i] = princess[princessCount - 1 - i];
				tess.AddEdge(pDown, princessCount - 1, princessSegs);
			}
			else
			{
				Vec2 hem{ -side[0].x, 0.0f };
				tess.AddEdge(&hem, 1, sideHemSegs);
				Vec2 pUp[PRINCESS_POINTS];
				for (int32 i = 0; i < princessCount - 1; i++) pUp[i] = Vec2{ -princess[i].x, princess[i].y };
				tess.AddEdge(pUp, princessCount - 1, princessSegs);
				Vec2 armDown[ARMHOLE_POINTS];
				for (int32 i = 0; i < midArmIdx; i++)
				{
					const Vec2& pt = armhole[midArmIdx - i];
					armDown[i] = Vec2{ -pt.x, pt.y };
				}
				tess.AddEdge(armDown, midArmIdx, lowerArmSegs);
				Vec2 sideDown[SIDE_POINTS];
				for (int32 i = 0; i < sideCount - 1; i++)
				{
					const Vec2& pt = side[sideCount - 1 - i];
					sideDown[i] = Vec2{ -pt.x, pt.y };
				}
				tess.AddEdge(sideDown, sideCount - 1, sideSegs);
			}
			tess.EndPanel();

			ClothPanelPlacement placement;
			placement.wrap = EClothWrap::Custom;
			tess.SetPlacement(id, placement);
			return id;
		}

		// Helper: add one half of an Open front bodice (either full half when outerCurve==side, or centre half when outerCurve==princess).
		// +x panel (body's left) edges: 0 hem, 1 outer (up), 2 armhole (up), 3 shoulder, 4 neckline/roll (down), 5 front opening (down).
		// -x panel (body's right) edges: 0 hem, 1 front opening (up), 2 neckline/roll (up), 3 shoulder, 4 armhole (down), 5 outer (down).
		ID_CLOTH_PANEL AddOpenFrontHalfPanel(
			IClothTesselator& tess, cstr name, bool isPosX,
			float neckDepth, float neckHalfWidth, float openX, bool isLapel,
			const Vec2* outerCurve, int32 outerCount,
			const Vec2* armCurve, int32 armCount,
			int32 hemSegs, int32 outerSegs, int32 armSegs, int32 shoulderSegs, int32 neckSegs, int32 openSegs)
		{
			float top = wrap.PatternHeight();
			float yRollEnd = max(0.25f * top, top - neckDepth - 0.13f);
			float yOpenTop = isLapel ? yRollEnd : (top - neckDepth);
			constexpr int32 HALF_NECK_POINTS = 8;

			ID_CLOTH_PANEL id = tess.BeginPanel(name);
			if (isPosX)
			{
				Vec2 hem{ openX, 0.0f };
				tess.AddEdge(&hem, 1, hemSegs);
				tess.AddEdge(outerCurve, outerCount - 1, outerSegs);
				tess.AddEdge(armCurve, armCount - 1, armSegs);
				Vec2 armTop = armCurve[armCount - 1];
				tess.AddEdge(&armTop, 1, shoulderSegs);
				if (isLapel)
				{
					Vec2 rollStart{ neckHalfWidth, top };
					tess.AddEdge(&rollStart, 1, neckSegs);
				}
				else
				{
					Vec2 neckPts[HALF_NECK_POINTS];
					for (int32 k = 0; k < HALF_NECK_POINTS; k++)
					{
						float u = 0.5f * (k / (float)HALF_NECK_POINTS);
						neckPts[k] = Vec2{ openX + (neckHalfWidth - openX) * cosf(PI * u), top - neckDepth * 0.5f * (1.0f - cosf(2.0f * PI * u)) };
					}
					tess.AddEdge(neckPts, HALF_NECK_POINTS, neckSegs);
				}
				Vec2 openTop{ openX, yOpenTop };
				tess.AddEdge(&openTop, 1, openSegs);
			}
			else
			{
				Vec2 hem{ -outerCurve[0].x, 0.0f };
				tess.AddEdge(&hem, 1, hemSegs);
				Vec2 openBot{ -openX, 0.0f };
				tess.AddEdge(&openBot, 1, openSegs);
				if (isLapel)
				{
					Vec2 rollStart{ -openX, yOpenTop };
					tess.AddEdge(&rollStart, 1, neckSegs);
				}
				else
				{
					Vec2 neckPts[HALF_NECK_POINTS];
					for (int32 k = 0; k < HALF_NECK_POINTS; k++)
					{
						float u = 0.5f + 0.5f * (k / (float)HALF_NECK_POINTS);
						neckPts[k] = Vec2{ -openX + (neckHalfWidth - openX) * cosf(PI * u), top - neckDepth * 0.5f * (1.0f - cosf(2.0f * PI * u)) };
					}
					tess.AddEdge(neckPts, HALF_NECK_POINTS, neckSegs);
				}
				Vec2 otherShoulder{ -neckHalfWidth, top };
				tess.AddEdge(&otherShoulder, 1, shoulderSegs);
				Vec2 armDown[ARMHOLE_POINTS];
				for (int32 i = 0; i < armCount - 1; i++)
				{
					const Vec2& pt = armCurve[armCount - 1 - i];
					armDown[i] = Vec2{ -pt.x, pt.y };
				}
				tess.AddEdge(armDown, armCount - 1, armSegs);
				Vec2 outerDown[PRINCESS_POINTS > SIDE_POINTS ? PRINCESS_POINTS : SIDE_POINTS];
				for (int32 i = 0; i < outerCount - 1; i++)
				{
					const Vec2& pt = outerCurve[outerCount - 1 - i];
					outerDown[i] = Vec2{ -pt.x, pt.y };
				}
				tess.AddEdge(outerDown, outerCount - 1, outerSegs);
			}
			tess.EndPanel();

			ClothPanelPlacement placement;
			placement.wrap = EClothWrap::Custom;
			tess.SetPlacement(id, placement);
			return id;
		}

		// A set-in sleeve, a tube cut open along its underside: the cuff, an underarm side, the two curved halves of the cap (bell-shaped raised cosine, hollow at the underarm and convex at the crown), and the other underarm side.
		// When splitCap is true (for princess-line armhole seams), each half of the cap is split at mid-cap into lowerCapSegs and upperCapSegs (edges 2..5 instead of 2..3)
		ID_CLOTH_PANEL AddSleeve(IClothTesselator& tess, cstr name, int32 cuffSegments, int32 underarmSegments, int32 capSegments, bool splitCap = false, int32 lowerCapSegs = 0, int32 upperCapSegs = 0)
		{
			float uY = wrap.underarmSleeveY;
			float capH = wrap.capHeight;
			float halfCap = 0.5f * wrap.capWidth;
			float halfCuff = 0.5f * wrap.cuffWidth;
			ID_CLOTH_PANEL id = tess.BeginPanel(name);
			Vec2 cuff{ -halfCuff, 0 };
			tess.AddEdge(&cuff, 1, cuffSegments);

			Vec2 rightSide[SLEEVE_SIDE_POINTS - 1];
			for (int32 k = 0; k < SLEEVE_SIDE_POINTS - 1; k++)
			{
				float y = uY * k / (float)(SLEEVE_SIDE_POINTS - 1);
				rightSide[k] = Vec2{ 0.5f * wrap.SleeveWidthAt(y), y };
			}
			tess.AddEdge(rightSide, SLEEVE_SIDE_POINTS - 1, underarmSegments);

			Vec2 capA[CAP_POINTS];
			for (int32 k = 0; k < CAP_POINTS; k++)
			{
				float t = k / (float)CAP_POINTS;
				capA[k] = Vec2{ halfCap * (1.0f - t), uY + 0.5f * capH * (1.0f - cosf(PI * t)) };
			}
			if (splitCap)
			{
				constexpr int32 HALF_CAP = CAP_POINTS / 2;
				tess.AddEdge(capA, HALF_CAP, lowerCapSegs);
				tess.AddEdge(capA + HALF_CAP, CAP_POINTS - HALF_CAP, upperCapSegs);
			}
			else
			{
				tess.AddEdge(capA, CAP_POINTS, capSegments);
			}

			Vec2 capB[CAP_POINTS];
			for (int32 k = 0; k < CAP_POINTS; k++)
			{
				float t = k / (float)CAP_POINTS;
				capB[k] = Vec2{ -halfCap * t, uY + 0.5f * capH * (1.0f + cosf(PI * t)) };
			}
			if (splitCap)
			{
				constexpr int32 HALF_CAP = CAP_POINTS / 2;
				tess.AddEdge(capB, HALF_CAP, upperCapSegs);
				tess.AddEdge(capB + HALF_CAP, CAP_POINTS - HALF_CAP, lowerCapSegs);
			}
			else
			{
				tess.AddEdge(capB, CAP_POINTS, capSegments);
			}

			Vec2 leftSide[SLEEVE_SIDE_POINTS - 1];
			for (int32 k = 0; k < SLEEVE_SIDE_POINTS - 1; k++)
			{
				float y = uY * (SLEEVE_SIDE_POINTS - 1 - k) / (float)(SLEEVE_SIDE_POINTS - 1);
				leftSide[k] = Vec2{ -0.5f * wrap.SleeveWidthAt(y), y };
			}
			tess.AddEdge(leftSide, SLEEVE_SIDE_POINTS - 1, underarmSegments);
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

		bool TryMeasure(const ITailoringBody& body, TailorMeasurements& m) const override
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

			bool hasForearmSide[2] = { false, false };
			if (m.hasArms)
			{
				for (int32 i = 0; i < count; i++)
				{
					TailorCapsule c = body.GetBodyCapsule(i);
					if (c.part != ETailorBodyPart::Forearm) continue;
					Vec3 mid = (c.a + c.b) * 0.5f;
					int32 s = Dot(mid - m.torsoAxis, m.left) >= 0 ? 0 : 1;
					float da = Length(c.a - m.elbows[s]);
					float db = Length(c.b - m.elbows[s]);
					m.wrists[s] = da <= db ? c.b : c.a;
					m.forearmRadius = max(m.forearmRadius, c.radius);
					hasForearmSide[s] = true;
				}
			}
			m.hasForearms = m.hasArms && hasForearmSide[0] && hasForearmSide[1];
			if (!m.hasForearms || m.forearmRadius <= 0.0f) m.forearmRadius = m.armRadius;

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
			wrap.cuffBand = clamp(style.cuffHeight, 0.0f, 0.12f);
			wrap.cuffLip = wrap.cuffBand > 0.0f ? clamp(style.cuffTurnIn, 0.002f, 0.02f) : 0.0f;
			wrap.collarStyle = style.collarStyle == EShirtCollar::Collar ? EShirtCollar::Collar
				: style.collarStyle == EShirtCollar::Lapel ? EShirtCollar::Lapel
				: EShirtCollar::None;
			wrap.collarPanel = ID_CLOTH_PANEL();
			wrap.lipPanels[0] = wrap.lipPanels[1] = ID_CLOTH_PANEL();
			wrap.cuffPanels[0] = wrap.cuffPanels[1] = ID_CLOTH_PANEL();
			wrap.sleevePanels[0] = wrap.sleevePanels[1] = ID_CLOTH_PANEL();
			wrap.frontPanelCount = 0;
			wrap.backPanelCount = 0;
			wrap.isOpenFront = style.frontStyle == EShirtFront::Open;
			wrap.openFrontX = 0.0f;
			wrap.frontNeckDepth = style.frontNeckDepth;
			wrap.backNeckDepth = style.backNeckDepth;
			wrap.collarHalfLen = 0.0f;

			float fit = clamp(style.fit, -1.0f, 1.0f);
			float effEase = fit >= 0.0f
				? style.ease + (0.005f - style.ease) * fit
				: style.ease + (-fit) * 0.045f;
			effEase = max(0.004f, effEase);

			auto& w = wrap;
			w.m = m;
			w.a = m.halfWidth + effEase;
			w.b = m.halfDepth + effEase;
			w.MakeArcTable();

			float topHeight = m.shoulderTopHeight + effEase;
			w.hemHeight = m.waistHeight - style.lengthBelowWaist;
			w.foldBase = topHeight - w.b;
			w.straightLength = max(0.05f, w.foldBase - w.hemHeight);
			w.foldBase = w.hemHeight + w.straightLength;
			float patternHeight = w.PatternHeight();

			// The sleeves start where the arms leave the side of the bodice. Underarm clearance below the arm follows Winifred Aldrich, Metric Pattern Cutting for Women's Wear (5th ed., close-fitting
			// bodice p. 16: armscye depth + 0.5 cm), scaled here from the arm radius (~0.7 cm on a 4.5 cm arm)
			float underarmClearance = 0.15f * m.armRadius;
			float armDownSum = 0.0f;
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
				w.upperArmDist[i] = Length(m.elbows[i] - w.capCentre[i]);
				if (m.hasForearms)
				{
					Vec3 fa = NormalizeOr(m.wrists[i] - m.elbows[i], d);
					w.forearmAlong[i] = fa;
					Vec3 ft = NormalizeOr(w.top[i] - fa * Dot(w.top[i], fa), NormalizeOr(m.up - fa * Dot(m.up, fa), m.forward));
					w.forearmTop[i] = ft;
					w.forearmSide[i] = Cross(ft, fa);
				}
				else
				{
					w.forearmAlong[i] = d;
					w.forearmTop[i] = w.top[i];
					w.forearmSide[i] = w.side[i];
				}
				armDownSum += clamp(-Dot(d, m.up), 0.0f, 1.0f);
				underarmHeight = min(underarmHeight, min(HeightOf(m, w.capCentre[i]), HeightOf(m, s)) - m.armRadius - underarmClearance);
			}
			float armDownSin = 0.5f * armDownSum;

			float underarmY = clamp(w.PatternYOfHeight(underarmHeight), 0.25f * patternHeight, patternHeight - 0.08f);

			// The shoulder seam slopes down from the neckline to the armhole, by shoulderDrop in height, but stays on the fold over the shoulders and leaves the armhole some length
			float shoulderY = w.PatternYOfHeight(max(w.foldBase + 0.25f * w.b, topHeight - max(0.0f, style.shoulderDrop)));
			shoulderY = clamp(shoulderY, underarmY + 0.04f, patternHeight);

			// The sleeves fit the upper arm with sleeveEase all round: the armhole is half the sleeve's circumference, and the shoulder's outer end is lowered until the armhole is that long
			float sleeveRadius = m.armRadius + max(0.0f, style.sleeveEase);
			float armholeTarget = PI * sleeveRadius;
			if (shoulderY - underarmY > armholeTarget) shoulderY = underarmY + armholeTarget;

			float upperArm = 0.5f * (w.upperArmDist[0] + w.upperArmDist[1]);
			float forearmLength = m.hasForearms
				? 0.5f * (Length(m.wrists[0] - m.elbows[0]) + Length(m.wrists[1] - m.elbows[1]))
				: 0.9f * upperArm;
			float clampedSleeveLen = clamp(style.sleeveLength, 0.15f, 2.0f);
			float totalSleeveLen = clampedSleeveLen <= 1.0f
				? clampedSleeveLen * upperArm
				: upperArm + (clampedSleeveLen - 1.0f) * forearmLength;
			w.sleeveLength = max(0.05f, totalSleeveLen);

			float neckHalfWidth = min(m.neckRadius + style.neckEase, 0.8f * w.quarter);
			w.neckHalfWidth = neckHalfWidth;

			// The sides: full at the chest up to the underarm, drawn in to the waist, and let out a little over the hips at the hem

			// Under the arms the bodice is only as wide as the torso itself, not the ellipse, which is widened to the arm sockets and stands off by the ease: cut to the ellipse,
			// the side seam and the underarm flare out from the ribcage below the armhole and bridge the hollow under the arm. So the side seam ends at the underarm at the arc of
			// the torso's half depth (its capsule radius), and the armhole starts there. Never wider than the ellipse, and not so narrow that the shoulder end of the armhole is outside it
			float baseUnderarmLat = fit >= 0.0f
				? m.halfDepth
				: m.halfDepth + (-fit) * 0.035f;
			float underarmLateral = clamp(baseUnderarmLat, 0.5f * w.a, w.a);
			float effWaistFrac = fit >= 0.0f
				? style.waistWidthFraction
				: style.waistWidthFraction + (1.0f - style.waistWidthFraction) * (-fit);
			float effHipFrac = fit >= 0.0f
				? style.hemWidthFraction
				: style.hemWidthFraction + (1.0f - style.hemWidthFraction) * (-fit);
			float qUnderarm = min(w.quarter, w.ArcOfLateral(underarmLateral));
			float qWaist = w.ArcOfLateral(clamp(effWaistFrac, 0.5f, 1.0f) * w.a);
			float qHip = w.ArcOfLateral(clamp(effHipFrac, 0.55f, 1.0f) * w.a);
			float waistHeight = m.waistHeight + 0.30f * (m.neckBaseHeight - m.waistHeight);
			float waistY = clamp(waistHeight - w.hemHeight, 0.0f, underarmY);

			// The hem is let out to the hip width only once it reaches the high hip, where the default T-shirt hem ends, 0.04 m below the waist.
			// A hem that ends higher, such as a cropped hem at the narrow waist, is let out only in proportion to how far it has dropped from the shaped waist,
			// so its side corners follow the waist instead of standing off at the width meant for the hips. A hem at or below the high hip keeps the hip width
			float qHem = qHip;
			const float highHipHeight = m.waistHeight - 0.04f;
			if (w.hemHeight > highHipHeight && waistHeight > highHipHeight)
			{
				float drop = clamp((waistHeight - w.hemHeight) / (waistHeight - highHipHeight), 0.0f, 1.0f);
				qHem = qWaist + (qHip - qWaist) * drop;
			}
			qUnderarm = max(qUnderarm, qWaist); // The sides never draw in again above the waist

			Vec2 side[SIDE_POINTS];
			for (int32 i = 0; i < SIDE_POINTS; i++)
			{
				float y = underarmY * i / (float)(SIDE_POINTS - 1);
				float x;
				if (y >= waistY || waistY <= 0)
				{
					float f = underarmY > waistY ? (y - waistY) / (underarmY - waistY) : 1.0f;
					f = clamp(f, 0.0f, 1.0f);
					f = f * f * (3.0f - 2.0f * f);
					x = qWaist + (qUnderarm - qWaist) * f;
				}
				else
				{
					float f = y / waistY;
					f = f * f * (3.0f - 2.0f * f);
					x = qHem + (qWaist - qHem) * f;
				}
				side[i] = Vec2{ x, y };
			}

			// The armscye, from the underarm to the shoulder's outer end, after Winifred Aldrich, Metric Pattern Cutting for Women's Wear (5th ed., close-fitting bodice block p. 16): it leaves
			// the side seam heading into the bodice and curves up to the shoulder point, narrowing from the chest to the shoulder, rather than rising up the side and bowing back out to it.
			// A quarter ellipse does that: horizontal inward tangent at the underarm, vertical tangent at the shoulder. Its shoulder end is the shoulder point, at the top of the shoulders and at the
			// measured lateral position of the arm sockets. The length is left to that shape rather than stretched to half the sleeve's eased girth (armholeTarget), which would widen the sleeve
			// cap and leave slack under the arm: it is only raised toward the top of the pattern, or brought inward, if it is shorter than the narrowest cap the sleeve can have, and lowered if
			// it is longer than armholeTarget
			float shoulderReach = 0.5f * (fabsf(Dot(m.shoulders[0] - m.torsoAxis, m.left)) + fabsf(Dot(m.shoulders[1] - m.torsoAxis, m.left)));
			float qShoulder = clamp(w.ArcOfLateral(shoulderReach), neckHalfWidth + 0.02f, qUnderarm);
			float shoulderTopY = clamp(w.PatternYOfHeight(m.shoulderTopHeight), underarmY + 0.04f, patternHeight - 0.03f);
			float minBicepWidth = 2.0f * PI * (m.armRadius + max(0.0f, style.cuffEase));
			float minArmhole = 0.5f * minBicepWidth / (1.0f + max(0.0f, style.sleeveCapEase)); // The shortest armhole the narrowest sleeve cap can be sewn to without gathering

			Vec2 armholeCurve[ARMHOLE_POINTS];
			auto setArmhole = [&](float qEnd, float yEnd)
			{
				for (int32 i = 0; i < ARMHOLE_POINTS; i++)
				{
					float t = i / (float)(ARMHOLE_POINTS - 1);
					armholeCurve[i] = Vec2{ qUnderarm - (qUnderarm - qEnd) * sinf(0.5f * PI * t), underarmY + (yEnd - underarmY) * (1.0f - cosf(0.5f * PI * t)) };
				}
			};
			shoulderY = shoulderTopY;
			setArmhole(qShoulder, shoulderY);
			if (PolylineLength(armholeCurve, ARMHOLE_POINTS) < minArmhole)
			{
				float yMax = patternHeight - 0.03f;
				setArmhole(qShoulder, yMax);
				if (PolylineLength(armholeCurve, ARMHOLE_POINTS) >= minArmhole)
				{
					float lo = shoulderTopY;
					float hi = yMax;
					for (int32 i = 0; i < 24; i++)
					{
						float mid = 0.5f * (lo + hi);
						setArmhole(qShoulder, mid);
						if (PolylineLength(armholeCurve, ARMHOLE_POINTS) < minArmhole) lo = mid; else hi = mid;
					}
					shoulderY = 0.5f * (lo + hi);
				}
				else
				{
					shoulderY = yMax;
					float lo = neckHalfWidth + 0.02f;
					float hi = qShoulder;
					for (int32 i = 0; i < 24; i++)
					{
						float mid = 0.5f * (lo + hi);
						setArmhole(mid, shoulderY);
						if (PolylineLength(armholeCurve, ARMHOLE_POINTS) > minArmhole) lo = mid; else hi = mid;
					}
					qShoulder = 0.5f * (lo + hi);
				}
			}
			else if (PolylineLength(armholeCurve, ARMHOLE_POINTS) > armholeTarget)
			{
				float lo = underarmY + 0.02f;
				float hi = shoulderTopY;
				for (int32 i = 0; i < 24; i++)
				{
					float mid = 0.5f * (lo + hi);
					setArmhole(qShoulder, mid);
					if (PolylineLength(armholeCurve, ARMHOLE_POINTS) > armholeTarget) hi = mid; else lo = mid;
				}
				shoulderY = 0.5f * (lo + hi);
			}
			setArmhole(qShoulder, shoulderY);
			float armhole = PolylineLength(armholeCurve, ARMHOLE_POINTS);

			// Set-in sleeve cap after Winifred Aldrich, Metric Pattern Cutting for Women's Wear (5th ed., p. 24, "The one-piece sleeve block" and flat/casual sleeve adaptations): crown height is
			// style.sleeveCapCrownFraction of the full armscye for hanging arms (~0.16 for a flat T-shirt sleeve vs 1/3 for a tailored woven sleeve), scaled by sin of the arm's downward angle from
			// horizontal so a T-pose needs no crown. The raised-cosine cap curve is sized along its arc length to match the full armhole plus style.sleeveCapEase (~0.5% for a flat T-shirt insertion).
			// A crown that leaves the cap too short at the bicep girth is raised until the cap is long enough, rather than the sleeve being widened past the bicep: a sleeve wider than the arm
			// drops away from it underneath, flaring the cuff like a bell and folding at the front of the armpit. Only if the crown cannot rise that far (a short sleeve, or a T-pose) is the sleeve widened
			float fullArmhole = 2.0f * armhole;
			float targetHalfCap = armhole * (1.0f + max(0.0f, style.sleeveCapEase));

			float crownFraction = clamp(style.sleeveCapCrownFraction, 0.0f, 0.45f);
			float capHeight = (fullArmhole * crownFraction) * armDownSin;
			float minUnderarmSeam = min(0.03f, 0.35f * w.sleeveLength);
			float maxCapHeight = max(0.0f, 2.0f * (w.sleeveLength - minUnderarmSeam));
			capHeight = min(capHeight, maxCapHeight);

			float capWidth = minBicepWidth;
			if (HalfCapLength(minBicepWidth, capHeight) < targetHalfCap && armDownSin > 0.0f && maxCapHeight > capHeight)
			{
				float lo = capHeight;
				float hi = maxCapHeight;
				for (int32 i = 0; i < 24; i++)
				{
					float mid = 0.5f * (lo + hi);
					if (HalfCapLength(minBicepWidth, mid) < targetHalfCap) lo = mid; else hi = mid;
				}
				capHeight = HalfCapLength(minBicepWidth, maxCapHeight) >= targetHalfCap ? 0.5f * (lo + hi) : maxCapHeight;
			}

			if (HalfCapLength(minBicepWidth, capHeight) < targetHalfCap)
			{
				float lo = minBicepWidth;
				float hi = 2.0f * targetHalfCap;
				for (int32 i = 0; i < 24; i++)
				{
					float mid = 0.5f * (lo + hi);
					if (HalfCapLength(mid, capHeight) < targetHalfCap) lo = mid; else hi = mid;
				}
				capWidth = 0.5f * (lo + hi);
			}
			else if (capHeight > 0.0f)
			{
				float lo = 0.0f;
				float hi = capHeight;
				for (int32 i = 0; i < 24; i++)
				{
					float mid = 0.5f * (lo + hi);
					if (HalfCapLength(minBicepWidth, mid) < targetHalfCap) lo = mid; else hi = mid;
				}
				capHeight = 0.5f * (lo + hi);
			}

			w.capHeight = capHeight;
			w.underarmSleeveY = w.sleeveLength - 0.5f * capHeight;
			w.capWidth = capWidth;

			// Upper-arm and wrist/cuff tapering: at 0/0 with sleeveLength <= 1 this matches the classic min(minBicepWidth, capWidth) taper
			float upperTaper = clamp(style.upperArmTaper, -1.0f, 1.0f);
			float baseUpperR = m.armRadius + max(0.0f, style.cuffEase);
			float tightUpperR = max(0.015f, m.armRadius * 0.90f);
			float upperR = upperTaper >= 0.0f
				? baseUpperR + (tightUpperR - baseUpperR) * upperTaper
				: baseUpperR + (-upperTaper) * 0.045f;
			w.upperArmWidth = 2.0f * PI * upperR;

			float forearmFrac = clamp(clampedSleeveLen - 1.0f, 0.0f, 1.0f);
			float cuffBodyR = m.armRadius + (m.forearmRadius - m.armRadius) * forearmFrac;
			float baseCuffR = cuffBodyR + max(0.0f, style.cuffEase);
			float tightCuffR = max(0.012f, cuffBodyR * 0.78f);
			float wTaper = clamp(style.wristTaper, -1.0f, 1.0f);
			float cuffR = wTaper >= 0.0f
				? baseCuffR + (tightCuffR - baseCuffR) * wTaper
				: baseCuffR + (-wTaper) * 0.055f;
			w.cuffWidth = 2.0f * PI * cuffR;
			if (upperTaper == 0.0f && wTaper == 0.0f && clampedSleeveLen <= 1.0f)
			{
				w.upperArmWidth = min(w.upperArmWidth, w.capWidth);
				w.cuffWidth = min(w.cuffWidth, w.capWidth);
			}

			if (clampedSleeveLen > 1.0f)
			{
				float elbowFromTop = max(0.0f, upperArm - 0.5f * capHeight);
				w.midSleeveY = clamp(w.underarmSleeveY - elbowFromTop, 0.20f * w.underarmSleeveY, 0.80f * w.underarmSleeveY);
			}
			else
			{
				w.midSleeveY = 0.5f * w.underarmSleeveY;
			}

			Vec2 armholeTop = armholeCurve[ARMHOLE_POINTS - 1];
			float shoulderLength = Length(Vec2{ neckHalfWidth, patternHeight } - armholeTop);
			float sideLength = PolylineLength(side, SIDE_POINTS);

			constexpr int32 NECK_POINTS = 16;
			Vec2 neck[NECK_POINTS + 1];
			for (int32 k = 0; k <= NECK_POINTS; k++)
			{
				float u = k / (float)NECK_POINTS;
				neck[k] = Vec2{ neckHalfWidth * cosf(PI * u), patternHeight - style.frontNeckDepth * 0.5f * (1.0f - cosf(2.0f * PI * u)) };
			}

			int32 segments[5];
			segments[0] = SegmentsFor(2.0f * side[0].x, edge, 4);                  // Hem
			segments[1] = SegmentsFor(sideLength, edge, 2);                        // Side
			segments[2] = SegmentsFor(armhole, edge, 3);                           // Armhole
			segments[3] = SegmentsFor(shoulderLength, 0.6f * edge, 4);             // Shoulder, finer, so its chords cut less into the shoulder
			float frontNeckLength = PolylineLength(neck, NECK_POINTS + 1);
			segments[4] = SegmentsFor(frontNeckLength, edge, 4); // Neckline

			Vec2 sleeveSidePts[SLEEVE_SIDE_POINTS];
			for (int32 k = 0; k < SLEEVE_SIDE_POINTS; k++)
			{
				float y = w.underarmSleeveY * k / (float)(SLEEVE_SIDE_POINTS - 1);
				sleeveSidePts[k] = Vec2{ 0.5f * w.SleeveWidthAt(y), y };
			}
			float sleeveSide = PolylineLength(sleeveSidePts, SLEEVE_SIDE_POINTS);
			int32 cuffSegments = SegmentsFor(w.cuffWidth, edge, 4);
			int32 underarmSegments = SegmentsFor(sleeveSide, edge, 2);

			tess.Clear();
			tess.SetInteriorSpacing(edge);
			tess.SetCustomWrap(&wrap);

			// With a shirt collar the front neckline is split at centre-front into two halves; with a lapel the front is cut along the lapel roll lines,
			// each roll edge split as the collar panel's front base edges are
			bool splitFrontNeck = wrap.collarStyle == EShirtCollar::Collar;
			bool isLapelFront = wrap.collarStyle == EShirtCollar::Lapel;
			bool isOpenFront = wrap.isOpenFront;
			bool isPrincess = style.princessSeams;
			int32 halfFrontNeckSegs = max(2, (segments[4] + 1) / 2);
			float lapelFrontRun = max(0.14f, neckHalfWidth + style.frontNeckDepth + 0.08f);
			int32 lapelRollSegments = isLapelFront ? SegmentsFor(lapelFrontRun, 0.7f * edge, 4) : 0;
			int32 neckSplit = splitFrontNeck ? 1 : isLapelFront ? 2 : 0;

			float openTipX = min(0.014f, 0.5f * neckHalfWidth);
			float openX = isOpenFront ? (isLapelFront ? openTipX : min(0.008f, 0.35f * neckHalfWidth)) : 0.0f;
			wrap.openFrontX = openX;

			// Princess-line curve on +x side: from hem over waist and bust/shoulder-blade smoothly into mid-armhole
			constexpr int32 MID_ARM_IDX = ARMHOLE_POINTS / 2;
			Vec2 princess[PRINCESS_POINTS];
			int32 lowerArmSegs = max(2, segments[2] / 2);
			int32 upperArmSegs = max(2, segments[2] - lowerArmSegs);
			int32 princessSegs = 4;
			if (isPrincess)
			{
				Vec2 pArm = armholeCurve[MID_ARM_IDX];
				float yBust = underarmY > waistY ? (waistY + 0.62f * (underarmY - waistY)) : (0.70f * underarmY);
				float minPrincessX = max(openX + 0.022f, max(0.028f, 0.42f * neckHalfWidth));
				float xHemP = clamp(0.46f * qHem, minPrincessX, max(minPrincessX, qHem - 0.022f));
				float xWaistP = clamp(0.42f * qWaist, minPrincessX, max(minPrincessX, qWaist - 0.022f));
				float xBustP = clamp(0.48f * qUnderarm, minPrincessX, max(minPrincessX, qUnderarm - 0.025f));

				auto outerBoundaryX = [&](float y) -> float
				{
					if (y <= underarmY)
					{
						for (int32 s = 0; s < SIDE_POINTS - 1; s++)
						{
							if (y <= side[s + 1].y || s == SIDE_POINTS - 2)
							{
								float dy = max(side[s + 1].y - side[s].y, 1.0e-5f);
								float t = clamp((y - side[s].y) / dy, 0.0f, 1.0f);
								return side[s].x + (side[s + 1].x - side[s].x) * t;
							}
						}
						return side[SIDE_POINTS - 1].x;
					}
					for (int32 a = 0; a < MID_ARM_IDX; a++)
					{
						if (y <= armholeCurve[a + 1].y || a == MID_ARM_IDX - 1)
						{
							float dy = max(armholeCurve[a + 1].y - armholeCurve[a].y, 1.0e-5f);
							float t = clamp((y - armholeCurve[a].y) / dy, 0.0f, 1.0f);
							return armholeCurve[a].x + (armholeCurve[a + 1].x - armholeCurve[a].x) * t;
						}
					}
					return pArm.x;
				};

				for (int32 k = 0; k < PRINCESS_POINTS - 1; k++)
				{
					float y = pArm.y * k / (float)(PRINCESS_POINTS - 1);
					float x = xBustP;
					if (y <= waistY && waistY > 1.0e-4f)
					{
						float f = clamp(y / waistY, 0.0f, 1.0f);
						float sm = f * f * (3.0f - 2.0f * f);
						x = xHemP + (xWaistP - xHemP) * sm;
					}
					else if (y <= yBust && yBust > waistY + 1.0e-4f)
					{
						float f = clamp((y - waistY) / (yBust - waistY), 0.0f, 1.0f);
						float sm = f * f * (3.0f - 2.0f * f);
						x = xWaistP + (xBustP - xWaistP) * sm;
					}
					else
					{
						float f = clamp((y - yBust) / max(pArm.y - yBust, 1.0e-4f), 0.0f, 1.0f);
						x = xBustP + (pArm.x - xBustP) * (1.0f - cosf(0.5f * PI * f));
					}
					float maxX = max(minPrincessX, outerBoundaryX(y) - 0.015f);
					princess[k] = Vec2{ clamp(x, minPrincessX, maxX), y };
				}
				princess[PRINCESS_POINTS - 1] = pArm;
				princessSegs = SegmentsFor(PolylineLength(princess, PRINCESS_POINTS), edge, 4);
			}

			int32 sideHemSegs = isPrincess ? SegmentsFor(max(0.02f, side[0].x - princess[0].x), edge, 2) : 0;
			int32 centreHalfHemSegs = isPrincess ? SegmentsFor(max(0.02f, princess[0].x - openX), edge, 2) : max(2, (segments[0] + 1) / 2);
			int32 centreFullHemSegs = max(2, 2 * centreHalfHemSegs);
			float yRollEnd = max(0.25f * patternHeight, patternHeight - style.frontNeckDepth - 0.13f);
			float openTopY = isLapelFront ? yRollEnd : (patternHeight - style.frontNeckDepth);
			int32 frontOpenSegs = isOpenFront ? SegmentsFor(max(0.05f, openTopY), edge, 4) : 0;

			ID_CLOTH_PANEL frontCentre;
			ID_CLOTH_PANEL frontLeftCentre;
			ID_CLOTH_PANEL frontRightCentre;
			ID_CLOTH_PANEL frontLeftSide;
			ID_CLOTH_PANEL frontRightSide;
			ID_CLOTH_PANEL backCentre;
			ID_CLOTH_PANEL backRightSide;
			ID_CLOTH_PANEL backLeftSide;

			if (!isOpenFront && !isPrincess)
			{
				frontCentre = AddBodice(tess, "Front Bodice", style.frontNeckDepth, neckHalfWidth, side, SIDE_POINTS, armholeCurve, ARMHOLE_POINTS, segments, neckSplit, splitFrontNeck ? halfFrontNeckSegs : lapelRollSegments);
				backCentre = AddBodice(tess, "Back Bodice", style.backNeckDepth, neckHalfWidth, side, SIDE_POINTS, armholeCurve, ARMHOLE_POINTS, segments);
				wrap.frontPanels[wrap.frontPanelCount++] = frontCentre;
				wrap.backPanels[wrap.backPanelCount++] = backCentre;
			}
			else if (!isOpenFront && isPrincess)
			{
				frontCentre = AddPrincessCentreBodice(tess, "Front Centre", style.frontNeckDepth, neckHalfWidth, princess, PRINCESS_POINTS, armholeCurve, ARMHOLE_POINTS, MID_ARM_IDX, centreFullHemSegs, princessSegs, upperArmSegs, segments[3], segments[4], neckSplit, splitFrontNeck ? halfFrontNeckSegs : lapelRollSegments);
				frontLeftSide = AddPrincessSidePanel(tess, "Front Left Side", true, side, SIDE_POINTS, armholeCurve, MID_ARM_IDX, princess, PRINCESS_POINTS, sideHemSegs, segments[1], lowerArmSegs, princessSegs);
				frontRightSide = AddPrincessSidePanel(tess, "Front Right Side", false, side, SIDE_POINTS, armholeCurve, MID_ARM_IDX, princess, PRINCESS_POINTS, sideHemSegs, segments[1], lowerArmSegs, princessSegs);
				wrap.frontPanels[wrap.frontPanelCount++] = frontCentre;
				wrap.frontPanels[wrap.frontPanelCount++] = frontLeftSide;
				wrap.frontPanels[wrap.frontPanelCount++] = frontRightSide;

				backCentre = AddPrincessCentreBodice(tess, "Back Centre", style.backNeckDepth, neckHalfWidth, princess, PRINCESS_POINTS, armholeCurve, ARMHOLE_POINTS, MID_ARM_IDX, centreFullHemSegs, princessSegs, upperArmSegs, segments[3], segments[4]);
				backRightSide = AddPrincessSidePanel(tess, "Back Right Side", true, side, SIDE_POINTS, armholeCurve, MID_ARM_IDX, princess, PRINCESS_POINTS, sideHemSegs, segments[1], lowerArmSegs, princessSegs);
				backLeftSide = AddPrincessSidePanel(tess, "Back Left Side", false, side, SIDE_POINTS, armholeCurve, MID_ARM_IDX, princess, PRINCESS_POINTS, sideHemSegs, segments[1], lowerArmSegs, princessSegs);
				wrap.backPanels[wrap.backPanelCount++] = backCentre;
				wrap.backPanels[wrap.backPanelCount++] = backRightSide;
				wrap.backPanels[wrap.backPanelCount++] = backLeftSide;
			}
			else if (isOpenFront && !isPrincess)
			{
				int32 openNeckSegs = isLapelFront ? lapelRollSegments : halfFrontNeckSegs;
				frontLeftCentre = AddOpenFrontHalfPanel(tess, "Front Left Bodice", true, style.frontNeckDepth, neckHalfWidth, openX, isLapelFront, side, SIDE_POINTS, armholeCurve, ARMHOLE_POINTS, centreHalfHemSegs, segments[1], segments[2], segments[3], openNeckSegs, frontOpenSegs);
				frontRightCentre = AddOpenFrontHalfPanel(tess, "Front Right Bodice", false, style.frontNeckDepth, neckHalfWidth, openX, isLapelFront, side, SIDE_POINTS, armholeCurve, ARMHOLE_POINTS, centreHalfHemSegs, segments[1], segments[2], segments[3], openNeckSegs, frontOpenSegs);
				backCentre = AddBodice(tess, "Back Bodice", style.backNeckDepth, neckHalfWidth, side, SIDE_POINTS, armholeCurve, ARMHOLE_POINTS, segments);
				wrap.frontPanels[wrap.frontPanelCount++] = frontLeftCentre;
				wrap.frontPanels[wrap.frontPanelCount++] = frontRightCentre;
				wrap.backPanels[wrap.backPanelCount++] = backCentre;
			}
			else
			{
				int32 openNeckSegs = isLapelFront ? lapelRollSegments : halfFrontNeckSegs;
				frontLeftCentre = AddOpenFrontHalfPanel(tess, "Front Left Centre", true, style.frontNeckDepth, neckHalfWidth, openX, isLapelFront, princess, PRINCESS_POINTS, armholeCurve + MID_ARM_IDX, ARMHOLE_POINTS - MID_ARM_IDX, centreHalfHemSegs, princessSegs, upperArmSegs, segments[3], openNeckSegs, frontOpenSegs);
				frontRightCentre = AddOpenFrontHalfPanel(tess, "Front Right Centre", false, style.frontNeckDepth, neckHalfWidth, openX, isLapelFront, princess, PRINCESS_POINTS, armholeCurve + MID_ARM_IDX, ARMHOLE_POINTS - MID_ARM_IDX, centreHalfHemSegs, princessSegs, upperArmSegs, segments[3], openNeckSegs, frontOpenSegs);
				frontLeftSide = AddPrincessSidePanel(tess, "Front Left Side", true, side, SIDE_POINTS, armholeCurve, MID_ARM_IDX, princess, PRINCESS_POINTS, sideHemSegs, segments[1], lowerArmSegs, princessSegs);
				frontRightSide = AddPrincessSidePanel(tess, "Front Right Side", false, side, SIDE_POINTS, armholeCurve, MID_ARM_IDX, princess, PRINCESS_POINTS, sideHemSegs, segments[1], lowerArmSegs, princessSegs);
				wrap.frontPanels[wrap.frontPanelCount++] = frontLeftCentre;
				wrap.frontPanels[wrap.frontPanelCount++] = frontRightCentre;
				wrap.frontPanels[wrap.frontPanelCount++] = frontLeftSide;
				wrap.frontPanels[wrap.frontPanelCount++] = frontRightSide;

				backCentre = AddPrincessCentreBodice(tess, "Back Centre", style.backNeckDepth, neckHalfWidth, princess, PRINCESS_POINTS, armholeCurve, ARMHOLE_POINTS, MID_ARM_IDX, centreFullHemSegs, princessSegs, upperArmSegs, segments[3], segments[4]);
				backRightSide = AddPrincessSidePanel(tess, "Back Right Side", true, side, SIDE_POINTS, armholeCurve, MID_ARM_IDX, princess, PRINCESS_POINTS, sideHemSegs, segments[1], lowerArmSegs, princessSegs);
				backLeftSide = AddPrincessSidePanel(tess, "Back Left Side", false, side, SIDE_POINTS, armholeCurve, MID_ARM_IDX, princess, PRINCESS_POINTS, sideHemSegs, segments[1], lowerArmSegs, princessSegs);
				wrap.backPanels[wrap.backPanelCount++] = backCentre;
				wrap.backPanels[wrap.backPanelCount++] = backRightSide;
				wrap.backPanels[wrap.backPanelCount++] = backLeftSide;
			}

			ID_CLOTH_PANEL sleeves[2];
			sleeves[0] = AddSleeve(tess, "Left Sleeve", cuffSegments, underarmSegments, segments[2], isPrincess, lowerArmSegs, upperArmSegs);
			sleeves[1] = AddSleeve(tess, "Right Sleeve", cuffSegments, underarmSegments, segments[2], isPrincess, lowerArmSegs, upperArmSegs);
			wrap.sleevePanels[0] = sleeves[0];
			wrap.sleevePanels[1] = sleeves[1];

			// The turned cuffs: a band sewn to the end of each sleeve, ending in a turned-in lip whose return edge is pinned, a boundary condition like the neckline
			ID_CLOTH_PANEL cuffs[2];
			if (wrap.cuffBand > 0.0f)
			{
				float halfCuff = 0.5f * w.cuffWidth;
				float mouth = -wrap.cuffBand;
				float bottom = -(wrap.cuffBand + wrap.cuffLip);
				int32 bandSideSegments = SegmentsFor(wrap.cuffBand, 0.5f * edge, 1);
				int32 lipSideSegments = SegmentsFor(wrap.cuffLip, 0.5f * edge, 1);
				cstr names[2] = { "Left Cuff", "Right Cuff" };
				cstr lipNames[2] = { "Left Lip Cuff", "Right Lip Cuff" };
				ID_CLOTH_PANEL lips[2];
				for (int32 i = 0; i < 2; i++)
				{
					// The cuff is two panels, the band and its turned-in lip, so that the mouth between them is an edge that can be pinned.
					// With only the return edge pinned, the loose mouth was free to be dragged down the arm at the underarm seam, into a sharp point

					// The band: anticlockwise in the pattern, as the sleeve is: back along the top edge from the right, down the left side, along the mouth and up the right side
					cuffs[i] = tess.BeginPanel(names[i]);
					wrap.cuffPanels[i] = cuffs[i];
					Vec2 topRight{ halfCuff, 0.0f };
					tess.AddEdge(&topRight, 1, cuffSegments);
					Vec2 left[2] = { Vec2{ -halfCuff, 0.0f }, Vec2{ -halfCuff, mouth } };
					tess.AddEdge(left, 2, bandSideSegments);
					Vec2 mouthLeft{ -halfCuff, mouth };
					tess.AddEdge(&mouthLeft, 1, cuffSegments);
					Vec2 right[2] = { Vec2{ halfCuff, mouth }, Vec2{ halfCuff, 0.0f } };
					tess.AddEdge(right, 2, bandSideSegments);
					tess.EndPanel();
					ClothPanelPlacement placement;
					placement.wrap = EClothWrap::Custom;
					tess.SetPlacement(cuffs[i], placement);

					tess.AddSeam(sleeves[i], 0, cuffs[i], 0, true);  // The cuff sewn to the end of the sleeve. The edges run opposite ways, so reversed
					tess.AddSeam(cuffs[i], 1, cuffs[i], 3, true);  // The cuff closed into a tube, as the sleeve's underarm seam
					tess.PinEdge(cuffs[i], 2);                     // The mouth, held as a ring round the arm

					// The turned-in lip, from the mouth down to its return edge, anticlockwise the same way
					lips[i] = tess.BeginPanel(lipNames[i]);
					wrap.lipPanels[i] = lips[i];
					Vec2 lipTopRight{ halfCuff, mouth };
					tess.AddEdge(&lipTopRight, 1, cuffSegments);
					Vec2 lipLeft[2] = { Vec2{ -halfCuff, mouth }, Vec2{ -halfCuff, bottom } };
					tess.AddEdge(lipLeft, 2, lipSideSegments);
					Vec2 bottomLeft{ -halfCuff, bottom };
					tess.AddEdge(&bottomLeft, 1, cuffSegments);
					Vec2 lipRight[2] = { Vec2{ halfCuff, bottom }, Vec2{ halfCuff, mouth } };
					tess.AddEdge(lipRight, 2, lipSideSegments);
					tess.EndPanel();
					tess.SetPlacement(lips[i], placement);

					tess.AddSeam(cuffs[i], 2, lips[i], 0, true);   // The lip sewn to the mouth of the band
					tess.AddSeam(lips[i], 1, lips[i], 3, true);   // The lip closed into a tube
					tess.PinEdge(lips[i], 2);                     // The return edge of the turned-in lip, held against the arm
				}
			}

			// Optional turned-down shirt collar (sewn continuously around back and front neckline) or notched collar-and-lapel (sewn to back neckline, pinned along chest lapel roll line)
			if (wrap.collarStyle != EShirtCollar::None)
			{
				bool isLapel = wrap.collarStyle == EShirtCollar::Lapel;
				float frontRun = isLapel ? lapelFrontRun : max(0.04f, 0.5f * frontNeckLength);
				wrap.collarHalfLen = neckHalfWidth + frontRun;
				float L = wrap.collarHalfLen;
				float backH = isLapel ? 0.060f : 0.068f;
				float tipH = isLapel ? 0.010f : 0.056f;
				int32 frontBaseSegs = isLapel ? SegmentsFor(frontRun, 0.7f * edge, 4) : halfFrontNeckSegs;
				int32 tipSegs = SegmentsFor(tipH, 0.5f * edge, 2);
				int32 outerSegs = SegmentsFor(2.0f * L, 0.75f * edge, 12);

				ID_CLOTH_PANEL collar = tess.BeginPanel("Collar");
				wrap.collarPanel = collar;

				// Anticlockwise outline: bottom base (left-to-right: right front, back neckline, left front), left tip, outer hem (right-to-left), right tip
				Vec2 e0[2] = { Vec2{ -L, 0.0f }, Vec2{ -neckHalfWidth, 0.0f } };
				tess.AddEdge(e0, 2, frontBaseSegs); // Edge 0: front-right base

				Vec2 e1[2] = { Vec2{ -neckHalfWidth, 0.0f }, Vec2{ neckHalfWidth, 0.0f } };
				tess.AddEdge(e1, 2, segments[4]); // Edge 1: back neckline base, matches back edge 4

				Vec2 e2[2] = { Vec2{ neckHalfWidth, 0.0f }, Vec2{ L, 0.0f } };
				tess.AddEdge(e2, 2, frontBaseSegs); // Edge 2: front-left base

				Vec2 e3[2] = { Vec2{ L, 0.0f }, Vec2{ L, tipH } };
				tess.AddEdge(e3, 2, tipSegs); // Edge 3: front-left tip

				if (isLapel)
				{
					// Mirror-symmetric notched lapel outer profile: tapers from sternum tip up to lapel peak, dips at the notch, then runs cleanly around the back collar
					float xNotch = neckHalfWidth + 0.18f * frontRun;
					float xPeak = neckHalfWidth + 0.36f * frontRun;
					Vec2 outer[9] = {
						Vec2{ L, tipH },
						Vec2{ xPeak, 0.072f },
						Vec2{ xNotch, 0.038f },
						Vec2{ neckHalfWidth, backH },
						Vec2{ 0.0f, backH },
						Vec2{ -neckHalfWidth, backH },
						Vec2{ -xNotch, 0.038f },
						Vec2{ -xPeak, 0.072f },
						Vec2{ -L, tipH }
					};
					tess.AddEdge(outer, 9, outerSegs); // Edge 4: outer lapel + collar hem
				}
				else
				{
					Vec2 outer[5] = {
						Vec2{ L, tipH },
						Vec2{ neckHalfWidth, backH },
						Vec2{ 0.0f, backH },
						Vec2{ -neckHalfWidth, backH },
						Vec2{ -L, tipH }
					};
					tess.AddEdge(outer, 5, outerSegs); // Edge 4: outer collar hem
				}

				Vec2 e5[2] = { Vec2{ -L, tipH }, Vec2{ -L, 0.0f } };
				tess.AddEdge(e5, 2, tipSegs); // Edge 5: front-right tip

				tess.EndPanel();
				ClothPanelPlacement placement;
				placement.wrap = EClothWrap::Custom;
				tess.SetPlacement(collar, placement);

				// Edge 1 runs right-shoulder to left-shoulder, the same way as back edge 4
				tess.AddSeam(backCentre, 4, collar, 1, false);
				if (isLapel)
				{
					// Pin the lapel roll-line edges along the chest so the lapels hold cleanly without collapsing
					tess.PinEdge(collar, 0);
					tess.PinEdge(collar, 2);
					if (isOpenFront)
					{
						tess.AddSeam(frontLeftCentre, 4, collar, 2, false);
						tess.AddSeam(frontRightCentre, 2, collar, 0, false);
					}
					else
					{
						tess.AddSeam(frontCentre, 4, collar, 2, false);
						tess.AddSeam(frontCentre, 6, collar, 0, false);
					}
				}
				else
				{
					if (isOpenFront)
					{
						tess.AddSeam(frontLeftCentre, 4, collar, 2, false);
						tess.AddSeam(frontRightCentre, 2, collar, 0, false);
					}
					else
					{
						tess.AddSeam(frontCentre, 4, collar, 2, false);
						tess.AddSeam(frontCentre, 5, collar, 0, false);
					}
				}
			}

			int32 frontNeckExtra = splitFrontNeck ? 1 : isLapelFront ? 2 : 0;
			int32 frontLeftShoulderEdge = 5 + frontNeckExtra;
			int32 frontLeftSideEdge = 7 + frontNeckExtra;

			// Princess seams (joining centre panels to their side panels)
			if (isPrincess)
			{
				if (isOpenFront)
				{
					tess.AddSeam(frontLeftCentre, 1, frontLeftSide, 3, true);
					tess.AddSeam(frontRightCentre, 5, frontRightSide, 1, true);
				}
				else
				{
					tess.AddSeam(frontCentre, 1, frontLeftSide, 3, true);
					tess.AddSeam(frontCentre, frontLeftSideEdge, frontRightSide, 1, true);
				}
				tess.AddSeam(backCentre, 1, backRightSide, 3, true);
				tess.AddSeam(backCentre, 7, backLeftSide, 1, true);
			}

			// Side seams (front to back)
			if (isPrincess)
			{
				tess.AddSeam(frontLeftSide, 1, backLeftSide, 3, true);
				tess.AddSeam(frontRightSide, 3, backRightSide, 1, true);
			}
			else if (isOpenFront)
			{
				tess.AddSeam(frontLeftCentre, 1, backCentre, 7, true);
				tess.AddSeam(frontRightCentre, 5, backCentre, 1, true);
			}
			else
			{
				tess.AddSeam(frontCentre, 1, backCentre, 7, true);
				tess.AddSeam(frontCentre, frontLeftSideEdge, backCentre, 1, true);
			}

			// Shoulder seams (front to back)
			if (isOpenFront)
			{
				tess.AddSeam(frontLeftCentre, 3, backCentre, 5, true);
				tess.AddSeam(frontRightCentre, 3, backCentre, 3, true);
			}
			else
			{
				tess.AddSeam(frontCentre, 3, backCentre, 5, true);
				tess.AddSeam(frontCentre, frontLeftShoulderEdge, backCentre, 3, true);
			}

			// The neckline and the shoulder seams are a boundary condition of the shirt: conformed to the body collider surface,
			// they hug the shoulders and collarbone without puffing into peaks or fluttering.
			// When Open, the front opening edges stay unpinned so the two front panels drape freely.
			if (fit >= 0.0f)
			{
				if (isOpenFront)
				{
					tess.PinEdge(frontLeftCentre, 4);
					tess.PinEdge(frontRightCentre, 2);
					tess.PinEdge(frontLeftCentre, 3);
					tess.PinEdge(frontRightCentre, 3);
				}
				else
				{
					if (isLapelFront)
					{
						tess.PinEdge(frontCentre, 4);
						tess.PinEdge(frontCentre, 5);
						tess.PinEdge(frontCentre, 6);
					}
					else
					{
						tess.PinEdge(frontCentre, 4);
						if (splitFrontNeck) tess.PinEdge(frontCentre, 5);
					}
					tess.PinEdge(frontCentre, 3);
					tess.PinEdge(frontCentre, frontLeftShoulderEdge);
				}
				tess.PinEdge(backCentre, 3);
				tess.PinEdge(backCentre, 5);
			}

			// Armholes to the halves of the sleeve caps
			for (int32 i = 0; i < 2; i++)
			{
				bool isCapAFront = Dot(w.side[i], m.forward) > 0;
				if (isPrincess)
				{
					int32 frontLowerCap = isCapAFront ? 2 : 5;
					int32 frontUpperCap = isCapAFront ? 3 : 4;
					int32 backUpperCap = isCapAFront ? 4 : 3;
					int32 backLowerCap = isCapAFront ? 5 : 2;
					bool isFrontCapUp = isCapAFront;
					bool isBackCapUp = !isCapAFront;

					ID_CLOTH_PANEL fUpperPanel = isOpenFront ? (i == 0 ? frontLeftCentre : frontRightCentre) : frontCentre;
					int32 fUpperEdge = isOpenFront ? (i == 0 ? 2 : 4) : (i == 0 ? 2 : (6 + frontNeckExtra));
					ID_CLOTH_PANEL fLowerPanel = i == 0 ? frontLeftSide : frontRightSide;
					int32 fLowerEdge = 2;
					bool isFrontArmUp = (i == 0);

					ID_CLOTH_PANEL bUpperPanel = backCentre;
					int32 bUpperEdge = i == 0 ? 6 : 2;
					ID_CLOTH_PANEL bLowerPanel = i == 0 ? backLeftSide : backRightSide;
					int32 bLowerEdge = 2;
					bool isBackArmUp = (i == 1);

					tess.AddSeam(fLowerPanel, fLowerEdge, sleeves[i], frontLowerCap, isFrontArmUp != isFrontCapUp);
					tess.AddSeam(fUpperPanel, fUpperEdge, sleeves[i], frontUpperCap, isFrontArmUp != isFrontCapUp);
					tess.AddSeam(bUpperPanel, bUpperEdge, sleeves[i], backUpperCap, isBackArmUp != isBackCapUp);
					tess.AddSeam(bLowerPanel, bLowerEdge, sleeves[i], backLowerCap, isBackArmUp != isBackCapUp);
					tess.AddSeam(sleeves[i], 1, sleeves[i], 6, true);
				}
				else
				{
					ID_CLOTH_PANEL frontPanel = isOpenFront ? (i == 0 ? frontLeftCentre : frontRightCentre) : frontCentre;
					int32 frontArmhole = isOpenFront ? (i == 0 ? 2 : 4) : (i == 0 ? 2 : (6 + frontNeckExtra));
					int32 backArmhole = i == 0 ? 6 : 2;
					bool isFrontArmholeUp = (i == 0);
					bool isBackArmholeUp = (i == 1);
					int32 frontCap = isCapAFront ? 2 : 3;
					int32 backCap = isCapAFront ? 3 : 2;
					bool isFrontCapUp = frontCap == 2;
					bool isBackCapUp = backCap == 2;
					tess.AddSeam(frontPanel, frontArmhole, sleeves[i], frontCap, isFrontArmholeUp != isFrontCapUp);
					tess.AddSeam(backCentre, backArmhole, sleeves[i], backCap, isBackArmholeUp != isBackCapUp);
					tess.AddSeam(sleeves[i], 1, sleeves[i], 4, true); // The underarm seam closes the tube
				}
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

		int32 GetGarmentColliders(const ITailoringBody& body, const TailorMeasurements& m, ParticleCapsule* colliders, int32 capacity) const override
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

namespace
{
	struct BoneWeightEntry
	{
		int32 bone = 0;
		float weight = 0;
	};

	void AddWeightedInfluences(BoneWeightEntry* entries, int32& entryCount, int32 capacity, const GarmentSkinWeights& src, float scale)
	{
		if (scale <= 0.0f) return;
		for (int32 k = 0; k < 4; k++)
		{
			float w = src.weight[k] * scale;
			if (w <= 0.0f) continue;
			int32 bone = src.bone[k];
			bool merged = false;
			for (int32 j = 0; j < entryCount; j++)
			{
				if (entries[j].bone == bone)
				{
					entries[j].weight += w;
					merged = true;
					break;
				}
			}
			if (!merged && entryCount < capacity)
			{
				entries[entryCount++] = BoneWeightEntry{ bone, w };
			}
		}
	}

	GarmentSkinWeights FinalizeTop4Weights(BoneWeightEntry* entries, int32 entryCount)
	{
		// Insertion sort, heaviest first; ties broken by lower bone index
		for (int32 i = 1; i < entryCount; i++)
		{
			BoneWeightEntry e = entries[i];
			int32 j = i - 1;
			while (j >= 0 && (entries[j].weight < e.weight || (entries[j].weight == e.weight && entries[j].bone > e.bone)))
			{
				entries[j + 1] = entries[j];
				j--;
			}
			entries[j + 1] = e;
		}

		GarmentSkinWeights result;
		if (entryCount <= 0 || entries[0].weight <= 0.0f)
		{
			return result;
		}

		int32 kept = min(entryCount, 4);
		float total = 0.0f;
		for (int32 i = 0; i < kept; i++) total += entries[i].weight;
		if (total <= 0.0f) return result;

		float invTotal = 1.0f / total;
		for (int32 i = 0; i < kept; i++)
		{
			result.bone[i] = entries[i].bone;
			result.weight[i] = entries[i].weight * invTotal;
		}
		for (int32 i = kept; i < 4; i++)
		{
			result.bone[i] = result.bone[0];
			result.weight[i] = 0.0f;
		}
		return result;
	}

	void AddUniqueNeighbour(std::vector<std::vector<int32>>& adjacency, int32 u, int32 v)
	{
		if (u == v || u < 0 || v < 0) return;
		auto& list = adjacency[(size_t)u];
		for (int32 n : list)
		{
			if (n == v) return;
		}
		list.push_back(v);
	}
}

namespace Rococo::Tailor
{
	ROCOCO_TAILOR_API ITailorSupervisor* CreateTailor()
	{
		return new TailorImpl();
	}

	ROCOCO_TAILOR_API void TransferSkinWeights(
		const Vec3* clothVertices,
		int32 clothVertexCount,
		const Maths::Physics::ParticleTriangle* clothTriangles,
		int32 clothTriangleCount,
		const Vec3* bodyVertices,
		const GarmentSkinWeights* bodyWeights,
		int32 bodyVertexCount,
		const Maths::Triangulation::IndexTriangle* bodyTriangles,
		int32 bodyTriangleCount,
		const SkinWeightTransferParams& settings,
		OUT GarmentSkinWeights* outClothWeights,
		const uint32* clothVertexRegions,
		const uint32* bodyTriangleRegions,
		OUT SkinTransferDebugLink* outDebugLinks)
	{
		if (outDebugLinks != nullptr && clothVertexCount > 0)
		{
			for (int32 i = 0; i < clothVertexCount; i++) outDebugLinks[i] = SkinTransferDebugLink();
		}

		if (!outClothWeights || clothVertexCount <= 0) return;

		for (int32 i = 0; i < clothVertexCount; i++)
		{
			outClothWeights[i] = GarmentSkinWeights();
		}

		if (!clothVertices || !bodyVertices || !bodyWeights || !bodyTriangles || bodyVertexCount <= 0 || bodyTriangleCount <= 0)
		{
			return;
		}

		// Compute body mesh bounds for a uniform 3D spatial grid
		Vec3 bMin{ FLT_MAX, FLT_MAX, FLT_MAX };
		Vec3 bMax{ -FLT_MAX, -FLT_MAX, -FLT_MAX };
		for (int32 i = 0; i < bodyVertexCount; i++)
		{
			Vec3 p = bodyVertices[i];
			bMin.x = min(bMin.x, p.x); bMin.y = min(bMin.y, p.y); bMin.z = min(bMin.z, p.z);
			bMax.x = max(bMax.x, p.x); bMax.y = max(bMax.y, p.y); bMax.z = max(bMax.z, p.z);
		}

		Vec3 extent = bMax - bMin;
		float maxExtent = max(extent.x, max(extent.y, extent.z));
		float cellSize = max(0.02f, maxExtent / 32.0f);
		float invCell = 1.0f / cellSize;

		int32 nx = clamp((int32)ceilf(extent.x * invCell) + 1, 1, 64);
		int32 ny = clamp((int32)ceilf(extent.y * invCell) + 1, 1, 64);
		int32 nz = clamp((int32)ceilf(extent.z * invCell) + 1, 1, 64);
		int32 totalCells = nx * ny * nz;

		auto cellIndex = [nx, ny](int32 x, int32 y, int32 z) -> int32
		{
			return (z * ny + y) * nx + x;
		};

		// Two-pass CSR grid of triangle indices per cell
		std::vector<int32> cellCounts((size_t)totalCells, 0);
		for (int32 t = 0; t < bodyTriangleCount; t++)
		{
			auto tri = bodyTriangles[t];
			if (tri.a < 0 || tri.a >= bodyVertexCount || tri.b < 0 || tri.b >= bodyVertexCount || tri.c < 0 || tri.c >= bodyVertexCount) continue;
			Vec3 va = bodyVertices[tri.a];
			Vec3 vb = bodyVertices[tri.b];
			Vec3 vc = bodyVertices[tri.c];
			int32 x0 = clamp((int32)floorf((min(va.x, min(vb.x, vc.x)) - bMin.x) * invCell), 0, nx - 1);
			int32 y0 = clamp((int32)floorf((min(va.y, min(vb.y, vc.y)) - bMin.y) * invCell), 0, ny - 1);
			int32 z0 = clamp((int32)floorf((min(va.z, min(vb.z, vc.z)) - bMin.z) * invCell), 0, nz - 1);
			int32 x1 = clamp((int32)floorf((max(va.x, max(vb.x, vc.x)) - bMin.x) * invCell), 0, nx - 1);
			int32 y1 = clamp((int32)floorf((max(va.y, max(vb.y, vc.y)) - bMin.y) * invCell), 0, ny - 1);
			int32 z1 = clamp((int32)floorf((max(va.z, max(vb.z, vc.z)) - bMin.z) * invCell), 0, nz - 1);
			for (int32 z = z0; z <= z1; z++)
			{
				for (int32 y = y0; y <= y1; y++)
				{
					for (int32 x = x0; x <= x1; x++)
					{
						cellCounts[(size_t)cellIndex(x, y, z)]++;
					}
				}
			}
		}

		std::vector<int32> cellOffsets((size_t)totalCells + 1, 0);
		for (int32 c = 0; c < totalCells; c++)
		{
			cellOffsets[(size_t)c + 1] = cellOffsets[(size_t)c] + cellCounts[(size_t)c];
		}

		std::vector<int32> cellTris((size_t)cellOffsets[(size_t)totalCells], 0);
		std::vector<int32> cellCursor = cellOffsets;
		for (int32 t = 0; t < bodyTriangleCount; t++)
		{
			auto tri = bodyTriangles[t];
			if (tri.a < 0 || tri.a >= bodyVertexCount || tri.b < 0 || tri.b >= bodyVertexCount || tri.c < 0 || tri.c >= bodyVertexCount) continue;
			Vec3 va = bodyVertices[tri.a];
			Vec3 vb = bodyVertices[tri.b];
			Vec3 vc = bodyVertices[tri.c];
			int32 x0 = clamp((int32)floorf((min(va.x, min(vb.x, vc.x)) - bMin.x) * invCell), 0, nx - 1);
			int32 y0 = clamp((int32)floorf((min(va.y, min(vb.y, vc.y)) - bMin.y) * invCell), 0, ny - 1);
			int32 z0 = clamp((int32)floorf((min(va.z, min(vb.z, vc.z)) - bMin.z) * invCell), 0, nz - 1);
			int32 x1 = clamp((int32)floorf((max(va.x, max(vb.x, vc.x)) - bMin.x) * invCell), 0, nx - 1);
			int32 y1 = clamp((int32)floorf((max(va.y, max(vb.y, vc.y)) - bMin.y) * invCell), 0, ny - 1);
			int32 z1 = clamp((int32)floorf((max(va.z, max(vb.z, vc.z)) - bMin.z) * invCell), 0, nz - 1);
			for (int32 z = z0; z <= z1; z++)
			{
				for (int32 y = y0; y <= y1; y++)
				{
					for (int32 x = x0; x <= x1; x++)
					{
						int32 ci = cellIndex(x, y, z);
						cellTris[(size_t)cellCursor[(size_t)ci]++] = t;
					}
				}
			}
		}

		std::vector<int32> seenStamp((size_t)bodyTriangleCount, 0);
		int32 maxGridRadius = max(nx, max(ny, nz));
		const int32* cellOffsetPtr = cellOffsets.data();
		const int32* cellTriPtr = cellTris.data();
		int32* seenPtr = seenStamp.data();
		const Vec3* bodyVertPtr = bodyVertices;
		const Maths::Triangulation::IndexTriangle* bodyTriPtr = bodyTriangles;
		const uint32* bodyRegionPtr = bodyTriangleRegions;

		// Outward unit normals, so a cloth vertex can prefer the body surface that faces the same way as the cloth there. Without cloth triangles, or with the weight 0, the choice is by proximity alone
		float normalWeight = max(0.0f, settings.normalAlignmentWeight);
		bool useNormals = normalWeight > 0.0f && clothTriangles != nullptr && clothTriangleCount > 0;
		std::vector<Vec3> clothNormals;
		std::vector<Vec3> bodyOutwardNormals;
		if (useNormals)
		{
			// Cloth particle triangles (from IClothTesselator) wind so Cross(b - a, c - a) points out of the garment: the panels are anticlockwise seen from outside and placed without mirroring
			clothNormals.assign((size_t)clothVertexCount, Vec3{ 0, 0, 0 });
			for (int32 t = 0; t < clothTriangleCount; t++)
			{
				auto tri = clothTriangles[t];
				if (tri.a < 0 || tri.a >= clothVertexCount || tri.b < 0 || tri.b >= clothVertexCount || tri.c < 0 || tri.c >= clothVertexCount) continue;
				Vec3 pa = clothVertices[tri.a];
				Vec3 n = Cross(clothVertices[tri.b] - pa, clothVertices[tri.c] - pa); // Twice the area, so the sum is area weighted
				clothNormals[(size_t)tri.a] = clothNormals[(size_t)tri.a] + n;
				clothNormals[(size_t)tri.b] = clothNormals[(size_t)tri.b] + n;
				clothNormals[(size_t)tri.c] = clothNormals[(size_t)tri.c] + n;
			}
			for (int32 i = 0; i < clothVertexCount; i++)
			{
				float length = Length(clothNormals[(size_t)i]);
				clothNormals[(size_t)i] = (length > 1.0e-12f && isfinite(length)) ? clothNormals[(size_t)i] * (1.0f / length) : Vec3{ 0, 0, 0 };
			}

			// Body triangles are Rococo mesh triangles, wound so Cross(b - a, c - a) points against the vertex normals, into the body, so the outward normal is the negated cross
			bodyOutwardNormals.assign((size_t)bodyTriangleCount, Vec3{ 0, 0, 0 });
			for (int32 t = 0; t < bodyTriangleCount; t++)
			{
				auto tri = bodyTriangles[t];
				if (tri.a < 0 || tri.a >= bodyVertexCount || tri.b < 0 || tri.b >= bodyVertexCount || tri.c < 0 || tri.c >= bodyVertexCount) continue;
				Vec3 va = bodyVertices[tri.a];
				Vec3 n = Cross(bodyVertices[tri.b] - va, bodyVertices[tri.c] - va);
				float length = Length(n);
				if (length > 1.0e-12f && isfinite(length)) bodyOutwardNormals[(size_t)t] = n * (-1.0f / length);
			}
		}

		for (int32 vi = 0; vi < clothVertexCount; vi++)
		{
			Vec3 p = clothVertices[vi];
			int32 stamp = vi + 1;

			int32 cx = clamp((int32)floorf((p.x - bMin.x) * invCell), 0, nx - 1);
			int32 cy = clamp((int32)floorf((p.y - bMin.y) * invCell), 0, ny - 1);
			int32 cz = clamp((int32)floorf((p.z - bMin.z) * invCell), 0, nz - 1);

			// A cloth vertex whose normal could not be formed (isolated or degenerate) is matched by proximity alone
			Vec3 clothNormal = useNormals ? clothNormals[(size_t)vi] : Vec3{ 0, 0, 0 };
			bool hasClothNormal = Dot(clothNormal, clothNormal) > 0.5f;

			float bestScore = FLT_MAX;
			int32 bestTri = -1;
			Vec3 bestBary{ 1.0f, 0.0f, 0.0f };

			// The regions this vertex may take weights from: its mask, if the regions are given and the mask is not None
			uint32 regionMask = BodyRegionMask::Any;
			if (clothVertexRegions != nullptr && bodyTriangleRegions != nullptr && clothVertexRegions[vi] != BodyRegionMask::None)
			{
				regionMask = clothVertexRegions[vi];
			}
			bool isFallback = false;

			// The nearest triangle of the vertex's regions by distance alone, kept beside the best scoring one
			int32 nearestTri = -1;
			float nearestDistance = FLT_MAX;
			Vec3 nearestBary{ 1.0f, 0.0f, 0.0f };

			// score = distance + normalAlignmentWeight * (1 - cos), where cos is the agreement of the cloth's outward normal with the body triangle's outward normal.
			// The penalty is never negative, so score >= distance. Across the armpit the underside of the sleeve faces the ribcage, whose outward normal points back at it,
			// so a ribcage triangle costs at least normalAlignmentWeight more (twice that when fully opposed) and loses to the arm even when it is a little nearer
			auto testTri = [&](int32 t)
			{
				if (seenPtr[t] == stamp) return;
				seenPtr[t] = stamp;
				if ((bodyRegionPtr != nullptr) && ((bodyRegionPtr[t] & regionMask) == 0)) return;
				auto tri = bodyTriPtr[t];
				Vec3 bary{ 0, 0, 0 };
				Vec3 closest = Maths::Physics::GetClosestPointOnTriangle(p, bodyVertPtr[tri.a], bodyVertPtr[tri.b], bodyVertPtr[tri.c], bary);
				Vec3 d = p - closest;
				float score = sqrtf(Dot(d, d));
				if (score < nearestDistance)
				{
					nearestDistance = score;
					nearestTri = t;
					nearestBary = bary;
				}
				if (hasClothNormal)
				{
					float cosAngle = clamp(Dot(clothNormal, bodyOutwardNormals[(size_t)t]), -1.0f, 1.0f);
					score += normalWeight * (1.0f - cosAngle);
				}
				if (score < bestScore)
				{
					bestScore = score;
					bestTri = t;
					bestBary = bary;
				}
			};

			// Expand grid rings until the next ring cannot beat bestScore. Every triangle in ring r or beyond is at least (r - 1) cell sizes away, and its score is at least its distance
			for (int32 r = 0; r <= maxGridRadius; r++)
			{
				if (bestTri >= 0 && r > 1)
				{
					float minRingDist = (float)(r - 1) * cellSize;
					if (minRingDist > bestScore) break;
				}

				int32 x0 = max(0, cx - r);
				int32 x1 = min(nx - 1, cx + r);
				int32 y0 = max(0, cy - r);
				int32 y1 = min(ny - 1, cy + r);
				int32 z0 = max(0, cz - r);
				int32 z1 = min(nz - 1, cz + r);

				for (int32 z = z0; z <= z1; z++)
				{
					for (int32 y = y0; y <= y1; y++)
					{
						for (int32 x = x0; x <= x1; x++)
						{
							if (r > 0 && x > x0 && x < x1 && y > y0 && y < y1 && z > z0 && z < z1) continue;
							int32 ci = cellIndex(x, y, z);
							int32 begin = cellOffsetPtr[ci];
							int32 end = cellOffsetPtr[ci + 1];
							for (int32 k = begin; k < end; k++)
							{
								testTri(cellTriPtr[k]);
							}
						}
					}
				}
			}

			if (bestTri < 0 && regionMask != BodyRegionMask::Any)
			{
				// No triangle of the vertex's regions: fall back to every triangle
				regionMask = BodyRegionMask::Any;
				isFallback = true;
				nearestTri = -1;
				nearestDistance = FLT_MAX;
				stamp = vi + 1 + clothVertexCount;
				for (int32 r = 0; r <= maxGridRadius; r++)
				{
					if (bestTri >= 0 && r > 1)
					{
						float minRingDist = (float)(r - 1) * cellSize;
						if (minRingDist > bestScore) break;
					}

					int32 x0 = max(0, cx - r);
					int32 x1 = min(nx - 1, cx + r);
					int32 y0 = max(0, cy - r);
					int32 y1 = min(ny - 1, cy + r);
					int32 z0 = max(0, cz - r);
					int32 z1 = min(nz - 1, cz + r);

					for (int32 z = z0; z <= z1; z++)
					{
						for (int32 y = y0; y <= y1; y++)
						{
							for (int32 x = x0; x <= x1; x++)
							{
								if (r > 0 && x > x0 && x < x1 && y > y0 && y < y1 && z > z0 && z < z1) continue;
								int32 ci = cellIndex(x, y, z);
								int32 begin = cellOffsetPtr[ci];
								int32 end = cellOffsetPtr[ci + 1];
								for (int32 k = begin; k < end; k++)
								{
									testTri(cellTriPtr[k]);
								}
							}
						}
					}
				}
			}

			// A cloth vertex in a fold, such as a particle of an armhole seam where the sleeve folds back against the bodice, can have an averaged normal
			// that points into the body. The normal penalty then rejects the body triangle right beside it, whose outward normal faces against that normal,
			// and the vertex takes its weights from a triangle facing its normal some way off, across the armpit, so it follows the wrong surface when the
			// arm moves. Where the nearest triangle of its regions faces against the cloth normal, the normal says nothing reliable, so the nearest is taken
			if (hasClothNormal && bestTri >= 0 && nearestTri >= 0 && nearestTri != bestTri)
			{
				float nearestCos = clamp(Dot(clothNormal, bodyOutwardNormals[(size_t)nearestTri]), -1.0f, 1.0f);
				if (nearestCos < 0.0f)
				{
					bestTri = nearestTri;
					bestBary = nearestBary;
				}
			}

			if (bestTri >= 0)
			{
				auto tri = bodyTriangles[bestTri];
				BoneWeightEntry entries[12];
				int32 entryCount = 0;
				AddWeightedInfluences(entries, entryCount, 12, bodyWeights[tri.a], bestBary.x);
				AddWeightedInfluences(entries, entryCount, 12, bodyWeights[tri.b], bestBary.y);
				AddWeightedInfluences(entries, entryCount, 12, bodyWeights[tri.c], bestBary.z);
				outClothWeights[vi] = FinalizeTop4Weights(entries, entryCount);

				if (outDebugLinks != nullptr)
				{
					SkinTransferDebugLink& link = outDebugLinks[vi];
					link.bodyTriangleIndex = (uint32)bestTri;
					link.bodyBarycentric = bestBary;
					Vec3 matched = bodyVertices[tri.a] * bestBary.x + bodyVertices[tri.b] * bestBary.y + bodyVertices[tri.c] * bestBary.z;
					link.linkDistance = Length(p - matched);
				}
			}

			if (outDebugLinks != nullptr)
			{
				SkinTransferDebugLink& link = outDebugLinks[vi];
				bool haveRegions = clothVertexRegions != nullptr && bodyTriangleRegions != nullptr;
				link.clothRegion = haveRegions ? clothVertexRegions[vi] : BodyRegionMask::Any;
				link.bodyRegion = (haveRegions && bestTri >= 0) ? bodyTriangleRegions[bestTri] : BodyRegionMask::Any;
				link.isFallback = isFallback;
				// A seam joins panels of different parts: the bodice's own mask is Torso | Pelvis, so count parts (arms and legs each one), not bits
				const uint32 parts[5] = { BodyRegionMask::Torso | BodyRegionMask::Pelvis | BodyRegionMask::Head, BodyRegionMask::LeftArm, BodyRegionMask::RightArm, BodyRegionMask::LeftLeg, BodyRegionMask::RightLeg };
				int32 partCount = 0;
				for (uint32 part : parts)
				{
					if ((link.clothRegion & part) != 0) partCount++;
				}
				link.isSeam = link.clothRegion != BodyRegionMask::Any && partCount > 1;
			}
		}

		// Laplacian smoothing along cloth edges to prevent harsh weight jumps across armpits and creases
		int32 passes = clamp(settings.smoothingPasses, 0, 16);
		float alpha = clamp(settings.smoothingFactor, 0.0f, 1.0f);
		if (passes > 0 && alpha > 0.0f && clothTriangles != nullptr && clothTriangleCount > 0)
		{
			std::vector<std::vector<int32>> adjacency((size_t)clothVertexCount);
			for (int32 t = 0; t < clothTriangleCount; t++)
			{
				auto tri = clothTriangles[t];
				if (tri.a < 0 || tri.a >= clothVertexCount || tri.b < 0 || tri.b >= clothVertexCount || tri.c < 0 || tri.c >= clothVertexCount) continue;
				AddUniqueNeighbour(adjacency, tri.a, tri.b);
				AddUniqueNeighbour(adjacency, tri.b, tri.a);
				AddUniqueNeighbour(adjacency, tri.b, tri.c);
				AddUniqueNeighbour(adjacency, tri.c, tri.b);
				AddUniqueNeighbour(adjacency, tri.c, tri.a);
				AddUniqueNeighbour(adjacency, tri.a, tri.c);
			}

			std::vector<GarmentSkinWeights> scratch((size_t)clothVertexCount);
			for (int32 pass = 0; pass < passes; pass++)
			{
				for (int32 vi = 0; vi < clothVertexCount; vi++)
				{
					const auto& neighbours = adjacency[(size_t)vi];
					if (neighbours.empty())
					{
						scratch[(size_t)vi] = outClothWeights[vi];
						continue;
					}

					constexpr int32 MAX_SMOOTH_ENTRIES = 64;
					BoneWeightEntry entries[MAX_SMOOTH_ENTRIES];
					int32 entryCount = 0;
					AddWeightedInfluences(entries, entryCount, MAX_SMOOTH_ENTRIES, outClothWeights[vi], 1.0f - alpha);
					// Only neighbours whose regions lie within this vertex's own regions lend their weights: a bodice vertex takes none from the armhole seam or a sleeve,
					// so arm bones do not bleed into the bodice under the arm, while a seam vertex, whose regions span both, still blends with the bodice and the sleeve
					int32 used = 0;
					for (int32 n : neighbours)
					{
						if (clothVertexRegions != nullptr && (clothVertexRegions[n] & ~clothVertexRegions[vi]) != 0) continue;
						used++;
					}
					if (used > 0)
					{
						float neighbourScale = alpha / (float)used;
						for (int32 n : neighbours)
						{
							if (clothVertexRegions != nullptr && (clothVertexRegions[n] & ~clothVertexRegions[vi]) != 0) continue;
							AddWeightedInfluences(entries, entryCount, MAX_SMOOTH_ENTRIES, outClothWeights[n], neighbourScale);
						}
					}
					else
					{
						AddWeightedInfluences(entries, entryCount, MAX_SMOOTH_ENTRIES, outClothWeights[vi], alpha); // No compatible neighbour: unchanged
					}
					scratch[(size_t)vi] = FinalizeTop4Weights(entries, entryCount);
				}

				for (int32 vi = 0; vi < clothVertexCount; vi++)
				{
					outClothWeights[vi] = scratch[(size_t)vi];
				}
			}
		}

		if (outDebugLinks != nullptr)
		{
			// The dominant bone, after the smoothing passes
			for (int32 vi = 0; vi < clothVertexCount; vi++)
			{
				const GarmentSkinWeights& w = outClothWeights[vi];
				int32 best = 0;
				for (int32 k = 1; k < 4; k++)
				{
					if (w.weight[k] > w.weight[best]) best = k;
				}
				outDebugLinks[vi].dominantBoneIndex = w.bone[best];
				outDebugLinks[vi].dominantBoneWeight = w.weight[best];
			}
		}
	}

	ROCOCO_TAILOR_API void ClassifyBodyTrianglesByRegion(
		const ITailoringBody& body,
		const TailorMeasurements& measurements,
		const Vec3* bodyVertices,
		int32 bodyVertexCount,
		const Maths::Triangulation::IndexTriangle* bodyTriangles,
		int32 bodyTriangleCount,
		OUT uint32* outTriangleRegions)
	{
		if (outTriangleRegions == nullptr || bodyTriangleCount <= 0) return;
		for (int32 t = 0; t < bodyTriangleCount; t++) outTriangleRegions[t] = BodyRegionMask::Any;
		if (bodyVertices == nullptr || bodyTriangles == nullptr || bodyVertexCount <= 0) return;

		int32 capsuleCount = body.BodyCapsuleCount();
		if (capsuleCount <= 0) return;

		std::vector<TailorCapsule> capsules((size_t)capsuleCount);
		for (int32 i = 0; i < capsuleCount; i++) capsules[(size_t)i] = body.GetBodyCapsule(i);

		for (int32 t = 0; t < bodyTriangleCount; t++)
		{
			auto tri = bodyTriangles[t];
			if (tri.a < 0 || tri.a >= bodyVertexCount || tri.b < 0 || tri.b >= bodyVertexCount || tri.c < 0 || tri.c >= bodyVertexCount) continue;
			Vec3 centroid = (bodyVertices[tri.a] + bodyVertices[tri.b] + bodyVertices[tri.c]) * (1.0f / 3.0f);

			int32 nearest = -1;
			float nearestDistance = FLT_MAX;
			for (int32 i = 0; i < capsuleCount; i++)
			{
				const TailorCapsule& c = capsules[(size_t)i];
				float d = Maths::Kinematics::GetDistanceFromPointToSegment(centroid, c.a, c.b) - c.radius;
				if (d < nearestDistance)
				{
					nearestDistance = d;
					nearest = i;
				}
			}
			if (nearest < 0) continue;

			const TailorCapsule& c = capsules[(size_t)nearest];
			Vec3 middle = (c.a + c.b) * 0.5f;
			float side = Dot(middle - measurements.torsoAxis, measurements.left);
			if (fabsf(side) < 1.0e-4f) side = Dot(centroid - measurements.torsoAxis, measurements.left);
			bool isLeft = side >= 0.0f;

			switch (c.part)
			{
			case ETailorBodyPart::Torso: outTriangleRegions[t] = BodyRegionMask::Torso; break;
			case ETailorBodyPart::Pelvis: outTriangleRegions[t] = BodyRegionMask::Pelvis; break;
			case ETailorBodyPart::Head: outTriangleRegions[t] = BodyRegionMask::Head; break;
			case ETailorBodyPart::UpperArm:
			case ETailorBodyPart::Forearm: outTriangleRegions[t] = isLeft ? BodyRegionMask::LeftArm : BodyRegionMask::RightArm; break;
			case ETailorBodyPart::Thigh:
			case ETailorBodyPart::Shin: outTriangleRegions[t] = isLeft ? BodyRegionMask::LeftLeg : BodyRegionMask::RightLeg; break;
			default: outTriangleRegions[t] = BodyRegionMask::Any; break;
			}
		}
	}

	ROCOCO_TAILOR_API void ClassifyClothParticlesByPanelRegions(
		const Graphics::IClothTesselator& tesselator,
		const uint32* panelRegions,
		int32 panelRegionCount,
		OUT uint32* outParticleRegions)
	{
		int32 particleCount = tesselator.ParticleCount();
		if (outParticleRegions == nullptr || particleCount <= 0) return;
		for (int32 i = 0; i < particleCount; i++) outParticleRegions[i] = BodyRegionMask::None;

		const ClothVertex* vertices = tesselator.Vertices();
		int32 vertexCount = tesselator.VertexCount();
		if (vertices != nullptr)
		{
			for (int32 v = 0; v < vertexCount; v++)
			{
				int32 particle = vertices[v].particle;
				if (particle < 0 || particle >= particleCount) continue;
				int32 panel = vertices[v].panel.value;
				uint32 mask = (panelRegions != nullptr && panel >= 0 && panel < panelRegionCount) ? panelRegions[panel] : BodyRegionMask::Any;
				outParticleRegions[particle] |= mask;
			}
		}

		for (int32 i = 0; i < particleCount; i++)
		{
			if (outParticleRegions[i] == BodyRegionMask::None) outParticleRegions[i] = BodyRegionMask::Any;
		}
	}
}

namespace Rococo::Tailor
{
namespace
{
	bool ValidTriangle(const Maths::Triangulation::IndexTriangle& t, int32 vertexCount)
	{
		return t.a >= 0 && t.b >= 0 && t.c >= 0 && t.a < vertexCount && t.b < vertexCount && t.c < vertexCount;
	}
}

ROCOCO_TAILOR_API int32 RemoveAppendageTrianglesInsideBody(
	const Vec3* vertices,
	int32 vertexCount,
	Maths::Triangulation::IndexTriangle* triangles,
	int32 triangleCount,
	int32 firstAppendageTriangle)
{
	constexpr float INSIDE_TOLERANCE = 0.0015f; // Metres under the body's surface a appendage triangle's centroid must be to count as inside it

	if (vertices == nullptr || triangles == nullptr || vertexCount <= 0 || firstAppendageTriangle <= 0 || triangleCount <= firstAppendageTriangle)
	{
		return triangleCount;
	}

	// The body's outward side: the volume its triangles enclose, about their centre, is positive if they run anticlockwise seen from outside
	Vec3 centre{ 0, 0, 0 };
	int32 bodyCount = 0;
	Vec3 bMin{ FLT_MAX, FLT_MAX, FLT_MAX };
	Vec3 bMax{ -FLT_MAX, -FLT_MAX, -FLT_MAX };
	for (int32 t = 0; t < firstAppendageTriangle; t++)
	{
		const auto& tri = triangles[t];
		if (!ValidTriangle(tri, vertexCount)) continue;
		centre = centre + (vertices[tri.a] + vertices[tri.b] + vertices[tri.c]) * (1.0f / 3.0f);
		bodyCount++;
		for (int32 k : { tri.a, tri.b, tri.c })
		{
			const Vec3& v = vertices[k];
			bMin = Vec3{ min(bMin.x, v.x), min(bMin.y, v.y), min(bMin.z, v.z) };
			bMax = Vec3{ max(bMax.x, v.x), max(bMax.y, v.y), max(bMax.z, v.z) };
		}
	}
	if (bodyCount == 0) return triangleCount;
	centre = centre * (1.0f / (float)bodyCount);

	double volume = 0;
	for (int32 t = 0; t < firstAppendageTriangle; t++)
	{
		const auto& tri = triangles[t];
		if (!ValidTriangle(tri, vertexCount)) continue;
		Vec3 a = vertices[tri.a] - centre;
		volume += (double)Dot(a, Cross(vertices[tri.b] - vertices[tri.a], vertices[tri.c] - vertices[tri.a]));
	}
	float outwardSign = volume < 0 ? -1.0f : 1.0f;

	// A uniform grid of the body triangles, by their bounding boxes
	Vec3 extent = bMax - bMin;
	float cellSize = max(0.02f, max(extent.x, max(extent.y, extent.z)) / 32.0f);
	float invCell = 1.0f / cellSize;
	int32 nx = clamp((int32)ceilf(extent.x * invCell) + 1, 1, 64);
	int32 ny = clamp((int32)ceilf(extent.y * invCell) + 1, 1, 64);
	int32 nz = clamp((int32)ceilf(extent.z * invCell) + 1, 1, 64);
	auto cellOf = [&](float v, float lo, int32 n) { return clamp((int32)floorf((v - lo) * invCell), 0, n - 1); };
	auto cellIndex = [nx, ny](int32 x, int32 y, int32 z) { return (z * ny + y) * nx + x; };

	std::vector<int32> cellStart((size_t)(nx * ny * nz) + 1, 0);
	auto forEachCell = [&](int32 t, auto&& fn)
	{
		const auto& tri = triangles[t];
		Vec3 a = vertices[tri.a];
		Vec3 b = vertices[tri.b];
		Vec3 c = vertices[tri.c];
		int32 x0 = cellOf(min(a.x, min(b.x, c.x)), bMin.x, nx);
		int32 y0 = cellOf(min(a.y, min(b.y, c.y)), bMin.y, ny);
		int32 z0 = cellOf(min(a.z, min(b.z, c.z)), bMin.z, nz);
		int32 x1 = cellOf(max(a.x, max(b.x, c.x)), bMin.x, nx);
		int32 y1 = cellOf(max(a.y, max(b.y, c.y)), bMin.y, ny);
		int32 z1 = cellOf(max(a.z, max(b.z, c.z)), bMin.z, nz);
		for (int32 z = z0; z <= z1; z++)
			for (int32 y = y0; y <= y1; y++)
				for (int32 x = x0; x <= x1; x++)
					fn(cellIndex(x, y, z));
	};

	for (int32 t = 0; t < firstAppendageTriangle; t++)
	{
		if (!ValidTriangle(triangles[t], vertexCount)) continue;
		forEachCell(t, [&](int32 ci) { cellStart[(size_t)ci + 1]++; });
	}
	for (size_t i = 1; i < cellStart.size(); i++) cellStart[i] += cellStart[i - 1];
	std::vector<int32> cellTris((size_t)cellStart.back(), 0);
	std::vector<int32> cursor = cellStart;
	for (int32 t = 0; t < firstAppendageTriangle; t++)
	{
		if (!ValidTriangle(triangles[t], vertexCount)) continue;
		forEachCell(t, [&](int32 ci) { cellTris[(size_t)cursor[(size_t)ci]++] = t; });
	}

	// Open boundary vertices of the body mesh (edges shared by only one body triangle, such as an open neck hole):
	// a closest point on a boundary rim means p sits over the open hole rather than under closed skin
	std::vector<uint64> bodyEdges;
	bodyEdges.reserve((size_t)firstAppendageTriangle * 3);
	for (int32 t = 0; t < firstAppendageTriangle; t++)
	{
		const auto& tri = triangles[t];
		if (!ValidTriangle(tri, vertexCount)) continue;
		const int32 c[3] = { tri.a, tri.b, tri.c };
		for (int32 k = 0; k < 3; k++)
		{
			int32 u = min(c[k], c[(k + 1) % 3]);
			int32 v = max(c[k], c[(k + 1) % 3]);
			bodyEdges.push_back(((uint64)(uint32)u << 32) | (uint64)(uint32)v);
		}
	}
	std::sort(bodyEdges.begin(), bodyEdges.end());
	std::vector<uint8> isBoundaryVertex((size_t)vertexCount, 0);
	for (size_t i = 0; i < bodyEdges.size(); )
	{
		size_t j = i + 1;
		while (j < bodyEdges.size() && bodyEdges[j] == bodyEdges[i]) j++;
		if (j - i == 1)
		{
			isBoundaryVertex[(size_t)(bodyEdges[i] >> 32)] = 1;
			isBoundaryVertex[(size_t)(bodyEdges[i] & 0xffffffffu)] = 1;
		}
		i = j;
	}

	// The signed distance of p from the body: the distance to its nearest triangle, negative under the surface
	int32 maxRing = nx + ny + nz;
	auto signedDistance = [&](cr_vec3 p) -> float
	{
		int32 cx = cellOf(p.x, bMin.x, nx);
		int32 cy = cellOf(p.y, bMin.y, ny);
		int32 cz = cellOf(p.z, bMin.z, nz);
		if (p.x < bMin.x || p.x > bMax.x || p.y < bMin.y || p.y > bMax.y || p.z < bMin.z || p.z > bMax.z) return FLT_MAX;
		float bestSq = FLT_MAX;
		float bestSign = 1.0f;
		bool bestOnBoundary = false;
		for (int32 r = 0; r <= maxRing; r++)
		{
			// Every triangle in ring r or beyond is at least (r - 1) cells away
			if (bestSq < FLT_MAX && r > 1)
			{
				float least = (float)(r - 1) * cellSize;
				if (least * least > bestSq) break;
			}
			for (int32 z = max(0, cz - r); z <= min(nz - 1, cz + r); z++)
			{
				for (int32 y = max(0, cy - r); y <= min(ny - 1, cy + r); y++)
				{
					for (int32 x = max(0, cx - r); x <= min(nx - 1, cx + r); x++)
					{
						if (r > 0 && x > cx - r && x < cx + r && y > cy - r && y < cy + r && z > cz - r && z < cz + r) continue;
						int32 ci = cellIndex(x, y, z);
						for (int32 k = cellStart[(size_t)ci]; k < cellStart[(size_t)ci + 1]; k++)
						{
							const auto& tri = triangles[cellTris[(size_t)k]];
							Vec3 bary{ 0, 0, 0 };
							Vec3 q = Maths::Physics::GetClosestPointOnTriangle(p, vertices[tri.a], vertices[tri.b], vertices[tri.c], bary);
							Vec3 d = p - q;
							float dSq = Dot(d, d);
							if (dSq < bestSq)
							{
								Vec3 n = Cross(vertices[tri.b] - vertices[tri.a], vertices[tri.c] - vertices[tri.a]) * outwardSign;
								bestSq = dSq;
								bestSign = Dot(d, n) < 0 ? -1.0f : 1.0f;
								bestOnBoundary = (bary.x > 1.0e-3f && isBoundaryVertex[(size_t)tri.a]) || (bary.y > 1.0e-3f && isBoundaryVertex[(size_t)tri.b]) || (bary.z > 1.0e-3f && isBoundaryVertex[(size_t)tri.c]);
							}
						}
					}
				}
			}
		}
		if (bestOnBoundary) return FLT_MAX;
		return bestSq < FLT_MAX ? bestSign * sqrtf(bestSq) : FLT_MAX;
	};

	int32 kept = firstAppendageTriangle;
	for (int32 t = firstAppendageTriangle; t < triangleCount; t++)
	{
		const auto& tri = triangles[t];
		bool inside = false;
		if (ValidTriangle(tri, vertexCount))
		{
			Vec3 centroid = (vertices[tri.a] + vertices[tri.b] + vertices[tri.c]) * (1.0f / 3.0f);
			inside = signedDistance(centroid) < -INSIDE_TOLERANCE;
		}
		if (!inside) triangles[kept++] = tri;
	}
	return kept;
}
}
