// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include "animatrix.impl.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.dolls.skinning.h>
#include <rococo.dolls.ik.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <algorithm>
#include <math.h>

// Procedural shoe soles (rococo.animatrix).
//
// Shoes are always fitted: each sole is built from the doll's own foot, per left and right foot, never from a generic shoe template.
//  - The feet are found from the leg chains of the doll file (DollSettings.leftLeg / rightLeg): the last bone of a leg chain is the foot, and its descendants are the toes.
//  - FootGeometry gathers the bind-pose vertices of the body (and of its followers) weighted mostly to that foot, in the doll's bind model space.
//  - The foot's frame comes from those vertices: forward from the heel to the toe along the doll's model forward, up the model z, lateral across.
//  - The outline is the convex hull of the foot's vertices seen from above, offset outward by a small shoe margin, so it follows this foot's own shape.
//  - The footbed is the lower envelope of the foot's vertices along its length, so the top of the sole meets the sole of this foot.
//  - A lengthwise curve (u from 0 at the heel to 1 at the toe) shapes the sole: its thickness, the toe spring that lifts the front, and a heel elevation.
//  - Rococo's rim tesselator (MPlat's IRimTesselator, compiled into the animatrix) turns the outline into the solid's caps and rim, which are then shaped by the curve.
// Each sole is rigid and follows its foot bone by the bone's skin matrix. There is no cloth or soft body physics.
// Future uppers can use the same FootGeometry, frame, outline and footbed (IShoeSoles keeps them while the soles are created).

namespace Rococo::Animatrix
{
	using namespace Rococo::Components;

	namespace
	{
		constexpr int32 FOOTBED_SAMPLES = 25;
		constexpr float SOLE_MARGIN = 0.004f;      // How far the sole stands out past the foot, metres

		float SmoothStep01(float t)
		{
			t = clamp(t, 0.0f, 1.0f);
			return t * t * (3.0f - 2.0f * t);
		}

		// The last bone named in a chain of the doll file, names separated by spaces or commas. -1 if none is in the skeleton
		int32 LastBoneOfChain(ArrayInternal<Dolls::Geometry::Bone> bones, cstr chain)
		{
			int32 last = -1;
			cstr p = chain ? chain : "";
			while (*p)
			{
				while (*p == ' ' || *p == ',' || *p == '\t') p++;
				cstr start = p;
				while (*p && *p != ' ' && *p != ',' && *p != '\t') p++;
				size_t n = (size_t)(p - start);
				if (n > 0 && n < 128)
				{
					char name[128];
					memcpy(name, start, n);
					name[n] = 0;
					for (size_t i = 0; i < bones.nElements; i++)
					{
						cstr boneName = bones.data[i].boneName;
						if (boneName && Strings::EqI(boneName, name))
						{
							last = (int32)i;
							break;
						}
					}
				}
			}
			return last;
		}

		// Marks the foot bone and its descendants (the toes). A parent always precedes its children
		void MarkFootBones(ArrayInternal<Dolls::Geometry::Bone> bones, int32 footBone, std::vector<uint8>& marks)
		{
			marks.assign(bones.nElements, 0);
			if (footBone < 0 || (size_t)footBone >= bones.nElements) return;
			marks[(size_t)footBone] = 1;
			for (size_t i = (size_t)footBone + 1; i < bones.nElements; i++)
			{
				int32 parent = bones.data[i].parentBoneId;
				if (parent >= 0 && (size_t)parent < i && marks[(size_t)parent]) marks[i] = 1;
			}
		}

		// Adds the vertices of a sub model's LOD 0 whose strongest influence is on a marked bone. followerToBody maps follower bones to body bones, or null for the body
		void AppendFootVertices(const Dolls::Geometry::ISubModel& subModel, const int32* followerToBody, const std::vector<uint8>& marks, std::vector<Vec3>& out)
		{
			if (subModel.GetLODCount() <= 0) return;
			auto& lod = subModel.Lod(0);
			auto vertices = lod.GetVertexArray();
			for (size_t i = 0; i < vertices.nElements; i++)
			{
				const auto& v = vertices.data[i];
				int32 bestBone = -1;
				int32 bestWeight = 0;
				for (int32 k = 0; k < Dolls::Geometry::Vertex::MAX_INFLUENCES; k++)
				{
					if (v.influences[k].weight > bestWeight)
					{
						bestWeight = v.influences[k].weight;
						bestBone = v.influences[k].boneId;
					}
				}
				if (bestBone < 0) continue;
				if (followerToBody)
				{
					auto followerBones = subModel.GetBoneArray();
					int32 cursor = bestBone;
					int32 resolved = -1;
					for (int32 guard = 0; cursor >= 0 && (size_t)cursor < followerBones.nElements && guard < 64; guard++)
					{
						if (followerToBody[cursor] >= 0) { resolved = followerToBody[cursor]; break; }
						int32 parent = followerBones.data[cursor].parentBoneId;
						if (parent == cursor) break;
						cursor = parent;
					}
					bestBone = resolved;
				}
				if (bestBone >= 0 && (size_t)bestBone < marks.size() && marks[(size_t)bestBone]) out.push_back(v.position);
			}
		}

		struct FootGeometry
		{
			int32 footBone = -1;
			std::vector<Vec3> points;       // Bind model space
			Vec3 forward{ 1, 0, 0 };        // Heel to toe, horizontal
			Vec3 lateral{ 0, 1, 0 };
			Vec3 up{ 0, 0, 1 };
			float heelS = 0;                // Along forward
			float toeS = 0;
			float centreT = 0;              // Along lateral
			float lowestZ = 0;              // The lowest point of the foot
			std::vector<Vec2> outline;      // Foot frame: x along forward from the heel, y along lateral from centreT, anticlockwise, with the margin
			float footbed[FOOTBED_SAMPLES] = { 0 }; // The height of the underside of the foot along its length, relative to lowestZ

			float Length() const { return toeS - heelS; }

			Vec2 ToFrame(cr_vec3 p) const
			{
				return Vec2{ Dot(p, forward) - heelS, Dot(p, lateral) - centreT };
			}

			Vec3 FromFrame(float x, float y, float z) const
			{
				return forward * (x + heelS) + lateral * (y + centreT) + up * z;
			}

			float FootbedAt(float u) const
			{
				float f = clamp(u, 0.0f, 1.0f) * (FOOTBED_SAMPLES - 1);
				int32 i = clamp((int32)f, 0, FOOTBED_SAMPLES - 2);
				return Lerp(footbed[i], footbed[i + 1], f - (float)i);
			}
		};

		// The lengthwise curve of the sole, above its underside reference
		float ToeSpring(float u, float toeRise)
		{
			// The front of the sole curves up over the front 30% of the foot
			return toeRise * SmoothStep01((u - 0.70f) / 0.30f);
		}

		float HeelLift(float u, float heelElevation)
		{
			// The heel is raised, easing down to the forefoot by 55% of the length
			return heelElevation * (1.0f - SmoothStep01(u / 0.55f));
		}

