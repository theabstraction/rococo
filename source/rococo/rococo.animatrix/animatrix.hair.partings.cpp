// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Scalp parting curves and layered fan hair card generation for the Animatrix Hair Editor.

#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.maths.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.strings.h>
#include <components/rococo.components.body.h>
#include <RAL/RAL.h>
#include <algorithm>
#include <math.h>
#include <exception>
#include <utility>
#include <vector>

using namespace Rococo;
using namespace Rococo::Components;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;

namespace Rococo::Animatrix
{
	namespace
	{
		constexpr float PARTING_MIN_LENGTH = 0.0127f;
		constexpr float PARTING_MAX_LENGTH = 0.45f;
		constexpr float PARTING_MIN_TIP_WIDTH = 0.01f;
		constexpr float PARTING_MAX_TIP_WIDTH = 0.18f;
		constexpr float PARTING_MIN_LAYER_SPACING = 0.002f;
		constexpr float PARTING_MAX_LAYER_SPACING = 0.030f;
		constexpr float PARTING_CLEARANCE = 0.0015f;
		constexpr float PARTING_ROOT_BLEND = 0.025f;
		constexpr float PARTING_LAYER_LIFT = 0.0018f;
		constexpr float PARTING_ORDER_LIFT = 0.0022f;
		constexpr int32 PARTING_MIN_SEGMENTS = 6;
		constexpr int32 PARTING_MAX_SEGMENTS = 14;
		constexpr int32 PARTING_ACROSS_QUADS = 2;
		constexpr int32 PARTING_CONTROL_COUNT = 5;
		constexpr int32 PARTING_CURVE_SAMPLES = 48;
		constexpr float PARTING_MIN_ENDPOINTS_DIST = 0.015f;
		constexpr float PARTING_VERTEX_PICK_PX = 14.0f;

		uint32 SplitMix32Part(uint32 x)
		{
			x += 0x9E3779B9u;
			x = (x ^ (x >> 16)) * 0x85EBCA6Bu;
			x = (x ^ (x >> 13)) * 0xC2B2AE35u;
			return x ^ (x >> 16);
		}

		float PartRand01(uint32& state)
		{
			state = SplitMix32Part(state);
			return (float)(state & 0x00FFFFFFu) * (1.0f / 16777216.0f);
		}

		float SmoothStep01(float t)
		{
			float c = clamp(t, 0.0f, 1.0f);
			return c * c * (3.0f - 2.0f * c);
		}

		Vec3 EvalCatmullRom(cr_vec3 p0, cr_vec3 p1, cr_vec3 p2, cr_vec3 p3, float t)
		{
			float t2 = t * t;
			float t3 = t2 * t;
			return (p1 * 2.0f
				+ (p2 - p0) * t
				+ (p0 * 2.0f - p1 * 5.0f + p2 * 4.0f - p3) * t2
				+ (-p0 + p1 * 3.0f - p2 * 3.0f + p3) * t3) * 0.5f;
		}

		HairPartingSideSettings ClampSideSettings(const HairPartingSideSettings& in)
		{
			HairPartingSideSettings s = in;
			s.cardsPerLayer = clamp(s.cardsPerLayer, 1, 24);
			s.layerCount = clamp(s.layerCount, 1, 6);
			s.layerSpacing = clamp(s.layerSpacing, PARTING_MIN_LAYER_SPACING, PARTING_MAX_LAYER_SPACING);
			s.fanAngleDeg = clamp(s.fanAngleDeg, 0.0f, 90.0f);
			s.length = clamp(s.length, PARTING_MIN_LENGTH, PARTING_MAX_LENGTH);
			s.tipWidth = clamp(s.tipWidth, PARTING_MIN_TIP_WIDTH, PARTING_MAX_TIP_WIDTH);
			s.lateralLevel = clamp(s.lateralLevel, 1, 9);
			s.curlLevel = clamp(s.curlLevel, 1, 9);
			s.seed = clamp(s.seed, 1, 999);
			s.gather = clamp(s.gather, 0.0f, 1.0f);
			return s;
		}

		bool ProjectToScreen(cr_vec3 wp, const Matrix4x4& worldToScreen, Vec2i screenSpan, OUT Vec2& outPt)
		{
			if (screenSpan.x <= 0 || screenSpan.y <= 0) return false;
			Vec4 clip = worldToScreen * Vec4{ wp.x, wp.y, wp.z, 1.0f };
			if (!isfinite(clip.w) || clip.w <= 0.001f) return false;
			float nx = clip.x / clip.w;
			float ny = clip.y / clip.w;
			outPt.x = (nx + 1.0f) * 0.5f * (float)screenSpan.x;
			outPt.y = (1.0f - ny) * 0.5f * (float)screenSpan.y;
			return true;
		}

		void BuildCurveFromControls(
			const std::vector<Vec3>& controls,
			const IHairHeadSurface& surface,
			OUT std::vector<Vec3>& outPts,
			OUT std::vector<Vec3>& outNormals,
			OUT std::vector<Vec3>& outTangents)
		{
			outPts.clear();
			outNormals.clear();
			outTangents.clear();
			const int32 ctrlCount = (int32)controls.size();
			if (ctrlCount < 2) return;

			outPts.resize((size_t)PARTING_CURVE_SAMPLES);
			outNormals.resize((size_t)PARTING_CURVE_SAMPLES);
			outTangents.resize((size_t)PARTING_CURVE_SAMPLES);

			const int32 segs = ctrlCount - 1;
			for (int32 i = 0; i < PARTING_CURVE_SAMPLES; i++)
			{
				float u = (float)i / (float)(PARTING_CURVE_SAMPLES - 1);
				float scaled = u * (float)segs;
				int32 seg = clamp((int32)floorf(scaled), 0, segs - 1);
				float localT = clamp(scaled - (float)seg, 0.0f, 1.0f);

				Vec3 p0 = controls[(size_t)max(0, seg - 1)];
				Vec3 p1 = controls[(size_t)seg];
				Vec3 p2 = controls[(size_t)min(ctrlCount - 1, seg + 1)];
				Vec3 p3 = controls[(size_t)min(ctrlCount - 1, seg + 2)];

				Vec3 pt = EvalCatmullRom(p0, p1, p2, p3, localT);
				Vec3 n{ 0.0f, 0.0f, 1.0f };
				if (surface.IsValid())
				{
					surface.ProjectToScalp(pt, OUT n);
					// Keep the endpoints where the user placed them.
					if (i == 0) pt = controls.front();
					else if (i == PARTING_CURVE_SAMPLES - 1) pt = controls.back();
				}
				outPts[(size_t)i] = pt;
				outNormals[(size_t)i] = n;
			}

			for (int32 i = 0; i < PARTING_CURVE_SAMPLES; i++)
			{
				Vec3 rawT = (i == 0) ? (outPts[1] - outPts[0]) :
					(i == PARTING_CURVE_SAMPLES - 1 ? (outPts[(size_t)i] - outPts[(size_t)(i - 1)]) :
					(outPts[(size_t)(i + 1)] - outPts[(size_t)(i - 1)]));
				const Vec3& n = outNormals[(size_t)i];
				Vec3 projT = rawT - n * Dot(rawT, n);
				outTangents[(size_t)i] = NormalizeOr(projT, NormalizeOr(rawT, Vec3{ 1.0f, 0.0f, 0.0f }));
			}
		}

		Vec3 PartingSideDirection(cr_vec3 baseN, cr_vec3 baseT, int32 sideIdx)
		{
			const float sideSign = (sideIdx == 0) ? 1.0f : -1.0f;
			return NormalizeOr(Cross(baseN, baseT), Vec3{ 0.0f, 1.0f, 0.0f }) * sideSign;
		}

		Vec3 RotateAroundAxis(cr_vec3 v, cr_vec3 unitAxis, float radians)
		{
			float c = cosf(radians);
			float s = sinf(radians);
			return v * c + Cross(unitAxis, v) * s + unitAxis * (Dot(unitAxis, v) * (1.0f - c));
		}

		void BuildFlowCurveFromControls(const std::vector<Vec3>& controls, OUT std::vector<Vec3>& outPts)
		{
			outPts.clear();
			const int32 ctrlCount = (int32)controls.size();
			if (ctrlCount < 2) return;
			constexpr int32 SUBSTEPS = 12;
			const int32 segs = ctrlCount - 1;
			outPts.reserve((size_t)(segs * SUBSTEPS + 1));
			for (int32 seg = 0; seg < segs; seg++)
			{
				const Vec3& p0 = controls[(size_t)max(0, seg - 1)];
				const Vec3& p1 = controls[(size_t)seg];
				const Vec3& p2 = controls[(size_t)min(ctrlCount - 1, seg + 1)];
				const Vec3& p3 = controls[(size_t)min(ctrlCount - 1, seg + 2)];
				int32 startK = (seg == 0) ? 0 : 1;
				for (int32 k = startK; k <= SUBSTEPS; k++)
				{
					float t = (float)k / (float)SUBSTEPS;
					Vec3 pt = EvalCatmullRom(p0, p1, p2, p3, t);
					if (outPts.empty() || LengthSq(pt - outPts.back()) > 1.0e-10f)
					{
						outPts.push_back(pt);
					}
				}
			}
		}

		bool IntersectCameraPlane(cr_vec3 rayOrig, cr_vec3 rayDir, cr_vec3 planePt, cr_vec3 planeNormal, OUT Vec3& outPt)
		{
			float denom = Dot(rayDir, planeNormal);
			if (fabsf(denom) < 1.0e-4f) return false;
			float t = Dot(planePt - rayOrig, planeNormal) / denom;
			if (t <= 0.01f || t > 5.0f) return false;
			outPt = rayOrig + rayDir * t;
			return true;
		}

		struct HairParting
		{
			uint32 id = 0;
			std::vector<Vec3> controlPts;
			std::vector<Vec3> controlNormals;
			std::vector<Vec3> curvePts;
			std::vector<Vec3> curveNormals;
			std::vector<Vec3> curveTangents;
			HairPartingSideSettings sides[2];
			HString sideMeshName[2];
			ROID sideEntityId[2];
			bool sideHasMesh[2] = { false, false };
			int32 sideCardCount[2] = { 0, 0 };
			int32 sideTriCount[2] = { 0, 0 };
			char sideError[2][96] = {};
			bool sideDirty[2] = { true, true };
			bool sideGenerated[2] = { false, false };
			std::vector<Vec3> flowControlPts[2];
			std::vector<Vec3> flowCurvePts[2];
			float flowRootU[2] = { 0.5f, 0.5f };
			bool mirrored = false;
			bool hidden = false;             // Editor aid: hides this parting's cards without discarding them. Not saved
			int32 mirrorSide = 0;            // Sign of the side of the symmetry plane the curve lies on, while mirrored
			std::vector<ObjectVertex> sideVerts[2]; // World-space vertices last built for each side, reflected for the mirror meshes
			HString mirrorMeshName[2];
			ROID mirrorEntityId[2];
			bool mirrorHasMesh[2] = { false, false };
			int32 mirrorTriCount[2] = { 0, 0 };
		};

		constexpr float MIRROR_PLANE_EPS = 0.0015f; // Metres: points closer than this to the symmetry plane count as on it

		HairMirrorPlane MakeMirrorPlane(const IHairHeadSurface& surface)
		{
			HairMirrorPlane plane;
			if (!surface.IsValid()) return plane;
			Vec3 up = NormalizeOr(surface.PartingUp(), Vec3{ 0.0f, 0.0f, 1.0f });
			Vec3 front = surface.HeadFront();
			front = front - up * Dot(front, up);
			front = NormalizeOr(front, Vec3{ 1.0f, 0.0f, 0.0f });
			plane.lateral = NormalizeOr(Cross(front, up), Vec3{ 0.0f, 1.0f, 0.0f });
			plane.origin = surface.AxisOrigin();
			plane.valid = true;
			return plane;
		}

		float MirrorPlaneDistance(const HairMirrorPlane& plane, cr_vec3 p)
		{
			return Dot(p - plane.origin, plane.lateral);
		}

		Vec3 ReflectPointAcross(const HairMirrorPlane& plane, cr_vec3 p)
		{
			return p - plane.lateral * (2.0f * MirrorPlaneDistance(plane, p));
		}

		Vec3 ReflectDirectionAcross(const HairMirrorPlane& plane, cr_vec3 n)
		{
			return n - plane.lateral * (2.0f * Dot(n, plane.lateral));
		}

		// +1 or -1 when every point lies on the same side of the plane, 0 when the points touch or cross it
		int32 SideOfMirrorPlane(const HairMirrorPlane& plane, const std::vector<Vec3>& a, const std::vector<Vec3>& b)
		{
			if (!plane.valid) return 0;
			int32 side = 0;
			for (int32 pass = 0; pass < 2; pass++)
			{
				for (const Vec3& p : (pass == 0 ? a : b))
				{
					float d = MirrorPlaneDistance(plane, p);
					if (fabsf(d) <= MIRROR_PLANE_EPS) return 0;
					int32 sgn = d > 0.0f ? 1 : -1;
					if (side == 0) side = sgn;
					else if (side != sgn) return 0;
				}
			}
			return side;
		}

		// Appends the reflection of triangles [start, src.size()) across the plane, reversing winding so faces keep their orientation
		void AppendReflectedTriangles(const HairMirrorPlane& plane, const std::vector<ObjectVertex>& src, size_t start, OUT std::vector<ObjectVertex>& dst)
		{
			const size_t end = src.size(); // src and dst may be the same vector
			for (size_t i = start; i + 2 < end; i += 3)
			{
				const size_t order[3] = { i, i + 2, i + 1 };
				for (size_t k = 0; k < 3; k++)
				{
					ObjectVertex v = src[order[k]];
					v.position = ReflectPointAcross(plane, v.position);
					v.normal = NormalizeOr(ReflectDirectionAcross(plane, v.normal), v.normal);
					dst.push_back(v);
				}
			}
		}

