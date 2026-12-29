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
		};

		void EmitDrapedCardTriangles(
			const IHairHeadSurface& surface,
			cr_vec3 anchorPos,
			cr_vec3 anchorNormal,
			cr_vec3 departDir,
			const HairPartingSideSettings& side,
			float extraClearance,
			uint32 cardSeed,
			IMeshBuilder& mb,
			OUT int32& outTriCount)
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

			Vec3 p = anchorPos + rootN * (0.35f * extraClearance);
			finePos[0] = p;
			fineNorm[0] = rootN;
			bool detached = false;
			float travelled = 0.0f;

			const Vec3 axisOrigin = surface.AxisOrigin();
			const float crownZ = surface.CrownZ();
			const float widestZ = surface.WidestZ();

			for (int32 i = 1; i <= fineSteps; i++)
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
				if (k == 0) pC = anchorPos + rootN * (0.35f * extraClearance);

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
					mb.AddTriangle(a, b, e);
					mb.AddTriangle(a, e, d);
				}
			}
			outTriCount += segCount * PARTING_ACROSS_QUADS * 2;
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


			// Vertex drag state
			int32 hoveredVertex = -1;
			int32 draggedVertex = -1;
			int32 dragRejection = 0;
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

			void ReleaseSideMesh(HairParting& part, int32 sideIdx)
			{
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
						float u = (side.cardsPerLayer == 1) ? 0.5f : ((float)ci / (float)(side.cardsPerLayer - 1));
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

						float fanFrac = (side.cardsPerLayer == 1) ? 0.0f : ((u - 0.5f) * 2.0f);
						float fanRad = fanFrac * side.fanAngleDeg * (PI() / 180.0f);
						Vec3 departDir = NormalizeOr(sideDir * cosf(fanRad) + baseT * sinf(fanRad), sideDir);

						uint32 seedInput = (part.id * 73856093u)
							^ ((uint32)(sideIdx + 1) * 19349663u)
							^ ((uint32)(layer + 1) * 83492791u)
							^ ((uint32)(ci + 1) * 2654435761u)
							^ ((uint32)side.seed * 2246822519u);
						uint32 cardSeed = SplitMix32Part(seedInput);

						EmitDrapedCardTriangles(surface, anchor, anchorN, departDir, side, extraClearance, cardSeed, mb, OUT totalTris);
						totalCards++;
					}
				}
				mb.End(false, false);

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

			void HoverAt(Vec2i cursor, cr_vec3 rayOrig, cr_vec3 rayDir, const Matrix4x4& worldToScreen, Vec2i screenSpan, const IHairHeadSurface& surface) override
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
				UpdateHover(cursor, rayOrig, rayDir, worldToScreen, screenSpan, surface);
				hoverCache.valid = true;
				hoverCache.dragging = false;
				hoverCache.cursor = cursor;
				hoverCache.eye = rayOrig;
				hoverCache.dir = rayDir;
				hoverCache.matrix = worldToScreen;
				hoverCache.span = screenSpan;
				SafeFormat(hoverCache.spot, "%s", debug.spot);
			}

			void UpdateHover(Vec2i cursor, cr_vec3 rayOrig, cr_vec3 rayDir, const Matrix4x4& worldToScreen, Vec2i screenSpan, const IHairHeadSurface& surface)
			{
				debug.previewMs = -1.0f;
				previewCached = false;
				if (!surface.IsValid())
				{
					SafeFormat(debug.spot, "rejected - no head surface");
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

				if (draggedVertex < 0)
				{
					hoveredVertex = FindClosestVertex(cursor, rayOrig, worldToScreen, screenSpan);
				}
				debug.hasSpot = false;
				debug.hasDistance = false;
				SafeFormat(debug.spot, "not creating - press New to start a parting");
			}

			bool ClickAt(cr_vec3 rayOrig, cr_vec3 rayDir, const IHairHeadSurface& surface, OUT HString& outStatus) override
			{
				hoverCache.valid = false;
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

			bool BeginVertexDrag(Vec2i cursor, cr_vec3 eyePos, const Matrix4x4& worldToScreen, Vec2i screenSpan, const IHairHeadSurface& surface) override
			{
				hoverCache.valid = false;
				if (creating || !surface.IsValid()) return false;
				int32 idx = FindClosestVertex(cursor, eyePos, worldToScreen, screenSpan);
				if (idx < 0) return false;
				draggedVertex = idx;
				dragRejection = 0;
				hoveredVertex = idx;
				return true;
			}

			void DragVertexAt(Vec2i cursor, cr_vec3 rayOrig, cr_vec3 rayDir, const IHairHeadSurface& surface, OUT HString& outStatus) override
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
				DragVertex(rayOrig, rayDir, surface, OUT outStatus);
				hoverCache.valid = true;
				hoverCache.dragging = true;
				hoverCache.cursor = cursor;
				hoverCache.eye = rayOrig;
				hoverCache.dir = rayDir;
				SafeFormat(hoverCache.spot, "%s", debug.spot);
			}

			void DragVertex(cr_vec3 rayOrig, cr_vec3 rayDir, const IHairHeadSurface& surface, OUT HString& outStatus) override
			{
				if (draggedVertex < 0 || selectedIndex < 0 || (size_t)selectedIndex >= partings.size() || !surface.IsValid()) return;
				HairParting& part = partings[(size_t)selectedIndex];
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
					outStatus = "Parting vertices must stay above eye and ear level";
					return;
				}

				dragRejection = 0;
				part.controlPts[(size_t)draggedVertex] = hitPos;
				part.controlNormals[(size_t)draggedVertex] = hitNormal;
				part.sideDirty[0] = part.sideDirty[1] = true;
				PartingTimerScope curveTimer(&debug.previewMs);
				BuildCurveFromControls(part.controlPts, surface, OUT part.curvePts, OUT part.curveNormals, OUT part.curveTangents);
			}

			void EndVertexDrag() override
			{
				hoverCache.valid = false;
				if (draggedVertex < 0) return;
				draggedVertex = -1;
				if (selectedIndex >= 0 && (size_t)selectedIndex < partings.size())
				{
					partings[(size_t)selectedIndex].sideDirty[0] = partings[(size_t)selectedIndex].sideDirty[1] = true;
				}
			}

			bool IsDraggingVertex() const override
			{
				return draggedVertex >= 0;
			}

			bool GenerateSelectedSide(int32 side, const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings) override
			{
				if (selectedIndex < 0 || (size_t)selectedIndex >= partings.size()) return false;
				const size_t i = (size_t)selectedIndex;
				HairParting& part = partings[i];
				int32 sideIdx = side == 1 ? 1 : 0;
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
						if (!mb.TryGetByName(part.sideMeshName[sideIdx].c_str(), OUT meshId, OUT meshBounds)) continue;
						RAL::RALMeshSection section{};
						section.firstVertex = 0;
						section.vertexCount = (uint32)(part.sideTriCount[sideIdx] * 3);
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
						if (part.sideHasMesh[s] && part.sideEntityId[s])
						{
							sb.AddDynamicObject(part.sideEntityId[s]);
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

			HairPartingDebug& Debug() override { return debug; }

			void FillTelemetry(OUT HairCardTelemetry& telemetry) const override
			{
				telemetry.partingDebug = debug;
				telemetry.partingCardsState = 0;
				if (selectedIndex >= 0 && (size_t)selectedIndex < partings.size())
				{
					const HairParting& part = partings[(size_t)selectedIndex];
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
				telemetry.partingCount = (int32)partings.size();
				telemetry.selectedPartingIndex = selectedIndex;
				int32 listed = min((int32)partings.size(), HairCardTelemetry::MAX_PARTING_NAMES);
				for (int32 i = 0; i < listed; i++)
				{
					telemetry.partingIds[i] = partings[(size_t)i].id;
				}
				if (selectedIndex >= 0 && (size_t)selectedIndex < partings.size())
				{
					const HairParting& part = partings[(size_t)selectedIndex];
					telemetry.sides[0] = part.sides[0];
					telemetry.sides[1] = part.sides[1];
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

	IHairPartingSystem* CreateHairPartingSystem(Platform& platform)
	{
		return new HairPartingSystem(platform);
	}
}