		// Builds the frame, outline and footbed of one foot from its points. False if the foot is too small to fit
		bool FitFoot(FootGeometry& foot, cr_vec3 modelForward)
		{
			if (foot.points.size() < 8) return false;
			foot.up = Vec3{ 0, 0, 1 };
			Vec3 f{ modelForward.x, modelForward.y, 0 };
			foot.forward = NormalizeOr(f, Vec3{ 1, 0, 0 });
			foot.lateral = NormalizeOr(Cross(foot.up, foot.forward), Vec3{ 0, 1, 0 });

			foot.heelS = 1.0e9f;
			foot.toeS = -1.0e9f;
			foot.lowestZ = 1.0e9f;
			float minT = 1.0e9f, maxT = -1.0e9f;
			for (auto& p : foot.points)
			{
				float s = Dot(p, foot.forward);
				float t = Dot(p, foot.lateral);
				foot.heelS = min(foot.heelS, s);
				foot.toeS = max(foot.toeS, s);
				foot.lowestZ = min(foot.lowestZ, p.z);
				minT = min(minT, t);
				maxT = max(maxT, t);
			}
			foot.centreT = 0.5f * (minT + maxT);
			float length = foot.Length();
			if (length < 0.05f || maxT - minT < 0.01f) return false;

			// The outline: the silhouette of this foot seen from above, as the furthest point from the middle of the footprint in each of OUTLINE_DIRECTIONS directions, so the arch and the waist of the foot are kept
			std::vector<Vec2> flat;
			flat.reserve(foot.points.size());
			Vec2 middle{ 0, 0 };
			for (auto& p : foot.points)
			{
				flat.push_back(foot.ToFrame(p));
				middle = middle + flat.back();
			}
			middle = middle * (1.0f / (float)flat.size());
			constexpr int32 OUTLINE_DIRECTIONS = 64;
			float radius[OUTLINE_DIRECTIONS];
			for (int32 i = 0; i < OUTLINE_DIRECTIONS; i++) radius[i] = -1.0f;
			constexpr float TWO_PI = 6.2831853f;
			for (auto& q : flat)
			{
				Vec2 d = q - middle;
				float r = Length(d);
				if (r < 1.0e-5f) continue;
				float a = atan2f(d.y, d.x);
				if (a < 0) a += TWO_PI;
				int32 bin = clamp((int32)(a / TWO_PI * OUTLINE_DIRECTIONS), 0, OUTLINE_DIRECTIONS - 1);
				radius[bin] = max(radius[bin], r);
			}
			for (int32 i = 0; i < OUTLINE_DIRECTIONS; i++)
			{
				if (radius[i] >= 0) continue;
				for (int32 k = 1; k < OUTLINE_DIRECTIONS; k++)
				{
					float a = radius[(i + k) % OUTLINE_DIRECTIONS];
					if (a >= 0) { radius[i] = a; break; }
				}
			}
			// Smooth the radii a little, without pulling the outline inside the foot
			float smooth[OUTLINE_DIRECTIONS];
			for (int32 i = 0; i < OUTLINE_DIRECTIONS; i++)
			{
				float a = radius[(i + OUTLINE_DIRECTIONS - 1) % OUTLINE_DIRECTIONS];
				float c = radius[(i + 1) % OUTLINE_DIRECTIONS];
				smooth[i] = max(radius[i], 0.25f * a + 0.5f * radius[i] + 0.25f * c);
			}
			foot.outline.clear();
			for (int32 i = 0; i < OUTLINE_DIRECTIONS; i++)
			{
				if (smooth[i] < 0) return false;
				float a = TWO_PI * ((float)i + 0.5f) / OUTLINE_DIRECTIONS;
				float r = smooth[i] + SOLE_MARGIN;
				foot.outline.push_back(Vec2{ middle.x + r * cosf(a), middle.y + r * sinf(a) });
			}

			// The footbed: the lowest point of the foot in each slice along its length, relative to the lowest point
			float sliceMin[FOOTBED_SAMPLES];
			for (int32 i = 0; i < FOOTBED_SAMPLES; i++) sliceMin[i] = 1.0e9f;
			for (auto& p : foot.points)
			{
				float u = (Dot(p, foot.forward) - foot.heelS) / length;
				int32 i = clamp((int32)(u * (FOOTBED_SAMPLES - 1) + 0.5f), 0, FOOTBED_SAMPLES - 1);
				sliceMin[i] = min(sliceMin[i], p.z - foot.lowestZ);
			}
			for (int32 i = 0; i < FOOTBED_SAMPLES; i++)
			{
				if (sliceMin[i] < 1.0e8f) continue;
				// Fill an empty slice from its neighbours
				int32 a = i, b = i;
				while (a > 0 && sliceMin[a] >= 1.0e8f) a--;
				while (b < FOOTBED_SAMPLES - 1 && sliceMin[b] >= 1.0e8f) b++;
				float va = sliceMin[a] < 1.0e8f ? sliceMin[a] : 0.0f;
				float vb = sliceMin[b] < 1.0e8f ? sliceMin[b] : va;
				sliceMin[i] = b > a ? Lerp(va, vb, (float)(i - a) / (float)(b - a)) : va;
			}
			// Smooth, and keep it from dipping under the neighbouring underside
			for (int32 i = 0; i < FOOTBED_SAMPLES; i++)
			{
				float a = sliceMin[max(i - 1, 0)];
				float b = sliceMin[i];
				float c = sliceMin[min(i + 1, FOOTBED_SAMPLES - 1)];
				foot.footbed[i] = 0.25f * a + 0.5f * b + 0.25f * c;
			}
			// A few more smoothing passes, so the top of the sole follows the underside of the foot as one smooth curve from heel to toe
			for (int32 pass = 0; pass < 3; pass++)
			{
				float sm[FOOTBED_SAMPLES];
				for (int32 i = 0; i < FOOTBED_SAMPLES; i++)
				{
					float a = foot.footbed[max(i - 1, 0)], c = foot.footbed[min(i + 1, FOOTBED_SAMPLES - 1)];
					sm[i] = 0.25f * a + 0.5f * foot.footbed[i] + 0.25f * c;
				}
				for (int32 i = 0; i < FOOTBED_SAMPLES; i++) foot.footbed[i] = sm[i];
			}
			return true;
		}
	}

	class ShoeSoles final : public IShoeSoles
	{
		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;
		HString meshName;
		SolesGuiSettings settings;
		FootGeometry feet[2];
		float lift = 0;

		// The bind-pose sole mesh, one triangle corner per entry, in bind model space
		std::vector<Vec3> bindCorners;
		std::vector<Vec3> bindNormals;
		std::vector<Vec2> cornerUVs;
		std::vector<int32> cornerFoot;   // 0 left, 1 right, per corner
		std::vector<uint8> cornerUpper;  // 1 for the upper, 0 for the sole, per corner
		std::vector<uint8> cornerGroup;  // Surface group for smooth normals, per corner
		std::vector<float> cornerGloss;  // Per corner
		std::vector<uint8> hiddenFootTriangles;
		std::vector<Vec3> posedCorners;
		std::vector<Vec3> posedNormals;

		// Skinning of each corner, SHOE_INFLUENCES bones per corner. The soles and the lower and front of the uppers are bound to their foot bone alone;
		// the back of the upper, around the heel and the back of the collar, takes on the bone blend of the nearby heel and ankle skin, so it moves with the
		// back of the foot when the ankle bends instead of letting the heel and Achilles push through the rigid heel counter
		static constexpr int32 SHOE_INFLUENCES = 4;
		std::vector<int32> cornerBones;
		std::vector<float> cornerWeights;

		bool IsCreated() const override { return entityId && hasMesh; }
		Components::ROID EntityId() const override { return IsCreated() ? entityId : Components::ROID(); }
		float LiftHeight() const override { return IsCreated() ? lift : 0.0f; }

		// Builds one sole from the fitted foot, through the rim tesselator
		bool BuildSole(Graphics::IRimTesselator& rim, int32 side)
		{
			const FootGeometry& foot = feet[side];
			float length = foot.Length();
			if (length <= 0 || foot.outline.size() < 3) return false;

			rim.Clear();
			rim.ResetExtrusion();
			for (auto& q : foot.outline) rim.AddPoint(q);
			rim.CloseLoop();
			int32 n = rim.Extrude(0.0f, 1.0f, true, true, true);
			if (n <= 0) return false;

			// The outline with the margin reaches from about -margin to length + margin
			float x0 = -SOLE_MARGIN;
			float span = length + 2.0f * SOLE_MARGIN;

			struct Shaped { Vec3 p; Vec2 uv; };
			auto shape = [&](const Graphics::ObjectVertex& v) -> Shaped
			{
				Shaped s;
				float x = v.position.x;
				float y = v.position.y;
				float u = clamp((x - x0) / span, 0.0f, 1.0f);
				float bed = foot.lowestZ + foot.FootbedAt(u);
				float spring = ToeSpring(u, settings.toeRise);
				float heel = HeelLift(u, settings.heelElevation);
				float top = bed + heel + spring;
				float bottom = foot.lowestZ - settings.soleHeight + spring;
				// The heel elevation thickens the heel under the raised footbed, so the bottom stays on the ground
				float z = v.position.z > 0.5f ? top : bottom;
				s.p = foot.FromFrame(x, y, z);
				s.uv = v.uv;
				return s;
			};

			size_t first = bindCorners.size();
			for (int32 t = 0; t < n; t++)
			{
				Graphics::VertexTriangle tri;
				rim.GetExtrudedTriangle(t, OUT tri);
				const Graphics::ObjectVertex* vs[3] = { &tri.a, &tri.b, &tri.c };
				Shaped s[3];
				for (int32 k = 0; k < 3; k++) s[k] = shape(*vs[k]);
				Vec3 faceNormal = NormalizeOr(Cross(s[1].p - s[0].p, s[2].p - s[0].p), Vec3{ 0, 0, 1 });
				// The rim's winding has Cross(b - a, c - a) against the outward normals, so the outward normal is the negated cross
				faceNormal = -faceNormal;
				for (int32 k = 0; k < 3; k++)
				{
					bindCorners.push_back(s[k].p);
					bindNormals.push_back(faceNormal);
					cornerUVs.push_back(s[k].uv);
					cornerFoot.push_back(side);
					cornerUpper.push_back(0);
					cornerGroup.push_back(SOLE_GROUP);
				}
			}
			UNUSED(first);
			return bindCorners.size() > first;
		}


		// ---- Shoe uppers: an arch loft over each fitted foot, anchored on the sole's top rim ----

		static constexpr int32 UPPER_RINGS = 29;   // Lengthwise rings, u from 0 at the heel to 1 at the toe
		static constexpr int32 UPPER_STEPS = 17;   // Arch steps across, s from 0 at one sole rim to 1 at the other
		static constexpr float UPPER_CLEARANCE = 0.003f;
		static constexpr float UPPER_THICKNESS = 0.002f;
		static constexpr float OPEN_TOE_CUT = 0.80f;
		static constexpr uint8 SOLE_GROUP = 0, UPPER_OUTER = 1, UPPER_INNER = 2, UPPER_RIM = 3;
		static constexpr float SOLE_GLOSS = 0.06f;        // Matte sole and its sides
		static constexpr float UPPER_SIDE_GLOSS = 0.12f;   // Matte sides of the upper, lining and rim caps
		static constexpr float UPPER_TOP_GLOSS = 0.58f;    // Smooth, partially reflective top of the upper