		void EmitDrapedCardVertices(
			const IHairHeadSurface& surface,
			cr_vec3 anchorPos,
			cr_vec3 anchorNormal,
			cr_vec3 departDir,
			cr_vec3 rootLeft,
			cr_vec3 rootRight,
			const HairPartingSideSettings& side,
			float fanRad,
			const std::vector<Vec3>* flowCurve,
			float extraClearance,
			uint32 cardSeed,
			OUT std::vector<ObjectVertex>& outVerts)
		{
			const float L = clamp(side.length, PARTING_MIN_LENGTH, PARTING_MAX_LENGTH);
			const float tipW = clamp(side.tipWidth, PARTING_MIN_TIP_WIDTH, PARTING_MAX_TIP_WIDTH);
			const float rootW = min(0.028f, tipW);
			const int32 segCount = clamp((int32)roundf((float)PARTING_MIN_SEGMENTS + (float)(PARTING_MAX_SEGMENTS - PARTING_MIN_SEGMENTS) * (L - PARTING_MIN_LENGTH) / (PARTING_MAX_LENGTH - PARTING_MIN_LENGTH)), PARTING_MIN_SEGMENTS, PARTING_MAX_SEGMENTS);

			const int32 fineSteps = max(14, (int32)ceilf(L / 0.005f));
			const float ds = L / (float)fineSteps;
			std::vector<Vec3> finePos((size_t)fineSteps + 1);
			std::vector<Vec3> fineNorm((size_t)fineSteps + 1);

			Vec3 rootN = NormalizeOr(anchorNormal, Vec3{ 0.0f, 0.0f, 1.0f });
			Vec3 grav{ 0.0f, 0.0f, -1.0f };
			Vec3 dir = NormalizeOr(departDir - rootN * Dot(departDir, rootN), grav);

			const float rootExcess = surface.IsValid() ? max(0.0f, surface.HullExcess(anchorPos)) : 0.0f;
			auto rootBlend = [&](float s) -> float
			{
				return SmoothStep01(s / PARTING_ROOT_BLEND);
			};
			auto shrinkAt = [&](float s) -> float
			{
				return rootExcess * (1.0f - rootBlend(s));
			};
			auto clearanceAt = [&](float s) -> float
			{
				return (PARTING_CLEARANCE + extraClearance) * rootBlend(s) + 0.35f * extraClearance * (1.0f - rootBlend(s));
			};

			// The root centre sits on the anchor, on the scalp. Layer lift is applied after the root, not at it.
			Vec3 p = anchorPos;
			finePos[0] = p;
			fineNorm[0] = rootN;
			bool detached = false;
			float travelled = 0.0f;

			const Vec3 axisOrigin = surface.AxisOrigin();
			const float crownZ = surface.CrownZ();
			const float widestZ = surface.WidestZ();
			const bool hasFlow = (flowCurve != nullptr && flowCurve->size() >= 2);

			if (hasFlow)
			{
				const auto& gPts = *flowCurve;
				std::vector<float> gArc(gPts.size(), 0.0f);
				for (size_t gi = 1; gi < gPts.size(); gi++)
				{
					gArc[gi] = gArc[gi - 1] + Length(gPts[gi] - gPts[gi - 1]);
				}
				const float guideLen = max(1.0e-4f, gArc.back());
				const Vec3 guideStart = gPts.front();
				const Vec3 guideEnd = gPts.back();
				Vec3 guideEndTan = NormalizeOr(gPts.back() - gPts[gPts.size() - 2], grav);
				const float gather = clamp(side.gather, 0.0f, 1.0f);
				const Vec3 rootOffset = anchorPos - guideStart;

				auto sampleGuideAt = [&](float dist) -> Vec3
				{
					if (dist <= 0.0f) return guideStart;
					if (dist >= guideLen) return guideEnd + guideEndTan * (dist - guideLen);
					size_t lo = 0;
					size_t hi = gArc.size() - 1;
					while (lo + 1 < hi)
					{
						size_t mid = (lo + hi) / 2;
						if (gArc[mid] <= dist) lo = mid;
						else hi = mid;
					}
					float seg = max(1.0e-6f, gArc[hi] - gArc[lo]);
					float a = clamp((dist - gArc[lo]) / seg, 0.0f, 1.0f);
					return gPts[lo] + (gPts[hi] - gPts[lo]) * a;
				};

				for (int32 i = 1; i <= fineSteps; i++)
				{
					travelled = L * ((float)i / (float)fineSteps);
					float clearance = clearanceAt(travelled);
					Vec3 gPos = sampleGuideAt(travelled);
					float uGuide = clamp(travelled / guideLen, 0.0f, 1.0f);
					float gatherWeight = SmoothStep01(uGuide);
					Vec3 dGuide = gPos - guideStart;
					// Fan rotates the guide displacement around rootN, fading to zero as cards gather onto the end point.
					float effectiveFan = fanRad * (1.0f - gather * gatherWeight);
					if (fabsf(effectiveFan) > 1.0e-4f)
					{
						dGuide = RotateAroundAxis(dGuide, rootN, effectiveFan);
					}
					Vec3 target = guideStart + dGuide + rootOffset * (1.0f - gather * gatherWeight);
					Vec3 pushN = fineNorm[(size_t)(i - 1)];
					if (surface.IsValid())
					{
						// Below widestZ, the proxy cylinder was inflated for falling hair; cancel that inflation where the guide hugs the nape.
						float guideExcess = (gPos.z < widestZ) ? max(0.0f, surface.HullExcess(gPos)) : 0.0f;
						float shrink = max(shrinkAt(travelled), guideExcess);
						surface.PushOutside(target, clearance, &pushN, shrink);
					}
					finePos[(size_t)i] = target;
					fineNorm[(size_t)i] = NormalizeOr(pushN, fineNorm[(size_t)(i - 1)]);
				}
			}
			else for (int32 i = 1; i <= fineSteps; i++)
			{
				travelled += ds;
				float clearance = clearanceAt(travelled);
				float shrink = shrinkAt(travelled);

				float proxyR = 0.0f;
				float dRdz = 0.0f;
				Vec3 surfN = rootN;
				if (surface.IsValid())
				{
					surface.QueryProxy(p, OUT proxyR, OUT dRdz, OUT surfN);
				}

				if (!detached && travelled > 0.015f && (p.z <= widestZ - 0.005f || dRdz > 0.08f))
				{
					detached = true;
				}

				if (!detached)
				{
					// Leave the parting along the fanned side direction, then gradually yield to gravity
					float gravWeight = 0.08f + 0.24f * SmoothStep01(travelled / 0.045f);
					Vec3 gravTan = grav - surfN * Dot(grav, surfN);
					if (LengthSq(gravTan) > 1.0e-4f)
					{
						dir = NormalizeOr(dir + NormalizeOr(gravTan, dir) * gravWeight, dir);
					}
					Vec3 projDir = dir - surfN * Dot(dir, surfN);
					if (LengthSq(projDir) > 1.0e-4f) dir = NormalizeOr(projDir, dir);
				}
				else
				{
					dir = NormalizeOr(dir + grav * 0.35f, grav);
				}

				if (travelled > 0.025f && dir.z > -0.02f)
				{
					dir.z = -0.02f;
					dir = NormalizeOr(dir, grav);
				}

				p = p + dir * ds;

				if (surface.IsValid())
				{
					Vec3 pushN = surfN;
					surface.PushOutside(p, clearance, &pushN, shrink);

					if (!detached && pushN.z > 0.12f && !surface.UseSphere(p))
					{
						float dx = p.x - axisOrigin.x;
						float dy = p.y - axisOrigin.y;
						float r = hypotf(dx, dy);
						float curProxyR = 0.0f;
						float curDrDz = 0.0f;
						Vec3 curN = pushN;
						surface.QueryProxy(p, OUT curProxyR, OUT curDrDz, OUT curN);
						if (curDrDz < 0.05f && r > curProxyR + clearance + 0.002f && p.z < crownZ - 0.005f)
						{
							float targetR = max(0.0f, curProxyR - shrink) + clearance;
							p.x = axisOrigin.x + (dx / r) * targetR;
							p.y = axisOrigin.y + (dy / r) * targetR;
						}
					}
					surfN = pushN;
				}

				finePos[(size_t)i] = p;
				fineNorm[(size_t)i] = NormalizeOr(surfN, fineNorm[(size_t)(i - 1)]);
			}

			std::vector<float> arc((size_t)fineSteps + 1, 0.0f);
			for (int32 i = 1; i <= fineSteps; i++)
			{
				arc[(size_t)i] = arc[(size_t)(i - 1)] + Length(finePos[(size_t)i] - finePos[(size_t)(i - 1)]);
			}
			float totalArc = max(1.0e-4f, arc.back());

			const int32 rows = segCount + 1;
			Vec3 pos[HairCardOverlay::MAX_ROWS] = {};
			Vec3 norm[HairCardOverlay::MAX_ROWS] = {};
			Vec3 tang[HairCardOverlay::MAX_ROWS] = {};
			Vec3 sideVec[HairCardOverlay::MAX_ROWS] = {};

			int32 cursor = 0;
			for (int32 k = 0; k < rows; k++)
			{
				float targetS = totalArc * ((float)k / (float)segCount);
				while (cursor < fineSteps - 1 && arc[(size_t)(cursor + 1)] < targetS) cursor++;
				float segLen = max(1.0e-6f, arc[(size_t)(cursor + 1)] - arc[(size_t)cursor]);
				float alpha = clamp((targetS - arc[(size_t)cursor]) / segLen, 0.0f, 1.0f);
				pos[k] = finePos[(size_t)cursor] + (finePos[(size_t)(cursor + 1)] - finePos[(size_t)cursor]) * alpha;
				norm[k] = NormalizeOr(fineNorm[(size_t)cursor] + (fineNorm[(size_t)(cursor + 1)] - fineNorm[(size_t)cursor]) * alpha, rootN);
			}

			for (int32 k = 0; k < rows; k++)
			{
				Vec3 t = (k == 0) ? (pos[1] - pos[0]) : (k == rows - 1 ? (pos[k] - pos[k - 1]) : (pos[k + 1] - pos[k - 1]));
				tang[k] = NormalizeOr(t, Vec3{ 0.0f, 0.0f, -1.0f });
				Vec3 sVec = Cross(norm[k], tang[k]);
				if (LengthSq(sVec) < 1.0e-5f) sVec = Cross(Vec3{ 1.0f, 0.0f, 0.0f }, tang[k]);
				sideVec[k] = NormalizeOr(sVec, Vec3{ 1.0f, 0.0f, 0.0f });
				norm[k] = NormalizeOr(Cross(tang[k], sideVec[k]), norm[k]);
			}

			if (side.lateralLevel > 1)
			{
				float latStrength = (float)(clamp(side.lateralLevel, 1, 9) - 1) / 8.0f;
				uint32 rng = SplitMix32Part(cardSeed ^ 0x517CC1B7u);
				float sign = PartRand01(rng) < 0.5f ? -1.0f : 1.0f;
				float freq1 = 1.0f + 1.5f * PartRand01(rng);
				float phase1 = 2.0f * PI() * PartRand01(rng);
				float freq2 = 2.0f + 2.2f * PartRand01(rng);
				float phase2 = 2.0f * PI() * PartRand01(rng);
				float drift = (PartRand01(rng) * 2.0f - 1.0f) * 0.45f;
				float maxAmp = latStrength * min(0.048f, 0.010f + 0.12f * L);

				for (int32 k = 1; k < rows; k++)
				{
					float v = (float)k / (float)segCount;
					float env = SmoothStep01(v / 0.18f);
					float wave = sign * (0.65f * sinf(2.0f * PI() * freq1 * v + phase1) + 0.35f * sinf(2.0f * PI() * freq2 * v + phase2) + drift * v);
					pos[k] = pos[k] + sideVec[k] * (maxAmp * env * wave);
					float s = v * L;
					surface.PushOutside(pos[k], clearanceAt(s), &norm[k], shrinkAt(s));
				}
			}

			if (side.curlLevel > 1)
			{
				float curlStrength = (float)(clamp(side.curlLevel, 1, 9) - 1) / 8.0f;
				uint32 rng = SplitMix32Part(cardSeed ^ 0x2F6E2B1u);
				float outSign = PartRand01(rng) < 0.65f ? 1.0f : -1.0f;
				float sideFlick = (PartRand01(rng) * 2.0f - 1.0f) * 0.70f;
				float curlStart = 0.32f + 0.18f * PartRand01(rng);
				float liftBias = 0.18f + 0.25f * PartRand01(rng);
				float maxCurl = curlStrength * min(0.068f, 0.010f + 0.19f * L);

				for (int32 k = 1; k < rows; k++)
				{
					float v = (float)k / (float)segCount;
					if (v <= curlStart) continue;
					float t = (v - curlStart) / max(0.05f, 1.0f - curlStart);
					float w = t * t;
					Vec3 bendDir = norm[k] * outSign + sideVec[k] * sideFlick - tang[k] * (liftBias * t);
					pos[k] = pos[k] + bendDir * (maxCurl * w);
					float s = v * L;
					surface.PushOutside(pos[k], clearanceAt(s), &norm[k], shrinkAt(s));
				}
			}

			for (int32 k = 0; k < rows; k++)
			{
				Vec3 t = (k == 0) ? (pos[1] - pos[0]) : (k == rows - 1 ? (pos[k] - pos[k - 1]) : (pos[k + 1] - pos[k - 1]));
				tang[k] = NormalizeOr(t, Vec3{ 0.0f, 0.0f, -1.0f });
				if (k == 0)
				{
					Vec3 s0 = Cross(rootN, tang[0]);
					if (LengthSq(s0) < 1.0e-5f)
					{
						Vec3 edgeSpan = rootRight - rootLeft;
						s0 = edgeSpan - tang[0] * Dot(edgeSpan, tang[0]);
					}
					if (LengthSq(s0) < 1.0e-5f) s0 = Cross(Vec3{ 1.0f, 0.0f, 0.0f }, tang[0]);
					sideVec[0] = NormalizeOr(s0, Vec3{ 1.0f, 0.0f, 0.0f });
					norm[0] = NormalizeOr(Cross(tang[0], sideVec[0]), rootN);
				}
				else
				{
					Vec3 prevS = sideVec[k - 1] - tang[k] * Dot(sideVec[k - 1], tang[k]);
					if (LengthSq(prevS) < 1.0e-5f) prevS = Cross(norm[k], tang[k]);
					sideVec[k] = NormalizeOr(prevS, sideVec[k - 1]);
					norm[k] = NormalizeOr(Cross(tang[k], sideVec[k]), norm[k - 1]);
				}
			}

			// rootLeft and rootRight arrive in curve order. Match them to the card's width axis so the card does not twist.
			Vec3 edgeL = rootLeft;
			Vec3 edgeR = rootRight;
			if (Dot(edgeR - edgeL, sideVec[0]) < 0.0f)
			{
				edgeL = rootRight;
				edgeR = rootLeft;
			}

			ObjectVertex grid[HairCardOverlay::MAX_ROWS][3] = {};
			const auto mat = MaterialVertexData::Untextured(RGBAb(255, 255, 255, 255), 0.5f);

			for (int32 k = 0; k < rows; k++)
			{
				float v = (float)k / (float)segCount;
				float halfW = 0.5f * (rootW + (tipW - rootW) * SmoothStep01(v));
				float arch = (k == 0) ? 0.0f : min(0.0025f, halfW * 0.12f);
				float s = v * L;
				float clearance = clearanceAt(s);
				float shrink = shrinkAt(s);

				Vec3 pL = pos[k] - sideVec[k] * halfW;
				Vec3 pC = pos[k] + norm[k] * arch;
				Vec3 pR = pos[k] + sideVec[k] * halfW;

				if (surface.IsValid())
				{
					surface.PushOutside(pL, clearance * 0.85f, nullptr, shrink);
					surface.PushOutside(pC, clearance, nullptr, shrink);
					surface.PushOutside(pR, clearance * 0.85f, nullptr, shrink);
				}
				if (k == 0)
				{
					// The root edge follows the parting curve, or the layer offset of it, across the card and on the scalp.
					// A straight edge across the card, square to a fanned departure, pivots about the centre and pushes one corner over the curve.
					pL = edgeL;
					pC = anchorPos;
					pR = edgeR;
				}
				else
				{
					// Carry the root edge down with the centreline and blend it into the draped width over the first part of the card,
					// so the first segments leave the curve along the scalp instead of kinking onto the ribbon frame.
					float blend = SmoothStep01(v / 0.22f);
					if (blend < 0.999f)
					{
						Vec3 moved = pos[k] - pos[0];
						Vec3 carriedL = edgeL + moved;
						Vec3 carriedR = edgeR + moved;
						if (surface.IsValid() && v < 0.22f)
						{
							if (hasFlow)
							{
								surface.PushOutside(carriedL, clearance * 0.85f, nullptr, shrink);
								surface.PushOutside(carriedR, clearance * 0.85f, nullptr, shrink);
							}
							else
							{
								Vec3 nL = norm[k];
								Vec3 nR = norm[k];
								surface.ProjectToScalp(carriedL, OUT nL);
								surface.ProjectToScalp(carriedR, OUT nR);
								carriedL = carriedL + nL * clearance;
								carriedR = carriedR + nR * clearance;
							}
						}
						pL = carriedL + (pL - carriedL) * blend;
						pR = carriedR + (pR - carriedR) * blend;
					}
				}

				Vec3 nL = NormalizeOr(norm[k] - sideVec[k] * 0.15f, norm[k]);
				Vec3 nC = norm[k];
				Vec3 nR = NormalizeOr(norm[k] + sideVec[k] * 0.15f, norm[k]);

				float us[3] = { 0.0f, 0.5f, 1.0f };
				Vec3 ps[3] = { pL, pC, pR };
				Vec3 ns[3] = { nL, nC, nR };
				for (int32 c = 0; c < 3; c++)
				{
					ObjectVertex ov{};
					ov.position = ps[c];
					ov.normal = ns[c];
					ov.uv = Vec2{ us[c], v };
					ov.material = mat;
					grid[k][c] = ov;
				}
			}

			for (int32 k = 0; k < segCount; k++)
			{
				for (int32 c = 0; c < PARTING_ACROSS_QUADS; c++)
				{
					const ObjectVertex& a = grid[k][c];
					const ObjectVertex& b = grid[k][c + 1];
					const ObjectVertex& d = grid[k + 1][c];
					const ObjectVertex& e = grid[k + 1][c + 1];
					outVerts.push_back(a);
					outVerts.push_back(b);
					outVerts.push_back(e);
					outVerts.push_back(a);
					outVerts.push_back(e);
					outVerts.push_back(d);
				}
			}
		}

		void EmitDrapedCardTriangles(
			const IHairHeadSurface& surface,
			cr_vec3 anchorPos,
			cr_vec3 anchorNormal,
			cr_vec3 departDir,
			cr_vec3 rootLeft,
			cr_vec3 rootRight,
			const HairPartingSideSettings& side,
			float fanRad,
			const std::vector<Vec3>* flowCurve,
			float extraClearance,
			uint32 cardSeed,
			IMeshBuilder& mb,
			OUT int32& outTriCount)
		{
			std::vector<ObjectVertex> verts;
			EmitDrapedCardVertices(surface, anchorPos, anchorNormal, departDir, rootLeft, rootRight, side, fanRad, flowCurve, extraClearance, cardSeed, OUT verts);
			for (size_t i = 0; i + 2 < verts.size(); i += 3)
			{
				mb.AddTriangle(verts[i], verts[i + 1], verts[i + 2]);
			}
			outTriCount += (int32)(verts.size() / 3);
		}

		void EmitPartingSideVerticesInternal(
			const IHairHeadSurface& surface,
			uint32 partId,
			const std::vector<Vec3>& curvePts,
			const std::vector<Vec3>& curveNormals,
			const std::vector<Vec3>& curveTangents,
			const HairPartingSideSettings& rawSide,
			const std::vector<Vec3>& flowCurvePts,
			int32 partingOrder,
			int32 sideIdx,
			OUT std::vector<ObjectVertex>& outVerts)
		{
			const int32 sampleCount = (int32)curvePts.size();
			if (sampleCount < 2 || !surface.IsValid()) return;
			const HairPartingSideSettings side = ClampSideSettings(rawSide);
			const std::vector<Vec3>* flowPtr = flowCurvePts.size() >= 2 ? &flowCurvePts : nullptr;
			for (int32 layer = 0; layer < side.layerCount; layer++)
			{
				const float latOffset = (float)layer * side.layerSpacing;
				const float extraClearance = (float)layer * PARTING_LAYER_LIFT + (float)partingOrder * PARTING_ORDER_LIFT;
				for (int32 ci = 0; ci < side.cardsPerLayer; ci++)
				{
					const float cardCount = (float)side.cardsPerLayer;
					float uLeft = (float)ci / cardCount;
					float u = ((float)ci + 0.5f) / cardCount;
					float uRight = (float)(ci + 1) / cardCount;
					float fIdx = u * (float)(sampleCount - 1);
					int32 i0 = clamp((int32)floorf(fIdx), 0, sampleCount - 1);
					int32 i1 = min(i0 + 1, sampleCount - 1);
					float frac = fIdx - (float)i0;

					Vec3 basePos = curvePts[(size_t)i0] + (curvePts[(size_t)i1] - curvePts[(size_t)i0]) * frac;
					Vec3 baseN = NormalizeOr(curveNormals[(size_t)i0] + (curveNormals[(size_t)i1] - curveNormals[(size_t)i0]) * frac, Vec3{ 0.0f, 0.0f, 1.0f });
					Vec3 baseT = NormalizeOr(curveTangents[(size_t)i0] + (curveTangents[(size_t)i1] - curveTangents[(size_t)i0]) * frac, Vec3{ 1.0f, 0.0f, 0.0f });
					Vec3 sideDir = PartingSideDirection(baseN, baseT, sideIdx);

					Vec3 anchor = basePos + sideDir * latOffset;
					Vec3 anchorN = baseN;
					surface.ProjectToScalp(anchor, OUT anchorN);

					float fanFrac = (side.cardsPerLayer == 1) ? 0.0f : (2.0f * (float)ci / (float)(side.cardsPerLayer - 1) - 1.0f);
					float fanRad = fanFrac * side.fanAngleDeg * (PI() / 180.0f);
					Vec3 departDir = NormalizeOr(sideDir * cosf(fanRad) + baseT * sinf(fanRad), sideDir);

					uint32 seedInput = (partId * 73856093u)
						^ ((uint32)(sideIdx + 1) * 19349663u)
						^ ((uint32)(layer + 1) * 83492791u)
						^ ((uint32)(ci + 1) * 2654435761u)
						^ ((uint32)side.seed * 2246822519u);
					uint32 cardSeed = SplitMix32Part(seedInput);

					auto sampleRoot = [&](float uu, OUT Vec3& outP)
					{
						float f = uu * (float)(sampleCount - 1);
						int32 a = clamp((int32)floorf(f), 0, sampleCount - 1);
						int32 b = min(a + 1, sampleCount - 1);
						float fr = f - (float)a;
						Vec3 pos = curvePts[(size_t)a] + (curvePts[(size_t)b] - curvePts[(size_t)a]) * fr;
						Vec3 nrm = NormalizeOr(curveNormals[(size_t)a] + (curveNormals[(size_t)b] - curveNormals[(size_t)a]) * fr, Vec3{ 0.0f, 0.0f, 1.0f });
						Vec3 tan = NormalizeOr(curveTangents[(size_t)a] + (curveTangents[(size_t)b] - curveTangents[(size_t)a]) * fr, Vec3{ 1.0f, 0.0f, 0.0f });
						if (latOffset != 0.0f)
						{
							pos = pos + PartingSideDirection(nrm, tan, sideIdx) * latOffset;
							Vec3 pn = nrm;
							surface.ProjectToScalp(pos, OUT pn);
						}
						outP = pos;
					};
					Vec3 rootLeft = anchor;
					Vec3 rootRight = anchor;
					sampleRoot(uLeft, OUT rootLeft);
					sampleRoot(uRight, OUT rootRight);

					EmitDrapedCardVertices(surface, anchor, anchorN, departDir, rootLeft, rootRight, side, fanRad, flowPtr, extraClearance, cardSeed, OUT outVerts);
				}
			}
		}

		class HairPartingSystem final : public IHairPartingSystem
		{
			Platform& platform;
			std::vector<HairParting> partings;
			uint32 nextPartingId = 1;
			uint32 nextMeshSerial = 1;
			int32 selectedIndex = -1;

			// Creation state
			bool creating = false;
			bool hasFirstPoint = false;
			Vec3 firstPoint{ 0.0f, 0.0f, 0.0f };
			bool hasCursor = false;
			bool cursorValid = false;
			Vec3 cursorPos{ 0.0f, 0.0f, 0.0f };
			std::vector<Vec3> previewCurvePts;
			std::vector<Vec3> previewControlPts, previewControlNormals, previewNormals, previewTangents;
			Vec3 previewControlNormalCache[5] = {};
			bool previewCached = false;
			Vec3 previewStart{ 0.0f, 0.0f, 0.0f };
			Vec3 previewEnd{ 0.0f, 0.0f, 0.0f };

			struct HoverCache
			{
				bool valid = false;
				bool dragging = false;
				Vec2i cursor{ 0, 0 };
				Vec3 eye{ 0.0f, 0.0f, 0.0f };
				Vec3 dir{ 0.0f, 0.0f, 0.0f };
				Matrix4x4 matrix{};
				Vec2i span{ 0, 0 };
				char spot[128] = {};
			};
			HoverCache hoverCache;

			static bool SameVec(cr_vec3 a, cr_vec3 b)
			{
				return a.x == b.x && a.y == b.y && a.z == b.z;
			}

			static bool SameMatrix(const Matrix4x4& a, const Matrix4x4& b)
			{
				const Vec4* ar[4] = { &a.row0, &a.row1, &a.row2, &a.row3 };
				const Vec4* br[4] = { &b.row0, &b.row1, &b.row2, &b.row3 };
				for (int32 i = 0; i < 4; ++i)
				{
					if (ar[i]->x != br[i]->x || ar[i]->y != br[i]->y || ar[i]->z != br[i]->z || ar[i]->w != br[i]->w) return false;
				}
				return true;
			}


			// Flow spline drawing state
			bool drawingFlow = false;
			int32 drawingFlowSide = -1;
			std::vector<Vec3> draftFlowPts;
			std::vector<Vec3> draftFlowCurvePts;
			float draftFlowRootU = 0.5f;
			bool hasFlowPreviewPt = false;
			Vec3 flowPreviewPt{ 0.0f, 0.0f, 0.0f };
			bool flowPreviewOnHead = false;

			// Vertex drag state
			int32 hoveredVertex = -1;
			int32 draggedVertex = -1;
			int32 dragRejection = 0;
			int32 hoveredFlowSide = -1;
			int32 hoveredFlowVertex = -1;
			int32 draggedFlowSide = -1;
			int32 draggedFlowVertex = -1;
			Vec3 flowDragPlanePt{ 0.0f, 0.0f, 0.0f };
			Vec3 flowDragPlaneNormal{ 0.0f, 0.0f, 1.0f };
			HairPartingDebug debug;

			void RecordSpot(cr_vec3 hitPos, const IHairHeadSurface& surface)
			{
				debug.hasSpot = true;
				debug.height = Dot(hitPos, surface.PartingUp());
				debug.limit = surface.PartingLimit(hitPos);
				debug.hasDistance = creating && hasFirstPoint;
				debug.distance = debug.hasDistance ? Length(hitPos - firstPoint) : 0.0f;
				if (!surface.IsPartingPoint(hitPos)) SafeFormat(debug.spot, "rejected - below limit");
				else if (debug.hasDistance && debug.distance < PARTING_MIN_ENDPOINTS_DIST) SafeFormat(debug.spot, "rejected - too close to start");
				else SafeFormat(debug.spot, "accepted");
			}

			void ReleaseMirrorMesh(HairParting& part, int32 sideIdx)
			{
				ROID& id = part.mirrorEntityId[sideIdx];
				if (id && platform.world.ECS.IsActive(id))
				{
					if (auto body = API::ForIBodyComponent::Get(id))
					{
						body->SetMesh(ID_SYS_MESH::Invalid());
						body->SetTransparency(1.0f);
					}
					platform.world.ECS.Deprecate(id);
				}
				id = ROID();
				if (part.mirrorMeshName[sideIdx].length() > 0)
				{
					platform.graphics.meshes.Delete(to_fstring(part.mirrorMeshName[sideIdx]));
					part.mirrorMeshName[sideIdx] = "";
				}
				part.mirrorHasMesh[sideIdx] = false;
				part.mirrorTriCount[sideIdx] = 0;
			}