		struct UpperGrid
		{
			Vec3 outer[UPPER_RINGS][UPPER_STEPS];
			Vec3 inner[UPPER_RINGS][UPPER_STEPS];
			float soleTop[UPPER_RINGS] = { 0 };
			float x[UPPER_RINGS] = { 0 };
			bool cell[UPPER_RINGS - 1][UPPER_STEPS - 1] = { { false } }; // Cells the upper covers for the style
		};

		float SoleTopZ(const FootGeometry& foot, float u) const
		{
			return foot.lowestZ + foot.FootbedAt(u) + HeelLift(u, settings.heelElevation) + ToeSpring(u, settings.toeRise);
		}

		// The y range of the sole outline at x, in the foot frame. False if the line misses the outline
		static bool OutlineSpan(const FootGeometry& foot, float x, float& yLow, float& yHigh)
		{
			bool found = false;
			size_t n = foot.outline.size();
			for (size_t i = 0; i < n; i++)
			{
				const Vec2& a = foot.outline[i];
				const Vec2& b = foot.outline[(i + 1) % n];
				if ((a.x <= x && b.x > x) || (b.x <= x && a.x > x))
				{
					float t = (x - a.x) / (b.x - a.x);
					float y = a.y + (b.y - a.y) * t;
					if (!found) { yLow = yHigh = y; found = true; }
					else { yLow = min(yLow, y); yHigh = max(yHigh, y); }
				}
			}
			return found && yHigh - yLow > 1.0e-4f;
		}

		void BuildUpperGrid(const FootGeometry& foot, UpperGrid& g) const
		{
			float length = foot.Length();
			float minX = 1.0e9f, maxX = -1.0e9f;
			for (auto& q : foot.outline) { minX = min(minX, q.x); maxX = max(maxX, q.x); }

			// The upper envelope of the foot in each ring: the highest foot vertex near the ring, above the sole top
			float peak[UPPER_RINGS];
			for (int32 i = 0; i < UPPER_RINGS; i++)
			{
				float u = (float)i / (float)(UPPER_RINGS - 1);
				float x = Lerp(minX + 0.0015f, maxX - 0.0015f, u);
				g.x[i] = x;
				float uf = clamp(x / max(length, 0.01f), 0.0f, 1.0f);
				g.soleTop[i] = SoleTopZ(foot, uf);
				peak[i] = -1.0e9f;
			}
			float window = (maxX - minX) / (float)(UPPER_RINGS - 1) * 1.1f;
			for (auto& p : foot.points)
			{
				Vec2 f = foot.ToFrame(p);
				for (int32 i = 0; i < UPPER_RINGS; i++)
				{
					if (fabsf(f.x - g.x[i]) <= window) peak[i] = max(peak[i], p.z);
				}
			}
			for (int32 i = 0; i < UPPER_RINGS; i++)
			{
				if (peak[i] < -1.0e8f) peak[i] = g.soleTop[i] + 0.01f;
			}
			// Smooth along the length, keeping the envelope above the foot (a taut last, no toe valleys)
			for (int32 pass = 0; pass < 3; pass++)
			{
				float sm[UPPER_RINGS];
				for (int32 i = 0; i < UPPER_RINGS; i++)
				{
					float a = peak[max(i - 1, 0)], c = peak[min(i + 1, UPPER_RINGS - 1)];
					sm[i] = max(peak[i], 0.25f * a + 0.5f * peak[i] + 0.25f * c);
				}
				for (int32 i = 0; i < UPPER_RINGS; i++) peak[i] = sm[i];
			}
			// Close the heel and toe: the dome comes down to the sole rim at both ends
			for (int32 i = 0; i < UPPER_RINGS; i++)
			{
				float u = (float)i / (float)(UPPER_RINGS - 1);
				float close = SmoothStep01(u / 0.08f) * SmoothStep01((1.0f - u) / 0.10f);
				peak[i] = g.soleTop[i] + (peak[i] + UPPER_CLEARANCE - g.soleTop[i]) * close;
				peak[i] = max(peak[i], g.soleTop[i]);
			}

			for (int32 i = 0; i < UPPER_RINGS; i++)
			{
				float yLow = -0.03f, yHigh = 0.03f;
				if (!OutlineSpan(foot, g.x[i], yLow, yHigh))
				{
					// Ends: use the nearest ring inside
					for (int32 k = 1; k < UPPER_RINGS && !OutlineSpan(foot, g.x[i] + (i == 0 ? 1.0f : -1.0f) * 0.002f * (float)k, yLow, yHigh); k++) {}
				}
				for (int32 j = 0; j < UPPER_STEPS; j++)
				{
					float s = (float)j / (float)(UPPER_STEPS - 1);
					float y = Lerp(yLow, yHigh, s);
					float dome = sqrtf(max(0.0f, 1.0f - (2.0f * s - 1.0f) * (2.0f * s - 1.0f))); // Rounded shoe-last arch: a half ellipse across, not a flat topped curve
					float z = g.soleTop[i] + (peak[i] - g.soleTop[i]) * dome;
					g.outer[i][j] = foot.FromFrame(g.x[i], y, z);
				}
			}

			// Inner lining: offset inward along the surface normal by the thickness
			for (int32 i = 0; i < UPPER_RINGS; i++)
			{
				for (int32 j = 0; j < UPPER_STEPS; j++)
				{
					Vec3 du = g.outer[min(i + 1, UPPER_RINGS - 1)][j] - g.outer[max(i - 1, 0)][j];
					Vec3 ds = g.outer[i][min(j + 1, UPPER_STEPS - 1)] - g.outer[i][max(j - 1, 0)];
					Vec3 n = NormalizeOr(Cross(du, ds), foot.up);
					if (Dot(n, foot.up) < 0) n = -n;
					// At the rim the surface is steep, so keep the offset from dropping below the sole top
					Vec3 q = g.outer[i][j] - n * UPPER_THICKNESS;
					g.inner[i][j] = q;
				}
			}
		}

		void AddUpperTriangle(const Vec3& a, const Vec3& b, const Vec3& c, int32 side, uint8 group)
		{
			Vec3 n = NormalizeOr(Cross(b - a, c - a), Vec3{ 0, 0, 1 });
			bindCorners.push_back(a); bindCorners.push_back(b); bindCorners.push_back(c);
			for (int32 k = 0; k < 3; k++) { bindNormals.push_back(n); cornerFoot.push_back(side); cornerUpper.push_back(1); cornerGroup.push_back(group); }
			cornerUVs.push_back(Vec2{ 0, 0 }); cornerUVs.push_back(Vec2{ 1, 0 }); cornerUVs.push_back(Vec2{ 0, 1 });
		}

		void AddUpperQuad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, int32 side, uint8 group)
		{
			AddUpperTriangle(a, b, c, side, group);
			AddUpperTriangle(a, c, d, side, group);
		}

		// ---- Smooth upper edges: the grid cells are clipped along analytic curves in (u, s), so collar, strap and toe edges are smooth polylines ----

		// A point of the upper surface in parameter space, with its position and grid indices
		struct UpperParam
		{
			float u = 0;
			float s = 0;
		};

		// The signed field of the collar opening: negative inside the opening. A U that is open toward the heel (u small), with a rounded throat toward the toe
		static float CollarField(float u, float s, float collarHeight)
		{
			float grow = clamp((collarHeight - 0.055f) / 0.065f, -1.0f, 1.0f);
			float halfWidth = 0.26f + 0.05f * grow;
			float throat = 0.46f + 0.05f * grow;
			// An oval over the ankle and instep: negative inside the opening
			float back = 0.10f - 0.02f * grow;
			float cu = 0.5f * (back + throat), ru = 0.5f * (throat - back);
			float du = (u - cu) / ru, ds = (s - 0.5f) / halfWidth;
			return du * du + ds * ds - 1.0f;
		}

		// How far inside its style's covering the point is: negative outside. The covering boundary is where this is 0
		float CoverField(float u, float s) const
		{
			switch (settings.upperStyle)
			{
			case EShoeUpperStyle::Shoe:
				return CollarField(u, s, settings.collarHeight);
			case EShoeUpperStyle::OpenToe:
				return min(CollarField(u, s, settings.collarHeight), OPEN_TOE_CUT - u);
			case EShoeUpperStyle::Sandal:
			{
				float fore = min(u - 0.58f, 0.78f - u);
				float back = min(u - 0.12f, 0.24f - u);
				return max(fore, back);
			}
			default:
				return -1.0f;
			}
		}

		// The surface point at (u, s), on the outer or the inner lining, by bilinear interpolation of the grid
		Vec3 SurfaceAt(const UpperGrid& g, float u, float s, bool inner) const
		{
			float fi = clamp(u, 0.0f, 1.0f) * (UPPER_RINGS - 1);
			float fj = clamp(s, 0.0f, 1.0f) * (UPPER_STEPS - 1);
			int32 i = clamp((int32)fi, 0, UPPER_RINGS - 2);
			int32 j = clamp((int32)fj, 0, UPPER_STEPS - 2);
			float a = fi - (float)i, b = fj - (float)j;
			const Vec3(&p)[UPPER_RINGS][UPPER_STEPS] = inner ? g.inner : g.outer;
			return Lerp(Lerp(p[i][j], p[i + 1][j], a), Lerp(p[i][j + 1], p[i + 1][j + 1], a), b);
		}