			void ApplyMeshSections(cstr meshName, int32 triCount, IHairCardTextures& textures)
			{
				ID_SYS_MESH meshId;
				AABB meshBounds{};
				if (!platform.graphics.meshes.TryGetByName(meshName, OUT meshId, OUT meshBounds)) return;
				platform.graphics.meshes.SetShadowCasting(to_fstring(meshName), true);
				RAL::RALMeshSection section{};
				section.firstVertex = 0;
				section.vertexCount = (uint32)(triCount * 3);
				section.colour = textures.ColourTexture();
				section.hairPalette = textures.PaletteTexture();
				section.normal = textures.NormalTexture();
				section.srmf = textures.SrmfTexture();
				section.hairTangent = textures.TangentTexture();
				section.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cns.clip.hair.scales.ps");
				section.isTwoSided = true;
				section.isAlphaClipped = true;
				section.isHidden = false;
				platform.graphics.renderer.Meshes().SetMeshSections(meshId, &section, 1);
			}

			// Builds (or removes) the reflected copy of the vertices last built for one side
			void BuildMirrorMesh(HairParting& part, int32 sideIdx, IHairCardTextures& textures, const HairCardSettings& cardSettings)
			{
				if (!part.mirrored || !mirrorPlane.valid || !part.sideHasMesh[sideIdx] || part.sideVerts[sideIdx].size() < 3)
				{
					ReleaseMirrorMesh(part, sideIdx);
					return;
				}
				textures.EnsureGenerated(cardSettings);
				auto& mb = platform.graphics.meshes;
				if (part.mirrorMeshName[sideIdx].length() == 0)
				{
					for (;;)
					{
						char nameBuf[64];
						SafeFormat(nameBuf, "animatrix.hair.parting.%u.%c.mirror", nextMeshSerial++, sideIdx == 0 ? 'L' : 'R');
						ID_SYS_MESH existingId;
						AABB existingBounds{};
						if (!mb.TryGetByName(nameBuf, OUT existingId, OUT existingBounds))
						{
							part.mirrorMeshName[sideIdx] = nameBuf;
							break;
						}
					}
				}
				std::vector<ObjectVertex> verts;
				AppendReflectedTriangles(mirrorPlane, part.sideVerts[sideIdx], 0, OUT verts);
				mb.Begin(to_fstring(part.mirrorMeshName[sideIdx]));
				for (size_t i = 0; i + 2 < verts.size(); i += 3)
				{
					mb.AddTriangle(verts[i], verts[i + 1], verts[i + 2]);
				}
				mb.End(false, false);
				int32 triCount = (int32)(verts.size() / 3);
				ApplyMeshSections(part.mirrorMeshName[sideIdx].c_str(), triCount, textures);

				ROID& entityId = part.mirrorEntityId[sideIdx];
				if (!entityId || !platform.world.ECS.IsActive(entityId))
				{
					entityId = platform.world.ECS.NewROID();
					auto body = API::ForIBodyComponent::Add(entityId);
					body->SetModelMatrix(Matrix4x4::Identity());
					body->SetScale(Vec3{ 1.0f, 1.0f, 1.0f });
					body->SetMeshByName(to_fstring(part.mirrorMeshName[sideIdx]));
				}
				else if (auto body = API::ForIBodyComponent::Get(entityId))
				{
					body->SetMeshByName(to_fstring(part.mirrorMeshName[sideIdx]));
				}
				part.mirrorHasMesh[sideIdx] = triCount > 0;
				part.mirrorTriCount[sideIdx] = triCount;
			}

			void ReleaseSideMesh(HairParting& part, int32 sideIdx)
			{
				ReleaseMirrorMesh(part, sideIdx);
				part.sideVerts[sideIdx].clear();
				ROID& id = part.sideEntityId[sideIdx];
				if (id && platform.world.ECS.IsActive(id))
				{
					if (auto body = API::ForIBodyComponent::Get(id))
					{
						body->SetMesh(ID_SYS_MESH::Invalid());
						body->SetTransparency(1.0f);
					}
					platform.world.ECS.Deprecate(id);
				}
				id = ROID();
				if (part.sideMeshName[sideIdx].length() > 0)
				{
					platform.graphics.meshes.Delete(to_fstring(part.sideMeshName[sideIdx]));
					part.sideMeshName[sideIdx] = "";
				}
				part.sideHasMesh[sideIdx] = false;
				part.sideCardCount[sideIdx] = 0;
				part.sideTriCount[sideIdx] = 0;
			}

			void ReleaseParting(HairParting& part)
			{
				ReleaseSideMesh(part, 0);
				ReleaseSideMesh(part, 1);
			}

			mutable HairMirrorPlane mirrorPlane;
			mutable std::vector<Vec3> mirrorCurvePts;
			mutable std::vector<Vec3> mirrorControlPts;
			mutable std::vector<Vec3> mirrorFlowCurvePts[2];
			mutable std::vector<Vec3> mirrorFlowControlPts[2];
			mutable std::vector<Vec3> mirrorDraftCurvePts;
			mutable std::vector<Vec3> mirrorDraftPts;

			void BuildSideMesh(
				HairParting& part,
				int32 partingOrder,
				int32 sideIdx,
				const IHairHeadSurface& surface,
				IHairCardTextures& textures,
				const HairCardSettings& cardSettings)
			{
				const HairPartingSideSettings& side = part.sides[sideIdx];
				part.sideError[sideIdx][0] = 0;
				if (part.curvePts.size() < 2 || !surface.IsValid())
				{
					SafeFormat(part.sideError[sideIdx], "failed - %s", part.curvePts.size() < 2 ? "curve has fewer than 2 points" : "no head surface");
					ReleaseSideMesh(part, sideIdx);
					return;
				}

				textures.EnsureGenerated(cardSettings);
				auto& mb = platform.graphics.meshes;
				if (part.sideMeshName[sideIdx].length() == 0)
				{
					for (;;)
					{
						char nameBuf[64];
						SafeFormat(nameBuf, "animatrix.hair.parting.%u.%c", nextMeshSerial++, sideIdx == 0 ? 'L' : 'R');
						ID_SYS_MESH existingId;
						AABB existingBounds{};
						if (!mb.TryGetByName(nameBuf, OUT existingId, OUT existingBounds))
						{
							part.sideMeshName[sideIdx] = nameBuf;
							break;
						}
					}
				}

				const int32 sampleCount = (int32)part.curvePts.size();
				int32 totalTris = 0;
				int32 totalCards = 0;

				mb.Begin(to_fstring(part.sideMeshName[sideIdx]));
				for (int32 layer = 0; layer < side.layerCount; layer++)
				{
					const float latOffset = (float)layer * side.layerSpacing;
					const float extraClearance = (float)layer * PARTING_LAYER_LIFT + (float)partingOrder * PARTING_ORDER_LIFT;
					for (int32 ci = 0; ci < side.cardsPerLayer; ci++)
					{
						// Every layer covers the whole curve with equal spans, and each card is anchored at the centre of its span.
						const float cardCount = (float)side.cardsPerLayer;
						float uLeft = (float)ci / cardCount;
						float u = ((float)ci + 0.5f) / cardCount;
						float uRight = (float)(ci + 1) / cardCount;
						float fIdx = u * (float)(sampleCount - 1);
						int32 i0 = clamp((int32)floorf(fIdx), 0, sampleCount - 1);
						int32 i1 = min(i0 + 1, sampleCount - 1);
						float frac = fIdx - (float)i0;

						Vec3 basePos = part.curvePts[(size_t)i0] + (part.curvePts[(size_t)i1] - part.curvePts[(size_t)i0]) * frac;
						Vec3 baseN = NormalizeOr(part.curveNormals[(size_t)i0] + (part.curveNormals[(size_t)i1] - part.curveNormals[(size_t)i0]) * frac, Vec3{ 0.0f, 0.0f, 1.0f });
						Vec3 baseT = NormalizeOr(part.curveTangents[(size_t)i0] + (part.curveTangents[(size_t)i1] - part.curveTangents[(size_t)i0]) * frac, Vec3{ 1.0f, 0.0f, 0.0f });
						Vec3 sideDir = PartingSideDirection(baseN, baseT, sideIdx);

						Vec3 anchor = basePos + sideDir * latOffset;
						Vec3 anchorN = baseN;
						surface.ProjectToScalp(anchor, OUT anchorN);

						// Spread the fan over its full range from the first card to the last.
						float fanFrac = (side.cardsPerLayer == 1) ? 0.0f : (2.0f * (float)ci / (float)(side.cardsPerLayer - 1) - 1.0f);
						float fanRad = fanFrac * side.fanAngleDeg * (PI() / 180.0f);
						Vec3 departDir = NormalizeOr(sideDir * cosf(fanRad) + baseT * sinf(fanRad), sideDir);

						uint32 seedInput = (part.id * 73856093u)
							^ ((uint32)(sideIdx + 1) * 19349663u)
							^ ((uint32)(layer + 1) * 83492791u)
							^ ((uint32)(ci + 1) * 2654435761u)
							^ ((uint32)side.seed * 2246822519u);
						uint32 cardSeed = SplitMix32Part(seedInput);

						auto sampleRoot = [&](float uu, OUT Vec3& outP)
						{
							float f = uu * (float)(sampleCount - 1);
							int32 a = clamp((int32)floorf(f), 0, sampleCount - 1);
							int32 b = min(a + 1, sampleCount - 1);
							float fr = f - (float)a;
							Vec3 pos = part.curvePts[(size_t)a] + (part.curvePts[(size_t)b] - part.curvePts[(size_t)a]) * fr;
							Vec3 nrm = NormalizeOr(part.curveNormals[(size_t)a] + (part.curveNormals[(size_t)b] - part.curveNormals[(size_t)a]) * fr, Vec3{ 0.0f, 0.0f, 1.0f });
							Vec3 tan = NormalizeOr(part.curveTangents[(size_t)a] + (part.curveTangents[(size_t)b] - part.curveTangents[(size_t)a]) * fr, Vec3{ 1.0f, 0.0f, 0.0f });
							if (latOffset != 0.0f)
							{
								pos = pos + PartingSideDirection(nrm, tan, sideIdx) * latOffset;
								Vec3 pn = nrm;
								surface.ProjectToScalp(pos, OUT pn);
							}
							outP = pos;
						};
						Vec3 rootLeft = anchor;
						Vec3 rootRight = anchor;
						sampleRoot(uLeft, OUT rootLeft);
						sampleRoot(uRight, OUT rootRight);

						const std::vector<Vec3>* flowPtr = part.flowCurvePts[sideIdx].size() >= 2 ? &part.flowCurvePts[sideIdx] : nullptr;
						EmitDrapedCardTriangles(surface, anchor, anchorN, departDir, rootLeft, rootRight, side, fanRad, flowPtr, extraClearance, cardSeed, mb, OUT totalTris);
						totalCards++;
					}
				}
				mb.End(false, false);

				part.sideVerts[sideIdx].clear();
				EmitPartingSideVerticesInternal(surface, part.id, part.curvePts, part.curveNormals, part.curveTangents, part.sides[sideIdx], part.flowCurvePts[sideIdx], partingOrder, sideIdx, OUT part.sideVerts[sideIdx]);

				ID_SYS_MESH meshId;
				AABB meshBounds{};
				if (mb.TryGetByName(part.sideMeshName[sideIdx].c_str(), OUT meshId, OUT meshBounds))
				{
					mb.SetShadowCasting(to_fstring(part.sideMeshName[sideIdx]), true);
					RAL::RALMeshSection section{};
					section.firstVertex = 0;
					section.vertexCount = (uint32)(totalTris * 3);
					section.colour = textures.ColourTexture();
						section.hairPalette = textures.PaletteTexture();
					section.normal = textures.NormalTexture();
					section.srmf = textures.SrmfTexture();
					section.hairTangent = textures.TangentTexture();
					section.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cns.clip.hair.scales.ps");
					section.isTwoSided = true;
					section.isAlphaClipped = true;
					section.isHidden = false;
					platform.graphics.renderer.Meshes().SetMeshSections(meshId, &section, 1);
				}

				ROID& entityId = part.sideEntityId[sideIdx];
				if (!entityId || !platform.world.ECS.IsActive(entityId))
				{
					entityId = platform.world.ECS.NewROID();
					auto body = API::ForIBodyComponent::Add(entityId);
					body->SetModelMatrix(Matrix4x4::Identity());
					body->SetScale(Vec3{ 1.0f, 1.0f, 1.0f });
					body->SetMeshByName(to_fstring(part.sideMeshName[sideIdx]));
				}
				else if (auto body = API::ForIBodyComponent::Get(entityId))
				{
					body->SetMeshByName(to_fstring(part.sideMeshName[sideIdx]));
				}

				if (!mb.TryGetByName(part.sideMeshName[sideIdx].c_str(), OUT meshId, OUT meshBounds))
				{
					SafeFormat(part.sideError[sideIdx], "failed - mesh not found");
				}
				else if (totalCards == 0 || totalTris == 0)
				{
					SafeFormat(part.sideError[sideIdx], "failed - no triangles generated");
				}
				else if (!platform.world.ECS.IsActive(entityId))
				{
					SafeFormat(part.sideError[sideIdx], "failed - mesh entity inactive");
				}

				part.sideHasMesh[sideIdx] = true;
				part.sideCardCount[sideIdx] = totalCards;
				part.sideTriCount[sideIdx] = totalTris;
				BuildMirrorMesh(part, sideIdx, textures, cardSettings);
				if (part.mirrorHasMesh[sideIdx])
				{
					part.sideCardCount[sideIdx] += totalCards;
					part.sideTriCount[sideIdx] += part.mirrorTriCount[sideIdx];
				}
			}

			static Vec3 SamplePartingCurveAt(const HairParting& part, float u)
			{
				if (part.curvePts.empty()) return Vec3{ 0.0f, 0.0f, 0.0f };
				const int32 count = (int32)part.curvePts.size();
				if (count == 1) return part.curvePts[0];
				float f = clamp(u, 0.0f, 1.0f) * (float)(count - 1);
				int32 i0 = clamp((int32)floorf(f), 0, count - 1);
				int32 i1 = min(i0 + 1, count - 1);
				float frac = f - (float)i0;
				return part.curvePts[(size_t)i0] + (part.curvePts[(size_t)i1] - part.curvePts[(size_t)i0]) * frac;
			}

			static bool FindClosestPartingCurvePoint(const HairParting& part, cr_vec3 rayOrig, cr_vec3 rayDir, OUT Vec3& outPt, OUT float& outU)
			{
				const int32 count = (int32)part.curvePts.size();
				if (count < 2) return false;
				Vec3 dir = NormalizeOr(rayDir, Vec3{ 0.0f, 0.0f, -1.0f });
				float bestScore = 1.0e30f;
				bool foundFront = false;
				Vec3 bestPt = part.curvePts[0];
				float bestU = 0.0f;
				for (int32 pass = 0; pass < 2; pass++)
				{
					for (int32 i = 0; i < count; i++)
					{
						const Vec3& p = part.curvePts[(size_t)i];
						if (pass == 0 && i < (int32)part.curveNormals.size())
						{
							Vec3 toEye = NormalizeOr(rayOrig - p, Vec3{ 0.0f, 0.0f, 1.0f });
							if (Dot(part.curveNormals[(size_t)i], toEye) < -0.15f) continue;
						}
						Vec3 v = p - rayOrig;
						float t = Dot(v, dir);
						if (t <= 0.01f) continue;
						Vec3 perp = v - dir * t;
						float score = LengthSq(perp) / (t * t);
						if (score < bestScore)
						{
							bestScore = score;
							bestPt = p;
							bestU = (float)i / (float)(count - 1);
							if (pass == 0) foundFront = true;
						}
					}
					if (foundFront) break;
				}
				outPt = bestPt;
				outU = bestU;
				return bestScore < 1.0e29f;
			}

			void RebuildDraftFlowCurve()
			{
				if (draftFlowPts.empty())
				{
					draftFlowCurvePts.clear();
					return;
				}
				if (hasFlowPreviewPt && LengthSq(flowPreviewPt - draftFlowPts.back()) > 1.0e-8f)
				{
					std::vector<Vec3> tmp = draftFlowPts;
					tmp.push_back(flowPreviewPt);
					BuildFlowCurveFromControls(tmp, OUT draftFlowCurvePts);
				}
				else if (draftFlowPts.size() >= 2)
				{
					BuildFlowCurveFromControls(draftFlowPts, OUT draftFlowCurvePts);
				}
				else
				{
					draftFlowCurvePts.clear();
				}
			}

			void FindClosestFlowVertex(
				Vec2i cursor,
				const Matrix4x4& worldToScreen,
				Vec2i screenSpan,
				OUT int32& outSide,
				OUT int32& outIdx,
				OUT float& outDistSq) const
			{
				outSide = -1;
				outIdx = -1;
				outDistSq = PARTING_VERTEX_PICK_PX * PARTING_VERTEX_PICK_PX;
				if (selectedIndex < 0 || (size_t)selectedIndex >= partings.size()) return;
				const HairParting& part = partings[(size_t)selectedIndex];
				for (int32 s = 0; s < 2; s++)
				{
					const auto& pts = part.flowControlPts[s];
					for (size_t i = 0; i < pts.size(); i++)
					{
						Vec2 sp{};
						if (!ProjectToScreen(pts[i], worldToScreen, screenSpan, OUT sp)) continue;
						float dx = sp.x - (float)cursor.x;
						float dy = sp.y - (float)cursor.y;
						float dSq = dx * dx + dy * dy;
						if (dSq <= outDistSq)
						{
							outDistSq = dSq;
							outSide = s;
							outIdx = (int32)i;
						}
					}
				}
			}

			int32 FindClosestVertex(
				Vec2i cursor,
				cr_vec3 eyePos,
				const Matrix4x4& worldToScreen,
				Vec2i screenSpan) const
			{
				if (selectedIndex < 0 || (size_t)selectedIndex >= partings.size()) return -1;
				const HairParting& part = partings[(size_t)selectedIndex];
				float bestDistSq = PARTING_VERTEX_PICK_PX * PARTING_VERTEX_PICK_PX;
				int32 bestIdx = -1;
				for (size_t i = 0; i < part.controlPts.size(); i++)
				{
					const Vec3& wp = part.controlPts[i];
					if (i < part.controlNormals.size())
					{
						Vec3 toEye = NormalizeOr(eyePos - wp, Vec3{ 0.0f, 0.0f, 1.0f });
						if (Dot(part.controlNormals[i], toEye) < -0.15f) continue;
					}
					Vec2 sp{};
					if (!ProjectToScreen(wp, worldToScreen, screenSpan, OUT sp)) continue;
					float dx = sp.x - (float)cursor.x;
					float dy = sp.y - (float)cursor.y;
					float dSq = dx * dx + dy * dy;
					if (dSq <= bestDistSq)
					{
						bestDistSq = dSq;
						bestIdx = (int32)i;
					}
				}
				return bestIdx;
			}

		public:
			explicit HairPartingSystem(Platform& _platform) : platform(_platform) {}

			~HairPartingSystem()
			{
				Clear();
			}

			void Free() override
			{
				delete this;
			}

			void Clear() override
			{
				hoverCache.valid = false;
				debug = HairPartingDebug{};
				for (auto& part : partings)
				{
					ReleaseParting(part);
				}
				partings.clear();
				selectedIndex = -1;
				creating = false;
				hasFirstPoint = false;
				hasCursor = false;
				cursorValid = false;
				previewCurvePts.clear();
				hoveredVertex = -1;
				draggedVertex = -1;
				drawingFlow = false;
				drawingFlowSide = -1;
				draftFlowPts.clear();
				draftFlowCurvePts.clear();
				hasFlowPreviewPt = false;
				hoveredFlowSide = -1;
				hoveredFlowVertex = -1;
				draggedFlowSide = -1;
				draggedFlowVertex = -1;
			}

			void BeginFlowSpline(int32 side) override
			{
				hoverCache.valid = false;
				if (selectedIndex < 0 || (size_t)selectedIndex >= partings.size()) return;
				int32 sideIdx = side == 1 ? 1 : 0;
				if (drawingFlow && drawingFlowSide == sideIdx)
				{
					CancelFlowSpline();
					return;
				}
				creating = false;
				hasFirstPoint = false;
				hasCursor = false;
				cursorValid = false;
				previewCurvePts.clear();
				draggedVertex = -1;
				hoveredVertex = -1;
				draggedFlowSide = -1;
				draggedFlowVertex = -1;
				hoveredFlowSide = -1;
				hoveredFlowVertex = -1;
				drawingFlow = true;
				drawingFlowSide = sideIdx;
				draftFlowPts.clear();
				draftFlowCurvePts.clear();
				draftFlowRootU = 0.5f;
				hasFlowPreviewPt = false;
				flowPreviewOnHead = false;
			}

			void ClearFlowSpline(int32 side) override
			{
				hoverCache.valid = false;
				int32 sideIdx = side == 1 ? 1 : 0;
				if (drawingFlow && drawingFlowSide == sideIdx)
				{
					CancelFlowSpline();
				}
				if (selectedIndex < 0 || (size_t)selectedIndex >= partings.size()) return;
				HairParting& part = partings[(size_t)selectedIndex];
				if (!part.flowControlPts[sideIdx].empty() || !part.flowCurvePts[sideIdx].empty())
				{
					part.flowControlPts[sideIdx].clear();
					part.flowCurvePts[sideIdx].clear();
					part.sideDirty[sideIdx] = true;
				}
				if (draggedFlowSide == sideIdx) { draggedFlowSide = -1; draggedFlowVertex = -1; }
				if (hoveredFlowSide == sideIdx) { hoveredFlowSide = -1; hoveredFlowVertex = -1; }
			}

			bool FinishFlowSpline(OUT HString& outStatus) override
			{
				hoverCache.valid = false;
				if (!drawingFlow) return false;
				if (draftFlowPts.size() < 2)
				{
					outStatus = "Add at least 2 points before pressing Enter (or press Esc to cancel)";
					return false;
				}
				if (selectedIndex >= 0 && (size_t)selectedIndex < partings.size() && drawingFlowSide >= 0 && drawingFlowSide <= 1)
				{
					HairParting& part = partings[(size_t)selectedIndex];
					part.flowControlPts[drawingFlowSide] = draftFlowPts;
					part.flowRootU[drawingFlowSide] = draftFlowRootU;
					BuildFlowCurveFromControls(part.flowControlPts[drawingFlowSide], OUT part.flowCurvePts[drawingFlowSide]);
					part.sideDirty[drawingFlowSide] = true;
					char msg[128];
					SafeFormat(msg, "%s flow spline saved (%d pts) - press Generate to rebuild cards", drawingFlowSide == 1 ? "Right" : "Left", (int)draftFlowPts.size());
					outStatus = msg;
				}
				CancelFlowSpline();
				return true;
			}

			bool UndoFlowSplinePoint(OUT HString& outStatus) override
			{
				hoverCache.valid = false;
				if (!drawingFlow) return false;
				if (draftFlowPts.empty())
				{
					outStatus = "No flow points to undo (Esc cancels)";
					return false;
				}
				draftFlowPts.pop_back();
				RebuildDraftFlowCurve();
				char msg[96];
				if (draftFlowPts.empty()) SafeFormat(msg, "Flow start removed - click on the parting curve to start");
				else SafeFormat(msg, "Removed last flow point (%d remaining)", (int)draftFlowPts.size());
				outStatus = msg;
				return true;
			}

			void CancelFlowSpline() override
			{
				hoverCache.valid = false;
				drawingFlow = false;
				drawingFlowSide = -1;
				draftFlowPts.clear();
				draftFlowCurvePts.clear();
				hasFlowPreviewPt = false;
				flowPreviewOnHead = false;
			}

			bool IsDrawingFlowSpline() const override
			{
				return drawingFlow;
			}

			void BeginNewParting() override
			{
				hoverCache.valid = false;
				debug.hasSpot = false;
				debug.hasDistance = false;
				debug.previewMs = -1.0f;
				SafeFormat(debug.spot, "waiting for cursor");
				creating = true;
				hasFirstPoint = false;
				hasCursor = false;
				cursorValid = false;
				previewCurvePts.clear();
				draggedVertex = -1;
				hoveredVertex = -1;
				CancelFlowSpline();
			}

			void CancelNewParting() override
			{
				hoverCache.valid = false;
				creating = false;
				hasFirstPoint = false;
				hasCursor = false;
				cursorValid = false;
				previewCurvePts.clear();
			}

			bool IsCreatingParting() const override
			{
				return creating;
			}

			void SelectParting(int32 index) override
			{
				hoverCache.valid = false;
				if (index < 0 || (size_t)index >= partings.size())
				{
					selectedIndex = -1;
				}
				else
				{
					selectedIndex = index;
				}
				hoveredVertex = -1;
				draggedVertex = -1;
				hoveredFlowSide = -1;
				hoveredFlowVertex = -1;
				draggedFlowSide = -1;
				draggedFlowVertex = -1;
				CancelFlowSpline();
			}

			void DeleteSelectedParting() override
			{
				hoverCache.valid = false;
				if (selectedIndex < 0 || (size_t)selectedIndex >= partings.size()) return;
				ReleaseParting(partings[(size_t)selectedIndex]);
				partings.erase(partings.begin() + selectedIndex);
				if (partings.empty())
				{
					selectedIndex = -1;
				}
				else
				{
					selectedIndex = min(selectedIndex, (int32)partings.size() - 1);
					// Remaining partings after the deleted slot shift down in order
					for (size_t i = (size_t)selectedIndex; i < partings.size(); i++)
					{
						partings[i].sideDirty[0] = partings[i].sideDirty[1] = true;
					}
				}
				hoveredVertex = -1;
				draggedVertex = -1;
				hoveredFlowSide = -1;
				hoveredFlowVertex = -1;
				draggedFlowSide = -1;
				draggedFlowVertex = -1;
				CancelFlowSpline();
			}

			void MoveSelectedPartingUp() override
			{
				hoverCache.valid = false;
				if (selectedIndex <= 0 || (size_t)selectedIndex >= partings.size()) return;
				std::swap(partings[(size_t)selectedIndex], partings[(size_t)(selectedIndex - 1)]);
				partings[(size_t)selectedIndex].sideDirty[0] = partings[(size_t)selectedIndex].sideDirty[1] = true;
				partings[(size_t)(selectedIndex - 1)].sideDirty[0] = partings[(size_t)(selectedIndex - 1)].sideDirty[1] = true;
				selectedIndex--;
			}

			void MoveSelectedPartingDown() override
			{
				hoverCache.valid = false;
				if (selectedIndex < 0 || (size_t)(selectedIndex + 1) >= partings.size()) return;
				std::swap(partings[(size_t)selectedIndex], partings[(size_t)(selectedIndex + 1)]);
				partings[(size_t)selectedIndex].sideDirty[0] = partings[(size_t)selectedIndex].sideDirty[1] = true;
				partings[(size_t)(selectedIndex + 1)].sideDirty[0] = partings[(size_t)(selectedIndex + 1)].sideDirty[1] = true;
				selectedIndex++;
			}

			void SetSideSettings(int32 side, const HairPartingSideSettings& settings) override
			{
				if (selectedIndex < 0 || (size_t)selectedIndex >= partings.size()) return;
				int32 sideIdx = side == 1 ? 1 : 0;
				HairParting& part = partings[(size_t)selectedIndex];
				part.sides[sideIdx] = ClampSideSettings(settings);
				part.sideDirty[sideIdx] = true;
			}

			HairPartingSideSettings SideSettings(int32 side) const override
			{
				if (selectedIndex >= 0 && (size_t)selectedIndex < partings.size())
				{
					return partings[(size_t)selectedIndex].sides[side == 1 ? 1 : 0];
				}
				return HairPartingSideSettings{};
			}

			void MarkAllDirty() override
			{
				for (auto& part : partings)
				{
					part.sideDirty[0] = part.sideDirty[1] = true;
				}
			}

			void InvalidateHover() override { hoverCache.valid = false; }

			void RememberMirrorPlane(const IHairHeadSurface& surface) const override
			{
				if (surface.IsValid()) mirrorPlane = MakeMirrorPlane(surface);
			}