		struct ClipVertex
		{
			UpperParam p;
			float f = 0;
			bool cut = false;   // On the covering boundary, where a rim cap is needed
		};

		// Clips a convex polygon to the covered side (f >= 0). New vertices on the boundary are marked cut
		static int32 ClipCovered(const ClipVertex* in, int32 n, ClipVertex* out)
		{
			int32 m = 0;
			for (int32 k = 0; k < n; k++)
			{
				const ClipVertex& a = in[k];
				const ClipVertex& b = in[(k + 1) % n];
				bool aIn = a.f >= 0, bIn = b.f >= 0;
				if (aIn) out[m++] = a;
				if (aIn != bIn)
				{
					float t = a.f / (a.f - b.f);
					ClipVertex c;
					c.p.u = Lerp(a.p.u, b.p.u, t);
					c.p.s = Lerp(a.p.s, b.p.s, t);
					c.f = 0;
					c.cut = true;
					out[m++] = c;
				}
			}
			return m;
		}

		static bool SameParam(const UpperParam& a, const UpperParam& b)
		{
			return fabsf(a.u - b.u) < 1.0e-6f && fabsf(a.s - b.s) < 1.0e-6f;
		}

		// Emits the covered part of one grid cell [u0,u1] x [s0,s1]: outer and inner surfaces, and rim caps where the covering ends inside the cell or at the grid border
		void EmitUpperCell(const UpperGrid& g, int32 i, int32 j, int32 side)
		{
			float u0 = (float)i / (UPPER_RINGS - 1), u1 = (float)(i + 1) / (UPPER_RINGS - 1);
			float s0 = (float)j / (UPPER_STEPS - 1), s1 = (float)(j + 1) / (UPPER_STEPS - 1);
			// The cell as two triangles, so a curved boundary is followed by short straight cuts inside each
			UpperParam corners[4] = { { u0, s0 }, { u1, s0 }, { u1, s1 }, { u0, s1 } };
			const int32 tris[2][3] = { { 0, 1, 2 }, { 0, 2, 3 } };
			for (int32 t = 0; t < 2; t++)
			{
				ClipVertex in[3];
				for (int32 k = 0; k < 3; k++)
				{
					in[k].p = corners[tris[t][k]];
					in[k].f = CoverField(in[k].p.u, in[k].p.s);
					in[k].cut = in[k].f == 0.0f;
				}
				// Refine the cut where the boundary curves: split edges whose middle is covered differently from the straight interpolation
				ClipVertex poly[8];
				int32 np = 0;
				for (int32 k = 0; k < 3; k++)
				{
					poly[np++] = in[k];
					const ClipVertex& a = in[k];
					const ClipVertex& b = in[(k + 1) % 3];
					ClipVertex mid;
					mid.p.u = 0.5f * (a.p.u + b.p.u);
					mid.p.s = 0.5f * (a.p.s + b.p.s);
					mid.f = CoverField(mid.p.u, mid.p.s);
					if ((a.f >= 0) != (b.f >= 0)) poly[np++] = mid;
				}
				ClipVertex clipped[16];
				int32 nc = ClipCovered(poly, np, clipped);
				if (nc < 3) continue;

				for (int32 k = 1; k + 1 < nc; k++)
				{
					Vec3 a = SurfaceAt(g, clipped[0].p.u, clipped[0].p.s, false);
					Vec3 b = SurfaceAt(g, clipped[k].p.u, clipped[k].p.s, false);
					Vec3 c = SurfaceAt(g, clipped[k + 1].p.u, clipped[k + 1].p.s, false);
					if (LengthSq(Cross(b - a, c - a)) > 1.0e-14f) AddUpperTriangle(a, b, c, side, UPPER_OUTER);
					a = SurfaceAt(g, clipped[0].p.u, clipped[0].p.s, true);
					b = SurfaceAt(g, clipped[k].p.u, clipped[k].p.s, true);
					c = SurfaceAt(g, clipped[k + 1].p.u, clipped[k + 1].p.s, true);
					if (LengthSq(Cross(b - a, c - a)) > 1.0e-14f) AddUpperTriangle(a, c, b, side, UPPER_INNER);
				}

				// Rim caps: along cut edges, and along edges on the grid border (the sole rim at s = 0 and 1, the heel and toe ends at u = 0 and 1)
				for (int32 k = 0; k < nc; k++)
				{
					const ClipVertex& a = clipped[k];
					const ClipVertex& b = clipped[(k + 1) % nc];
					if (SameParam(a.p, b.p)) continue;
					bool cut = a.cut && b.cut;
					bool border = (fabsf(a.p.s - s0) < 1.0e-6f && fabsf(b.p.s - s0) < 1.0e-6f && j == 0)
						|| (fabsf(a.p.s - s1) < 1.0e-6f && fabsf(b.p.s - s1) < 1.0e-6f && j == UPPER_STEPS - 2)
						|| (fabsf(a.p.u - u0) < 1.0e-6f && fabsf(b.p.u - u0) < 1.0e-6f && i == 0)
						|| (fabsf(a.p.u - u1) < 1.0e-6f && fabsf(b.p.u - u1) < 1.0e-6f && i == UPPER_RINGS - 2);
					if (cut && IsCollarEdge(a.p, b.p)) collarSegments.push_back(CollarSegment{ a.p, b.p });
					if (!cut && !border) continue;
					Vec3 oa = SurfaceAt(g, a.p.u, a.p.s, false), ob = SurfaceAt(g, b.p.u, b.p.s, false);
					Vec3 ia = SurfaceAt(g, a.p.u, a.p.s, true), ib = SurfaceAt(g, b.p.u, b.p.s, true);
					AddUpperQuad(oa, ob, ib, ia, side, UPPER_RIM);
				}
			}
		}

		void BuildUpper(int32 side)
		{
			const FootGeometry& foot = feet[side];
			if (settings.upperStyle == EShoeUpperStyle::None || foot.outline.size() < 3) return;
			UpperGrid g;
			BuildUpperGrid(foot, g);
			collarSegments.clear();
			for (int32 i = 0; i < UPPER_RINGS - 1; i++)
			{
				for (int32 j = 0; j < UPPER_STEPS - 1; j++) EmitUpperCell(g, i, j, side);
			}
			BuildCollarBead(g, side);
		}

		// Moves the shoe back on the foot by FOOT_FORWARD, keeping the toe where it was: the outline is shifted back by FOOT_FORWARD and stretched
		// forward so its toe end stays put, so the heel and the collar gain FOOT_FORWARD of room behind and beside the ankle while the toe keeps its margin
		static constexpr float FOOT_FORWARD = 0.003f;
		static void ShiftOutlineBackKeepingToe(FootGeometry& foot)
		{
			if (foot.outline.size() < 3) return;
			float minX = 1.0e9f, maxX = -1.0e9f;
			for (auto& q : foot.outline) { minX = min(minX, q.x); maxX = max(maxX, q.x); }
			float span = maxX - minX;
			if (span < 0.01f) return;
			float newMin = minX - FOOT_FORWARD;
			for (auto& q : foot.outline) q.x = newMin + (q.x - minX) * (maxX - newMin) / span;
		}