			void HoverAt(Vec2i cursor, cr_vec3 rayOrig, cr_vec3 rayDir, cr_vec3 camForward, const Matrix4x4& worldToScreen, Vec2i screenSpan, const IHairHeadSurface& surface) override
			{
				if (hoverCache.valid && !hoverCache.dragging && surface.IsValid() &&
					hoverCache.cursor.x == cursor.x && hoverCache.cursor.y == cursor.y &&
					SameVec(hoverCache.eye, rayOrig) && SameVec(hoverCache.dir, rayDir) &&
					hoverCache.span.x == screenSpan.x && hoverCache.span.y == screenSpan.y &&
					SameMatrix(hoverCache.matrix, worldToScreen) && strcmp(hoverCache.spot, debug.spot) == 0)
				{
					debug.hoverSkipped = true;
					return;
				}
				debug.hoverSkipped = false;
				hoverCache.valid = false;
				UpdateHover(cursor, rayOrig, rayDir, camForward, worldToScreen, screenSpan, surface);
				hoverCache.valid = true;
				hoverCache.dragging = false;
				hoverCache.cursor = cursor;
				hoverCache.eye = rayOrig;
				hoverCache.dir = rayDir;
				hoverCache.matrix = worldToScreen;
				hoverCache.span = screenSpan;
				SafeFormat(hoverCache.spot, "%s", debug.spot);
			}

			void UpdateHover(Vec2i cursor, cr_vec3 rayOrig, cr_vec3 rayDir, cr_vec3 camForward, const Matrix4x4& worldToScreen, Vec2i screenSpan, const IHairHeadSurface& surface)
			{
				debug.previewMs = -1.0f;
				previewCached = false;
				if (!surface.IsValid())
				{
					SafeFormat(debug.spot, "rejected - no head surface");
					return;
				}
				if (drawingFlow)
				{
					hasFlowPreviewPt = false;
					flowPreviewOnHead = false;
					if (selectedIndex < 0 || (size_t)selectedIndex >= partings.size())
					{
						CancelFlowSpline();
						return;
					}
					const HairParting& part = partings[(size_t)selectedIndex];
					if (draftFlowPts.empty())
					{
						Vec3 pt{ 0.0f, 0.0f, 0.0f };
						float u = 0.5f;
						if (FindClosestPartingCurvePoint(part, rayOrig, rayDir, OUT pt, OUT u))
						{
							hasFlowPreviewPt = true;
							flowPreviewPt = pt;
							flowPreviewOnHead = true;
							SafeFormat(debug.spot, "flow start on parting curve");
						}
					}
					else
					{
						Vec3 hitPos{ 0.0f, 0.0f, 0.0f };
						Vec3 hitNormal{ 0.0f, 0.0f, 1.0f };
						if (surface.RayPick(rayOrig, rayDir, OUT hitPos, OUT hitNormal))
						{
							hasFlowPreviewPt = true;
							flowPreviewPt = hitPos;
							flowPreviewOnHead = true;
							SafeFormat(debug.spot, "flow point on head surface");
						}
						else if (IntersectCameraPlane(rayOrig, rayDir, draftFlowPts.back(), camForward, OUT hitPos))
						{
							hasFlowPreviewPt = true;
							flowPreviewPt = hitPos;
							flowPreviewOnHead = false;
							SafeFormat(debug.spot, "flow point in camera plane");
						}
						PartingTimerScope previewTimer(&debug.previewMs);
						RebuildDraftFlowCurve();
					}
					return;
				}
				if (creating)
				{
					Vec3 hitPos{ 0.0f, 0.0f, 0.0f };
					Vec3 hitNormal{ 0.0f, 0.0f, 1.0f };
					if (surface.RayPick(rayOrig, rayDir, OUT hitPos, OUT hitNormal))
					{
						hasCursor = true;
						cursorPos = hitPos;
						cursorValid = surface.IsPartingPoint(hitPos);
						RecordSpot(hitPos, surface);
						if (hasFirstPoint && cursorValid && Length(hitPos - firstPoint) >= PARTING_MIN_ENDPOINTS_DIST)
						{
							PartingTimerScope previewTimer(&debug.previewMs);
							std::vector<Vec3> tmpCtrl((size_t)PARTING_CONTROL_COUNT);
							for (int32 k = 0; k < PARTING_CONTROL_COUNT; k++)
							{
								float t = (float)k / (float)(PARTING_CONTROL_COUNT - 1);
								Vec3 pt = firstPoint + (hitPos - firstPoint) * t;
								Vec3 n{ 0.0f, 0.0f, 1.0f };
								surface.ProjectToScalp(pt, OUT n);
								if (k == 0) pt = firstPoint;
								else if (k == PARTING_CONTROL_COUNT - 1)
								{
									pt = hitPos;
									n = hitNormal;
								}
								tmpCtrl[(size_t)k] = pt;
								previewControlNormalCache[(size_t)k] = n;
							}
							previewControlPts = tmpCtrl;
							previewControlNormals.assign(previewControlNormalCache, previewControlNormalCache + PARTING_CONTROL_COUNT);
							BuildCurveFromControls(tmpCtrl, surface, OUT previewCurvePts, OUT previewNormals, OUT previewTangents);
							previewCached = true;
							previewStart = firstPoint;
							previewEnd = hitPos;
						}
						else
						{
							previewCurvePts.clear();
						}
					}
					else
					{
						debug.hasSpot = false;
						debug.hasDistance = false;
						SafeFormat(debug.spot, "rejected - off the head");
						hasCursor = false;
						cursorValid = false;
						previewCurvePts.clear();
					}
					return;
				}

				if (draggedVertex < 0 && draggedFlowVertex < 0)
				{
					hoveredVertex = FindClosestVertex(cursor, rayOrig, worldToScreen, screenSpan);
					int32 fSide = -1;
					int32 fIdx = -1;
					float fDistSq = 0.0f;
					FindClosestFlowVertex(cursor, worldToScreen, screenSpan, OUT fSide, OUT fIdx, OUT fDistSq);
					if (fSide >= 0 && fIdx >= 0)
					{
						hoveredFlowSide = fSide;
						hoveredFlowVertex = fIdx;
						hoveredVertex = -1;
					}
					else
					{
						hoveredFlowSide = -1;
						hoveredFlowVertex = -1;
					}
				}
				debug.hasSpot = false;
				debug.hasDistance = false;
				SafeFormat(debug.spot, "not creating - press New to start a parting");
			}

			bool ClickAt(cr_vec3 rayOrig, cr_vec3 rayDir, cr_vec3 camForward, const IHairHeadSurface& surface, OUT HString& outStatus) override
			{
				hoverCache.valid = false;
				if (drawingFlow)
				{
					if (!surface.IsValid() || selectedIndex < 0 || (size_t)selectedIndex >= partings.size())
					{
						SafeFormat(debug.click, "rejected - no active parting/surface");
						return true;
					}
					const HairParting& part = partings[(size_t)selectedIndex];
					if (draftFlowPts.empty())
					{
						Vec3 pt{ 0.0f, 0.0f, 0.0f };
						float u = 0.5f;
						if (!FindClosestPartingCurvePoint(part, rayOrig, rayDir, OUT pt, OUT u))
						{
							outStatus = "Click near the parting curve to start the flow spline";
							SafeFormat(debug.click, "rejected - no parting curve point");
							return true;
						}
						draftFlowRootU = u;
						draftFlowPts.push_back(pt);
						hasFlowPreviewPt = false;
						RebuildDraftFlowCurve();
						outStatus = "Flow start set: click to add points (Enter finishes, Backspace undoes, Esc cancels)";
						SafeFormat(debug.click, "flow start set");
						return true;
					}
					Vec3 pt{ 0.0f, 0.0f, 0.0f };
					Vec3 hitNormal{ 0.0f, 0.0f, 1.0f };
					bool onHead = surface.RayPick(rayOrig, rayDir, OUT pt, OUT hitNormal);
					if (!onHead && !IntersectCameraPlane(rayOrig, rayDir, draftFlowPts.back(), camForward, OUT pt))
					{
						outStatus = "Could not place flow point from this angle";
						SafeFormat(debug.click, "rejected - plane miss");
						return true;
					}
					if (Length(pt - draftFlowPts.back()) < 0.002f)
					{
						outStatus = "Point is too close to the previous flow point";
						SafeFormat(debug.click, "rejected - duplicate flow point");
						return true;
					}
					draftFlowPts.push_back(pt);
					hasFlowPreviewPt = false;
					RebuildDraftFlowCurve();
					char msg[128];
					SafeFormat(msg, "Flow point %d added (%s) - Enter finishes, Backspace undoes, Esc cancels", (int)draftFlowPts.size(), onHead ? "on head" : "in air");
					outStatus = msg;
					SafeFormat(debug.click, "flow point %d added", (int)draftFlowPts.size());
					return true;
				}
				if (!creating || !surface.IsValid())
				{
					SafeFormat(debug.click, creating ? "rejected - no head surface" : "ignored - not creating a parting");
					return false;
				}
				Vec3 hitPos{ 0.0f, 0.0f, 0.0f };
				Vec3 hitNormal{ 0.0f, 0.0f, 1.0f };
				if (!surface.RayPick(rayOrig, rayDir, OUT hitPos, OUT hitNormal))
				{
					outStatus = "Click on the scalp above eye and ear level";
					SafeFormat(debug.click, "rejected - off the head");
					return true;
				}
				if (!surface.IsPartingPoint(hitPos))
				{
					outStatus = "Parting points must be above eye and ear level";
					SafeFormat(debug.click, "rejected - below limit");
					return true;
				}

				if (!hasFirstPoint)
				{
					firstPoint = hitPos;
					hasFirstPoint = true;
					hasCursor = true;
					cursorPos = hitPos;
					cursorValid = true;
					outStatus = "Parting start set: click end point above eye and ear level (Esc cancels)";
					SafeFormat(debug.click, "start point set");
					return true;
				}

				if (Length(hitPos - firstPoint) < PARTING_MIN_ENDPOINTS_DIST)
				{
					outStatus = "End point is too close to the start point";
					SafeFormat(debug.click, "rejected - too close (%.2f cm)", (double)(Length(hitPos - firstPoint) * 100.0f));
					return true;
				}

				HairParting part;
				part.id = nextPartingId++;
				if (previewCached && SameVec(previewStart, firstPoint) && SameVec(previewEnd, hitPos))
				{
					part.controlPts = previewControlPts;
					part.controlNormals = previewControlNormals;
					part.curvePts = previewCurvePts;
					part.curveNormals = previewNormals;
					part.curveTangents = previewTangents;
				}
				else
				{
					part.controlPts.resize((size_t)PARTING_CONTROL_COUNT);
				part.controlNormals.resize((size_t)PARTING_CONTROL_COUNT);
					for (int32 k = 0; k < PARTING_CONTROL_COUNT; k++)
					{
						float t = (float)k / (float)(PARTING_CONTROL_COUNT - 1);
						Vec3 pt = firstPoint + (hitPos - firstPoint) * t;
						Vec3 n{ 0.0f, 0.0f, 1.0f };
						surface.ProjectToScalp(pt, OUT n);
						if (k == 0) pt = firstPoint;
						else if (k == PARTING_CONTROL_COUNT - 1)
						{
							pt = hitPos;
							n = hitNormal;
						}
						part.controlPts[(size_t)k] = pt;
						part.controlNormals[(size_t)k] = n;
					}
					BuildCurveFromControls(part.controlPts, surface, OUT part.curvePts, OUT part.curveNormals, OUT part.curveTangents);
				}
				part.sides[0].seed = (int32)((part.id * 17u) % 999u) + 1;
				part.sides[1].seed = (int32)((part.id * 31u + 7u) % 999u) + 1;
				part.sideDirty[0] = part.sideDirty[1] = true;

				partings.push_back(std::move(part));
				selectedIndex = (int32)partings.size() - 1;
				creating = false;
				hasFirstPoint = false;
				hasCursor = false;
				cursorValid = false;
				previewCurvePts.clear();

				char msg[128];
				SafeFormat(msg, "Parting %u curve added: drag vertices, then press Generate for cards", partings[(size_t)selectedIndex].id);
				outStatus = msg;
				SafeFormat(debug.click, "stored parting %u", partings[(size_t)selectedIndex].id);
				return true;
			}

			bool BeginVertexDrag(Vec2i cursor, cr_vec3 eyePos, cr_vec3 camForward, const Matrix4x4& worldToScreen, Vec2i screenSpan, const IHairHeadSurface& surface) override
			{
				hoverCache.valid = false;
				if (creating || drawingFlow || !surface.IsValid()) return false;
				int32 fSide = -1;
				int32 fIdx = -1;
				float fDistSq = 0.0f;
				FindClosestFlowVertex(cursor, worldToScreen, screenSpan, OUT fSide, OUT fIdx, OUT fDistSq);
				if (fSide >= 0 && fIdx >= 0 && selectedIndex >= 0 && (size_t)selectedIndex < partings.size())
				{
					const HairParting& part = partings[(size_t)selectedIndex];
					if ((size_t)fIdx < part.flowControlPts[fSide].size())
					{
						draggedFlowSide = fSide;
						draggedFlowVertex = fIdx;
						hoveredFlowSide = fSide;
						hoveredFlowVertex = fIdx;
						flowDragPlanePt = part.flowControlPts[fSide][(size_t)fIdx];
						flowDragPlaneNormal = NormalizeOr(camForward, Vec3{ 0.0f, 1.0f, 0.0f });
						draggedVertex = -1;
						dragRejection = 0;
						return true;
					}
				}
				int32 idx = FindClosestVertex(cursor, eyePos, worldToScreen, screenSpan);
				if (idx < 0) return false;
				draggedVertex = idx;
				dragRejection = 0;
				hoveredVertex = idx;
				draggedFlowSide = -1;
				draggedFlowVertex = -1;
				return true;
			}

			void DragVertexAt(Vec2i cursor, cr_vec3 rayOrig, cr_vec3 rayDir, cr_vec3 camForward, const IHairHeadSurface& surface, OUT HString& outStatus) override
			{
				if (hoverCache.valid && hoverCache.dragging &&
					hoverCache.cursor.x == cursor.x && hoverCache.cursor.y == cursor.y &&
					SameVec(hoverCache.eye, rayOrig) && SameVec(hoverCache.dir, rayDir))
				{
					debug.hoverSkipped = true;
					return;
				}
				hoverCache.valid = false;
				debug.previewMs = -1.0f;
				DragVertex(rayOrig, rayDir, camForward, surface, OUT outStatus);
				hoverCache.valid = true;
				hoverCache.dragging = true;
				hoverCache.cursor = cursor;
				hoverCache.eye = rayOrig;
				hoverCache.dir = rayDir;
				SafeFormat(hoverCache.spot, "%s", debug.spot);
			}

			void DragVertex(cr_vec3 rayOrig, cr_vec3 rayDir, cr_vec3 camForward, const IHairHeadSurface& surface, OUT HString& outStatus) override
			{
				if (selectedIndex < 0 || (size_t)selectedIndex >= partings.size() || !surface.IsValid()) return;
				HairParting& part = partings[(size_t)selectedIndex];

				if (draggedFlowSide >= 0 && draggedFlowSide <= 1 && draggedFlowVertex >= 0)
				{
					auto& pts = part.flowControlPts[draggedFlowSide];
					if ((size_t)draggedFlowVertex >= pts.size()) return;
					if (draggedFlowVertex == 0)
					{
						Vec3 pt{ 0.0f, 0.0f, 0.0f };
						float u = part.flowRootU[draggedFlowSide];
						if (FindClosestPartingCurvePoint(part, rayOrig, rayDir, OUT pt, OUT u))
						{
							pts[0] = pt;
							part.flowRootU[draggedFlowSide] = u;
							part.sideDirty[draggedFlowSide] = true;
							PartingTimerScope curveTimer(&debug.previewMs);
							BuildFlowCurveFromControls(pts, OUT part.flowCurvePts[draggedFlowSide]);
							SafeFormat(debug.spot, "dragging flow start on parting curve");
						}
						return;
					}
					Vec3 pt{ 0.0f, 0.0f, 0.0f };
					Vec3 hitNormal{ 0.0f, 0.0f, 1.0f };
					bool onHead = surface.RayPick(rayOrig, rayDir, OUT pt, OUT hitNormal);
					if (!onHead)
					{
						Vec3 planeN = NormalizeOr(camForward, flowDragPlaneNormal);
						if (!IntersectCameraPlane(rayOrig, rayDir, flowDragPlanePt, planeN, OUT pt)) return;
					}
					pts[(size_t)draggedFlowVertex] = pt;
					part.sideDirty[draggedFlowSide] = true;
					PartingTimerScope curveTimer(&debug.previewMs);
					BuildFlowCurveFromControls(pts, OUT part.flowCurvePts[draggedFlowSide]);
					SafeFormat(debug.spot, onHead ? "dragging flow point on head" : "dragging flow point in camera plane");
					return;
				}

				if (draggedVertex < 0) return;
				if ((size_t)draggedVertex >= part.controlPts.size()) return;

				Vec3 hitPos{ 0.0f, 0.0f, 0.0f };
				Vec3 hitNormal{ 0.0f, 0.0f, 1.0f };
				if (!surface.RayPick(rayOrig, rayDir, OUT hitPos, OUT hitNormal))
				{
					dragRejection = 2;
					debug.hasSpot = false;
					debug.hasDistance = false;
					SafeFormat(debug.spot, "rejected - off the head (drag)");
					return;
				}
				RecordSpot(hitPos, surface);
				if (!surface.IsPartingPoint(hitPos))
				{
					dragRejection = 1;
					outStatus = "Parting vertices must stay above eye/ear level (nape hairline at the back)";
					return;
				}

				Vec3 prevPos = part.controlPts[(size_t)draggedVertex];
				Vec3 prevNormal = part.controlNormals[(size_t)draggedVertex];
				dragRejection = 0;
				part.controlPts[(size_t)draggedVertex] = hitPos;
				part.controlNormals[(size_t)draggedVertex] = hitNormal;
				if (part.mirrored)
				{
					mirrorPlane = MakeMirrorPlane(surface);
					std::vector<Vec3> newCurve, newNormals, newTangents;
					BuildCurveFromControls(part.controlPts, surface, OUT newCurve, OUT newNormals, OUT newTangents);
					if (SideOfMirrorPlane(mirrorPlane, newCurve, part.controlPts) != part.mirrorSide)
					{
						part.controlPts[(size_t)draggedVertex] = prevPos;
						part.controlNormals[(size_t)draggedVertex] = prevNormal;
						dragRejection = 3;
						outStatus = "A mirrored parting must stay entirely on its own side of the head's centre line";
						return;
					}
				}
				part.sideDirty[0] = part.sideDirty[1] = true;
				PartingTimerScope curveTimer(&debug.previewMs);
				BuildCurveFromControls(part.controlPts, surface, OUT part.curvePts, OUT part.curveNormals, OUT part.curveTangents);
				for (int32 s = 0; s < 2; s++)
				{
					if (part.flowControlPts[s].size() >= 2)
					{
						part.flowControlPts[s][0] = SamplePartingCurveAt(part, part.flowRootU[s]);
						BuildFlowCurveFromControls(part.flowControlPts[s], OUT part.flowCurvePts[s]);
					}
				}
			}

			void EndVertexDrag() override
			{
				hoverCache.valid = false;
				if (draggedFlowSide >= 0 && draggedFlowVertex >= 0)
				{
					if (selectedIndex >= 0 && (size_t)selectedIndex < partings.size() && draggedFlowSide <= 1)
					{
						partings[(size_t)selectedIndex].sideDirty[draggedFlowSide] = true;
					}
					draggedFlowSide = -1;
					draggedFlowVertex = -1;
					return;
				}
				if (draggedVertex < 0) return;
				draggedVertex = -1;
				if (selectedIndex >= 0 && (size_t)selectedIndex < partings.size())
				{
					partings[(size_t)selectedIndex].sideDirty[0] = true;
					partings[(size_t)selectedIndex].sideDirty[1] = true;
				}
			}

			bool IsDraggingVertex() const override
			{
				return draggedVertex >= 0 || draggedFlowVertex >= 0;
			}

			bool GenerateSelectedSide(int32 side, const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings) override
			{
				if (selectedIndex < 0 || (size_t)selectedIndex >= partings.size()) return false;
				const size_t i = (size_t)selectedIndex;
				HairParting& part = partings[i];
				int32 sideIdx = side == 1 ? 1 : 0;
				mirrorPlane = MakeMirrorPlane(surface);
				try
				{
					BuildSideMesh(part, (int32)i, sideIdx, surface, textures, cardSettings);
				}
				catch (IException& ex)
				{
					SafeFormat(part.sideError[sideIdx], "failed - %.80s", ex.Message());
					throw;
				}
				catch (const std::exception& ex)
				{
					SafeFormat(part.sideError[sideIdx], "failed - %.80s", ex.what());
					throw;
				}
				part.sideDirty[sideIdx] = false;
				part.sideGenerated[sideIdx] = part.sideHasMesh[sideIdx];
				return true;
			}

			void ToggleSelectedMirror(const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings, OUT HString& outStatus) override
			{
				if (selectedIndex < 0 || (size_t)selectedIndex >= partings.size())
				{
					outStatus = "Select a parting before pressing Mirror";
					return;
				}
				HairParting& part = partings[(size_t)selectedIndex];
				if (part.mirrored)
				{
					part.mirrored = false;
					part.mirrorSide = 0;
					ReleaseMirrorMesh(part, 0);
					ReleaseMirrorMesh(part, 1);
					outStatus = "Parting mirror off";
					return;
				}
				mirrorPlane = MakeMirrorPlane(surface);
				int32 side = SideOfMirrorPlane(mirrorPlane, part.curvePts, part.controlPts);
				if (side == 0)
				{
					outStatus = "Mirror needs the parting curve entirely on the left or the right of the head's centre line";
					return;
				}
				part.mirrored = true;
				part.mirrorSide = side;
				for (int32 sIdx = 0; sIdx < 2; sIdx++)
				{
					BuildMirrorMesh(part, sIdx, textures, cardSettings);
				}
				outStatus = "Parting mirrored to the opposite side of the head";
			}

			bool ToggleSelectedHidden(OUT HString& outStatus) override
			{
				if (selectedIndex < 0 || (size_t)selectedIndex >= partings.size())
				{
					outStatus = "Select a parting before pressing Show";
					return false;
				}
				HairParting& part = partings[(size_t)selectedIndex];
				part.hidden = !part.hidden;
				outStatus = part.hidden ? "Parting cards hidden (still saved and baked)" : "Parting cards shown";
				return true;
			}

			bool ClearSelectedSide(int32 side) override
			{
				if (selectedIndex < 0 || (size_t)selectedIndex >= partings.size()) return false;
				HairParting& part = partings[(size_t)selectedIndex];
				int32 sideIdx = side == 1 ? 1 : 0;
				ReleaseSideMesh(part, sideIdx);
				part.sideError[sideIdx][0] = 0;
				part.sideGenerated[sideIdx] = false;
				part.sideDirty[sideIdx] = false;
				return true;
			}

			void RefreshTextures(IHairCardTextures& textures) override
			{
				auto& mb = platform.graphics.meshes;
				for (auto& part : partings)
				{
					for (int32 sideIdx = 0; sideIdx < 2; ++sideIdx)
					{
						if (!part.sideHasMesh[sideIdx]) continue;
						ID_SYS_MESH meshId;
						AABB meshBounds{};
						if (part.mirrorHasMesh[sideIdx] && part.mirrorMeshName[sideIdx].length() > 0)
						{
							ApplyMeshSections(part.mirrorMeshName[sideIdx].c_str(), part.mirrorTriCount[sideIdx], textures);
						}
						if (!mb.TryGetByName(part.sideMeshName[sideIdx].c_str(), OUT meshId, OUT meshBounds)) continue;
						RAL::RALMeshSection section{};
						section.firstVertex = 0;
						section.vertexCount = (uint32)((part.sideTriCount[sideIdx] - part.mirrorTriCount[sideIdx]) * 3);
						section.colour = textures.ColourTexture();
						section.hairPalette = textures.PaletteTexture();
						section.normal = textures.NormalTexture();
						section.srmf = textures.SrmfTexture();
						section.hairTangent = textures.TangentTexture();
						section.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cns.clip.hair.scales.ps");
						section.isTwoSided = true;
						section.isAlphaClipped = true;
						section.isHidden = false;
						platform.graphics.renderer.Meshes().SetMeshSections(meshId, &section, 1);
					}
				}
			}

			void AppendSceneEntities(ISceneBuilder& sb) const override
			{
				for (const auto& part : partings)
				{
					for (int32 s = 0; s < 2; s++)
					{
						if (part.hidden) continue;
						if (part.sideHasMesh[s] && part.sideEntityId[s])
						{
							sb.AddDynamicObject(part.sideEntityId[s]);
						}
						if (part.mirrorHasMesh[s] && part.mirrorEntityId[s])
						{
							sb.AddDynamicObject(part.mirrorEntityId[s]);
						}
					}
				}
			}