		// Smooth vertex normals within each surface group (sole, outer upper, inner lining, rim caps), area weighted, so the leather dome shades as a smooth
		// curved last while the rim cap edges stay crisp. Then the gloss: matte sole and sides, a smooth partially reflective top of the upper
		void FinishNormalsAndGloss()
		{
			size_t n = bindCorners.size();
			float soleGloss = clamp(settings.soleGloss, 0.0f, 1.0f);
			float upperTop = clamp(settings.upperGloss, 0.0f, 1.0f);
			float upperSide = upperTop * (UPPER_SIDE_GLOSS / UPPER_TOP_GLOSS);
			cornerGloss.assign(n, soleGloss);
			if (n == 0) return;
			struct Key { int64 x, y, z; int32 group; int32 foot; };
			std::vector<Vec3> sum(n, Vec3{ 0, 0, 0 });
			auto keyOf = [&](size_t c) -> Key
			{
				const Vec3& p = bindCorners[c];
				return Key{ (int64)floorf(p.x * 20000.0f + 0.5f), (int64)floorf(p.y * 20000.0f + 0.5f), (int64)floorf(p.z * 20000.0f + 0.5f), (int32)cornerGroup[c], cornerFoot[c] };
			};
			auto less = [](const Key& a, const Key& b)
			{
				if (a.group != b.group) return a.group < b.group;
				if (a.foot != b.foot) return a.foot < b.foot;
				if (a.x != b.x) return a.x < b.x;
				if (a.y != b.y) return a.y < b.y;
				return a.z < b.z;
			};
			std::vector<Key> keys(n);
			std::vector<Vec3> faceN(n, Vec3{ 0, 0, 1 });
			for (size_t t = 0; t + 2 < n; t += 3)
			{
				Vec3 fn = Cross(bindCorners[t + 1] - bindCorners[t], bindCorners[t + 2] - bindCorners[t]); // Area weighted
				for (size_t k = 0; k < 3; k++) faceN[t + k] = fn;
			}
			// Sole corners: split the group into top, side wall and bottom, so the sole's edges stay crisp while each face shades smoothly.
			// The side wall and bottom are oriented outward and downward, whatever the rim's winding
			std::vector<uint8> solePart(n, 0);
			for (size_t tri = 0; tri + 2 < n; tri += 3)
			{
				if (cornerGroup[tri] != SOLE_GROUP) continue;
				Vec3 fn = NormalizeOr(faceN[tri], Vec3{ 0, 0, 1 });
				uint8 part = fn.z > 0.6f ? 1 : fn.z < -0.6f ? 2 : 3;
				for (size_t k = 0; k < 3; k++) solePart[tri + k] = part;
			}
			for (size_t tri = 0; tri + 2 < n; tri += 3)
			{
				if (cornerGroup[tri] != SOLE_GROUP) continue;
				Vec3 fn = faceN[tri];
				bool flip = false;
				if (solePart[tri] == 2) flip = fn.z > 0;
				else if (solePart[tri] == 3)
				{
					const FootGeometry& f = feet[cornerFoot[tri] == 1 ? 1 : 0];
					Vec3 centre = (bindCorners[tri] + bindCorners[tri + 1] + bindCorners[tri + 2]) * (1.0f / 3.0f);
					Vec2 q = f.ToFrame(centre);
					Vec3 outward = centre - f.FromFrame(q.x, 0.0f, centre.z);
					if (Dot(outward, outward) < 1.0e-8f)
					{
						Vec2 mid{ 0.5f * f.Length(), 0 };
						outward = centre - f.FromFrame(mid.x, 0.0f, centre.z);
					}
					flip = Dot(fn, outward) < 0;
				}
				if (flip) for (size_t k = 0; k < 3; k++) faceN[tri + k] = -faceN[tri + k];
			}
			for (size_t c = 0; c < n; c++) { keys[c] = keyOf(c); if (cornerGroup[c] == SOLE_GROUP) keys[c].group = 10 + solePart[c]; }
			std::vector<size_t> order(n);
			for (size_t c = 0; c < n; c++) order[c] = c;
			std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return less(keys[a], keys[b]); });
			for (size_t a = 0; a < n;)
			{
				size_t b = a + 1;
				Vec3 acc = faceN[order[a]];
				while (b < n && !less(keys[order[a]], keys[order[b]]) && !less(keys[order[b]], keys[order[a]])) { acc = acc + faceN[order[b]]; b++; }
				for (size_t k = a; k < b; k++)
				{
					size_t c = order[k];
					bindNormals[c] = NormalizeOr(acc, bindNormals[c]);
				}
				a = b;
			}
			// The outer upper faces outward: its top faces up. Flip the group if its winding faces inward
			float outerZ = 0;
			for (size_t c = 0; c < n; c++) if (cornerGroup[c] == UPPER_OUTER) outerZ += bindNormals[c].z;
			if (outerZ < 0) for (size_t c = 0; c < n; c++) if (cornerGroup[c] == UPPER_OUTER) bindNormals[c] = -bindNormals[c];
			for (size_t c = 0; c < n; c++)
			{
				if (cornerGroup[c] == UPPER_OUTER)
				{
					float up = SmoothStep01((bindNormals[c].z - 0.35f) / 0.5f);
					cornerGloss[c] = Lerp(upperSide, upperTop, up);
				}
				else if (cornerGroup[c] != SOLE_GROUP) cornerGloss[c] = upperSide;
			}
		}

		// Only the gloss, from the finished normals and the current settings, when the gloss sliders move
		void UpdateGloss()
		{
			size_t n = bindCorners.size();
			float soleGloss = clamp(settings.soleGloss, 0.0f, 1.0f);
			float upperTop = clamp(settings.upperGloss, 0.0f, 1.0f);
			float upperSide = upperTop * (UPPER_SIDE_GLOSS / UPPER_TOP_GLOSS);
			cornerGloss.assign(n, soleGloss);
			for (size_t c = 0; c < n; c++)
			{
				if (cornerGroup[c] == UPPER_OUTER)
				{
					float up = SmoothStep01((bindNormals[c].z - 0.35f) / 0.5f);
					cornerGloss[c] = Lerp(upperSide, upperTop, up);
				}
				else if (cornerGroup[c] != SOLE_GROUP) cornerGloss[c] = upperSide;
			}
		}

		// Rococo draws clockwise triangles as front faces, so a front face has Cross(b - a, c - a) against its outward normal, as the rim tesselator winds its
		// outward faces. Wind every triangle that way against its finished normal, so the first pass is the visible front face and carries +normal, and the
		// reversed second pass is the back face with -normal. Done once, when the mesh is created
		void OrientWindingToNormals()
		{
			size_t n = bindCorners.size();
			for (size_t t = 0; t + 2 < n; t += 3)
			{
				Vec3 fn = Cross(bindCorners[t + 1] - bindCorners[t], bindCorners[t + 2] - bindCorners[t]);
				Vec3 outward = bindNormals[t] + bindNormals[t + 1] + bindNormals[t + 2];
				if (Dot(fn, outward) > 0)
				{
					std::swap(bindCorners[t + 1], bindCorners[t + 2]);
					std::swap(bindNormals[t + 1], bindNormals[t + 2]);
					std::swap(cornerUVs[t + 1], cornerUVs[t + 2]);
					std::swap(cornerFoot[t + 1], cornerFoot[t + 2]);
					std::swap(cornerUpper[t + 1], cornerUpper[t + 2]);
					std::swap(cornerGroup[t + 1], cornerGroup[t + 2]);
					std::swap(cornerGloss[t + 1], cornerGloss[t + 2]);
					if (beadCentres.size() > t + 2) std::swap(beadCentres[t + 1], beadCentres[t + 2]);
				}
			}
		}
		// How much a corner of the upper follows the skin of the heel and ankle rather than the foot bone alone: 0 at the sole and the lower upper, rising with
		// height above the sole top, and only toward the back of the foot, fading out toward the middle of the foot
		float HeelSkinBlend(const FootGeometry& foot, cr_vec3 p) const
		{
			Vec2 f = foot.ToFrame(p);
			float length = max(foot.Length(), 0.01f);
			float u = f.x / length;
			float back = 1.0f - SmoothStep01((u - 0.14f) / 0.24f);
			if (back <= 0.0f) return 0.0f;
			float h = p.z - SoleTopZ(foot, clamp(u, 0.0f, 1.0f));
			float top = max(0.02f, 0.75f * settings.collarHeight);
			float height = SmoothStep01((h - 0.008f) / max(0.005f, top - 0.008f));
			return back * height;
		}

		// Gives every corner its skinning bones, after the winding is final. Body vertices are in the same bind model space as the bind corners
		void ComputeCornerSkinning(const Dolls::Geometry::ISubModel& subModel)
		{
			size_t n = bindCorners.size();
			cornerBones.assign(n * SHOE_INFLUENCES, 0);
			cornerWeights.assign(n * SHOE_INFLUENCES, 0.0f);
			auto bones = subModel.GetBoneArray();
			int32 boneCount = (int32)bones.nElements;
			for (size_t c = 0; c < n; c++)
			{
				int32 footBone = feet[cornerFoot[c] == 1 ? 1 : 0].footBone;
				cornerBones[c * SHOE_INFLUENCES] = max(footBone, 0);
				cornerWeights[c * SHOE_INFLUENCES] = 1.0f;
			}
			if (subModel.GetLODCount() <= 0 || boneCount <= 0) return;
			auto vertices = subModel.Lod(0).GetVertexArray();
			if (vertices.nElements == 0) return;

			std::vector<float> accum((size_t)boneCount, 0.0f);
			std::vector<int32> touched;
			constexpr int32 NEAREST = 4;
			// Body vertices within reach of each foot, gathered once
			std::vector<int32> nearFoot[2];
			for (size_t v = 0; v < vertices.nElements; v++)
			{
				Vec3 q = vertices.data[v].position;
				for (int32 side = 0; side < 2; side++)
				{
					const FootGeometry& foot = feet[side];
					if (foot.footBone < 0 || foot.outline.size() < 3) continue;
					Vec2 f = foot.ToFrame(q);
					if (f.x < -0.06f || f.x > foot.Length() + 0.06f || fabsf(f.y) > 0.12f) continue;
					if (q.z > foot.lowestZ + 0.25f) continue;
					nearFoot[side].push_back((int32)v);
				}
			}
			for (size_t c = 0; c < n; c++)
			{
				if (cornerUpper[c] == 0) continue;
				const FootGeometry& foot = feet[cornerFoot[c] == 1 ? 1 : 0];
				if (foot.footBone < 0 || foot.footBone >= boneCount || foot.outline.size() < 3) continue;
				float blend = HeelSkinBlend(foot, bindCorners[c]);
				if (blend <= 0.0f) continue;

				// The nearest body vertices of this side of the doll, within reach of this foot
				float bestD[NEAREST] = { 1.0e30f, 1.0e30f, 1.0e30f, 1.0e30f };
				int32 bestV[NEAREST] = { -1, -1, -1, -1 };
				for (int32 v : nearFoot[cornerFoot[c] == 1 ? 1 : 0])
				{
					Vec3 q = vertices.data[v].position;
					float d = LengthSq(q - bindCorners[c]);
					for (int32 k = 0; k < NEAREST; k++)
					{
						if (d < bestD[k])
						{
							for (int32 m = NEAREST - 1; m > k; m--) { bestD[m] = bestD[m - 1]; bestV[m] = bestV[m - 1]; }
							bestD[k] = d;
							bestV[k] = v;
							break;
						}
					}
				}
				if (bestV[0] < 0) continue;

				touched.clear();
				float total = 0.0f;
				for (int32 k = 0; k < NEAREST; k++)
				{
					if (bestV[k] < 0) continue;
					float closeness = 1.0f / (sqrtf(bestD[k]) + 0.002f);
					const auto& bv = vertices.data[bestV[k]];
					float sum = 0.0f;
					for (int32 m = 0; m < Dolls::Geometry::Vertex::MAX_INFLUENCES; m++) if (bv.influences[m].weight > 0) sum += (float)bv.influences[m].weight;
					if (sum <= 0.0f) continue;
					for (int32 m = 0; m < Dolls::Geometry::Vertex::MAX_INFLUENCES; m++)
					{
						int32 b = bv.influences[m].boneId;
						if (bv.influences[m].weight <= 0 || b < 0 || b >= boneCount) continue;
						if (accum[(size_t)b] == 0.0f) touched.push_back(b);
						float w = closeness * (float)bv.influences[m].weight / sum;
						accum[(size_t)b] += w;
						total += w;
					}
				}
				if (total <= 0.0f)
				{
					for (int32 b : touched) accum[(size_t)b] = 0.0f;
					continue;
				}

				// Blend from the foot bone alone toward the skin's blend
				for (int32 b : touched) accum[(size_t)b] *= blend / total;
				if (accum[(size_t)foot.footBone] == 0.0f) touched.push_back(foot.footBone);
				accum[(size_t)foot.footBone] += 1.0f - blend;

				// Keep the strongest SHOE_INFLUENCES
				float kept = 0.0f;
				for (int32 k = 0; k < SHOE_INFLUENCES; k++)
				{
					int32 best = -1;
					for (int32 b : touched) if (accum[(size_t)b] > 0.0f && (best < 0 || accum[(size_t)b] > accum[(size_t)best])) best = b;
					if (best < 0) break;
					cornerBones[c * SHOE_INFLUENCES + (size_t)k] = best;
					cornerWeights[c * SHOE_INFLUENCES + (size_t)k] = accum[(size_t)best];
					kept += accum[(size_t)best];
					accum[(size_t)best] = -1.0f;
				}
				for (int32 b : touched) accum[(size_t)b] = 0.0f;
				if (kept > 0.0f)
				{
					for (int32 k = 0; k < SHOE_INFLUENCES; k++)
					{
						cornerWeights[c * SHOE_INFLUENCES + (size_t)k] = max(cornerWeights[c * SHOE_INFLUENCES + (size_t)k], 0.0f) / kept;
					}
				}
			}
		}

		// ---- Rolled collar rim: a rounded padded bead around the entry opening of the shoe ----

		struct CollarSegment
		{
			UpperParam a, b;
		};
		std::vector<CollarSegment> collarSegments;

		static constexpr float BEAD_RADIUS = 0.0032f;   // How far the rolled rim stands out past the outer surface and above the edge, metres
		static constexpr int32 BEAD_ARC = 6;            // Steps of the rounded profile from the outer flare, over the top, to the inner flare
		static constexpr uint8 UPPER_BEAD = 4;

		// True if a cut edge lies on the collar opening (not on the open-toe cut)
		bool IsCollarEdge(const UpperParam& a, const UpperParam& b) const
		{
			if (settings.upperStyle != EShoeUpperStyle::Shoe && settings.upperStyle != EShoeUpperStyle::OpenToe) return false;
			float mu = 0.5f * (a.u + b.u), ms = 0.5f * (a.s + b.s);
			return fabsf(CollarField(mu, ms, settings.collarHeight)) < 0.02f;
		}

		static bool SamePoint(const UpperParam& a, const UpperParam& b)
		{
			return fabsf(a.u - b.u) < 2.0e-5f && fabsf(a.s - b.s) < 2.0e-5f;
		}

		// Builds the rolled rim of one foot from the collar edges gathered while the upper was emitted
		void BuildCollarBead(const UpperGrid& g, int32 side)
		{
			const FootGeometry& foot = feet[side];
			size_t nSeg = collarSegments.size();
			if (nSeg < 3) return;
			std::vector<uint8> used(nSeg, 0);

			// Opening centre, for the outward direction away from the ankle
			float grow = clamp((settings.collarHeight - 0.055f) / 0.065f, -1.0f, 1.0f);
			float throat = 0.46f + 0.05f * grow;
			float back = 0.10f - 0.02f * grow;
			Vec3 centre = SurfaceAt(g, 0.5f * (back + throat), 0.5f, false);

			for (size_t start = 0; start < nSeg; start++)
			{
				if (used[start]) continue;
				// Chain segments into a loop or a run
				std::vector<UpperParam> chain;
				used[start] = 1;
				chain.push_back(collarSegments[start].a);
				chain.push_back(collarSegments[start].b);
				bool closed = false;
				for (int32 guard = 0; guard < (int32)nSeg + 1; guard++)
				{
					bool extended = false;
					for (size_t k = 0; k < nSeg; k++)
					{
						if (used[k]) continue;
						if (SamePoint(collarSegments[k].a, chain.back())) { chain.push_back(collarSegments[k].b); used[k] = 1; extended = true; break; }
						if (SamePoint(collarSegments[k].b, chain.back())) { chain.push_back(collarSegments[k].a); used[k] = 1; extended = true; break; }
					}
					if (!extended) break;
					if (chain.size() > 3 && SamePoint(chain.back(), chain.front())) { closed = true; chain.pop_back(); break; }
				}
				// Extend backwards from the start for an open run
				if (!closed)
				{
					for (int32 guard = 0; guard < (int32)nSeg + 1; guard++)
					{
						bool extended = false;
						for (size_t k = 0; k < nSeg; k++)
						{
							if (used[k]) continue;
							if (SamePoint(collarSegments[k].a, chain.front())) { chain.insert(chain.begin(), collarSegments[k].b); used[k] = 1; extended = true; break; }
							if (SamePoint(collarSegments[k].b, chain.front())) { chain.insert(chain.begin(), collarSegments[k].a); used[k] = 1; extended = true; break; }
						}
						if (!extended) break;
					}
				}
				size_t n = chain.size();
				if (n < 3) continue;

				// Profile points per ring: outer surface below the edge, outer flare, arc over the top, inner flare, inner lining below the edge
				constexpr int32 PROFILE = BEAD_ARC + 5;
				std::vector<Vec3> rings(n * PROFILE, Vec3{ 0, 0, 0 });
				std::vector<Vec3> ringCentre(n, Vec3{ 0, 0, 0 });
				for (size_t p = 0; p < n; p++)
				{
					const UpperParam& q = chain[p];
					Vec3 o = SurfaceAt(g, q.u, q.s, false);
					Vec3 in = SurfaceAt(g, q.u, q.s, true);
					Vec3 m = (o + in) * 0.5f;
					ringCentre[p] = m;

					// Tangent along the loop
					size_t prev = p > 0 ? p - 1 : (closed ? n - 1 : 0);
					size_t next = p + 1 < n ? p + 1 : (closed ? 0 : n - 1);
					Vec3 tangent = SurfaceAt(g, chain[next].u, chain[next].s, false) - SurfaceAt(g, chain[prev].u, chain[prev].s, false);
					tangent = NormalizeOr(tangent, foot.forward);

					// Over the top of the edge: world up across the tangent, or where the edge lies flat on top of the foot (the throat), away from the opening
					Vec3 up = foot.up - tangent * Dot(foot.up, tangent);
					Vec3 outward0 = o - in;
					outward0 = NormalizeOr(outward0 - tangent * Dot(outward0, tangent), foot.up);
					if (LengthSq(up) < 0.25f || fabsf(Dot(NormalizeOr(up, foot.up), outward0)) > 0.8f)
					{
						up = m - centre;
						up = up - tangent * Dot(up, tangent);
					}
					up = NormalizeOr(up, foot.up);
					if (Dot(up, foot.up) < -0.2f) up = -up;

					// Outward: from the lining to the outer surface, perpendicular to the tangent
					Vec3 outward = o - in;
					outward = outward - tangent * Dot(outward, tangent);
					outward = NormalizeOr(outward, Cross(tangent, up));
					if (Dot(outward, o - in) < 0) outward = -outward;

					float halfThick = 0.5f * Length(o - in);
					float radius = max(BEAD_RADIUS, halfThick + 0.0015f);
					float skirt = 0.0025f;

					// Outer skirt: the outer surface a little below the edge, so the bead joins the upper without a gap
					rings[p * PROFILE + 0] = m + outward * halfThick - up * skirt;
					// Outer flare, level with the edge
					rings[p * PROFILE + 1] = m + outward * radius;
					constexpr float PI = 3.14159265f;
					for (int32 k = 0; k <= BEAD_ARC; k++)
					{
						float t = PI * (float)k / (float)BEAD_ARC;
						rings[p * PROFILE + 2 + (size_t)k] = m + outward * (radius * cosf(t)) + up * (radius * sinf(t));
					}
					// Inner flare and inner skirt
					rings[p * PROFILE + BEAD_ARC + 3] = m - outward * radius;
					rings[p * PROFILE + BEAD_ARC + 4] = m - outward * halfThick - up * skirt;
				}

				size_t last = closed ? n : n - 1;
				for (size_t p = 0; p < last; p++)
				{
					size_t q = (p + 1) % n;
					for (int32 k = 0; k + 1 < PROFILE; k++)
					{
						Vec3 a = rings[p * PROFILE + (size_t)k], b = rings[q * PROFILE + (size_t)k];
						Vec3 c = rings[q * PROFILE + (size_t)k + 1], d = rings[p * PROFILE + (size_t)k + 1];
						AddBeadQuad(a, b, c, d, side, (ringCentre[p] + ringCentre[q]) * 0.5f);
					}
				}
				if (!closed)
				{
					// Cap the ends of an open run
					for (int32 end = 0; end < 2; end++)
					{
						size_t p = end == 0 ? 0 : n - 1;
						for (int32 k = 1; k + 1 < PROFILE; k++)
						{
							AddBeadTriangle(ringCentre[p], rings[p * PROFILE + (size_t)k], rings[p * PROFILE + (size_t)k + 1], side, ringCentre[p]);
						}
					}
				}
			}
			collarSegments.clear();
		}

		std::vector<Vec3> beadCentres;   // Per corner, the centre line point of the bead, for bead corners only meaningful when cornerGroup is UPPER_BEAD

		void AddBeadTriangle(const Vec3& a, const Vec3& b, const Vec3& c, int32 side, cr_vec3 centreLine)
		{
			AddUpperTriangle(a, b, c, side, UPPER_BEAD);
			beadCentres.resize(bindCorners.size(), Vec3{ 0, 0, 0 });
			for (size_t k = 0; k < 3; k++) beadCentres[bindCorners.size() - 3 + k] = centreLine;
		}

		void AddBeadQuad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, int32 side, cr_vec3 centreLine)
		{
			AddBeadTriangle(a, b, c, side, centreLine);
			AddBeadTriangle(a, c, d, side, centreLine);
		}

		// The bead's normals point away from its centre line. Run after FinishNormalsAndGloss, before OrientWindingToNormals
		void OrientBeadNormals()
		{
			size_t n = bindCorners.size();
			if (beadCentres.size() < n) beadCentres.resize(n, Vec3{ 0, 0, 0 });
			for (size_t t = 0; t + 2 < n; t += 3)
			{
				if (cornerGroup[t] != UPPER_BEAD) continue;
				Vec3 c = (bindCorners[t] + bindCorners[t + 1] + bindCorners[t + 2]) * (1.0f / 3.0f);
				Vec3 outward = c - beadCentres[t];
				Vec3 nrm = bindNormals[t] + bindNormals[t + 1] + bindNormals[t + 2];
				if (Dot(nrm, outward) < 0)
				{
					for (size_t k = 0; k < 3; k++) bindNormals[t + k] = -bindNormals[t + k];
				}
			}
		}
		bool RebuildMesh(Platform& platform)
		{
			if (bindCorners.empty() || meshName.length() == 0) return false;
			RGBAb tint(settings.colour.red, settings.colour.green, settings.colour.blue, 255);
			auto mat = Graphics::MaterialVertexData::Untextured(tint, 0.25f);
			RGBAb upperTint(settings.upperColour.red, settings.upperColour.green, settings.upperColour.blue, 255);
			auto upperMat = Graphics::MaterialVertexData::Untextured(upperTint, 0.35f);
			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(meshName.c_str()));
			const Vec3* pos = posedCorners.empty() ? bindCorners.data() : posedCorners.data();
			const Vec3* nrm = posedNormals.empty() ? bindNormals.data() : posedNormals.data();
			// Both sides, as the trousers are drawn, so the sole is seen whichever way the rim winds its triangles
			for (int32 pass = 0; pass < 2; pass++)
			{
				for (size_t i = 0; i + 2 < bindCorners.size(); i += 3)
				{
					Graphics::ObjectVertex v[3];
					const int32 order[3] = { 0, pass == 0 ? 1 : 2, pass == 0 ? 2 : 1 };
					for (int32 j = 0; j < 3; j++)
					{
						int32 k = order[j];
						v[j].position = pos[i + (size_t)k];
						v[j].normal = pass == 0 ? nrm[i + (size_t)k] : -nrm[i + (size_t)k];
						v[j].uv = cornerUVs[i + (size_t)k];
						v[j].material = cornerUpper[i + (size_t)k] ? upperMat : mat;
						v[j].material.gloss = cornerGloss[i + (size_t)k];
					}
					mb.AddTriangle(v[0], v[1], v[2]);
				}
			}
			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(meshName.c_str()), true);
			AABB bounds;
			hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
			return hasMesh;
		}

		bool Create(Platform& platform, cstr name, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount, const SolesGuiSettings& solesSettings) override
		{
			Destroy(platform);
			if (!bodyId) return false;
			meshName = HString(name);
			settings = solesSettings;
			settings.soleHeight = clamp(settings.soleHeight, 0.005f, 0.05f);
			settings.toeRise = clamp(settings.toeRise, 0.0f, 0.03f);
			settings.heelElevation = clamp(settings.heelElevation, 0.0f, 0.03f);
			settings.collarHeight = clamp(settings.collarHeight, 0.02f, 0.12f);

			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
			if (!subModel) return false;

			try
			{
				auto bones = subModel->GetBoneArray();
				float lowest = 1.0e9f;
				int32 built = 0;
				for (int32 side = 0; side < 2; side++)
				{
					FootGeometry& foot = feet[side];
					foot = FootGeometry();
					foot.footBone = LastBoneOfChain(bones, side == 0 ? doll.leftLeg.c_str() : doll.rightLeg.c_str());
					if (foot.footBone < 0) continue;
					std::vector<uint8> marks;
					MarkFootBones(bones, foot.footBone, marks);
					AppendFootVertices(*subModel, nullptr, marks, foot.points);
					for (int32 i = 0; followerIds && i < followerCount; i++)
					{
						if (i < doll.followerCount && Strings::EqI(doll.followers[i].c_str(), "Hair")) continue;
						auto followerSkel = API::ForISkeletonComponent::Get(followerIds[i]);
						auto* followerModel = followerSkel ? followerSkel->DollSubModel() : nullptr;
						if (!followerModel) continue;
						auto followerBones = followerModel->GetBoneArray();
						std::vector<int32> boneMap(followerBones.nElements, -1);
						if (!boneMap.empty()) Dolls::IK::MapBonesByName(bones, followerBones, boneMap.data(), (int32)boneMap.size());
						AppendFootVertices(*followerModel, boneMap.data(), marks, foot.points);
					}
					if (!FitFoot(foot, doll.modelForward))
					{
						foot.outline.clear();
						continue;
					}
					ShiftOutlineBackKeepingToe(foot);
					lowest = min(lowest, foot.lowestZ);
					built++;
				}
				if (built == 0) return false;

				AutoFree<Graphics::IRimTesselatorSupervisor> rim = Graphics::CreateRimTesselator();
				bindCorners.clear();
				bindNormals.clear();
				cornerUVs.clear();
				cornerFoot.clear();
				cornerUpper.clear();
				cornerGroup.clear();
				beadCentres.clear();
				collarSegments.clear();
				for (int32 side = 0; side < 2; side++)
				{
					if (feet[side].outline.size() >= 3) BuildSole(*rim, side);
				}
				for (int32 side = 0; side < 2; side++) BuildUpper(side);
				FinishNormalsAndGloss();
				OrientBeadNormals();
				OrientWindingToNormals();
				ComputeCornerSkinning(*subModel);
				ComputeHiddenFootTriangles(*subModel);
				if (bindCorners.empty()) return false;

				// The bottom of the soles rests on the floor once the doll is raised by this
				lift = settings.soleHeight - lowest;

				posedCorners.clear();
				posedNormals.clear();
				if (!RebuildMesh(platform)) return false;

				entityId = platform.world.ECS.NewROID();
				auto soleBody = API::ForIBodyComponent::Add(entityId);
				if (auto dollBody = API::ForIBodyComponent::Get(bodyId))
				{
					soleBody->SetModelMatrix(dollBody->Model());
					soleBody->SetScale(dollBody->Scale());
				}
				else
				{
					soleBody->SetModelMatrix(Matrix4x4::Identity());
					soleBody->SetScale(Vec3{ 1, 1, 1 });
				}
				soleBody->SetMeshByName(to_fstring(name));
				Update(platform, bodyId);
				return true;
			}
			catch (IException&)
			{
				Destroy(platform);
				return false;
			}
		}

		void SetAppearance(Platform& platform, const SolesGuiSettings& appearance) override
		{
			settings.colour = appearance.colour;
			settings.upperColour = appearance.upperColour;
			settings.soleGloss = appearance.soleGloss;
			settings.upperGloss = appearance.upperGloss;
			if (!IsCreated()) return;
			UpdateGloss();
			posedCorners.clear();
			posedNormals.clear();
			RebuildMesh(platform);
		}

		void Update(Platform& platform, Components::ROID bodyId) override
		{
			if (!IsCreated() || !bodyId) return;
			auto dollBody = API::ForIBodyComponent::Get(bodyId);
			auto soleBody = API::ForIBodyComponent::Get(entityId);
			if (dollBody && soleBody)
			{
				soleBody->SetModelMatrix(dollBody->Model());
				soleBody->SetScale(dollBody->Scale());
			}
			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!pose || bindCorners.empty()) return;

			Matrix4x4 skin[2] = { Matrix4x4::Identity(), Matrix4x4::Identity() };
			for (int32 side = 0; side < 2; side++)
			{
				if (feet[side].footBone >= 0 && feet[side].footBone < pose->BoneCount()) skin[side] = pose->GetSkinMatrix(feet[side].footBone);
			}
			int32 boneCount = pose->BoneCount();
			std::vector<Matrix4x4> boneSkin((size_t)max(boneCount, 0), Matrix4x4::Identity());
			for (int32 b = 0; b < boneCount; b++) boneSkin[(size_t)b] = pose->GetSkinMatrix(b);
			bool skinned = cornerBones.size() == bindCorners.size() * SHOE_INFLUENCES && cornerWeights.size() == cornerBones.size();

			// The mesh holds both sides of every triangle, in the order RebuildMesh added them
			size_t n = bindCorners.size();
			posedCorners.assign(2 * n, Vec3{ 0, 0, 0 });
			posedNormals.assign(2 * n, Vec3{ 0, 0, 1 });
			for (int32 pass = 0; pass < 2; pass++)
			{
				for (size_t tri = 0; tri + 2 < n; tri += 3)
				{
					const int32 order[3] = { 0, pass == 0 ? 1 : 2, pass == 0 ? 2 : 1 };
					for (int32 j = 0; j < 3; j++)
					{
						size_t i = tri + (size_t)order[j];
						size_t o = (size_t)pass * n + tri + (size_t)j;
						Vec3 posed{ 0, 0, 0 }, posedNormal{ 0, 0, 0 };
						bool blended = false;
						if (skinned && cornerUpper[i] != 0)
						{
							float sw = 0.0f;
							for (int32 k = 0; k < SHOE_INFLUENCES; k++)
							{
								float w = cornerWeights[i * SHOE_INFLUENCES + (size_t)k];
								int32 b = cornerBones[i * SHOE_INFLUENCES + (size_t)k];
								if (w <= 0.0f || b < 0 || b >= boneCount) continue;
								posed = posed + TransformPosition(boneSkin[(size_t)b], bindCorners[i]) * w;
								posedNormal = posedNormal + TransformDirection(boneSkin[(size_t)b], bindNormals[i]) * w;
								sw += w;
							}
							blended = sw > 0.5f;
						}
						if (!blended)
						{
							const Matrix4x4& m = skin[cornerFoot[i] == 1 ? 1 : 0];
							posed = TransformPosition(m, bindCorners[i]);
							posedNormal = TransformDirection(m, bindNormals[i]);
						}
						posedCorners[o] = posed;
						Vec3 nn = NormalizeOr(posedNormal, bindNormals[i]);
						posedNormals[o] = pass == 0 ? nn : -nn;
					}
				}
			}
			platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, posedCorners.data(), posedNormals.data(), (uint32)posedCorners.size());
		}

		// Foot triangles of the body hidden by a closed shoe: triangles weighted mostly to a foot or its toes, below the collar entrance.
		// Open-toe shoes leave the toes in front of the cutout visible. Sole only and sandals hide nothing.
		void ComputeHiddenFootTriangles(const Dolls::Geometry::ISubModel& subModel)
		{
			hiddenFootTriangles.clear();
			if (subModel.GetLODCount() <= 0) return;
			auto& lod = subModel.Lod(0);
			int32 triangleCount = 0;
			for (int32 s = 0; s < lod.GetSectionCount(); s++) triangleCount += (int32)lod.GetSection(s).GetTriangleArray().nElements;
			hiddenFootTriangles.assign((size_t)triangleCount, 0);
			if (settings.upperStyle != EShoeUpperStyle::Shoe && settings.upperStyle != EShoeUpperStyle::OpenToe) return;

			auto bones = subModel.GetBoneArray();
			std::vector<uint8> side(bones.nElements, 0); // 1 left foot, 2 right foot
			for (int32 k = 0; k < 2; k++)
			{
				if (feet[k].footBone < 0 || feet[k].outline.size() < 3) continue;
				std::vector<uint8> marks;
				MarkFootBones(bones, feet[k].footBone, marks);
				for (size_t b = 0; b < marks.size(); b++) if (marks[b]) side[b] = (uint8)(k + 1);
			}
			auto vertices = lod.GetVertexArray();
			auto vertexSide = [&](int32 v) -> int32
			{
				if (v < 0 || (size_t)v >= vertices.nElements) return 0;
				float w[3] = { 0, 0, 0 };
				for (int32 k = 0; k < Dolls::Geometry::Vertex::MAX_INFLUENCES; k++)
				{
					int32 b = vertices.data[v].influences[k].boneId;
					if (b >= 0 && (size_t)b < side.size()) w[side[b]] += (float)vertices.data[v].influences[k].weight;
				}
				if (w[1] + w[2] <= w[0]) return 0;
				return w[1] >= w[2] ? 1 : 2;
			};

			int32 index = 0;
			for (int32 s = 0; s < lod.GetSectionCount(); s++)
			{
				auto tris = lod.GetSection(s).GetTriangleArray();
				for (size_t i = 0; i < tris.nElements; i++, index++)
				{
					const auto& tri = tris.data[i];
					int32 a = vertexSide(tri.A), b = vertexSide(tri.B), c = vertexSide(tri.C);
					int32 votes[3] = { (a == 1) + (b == 1) + (c == 1), (a == 2) + (b == 2) + (c == 2), 0 };
					int32 foot = votes[0] >= 2 ? 0 : votes[1] >= 2 ? 1 : -1;
					if (foot < 0) continue;
					const FootGeometry& f = feet[foot];
					Vec3 centre = (vertices.data[tri.A].position + vertices.data[tri.B].position + vertices.data[tri.C].position) * (1.0f / 3.0f);
					float u = (Dot(centre, f.forward) - f.heelS) / max(f.Length(), 0.01f);
					if (settings.upperStyle == EShoeUpperStyle::OpenToe && u > OPEN_TOE_CUT) continue;
					float entrance = SoleTopZ(f, 0.28f) + settings.collarHeight;
					// Totally hidden below the entrance: the whole foot under the collar, and the ankle inside the collar up to its rim
					if (centre.z < entrance) hiddenFootTriangles[(size_t)index] = 1;
				}
			}
		}

		const uint8* HiddenFootTriangles(OUT int32& count) const override
		{
			count = IsCreated() ? (int32)hiddenFootTriangles.size() : 0;
			return count > 0 ? hiddenFootTriangles.data() : nullptr;
		}

		void Destroy(Platform& platform) override
		{
			if (entityId && platform.world.ECS.IsActive(entityId)) platform.world.ECS.Deprecate(entityId);
			entityId = Components::ROID();
			meshId = ID_SYS_MESH();
			hasMesh = false;
			meshName = HString();
			bindCorners.clear();
			bindNormals.clear();
			cornerUVs.clear();
			cornerFoot.clear();
			cornerUpper.clear();
			cornerGroup.clear();
			beadCentres.clear();
			collarSegments.clear();
			hiddenFootTriangles.clear();
			posedCorners.clear();
			posedNormals.clear();
			cornerBones.clear();
			cornerWeights.clear();
			lift = 0;
		}

		void Free() override { delete this; }
	};

	IShoeSoles* CreateShoeSoles()
	{
		return new ShoeSoles();
	}

	void ApplySoleLift(Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount, float lift, SoleLiftState& state)
	{
		auto body = API::ForIBodyComponent::Get(bodyId);
		if (!body)
		{
			state = SoleLiftState();
			return;
		}
		Matrix4x4 m = body->Model();
		float z = m.row2.w;
		float base = z;
		if (state.applied && fabsf(z - state.lastZ) < 1.0e-6f) base = z - state.lift;
		float newZ = base + lift;
		state.applied = true;
		state.lift = lift;
		state.lastZ = newZ;
		if (newZ == z) return;
		m.row2.w = newZ;
		body->SetModelMatrix(m);
		for (int32 i = 0; followerIds && i < followerCount; i++)
		{
			auto follower = API::ForIBodyComponent::Get(followerIds[i]);
			if (!follower) continue;
			Matrix4x4 fm = follower->Model();
			fm.row2.w += newZ - z;
			follower->SetModelMatrix(fm);
		}
	}

	void FollowDollModel(Components::ROID dollBodyId, Components::ROID garmentId)
	{
		if (!dollBodyId || !garmentId) return;
		auto dollBody = API::ForIBodyComponent::Get(dollBodyId);
		auto garment = API::ForIBodyComponent::Get(garmentId);
		if (!dollBody || !garment) return;
		garment->SetModelMatrix(dollBody->Model());
		garment->SetScale(dollBody->Scale());
	}

	void LiftWorldEntity(Components::ROID garmentId, float lift)
	{
		if (!garmentId) return;
		auto garment = API::ForIBodyComponent::Get(garmentId);
		if (!garment) return;
		garment->SetModelMatrix(Matrix4x4::Translate(Vec3{ 0, 0, lift }));
	}
}