			void GetOverlay(OUT HairPartingOverlay& overlay) const override
			{
				overlay = HairPartingOverlay{};
				if (creating)
				{
					overlay.isPreview = true;
					overlay.hasCursorMarker = hasCursor;
					overlay.cursorValid = cursorValid;
					overlay.cursorPos = cursorPos;
					overlay.cursorTooClose = hasFirstPoint && cursorValid && Length(cursorPos - firstPoint) < PARTING_MIN_ENDPOINTS_DIST;
					if (hasFirstPoint)
					{
						overlay.vertexCount = 1;
						overlay.vertices[0] = firstPoint;
						if (!previewCurvePts.empty())
						{
							overlay.hasCurve = true;
							int32 n = min((int32)previewCurvePts.size(), HairPartingOverlay::MAX_CURVE_PTS);
							overlay.curveCount = n;
							for (int32 i = 0; i < n; i++) overlay.curvePts[i] = previewCurvePts[(size_t)i];
						}
					}
					return;
				}

				if (selectedIndex >= 0 && (size_t)selectedIndex < partings.size())
				{
					const HairParting& part = partings[(size_t)selectedIndex];
					if (!part.curvePts.empty())
					{
						overlay.hasCurve = true;
						int32 n = min((int32)part.curvePts.size(), HairPartingOverlay::MAX_CURVE_PTS);
						overlay.curveCount = n;
						for (int32 i = 0; i < n; i++) overlay.curvePts[i] = part.curvePts[(size_t)i];
					}
					int32 vc = min((int32)part.controlPts.size(), HairPartingOverlay::MAX_VERTICES);
					overlay.vertexCount = vc;
					for (int32 i = 0; i < vc; i++) overlay.vertices[i] = part.controlPts[(size_t)i];
					overlay.selectedVertex = draggedVertex;
					overlay.hoveredVertex = hoveredVertex;
					overlay.dragRejection = draggedVertex >= 0 ? dragRejection : 0;
					overlay.selectedFlowSide = draggedFlowSide;
					overlay.selectedFlowVertex = draggedFlowVertex;
					overlay.hoveredFlowSide = hoveredFlowSide;
					overlay.hoveredFlowVertex = hoveredFlowVertex;
					for (int32 s = 0; s < 2; s++)
					{
						if (!part.flowCurvePts[s].empty())
						{
							overlay.flow[s].curvePts = part.flowCurvePts[s].data();
							overlay.flow[s].curveCount = (int32)part.flowCurvePts[s].size();
						}
						if (!part.flowControlPts[s].empty())
						{
							overlay.flow[s].vertices = part.flowControlPts[s].data();
							overlay.flow[s].vertexCount = (int32)part.flowControlPts[s].size();
						}
					}
					if (drawingFlow)
					{
						overlay.isDrawingFlow = true;
						overlay.drawingFlowSide = drawingFlowSide;
						if (!draftFlowCurvePts.empty())
						{
							overlay.draftFlow.curvePts = draftFlowCurvePts.data();
							overlay.draftFlow.curveCount = (int32)draftFlowCurvePts.size();
						}
						if (!draftFlowPts.empty())
						{
							overlay.draftFlow.vertices = draftFlowPts.data();
							overlay.draftFlow.vertexCount = (int32)draftFlowPts.size();
						}
						overlay.hasFlowPreviewPt = hasFlowPreviewPt;
						overlay.flowPreviewPt = flowPreviewPt;
						overlay.flowPreviewOnHead = flowPreviewOnHead;
					}

					if (part.mirrored && mirrorPlane.valid)
					{
						overlay.isMirrored = true;
						mirrorCurvePts.clear();
						for (const Vec3& p : part.curvePts) mirrorCurvePts.push_back(ReflectPointAcross(mirrorPlane, p));
						mirrorControlPts.clear();
						for (const Vec3& p : part.controlPts) mirrorControlPts.push_back(ReflectPointAcross(mirrorPlane, p));
						overlay.mirrorCurveCount = min((int32)mirrorCurvePts.size(), HairPartingOverlay::MAX_CURVE_PTS);
						for (int32 i = 0; i < overlay.mirrorCurveCount; i++) overlay.mirrorCurvePts[i] = mirrorCurvePts[(size_t)i];
						overlay.mirrorVertexCount = min((int32)mirrorControlPts.size(), HairPartingOverlay::MAX_VERTICES);
						for (int32 i = 0; i < overlay.mirrorVertexCount; i++) overlay.mirrorVertices[i] = mirrorControlPts[(size_t)i];
						for (int32 s = 0; s < 2; s++)
						{
							mirrorFlowCurvePts[s].clear();
							for (const Vec3& p : part.flowCurvePts[s]) mirrorFlowCurvePts[s].push_back(ReflectPointAcross(mirrorPlane, p));
							mirrorFlowControlPts[s].clear();
							for (const Vec3& p : part.flowControlPts[s]) mirrorFlowControlPts[s].push_back(ReflectPointAcross(mirrorPlane, p));
							if (!mirrorFlowCurvePts[s].empty())
							{
								overlay.mirrorFlow[s].curvePts = mirrorFlowCurvePts[s].data();
								overlay.mirrorFlow[s].curveCount = (int32)mirrorFlowCurvePts[s].size();
							}
							if (!mirrorFlowControlPts[s].empty())
							{
								overlay.mirrorFlow[s].vertices = mirrorFlowControlPts[s].data();
								overlay.mirrorFlow[s].vertexCount = (int32)mirrorFlowControlPts[s].size();
							}
						}
						if (drawingFlow)
						{
							mirrorDraftCurvePts.clear();
							for (const Vec3& p : draftFlowCurvePts) mirrorDraftCurvePts.push_back(ReflectPointAcross(mirrorPlane, p));
							mirrorDraftPts.clear();
							for (const Vec3& p : draftFlowPts) mirrorDraftPts.push_back(ReflectPointAcross(mirrorPlane, p));
							if (!mirrorDraftCurvePts.empty())
							{
								overlay.mirrorDraftFlow.curvePts = mirrorDraftCurvePts.data();
								overlay.mirrorDraftFlow.curveCount = (int32)mirrorDraftCurvePts.size();
							}
							if (!mirrorDraftPts.empty())
							{
								overlay.mirrorDraftFlow.vertices = mirrorDraftPts.data();
								overlay.mirrorDraftFlow.vertexCount = (int32)mirrorDraftPts.size();
							}
						}
					}

					const int32 count = (int32)part.curvePts.size();
					if (count >= 2 && part.curveNormals.size() >= (size_t)count && part.curveTangents.size() >= (size_t)count)
					{
						overlay.sideCombCount = HairPartingOverlay::SIDE_COMB_PTS;
						for (int32 k = 0; k < HairPartingOverlay::SIDE_COMB_PTS; ++k)
						{
							const float u = (float)k / (float)(HairPartingOverlay::SIDE_COMB_PTS - 1);
							const float fIdx = u * (float)(count - 1);
							const int32 i0 = clamp((int32)floorf(fIdx), 0, count - 1);
							const int32 i1 = min(i0 + 1, count - 1);
							const float frac = fIdx - (float)i0;
							const Vec3 baseN = NormalizeOr(part.curveNormals[(size_t)i0] + (part.curveNormals[(size_t)i1] - part.curveNormals[(size_t)i0]) * frac, Vec3{ 0.0f, 0.0f, 1.0f });
							const Vec3 baseT = NormalizeOr(part.curveTangents[(size_t)i0] + (part.curveTangents[(size_t)i1] - part.curveTangents[(size_t)i0]) * frac, Vec3{ 1.0f, 0.0f, 0.0f });
							overlay.sideCombBase[k] = part.curvePts[(size_t)i0] + (part.curvePts[(size_t)i1] - part.curvePts[(size_t)i0]) * frac;
							overlay.sideCombDir[k] = PartingSideDirection(baseN, baseT, 0);
							overlay.sideCombDirRight[k] = PartingSideDirection(baseN, baseT, 1);
						}
					}
				}
			}

			void AppendAllVertices(const Matrix4x4& worldToHeadLocal, const IHairHeadSurface& surface, OUT std::vector<ObjectVertex>& outVerts) const override
			{
				for (size_t i = 0; i < partings.size(); i++)
				{
					const HairParting& part = partings[i];
					for (int32 s = 0; s < 2; s++)
					{
						if (!part.sideHasMesh[s]) continue;
						std::vector<ObjectVertex> worldVerts;
						EmitPartingSideVerticesInternal(surface, part.id, part.curvePts, part.curveNormals, part.curveTangents, part.sides[s], part.flowCurvePts[s], (int32)i, s, OUT worldVerts);
						if (part.mirrored)
						{
							HairMirrorPlane plane = MakeMirrorPlane(surface);
							if (plane.valid) AppendReflectedTriangles(plane, worldVerts, 0, OUT worldVerts);
						}
						outVerts.reserve(outVerts.size() + worldVerts.size());
						for (auto v : worldVerts)
						{
							v.position = TransformPosition(worldToHeadLocal, v.position);
							v.normal = NormalizeOr(TransformDirection(worldToHeadLocal, v.normal), Vec3{ 0.0f, 0.0f, 1.0f });
							outVerts.push_back(v);
						}
					}
				}
			}

			void ExportRecords(const Matrix4x4& worldToHeadLocal, OUT std::vector<HairStylePartingRecord>& outRecords) const override
			{
				outRecords.clear();
				for (const auto& part : partings)
				{
					HairStylePartingRecord rec{};
					for (const auto& p : part.controlPts)
					{
						rec.controlPts.push_back(TransformPosition(worldToHeadLocal, p));
					}
					for (int32 s = 0; s < 2; s++)
					{
						rec.sides[s] = part.sides[s];
						rec.sideGenerated[s] = part.sideGenerated[s];
						rec.flowRootU[s] = part.flowRootU[s];
						for (const auto& fp : part.flowControlPts[s])
						{
							rec.flowControlPts[s].push_back(TransformPosition(worldToHeadLocal, fp));
						}
					}
					rec.mirrored = part.mirrored;
					outRecords.push_back(std::move(rec));
				}
			}

			void ImportRecords(
				const std::vector<HairStylePartingRecord>& records,
				const Matrix4x4& headLocalToWorld,
				const IHairHeadSurface& surface,
				IHairCardTextures& textures,
				const HairCardSettings& cardSettings) override
			{
				Clear();
				mirrorPlane = MakeMirrorPlane(surface);
				for (size_t i = 0; i < records.size(); i++)
				{
					const auto& rec = records[i];
					if (rec.controlPts.size() < 2) continue;
					HairParting part;
					part.id = nextPartingId++;
					part.controlPts.resize(rec.controlPts.size());
					part.controlNormals.resize(rec.controlPts.size());
					for (size_t k = 0; k < rec.controlPts.size(); k++)
					{
						Vec3 wp = TransformPosition(headLocalToWorld, rec.controlPts[k]);
						Vec3 wn{ 0.0f, 0.0f, 1.0f };
						if (surface.IsValid()) surface.ProjectToScalp(wp, OUT wn);
						part.controlPts[k] = wp;
						part.controlNormals[k] = wn;
					}
					BuildCurveFromControls(part.controlPts, surface, OUT part.curvePts, OUT part.curveNormals, OUT part.curveTangents);
					for (int32 s = 0; s < 2; s++)
					{
						part.sides[s] = ClampSideSettings(rec.sides[s]);
						part.flowRootU[s] = clamp(rec.flowRootU[s], 0.0f, 1.0f);
						part.flowControlPts[s].clear();
						for (const auto& fp : rec.flowControlPts[s])
						{
							part.flowControlPts[s].push_back(TransformPosition(headLocalToWorld, fp));
						}
						if (part.flowControlPts[s].size() >= 2)
						{
							part.flowControlPts[s][0] = SamplePartingCurveAt(part, part.flowRootU[s]);
							BuildFlowCurveFromControls(part.flowControlPts[s], OUT part.flowCurvePts[s]);
						}
						part.sideDirty[s] = true;
						part.sideGenerated[s] = false;
					}
					if (rec.mirrored)
					{
						int32 side = SideOfMirrorPlane(mirrorPlane, part.curvePts, part.controlPts);
						if (side != 0)
						{
							part.mirrored = true;
							part.mirrorSide = side;
						}
					}
					partings.push_back(std::move(part));
					for (int32 s = 0; s < 2; s++)
					{
						if (rec.sideGenerated[s])
						{
							BuildSideMesh(partings.back(), (int32)(partings.size() - 1), s, surface, textures, cardSettings);
						}
					}
				}
				if (!partings.empty()) selectedIndex = 0;
			}

			HairPartingDebug& Debug() override { return debug; }

			void FillTelemetry(OUT HairCardTelemetry& telemetry) const override
			{
				telemetry.partingDebug = debug;
				telemetry.partingCardsState = 0;
				telemetry.selectedPartingMirrored = false;
				telemetry.selectedPartingHidden = false;
				for (int32 i = 0; i < HairCardTelemetry::MAX_PARTING_NAMES; i++) telemetry.partingMirrored[i] = false;
				for (int32 i = 0; i < HairCardTelemetry::MAX_PARTING_NAMES; i++) telemetry.partingHidden[i] = false;
				if (selectedIndex >= 0 && (size_t)selectedIndex < partings.size())
				{
					const HairParting& part = partings[(size_t)selectedIndex];
					telemetry.selectedPartingMirrored = part.mirrored;
					telemetry.selectedPartingHidden = part.hidden;
					for (int32 s = 0; s < 2; s++)
					{
						telemetry.sideCardsState[s] = !part.sideGenerated[s] ? 1 : part.sideDirty[s] ? 2 : 3;
					}
					telemetry.partingCardsState = (telemetry.sideCardsState[0] == 2 || telemetry.sideCardsState[1] == 2) ? 2 : (telemetry.sideCardsState[0] == 3 || telemetry.sideCardsState[1] == 3) ? 3 : 1;
					char* m = telemetry.partingDebug.mesh;
					auto sideWord = [&](int32 s) -> cstr
					{
						if (part.sideError[s][0]) return part.sideError[s];
						if (!part.sideGenerated[s]) return "no cards";
						if (part.sideDirty[s]) return "stale";
						return "generated";
					};
					SafeFormat(m, sizeof(telemetry.partingDebug.mesh), "#%u L %s (%d) R %s (%d)", part.id, sideWord(0), part.sideCardCount[0], sideWord(1), part.sideCardCount[1]);
				}
				else
				{
					SafeFormat(telemetry.partingDebug.mesh, "no parting selected");
				}
				telemetry.isCreatingParting = creating;
				telemetry.partingPickStep = !creating ? 0 : (hasFirstPoint ? 2 : 1);
				telemetry.isDrawingFlow = drawingFlow;
				telemetry.drawingFlowSide = drawingFlowSide;
				telemetry.drawingFlowPointCount = (int32)draftFlowPts.size();
				telemetry.sideFlowPointCount[0] = 0;
				telemetry.sideFlowPointCount[1] = 0;
				telemetry.partingCount = (int32)partings.size();
				telemetry.selectedPartingIndex = selectedIndex;
				int32 listed = min((int32)partings.size(), HairCardTelemetry::MAX_PARTING_NAMES);
				for (int32 i = 0; i < listed; i++)
				{
					telemetry.partingIds[i] = partings[(size_t)i].id;
					telemetry.partingMirrored[i] = partings[(size_t)i].mirrored;
					telemetry.partingHidden[i] = partings[(size_t)i].hidden;
				}
				if (selectedIndex >= 0 && (size_t)selectedIndex < partings.size())
				{
					const HairParting& part = partings[(size_t)selectedIndex];
					telemetry.sides[0] = part.sides[0];
					telemetry.sides[1] = part.sides[1];
					telemetry.sideFlowPointCount[0] = (int32)part.flowControlPts[0].size();
					telemetry.sideFlowPointCount[1] = (int32)part.flowControlPts[1].size();
					telemetry.activePartingCards = part.sideCardCount[0] + part.sideCardCount[1];
					telemetry.activePartingTriangles = part.sideTriCount[0] + part.sideTriCount[1];
				}
				else
				{
					telemetry.sides[0] = HairPartingSideSettings{};
					telemetry.sides[1] = HairPartingSideSettings{};
					telemetry.activePartingCards = 0;
					telemetry.activePartingTriangles = 0;
				}
			}
		};
	}

	void EmitHairPartingSideVertices(
		const IHairHeadSurface& surface,
		const HairStylePartingRecord& partRec,
		int32 partingOrder,
		int32 sideIdx,
		const HairMirrorPlane* mirrorPlane,
		OUT std::vector<Graphics::ObjectVertex>& outVerts)
	{
		if (partRec.controlPts.size() < 2 || !surface.IsValid()) return;
		std::vector<Vec3> curvePts, curveNormals, curveTangents;
		BuildCurveFromControls(partRec.controlPts, surface, OUT curvePts, OUT curveNormals, OUT curveTangents);
		std::vector<Vec3> flowCurvePts;
		if (partRec.flowControlPts[sideIdx].size() >= 2)
		{
			BuildFlowCurveFromControls(partRec.flowControlPts[sideIdx], OUT flowCurvePts);
		}
		size_t start = outVerts.size();
		EmitPartingSideVerticesInternal(surface, (uint32)(partingOrder + 1), curvePts, curveNormals, curveTangents, partRec.sides[sideIdx], flowCurvePts, partingOrder, sideIdx, OUT outVerts);
		if (partRec.mirrored && mirrorPlane && mirrorPlane->valid)
		{
			AppendReflectedTriangles(*mirrorPlane, outVerts, start, OUT outVerts);
		}
	}

	IHairPartingSystem* CreateHairPartingSystem(Platform& platform)
	{
		return new HairPartingSystem(platform);
	}
}
