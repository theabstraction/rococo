// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <rococo.apparel.footwear.h>
#include <rococo.apparel.covered.h>
#include <rococo.apparel.materials.h>
#include <rococo.apparel.profile.h>
#include <rococo.mplat.h>
#include <../rococo.mplat/code-gen/Rococo.Graphics.IRimTesselator.sxh.h>
#include <rococo.renderer.types.h>
#include <rococo.strings.h>
#include <rococo.dolls.skinning.h>
#include <rococo.dolls.ik.h>
#include <vector>
#include <algorithm>
#include <unordered_set>
#include <unordered_map>
#include <math.h>
#include <float.h>
#include <string.h>

// Procedural shoe soles, shoes, sandals and boots (rococo.apparel), behind IShoeGeometry (rococo.apparel.h).
//
// Shoes are always fitted: each sole is built from the doll's own foot, per left and right foot, never from a generic shoe template.
//  - The feet are found from the leg chains of the doll file (DollApparelSource.leftLeg / rightLeg): the last bone of a leg chain is the foot, and its descendants are the toes.
//  - FootGeometry gathers the bind-pose vertices of the body (and of its appendages) weighted mostly to that foot, in the doll's bind model space.
//  - The foot's frame comes from those vertices: forward from the heel to the toe along the doll's model forward, up the model z, lateral across.
//  - The outline is the silhouette of the foot's vertices seen from above, sampled by direction and offset outward by a small shoe margin, so it follows this foot's own shape.
//  - The footbed is the lower envelope of the foot's vertices along its length, so the top of the sole meets the sole of this foot.
//  - A lengthwise curve (u from 0 at the heel to 1 at the toe) shapes the sole: its thickness, the toe spring that lifts the front, and a heel elevation.
//  - Rococo's rim tesselator (MPlat's IRimTesselator, compiled into rococo.apparel) turns the outline into the solid's caps and rim, which are then shaped by the curve.
//  - The upper is raised over the same foot from that outline and footbed, in the style of ShoeSettings.upperStyle: a closed shoe, an open-toe shoe, a sandal strap or a boot shaft.
// Each sole is rigid and follows its foot bone by the bone's skin matrix. There is no cloth or soft body physics. The back of a closed upper, and its collar, blend towards the ankle and heel skinning.

namespace Rococo::Apparel
{

	namespace
	{
		constexpr int32 FOOTBED_SAMPLES = 25;
		constexpr float SOLE_MARGIN = 0.004f;      // How far the sole stands out past the foot, metres


		// The last bone named in a chain of the doll file, names separated by spaces or commas, or the first when firstOnly is true. -1 if none is in the skeleton
		int32 LastBoneOfChain(ArrayInternal<Dolls::Geometry::Bone> bones, cstr chain, bool firstOnly = false)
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
							if (firstOnly) return last;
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

		// Adds the vertices of a sub model's LOD 0 whose strongest influence is on a marked bone. appendageToBody maps appendage bones to body bones, or null for the body
		void AppendFootVertices(const Dolls::Geometry::ISubModel& subModel, const int32* appendageToBody, const std::vector<uint8>& marks, std::vector<Vec3>& out)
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
				if (appendageToBody)
				{
					auto appendageBones = subModel.GetBoneArray();
					int32 cursor = bestBone;
					int32 resolved = -1;
					for (int32 guard = 0; cursor >= 0 && (size_t)cursor < appendageBones.nElements && guard < 64; guard++)
					{
						if (appendageToBody[cursor] >= 0) { resolved = appendageToBody[cursor]; break; }
						int32 parent = appendageBones.data[cursor].parentBoneId;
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
			int32 legBone = -1;             // First bone of the leg chain of the doll file, which the Shoe Design stage moves with a heeled foot
			int32 ballBone = -1;            // Child of footBone furthest from it across the floor, or -1 if none
			Vec3 ankleBindOrigin{ 0, 0, 0 };
			Vec3 ballBindOrigin{ 0, 0, 0 };
			float ballX = 0.0f;             // Ball pivot x in the foot frame
			float ankleRiseZ = 0.0f;        // Vertical ankle rise when pitched by heelSlope about the ball on the floor
			float heeledGroundZ = 0.0f;     // Ground plane z in standing heeled frame (forefoot bottom & heel tip)
			std::vector<Vec3> points;       // Bind model space
			Vec3 forward{ 1, 0, 0 };        // Heel to toe, horizontal
			Vec3 lateral{ 0, 1, 0 };
			Vec3 up{ 0, 0, 1 };
			float heelS = 0;                // Along forward
			float toeS = 0;
			float centreT = 0;              // Along lateral
			float lowestZ = 0;              // The lowest point of the foot
			std::vector<Vec2> outline;      // Foot frame: x along forward from the heel, y along lateral from centreT, anticlockwise, with the margin
		std::vector<Vec3> legPoints;    // Bind model space: every body and appendage vertex near this foot, the ankle and lower leg included
			struct LegTriangle
			{
				Vec3 a;                     // Foot frame (x, y) and bind model z
				Vec3 b;
				Vec3 c;
			};
			std::vector<LegTriangle> legTriangles; // Nearby body and appendage triangles in foot-frame (x, y, z) for horizontal leg slicing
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
			return toeRise * Maths::SmoothStep01((u - 0.70f) / 0.30f);
		}

		float HeelLift(float u, float heelElevation)
		{
			// The heel is raised, easing down to the forefoot by 55% of the length
			return heelElevation * (1.0f - Maths::SmoothStep01(u / 0.55f));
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

	// Every vertex of a sub model's LOD 0 near the fitted foot, whatever its bones: the ankle and the lower leg are weighted to the calf, not the foot
	void AppendNearbyVertices(const Dolls::Geometry::ISubModel& subModel, FootGeometry& foot)
	{
		if (subModel.GetLODCount() <= 0) return;
		auto& lod = subModel.Lod(0);
		auto vertices = lod.GetVertexArray();
		for (size_t i = 0; i < vertices.nElements; i++)
		{
			Vec3 p = vertices.data[i].position;
			Vec2 f = foot.ToFrame(p);
			if (f.x < -0.08f || f.x > foot.Length() + 0.05f || fabsf(f.y) > 0.10f) continue;
			if (p.z > foot.lowestZ + 0.60f) continue;   // Up to half way up the leg and a little more, for the boot shaft. The collar fit only reads its band round the collar
			foot.legPoints.push_back(p);
		}
		const float minX = -0.16f;
		const float maxX = foot.Length() + 0.10f;
		const float maxY = 0.16f;
		const float maxZ = foot.lowestZ + 0.65f;
		for (int32 s = 0; s < lod.GetSectionCount(); s++)
		{
			auto tris = lod.GetSection(s).GetTriangleArray();
			for (size_t i = 0; i < tris.nElements; i++)
			{
				const auto& tri = tris.data[i];
				if ((size_t)tri.A >= vertices.nElements || (size_t)tri.B >= vertices.nElements || (size_t)tri.C >= vertices.nElements) continue;
				Vec3 pa = vertices.data[tri.A].position;
				Vec3 pb = vertices.data[tri.B].position;
				Vec3 pc = vertices.data[tri.C].position;
				if (min(pa.z, min(pb.z, pc.z)) > maxZ) continue;
				Vec2 fa = foot.ToFrame(pa);
				Vec2 fb = foot.ToFrame(pb);
				Vec2 fc = foot.ToFrame(pc);
				if (max(fa.x, max(fb.x, fc.x)) < minX || min(fa.x, min(fb.x, fc.x)) > maxX) continue;
				if (max(fa.y, max(fb.y, fc.y)) < -maxY || min(fa.y, min(fb.y, fc.y)) > maxY) continue;
				foot.legTriangles.push_back(FootGeometry::LegTriangle{
					Vec3{ fa.x, fa.y, pa.z },
					Vec3{ fb.x, fb.y, pb.z },
					Vec3{ fc.x, fc.y, pc.z }
				});
			}
		}
	}

	class ShoeGeometry final : public IShoeGeometry
	{
		bool isBuilt = false;
		ShoeSettings settings;
		FootGeometry feet[2];
		float lift = 0;
		Matrix4x4 footPoseSkin[2] = { Matrix4x4::Identity(), Matrix4x4::Identity() };   // Bind to posed transform of each foot bone as last posed, for the centre of each foot

		// The bind-pose sole mesh, one triangle corner per entry, in bind model space
		std::vector<Vec3> bindCorners;
		std::vector<Vec3> bindNormals;
		std::vector<Vec2> cornerUVs;
		std::vector<int32> cornerFoot;   // 0 left, 1 right, per corner
		std::vector<uint8> cornerUpper;  // 1 for the upper, 0 for the sole, per corner
		std::vector<uint8> cornerGroup;  // Surface group for smooth normals, per corner
		std::vector<uint8> cornerBoningGroup; // Boned-seam normal split sub-group (0 = default smooth, 1 = Wellington toe cap face, 2..5 = toe cap risers/lip)
		std::vector<float> cornerGloss;  // Per corner
		struct TriangleGridTag
		{
			int32 quadId = -1;
			int32 ringId = -1;
			int32 colId = -1;
			int32 footSide = 0;
		};
		std::vector<TriangleGridTag> triGridTags;
		int32 nextQuadId = 0;
		std::vector<uint8> hiddenFootTriangles;
		std::vector<Vec3> posedCorners;
		std::vector<Vec3> posedNormals;

		// Per-frame posing reuses these until the shoe is cleared: corners with the same bind data are posed once, and only the bones the shoe uses are read
		bool shoePosePlanReady = false;
		bool shoePoseCacheValid = false;
		std::vector<size_t> shoePoseSource;       // Earlier corner with exactly the same bind position, normal and skinning, or the corner itself
		std::vector<int32> shoePoseBones;         // Bones with a positive weight on an upper corner
		std::vector<Matrix4x4> shoePoseMatrices;  // Skin matrix of each bone index at the last pose; only shoePoseBones are read
		Matrix4x4 shoePoseLastFeet[2] = { Matrix4x4::Identity(), Matrix4x4::Identity() };
		bool shoePoseLastRigidReady = false;

		// Skinning of each corner, SHOE_INFLUENCES bones per corner. The soles and the lower and front of the uppers are bound to their foot bone alone;
		// the back of the upper, around the heel and the back of the collar, takes on the bone blend of the nearby heel and ankle skin, so it moves with the
		// back of the foot when the ankle bends instead of letting the heel and Achilles push through the rigid heel counter
		static constexpr int32 SHOE_INFLUENCES = 4;
		std::vector<int32> cornerBones;
		std::vector<float> cornerWeights;
		std::vector<CoveredBodyBoneWeights> cornerPaletteWeights;

		bool IsBuilt() const override { return isBuilt; }
		float SoleLift() const override { return isBuilt ? lift : 0.0f; }

		// The draw mesh attributes, both sides of every triangle in draw order, as the mesh build adds them
		mutable std::vector<Vec2> drawUVs;
		mutable std::vector<uint8> drawUpper;
		mutable std::vector<float> drawGloss;
		mutable std::vector<float> drawAO;
		mutable std::vector<Vec3> drawBindPositions;
		mutable std::vector<Vec3> drawBindNormals;
		std::unordered_map<int32, RGBAb> paintedTriangles;

		static RGBAb ApplyShoeAO(RGBAb base, float ao)
		{
			float k = clamp(ao, 0.25f, 1.0f);
			return RGBAb(
				(uint8)clamp((int32)(base.red * k + 0.5f), 0, 255),
				(uint8)clamp((int32)(base.green * k + 0.5f), 0, 255),
				(uint8)clamp((int32)(base.blue * k + 0.5f), 0, 255),
				base.alpha);
		}

		void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) override
		{
			paintedTriangles.clear();
			if (overrides && count > 0)
			{
				paintedTriangles.reserve((size_t)count);
				for (int32 i = 0; i < count; i++)
				{
					if (overrides[i].triangleIndex >= 0)
					{
						paintedTriangles[overrides[i].triangleIndex] = overrides[i].colour;
					}
				}
			}
		}

		int32 CollectPaintFillTriangles(int32 seedTriangle, EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const override
		{
			int32 totalTris = (int32)(bindCorners.size() / 3);
			if (!isBuilt || !outTriangles || maxOut <= 0 || seedTriangle < 0 || seedTriangle >= totalTris) return 0;
			if (fillMode == EShoePaintFillMode::Triangle || seedTriangle >= (int32)triGridTags.size())
			{
				outTriangles[0] = seedTriangle;
				return 1;
			}

			const TriangleGridTag& seed = triGridTags[(size_t)seedTriangle];
			int32 written = 0;
			int32 tagCount = (int32)triGridTags.size();

			if (fillMode == EShoePaintFillMode::Ring && seed.ringId >= 0)
			{
				for (int32 t = 0; t < tagCount && written < maxOut; t++)
				{
					if (triGridTags[(size_t)t].footSide == seed.footSide && triGridTags[(size_t)t].ringId == seed.ringId)
					{
						outTriangles[written++] = t;
					}
				}
				return written;
			}

			if (fillMode == EShoePaintFillMode::Column && seed.colId >= 0)
			{
				for (int32 t = 0; t < tagCount && written < maxOut; t++)
				{
					if (triGridTags[(size_t)t].footSide == seed.footSide && triGridTags[(size_t)t].colId == seed.colId)
					{
						outTriangles[written++] = t;
					}
				}
				return written;
			}

			if (seed.quadId >= 0)
			{
				for (int32 t = 0; t < tagCount && written < maxOut; t++)
				{
					if (triGridTags[(size_t)t].quadId == seed.quadId)
					{
						outTriangles[written++] = t;
					}
				}
				return written;
			}

			outTriangles[0] = seedTriangle;
			return 1;
		}

		void BuildDrawAttributes() const
		{
			size_t n = bindCorners.size();
			drawUVs.clear(); drawUpper.clear(); drawGloss.clear(); drawAO.clear();
			drawBindPositions.clear(); drawBindNormals.clear();
			for (int32 pass = 0; pass < 2; pass++)
			{
				for (size_t i = 0; i + 2 < n; i += 3)
				{
					const int32 order[3] = { 0, pass == 0 ? 1 : 2, pass == 0 ? 2 : 1 };
					for (int32 j = 0; j < 3; j++)
					{
						size_t k = i + (size_t)order[j];
						drawUVs.push_back(cornerUVs[k]);
						drawUpper.push_back(cornerUpper[k]);
						drawGloss.push_back(k < cornerGloss.size() ? cornerGloss[k] : 0.0f);
						drawAO.push_back(k < cornerAO.size() ? cornerAO[k] : 1.0f);
						drawBindPositions.push_back(bindCorners[k]);
						drawBindNormals.push_back(pass == 0 ? bindNormals[k] : -bindNormals[k]);
					}
				}
			}
		}

		void GetDrawMesh(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT int32& count) const override
		{
			if (!posedCorners.empty() && posedCorners.size() == 2 * bindCorners.size())
			{
				positions = posedCorners.data();
				normals = posedNormals.data();
				count = (int32)posedCorners.size();
				return;
			}
			BuildDrawAttributes();
			positions = drawBindPositions.data();
			normals = drawBindNormals.data();
			count = (int32)drawBindPositions.size();
		}

		const Vec2* CornerUVs() const override { BuildDrawAttributes(); return drawUVs.data(); }
		const uint8* CornerIsUpper() const override { return drawUpper.data(); }
		const float* CornerGloss() const override { return drawGloss.data(); }
		const float* CornerAO() const override { return drawAO.data(); }

		// The finished draw corners, triangle by triangle, as the mesh is given by GetDrawMesh: each with the colour of its sole or upper, darkened by its AO, and its gloss
		void WriteDrawCorners(const ShoeSettings& settings, IApparelDrawSink& sink) const override
		{
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			int32 count = 0;
			GetDrawMesh(pos, nrm, count);
			BuildDrawAttributes();
			if (count <= 0 || !pos || !nrm) return;
			if (drawUVs.size() < (size_t)count || drawUpper.size() < (size_t)count || drawGloss.size() < (size_t)count || drawAO.size() < (size_t)count) return;
			int32 nSingleTris = (int32)(bindCorners.size() / 3);
			for (int32 i = 0; i + 2 < count; i += 3)
			{
				bool isPainted = false;
				RGBAb paintedCol{ 255, 255, 255, 255 };
				if (!paintedTriangles.empty() && nSingleTris > 0)
				{
					int32 triIdx = (i / 3) % nSingleTris;
					auto it = paintedTriangles.find(triIdx);
					if (it != paintedTriangles.end()) { isPainted = true; paintedCol = it->second; }
				}
				GarmentDrawCorner c[3];
				for (int32 j = 0; j < 3; j++)
				{
					int32 k = i + j;
					c[j].position = pos[k];
					c[j].normal = nrm[k];
					c[j].uv = drawUVs[(size_t)k];
					c[j].material = GarmentMaterial();
					c[j].material.colour = isPainted ? ApplyShoeAO(paintedCol, drawAO[(size_t)k]) : ShoeCornerColour(settings, drawUpper[(size_t)k] != 0, drawAO[(size_t)k]);
					c[j].material.gloss = drawGloss[(size_t)k];
					c[j].material.keepsTextures = false;
				}
				sink.AddTriangle(c[0], c[1], c[2]);
			}
		}

		int32 DrawCornerCount() const override
		{
			return isBuilt ? (int32)(2 * bindCorners.size()) : 0;
		}

		void BuildGpuSkinWeights(const Dolls::Geometry::ISubModel& bodySubModel, cstr foldHelpers, uint32 bonePaletteCapacity) override
		{
			cornerPaletteWeights.clear();
			if (!isBuilt || bindCorners.empty()) return;

			auto bones = bodySubModel.GetBoneArray();
			int32 boneCount = (int32)bones.nElements;
			if (bodySubModel.GetLODCount() <= 0 || boneCount <= 0)
			{
				Throw(0, "IShoeGeometry::BuildGpuSkinWeights: the body sub-model %s has no LOD 0 or no bones", bodySubModel.Name());
			}

			std::vector<int32> foldTargets((size_t)boneCount, 0);
			AutoFree<Dolls::Skinning::ISubModelSkin> skin;
			try
			{
				(void)Dolls::Skinning::MapSkinFolds(bones, foldHelpers ? foldHelpers : "", foldTargets.data(), boneCount);
				skin = Dolls::Skinning::BuildSubModelSkin(bodySubModel.Lod(0), boneCount, bonePaletteCapacity, { foldTargets.data(), foldTargets.size() });
			}
			catch (IException& ex)
			{
				Throw(ex.ErrorCode(), "IShoeGeometry::BuildGpuSkinWeights: skin of body %s could not be built: %s", bodySubModel.Name(), ex.Message());
			}

			auto pb = skin->PaletteBones();
			std::vector<int32> boneToPalette((size_t)boneCount, -1);
			for (size_t p = 0; p < pb.nElements; p++)
			{
				int32 b = pb.data[p];
				if (b >= 0 && b < boneCount) boneToPalette[(size_t)b] = (int32)p;
			}

			auto resolvePaletteIndex = [&](int32 b) -> int32
			{
				if (b < 0 || b >= boneCount) return -1;
				int32 fb = foldTargets[(size_t)b];
				if (fb >= 0 && fb < boneCount && boneToPalette[(size_t)fb] >= 0) return boneToPalette[(size_t)fb];
				int32 cur = (fb >= 0 && fb < boneCount) ? fb : b;
				for (int32 guard = 0; guard < boneCount && cur >= 0 && cur < boneCount; guard++)
				{
					if (boneToPalette[(size_t)cur] >= 0) return boneToPalette[(size_t)cur];
					int32 parent = bones.data[cur].parentBoneId;
					if (parent == cur) break;
					cur = parent;
				}
				return -1;
			};

			int32 footPalette[2] = { 0, 0 };
			for (int32 side = 0; side < 2; side++)
			{
				int32 p = resolvePaletteIndex(feet[side].footBone);
				footPalette[side] = p >= 0 ? p : 0;
			}

			size_t n = bindCorners.size();
			bool hasSkinned = cornerBones.size() == n * SHOE_INFLUENCES && cornerWeights.size() == cornerBones.size();
			cornerPaletteWeights.resize(n);

			for (size_t i = 0; i < n; i++)
			{
				int32 palIdx[SHOE_INFLUENCES] = { 0, 0, 0, 0 };
				float palW[SHOE_INFLUENCES] = { 0.0f, 0.0f, 0.0f, 0.0f };
				int32 used = 0;
				float sw = 0.0f;

				if (hasSkinned && cornerUpper[i] != 0)
				{
					for (int32 k = 0; k < SHOE_INFLUENCES; k++)
					{
						float w = cornerWeights[i * SHOE_INFLUENCES + (size_t)k];
						int32 b = cornerBones[i * SHOE_INFLUENCES + (size_t)k];
						if (w <= 0.0f || b < 0 || b >= boneCount) continue;
						int32 p = resolvePaletteIndex(b);
						if (p < 0) continue;
						bool merged = false;
						for (int32 m = 0; m < used; m++)
						{
							if (palIdx[m] == p)
							{
								palW[m] += w;
								merged = true;
								break;
							}
						}
						if (!merged && used < SHOE_INFLUENCES)
						{
							palIdx[used] = p;
							palW[used] = w;
							used++;
						}
						sw += w;
					}
				}

				CoveredBodyBoneWeights out;
				if (sw <= 0.5f || used <= 0)
				{
					out.index[0] = (uint16)footPalette[cornerFoot[i] == 1 ? 1 : 0];
					out.weight[0] = 65535;
				}
				else
				{
					float invSum = 1.0f / sw;
					int32 sumU16 = 0;
					int32 bestSlot = 0;
					for (int32 m = 0; m < used; m++)
					{
						int32 q = clamp((int32)(palW[m] * invSum * 65535.0f + 0.5f), 0, 65535);
						out.index[m] = (uint16)palIdx[m];
						out.weight[m] = (uint16)q;
						sumU16 += q;
						if (palW[m] > palW[bestSlot]) bestSlot = m;
					}
					int32 diff = 65535 - sumU16;
					out.weight[bestSlot] = (uint16)clamp((int32)out.weight[bestSlot] + diff, 0, 65535);
				}
				cornerPaletteWeights[i] = out;
			}
		}

		int32 WriteSkinnedDrawCorners(const ShoeSettings& shoeSettings, OUT CoveredBodyCorner* corners, int32 capacity) const override
		{
			if (!isBuilt || bindCorners.empty()) return 0;
			size_t n = bindCorners.size();
			int32 needed = (int32)(2 * n);
			if (!corners || capacity < needed)
			{
				Throw(0, "IShoeGeometry::WriteSkinnedDrawCorners: buffer capacity %d is smaller than required %d corners", capacity, needed);
			}
			if (cornerPaletteWeights.size() != n)
			{
				Throw(0, "IShoeGeometry::WriteSkinnedDrawCorners: GPU skin weights have not been built. Call BuildGpuSkinWeights first");
			}

			int32 nSingleTris = (int32)(n / 3);
			int32 outIdx = 0;
			for (int32 pass = 0; pass < 2; pass++)
			{
				for (size_t i = 0; i + 2 < n; i += 3)
				{
					bool isPainted = false;
					RGBAb paintedCol{ 255, 255, 255, 255 };
					if (!paintedTriangles.empty() && nSingleTris > 0)
					{
						int32 triIdx = (int32)(i / 3);
						auto it = paintedTriangles.find(triIdx);
						if (it != paintedTriangles.end()) { isPainted = true; paintedCol = it->second; }
					}
					const int32 order[3] = { 0, pass == 0 ? 1 : 2, pass == 0 ? 2 : 1 };
					for (int32 j = 0; j < 3; j++)
					{
						size_t k = i + (size_t)order[j];
						float ao = k < cornerAO.size() ? cornerAO[k] : 1.0f;
						CoveredBodyCorner& dst = corners[outIdx++];
						dst.position = bindCorners[k];
						dst.normal = pass == 0 ? bindNormals[k] : -bindNormals[k];
						dst.uv = cornerUVs[k];
						dst.colour = isPainted ? ApplyShoeAO(paintedCol, ao) : ShoeCornerColour(shoeSettings, cornerUpper[k] != 0, ao);
						dst.gloss = k < cornerGloss.size() ? cornerGloss[k] : 0.0f;
						dst.boneWeights = cornerPaletteWeights[k];
						// A sabaton is plate armour: its upper, lames, toe cap and ankle cuff are bare metal. The sole underneath stays as it is
						dst.bareMetal = shoeSettings.upperStyle == EShoeUpperStyle::Sabaton && cornerUpper[k] != 0;
					}
				}
			}
			return outIdx;
		}

		static constexpr float HEEL_SLOPE_MIN = 5.0f;
		static constexpr float HEEL_SLOPE_MAX = 45.0f;
		static constexpr float HEEL_BLOCK_FRONT_U = 0.28f;
		static constexpr float HEEL_TAPER_LATERAL = 0.60f;
		static constexpr float HEEL_TAPER_FORE_AFT = 0.75f;
		static constexpr float HEEL_TIP_CENTER_BIAS = 0.35f;

		static void RotateFootXZ(float x, float z, float pivotX, float pivotZ, float radians, float& outX, float& outZ)
		{
			float dx = x - pivotX;
			float dz = z - pivotZ;
			float c = cosf(radians);
			float s = sinf(radians);
			// Right-handed rotation about +lateral (left): +radians pitches toes down / heel up
			outX = pivotX + dx * c + dz * s;
			outZ = pivotZ - dx * s + dz * c;
		}

		static void ClipPolygonMaxX(const std::vector<Vec2>& poly, float maxX, std::vector<Vec2>& out)
		{
			out.clear();
			size_t n = poly.size();
			if (n < 3) return;
			for (size_t i = 0; i < n; i++)
			{
				const Vec2& a = poly[i];
				const Vec2& b = poly[(i + 1) % n];
				bool aIn = a.x <= maxX;
				bool bIn = b.x <= maxX;
				if (aIn) out.push_back(a);
				if (aIn != bIn)
				{
					float denom = b.x - a.x;
					float t = fabsf(denom) > 1.0e-7f ? clamp((maxX - a.x) / denom, 0.0f, 1.0f) : 0.0f;
					out.push_back(Vec2{ maxX, a.y + (b.y - a.y) * t });
				}
			}
		}

		// Heeled sole footbed: flat at the heel seat and across the forefoot so the heel and toes sit on top of the sole rather than inside a curled rim,
		// keeping gentle arch support through the midfoot
		static float HeeledFootbedAt(const FootGeometry& foot, float u)
		{
			if (u <= 0.22f || u >= 0.65f) return 0.0f;
			float rise = Maths::SmoothStep01((u - 0.22f) / 0.12f);
			float fall = 1.0f - Maths::SmoothStep01((u - 0.53f) / 0.12f);
			return foot.FootbedAt(u) * rise * fall;
		}

		// Builds a heeled-shoe sole (flat forefoot in front of the ball, pitched arch/heel behind the ball, and a tapered flat-bottomed heel block),
		// then inverse-rotates into footBone bind space so Pose() places the rigid shoe at the exact pitched standing pose
		bool BuildHeeledSole(Graphics::IRimTesselator& rim, int32 side)
		{
			FootGeometry& foot = feet[side];
			float length = foot.Length();
			if (length <= 0 || foot.outline.size() < 3) return false;

			float theta = Radians(Degrees{ clamp(settings.heelSlope, HEEL_SLOPE_MIN, HEEL_SLOPE_MAX) });
			float c = cosf(theta);
			float s = sinf(theta);
			float ballX = foot.ballX;
			float pivotZ = foot.lowestZ;
			float ballDropZ = (foot.ballBone >= 0) ? max(0.0f, (foot.ballBindOrigin.z - pivotZ) * (1.0f - c)) : 0.0f;
			float forefootBaseZ = pivotZ - ballDropZ;
			float groundZ = forefootBaseZ - settings.soleHeight;
			foot.heeledGroundZ = groundZ;

			float x0 = -SOLE_MARGIN;
			float span = length + 2.0f * SOLE_MARGIN;
			const float blendHalf = 0.012f;

			struct Shaped { Vec3 p; Vec2 uv; };
			auto toBind = [&](float sx, float sy, float sz) -> Vec3
			{
				float bx = 0.0f, bz = 0.0f;
				RotateFootXZ(sx, sz, ballX, pivotZ, -theta, bx, bz);
				return foot.FromFrame(bx, sy, bz);
			};

			auto emitExtruded = [&](int32 triCount, const auto& shapeFn)
			{
				for (int32 t = 0; t < triCount; t++)
				{
					Graphics::VertexTriangle tri;
					rim.GetExtrudedTriangle(t, OUT tri);
					const Graphics::ObjectVertex* vs[3] = { &tri.a, &tri.b, &tri.c };
					Shaped sh[3];
					for (int32 k = 0; k < 3; k++) sh[k] = shapeFn(*vs[k]);
					Vec3 faceNormal = NormalizeOr(Cross(sh[1].p - sh[0].p, sh[2].p - sh[0].p), Vec3{ 0, 0, 1 }, 0.0f);
					faceNormal = -faceNormal;
					bool allTop = true, allBottom = true;
					for (int32 k = 0; k < 3; k++)
					{
						if (vs[k]->position.z > 0.5f) allBottom = false; else allTop = false;
					}
					uint8 soleGroup = allTop ? SOLE_TOP : allBottom ? SOLE_BOTTOM : SOLE_SIDE;
					for (int32 k = 0; k < 3; k++)
					{
						bindCorners.push_back(sh[k].p);
						bindNormals.push_back(faceNormal);
						cornerUVs.push_back(sh[k].uv);
						cornerFoot.push_back(side);
						cornerUpper.push_back(0);
						cornerGroup.push_back(soleGroup);
						cornerAO.push_back(1.0f);
					}
				}
			};

			// Part A: full-length sole, flat in front of the ball and pitched behind the ball (toe spring off, heelElevation ignored).
			// Built as lengthwise cross-section strips rather than an ear-clipped cap so triangles never bridge across the concave bend at the ball
			size_t first = bindCorners.size();
			float outMinX = 1.0e9f, outMaxX = -1.0e9f;
			float outMinXY = 0.0f, outMaxXY = 0.0f;
			for (const Vec2& q : foot.outline)
			{
				if (q.x < outMinX) { outMinX = q.x; outMinXY = q.y; }
				if (q.x > outMaxX) { outMaxX = q.x; outMaxXY = q.y; }
			}
			if (outMaxX - outMinX <= 1.0e-3f) return false;

			std::vector<float> rawXs;
			rawXs.reserve(56);
			rawXs.push_back(outMinX);
			if (outMinX + 0.002f < outMaxX - 0.002f) rawXs.push_back(outMinX + 0.002f);
			constexpr int32 BASE_STATIONS = 36;
			for (int32 st = 1; st < BASE_STATIONS; st++)
			{
				rawXs.push_back(Lerp(outMinX, outMaxX, (float)st / (float)BASE_STATIONS));
			}
			constexpr int32 BEND_STATIONS = 7;
			for (int32 st = 0; st <= BEND_STATIONS; st++)
			{
				float bx = Lerp(ballX - blendHalf, ballX + blendHalf, (float)st / (float)BEND_STATIONS);
				if (bx > outMinX + 0.001f && bx < outMaxX - 0.001f) rawXs.push_back(bx);
			}
			if (outMaxX - 0.002f > outMinX + 0.002f) rawXs.push_back(outMaxX - 0.002f);
			rawXs.push_back(outMaxX);
			std::sort(rawXs.begin(), rawXs.end());

			struct SoleSlice
			{
				float x = 0.0f;
				float u = 0.0f;
				float yLow = 0.0f;
				float yHigh = 0.0f;
				Vec3 tl{ 0, 0, 0 };
				Vec3 tr{ 0, 0, 0 };
				Vec3 bl{ 0, 0, 0 };
				Vec3 br{ 0, 0, 0 };
			};
			auto shapeSolePoint = [&](float px, float py, bool isTop) -> Vec3
			{
				float u = clamp((px - x0) / span, 0.0f, 1.0f);
				float bed = HeeledFootbedAt(foot, u);
				float blend = Maths::SmoothStep01((px - (ballX - blendHalf)) / (2.0f * blendHalf));

				float topXp = ballX + (px - ballX) * c + bed * s;
				float topZp = pivotZ - (px - ballX) * s + bed * c;
				float botXp = topXp - settings.soleHeight * s;
				float botZp = max(groundZ, topZp - settings.soleHeight * c);

				float topXf = px;
				float topZf = forefootBaseZ + bed;
				float botXf = px;
				float botZf = groundZ;

				float sx = isTop ? Lerp(topXp, topXf, blend) : Lerp(botXp, botXf, blend);
				float sz = isTop ? Lerp(topZp, topZf, blend) : Lerp(botZp, botZf, blend);
				return toBind(sx, py, sz);
			};

			std::vector<SoleSlice> slices;
			slices.reserve(rawXs.size());
			for (size_t idx = 0; idx < rawXs.size(); idx++)
			{
				float px = rawXs[idx];
				bool isFirst = (idx == 0);
				bool isLast = (idx + 1 == rawXs.size());
				if (!isFirst && !isLast && !slices.empty() && px - slices.back().x < 0.0005f) continue;
				float yL = 0.0f, yH = 0.0f;
				if (isFirst) { yL = yH = outMinXY; }
				else if (isLast) { yL = yH = outMaxXY; }
				else if (!OutlineSpan(foot, px, yL, yH)) continue;

				SoleSlice sl;
				sl.x = px;
				sl.u = clamp((px - x0) / span, 0.0f, 1.0f);
				sl.yLow = yL;
				sl.yHigh = yH;
				sl.tl = shapeSolePoint(px, yH, true);
				sl.tr = shapeSolePoint(px, yL, true);
				sl.bl = shapeSolePoint(px, yH, false);
				sl.br = shapeSolePoint(px, yL, false);
				slices.push_back(sl);
			}
			if (slices.size() < 2) return false;

			auto emitStripTri = [&](cr_vec3 pa, cr_vec3 pb, cr_vec3 pc, cr_vec2 uva, cr_vec2 uvb, cr_vec2 uvc, uint8 group)
			{
				Vec3 cr = Cross(pb - pa, pc - pa);
				if (LengthSq(cr) < 1.0e-12f) return;
				Vec3 faceNormal = -NormalizeOr(cr, Vec3{ 0, 0, 1 }, 0.0f);
				const Vec3 ps[3] = { pa, pb, pc };
				const Vec2 uvs[3] = { uva, uvb, uvc };
				for (int32 k = 0; k < 3; k++)
				{
					bindCorners.push_back(ps[k]);
					bindNormals.push_back(faceNormal);
					cornerUVs.push_back(uvs[k]);
					cornerFoot.push_back(side);
					cornerUpper.push_back(0);
					cornerGroup.push_back(group);
					cornerAO.push_back(1.0f);
				}
			};

			float invLen = 1.0f / max(length, 0.01f);
			for (size_t idx = 0; idx + 1 < slices.size(); idx++)
			{
				const SoleSlice& a = slices[idx];
				const SoleSlice& b = slices[idx + 1];
				Vec2 uvTL0{ a.u, a.yHigh * invLen }, uvTR0{ a.u, a.yLow * invLen };
				Vec2 uvTL1{ b.u, b.yHigh * invLen }, uvTR1{ b.u, b.yLow * invLen };
				// Top cap (outward +up)
				emitStripTri(a.tr, a.tl, b.tl, uvTR0, uvTL0, uvTL1, SOLE_TOP);
				emitStripTri(a.tr, b.tl, b.tr, uvTR0, uvTL1, uvTR1, SOLE_TOP);
				// Bottom cap (outward -up)
				emitStripTri(a.br, b.bl, a.bl, uvTR0, uvTL1, uvTL0, SOLE_BOTTOM);
				emitStripTri(a.br, b.br, b.bl, uvTR0, uvTR1, uvTL1, SOLE_BOTTOM);
				// Left side wall (outward +lateral)
				emitStripTri(a.tl, a.bl, b.bl, Vec2{ a.u, 1.0f }, Vec2{ a.u, 0.0f }, Vec2{ b.u, 0.0f }, SOLE_SIDE);
				emitStripTri(a.tl, b.bl, b.tl, Vec2{ a.u, 1.0f }, Vec2{ b.u, 0.0f }, Vec2{ b.u, 1.0f }, SOLE_SIDE);
				// Right side wall (outward -lateral)
				emitStripTri(a.tr, b.br, a.br, Vec2{ a.u, 1.0f }, Vec2{ b.u, 0.0f }, Vec2{ a.u, 0.0f }, SOLE_SIDE);
				emitStripTri(a.tr, b.tr, b.br, Vec2{ a.u, 1.0f }, Vec2{ b.u, 1.0f }, Vec2{ b.u, 0.0f }, SOLE_SIDE);
			}

			// Part B: tapered flat-bottomed heel block under the rear heel seat, dropping to groundZ
			float heelFrontX = min(HEEL_BLOCK_FRONT_U * length, ballX - 0.025f);
			std::vector<Vec2> heelPoly;
			ClipPolygonMaxX(foot.outline, heelFrontX, heelPoly);
			if (heelPoly.size() >= 3)
			{
				float xBack = 1.0e9f, xFront = -1.0e9f, yMin = 1.0e9f, yMax = -1.0e9f;
				for (const Vec2& q : heelPoly)
				{
					float tx = ballX + (q.x - ballX) * c;
					xBack = min(xBack, tx);
					xFront = max(xFront, tx);
					yMin = min(yMin, q.y);
					yMax = max(yMax, q.y);
				}
				float yMid = 0.5f * (yMin + yMax);
				float xTipCenter = Lerp(xBack, xFront, HEEL_TIP_CENTER_BIAS);

				rim.Clear();
				rim.ResetExtrusion();
				for (const Vec2& q : heelPoly) rim.AddPoint(q);
				rim.CloseLoop();
				int32 heelTris = rim.Extrude(0.0f, 1.0f, true, true, true);
				if (heelTris > 0)
				{
					emitExtruded(heelTris, [&](const Graphics::ObjectVertex& v) -> Shaped
					{
						Shaped sh;
						float px = v.position.x;
						float py = v.position.y;
						float u = clamp((px - x0) / span, 0.0f, 1.0f);
						float bed = HeeledFootbedAt(foot, u);
						// Top of heel block tucks halfway into the pitched sole underside so the join is watertight
						float topX = ballX + (px - ballX) * c + bed * s - settings.soleHeight * 0.45f * s;
						float topZ = max(groundZ + 0.002f, pivotZ - (px - ballX) * s + bed * c - settings.soleHeight * 0.45f * c);
						float botX = xTipCenter + (topX - xTipCenter) * HEEL_TAPER_FORE_AFT;
						float botY = yMid + (py - yMid) * HEEL_TAPER_LATERAL;
						float sx = v.position.z > 0.5f ? topX : botX;
						float sy = v.position.z > 0.5f ? py : botY;
						float sz = v.position.z > 0.5f ? topZ : groundZ;
						sh.p = toBind(sx, sy, sz);
						sh.uv = v.uv;
						return sh;
					});
				}
			}

			return bindCorners.size() > first;
		}

		// Builds one sole from the fitted foot, through the rim tesselator
		bool BuildSole(Graphics::IRimTesselator& rim, int32 side)
		{
			if (settings.upperStyle == EShoeUpperStyle::HeeledShoe) return BuildHeeledSole(rim, side);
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
				// Small triangles have a cross shorter than NormalizeOr's default minimum length, so accept any non zero cross
				Vec3 faceNormal = NormalizeOr(Cross(s[1].p - s[0].p, s[2].p - s[0].p), Vec3{ 0, 0, 1 }, 0.0f);
				// The rim's winding has Cross(b - a, c - a) against the outward normals, so the outward normal is the negated cross
				faceNormal = -faceNormal;
				bool allTop = true, allBottom = true;
				for (int32 k = 0; k < 3; k++)
				{
					if (vs[k]->position.z > 0.5f) allBottom = false; else allTop = false;
				}
				uint8 soleGroup = allTop ? SOLE_TOP : allBottom ? SOLE_BOTTOM : SOLE_SIDE;
				for (int32 k = 0; k < 3; k++)
				{
					bindCorners.push_back(s[k].p);
					bindNormals.push_back(faceNormal);
					cornerUVs.push_back(s[k].uv);
					cornerFoot.push_back(side);
					cornerUpper.push_back(0);
					cornerGroup.push_back(soleGroup);
					cornerAO.push_back(1.0f);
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
		static constexpr uint8 SOLE_GROUP = 0, UPPER_OUTER = 1, UPPER_INNER = 2, UPPER_RIM = 3, UPPER_WALL = 5;
		// The sole's top cap, bottom cap and side wall are tagged apart when the sole is emitted, so their normals never mix, whatever the toe rise or heel
		// elevation tilts the caps. All three report as EShoeLayer::Sole
		static constexpr uint8 SOLE_TOP = 7, SOLE_BOTTOM = 8, SOLE_SIDE = 9;
		static bool IsSoleGroup(uint8 g) { return g == SOLE_GROUP || g == SOLE_TOP || g == SOLE_BOTTOM || g == SOLE_SIDE; }
		// The structural layer a corner group reports as
		static int32 LayerOfGroup(uint8 g) { return IsSoleGroup(g) ? (int32)SOLE_GROUP : (int32)g; }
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
			if (settings.upperStyle == EShoeUpperStyle::HeeledShoe) return foot.lowestZ + HeeledFootbedAt(foot, u);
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

		// A sole-outline point in the foot frame, moved horizontally inward toward the outline centroid by inset metres. The bottom of a
		// skirt that drops into the sole is tucked in this way, so it sits inside the top face of the sole instead of riding flush with,
		// or poking through, the sole's vertical side wall
		static Vec2 InsetIntoSole(const FootGeometry& foot, float x, float y, float inset)
		{
			size_t n = foot.outline.size();
			if (n == 0) return Vec2{ x, y };
			float cx = 0, cy = 0;
			for (const Vec2& q : foot.outline) { cx += q.x; cy += q.y; }
			cx /= (float)n; cy /= (float)n;
			float dx = cx - x, dy = cy - y;
			float d = sqrtf(dx * dx + dy * dy);
			if (d < 1.0e-5f) return Vec2{ x, y };
			float s = min(inset, 0.5f * d) / d;
			return Vec2{ x + dx * s, y + dy * s };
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
				float close = Maths::SmoothStep01(u / 0.08f) * Maths::SmoothStep01((1.0f - u) / 0.10f);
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
			// Small triangles, such as the thin toe cap triangles, have a cross shorter than NormalizeOr's default minimum length (3.2e-4, about 160 mm2),
			// which fell back to (0, 0, 1): accept any non zero cross
			Vec3 n = NormalizeOr(Cross(b - a, c - a), Vec3{ 0, 0, 1 }, 0.0f);
			bindCorners.push_back(a); bindCorners.push_back(b); bindCorners.push_back(c);
			for (int32 k = 0; k < 3; k++) { bindNormals.push_back(n); cornerFoot.push_back(side); cornerUpper.push_back(1); cornerGroup.push_back(group); }
			cornerUVs.push_back(Vec2{ 0, 0 }); cornerUVs.push_back(Vec2{ 1, 0 }); cornerUVs.push_back(Vec2{ 0, 1 });
			cornerAO.resize(bindCorners.size(), 1.0f);
			cornerBoningGroup.resize(bindCorners.size(), 0);
			triGridTags.resize(bindCorners.size() / 3);
			triGridTags.back().footSide = side;
		}

		void AddUpperQuad(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d, int32 side, uint8 group)
		{
			AddUpperTriangle(a, b, c, side, group);
			AddUpperTriangle(a, c, d, side, group);
			int32 qid = nextQuadId++;
			size_t triCount = triGridTags.size();
			if (triCount >= 2)
			{
				triGridTags[triCount - 2].quadId = qid;
				triGridTags[triCount - 1].quadId = qid;
			}
		}

		void TagLastQuad(int32 side, int32 ringId, int32 colId)
		{
			size_t triCount = triGridTags.size();
			if (triCount < 2) return;
			for (size_t i = triCount - 2; i < triCount; i++)
			{
				triGridTags[i].footSide = side;
				triGridTags[i].ringId = ringId;
				triGridTags[i].colId = colId;
			}
		}

		void SetLastQuadBoning(uint8 boningGroup, const Vec3* refOutward = nullptr)
		{
			size_t n = bindCorners.size();
			if (n < 6) return;
			if (cornerBoningGroup.size() < n) cornerBoningGroup.resize(n, 0);
			for (size_t c = n - 6; c < n; c++) cornerBoningGroup[c] = boningGroup;
			if (refOutward)
			{
				if (beadRefs.size() < n) beadRefs.resize(n, Vec3{ 0, 0, 1 });
				for (size_t c = n - 6; c < n; c++) beadRefs[c] = *refOutward;
			}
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

		// The collar opening of the foot being built, in (u, s): the default oval, widened to stand outside the measured ankle and lower leg
		std::vector<Vec2> collarPoly;
		float CollarCover(float u, float s) const
		{
			if (collarPoly.size() < 3) return CollarField(u, s, settings.collarHeight);
			return PolygonField(collarPoly, Vec2{ u, s });
		}

		// Signed distance to a closed polygon, negative inside (Maths::Triangulation of rococo.maths)
		static float PolygonField(const std::vector<Vec2>& poly, const Vec2& q)
		{
			int32 n = (int32)poly.size();
			bool inside = Maths::Triangulation::IsPointInPolygon(poly.data(), n, q);
			float best = Maths::Triangulation::GetDistanceToPolygonBoundary(poly.data(), n, q);
			return inside ? -best : best;
		}

		// How far inside its style's covering the point is: negative outside. The covering boundary is where this is 0
		float CoverField(float u, float s) const
		{
			switch (settings.upperStyle)
			{
			case EShoeUpperStyle::Shoe:
			case EShoeUpperStyle::Boot:
				return CollarCover(u, s);
			case EShoeUpperStyle::OpenToe:
				return min(CollarCover(u, s), OPEN_TOE_CUT - u);
			case EShoeUpperStyle::Sandal:
			case EShoeUpperStyle::HeeledShoe:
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
					if (cut && IsCollarEdge(a.p, b.p))
					{
						collarSegments.push_back(CollarSegment{ a.p, b.p });
						continue;   // The folded AO rim covers the collar edge; the old flat cap would show as dark slivers across its shoulder
					}
					if (!cut && !border) continue;
					Vec3 oa = SurfaceAt(g, a.p.u, a.p.s, false), ob = SurfaceAt(g, b.p.u, b.p.s, false);
					Vec3 ia = SurfaceAt(g, a.p.u, a.p.s, true), ib = SurfaceAt(g, b.p.u, b.p.s, true);
					AddUpperQuad(oa, ob, ib, ia, side, UPPER_RIM);
				}
			}
		}


		// ---- Heel counter and side quarters raised to collar height ----
		// The arch dome falls to the sole outline, so a collar opening widened toward the outline would cut the back and sides down near the sole.
		// Around the heel and the ankle the quarters are raised to a rim at collar height, highest at the back of the heel and dipping a little toward
		// the throat, and a nearly vertical wall drops from the raised sole rim of the upper to the sole, with a lining inside it.

		static constexpr float WALL_BACK_RISE = 0.004f;    // How far above sole top + collar height the rim stands at the back of the heel, metres
		static constexpr float WALL_SIDE_RISE = 0.001f;    // How far above sole top + collar height the rim stands at the sides under the ankle bones, metres
		static constexpr float WALL_LEAN = 0.002f;         // How far the raised rim leans out past the sole outline, metres
		static constexpr int32 WALL_ROWS = 3;              // Rows of the wall from the sole up to the raised rim

		// 1 around the heel and ankle, easing to 0 in front of the throat of the collar, where the vamp keeps its dome
		float QuarterWeight(float u) const
		{
			float grow = clamp((settings.collarHeight - 0.055f) / 0.065f, -1.0f, 1.0f);
			float throat = 0.46f + 0.05f * grow;
			return 1.0f - Maths::SmoothStep01((u - throat - 0.02f) / 0.24f);
		}

		// The height of the raised rim above the sole top, by where it is around the opening: back, sides, or toward the throat
		float RimRise(const FootGeometry&, int32 side, const Vec2& f) const
		{
			if (collarLoop[side].size() < 3) return WALL_SIDE_RISE;
			Vec2 q = f - collarCentre[side];
			float back = clamp(-q.x / max(Length(q), 1.0e-5f), 0.0f, 1.0f);   // 1 straight behind the centre of the opening
			return Lerp(WALL_SIDE_RISE, WALL_BACK_RISE, Maths::SmoothStep01(back));
		}

		void RaiseQuarters(const FootGeometry& foot, UpperGrid& g, int32 side) const
		{
			for (int32 i = 0; i < UPPER_RINGS; i++)
			{
				float u = (float)i / (float)(UPPER_RINGS - 1);
				float w = QuarterWeight(u);
				if (w <= 0.0f) continue;
				for (int32 j = 0; j < UPPER_STEPS; j++)
				{
					Vec2 f = foot.ToFrame(g.outer[i][j]);
					float rim = g.soleTop[i] + settings.collarHeight + RimRise(foot, side, f);
					float z = g.outer[i][j].z;
					float raised = max(z, rim);
					g.outer[i][j].z = Lerp(z, raised, w);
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
					g.inner[i][j] = g.outer[i][j] - n * UPPER_THICKNESS;
				}
			}
		}

		// The wall below the raised sole rim of the upper, round the heel and along both sides until the quarters fade into the vamp
		// The furthest back point of the sole outline at a lateral offset y, in the foot frame. False if the outline does not reach y
		static bool OutlineBackX(const FootGeometry& foot, float y, float& xBack)
		{
			bool found = false;
			size_t n = foot.outline.size();
			for (size_t i = 0; i < n; i++)
			{
				const Vec2& a = foot.outline[i];
				const Vec2& b = foot.outline[(i + 1) % n];
				if ((a.y <= y && b.y > y) || (b.y <= y && a.y > y))
				{
					float t = (y - a.y) / (b.y - a.y);
					float x = a.x + (b.x - a.x) * t;
					if (!found) { xBack = x; found = true; }
					else xBack = min(xBack, x);
				}
			}
			return found;
		}

		void BuildQuarterWalls(const FootGeometry& foot, const UpperGrid& g, int32 side, int32 maxRing = UPPER_RINGS - 1)
		{
			// The border of the grid, anticlockwise seen from above: heel end, one side, toe end, other side. Only the raised part gets a wall
			struct BorderPoint { int32 i; int32 j; };
			std::vector<BorderPoint> border;
			for (int32 j = 0; j < UPPER_STEPS; j++) border.push_back(BorderPoint{ 0, j });
			for (int32 i = 1; i < UPPER_RINGS; i++) border.push_back(BorderPoint{ i, UPPER_STEPS - 1 });
			for (int32 j = UPPER_STEPS - 2; j >= 0; j--) border.push_back(BorderPoint{ UPPER_RINGS - 1, j });
			for (int32 i = UPPER_RINGS - 2; i >= 1; i--) border.push_back(BorderPoint{ i, 0 });
			size_t n = border.size();
			for (size_t b = 0; b < n; b++)
			{
				const BorderPoint& A = border[b];
				const BorderPoint& B = border[(b + 1) % n];
				// Ahead of maxRing the toe cap replaced the grid, and the toe cap builds its own skirt there. Only the toe end joins two points of one ring
				if (A.i > maxRing || B.i > maxRing) continue;
				float uA = (float)A.i / (float)(UPPER_RINGS - 1), uB = (float)B.i / (float)(UPPER_RINGS - 1);
				bool rimRaised = g.outer[A.i][A.j].z > g.soleTop[A.i] + 0.0015f || g.outer[B.i][B.j].z > g.soleTop[B.i] + 0.0015f;
				if (QuarterWeight(uA) <= 0.0f && QuarterWeight(uB) <= 0.0f && !rimRaised) continue;
				Vec3 topO[2] = { g.outer[A.i][A.j], g.outer[B.i][B.j] };
				Vec3 topI[2] = { g.inner[A.i][A.j], g.inner[B.i][B.j] };
				float uE[2] = { uA, uB };
				Vec3 bot[2], outDir[2];
				bool skip = false;
				for (int32 k = 0; k < 2; k++)
				{
					Vec2 f = foot.ToFrame(topO[k]);
					float yLow = 0, yHigh = 0;
					if (!OutlineSpan(foot, f.x, yLow, yHigh)) { skip = true; break; }
					// Outward across the outline: toward the nearer side of the outline, or backward at the heel end
					float dLow = fabsf(f.y - yLow), dHigh = fabsf(f.y - yHigh);
					Vec3 lateral = foot.lateral * (dLow < dHigh ? -1.0f : 1.0f);
					Vec3 backDir = -foot.forward;
					float heelness = 1.0f - Maths::SmoothStep01(uE[k] / 0.06f);
					outDir[k] = NormalizeOr(Lerp(lateral, backDir, heelness), lateral);
					// The heel end of the grid is a straight line 1.5 mm in front of the back of the sole outline at its middle, so the sole stands
					// out behind the heel wall there and its dark side shows through the bottom of the wall. Carry the heel wall back to the outline,
					// and 0.6 mm past it, so it covers the sole all round the heel
					float xWall = f.x;
					if ((k == 0 ? A : B).i == 0)
					{
						float xBack = f.x;
						if (OutlineBackX(foot, f.y, xBack)) xWall = min(f.x, xBack - 0.0006f);
					}
					Vec2 inWall = InsetIntoSole(foot, xWall, f.y, 0.0012f);   // Tucked 1.2 mm inward, onto the top face of the sole, clear of its side wall
					bot[k] = foot.FromFrame(inWall.x, inWall.y, g.soleTop[(k == 0 ? A : B).i] - 0.001f);   // A little into the sole, so no gap opens along the bottom
				}
				if (skip) continue;
				// Rows: from the sole up to the raised rim; in boot mode use finer vertical steps and no outward lean so the heel counter blends smoothly into the shaft
				constexpr int32 BOOT_WALL_ROWS = 6;
				const bool isBoot = settings.upperStyle == EShoeUpperStyle::Boot;
				const int32 wallRows = isBoot ? BOOT_WALL_ROWS : WALL_ROWS;
				const float wallLean = isBoot ? 0.0f : WALL_LEAN;
				Vec3 rowO[BOOT_WALL_ROWS + 1][2], rowI[BOOT_WALL_ROWS + 1][2];
				for (int32 k = 0; k < 2; k++)
				{
					float w = QuarterWeight(uE[k]);
					for (int32 r = 0; r <= wallRows; r++)
					{
						float t = (float)r / (float)wallRows;
						Vec3 base = Lerp(bot[k], topO[k], t) + outDir[k] * (wallLean * t * w);
						rowO[r][k] = base;
						rowI[r][k] = base - outDir[k] * UPPER_THICKNESS;
					}
					// Meet the raised rim and its lining exactly at the top
					rowO[wallRows][k] = topO[k];
					rowI[wallRows][k] = topI[k];
				}
				for (int32 r = 0; r < wallRows; r++)
				{
					AddUpperQuad(rowO[r][0], rowO[r][1], rowO[r + 1][1], rowO[r + 1][0], side, UPPER_WALL);
					AddUpperQuad(rowI[r][0], rowI[r + 1][0], rowI[r + 1][1], rowI[r][1], side, UPPER_INNER);
				}
				// Bottom edge on the sole, closing outer to inner
				AddUpperQuad(rowO[0][0], rowI[0][0], rowI[0][1], rowO[0][1], side, UPPER_RIM);
			}
		}

		// ---- Sandal: one front strap over the forefoot, fitted to the measured top of this foot ----
		// The strap runs from SANDAL_BACK_U to SANDAL_FRONT_U of the foot's length, behind the ball of the foot where the toes bend, so the toes in front
		// and the arch, ankle and heel behind stay bare. Across the foot its underside follows the highest skin of the foot at each place, SANDAL_CLEARANCE
		// above it, and outside the sides of the foot it drops to the sole outline, SANDAL_SINK into the sole top, so both ends anchor in the sole with no gap.
		// The strap is SANDAL_THICKNESS thick, with front and back edge caps and end caps. It is bound to the foot bone alone

		static constexpr float SANDAL_BACK_U = 0.50f;
		static constexpr float SANDAL_FRONT_U = 0.70f;
		static constexpr float SANDAL_CLEARANCE = 0.0035f;
		static constexpr float SANDAL_THICKNESS = 0.003f;
		static constexpr float SANDAL_SINK = 0.001f;
		static constexpr int32 SANDAL_ROWS = 9;      // Stations along the strap
		static constexpr int32 SANDAL_COLUMNS = 41;  // Samples across the strap, odd, so the middle of the foot is a sample

		void BuildSandalStrap(int32 side)
		{
			const FootGeometry& foot = feet[side];
			float length = foot.Length();
			if (length <= 0.05f || foot.outline.size() < 3 || foot.points.empty()) return;

			float frontU = SANDAL_FRONT_U;
			if (settings.upperStyle == EShoeUpperStyle::HeeledShoe)
			{
				float ballU = clamp(foot.ballX / length, SANDAL_BACK_U + 0.08f, SANDAL_FRONT_U);
				frontU = min(SANDAL_FRONT_U, ballU);
			}
			constexpr int32 NL = SANDAL_ROWS, NS = SANDAL_COLUMNS;
			float ys[NL][NS] = { { 0 } };
			float inner[NL][NS] = { { 0 } };
			for (int32 a = 0; a < NL; a++)
			{
				float u = Lerp(SANDAL_BACK_U, frontU, (float)a / (float)(NL - 1));
				float x = u * length;
				float yLow = 0, yHigh = 0;
				if (!OutlineSpan(foot, x, yLow, yHigh)) return;
				float soleTop = SoleTopZ(foot, u);

				// The sides of the foot in this slice
				float footLow = 1.0e9f, footHigh = -1.0e9f;
				for (const Vec3& p : foot.points)
				{
					Vec2 f = foot.ToFrame(p);
					if (fabsf(f.x - x) > 0.006f || p.z <= soleTop + 0.002f) continue;
					footLow = min(footLow, f.y);
					footHigh = max(footHigh, f.y);
				}
				if (footLow > footHigh) { footLow = yLow; footHigh = yHigh; }
				footLow = clamp(footLow, yLow, yHigh);
				footHigh = clamp(footHigh, yLow, yHigh);
				float middle = 0.5f * (footLow + footHigh);

				// The highest skin at each sample across
				float top[NS];
				bool known[NS];
				for (int32 j = 0; j < NS; j++)
				{
					float s = (float)j / (float)(NS - 1);
					float y = s <= 0.5f ? Lerp(yLow, middle, s / 0.5f) : Lerp(middle, yHigh, (s - 0.5f) / 0.5f);
					ys[a][j] = y;
					top[j] = -1.0e9f;
					for (const Vec3& p : foot.points)
					{
						Vec2 f = foot.ToFrame(p);
						if (fabsf(f.x - x) > 0.006f || fabsf(f.y - y) > 0.003f || p.z <= soleTop + 0.002f) continue;
						top[j] = max(top[j], p.z);
					}
					known[j] = top[j] > -1.0e8f;
				}
				// Fill samples with no skin from their known neighbours
				for (int32 j = 0; j < NS; j++)
				{
					if (known[j]) continue;
					int32 lo = j, hi = j;
					while (lo > 0 && !known[lo]) lo--;
					while (hi < NS - 1 && !known[hi]) hi++;
					if (known[lo] && known[hi]) top[j] = Lerp(top[lo], top[hi], hi > lo ? (float)(j - lo) / (float)(hi - lo) : 0.0f);
					else if (known[lo]) top[j] = top[lo];
					else if (known[hi]) top[j] = top[hi];
					else top[j] = soleTop;
				}
				// Smooth across, never dropping below the skin
				for (int32 pass = 0; pass < 2; pass++)
				{
					float sm[NS];
					for (int32 j = 0; j < NS; j++)
					{
						float avg = 0.25f * top[max(j - 1, 0)] + 0.5f * top[j] + 0.25f * top[min(j + 1, NS - 1)];
						sm[j] = max(top[j], avg);
					}
					for (int32 j = 0; j < NS; j++) top[j] = sm[j];
				}

				float anchor = soleTop - SANDAL_SINK;
				for (int32 j = 0; j < NS; j++)
				{
					float y = ys[a][j];
					float z = top[j] + SANDAL_CLEARANCE;
					if (y < footLow) z = Lerp(z, anchor, clamp((footLow - y) / max(footLow - yLow, 1.0e-5f), 0.0f, 1.0f));
					else if (y > footHigh) z = Lerp(z, anchor, clamp((y - footHigh) / max(yHigh - footHigh, 1.0e-5f), 0.0f, 1.0f));
					inner[a][j] = z;
				}
			}

			// Smooth along the strap, never dropping below the fitted underside
			{
				float sm[NL][NS];
				for (int32 a = 0; a < NL; a++)
				{
					for (int32 j = 0; j < NS; j++)
					{
						float avg = 0.25f * inner[max(a - 1, 0)][j] + 0.5f * inner[a][j] + 0.25f * inner[min(a + 1, NL - 1)][j];
						sm[a][j] = max(inner[a][j], avg);
					}
				}
				for (int32 a = 0; a < NL; a++) for (int32 j = 0; j < NS; j++) inner[a][j] = sm[a][j];
			}

			Vec3 under[NL][NS];
			Vec3 over[NL][NS];
			for (int32 a = 0; a < NL; a++)
			{
				float u = Lerp(SANDAL_BACK_U, frontU, (float)a / (float)(NL - 1));
				for (int32 j = 0; j < NS; j++) under[a][j] = foot.FromFrame(u * length, ys[a][j], inner[a][j]);
			}
			// Outer surface: offset outward along the underside's normal by the thickness
			for (int32 a = 0; a < NL; a++)
			{
				for (int32 j = 0; j < NS; j++)
				{
					Vec3 du = under[min(a + 1, NL - 1)][j] - under[max(a - 1, 0)][j];
					Vec3 ds = under[a][min(j + 1, NS - 1)] - under[a][max(j - 1, 0)];
					Vec3 n = NormalizeOr(Cross(du, ds), foot.up);
					// Up over the foot, turning outward on the steep drop outside each side of the foot
					float out = j < NS / 2 ? -1.0f : j > NS / 2 ? 1.0f : 0.0f;
					float edge = clamp((fabsf(ys[a][j] - 0.5f * (ys[a][0] + ys[a][NS - 1])) / max(0.5f * (ys[a][NS - 1] - ys[a][0]), 1.0e-5f) - 0.6f) / 0.4f, 0.0f, 1.0f);
					Vec3 away = NormalizeOr(foot.up + foot.lateral * (out * edge), foot.up);
					if (Dot(n, away) < 0) n = -n;
					over[a][j] = under[a][j] + n * SANDAL_THICKNESS;
				}
			}

			for (int32 a = 0; a < NL - 1; a++)
			{
				for (int32 j = 0; j < NS - 1; j++)
				{
					AddUpperQuad(over[a][j], over[a + 1][j], over[a + 1][j + 1], over[a][j + 1], side, UPPER_OUTER);
					AddUpperQuad(under[a][j], under[a][j + 1], under[a + 1][j + 1], under[a + 1][j], side, UPPER_INNER);
				}
			}
			// Front and back edge caps
			for (int32 j = 0; j < NS - 1; j++)
			{
				AddUpperQuad(over[0][j], over[0][j + 1], under[0][j + 1], under[0][j], side, UPPER_RIM);
				AddUpperQuad(over[NL - 1][j], under[NL - 1][j], under[NL - 1][j + 1], over[NL - 1][j + 1], side, UPPER_RIM);
			}
			// End caps, buried in the sole
			for (int32 a = 0; a < NL - 1; a++)
			{
				AddUpperQuad(over[a][0], under[a][0], under[a + 1][0], over[a + 1][0], side, UPPER_RIM);
				AddUpperQuad(over[a][NS - 1], over[a + 1][NS - 1], under[a + 1][NS - 1], under[a][NS - 1], side, UPPER_RIM);
			}
		}

		// ---- Boot: the closed shoe, with a shaft fitted to the lower leg rising from the ankle collar to the boot height, topped by the folded AO rim ----

		static constexpr float BOOT_CLEARANCE = 0.0055f;      // How far outside the measured lower leg each shaft generator stands, metres
		static constexpr float BOOT_CLEARANCE_RAMP = 0.020f;  // Height above the top of the collar edge over which clearance ramps from 0 to BOOT_CLEARANCE
		static constexpr float BOOT_SLICE_STEP = 0.0025f;     // Vertical spacing of horizontal leg mesh slices, metres
		static constexpr float BOOT_RING_SPACING = 0.015f;    // Vertical spacing of the shaft rings, metres
		static constexpr int32 BOOT_MAX_RINGS = 28;
		static constexpr float BOOT_JOIN_COLLAR_HEIGHT = 0.0254f;    // 1 inch tall collar band above the shoe-to-shaft join, metres
		static constexpr float BOOT_JOIN_COLLAR_THICKNESS = 0.0035f; // How far the collar band stands outside the shaft, metres
		static constexpr float BOOT_JOIN_COLLAR_BEVEL = 0.0025f;     // Rounded bevel at the bottom and top edges of the collar band, metres
		static constexpr float BOOT_JOIN_COLLAR_TUCK = 0.0020f;      // Overlap tuck into the shaft/join at bottom and top of the collar band, metres
		std::vector<Vec3> collarEdge[2];        // Bind model space of the fitted ankle collar edge of each foot, as the raised quarters left it
		float bootTopZ[2] = { 0, 0 };           // Bind z of the top ring of the boot shaft, per foot
		BootOpening bootOpenings[2];            // Bind-pose top opening of each boot shaft, for tucking trousers inside the rim
		float wellingtonAnkleZ[2] = { 0, 0 };   // Bind z of the Wellington ankle transition ring, per foot
		size_t bootShaftStartCorner[2] = { 0, 0 }; // Corner range of the emitted boot shaft quads in bindCorners, per foot
		size_t bootShaftEndCorner[2] = { 0, 0 };

		bool IsBootShaftCorner(size_t c, int32 side) const
		{
			return side >= 0 && side < 2 && c >= bootShaftStartCorner[side] && c < bootShaftEndCorner[side];
		}

		struct LegSliceSegment
		{
			Vec2 a;
			Vec2 b;
		};

		// Horizontal slice of the wearer's nearby leg triangles at height z, in foot-frame xy
		static void SliceLegAtZ(const std::vector<FootGeometry::LegTriangle>& tris, float z, std::vector<LegSliceSegment>& out)
		{
			for (const FootGeometry::LegTriangle& tri : tris)
			{
				float minZ = min(tri.a.z, min(tri.b.z, tri.c.z));
				float maxZ = max(tri.a.z, max(tri.b.z, tri.c.z));
				if (z < minZ || z > maxZ) continue;
				const Vec3* v[3] = { &tri.a, &tri.b, &tri.c };
				Vec2 hit[2] = { Vec2{ 0, 0 }, Vec2{ 0, 0 } };
				int32 hitCount = 0;
				for (int32 e = 0; e < 3 && hitCount < 2; e++)
				{
					const Vec3& p0 = *v[e];
					const Vec3& p1 = *v[(e + 1) % 3];
					if (p0.z == p1.z) continue;
					if ((p0.z - z) * (p1.z - z) <= 0.0f)
					{
						float frac = (z - p0.z) / (p1.z - p0.z);
						hit[hitCount++] = Vec2{ p0.x + (p1.x - p0.x) * frac, p0.y + (p1.y - p0.y) * frac };
					}
				}
				if (hitCount == 2)
				{
					out.push_back(LegSliceSegment{ hit[0], hit[1] });
				}
			}
		}

		// Nearest ray hit along each column direction on one horizontal leg slice (clipped to x <= xLimit), updating bestR with the maximum across nearby slices
		static void AccumulateSliceRayRadii(const LegSliceSegment* segs, size_t segCount, const Vec2& centre, const Vec2* dirs, size_t dirCount, float xLimit, float* bestR, std::vector<float>& minT)
		{
			if (segCount == 0) return;
			for (size_t k = 0; k < dirCount; k++) minT[k] = 1.0e9f;
			for (size_t i = 0; i < segCount; i++)
			{
				Vec2 a = segs[i].a;
				Vec2 b = segs[i].b;
				if (a.x > xLimit && b.x > xLimit) continue;
				if (a.x > xLimit)
				{
					float f = (xLimit - a.x) / (b.x - a.x);
					a = a + (b - a) * f;
				}
				else if (b.x > xLimit)
				{
					float f = (xLimit - b.x) / (a.x - b.x);
					b = b + (a - b) * f;
				}
				double ex = (double)b.x - (double)a.x;
				double ey = (double)b.y - (double)a.y;
				double qx = (double)a.x - (double)centre.x;
				double qy = (double)a.y - (double)centre.y;
				double qCrossE = qx * ey - qy * ex;
				for (size_t k = 0; k < dirCount; k++)
				{
					double dx = (double)dirs[k].x;
					double dy = (double)dirs[k].y;
					double den = dx * ey - dy * ex;
					if (fabs(den) <= 1.0e-12) continue;
					double t = qCrossE / den;
					if (t <= 1.0e-6 || t >= 0.14) continue;
					double sParam = (dx * qy - dy * qx) / den;
					if (sParam < -1.0e-9 || sParam > 1.0 + 1.0e-9) continue;
					if ((float)t < minT[k]) minT[k] = (float)t;
				}
			}
			for (size_t k = 0; k < dirCount; k++)
			{
				if (minT[k] < 1.0e8f && minT[k] > bestR[k]) bestR[k] = minT[k];
			}
		}

		static float ParamDistSq(const UpperParam& a, const UpperParam& b)
		{
			float du = a.u - b.u;
			float ds = a.s - b.s;
			return du * du + ds * ds;
		}

		// Extends the closed shoe upper upward from its exact clipped collar boundary into a leg-fitted shaft as UPPER_OUTER,
		// sharing every collar edge vertex with EmitUpperCell (no T-junctions or gaps), and places the folded AO rim at the top opening
		void BuildBootShaft(const UpperGrid& g, int32 side)
		{
			const FootGeometry& foot = feet[side];
			collarEdge[side].clear();
			bootShaftStartCorner[side] = 0;
			bootShaftEndCorner[side] = 0;

			// Chain the exact clipped collar segments emitted by EmitUpperCell into the longest closed loop
			std::vector<UpperParam> chain;
			const size_t nSeg = collarSegments.size();
			if (nSeg >= 3)
			{
				constexpr float MATCH_TOL_SQ = 2.0e-4f * 2.0e-4f;
				std::vector<uint8> used(nSeg, 0);
				for (size_t start = 0; start < nSeg; start++)
				{
					if (used[start]) continue;
					std::vector<UpperParam> run;
					run.push_back(collarSegments[start].a);
					run.push_back(collarSegments[start].b);
					used[start] = 1;
					bool closed = false;
					for (size_t guard = 0; guard <= nSeg; guard++)
					{
						size_t bestIdx = nSeg;
						float bestDist = MATCH_TOL_SQ;
						bool flipSeg = false;
						const UpperParam& tail = run.back();
						for (size_t k = 0; k < nSeg; k++)
						{
							if (used[k]) continue;
							float dA = ParamDistSq(collarSegments[k].a, tail);
							if (dA < bestDist) { bestDist = dA; bestIdx = k; flipSeg = false; }
							float dB = ParamDistSq(collarSegments[k].b, tail);
							if (dB < bestDist) { bestDist = dB; bestIdx = k; flipSeg = true; }
						}
						if (bestIdx == nSeg) break;
						used[bestIdx] = 1;
						run.push_back(flipSeg ? collarSegments[bestIdx].a : collarSegments[bestIdx].b);
						if (run.size() > 3 && ParamDistSq(run.back(), run.front()) < MATCH_TOL_SQ)
						{
							run.pop_back();
							closed = true;
							break;
						}
					}
					if (!closed)
					{
						for (size_t guard = 0; guard <= nSeg; guard++)
						{
							size_t bestIdx = nSeg;
							float bestDist = MATCH_TOL_SQ;
							bool flipSeg = false;
							const UpperParam& head = run.front();
							for (size_t k = 0; k < nSeg; k++)
							{
								if (used[k]) continue;
								float dA = ParamDistSq(collarSegments[k].a, head);
								if (dA < bestDist) { bestDist = dA; bestIdx = k; flipSeg = false; }
								float dB = ParamDistSq(collarSegments[k].b, head);
								if (dB < bestDist) { bestDist = dB; bestIdx = k; flipSeg = true; }
							}
							if (bestIdx == nSeg) break;
							used[bestIdx] = 1;
							run.insert(run.begin(), flipSeg ? collarSegments[bestIdx].a : collarSegments[bestIdx].b);
							if (run.size() > 3 && ParamDistSq(run.back(), run.front()) < MATCH_TOL_SQ)
							{
								run.pop_back();
								closed = true;
								break;
							}
						}
					}
					if (closed && run.size() > chain.size()) chain.swap(run);
				}
			}
			// Fallback if collarSegments failed to close: use the fitted collar polygon or the default oval so the shaft is never dropped
			if (chain.size() < 3)
			{
				chain.clear();
				if (collarPoly.size() >= 3)
				{
					for (const Vec2& p : collarPoly) chain.push_back(UpperParam{ p.x, p.y });
				}
				else
				{
					float growFallback = clamp((settings.collarHeight - 0.055f) / 0.065f, -1.0f, 1.0f);
					float halfWidth = 0.26f + 0.05f * growFallback;
					float throatFallback = 0.46f + 0.05f * growFallback;
					float backFallback = 0.10f - 0.02f * growFallback;
					float cu = 0.5f * (backFallback + throatFallback);
					float ru = 0.5f * (throatFallback - backFallback);
					for (int32 k = 0; k < COLLAR_BINS; k++)
					{
						float a = 6.2831853f * (float)k / (float)COLLAR_BINS;
						chain.push_back(UpperParam{ cu + ru * cosf(a), 0.5f + halfWidth * sinf(a) });
					}
				}
			}

			const size_t n = chain.size();
			std::vector<Vec3> base(n, Vec3{ 0, 0, 0 });
			std::vector<Vec2> baseFrame(n, Vec2{ 0, 0 });
			for (size_t k = 0; k < n; k++)
			{
				base[k] = SurfaceAt(g, chain[k].u, chain[k].s, false);
				baseFrame[k] = foot.ToFrame(base[k]);
			}

			// Ensure counter-clockwise winding in foot-frame xy (seen from above)
			float signedArea = 0.0f;
			for (size_t k = 0; k < n; k++)
			{
				const Vec2& p0 = baseFrame[k];
				const Vec2& p1 = baseFrame[(k + 1) % n];
				signedArea += p0.x * p1.y - p1.x * p0.y;
			}
			if (signedArea < 0.0f)
			{
				std::reverse(base.begin(), base.end());
				std::reverse(baseFrame.begin(), baseFrame.end());
			}

			collarEdge[side] = base;

			Vec2 centre = collarCentre[side];
			if (collarLoop[side].size() < 3)
			{
				centre = Vec2{ 0, 0 };
				for (size_t k = 0; k < n; k++) centre = centre + baseFrame[k];
				centre = centre * (1.0f / (float)n);
				collarCentre[side] = centre;
			}

			float baseMeanZ = 0.0f;
			float baseMaxZ = -1.0e9f;
			for (size_t k = 0; k < n; k++)
			{
				baseMeanZ += base[k].z;
				baseMaxZ = max(baseMaxZ, base[k].z);
			}
			baseMeanZ /= (float)n;

			float soleTop = SoleTopZ(foot, 0.28f);
			float zTop = max(soleTop + max(settings.collarHeight + 0.02f, settings.bootHeight), baseMaxZ + 0.02f);
			bootTopZ[side] = zTop;
			float span = max(zTop - baseMeanZ, 0.02f);
			int32 segments = clamp((int32)ceilf(span / BOOT_RING_SPACING), 4, BOOT_MAX_RINGS);

			// Front limit at the ankle ignores the instep; above the ankle it opens so a forward-leaning shin is not clipped
			float grow = clamp((settings.collarHeight - 0.055f) / 0.065f, -1.0f, 1.0f);
			float throat = 0.46f + 0.05f * grow;
			float throatX = foot.ToFrame(SurfaceAt(g, throat, 0.5f, false)).x + 0.004f;

			// Fixed per-column horizontal direction from the shaft centre and collar radius r0
			std::vector<Vec2> colDir(n, Vec2{ 1, 0 });
			std::vector<float> colR0(n, 0.0f);
			for (size_t k = 0; k < n; k++)
			{
				Vec2 q = baseFrame[k] - centre;
				float r0 = Length(q);
				colDir[k] = r0 > 1.0e-6f ? q * (1.0f / r0) : Vec2{ 1, 0 };
				colR0[k] = r0;
			}

			// Slice the wearer's leg triangles every BOOT_SLICE_STEP from baseMaxZ - step to zTop + step
			const int32 zCount = max((int32)floorf((zTop - baseMaxZ + 1.0e-6f) / BOOT_SLICE_STEP) + 1, 1);
			const int32 sliceCount = zCount + 2;
			std::vector<LegSliceSegment> sliceSegs;
			std::vector<size_t> sliceOffsets((size_t)(sliceCount + 1), 0);
			sliceSegs.reserve((size_t)sliceCount * 48);
			for (int32 j = 0; j < sliceCount; j++)
			{
				sliceOffsets[(size_t)j] = sliceSegs.size();
				float zz = baseMaxZ + (float)(j - 1) * BOOT_SLICE_STEP;
				SliceLegAtZ(foot.legTriangles, zz, sliceSegs);
			}
			sliceOffsets[(size_t)sliceCount] = sliceSegs.size();

			// Straight generator per column: r(z) = r0 + slope * (z - base[k].z), using the smallest slope that clears the leg plus ramped clearance
			std::vector<float> colSlope(n, 0.0f);
			std::vector<uint8> colHasSlope(n, 0);
			std::vector<float> bestLegR(n, -1.0f);
			std::vector<float> minT(n, 1.0e9f);
			for (int32 i = 0; i < zCount; i++)
			{
				float z = baseMaxZ + (float)i * BOOT_SLICE_STEP;
				float xLimit = throatX + 0.06f * Maths::SmoothStep01((z - baseMaxZ) / 0.05f);
				float clearance = BOOT_CLEARANCE * clamp((z - baseMaxZ) / BOOT_CLEARANCE_RAMP, 0.0f, 1.0f);
				for (size_t k = 0; k < n; k++) bestLegR[k] = -1.0f;
				for (int32 j = i; j <= i + 2; j++)
				{
					size_t off = sliceOffsets[(size_t)j];
					size_t cnt = sliceOffsets[(size_t)(j + 1)] - off;
					if (cnt > 0) AccumulateSliceRayRadii(&sliceSegs[off], cnt, centre, colDir.data(), n, xLimit, bestLegR.data(), minT);
				}
				for (size_t k = 0; k < n; k++)
				{
					float dzCol = z - base[k].z;
					if (bestLegR[k] < 0.0f || dzCol < 0.005f) continue;
					float slope = (bestLegR[k] + clearance - colR0[k]) / dzCol;
					if (!colHasSlope[k] || slope > colSlope[k])
					{
						colSlope[k] = slope;
						colHasSlope[k] = 1;
					}
				}
			}

			// Shaft rings: ring 0 stays on the exact collar edge; every column rises in a straight line in height to zTop
			std::vector<Vec3> rings((size_t)(segments + 1) * n, Vec3{ 0, 0, 0 });
			for (size_t k = 0; k < n; k++) rings[k] = base[k];
			for (int32 r = 1; r <= segments; r++)
			{
				float t = (float)r / (float)segments;
				for (size_t k = 0; k < n; k++)
				{
					float z = Lerp(base[k].z, zTop, t);
					float radius = max(colR0[k] + colSlope[k] * (z - base[k].z), 0.005f);
					Vec2 p = centre + colDir[k] * radius;
					rings[(size_t)r * n + k] = foot.FromFrame(p.x, p.y, z);
				}
			}

			// Emit the shaft as UPPER_OUTER (same mesh and layer as the shoe upper, no inner lining down the closed shaft)
			bootShaftStartCorner[side] = bindCorners.size();
			for (int32 r = 0; r < segments; r++)
			{
				for (size_t k = 0; k < n; k++)
				{
					size_t m = (k + 1) % n;
					Vec3 a = rings[(size_t)r * n + k];
					Vec3 b = rings[(size_t)r * n + m];
					Vec3 c = rings[(size_t)(r + 1) * n + m];
					Vec3 d = rings[(size_t)(r + 1) * n + k];
					AddUpperQuad(a, b, c, d, side, UPPER_OUTER);
				}
			}
			bootShaftEndCorner[side] = bindCorners.size();

			// 1-inch collar band wrapped around the shaft above the shoe-to-shaft join
			BuildBootJoinCollar(foot, base.data(), colDir.data(), colR0.data(), colSlope.data(), n, centre, baseMaxZ, zTop, side);

			// Folded AO collar rim at the top opening of the boot
			BuildBootTopRim(foot, &rings[(size_t)segments * n], n, centre, side);
		}

		// Closed 1-inch collar band of the boot material wrapped around the shaft just above the join to hide it
		void BuildBootJoinCollar(const FootGeometry& foot, const Vec3* base, const Vec2* colDir, const float* colR0, const float* colSlope, size_t n, const Vec2& centre, float baseMaxZ, float zTop, int32 side)
		{
			if (n < 3) return;
			const float maxBandHeight = max(zTop - baseMaxZ - 0.006f, 0.008f);
			const float bandHeight = min(BOOT_JOIN_COLLAR_HEIGHT, maxBandHeight);
			const float bevel = min(BOOT_JOIN_COLLAR_BEVEL, bandHeight * 0.2f);
			constexpr int32 PROFILE = 7;
			const float dzProfile[PROFILE] =
			{
				-BOOT_JOIN_COLLAR_TUCK,
				0.0f,
				bevel,
				0.5f * bandHeight,
				bandHeight - bevel,
				bandHeight,
				bandHeight + BOOT_JOIN_COLLAR_TUCK
			};
			const float drProfile[PROFILE] =
			{
				-0.0005f,
				BOOT_JOIN_COLLAR_THICKNESS * 0.85f,
				BOOT_JOIN_COLLAR_THICKNESS,
				BOOT_JOIN_COLLAR_THICKNESS,
				BOOT_JOIN_COLLAR_THICKNESS,
				BOOT_JOIN_COLLAR_THICKNESS * 0.85f,
				-0.0005f
			};
			const float upProfile[PROFILE] = { -0.7f, -0.35f, 0.0f, 0.0f, 0.0f, 0.35f, 0.7f };
			const float aoProfile[PROFILE] = { 0.78f, 0.94f, 1.0f, 1.0f, 1.0f, 0.96f, 0.78f };

			std::vector<Vec3> bandRings(n * PROFILE, Vec3{ 0, 0, 0 });
			std::vector<Vec3> bandRef(n * PROFILE, Vec3{ 0, 0, 1 });
			for (size_t p = 0; p < n; p++)
			{
				Vec3 outward = NormalizeOr(foot.forward * colDir[p].x + foot.lateral * colDir[p].y, foot.forward);
				for (int32 k = 0; k < PROFILE; k++)
				{
					float dz = dzProfile[k];
					float z = base[p].z + dz;
					float radius = max(colR0[p] + colSlope[p] * dz + drProfile[k], 0.005f);
					Vec2 xy = centre + colDir[p] * radius;
					bandRings[p * PROFILE + (size_t)k] = foot.FromFrame(xy.x, xy.y, z);
					bandRef[p * PROFILE + (size_t)k] = NormalizeOr(outward + foot.up * upProfile[k], outward);
				}
			}
			for (size_t p = 0; p < n; p++)
			{
				size_t q = (p + 1) % n;
				for (int32 k = 0; k + 1 < PROFILE; k++)
				{
					Vec3 a = bandRings[p * PROFILE + (size_t)k];
					Vec3 b = bandRings[q * PROFILE + (size_t)k];
					Vec3 c = bandRings[q * PROFILE + (size_t)k + 1];
					Vec3 d = bandRings[p * PROFILE + (size_t)k + 1];
					Vec3 ra = bandRef[p * PROFILE + (size_t)k] + bandRef[q * PROFILE + (size_t)k];
					Vec3 rb = bandRef[p * PROFILE + (size_t)k + 1] + bandRef[q * PROFILE + (size_t)k + 1];
					float ao0 = aoProfile[k], ao1 = aoProfile[k + 1];
					AddBeadTriangleAO(a, b, c, side, ra, ao0, ao0, ao1);
					AddBeadTriangleAO(a, c, d, side, rb, ao0, ao1, ao1);
				}
			}
		}

		// The folded AO rim of the shoe, on the top ring of the boot shaft: the same profile, AO darkening and matte inner lip
		void BuildBootTopRim(const FootGeometry& foot, const Vec3* top, size_t n, const Vec2& centre, int32 side)
		{
			if (n < 3) { return; }
			if (side == 0 || side == 1)
			{
				Vec2 polyCentre{ 0.0f, 0.0f };
				float avgZ = 0.0f;
				for (size_t p = 0; p < n; p++)
				{
					polyCentre.x += top[p].x;
					polyCentre.y += top[p].y;
					avgZ += top[p].z;
				}
				float invN = 1.0f / (float)n;
				polyCentre.x *= invN;
				polyCentre.y *= invN;
				avgZ *= invN;

				float meanR = 0.0f;
				for (size_t p = 0; p < n; p++)
				{
					float dx = top[p].x - polyCentre.x;
					float dy = top[p].y - polyCentre.y;
					meanR += sqrtf(dx * dx + dy * dy);
				}
				meanR *= invN;

				BootOpening opening;
				opening.active = true;
				opening.centre = Vec3{ polyCentre.x, polyCentre.y, avgZ };
				opening.rimZ = avgZ;
				opening.shoulderTopZ = avgZ + AO_SHOULDER;
				opening.innerLipZ = avgZ + AO_SHOULDER - AO_DROP;
				constexpr float TWO_PI = 6.28318530718f;
				for (int32 k = 0; k < BootOpening::SAMPLE_COUNT; k++)
				{
					float theta = TWO_PI * ((float)k / (float)BootOpening::SAMPLE_COUNT);
					Vec2 dir{ cosf(theta), sinf(theta) };
					float bestT = FLT_MAX;
					for (size_t p = 0; p < n; p++)
					{
						size_t q = (p + 1) % n;
						Vec2 a{ top[p].x - polyCentre.x, top[p].y - polyCentre.y };
						Vec2 b{ top[q].x - polyCentre.x, top[q].y - polyCentre.y };
						Vec2 e{ b.x - a.x, b.y - a.y };
						float denom = dir.x * e.y - dir.y * e.x;
						if (fabsf(denom) <= 1.0e-8f) continue;
						float tRay = (a.x * e.y - a.y * e.x) / denom;
						float sSeg = (a.x * dir.y - a.y * dir.x) / denom;
						if (tRay > 0.0f && sSeg >= -1.0e-4f && sSeg <= 1.0f + 1.0e-4f && tRay < bestT)
						{
							bestT = tRay;
						}
					}
					opening.outerRadius[k] = bestT < FLT_MAX ? bestT : meanR;
				}
				bootOpenings[side] = opening;
			}
			constexpr int32 PROFILE = AO_ARC + 2 + AO_FOLD;
			std::vector<Vec3> rings(n * PROFILE, Vec3{ 0, 0, 0 });
			std::vector<Vec3> ringRef(n * PROFILE, Vec3{ 0, 0, 1 });
			std::vector<Vec3> ringOut(n, Vec3{ 0, 0, 0 });
			std::vector<Vec3> ringTan(n, Vec3{ 1, 0, 0 });
			float profileAO[PROFILE];
			for (int32 k = 0; k < PROFILE; k++)
			{
				if (k <= 1) profileAO[k] = 1.0f;
				else if (k < 2 + AO_ARC) profileAO[k] = Lerp(1.0f, 0.8f, (float)(k - 1) / (float)AO_ARC);
				else profileAO[k] = Lerp(0.8f, AO_DARK, (float)(k - 1 - AO_ARC) / (float)AO_FOLD);
			}
			Vec3 c3 = foot.FromFrame(centre.x, centre.y, 0.0f);
			for (size_t p = 0; p < n; p++)
			{
				Vec3 o = top[p];
				size_t prev = p > 0 ? p - 1 : n - 1;
				size_t next = p + 1 < n ? p + 1 : 0;
				for (size_t step = 1; step < n / 2 && LengthSq(top[next] - top[prev]) < 1.0e-8f; step++)
				{
					prev = prev > 0 ? prev - 1 : n - 1;
					next = next + 1 < n ? next + 1 : 0;
				}
				Vec3 tangent = NormalizeOr(top[next] - top[prev], foot.forward);
				ringTan[p] = tangent;
				Vec3 outward = o - c3;
				outward = outward - foot.up * Dot(outward, foot.up);
				outward = outward - tangent * Dot(outward, tangent);
				outward = NormalizeOr(outward, NormalizeOr(Cross(tangent, foot.up), foot.forward));
				Vec3 flat = o - c3;
				flat = flat - foot.up * Dot(flat, foot.up);
				if (Dot(outward, flat) < 0) outward = -outward;
				ringOut[p] = outward;
				Vec3 up = foot.up;
				size_t w = p * PROFILE;
				rings[w + 0] = o - up * AO_SKIRT;
				rings[w + 1] = o;
				constexpr float HALF_PI = 1.5707963f;
				for (int32 k = 1; k <= AO_ARC; k++)
				{
					float t = HALF_PI * (float)k / (float)AO_ARC;
					rings[w + 1 + (size_t)k] = o + outward * (AO_SHOULDER * cosf(t)) + up * (AO_SHOULDER * sinf(t));
				}
				Vec3 shoulderTop = o + up * AO_SHOULDER;
				for (int32 k = 1; k <= AO_FOLD; k++)
				{
					float t = (float)k / (float)AO_FOLD;
					rings[w + 1 + AO_ARC + (size_t)k] = shoulderTop - outward * (AO_INWARD * t) - up * (AO_DROP * t * t);
				}
				for (int32 k = 1; k <= AO_ARC; k++) rings[w + 1 + (size_t)k] = rings[w + 1 + (size_t)k] - outward * AO_SHOULDER;
				for (int32 k = 1; k <= AO_FOLD; k++) rings[w + 1 + AO_ARC + (size_t)k] = rings[w + 1 + AO_ARC + (size_t)k] - outward * AO_SHOULDER;
			}
			for (size_t p = 0; p < n; p++)
			{
				for (int32 k = 0; k < PROFILE; k++)
				{
					int32 ka = max(k - 1, 0), kb = min(k + 1, PROFILE - 1);
					Vec3 d = rings[p * PROFILE + (size_t)kb] - rings[p * PROFILE + (size_t)ka];
					Vec3 nrm = Cross(ringTan[p], d);
					nrm = nrm - ringTan[p] * Dot(nrm, ringTan[p]);
					nrm = NormalizeOr(nrm, foot.up);
					float upness = Dot(nrm, foot.up);
					bool faceOutward = k == 0;
					if (fabsf(upness) > 0.05f && !faceOutward) { if (upness < 0) nrm = -nrm; }
					else if (faceOutward) { if (Dot(nrm, ringOut[p]) < 0) nrm = -nrm; }
					else if (Dot(nrm, ringOut[p]) > 0) nrm = -nrm;
					ringRef[p * PROFILE + (size_t)k] = nrm;
				}
			}
			for (size_t p = 0; p < n; p++)
			{
				size_t q = (p + 1) % n;
				for (int32 k = 0; k + 1 < PROFILE; k++)
				{
					Vec3 a = rings[p * PROFILE + (size_t)k], b = rings[q * PROFILE + (size_t)k];
					Vec3 c = rings[q * PROFILE + (size_t)k + 1], d = rings[p * PROFILE + (size_t)k + 1];
					Vec3 ra = ringRef[p * PROFILE + (size_t)k] + ringRef[q * PROFILE + (size_t)k];
					Vec3 rb = ringRef[p * PROFILE + (size_t)k + 1] + ringRef[q * PROFILE + (size_t)k + 1];
					float ao0 = profileAO[k], ao1 = profileAO[k + 1];
					AddBeadTriangleAO(a, b, c, side, ra, ao0, ao0, ao1);
					AddBeadTriangleAO(a, c, d, side, rb, ao0, ao1, ao1);
				}
			}
		}

		static bool IsWellingtonLike(EShoeUpperStyle style)
		{
			return style == EShoeUpperStyle::Wellington || style == EShoeUpperStyle::Sabaton;
		}

		static bool IsBoningRiser(uint8 g)
		{
			return g >= 2 && g < 64;
		}

		// Builds a Wellington (or knight's plate Sabaton derived from the Wellington) as one continuous closed-loop surface
		// from the sole outline over the toe cap, vamp, instep and heel, transitioning C1-smoothly at the ankle into a leg-fitted shaft
		void BuildWellington(int32 side)
		{
			const FootGeometry& foot = feet[side];
			collarEdge[side].clear();
			bootShaftStartCorner[side] = 0;
			bootShaftEndCorner[side] = 0;
			if (foot.outline.size() < 3) return;

			std::vector<Vec2> soleLoop = foot.outline;
			if (soleLoop.size() < 32) soleLoop = ResampleClosedEvenly(soleLoop, 64);
			const size_t n = soleLoop.size();

			// Ensure counter-clockwise winding in foot-frame xy (seen from above)
			float signedArea = 0.0f;
			for (size_t k = 0; k < n; k++)
			{
				const Vec2& p0 = soleLoop[k];
				const Vec2& p1 = soleLoop[(k + 1) % n];
				signedArea += p0.x * p1.y - p1.x * p0.y;
			}
			if (signedArea < 0.0f) std::reverse(soleLoop.begin(), soleLoop.end());

			const float length = max(foot.Length(), 0.01f);
			const float x0 = -SOLE_MARGIN;
			const float spanX = length + 2.0f * SOLE_MARGIN;
			std::vector<float> soleZ(n, foot.lowestZ);
			for (size_t k = 0; k < n; k++)
			{
				float uk = clamp((soleLoop[k].x - x0) / spanX, 0.0f, 1.0f);
				soleZ[k] = SoleTopZ(foot, uk);
			}

			const float soleTopRef = SoleTopZ(foot, 0.28f);
			const float zTop = soleTopRef + max(0.08f, settings.bootHeight);
			bootTopZ[side] = zTop;

			float ankleJointZ = (foot.footBone >= 0 && foot.ankleBindOrigin.z > soleTopRef + 0.035f && foot.ankleBindOrigin.z < soleTopRef + 0.16f)
				? foot.ankleBindOrigin.z
				: (soleTopRef + 0.085f);
			float zAnkle = clamp(ankleJointZ + 0.018f, soleTopRef + 0.060f, soleTopRef + 0.130f);
			if (zAnkle > zTop - 0.015f) zAnkle = soleTopRef + 0.65f * max(zTop - soleTopRef, 0.02f);
			wellingtonAnkleZ[side] = zAnkle;

			// Shaft centre in foot-frame xy: from the wearer's leg slice at zAnkle, falling back to the ankle bone
			Vec2 centre = foot.footBone >= 0 ? foot.ToFrame(foot.ankleBindOrigin) : Vec2{ 0.24f * length, 0.0f };
			{
				std::vector<LegSliceSegment> ankleSegs;
				SliceLegAtZ(foot.legTriangles, zAnkle, ankleSegs);
				if (ankleSegs.empty()) SliceLegAtZ(foot.legTriangles, zAnkle + 0.01f, ankleSegs);
				float minX = 1.0e9f, maxX = -1.0e9f, minY = 1.0e9f, maxY = -1.0e9f;
				int32 count = 0;
				const float maxAnkleX = 0.55f * length;
				for (const LegSliceSegment& seg : ankleSegs)
				{
					const Vec2 pts[2] = { seg.a, seg.b };
					for (int32 pIdx = 0; pIdx < 2; pIdx++)
					{
						if (pts[pIdx].x > maxAnkleX) continue;
						minX = min(minX, pts[pIdx].x);
						maxX = max(maxX, pts[pIdx].x);
						minY = min(minY, pts[pIdx].y);
						maxY = max(maxY, pts[pIdx].y);
						count++;
					}
				}
				if (count >= 4)
				{
					centre = Vec2{ 0.5f * (minX + maxX), 0.5f * (minY + maxY) };
				}
			}
			centre.x = clamp(centre.x, 0.12f * length, 0.42f * length);
			{
				float yLow = 0.0f, yHigh = 0.0f;
				if (OutlineSpan(foot, centre.x, yLow, yHigh))
				{
					float margin = min(0.012f, 0.25f * max(yHigh - yLow, 0.0f));
					centre.y = clamp(centre.y, yLow + margin, yHigh - margin);
				}
			}
			collarCentre[side] = centre;

			// Strictly monotonic angular correspondence from the sole outline to the shaft columns (zero twist, even spacing)
			constexpr float TWO_PI = 6.28318530718f;
			std::vector<float> thetaRay(n, 0.0f);
			for (size_t k = 0; k < n; k++)
			{
				thetaRay[k] = atan2f(soleLoop[k].y - centre.y, soleLoop[k].x - centre.x);
			}
			for (size_t k = 1; k < n; k++)
			{
				while (thetaRay[k] < thetaRay[k - 1]) thetaRay[k] += TWO_PI;
			}
			std::vector<Vec2> colDir(n, Vec2{ 1, 0 });
			for (size_t k = 0; k < n; k++)
			{
				float thetaUnif = thetaRay[0] + TWO_PI * ((float)k / (float)n);
				float thetaShaft = Lerp(thetaRay[k], thetaUnif, 0.45f);
				colDir[k] = Vec2{ cosf(thetaShaft), sinf(thetaShaft) };
			}

			// Ring counts: foot-to-ankle transition + leg-fitted tapered shaft
			constexpr int32 FOOT_RINGS = 16;
			const float shaftSpan = max(zTop - zAnkle, 0.015f);
			const int32 shaftRings = clamp((int32)ceilf(shaftSpan / BOOT_RING_SPACING), 4, BOOT_MAX_RINGS);
			const int32 totalRings = FOOT_RINGS + shaftRings;

			// Slice the wearer's leg triangles every BOOT_SLICE_STEP from zAnkle - step to zTop + step
			const int32 zCount = max((int32)floorf((zTop - zAnkle + 1.0e-6f) / BOOT_SLICE_STEP) + 1, 1);
			const int32 sliceCount = zCount + 2;
			std::vector<LegSliceSegment> sliceSegs;
			std::vector<size_t> sliceOffsets((size_t)(sliceCount + 1), 0);
			sliceSegs.reserve((size_t)sliceCount * 48);
			for (int32 j = 0; j < sliceCount; j++)
			{
				sliceOffsets[(size_t)j] = sliceSegs.size();
				float zz = zAnkle + (float)(j - 1) * BOOT_SLICE_STEP;
				SliceLegAtZ(foot.legTriangles, zz, sliceSegs);
			}
			sliceOffsets[(size_t)sliceCount] = sliceSegs.size();

			// Sample leg radii at each shaft ring height and fit a smooth tapered rubber-boot shaft
			constexpr float WELLINGTON_CLEARANCE_ANKLE = 0.008f;
			constexpr float WELLINGTON_CLEARANCE_TOP = 0.011f;
			constexpr float WELLINGTON_MIN_CLEARANCE = 0.0055f;
			constexpr float WELLINGTON_MIN_RADIUS = 0.025f;

			std::vector<float> legR((size_t)(shaftRings + 1) * n, WELLINGTON_MIN_RADIUS);
			std::vector<float> shaftR((size_t)(shaftRings + 1) * n, WELLINGTON_MIN_RADIUS + WELLINGTON_CLEARANCE_ANKLE);
			std::vector<float> bestR(n, -1.0f);
			std::vector<float> minT(n, 1.0e9f);

			for (int32 sr = 0; sr <= shaftRings; sr++)
			{
				float frac = (float)sr / (float)shaftRings;
				float zr = Lerp(zAnkle, zTop, frac);
				float xLimit = centre.x + Lerp(0.085f, 0.140f, Maths::SmoothStep01((zr - zAnkle) / 0.05f));
				int32 zIdx = clamp((int32)floorf((zr - zAnkle) / BOOT_SLICE_STEP + 0.5f), 0, zCount - 1);
				for (size_t k = 0; k < n; k++) bestR[k] = -1.0f;
				for (int32 j = zIdx; j <= zIdx + 2 && j < sliceCount; j++)
				{
					size_t off = sliceOffsets[(size_t)j];
					size_t cnt = sliceOffsets[(size_t)(j + 1)] - off;
					if (cnt > 0) AccumulateSliceRayRadii(&sliceSegs[off], cnt, centre, colDir.data(), n, xLimit, bestR.data(), minT);
				}

				// Fill any missed rays by circular interpolation between valid neighbours
				int32 validCount = 0;
				for (size_t k = 0; k < n; k++) if (bestR[k] > 0.0f) validCount++;
				if (validCount == 0)
				{
					for (size_t k = 0; k < n; k++) bestR[k] = 0.042f;
				}
				else if ((size_t)validCount < n)
				{
					for (size_t k = 0; k < n; k++)
					{
						if (bestR[k] > 0.0f) continue;
						size_t leftStep = 1, rightStep = 1;
						while (leftStep < n && bestR[(k + n - leftStep) % n] <= 0.0f) leftStep++;
						while (rightStep < n && bestR[(k + rightStep) % n] <= 0.0f) rightStep++;
						float rL = bestR[(k + n - leftStep) % n];
						float rR = bestR[(k + rightStep) % n];
						bestR[k] = Lerp(rL, rR, (float)leftStep / (float)(leftStep + rightStep));
					}
				}

				float clearance = Lerp(WELLINGTON_CLEARANCE_ANKLE, WELLINGTON_CLEARANCE_TOP, frac);
				for (size_t k = 0; k < n; k++)
				{
					float rMeasured = max(bestR[k], WELLINGTON_MIN_RADIUS);
					legR[(size_t)sr * n + k] = rMeasured;
					shaftR[(size_t)sr * n + k] = rMeasured + clearance;
				}
			}

			// Smooth the shaft radii circumferentially and vertically while guaranteeing clearance over the leg
			std::vector<float> tmpR(shaftR.size(), 0.0f);
			for (int32 pass = 0; pass < 4; pass++)
			{
				for (int32 sr = 0; sr <= shaftRings; sr++)
				{
					for (size_t k = 0; k < n; k++)
					{
						float prev = shaftR[(size_t)sr * n + (k + n - 1) % n];
						float cur = shaftR[(size_t)sr * n + k];
						float next = shaftR[(size_t)sr * n + (k + 1) % n];
						tmpR[(size_t)sr * n + k] = 0.25f * prev + 0.50f * cur + 0.25f * next;
					}
				}
				shaftR.swap(tmpR);
			}
			for (int32 pass = 0; pass < 3; pass++)
			{
				for (int32 sr = 0; sr <= shaftRings; sr++)
				{
					for (size_t k = 0; k < n; k++)
					{
						float cur = shaftR[(size_t)sr * n + k];
						if (sr == 0) tmpR[k] = 0.75f * cur + 0.25f * shaftR[n + k];
						else if (sr == shaftRings) tmpR[(size_t)sr * n + k] = 0.75f * cur + 0.25f * shaftR[(size_t)(sr - 1) * n + k];
						else tmpR[(size_t)sr * n + k] = 0.25f * shaftR[(size_t)(sr - 1) * n + k] + 0.50f * cur + 0.25f * shaftR[(size_t)(sr + 1) * n + k];
					}
				}
				shaftR.swap(tmpR);
			}
			for (size_t idx = 0; idx < shaftR.size(); idx++)
			{
				shaftR[idx] = max(shaftR[idx], legR[idx] + WELLINGTON_MIN_CLEARANCE + 0.001f);
			}
			for (int32 sr = 0; sr <= shaftRings; sr++)
			{
				for (size_t k = 0; k < n; k++)
				{
					float prev = shaftR[(size_t)sr * n + (k + n - 1) % n];
					float cur = shaftR[(size_t)sr * n + k];
					float next = shaftR[(size_t)sr * n + (k + 1) % n];
					tmpR[(size_t)sr * n + k] = max(0.25f * prev + 0.50f * cur + 0.25f * next, legR[(size_t)sr * n + k] + WELLINGTON_MIN_CLEARANCE);
				}
			}
			shaftR.swap(tmpR);

			// Outgoing shaft slope at the ankle ring, for C1 continuity between the foot-to-ankle surface and the shaft
			const float dzShaft0 = max(shaftSpan / (float)shaftRings, 0.005f);
			std::vector<float> colSlope(n, 0.0f);
			for (size_t k = 0; k < n; k++)
			{
				colSlope[k] = clamp((shaftR[n + k] - shaftR[k]) / dzShaft0, -0.35f, 0.35f);
			}

			// Build all rings (0..FOOT_RINGS for sole->ankle, FOOT_RINGS..totalRings for ankle->top) in foot-frame (x, y, z)
			std::vector<Vec3> ringsFrame((size_t)(totalRings + 1) * n, Vec3{ 0, 0, 0 });
			for (size_t k = 0; k < n; k++)
			{
				const Vec2 bXY = soleLoop[k];
				const float z0 = soleZ[k];
				const Vec2 aXY = centre + colDir[k] * shaftR[k];
				const float dz = max(zAnkle - z0, 0.02f);
				const Vec2 deltaP = aXY - bXY;
				const float horiz = clamp(Length(deltaP) / 0.12f, 0.0f, 1.0f);
				const float alpha0 = Lerp(1.15f, 2.15f, horiz);
				const Vec2 t1XY = colDir[k] * (colSlope[k] * dz);

				for (int32 r = 0; r <= FOOT_RINGS; r++)
				{
					float t = (float)r / (float)FOOT_RINGS;
					float h = t * t * (3.0f - 2.0f * t);
					float v = t + (alpha0 - 1.0f) * t * (1.0f - t) * (1.0f - t);
					Vec2 pXY = bXY + deltaP * h + t1XY * (t * t * (t - 1.0f));
					float archBoost = settings.toeCapArch * horiz * 4.0f * t * (1.0f - t) * (1.0f - t);
					float pz = z0 + dz * v + archBoost;
					ringsFrame[(size_t)r * n + k] = Vec3{ pXY.x, pXY.y, pz };
				}
				for (int32 sr = 1; sr <= shaftRings; sr++)
				{
					float zr = Lerp(zAnkle, zTop, (float)sr / (float)shaftRings);
					Vec2 pXY = centre + colDir[k] * shaftR[(size_t)sr * n + k];
					ringsFrame[(size_t)(FOOT_RINGS + sr) * n + k] = Vec3{ pXY.x, pXY.y, zr };
				}
			}

			// Foot clearance pass: push the foot-to-ankle surface outward/upward in the (r, z) half-plane wherever any foot vertex comes too close
			constexpr float WELLINGTON_FOOT_CLEARANCE = 0.005f;
			auto applyFootClearance = [&](float targetClearance, bool smoothPush)
			{
				std::vector<float> pushR((size_t)(FOOT_RINGS + 1) * n, 0.0f);
				std::vector<float> pushZ((size_t)(FOOT_RINGS + 1) * n, 0.0f);
				for (const Vec3& pt : foot.points)
				{
					Vec2 qXY = foot.ToFrame(pt);
					float qz = pt.z;
					if (qz <= soleTopRef - 0.005f || qz >= zAnkle) continue;
					Vec2 rel = qXY - centre;
					float qr = Length(rel);
					if (qr < 1.0e-4f) continue;
					Vec2 qDir = rel * (1.0f / qr);

					// Find the two adjacent columns bracketing qDir at mid-foot height
					size_t bestK = 0;
					float bestDot = -2.0f;
					const size_t midRow = (size_t)(FOOT_RINGS / 2) * n;
					for (size_t k = 0; k < n; k++)
					{
						Vec2 cRel{ ringsFrame[midRow + k].x - centre.x, ringsFrame[midRow + k].y - centre.y };
						float cLen = Length(cRel);
						if (cLen < 1.0e-6f) continue;
						float d = Dot(cRel * (1.0f / cLen), qDir);
						if (d > bestDot) { bestDot = d; bestK = k; }
					}
					size_t kPrev = (bestK + n - 1) % n;
					size_t kNext = (bestK + 1) % n;
					Vec2 prevRel{ ringsFrame[midRow + kPrev].x - centre.x, ringsFrame[midRow + kPrev].y - centre.y };
					Vec2 nextRel{ ringsFrame[midRow + kNext].x - centre.x, ringsFrame[midRow + kNext].y - centre.y };
					float dotPrev = Length(prevRel) > 1.0e-6f ? Dot(prevRel * (1.0f / Length(prevRel)), qDir) : -2.0f;
					float dotNext = Length(nextRel) > 1.0e-6f ? Dot(nextRel * (1.0f / Length(nextRel)), qDir) : -2.0f;
					size_t kOther = dotNext >= dotPrev ? kNext : kPrev;
					float wOther = clamp((max(dotPrev, dotNext) + 1.0f) / max(bestDot + max(dotPrev, dotNext) + 2.0f, 1.0e-6f), 0.0f, 0.5f);
					float wBest = 1.0f - wOther;

					// Find closest segment along the interpolated 2D (r, z) profile of this column
					int32 bestSeg = -1;
					float bestDistSq = 1.0e9f;
					float bestSigned = -1.0e9f;
					Vec2 bestNormal{ 0, 1 };
					for (int32 r = 0; r < FOOT_RINGS; r++)
					{
						auto sampleRZ = [&](int32 row) -> Vec2
						{
							const Vec3& pA = ringsFrame[(size_t)row * n + bestK];
							const Vec3& pB = ringsFrame[(size_t)row * n + kOther];
							float rx = pA.x * wBest + pB.x * wOther - centre.x;
							float ry = pA.y * wBest + pB.y * wOther - centre.y;
							float rz = pA.z * wBest + pB.z * wOther;
							return Vec2{ sqrtf(rx * rx + ry * ry), rz };
						};
						Vec2 c0 = sampleRZ(r);
						Vec2 c1 = sampleRZ(r + 1);
						Vec2 seg = c1 - c0;
						float segLenSq = Dot(seg, seg);
						if (segLenSq < 1.0e-10f) continue;
						float segLen = sqrtf(segLenSq);
						float proj = clamp(Dot(Vec2{ qr, qz } - c0, seg) / segLenSq, 0.0f, 1.0f);
						Vec2 closest = c0 + seg * proj;
						Vec2 diff = Vec2{ qr, qz } - closest;
						float dSq = Dot(diff, diff);
						// Outward normal in (r, z) points toward +r and +z
						Vec2 nOut{ seg.y / segLen, -seg.x / segLen };
						if (nOut.x < 0.0f && nOut.y < 0.0f) nOut = -nOut;
						if (dSq < bestDistSq)
						{
							bestDistSq = dSq;
							bestSeg = r;
							bestSigned = Dot(diff, nOut);
							bestNormal = nOut;
						}
					}
					if (bestSeg >= 0 && bestSigned > -targetClearance)
					{
						float need = clamp(bestSigned + targetClearance, 0.0f, 0.045f);
						float pr = max(0.0f, bestNormal.x) * need;
						float pz = max(0.0f, bestNormal.y) * need;
						const int32 rows[2] = { bestSeg, bestSeg + 1 };
						const size_t cols[2] = { bestK, kOther };
						for (int32 ri = 0; ri < 2; ri++)
						{
							int32 rr = rows[ri];
							if (rr <= 0 || rr >= FOOT_RINGS) continue;
							for (int32 ci = 0; ci < 2; ci++)
							{
								size_t idx = (size_t)rr * n + cols[ci];
								pushR[idx] = max(pushR[idx], pr);
								pushZ[idx] = max(pushZ[idx], pz);
							}
						}
					}
				}

				if (smoothPush)
				{
					std::vector<float> tmpPR(pushR.size(), 0.0f);
					std::vector<float> tmpPZ(pushZ.size(), 0.0f);
					for (int32 pass = 0; pass < 4; pass++)
					{
						for (int32 r = 1; r < FOOT_RINGS; r++)
						{
							for (size_t k = 0; k < n; k++)
							{
								size_t kL = (k + n - 1) % n;
								size_t kR = (k + 1) % n;
								size_t cIdx = (size_t)r * n + k;
								tmpPR[cIdx] = 0.40f * pushR[cIdx] + 0.15f * (pushR[(size_t)r * n + kL] + pushR[(size_t)r * n + kR] + pushR[(size_t)(r - 1) * n + k] + pushR[(size_t)(r + 1) * n + k]);
								tmpPZ[cIdx] = 0.40f * pushZ[cIdx] + 0.15f * (pushZ[(size_t)r * n + kL] + pushZ[(size_t)r * n + kR] + pushZ[(size_t)(r - 1) * n + k] + pushZ[(size_t)(r + 1) * n + k]);
							}
						}
						pushR.swap(tmpPR);
						pushZ.swap(tmpPZ);
					}
				}

				for (int32 r = 1; r < FOOT_RINGS; r++)
				{
					for (size_t k = 0; k < n; k++)
					{
						size_t idx = (size_t)r * n + k;
						if (pushR[idx] <= 0.0f && pushZ[idx] <= 0.0f) continue;
						Vec2 rel{ ringsFrame[idx].x - centre.x, ringsFrame[idx].y - centre.y };
						float rl = Length(rel);
						Vec2 rDir = rl > 1.0e-6f ? rel * (1.0f / rl) : colDir[k];
						ringsFrame[idx].x += rDir.x * pushR[idx];
						ringsFrame[idx].y += rDir.y * pushR[idx];
						ringsFrame[idx].z += pushZ[idx];
					}
				}
			};
			applyFootClearance(WELLINGTON_FOOT_CLEARANCE, true);
			applyFootClearance(0.003f, false);

			const bool isSabaton = settings.upperStyle == EShoeUpperStyle::Sabaton;
			if (isSabaton)
			{
				// Forged knight's sabaton toe point & subtle central dorsal keel along the forefoot
				const float toeExt = clamp(settings.sabatonToePoint, 0.0f, 0.045f);
				float footHalfW = 0.045f;
				for (size_t k = 0; k < n; k++) footHalfW = max(footHalfW, fabsf(soleLoop[k].y - centre.y));
				for (int32 r = 0; r <= FOOT_RINGS; r++)
				{
					float rFrac = (float)r / (float)FOOT_RINGS;
					float ringW = max(0.0f, 1.0f - rFrac * 1.15f);
					for (size_t k = 0; k < n; k++)
					{
						size_t idx = (size_t)r * n + k;
						float xFrac = clamp((ringsFrame[idx].x - 0.58f * length) / max(0.42f * length, 0.02f), 0.0f, 1.0f);
						float yNorm = clamp(fabsf(ringsFrame[idx].y - centre.y) / max(footHalfW, 0.02f), 0.0f, 1.0f);
						float centerPeak = powf(max(0.0f, 1.0f - yNorm), 1.8f);
						if (xFrac > 0.0f && toeExt > 0.0f)
						{
							ringsFrame[idx].x += toeExt * xFrac * xFrac * centerPeak * (0.35f + 0.65f * ringW);
						}
						if (r >= 2 && ringsFrame[idx].x > 0.30f * length)
						{
							ringsFrame[idx].z += 0.0035f * centerPeak * sinf(rFrac * 3.14159265f);
						}
					}
				}
			}

			// Convert all rings to bind model space and emit one continuous UPPER_OUTER mesh from sole rim to top opening
			std::vector<Vec3> ringsWorld((size_t)(totalRings + 1) * n, Vec3{ 0, 0, 0 });
			for (size_t idx = 0; idx < ringsFrame.size(); idx++)
			{
				ringsWorld[idx] = foot.FromFrame(ringsFrame[idx].x, ringsFrame[idx].y, ringsFrame[idx].z);
			}

			// Optional Wellington front toe cap: 1 to 3 mm outward extrusion of the front toe-box quads with watertight boned seams
			constexpr int32 WELLINGTON_TOE_CAP_RINGS = 6;
			const int32 toeCapRings = min(WELLINGTON_TOE_CAP_RINGS, FOOT_RINGS - 2);
			std::vector<uint8> colInCap(n, 0);
			std::vector<Vec3> ringsCapWorld;
			bool hasToeCap = false;
			if (isSabaton)
			{
				// Knight's sabaton: overlapping articulated steel lames along the foot + forged toe cap + low ankle cuff meeting the greaves
				const int32 lameCount = clamp(settings.sabatonLameCount, 3, 10);
				const float lameThick = clamp(settings.sabatonLameThickness, 0.002f, 0.008f);

				// Compute smooth outward normals over all rings
				std::vector<Vec3> sabNrm((size_t)(totalRings + 1) * n, Vec3{ 0, 0, 0 });
				for (int32 r = 0; r < totalRings; r++)
				{
					for (size_t k = 0; k < n; k++)
					{
						size_t m = (k + 1) % n;
						const Vec3& qa = ringsWorld[(size_t)r * n + k];
						const Vec3& qb = ringsWorld[(size_t)r * n + m];
						const Vec3& qc = ringsWorld[(size_t)(r + 1) * n + m];
						const Vec3& qd = ringsWorld[(size_t)(r + 1) * n + k];
						Vec3 qn = Cross(qb - qa, qc - qa) + Cross(qc - qa, qd - qa);
						Vec3 qUnit = NormalizeOr(qn, foot.up, 0.0f);
						bool flipQ = false;
						if (fabsf(Dot(qUnit, foot.up)) > 0.5f)
						{
							flipQ = Dot(qn, foot.up) < 0.0f;
						}
						else
						{
							Vec3 qMid = (qa + qb + qc + qd) * 0.25f;
							Vec3 qOut = qMid - foot.FromFrame(centre.x, centre.y, qMid.z);
							qOut = qOut - foot.up * Dot(qOut, foot.up);
							flipQ = Dot(qn, qOut) < 0.0f;
						}
						if (flipQ) qn = -qn;
						sabNrm[(size_t)r * n + k] = sabNrm[(size_t)r * n + k] + qn;
						sabNrm[(size_t)r * n + m] = sabNrm[(size_t)r * n + m] + qn;
						sabNrm[(size_t)(r + 1) * n + m] = sabNrm[(size_t)(r + 1) * n + m] + qn;
						sabNrm[(size_t)(r + 1) * n + k] = sabNrm[(size_t)(r + 1) * n + k] + qn;
					}
				}
				for (int32 r = 0; r <= totalRings; r++)
				{
					for (size_t k = 0; k < n; k++)
					{
						size_t idx = (size_t)r * n + k;
						Vec3 fallbackOut = foot.forward * colDir[k].x + foot.lateral * colDir[k].y;
						Vec3 vn = NormalizeOr(sabNrm[idx], fallbackOut, 0.0f);
						if (r == 0)
						{
							Vec3 horizN = vn - foot.up * Dot(vn, foot.up);
							vn = NormalizeOr(horizN, fallbackOut, 0.0f);
						}
						sabNrm[idx] = vn;
					}
				}

				// Classify each foot quad (r, k) into: 0 = heel/ankle cuff, 1..lameCount = articulated lames along the instep/vamp, lameCount+1 = forged toe cap
				const float xHeelCut = 0.24f * length;
				const float xToeCut = 0.80f * length;
				const float xSpan = max(xToeCut - xHeelCut, 0.04f);

				auto quadBand = [&](int32 r, size_t k) -> int32
				{
					if (r >= FOOT_RINGS) return 0;
					size_t m = (k + 1) % n;
					float qx = 0.25f * (ringsFrame[(size_t)r * n + k].x + ringsFrame[(size_t)r * n + m].x +
						ringsFrame[(size_t)(r + 1) * n + m].x + ringsFrame[(size_t)(r + 1) * n + k].x);
					if (qx >= xToeCut) return lameCount + 1;
					if (qx <= xHeelCut) return 0;
					int32 b = (int32)floorf(((qx - xHeelCut) / xSpan) * (float)lameCount);
					return 1 + clamp(b, 0, lameCount - 1);
				};

				auto lamePoint = [&](int32 r, size_t k, int32 band) -> Vec3
				{
					size_t idx = (size_t)r * n + k;
					if (band == 0)
					{
						return ringsWorld[idx] + sabNrm[idx] * (0.35f * lameThick);
					}
					if (band == lameCount + 1)
					{
						return ringsWorld[idx] + sabNrm[idx] * (1.15f * lameThick);
					}
					float b0 = xHeelCut + xSpan * ((float)(band - 1) / (float)lameCount);
					float b1 = xHeelCut + xSpan * ((float)band / (float)lameCount);
					// Overlap profile: tucked at the rear (ankle) edge, stepping proud at the forward overlapping lip
					float u = clamp((ringsFrame[idx].x - b0) / max(b1 - b0, 0.005f), 0.0f, 1.0f);
					float lift = (0.35f + 0.75f * u) * lameThick;
					return ringsWorld[idx] + sabNrm[idx] * lift;
				};

				std::vector<int32> bandGrid((size_t)totalRings * n, 0);
				for (int32 r = 0; r < totalRings; r++)
				{
					for (size_t k = 0; k < n; k++)
					{
						bandGrid[(size_t)r * n + k] = quadBand(r, k);
					}
				}

				for (int32 r = 0; r < totalRings; r++)
				{
					if (r == FOOT_RINGS) bootShaftStartCorner[side] = bindCorners.size();
					for (size_t k = 0; k < n; k++)
					{
						size_t m = (k + 1) % n;
						int32 band = bandGrid[(size_t)r * n + k];
						Vec3 a = lamePoint(r, k, band);
						Vec3 b = lamePoint(r, m, band);
						Vec3 c = lamePoint(r + 1, m, band);
						Vec3 d = lamePoint(r + 1, k, band);
						AddUpperQuad(a, b, c, d, side, UPPER_OUTER);
						if (band > 0) SetLastQuadBoning((uint8)(64 + band));
						TagLastQuad(side, r, (int32)k);
					}
				}
				bootShaftEndCorner[side] = bindCorners.size();

				// Watertight boned-seam riser steps between adjacent bands and bottom lip at the sole rim
				for (int32 r = 0; r < totalRings; r++)
				{
					for (size_t k = 0; k < n; k++)
					{
						size_t m = (k + 1) % n;
						int32 band = bandGrid[(size_t)r * n + k];
						// Bottom lip closing the underside at r = 0
						if (r == 0)
						{
							Vec3 a = ringsWorld[k];
							Vec3 b = ringsWorld[m];
							Vec3 c = lamePoint(0, m, band);
							Vec3 d = lamePoint(0, k, band);
							Vec3 refDown = -foot.up;
							AddUpperQuad(a, b, c, d, side, UPPER_OUTER);
							SetLastQuadBoning(5, &refDown);
							TagLastQuad(side, 0, (int32)k);
						}
						// Vertical ring boundary riser if band changes between r and r+1
						if (r + 1 < totalRings)
						{
							int32 nextBand = bandGrid[(size_t)(r + 1) * n + k];
							if (nextBand != band)
							{
								Vec3 a = lamePoint(r + 1, k, band);
								Vec3 b = lamePoint(r + 1, m, band);
								Vec3 c = lamePoint(r + 1, m, nextBand);
								Vec3 d = lamePoint(r + 1, k, nextBand);
								Vec3 refOut = (band > nextBand) ? -foot.forward : foot.forward;
								AddUpperQuad(a, b, c, d, side, UPPER_OUTER);
								SetLastQuadBoning(6, &refOut);
								TagLastQuad(side, r, (int32)k);
							}
						}
						// Column boundary riser if band changes between k and m
						int32 rightBand = bandGrid[(size_t)r * n + m];
						if (rightBand != band)
						{
							Vec3 a = lamePoint(r, m, band);
							Vec3 b = lamePoint(r + 1, m, band);
							Vec3 c = lamePoint(r + 1, m, rightBand);
							Vec3 d = lamePoint(r, m, rightBand);
							Vec3 refOut = (band > rightBand) ? foot.forward : -foot.forward;
							AddUpperQuad(a, b, c, d, side, UPPER_OUTER);
							SetLastQuadBoning(7, &refOut);
							TagLastQuad(side, r, (int32)k);
						}
					}
				}

				std::vector<Vec3> topRim(n);
				for (size_t k = 0; k < n; k++) topRim[k] = lamePoint(totalRings, k, 0);
				BuildBootTopRim(foot, topRim.data(), n, centre, side);
				return;
			}

			if (settings.wellingtonToeCap && toeCapRings >= 2)
			{
				const float toeCapXCut = 0.70f * length;
				int32 capColCount = 0;
				for (size_t k = 0; k < n; k++)
				{
					if (soleLoop[k].x >= toeCapXCut)
					{
						colInCap[k] = 1;
						capColCount++;
					}
				}
				if (capColCount >= 2 && (size_t)capColCount < n)
				{
					hasToeCap = true;
					const float capThick = clamp(settings.wellingtonToeCapThickness, 0.001f, 0.003f);
					std::vector<Vec3> vertNrm((size_t)(toeCapRings + 1) * n, Vec3{ 0, 0, 0 });
					for (int32 r = 0; r < toeCapRings + 1 && r < totalRings; r++)
					{
						for (size_t k = 0; k < n; k++)
						{
							size_t m = (k + 1) % n;
							const Vec3& qa = ringsWorld[(size_t)r * n + k];
							const Vec3& qb = ringsWorld[(size_t)r * n + m];
							const Vec3& qc = ringsWorld[(size_t)(r + 1) * n + m];
							const Vec3& qd = ringsWorld[(size_t)(r + 1) * n + k];
							Vec3 qn = Cross(qb - qa, qc - qa) + Cross(qc - qa, qd - qa);
							Vec3 qUnit = NormalizeOr(qn, foot.up, 0.0f);
							bool flipQ = false;
							if (fabsf(Dot(qUnit, foot.up)) > 0.5f)
							{
								flipQ = Dot(qn, foot.up) < 0.0f;
							}
							else
							{
								Vec3 qMid = (qa + qb + qc + qd) * 0.25f;
								Vec3 qOut = qMid - foot.FromFrame(centre.x, centre.y, qMid.z);
								qOut = qOut - foot.up * Dot(qOut, foot.up);
								flipQ = Dot(qn, qOut) < 0.0f;
							}
							if (flipQ) qn = -qn;
							vertNrm[(size_t)r * n + k] = vertNrm[(size_t)r * n + k] + qn;
							vertNrm[(size_t)r * n + m] = vertNrm[(size_t)r * n + m] + qn;
							if (r + 1 <= toeCapRings)
							{
								vertNrm[(size_t)(r + 1) * n + m] = vertNrm[(size_t)(r + 1) * n + m] + qn;
								vertNrm[(size_t)(r + 1) * n + k] = vertNrm[(size_t)(r + 1) * n + k] + qn;
							}
						}
					}

					ringsCapWorld.resize((size_t)(toeCapRings + 1) * n, Vec3{ 0, 0, 0 });
					for (int32 r = 0; r <= toeCapRings; r++)
					{
						for (size_t k = 0; k < n; k++)
						{
							size_t idx = (size_t)r * n + k;
							Vec3 fallbackOut = foot.forward * colDir[k].x + foot.lateral * colDir[k].y;
							Vec3 vn = NormalizeOr(vertNrm[idx], fallbackOut, 0.0f);
							if (r == 0)
							{
								// Keep the bottom rim of the toe cap flush with the sole top rather than pushing down into the sole
								Vec3 horizN = vn - foot.up * Dot(vn, foot.up);
								vn = NormalizeOr(horizN, fallbackOut, 0.0f);
							}
							ringsCapWorld[idx] = ringsWorld[idx] + vn * capThick;
						}
					}
				}
			}

			for (int32 r = 0; r < totalRings; r++)
			{
				if (r == FOOT_RINGS) bootShaftStartCorner[side] = bindCorners.size();
				for (size_t k = 0; k < n; k++)
				{
					size_t m = (k + 1) % n;
					const bool isCap = hasToeCap && r < toeCapRings && colInCap[k] != 0;
					const auto& src = isCap ? ringsCapWorld : ringsWorld;
					Vec3 a = src[(size_t)r * n + k];
					Vec3 b = src[(size_t)r * n + m];
					Vec3 c = src[(size_t)(r + 1) * n + m];
					Vec3 d = src[(size_t)(r + 1) * n + k];
					AddUpperQuad(a, b, c, d, side, UPPER_OUTER);
					if (isCap) SetLastQuadBoning(1);
					TagLastQuad(side, r, (int32)k);
				}
			}
			bootShaftEndCorner[side] = bindCorners.size();

			if (hasToeCap)
			{
				// Watertight boned-seam riser walls and bottom lip around the extruded toe cap (zero slits, split normals across seams)
				for (size_t k = 0; k < n; k++)
				{
					if (!colInCap[k]) continue;
					size_t m = (k + 1) % n;
					// Top boned-seam riser wall at r = toeCapRings
					{
						Vec3 a = ringsWorld[(size_t)toeCapRings * n + k];
						Vec3 b = ringsWorld[(size_t)toeCapRings * n + m];
						Vec3 c = ringsCapWorld[(size_t)toeCapRings * n + m];
						Vec3 d = ringsCapWorld[(size_t)toeCapRings * n + k];
						Vec3 midTop = (a + b) * 0.5f;
						Vec3 midPrev = (ringsWorld[(size_t)(toeCapRings - 1) * n + k] + ringsWorld[(size_t)(toeCapRings - 1) * n + m]) * 0.5f;
						Vec3 refOut = NormalizeOr(midTop - midPrev, -foot.forward, 0.0f);
						AddUpperQuad(a, b, c, d, side, UPPER_OUTER);
						SetLastQuadBoning(2, &refOut);
						TagLastQuad(side, toeCapRings - 1, (int32)k);
					}
					// Bottom lip closing the 1..3 mm underside at the sole rim (r = 0)
					{
						Vec3 a = ringsWorld[k];
						Vec3 b = ringsWorld[m];
						Vec3 c = ringsCapWorld[m];
						Vec3 d = ringsCapWorld[k];
						Vec3 refDown = -foot.up;
						AddUpperQuad(a, b, c, d, side, UPPER_OUTER);
						SetLastQuadBoning(5, &refDown);
						TagLastQuad(side, 0, (int32)k);
					}
				}
				// Left and right side boned-seam riser walls where colInCap changes across column boundary k
				for (size_t k = 0; k < n; k++)
				{
					size_t kPrev = (k + n - 1) % n;
					if (colInCap[k] == colInCap[kPrev]) continue;
					const bool capStartsHere = colInCap[k] != 0;
					const uint8 sideBoning = capStartsHere ? 3 : 4;
					const size_t kOut = capStartsHere ? kPrev : (k + 1) % n;
					const int32 tagCol = capStartsHere ? (int32)k : (int32)kPrev;
					for (int32 r = 0; r < toeCapRings; r++)
					{
						Vec3 a = ringsWorld[(size_t)r * n + k];
						Vec3 b = ringsWorld[(size_t)(r + 1) * n + k];
						Vec3 c = ringsCapWorld[(size_t)(r + 1) * n + k];
						Vec3 d = ringsCapWorld[(size_t)r * n + k];
						Vec3 midWall = (a + b) * 0.5f;
						Vec3 midOut = (ringsWorld[(size_t)r * n + kOut] + ringsWorld[(size_t)(r + 1) * n + kOut]) * 0.5f;
						Vec3 refSide = NormalizeOr(midOut - midWall, foot.lateral, 0.0f);
						AddUpperQuad(a, b, c, d, side, UPPER_OUTER);
						SetLastQuadBoning(sideBoning, &refSide);
						TagLastQuad(side, r, tagCol);
					}
				}
			}

			// Separate folded AO collar rim at the top opening
			BuildBootTopRim(foot, &ringsWorld[(size_t)totalRings * n], n, centre, side);
		}

		// Lifts the outer upper over the foot: the half-ellipse arch drops to the sole at the side edges, and the dome closes down to the sole rim at the
		// toe, so the medial forefoot, the ball of the big toe and the big toe tip stood above the upper. Each foot vertex that this style's upper covers
		// and that lies above the sole top must sit at least UPPER_FOOT_CLEARANCE below the outer surface above it. Where it does not, the free grid nodes
		// of its cell are raised (never lowered) until it does, keeping the base edges on the sole rim and the heel and toe end rings on the sole
		static constexpr float UPPER_FOOT_CLEARANCE = 0.0025f;
		static constexpr float UPPER_LINING_CLEARANCE = UPPER_FOOT_CLEARANCE + UPPER_THICKNESS;   // Outer upper above the foot, so the lining clears it by UPPER_FOOT_CLEARANCE
		static constexpr float OPEN_TOE_LIFT_MARGIN = 0.06f;   // Ahead of OPEN_TOE_CUT, in u, the toes still lift the open toe upper

		void RecomputeUpperLining(const FootGeometry& foot, UpperGrid& g) const
		{
			// Raw finite difference normals tilt toward each other across a concave dip, such as the gap between the big toe and the second toe, and the
			// offset lining columns pinch or cross there: a kink in the lining, visible on the open toe front edge. Smooth the normals over the grid first
			Vec3 nrm[UPPER_RINGS][UPPER_STEPS];
			for (int32 i = 0; i < UPPER_RINGS; i++)
			{
				for (int32 j = 0; j < UPPER_STEPS; j++)
				{
					Vec3 du = g.outer[min(i + 1, UPPER_RINGS - 1)][j] - g.outer[max(i - 1, 0)][j];
					Vec3 ds = g.outer[i][min(j + 1, UPPER_STEPS - 1)] - g.outer[i][max(j - 1, 0)];
					Vec3 n = NormalizeOr(Cross(du, ds), foot.up);
					if (Dot(n, foot.up) < 0) n = -n;
					nrm[i][j] = n;
				}
			}
			for (int32 pass = 0; pass < 2; pass++)
			{
				Vec3 sm[UPPER_RINGS][UPPER_STEPS];
				for (int32 i = 0; i < UPPER_RINGS; i++)
				{
					for (int32 j = 0; j < UPPER_STEPS; j++)
					{
						Vec3 sum = nrm[i][j] * 2.0f;
						sum += nrm[max(i - 1, 0)][j] + nrm[min(i + 1, UPPER_RINGS - 1)][j];
						sum += nrm[i][max(j - 1, 0)] + nrm[i][min(j + 1, UPPER_STEPS - 1)];
						Vec3 n = NormalizeOr(sum, nrm[i][j]);
						if (Dot(n, foot.up) < 0) n = -n;
						sm[i][j] = n;
					}
				}
				for (int32 i = 0; i < UPPER_RINGS; i++)
				{
					for (int32 j = 0; j < UPPER_STEPS; j++) nrm[i][j] = sm[i][j];
				}
			}
			for (int32 i = 0; i < UPPER_RINGS; i++)
			{
				for (int32 j = 0; j < UPPER_STEPS; j++)
				{
					g.inner[i][j] = g.outer[i][j] - nrm[i][j] * UPPER_THICKNESS;
				}
				// Keep the lining columns of the ring in the order of the outer columns across the foot, so none cross laterally
				for (int32 j = 1; j < UPPER_STEPS; j++)
				{
					float stepOuter = Dot(g.outer[i][j] - g.outer[i][j - 1], foot.lateral);
					float stepInner = Dot(g.inner[i][j] - g.inner[i][j - 1], foot.lateral);
					if (stepOuter > 1.0e-5f && stepInner < 0.25f * stepOuter)
					{
						g.inner[i][j] += foot.lateral * (0.25f * stepOuter - stepInner);
					}
				}
			}
		}

		void LiftUpperOverFoot(const FootGeometry& foot, UpperGrid& g) const
		{
			// The heel and toe end rings stay on the sole. The side rims of the other rings may rise: pinning them made a foot vertex beside the rim
			// lift the next column by the deficit divided by its small weight, a needle spike at the quarter to vamp join, while the surface beside the
			// rim stayed low and the outer toes poked through the lining. A raised side rim gets a wall down to the sole in BuildQuarterWalls
			auto pinned = [](int32 i, int32)
			{
				return i == 0 || i == UPPER_RINGS - 1;
			};
			auto heightAt = [&](float u, float s)
			{
				float fi = clamp(u, 0.0f, 1.0f) * (UPPER_RINGS - 1);
				float fj = clamp(s, 0.0f, 1.0f) * (UPPER_STEPS - 1);
				int32 i = clamp((int32)fi, 0, UPPER_RINGS - 2);
				int32 j = clamp((int32)fj, 0, UPPER_STEPS - 2);
				float a = fi - (float)i, b = fj - (float)j;
				float z0 = Lerp(g.outer[i][j].z, g.outer[i + 1][j].z, a);
				float z1 = Lerp(g.outer[i][j + 1].z, g.outer[i + 1][j + 1].z, a);
				return Lerp(z0, z1, b);
			};
			float raised[UPPER_RINGS][UPPER_STEPS] = { { 0 } };   // How far the lift raised each node above the drafted last
			for (int32 pass = 0; pass < 24; pass++)
			{
				bool changed = false;
				for (const Vec3& p : foot.points)
				{
					Vec2 f = foot.ToFrame(p);
					Vec2 us;
					if (!ParamAtFrame(foot, g, f.x, f.y, us)) continue;
					if (us.x < 0.0f || us.x > 1.0f || us.y < 0.0f || us.y > 1.0f) continue;
					float uf = clamp(f.x / max(foot.Length(), 0.01f), 0.0f, 1.0f);
					if (p.z <= SoleTopZ(foot, uf)) continue;
					if (CoverField(us.x, us.y) < 0.0f)
					{
						// Outside this style's covering: the collar opening or an open toe. Just ahead of the open toe cut the toes still lift the
						// upper, so the cut arch does not sag onto the big toe
						bool openToeMargin = settings.upperStyle == EShoeUpperStyle::OpenToe && us.x >= OPEN_TOE_CUT && us.x <= OPEN_TOE_CUT + OPEN_TOE_LIFT_MARGIN
							&& CollarCover(us.x, us.y) >= 0.0f;
						if (!openToeMargin) continue;
					}
					float need = p.z + UPPER_LINING_CLEARANCE;   // The lining, UPPER_THICKNESS below the outer, clears the foot by UPPER_FOOT_CLEARANCE
					float have = heightAt(us.x, us.y);
					if (have >= need) continue;

					float fi = us.x * (UPPER_RINGS - 1);
					float fj = us.y * (UPPER_STEPS - 1);
					int32 i = clamp((int32)fi, 0, UPPER_RINGS - 2);
					int32 j = clamp((int32)fj, 0, UPPER_STEPS - 2);
					float a = fi - (float)i, b = fj - (float)j;
					const int32 ci[4] = { i, i + 1, i + 1, i };
					const int32 cj[4] = { j, j, j + 1, j + 1 };
					const float w[4] = { (1 - a) * (1 - b), a * (1 - b), a * b, (1 - a) * b };
					float freeWeight = 0;
					for (int32 k = 0; k < 4; k++) if (!pinned(ci[k], cj[k])) freeWeight += w[k];
					if (freeWeight < 1.0e-4f) continue;
					// Raise the free nodes in proportion to their weight, so the surface at the vertex rises by the deficit
					float lift = (need - have) / freeWeight;
					for (int32 k = 0; k < 4; k++)
					{
						if (pinned(ci[k], cj[k]) || w[k] <= 0) continue;
						g.outer[ci[k]][cj[k]].z += lift * w[k];
						raised[ci[k]][cj[k]] += lift * w[k];
					}
					changed = true;
				}
				if (!changed) break;
			}
			SmoothLiftedUpper(g, raised);
			SmoothQuarterSideRim(g);
			RecomputeUpperLining(foot, g);
		}

		// Spreads the lift that cleared the foot over the neighbouring nodes, so a node raised over the medial forefoot or the toes does not stand as a
		// spike or a cliff beside nodes that were not raised. Each node takes at least a share of the lift of its neighbours, never less than the lift it
		// needed itself, and the share fades to 0 toward the sole rim and the heel end ring, which stay on the sole. The toe end ring is reshaped after
		void SmoothLiftedUpper(UpperGrid& g, float (&raised)[UPPER_RINGS][UPPER_STEPS]) const
		{
			float share[UPPER_RINGS][UPPER_STEPS];
			for (int32 pass = 0; pass < 6; pass++)
			{
				for (int32 i = 0; i < UPPER_RINGS; i++)
				{
					for (int32 j = 0; j < UPPER_STEPS; j++)
					{
						share[i][j] = raised[i][j];
						if (i == 0 || i == UPPER_RINGS - 1) continue;
						bool sideRim = j == 0 || j == UPPER_STEPS - 1;   // A raised side rim spreads its lift along the rim, so it does not jump in one ring
						float sum = 0, weight = 0;
						for (int32 di = -1; di <= 1; di++)
						{
							for (int32 dj = -1; dj <= 1; dj++)
							{
								int32 ii = i + di, jj = j + dj;
								if (ii < 0 || ii >= UPPER_RINGS || jj < 0 || jj >= UPPER_STEPS) continue;
								float w = (di == 0 && dj == 0) ? 4.0f : (di == 0 || dj == 0) ? 2.0f : 1.0f;
								sum += w * raised[ii][jj];
								weight += w;
							}
						}
						float edge = min((float)min(j, UPPER_STEPS - 1 - j) / 3.0f, (float)i / 2.0f);
						float fade = sideRim ? Maths::SmoothStep01((float)i / 2.0f) : Maths::SmoothStep01(edge);
						share[i][j] = max(raised[i][j], fade * sum / weight);
					}
				}
				for (int32 i = 0; i < UPPER_RINGS; i++)
				{
					for (int32 j = 0; j < UPPER_STEPS; j++)
					{
						g.outer[i][j].z += share[i][j] - raised[i][j];
						raised[i][j] = share[i][j];
					}
				}
			}
		}

		// Smooths the total height of the side rims (j = 0 and j = UPPER_STEPS - 1) where the raised quarter wall descends into the vamp.
		// SmoothLiftedUpper only smooths the lift delta above RaiseQuarters, so a forefoot lift over the ball of the foot can spike above the
		// lower ring behind it and leave a V-valley along the Quarter Walls / Upper Outer join. Enforce a monotonically non-increasing,
		// smoothly descending height profile from the first ring ahead of the ankle plateau to the forefoot cut ring, raising only (never
		// lowering, so foot clearance is preserved) and keeping the ankle/collar plateau and shaft join untouched.
		void SmoothQuarterSideRim(UpperGrid& g) const
		{
			const int32 iEnd = clamp(ForefootCutRing(), 2, UPPER_RINGS - 2);
			int32 iStart = 1;
			while (iStart < iEnd)
			{
				float u = (float)iStart / (float)(UPPER_RINGS - 1);
				if (QuarterWeight(u) < 1.0f - 1.0e-5f) break;
				iStart++;
			}
			if (iStart >= iEnd) return;

			const int32 sideCols[2] = { 0, UPPER_STEPS - 1 };
			for (int32 sIdx = 0; sIdx < 2; sIdx++)
			{
				const int32 sideJ = sideCols[sIdx];
				const int32 stepJ = sideJ == 0 ? 1 : -1;
				float h[UPPER_RINGS] = { 0 };
				for (int32 i = 0; i < UPPER_RINGS; i++)
				{
					h[i] = max(0.0f, g.outer[i][sideJ].z - g.soleTop[i]);
				}

				// Never dip below the ring ahead of it (eliminates V-valleys ahead of forefoot lifts)
				for (int32 i = iEnd - 1; i >= iStart; i--)
				{
					if (h[i] < h[i + 1]) h[i] = h[i + 1];
				}

				// One-sided 1-2-1 smoothing on the descending span: lifts concave kinks into a smooth curve while leaving the collar plateau and peaks untouched
				for (int32 pass = 0; pass < 16; pass++)
				{
					float nextH[UPPER_RINGS] = { 0 };
					for (int32 i = 0; i < UPPER_RINGS; i++) nextH[i] = h[i];
					for (int32 i = iStart; i < iEnd; i++)
					{
						float avg = 0.25f * h[i - 1] + 0.5f * h[i] + 0.25f * h[i + 1];
						if (avg > nextH[i]) nextH[i] = avg;
					}
					for (int32 i = iStart; i < iEnd; i++) h[i] = nextH[i];
				}

				// Apply any upward adjustment to the side rim and prevent a transverse concave notch on the adjacent interior columns
				for (int32 i = iStart; i < iEnd; i++)
				{
					float wantZ = g.soleTop[i] + h[i];
					if (wantZ <= g.outer[i][sideJ].z) continue;
					g.outer[i][sideJ].z = wantZ;
					for (int32 k = 1; k <= 2; k++)
					{
						int32 jCur = sideJ + stepJ * k;
						int32 jPrev = sideJ + stepJ * (k - 1);
						int32 jNext = sideJ + stepJ * (k + 1);
						if (jNext < 0 || jNext >= UPPER_STEPS) break;
						float chord = 0.5f * (g.outer[i][jPrev].z + g.outer[i][jNext].z);
						if (g.outer[i][jCur].z < chord) g.outer[i][jCur].z = chord;
					}
				}
			}
		}

		// The drafted toe end ring is the short straight chord across the narrow toe tip, and the last closes the dome down onto it, so the ring before
		// it, lifted over the toes, drops to a short low line in one step: a fan of long thin triangles. Instead the toe end ring is laid along the sole
		// outline round the toe, from one side of the ring before it, round the toe tip, to the other side, so the toe cap curves down from the ring before
		// it, which SmoothLiftedUpper raised over the toes, to the outline round the toe
		void RoundToeCap(const FootGeometry& foot, UpperGrid& g) const
		{
			const auto& o = foot.outline;
			size_t n = o.size();
			if (n < 3) { return; }
			const int32 last = UPPER_RINGS - 1;
			const int32 prev = UPPER_RINGS - 2;
			Vec2 a = foot.ToFrame(g.outer[prev][0]);
			Vec2 b = foot.ToFrame(g.outer[prev][UPPER_STEPS - 1]);

			// Where the outline crosses x = a.x nearest to a and to b, with the outline segment and fraction there
			struct Hit { Vec2 p; size_t seg; float t; float d; };
			auto cross = [&](const Vec2& q) -> Hit
			{
				Hit best{ q, 0, 0, 1.0e9f };
				for (size_t i = 0; i < n; i++)
				{
					const Vec2& p0 = o[i];
					const Vec2& p1 = o[(i + 1) % n];
					if (!((p0.x <= a.x && p1.x > a.x) || (p1.x <= a.x && p0.x > a.x))) continue;
					float t = (a.x - p0.x) / (p1.x - p0.x);
					Vec2 h{ a.x, p0.y + (p1.y - p0.y) * t };
					float d = fabsf(h.y - q.y);
					if (d < best.d) best = Hit{ h, i, t, d };
				}
				return best;
			};
			Hit ha = cross(a), hb = cross(b);
			if (ha.d > 0.01f || hb.d > 0.01f || ha.seg == hb.seg) { return; }

			// The outline path from ha to hb in each direction: choose the one that passes the toe tip (largest x)
			std::vector<Vec2> path[2];
			float maxX[2] = { -1.0e9f, -1.0e9f };
			for (int32 dir = 0; dir < 2; dir++)
			{
				path[dir].push_back(ha.p);
				if (dir == 0)
				{
					size_t i = (ha.seg + 1) % n;
					for (size_t guard = 0; guard <= n; guard++, i = (i + 1) % n)
					{
						if ((i + n - 1) % n == hb.seg) break;
						path[dir].push_back(o[i]);
					}
				}
				else
				{
					size_t i = ha.seg;
					for (size_t guard = 0; guard <= n; guard++)
					{
						if (i == (hb.seg + 1) % n) break;
						path[dir].push_back(o[i]);
						i = (i + n - 1) % n;
					}
				}
				path[dir].push_back(hb.p);
				for (auto& q : path[dir]) maxX[dir] = max(maxX[dir], q.x);
			}
			const std::vector<Vec2>& toe = maxX[0] >= maxX[1] ? path[0] : path[1];
			if (toe.size() < 3 || max(maxX[0], maxX[1]) < a.x + 0.0005f) { return; }

			std::vector<float> along(toe.size(), 0.0f);
			for (size_t i = 1; i < toe.size(); i++) along[i] = along[i - 1] + Length(toe[i] - toe[i - 1]);
			float total = along.back();
			if (total < 0.005f) { return; }
			// Start and end the toe ring a little ahead of the ring before it along the outline, so the side edges from that ring to the toe ring keep a length
			const float inset = min(0.003f, 0.2f * total);

			for (int32 j = 0; j < UPPER_STEPS; j++)
			{
				float s = inset + (total - 2.0f * inset) * (float)j / (float)(UPPER_STEPS - 1);
				size_t k = 0;
				while (k + 2 < toe.size() && along[k + 1] < s) k++;
				float seg = along[k + 1] - along[k];
				Vec2 q = Lerp(toe[k], toe[k + 1], seg > 0 ? clamp((s - along[k]) / seg, 0.0f, 1.0f) : 0.0f);
				float uf = clamp(q.x / max(foot.Length(), 0.01f), 0.0f, 1.0f);
				g.outer[last][j] = foot.FromFrame(q.x, q.y, SoleTopZ(foot, uf));
			}
		}

		// The lift over the toes raises single nodes over toe knuckles and leaves notches between them, so the ring before the toe end ring zigzags across
		// the toes. Raise the notches: across each ring near the toe, a node lower than both its neighbours across the ring (a notch), or lower than the
		// straight line between the nodes two columns away, is raised toward them, never lowered, so the transverse profile becomes smooth and convex and
		// the clearance over the foot only grows
		void SmoothToeRingsAcross(UpperGrid& g) const
		{
			const int32 firstRing = UPPER_RINGS - 5;
			const int32 lastRing = UPPER_RINGS - 2;
			for (int32 pass = 0; pass < 8; pass++)
			{
				for (int32 i = max(firstRing, 1); i <= lastRing; i++)
				{
					float z[UPPER_STEPS];
					for (int32 j = 0; j < UPPER_STEPS; j++) z[j] = g.outer[i][j].z;
					for (int32 j = 1; j < UPPER_STEPS - 1; j++)
					{
						float want = z[j];
						if (z[j] < z[j - 1] && z[j] < z[j + 1]) want = 0.5f * (z[j - 1] + z[j + 1]);
						int32 ja = max(j - 2, 0), jb = min(j + 2, UPPER_STEPS - 1);
						float line = z[ja] + (z[jb] - z[ja]) * (float)(j - ja) / (float)(jb - ja);
						want = max(want, Lerp(z[j], line, 0.5f));
						if (want > z[j]) g.outer[i][j].z = want;
					}
				}
			}
		}

		// The rounded toe cap of the closed shoe and the boot: the band from the ring before the toe end ring down to the toe end ring on the sole outline.
		// That band used to drop the whole height in one step, a cliff of long thin triangles. Instead TOE_CAP_BANDS bands follow a quarter ellipse in
		// section: leaving the ring before the toe along its lengthwise slope, curving over and coming down vertically onto the sole rim, like a shoe last.
		// Every ring of the cap keeps the columns of the ring before the toe, so the columns stay as evenly spaced as that ring's
		static constexpr int32 TOE_CAP_BANDS = 4;
		bool toeCapRounded[2] = { false, false };

		void EmitRoundedToeCap(const FootGeometry& foot, const UpperGrid& g, int32 side)
		{
			toeCapRounded[side] = false;
			const int32 prev = UPPER_RINGS - 2;
			const int32 before = UPPER_RINGS - 3;
			const int32 last = UPPER_RINGS - 1;
			const int32 S = UPPER_STEPS;
			Vec3 outer[TOE_CAP_BANDS + 1][UPPER_STEPS];
			Vec3 inner[TOE_CAP_BANDS + 1][UPPER_STEPS];

			// Frame coordinates of the ring before the toe, the ring before it, and the toe end ring
			Vec3 P[UPPER_STEPS], B[UPPER_STEPS], E[UPPER_STEPS];
			for (int32 j = 0; j < S; j++)
			{
				Vec2 q = foot.ToFrame(g.outer[prev][j]);
				P[j] = Vec3{ q.x, q.y, g.outer[prev][j].z };
				q = foot.ToFrame(g.outer[before][j]);
				B[j] = Vec3{ q.x, q.y, g.outer[before][j].z };
				q = foot.ToFrame(g.outer[last][j]);
				E[j] = Vec3{ q.x, q.y, g.outer[last][j].z };
			}
			// The toe end ring must lie ahead of the ring before it
			float ahead = 0;
			for (int32 j = 0; j < S; j++) ahead += E[j].x - P[j].x;
			if (ahead < 0.002f * S) return;

			for (int32 k = 0; k <= TOE_CAP_BANDS; k++)
			{
				float theta = 0.5f * 3.14159265f * (float)k / (float)TOE_CAP_BANDS;
				float sn = sinf(theta), cs = cosf(theta);
				for (int32 j = 0; j < S; j++)
				{
					// Lengthwise slope at the ring before the toe, per unit x, from the ring before it
					float dx = P[j].x - B[j].x;
					float slope = dx > 1.0e-5f ? (P[j].z - B[j].z) / dx : 0.0f;
					slope = clamp(slope, -1.0f, 1.0f);
					float run = max(E[j].x - P[j].x, 0.0f);
					// The Hermite curve from P to E that leaves P along the slope and arrives at E straight down
					float x = P[j].x + run * sn;
					float y = Lerp(P[j].y, E[j].y, sn);
					float h = max(P[j].z - E[j].z, 0.0f);
					float z;
					if (slope >= 0.0f)
					{
						z = E[j].z + h * cs + slope * run * sn * cs * cs;
					}
					else
					{
						z = E[j].z + h * cs + slope * run * sn * (1.0f - sn);
					}
					z = max(z, E[j].z);
					outer[k][j] = foot.FromFrame(x, y, z);
				}
			}
			// Keep the shared rings exactly on the grid, so the cap joins the band before it and the rim without cracks
			for (int32 j = 0; j < S; j++)
			{
				outer[0][j] = g.outer[prev][j];
				outer[TOE_CAP_BANDS][j] = g.outer[last][j];
			}

			// Lining: offset inward by the thickness, from the grid's lining on the shared rings
			for (int32 k = 0; k <= TOE_CAP_BANDS; k++)
			{
				for (int32 j = 0; j < S; j++)
				{
					if (k == 0) { inner[k][j] = g.inner[prev][j]; continue; }
					if (k == TOE_CAP_BANDS) { inner[k][j] = g.inner[last][j]; continue; }
					Vec3 du = outer[k + 1][j] - outer[k - 1][j];
					Vec3 ds = outer[k][min(j + 1, S - 1)] - outer[k][max(j - 1, 0)];
					Vec3 n = NormalizeOr(Cross(du, ds), foot.up);
					// The cap turns from facing up to facing forward, so orient the normal into the shoe, toward the middle of the foot, not by its up component
					Vec3 inside = foot.FromFrame(0.5f * foot.Length(), 0.0f, outer[k][j].z) - outer[k][j];
					if (Dot(n, inside) < 0) n = -n;
					inner[k][j] = outer[k][j] - n * UPPER_THICKNESS;
				}
			}

			for (int32 k = 0; k < TOE_CAP_BANDS; k++)
			{
				for (int32 j = 0; j < S - 1; j++)
				{
					AddUpperTriangle(outer[k][j], outer[k + 1][j], outer[k + 1][j + 1], side, UPPER_OUTER);
					AddUpperTriangle(outer[k][j], outer[k + 1][j + 1], outer[k][j + 1], side, UPPER_OUTER);
					AddUpperTriangle(inner[k][j], inner[k + 1][j + 1], inner[k + 1][j], side, UPPER_INNER);
					AddUpperTriangle(inner[k][j], inner[k][j + 1], inner[k + 1][j + 1], side, UPPER_INNER);
				}
				// Rim caps along the sole rim on both sides of the band
				AddUpperQuad(outer[k][0], outer[k + 1][0], inner[k + 1][0], inner[k][0], side, UPPER_RIM);
				AddUpperQuad(outer[k][S - 1], outer[k + 1][S - 1], inner[k + 1][S - 1], inner[k][S - 1], side, UPPER_RIM);
			}
			// Rim cap round the toe end ring
			for (int32 j = 0; j < S - 1; j++)
			{
				AddUpperQuad(outer[TOE_CAP_BANDS][j], outer[TOE_CAP_BANDS][j + 1], inner[TOE_CAP_BANDS][j + 1], inner[TOE_CAP_BANDS][j], side, UPPER_RIM);
			}
			toeCapRounded[side] = true;
		}

		// 4th-order polynomial shoe-last height profile: p(0) = 1, p'(0) = 0, p(1) = 0, p'(1) = -3.7.
		// Strictly concave so it stays full across the top of the toes and enters the sole rim with finite slope.
		static float QuarticLastProfile(float t)
		{
			t = clamp(t, 0.0f, 1.0f);
			float t2 = t * t;
			return max(0.0f, 1.0f - 0.15f * t2 - 0.85f * t2 * t2);
		}

		// First upper ring strictly ahead of the raised quarter walls, where the forefoot/toe box begins
		int32 ForefootCutRing() const
		{
			float grow = clamp((settings.collarHeight - 0.055f) / 0.065f, -1.0f, 1.0f);
			float throat = 0.46f + 0.05f * grow;
			float uQuarterEnd = throat + 0.26f;
			return clamp((int32)ceilf(uQuarterEnd * (float)(UPPER_RINGS - 1)), 18, UPPER_RINGS - 5);
		}

		// Extracts the U-shaped portion of foot.outline ahead of xCut, running from the crossing near a (yLow) around the toe tip to b (yHigh)
		static bool ExtractForefootOutline(const FootGeometry& foot, float xCut, const Vec2& a, const Vec2& b, std::vector<Vec2>& outPath)
		{
			outPath.clear();
			const auto& o = foot.outline;
			size_t n = o.size();
			if (n < 3) return false;
			struct Hit { Vec2 p; size_t seg; float t; float d; };
			auto cross = [&](const Vec2& q) -> Hit
			{
				Hit best{ q, 0, 0, 1.0e9f };
				for (size_t i = 0; i < n; i++)
				{
					const Vec2& p0 = o[i];
					const Vec2& p1 = o[(i + 1) % n];
					if (!((p0.x <= xCut && p1.x > xCut) || (p1.x <= xCut && p0.x > xCut))) continue;
					float t = (xCut - p0.x) / (p1.x - p0.x);
					Vec2 h{ xCut, p0.y + (p1.y - p0.y) * t };
					float d = fabsf(h.y - q.y);
					if (d < best.d) best = Hit{ h, i, t, d };
				}
				return best;
			};
			Hit ha = cross(a), hb = cross(b);
			if (ha.d > 0.015f || hb.d > 0.015f || ha.seg == hb.seg) return false;

			std::vector<Vec2> path[2];
			float maxX[2] = { -1.0e9f, -1.0e9f };
			for (int32 dir = 0; dir < 2; dir++)
			{
				path[dir].push_back(ha.p);
				if (dir == 0)
				{
					size_t i = (ha.seg + 1) % n;
					for (size_t guard = 0; guard <= n; guard++, i = (i + 1) % n)
					{
						if ((i + n - 1) % n == hb.seg) break;
						path[dir].push_back(o[i]);
					}
				}
				else
				{
					size_t i = ha.seg;
					for (size_t guard = 0; guard <= n; guard++)
					{
						if (i == (hb.seg + 1) % n) break;
						path[dir].push_back(o[i]);
						i = (i + n - 1) % n;
					}
				}
				path[dir].push_back(hb.p);
				for (const auto& q : path[dir]) maxX[dir] = max(maxX[dir], q.x);
			}
			const std::vector<Vec2>& best = maxX[0] >= maxX[1] ? path[0] : path[1];
			if (best.size() < 3 || max(maxX[0], maxX[1]) < xCut + 0.002f) return false;
			outPath = best;
			return true;
		}

		// Mode 1 (Quartic): 2D distance-to-sole-outline 4th-order polynomial shoe last with toe-clustered ring density.
		// Emits the forefoot from ring iCut forward to the U-shaped sole outline, joining g.outer[iCut] / g.inner[iCut] seamlessly.
		bool EmitQuarticToeCap(const FootGeometry& foot, const UpperGrid& g, int32 iCut, int32 side)
		{
			constexpr int32 Q_RINGS = 20;
			constexpr int32 S = UPPER_STEPS;
			const float xCut = g.x[iCut];
			float maxX = -1.0e9f;
			for (const auto& q : foot.outline) maxX = max(maxX, q.x);
			if (maxX - xCut < 0.01f) return false;

			float yLow0 = -0.03f, yHigh0 = 0.03f;
			if (!OutlineSpan(foot, xCut, yLow0, yHigh0)) return false;
			const float rBall = max(0.5f * (yHigh0 - yLow0), 0.015f);
			const float footLen = max(foot.Length(), 0.01f);

			// Smooth longitudinal crown height envelope over the forefoot, sized to clear the toes with the 4th-order polynomial dome
			constexpr int32 BINS = 16;
			float H0 = 0.015f;
			for (int32 j = 0; j < S; j++) H0 = max(H0, g.outer[iCut][j].z - g.soleTop[iCut]);
			float crownH[BINS];
			for (int32 b = 0; b < BINS; b++)
			{
				float frac = (float)b / (float)(BINS - 1);
				crownH[b] = H0 * Lerp(1.0f, 0.84f, frac);
			}
			const float maxCrown = max(H0 * 1.35f, 0.055f);
			const int32 outlineCount = (int32)foot.outline.size();
			for (const Vec3& p : foot.points)
			{
				Vec2 f = foot.ToFrame(p);
				if (f.x < xCut - 0.008f) continue;
				float uf = clamp(f.x / footLen, 0.0f, 1.0f);
				float soleZ = SoleTopZ(foot, uf);
				if (p.z <= soleZ) continue;
				float d = Maths::Triangulation::GetDistanceToPolygonBoundary(foot.outline.data(), outlineCount, f);
				float t = clamp(1.0f - d / rBall, 0.0f, 1.0f);
				float prof = QuarticLastProfile(t);
				if (prof < 0.28f) continue;
				float needH = clamp((p.z + UPPER_LINING_CLEARANCE - soleZ) / prof, 0.0f, maxCrown);
				int32 b = clamp((int32)floorf((f.x - xCut) / (maxX - xCut) * (float)(BINS - 1) + 0.5f), 0, BINS - 1);
				crownH[b] = max(crownH[b], needH);
			}
			for (int32 pass = 0; pass < 4; pass++)
			{
				float sm[BINS];
				for (int32 b = 0; b < BINS; b++)
				{
					float a = crownH[max(b - 1, 0)], c = crownH[min(b + 1, BINS - 1)];
					sm[b] = max(crownH[b], 0.25f * a + 0.5f * crownH[b] + 0.25f * c);
				}
				for (int32 b = 0; b < BINS; b++) crownH[b] = sm[b];
				crownH[0] = H0;
			}
			// The crown rose over the toes into a hump with spare space above them: a toe vertex near the sole rim, where the quartic profile is small,
			// asks for a crown of its height above the sole divided by that small profile, which lifts the whole ring well above the tops of the toes.
			// Keep only part of the rise above the descending instep envelope, so the arch over the toes is lower and follows the instep more smoothly.
			// The clearance pass after this still lifts any vertex that would come too close to the foot, so the lining keeps its clearance
			constexpr float TOE_CROWN_EXCESS_KEPT = 0.70f;
			for (int32 b = 1; b < BINS; b++)
			{
				float base = H0 * Lerp(1.0f, 0.84f, (float)b / (float)(BINS - 1));
				if (crownH[b] > base) crownH[b] = base + TOE_CROWN_EXCESS_KEPT * (crownH[b] - base);
			}
			auto sampleCrown = [&](float frac) -> float
			{
				float fb = clamp(frac, 0.0f, 1.0f) * (float)(BINS - 1);
				int32 b = clamp((int32)fb, 0, BINS - 2);
				return Lerp(crownH[b], crownH[b + 1], fb - (float)b);
			};

			Vec3 outer[Q_RINGS + 1][S];
			Vec3 inner[Q_RINGS + 1][S];
			float ringX[Q_RINGS + 1] = { 0 };
			float ringYLow[Q_RINGS + 1] = { 0 };
			float ringYHigh[Q_RINGS + 1] = { 0 };

			for (int32 j = 0; j < S; j++) outer[0][j] = g.outer[iCut][j];
			ringX[0] = xCut;
			ringYLow[0] = yLow0;
			ringYHigh[0] = yHigh0;

			// Toe-clustered rings from xCut to 6 mm behind the toe tip, leaving a clean U-shaped arc for the final ring
			const float xLastSlice = maxX - 0.0060f;
			for (int32 k = 1; k < Q_RINGS; k++)
			{
				float w = 1.0f - powf(1.0f - (float)k / (float)Q_RINGS, 1.55f);
				float xk = Lerp(xCut, xLastSlice, w);
				float yLow = yLow0, yHigh = yHigh0;
				if (!OutlineSpan(foot, xk, yLow, yHigh))
				{
					for (int32 back = 1; back <= 20 && !OutlineSpan(foot, xk - 0.0005f * (float)back, yLow, yHigh); back++) {}
				}
				ringX[k] = xk;
				ringYLow[k] = yLow;
				ringYHigh[k] = yHigh;
				float uf = clamp(xk / footLen, 0.0f, 1.0f);
				float soleZ = SoleTopZ(foot, uf);
				float Hk = sampleCrown(w);
				float blendQ = Maths::SmoothStep01((float)k / 3.0f);
				for (int32 j = 0; j < S; j++)
				{
					float s = (float)j / (float)(S - 1);
					float y = Lerp(yLow, yHigh, s);
					float z = soleZ;
					if (j > 0 && j < S - 1)
					{
						float d = Maths::Triangulation::GetDistanceToPolygonBoundary(foot.outline.data(), outlineCount, Vec2{ xk, y });
						float t = clamp(1.0f - d / rBall, 0.0f, 1.0f);
						float zQuartic = soleZ + Hk * QuarticLastProfile(t);
						float hCut = max(g.outer[iCut][j].z - g.soleTop[iCut], 0.0f);
						float zRef = soleZ + hCut * (Hk / max(H0, 1.0e-4f));
						z = max(soleZ, Lerp(zRef, zQuartic, blendQ));
					}
					outer[k][j] = foot.FromFrame(xk, y, z);
				}
			}

			// Final ring along the U-shaped sole outline ahead of ring Q_RINGS - 1
			std::vector<Vec2> toePath;
			Vec2 aEnd = foot.ToFrame(outer[Q_RINGS - 1][0]);
			Vec2 bEnd = foot.ToFrame(outer[Q_RINGS - 1][S - 1]);
			if (!ExtractForefootOutline(foot, ringX[Q_RINGS - 1], aEnd, bEnd, toePath)) return false;
			std::vector<float> along(toePath.size(), 0.0f);
			for (size_t idx = 1; idx < toePath.size(); idx++) along[idx] = along[idx - 1] + Length(toePath[idx] - toePath[idx - 1]);
			float total = along.back();
			if (total < 0.003f) return false;
			const float inset = min(0.0025f, 0.15f * total);
			for (int32 j = 0; j < S; j++)
			{
				float dist = inset + (total - 2.0f * inset) * (float)j / (float)(S - 1);
				size_t seg = 0;
				while (seg + 2 < toePath.size() && along[seg + 1] < dist) seg++;
				float segLen = along[seg + 1] - along[seg];
				Vec2 q = Lerp(toePath[seg], toePath[seg + 1], segLen > 0 ? clamp((dist - along[seg]) / segLen, 0.0f, 1.0f) : 0.0f);
				float uf = clamp(q.x / footLen, 0.0f, 1.0f);
				outer[Q_RINGS][j] = foot.FromFrame(q.x, q.y, SoleTopZ(foot, uf));
			}

			// Gentle clearance pass so no forefoot vertex pokes through, keeping ring 0 and the sole rim pinned
			float raised[Q_RINGS + 1][S] = { { 0 } };
			for (int32 pass = 0; pass < 8; pass++)
			{
				bool changed = false;
				for (const Vec3& p : foot.points)
				{
					Vec2 f = foot.ToFrame(p);
					if (f.x <= ringX[0] || f.x >= maxX) continue;
					float uf = clamp(f.x / footLen, 0.0f, 1.0f);
					if (p.z <= SoleTopZ(foot, uf)) continue;
					int32 k = 0;
					float a;
					float yL, yH;
					if (f.x >= ringX[Q_RINGS - 1])
					{
						// Ahead of the last slice, in the band down to the final ring on the sole outline round the toe: the big toe tip is here
						k = Q_RINGS - 1;
						a = clamp((f.x - ringX[k]) / max(maxX - ringX[k], 1.0e-4f), 0.0f, 1.0f);
						if (!OutlineSpan(foot, f.x, yL, yH)) continue;
					}
					else
					{
						while (k + 1 < Q_RINGS - 1 && ringX[k + 1] < f.x) k++;
						float dx = ringX[k + 1] - ringX[k];
						a = dx > 1.0e-5f ? clamp((f.x - ringX[k]) / dx, 0.0f, 1.0f) : 0.0f;
						yL = Lerp(ringYLow[k], ringYLow[k + 1], a);
						yH = Lerp(ringYHigh[k], ringYHigh[k + 1], a);
					}
					if (yH - yL < 1.0e-4f) continue;
					float s = (f.y - yL) / (yH - yL);
					if (s < 0.0f || s > 1.0f) continue;
					float fj = s * (float)(S - 1);
					int32 j = clamp((int32)fj, 0, S - 2);
					float b = fj - (float)j;
					float z0 = Lerp(outer[k][j].z, outer[k + 1][j].z, a);
					float z1 = Lerp(outer[k][j + 1].z, outer[k + 1][j + 1].z, a);
					float have = Lerp(z0, z1, b);
					float need = p.z + UPPER_LINING_CLEARANCE;
					if (have >= need) continue;
					const int32 ck[4] = { k, k + 1, k + 1, k };
					const int32 cj[4] = { j, j, j + 1, j + 1 };
					const float cw[4] = { (1 - a) * (1 - b), a * (1 - b), a * b, (1 - a) * b };
					float freeW = 0.0f;
					for (int32 c = 0; c < 4; c++) if (ck[c] > 0) freeW += cw[c];   // Side and toe rims may rise, with a wall down to the sole
					if (freeW < 1.0e-4f) continue;
					float lift = (need - have) / freeW;
					for (int32 c = 0; c < 4; c++)
					{
						if (ck[c] <= 0) continue;
						outer[ck[c]][cj[c]].z += lift * cw[c];
						raised[ck[c]][cj[c]] += lift * cw[c];
					}
					changed = true;
				}
				if (!changed) break;
			}
			for (int32 pass = 0; pass < 4; pass++)
			{
				float share[Q_RINGS + 1][S];
				for (int32 k = 0; k <= Q_RINGS; k++)
				{
					for (int32 j = 0; j < S; j++)
					{
						share[k][j] = raised[k][j];
						if (k == 0) continue;
						float sum = 0.0f, wt = 0.0f;
						for (int32 dk = -1; dk <= 1; dk++)
						{
							for (int32 dj = -1; dj <= 1; dj++)
							{
								float w = (dk == 0 && dj == 0) ? 4.0f : (dk == 0 || dj == 0) ? 2.0f : 1.0f;
								int32 jj = clamp(j + dj, 0, S - 1);
								sum += w * raised[min(k + dk, Q_RINGS)][jj];
								wt += w;
							}
						}
						float fade = (j == 0 || j == S - 1) ? 1.0f : Maths::SmoothStep01((float)min(j, S - 1 - j) / 3.0f) * Maths::SmoothStep01((float)k / 2.0f);
						share[k][j] = max(raised[k][j], fade * sum / wt);
					}
				}
				for (int32 k = 1; k <= Q_RINGS; k++)
				{
					for (int32 j = 0; j < S; j++)
					{
						outer[k][j].z += share[k][j] - raised[k][j];
						raised[k][j] = share[k][j];
					}
				}
			}


			// Join seam: ring 0 is the grid ring iCut, which the front taper of the grid has already brought down from the instep. The crown sized to clear
			// the toes lifted ring 1 and the rings after it well above ring 0, a thin upward fin across the foot right after the join. Carry the lengthwise slope
			// of the instep (rings iCut - 1 to iCut) forward from ring 0 instead, and ease back to the generated toe cap over the next rings
			{
				const float blendLength = 0.55f * max(ringX[Q_RINGS - 1] - ringX[0], 0.01f);
				for (int32 j = 1; j < S - 1; j++)
				{
					float dxJoin = g.x[iCut] - g.x[iCut - 1];
					float slope = dxJoin > 1.0e-5f ? (g.outer[iCut][j].z - g.outer[iCut - 1][j].z) / dxJoin : 0.0f;
					for (int32 k = 1; k < Q_RINGS; k++)
					{
						float w = Maths::SmoothStep01((ringX[k] - ringX[0]) / blendLength);
						if (w >= 1.0f) break;
						float carried = outer[0][j].z + slope * (ringX[k] - ringX[0]);
						float uf = clamp(ringX[k] / footLen, 0.0f, 1.0f);
						carried = max(carried, SoleTopZ(foot, uf) + 0.001f);
						if (carried < outer[k][j].z) outer[k][j].z = Lerp(carried, outer[k][j].z, w);
					}
				}
			}


			// Inner lining: exact match to grid lining on ring 0, offset inward along smooth surface normal elsewhere
			for (int32 k = 0; k <= Q_RINGS; k++)
			{
				for (int32 j = 0; j < S; j++)
				{
					if (k == 0) { inner[0][j] = g.inner[iCut][j]; continue; }
					Vec3 du = outer[min(k + 1, Q_RINGS)][j] - outer[max(k - 1, 0)][j];
					Vec3 ds = outer[k][min(j + 1, S - 1)] - outer[k][max(j - 1, 0)];
					Vec3 n = NormalizeOr(Cross(du, ds), foot.up, 0.0f);
					// Orient the normal outward by its up component, as the grid lining does. Aiming it away from a point 1 cm below the middle of the foot
					// flipped it on the back slope of the toe dome, where the normal leans back toward the heel, and pushed the lining 2 mm above the outer
					if (Dot(n, foot.up) < 0) n = -n;
					inner[k][j] = outer[k][j] - n * UPPER_THICKNESS;
				}
			}


			// Side rims lifted over the outer toes get a wall down to the sole, as the raised quarter rims do
			// True when the rim segment rose off the sole and got a skirt down to it. The bottom of the skirt then carries the rim cap, so the caller
			// leaves out the cap at the top of the rim, which would float above the sole as a second rim cap
			auto sideWall = [&](const Vec3& a, const Vec3& b, const Vec3& ai, const Vec3& bi) -> bool
			{
				Vec2 fa = foot.ToFrame(a), fb = foot.ToFrame(b);
				float za = SoleTopZ(foot, clamp(fa.x / footLen, 0.0f, 1.0f)) - 0.001f;
				float zb = SoleTopZ(foot, clamp(fb.x / footLen, 0.0f, 1.0f)) - 0.001f;
				// Any rise gets a skirt, so neighbouring segments join into one continuous skirt instead of isolated teeth
				if (max(a.z - za, b.z - zb) <= 0.0005f) return false;
				// The skirt bottom never rises above the rim vertex it drops from
				// A skirt bottom that sinks into the sole is tucked 1.2 mm inward, onto the top face of the sole
				float az = min(za, a.z), bz = min(zb, b.z);
				Vec2 ia = az < za + 0.0005f ? InsetIntoSole(foot, fa.x, fa.y, 0.0012f) : fa;
				Vec2 ib = bz < zb + 0.0005f ? InsetIntoSole(foot, fb.x, fb.y, 0.0012f) : fb;
				Vec3 a0 = foot.FromFrame(ia.x, ia.y, az), b0 = foot.FromFrame(ib.x, ib.y, bz);
				Vec3 a0i = a0 + (ai - a), b0i = b0 + (bi - b);
				a0i.z = min(a0i.z, a0.z);
				b0i.z = min(b0i.z, b0.z);
				AddUpperQuad(a0, b0, b, a, side, UPPER_WALL);
				AddUpperQuad(a0i, ai, bi, b0i, side, UPPER_INNER);
				AddUpperQuad(a0, a0i, b0i, b0, side, UPPER_RIM);
				return true;
			};
			for (int32 k = 0; k < Q_RINGS; k++)
			{
				for (int32 j = 0; j < S - 1; j++)
				{
					AddUpperTriangle(outer[k][j], outer[k + 1][j], outer[k + 1][j + 1], side, UPPER_OUTER);
					AddUpperTriangle(outer[k][j], outer[k + 1][j + 1], outer[k][j + 1], side, UPPER_OUTER);
					AddUpperTriangle(inner[k][j], inner[k + 1][j + 1], inner[k + 1][j], side, UPPER_INNER);
					AddUpperTriangle(inner[k][j], inner[k][j + 1], inner[k + 1][j + 1], side, UPPER_INNER);
				}
				if (!sideWall(outer[k][0], outer[k + 1][0], inner[k][0], inner[k + 1][0])) AddUpperQuad(outer[k][0], outer[k + 1][0], inner[k + 1][0], inner[k][0], side, UPPER_RIM);
				if (!sideWall(outer[k][S - 1], outer[k + 1][S - 1], inner[k][S - 1], inner[k + 1][S - 1])) AddUpperQuad(outer[k][S - 1], outer[k + 1][S - 1], inner[k + 1][S - 1], inner[k][S - 1], side, UPPER_RIM);
			}
			for (int32 j = 0; j < S - 1; j++)
			{
					if (!sideWall(outer[Q_RINGS][j], outer[Q_RINGS][j + 1], inner[Q_RINGS][j], inner[Q_RINGS][j + 1])) AddUpperQuad(outer[Q_RINGS][j], outer[Q_RINGS][j + 1], inner[Q_RINGS][j + 1], inner[Q_RINGS][j], side, UPPER_RIM);
			}
			return true;
		}

		// Mode 2 (Concentric): concentric U-shaped rings inset from the sole outline ahead of ring iCut, shaped with the
		// 4th-order polynomial dome and toe-clustered radial spacing, stitched watertightly to ring iCut - 1.
		bool EmitConcentricToeCap(const FootGeometry& foot, const UpperGrid& g, int32 iCut, int32 side)
		{
			constexpr int32 C_RINGS = 16;
			constexpr int32 C_STEPS = 25;
			constexpr int32 S = UPPER_STEPS;
			if (iCut < 2) return false;
			const float xCut = g.x[iCut];
			const float footLen = max(foot.Length(), 0.01f);

			std::vector<Vec2> toePath;
			Vec2 aCut = foot.ToFrame(g.outer[iCut][0]);
			Vec2 bCut = foot.ToFrame(g.outer[iCut][S - 1]);
			if (!ExtractForefootOutline(foot, xCut, aCut, bCut, toePath)) return false;

			std::vector<float> along(toePath.size(), 0.0f);
			for (size_t idx = 1; idx < toePath.size(); idx++) along[idx] = along[idx - 1] + Length(toePath[idx] - toePath[idx - 1]);
			float total = along.back();
			if (total < 0.01f) return false;

			Vec2 rim[C_STEPS];
			for (int32 m = 0; m < C_STEPS; m++)
			{
				float dist = total * (float)m / (float)(C_STEPS - 1);
				size_t seg = 0;
				while (seg + 2 < toePath.size() && along[seg + 1] < dist) seg++;
				float segLen = along[seg + 1] - along[seg];
				rim[m] = Lerp(toePath[seg], toePath[seg + 1], segLen > 0 ? clamp((dist - along[seg]) / segLen, 0.0f, 1.0f) : 0.0f);
			}
			rim[0] = aCut;
			rim[C_STEPS - 1] = bCut;

			const Vec2 anchor = (rim[0] + rim[C_STEPS - 1]) * 0.5f;
			float tau[C_RINGS + 1];
			tau[0] = 0.0f;
			for (int32 k = 1; k < C_RINGS; k++)
			{
				tau[k] = 1.0f - powf(1.0f - (float)k / (float)C_RINGS, 1.45f);
			}
			tau[C_RINGS] = 1.0f;

			// Exact ray-from-anchor parameter (tauV, angV) against the piecewise-linear U-rim
			auto polarOf = [&](const Vec2& f, float& tauV, float& angV) -> bool
			{
				Vec2 d = f - anchor;
				float len = Length(d);
				if (len < 1.0e-5f) { tauV = 0.0f; angV = 0.5f; return true; }
				for (int32 m = 0; m < C_STEPS - 1; m++)
				{
					Vec2 p0 = rim[m] - anchor;
					Vec2 e = rim[m + 1] - rim[m];
					float denom = d.x * e.y - d.y * e.x;
					if (fabsf(denom) < 1.0e-9f) continue;
					float tRay = (p0.x * e.y - p0.y * e.x) / denom;
					float tSeg = (p0.x * d.y - p0.y * d.x) / denom;
					if (tRay > 1.0e-5f && tSeg >= -1.0e-4f && tSeg <= 1.0001f)
					{
						tauV = clamp(1.0f / tRay, 0.0f, 1.2f);
						angV = clamp(((float)m + clamp(tSeg, 0.0f, 1.0f)) / (float)(C_STEPS - 1), 0.0f, 1.0f);
						return true;
					}
				}
				return false;
			};

			// Forefoot crown height clearing the toes cleanly under the 4th-order polynomial dome
			const float H0 = max(g.outer[iCut][S / 2].z - g.soleTop[iCut], 0.015f);
			float Hcrown = H0;
			const float maxCrown = max(H0 * 1.35f, 0.055f);
			for (const Vec3& p : foot.points)
			{
				Vec2 f = foot.ToFrame(p);
				if (f.x < xCut) continue;
				float uf = clamp(f.x / footLen, 0.0f, 1.0f);
				float soleZ = SoleTopZ(foot, uf);
				if (p.z <= soleZ) continue;
				float tv = 0.0f, av = 0.5f;
				if (!polarOf(f, tv, av) || tv >= 1.0f) continue;
				float prof = QuarticLastProfile(tv);
				if (prof < 0.28f) continue;
				float needH = clamp((p.z + UPPER_LINING_CLEARANCE - soleZ) / prof, 0.0f, maxCrown);
				Hcrown = max(Hcrown, needH);
			}

			auto sampleCut = [&](const Vec3(&row)[S], float s) -> Vec3
			{
				float fj = clamp(s, 0.0f, 1.0f) * (float)(S - 1);
				int32 j = clamp((int32)fj, 0, S - 2);
				return Lerp(row[j], row[j + 1], fj - (float)j);
			};

			Vec3 outer[C_RINGS + 1][C_STEPS];
			Vec3 inner[C_RINGS + 1][C_STEPS];
			const Vec3 centreOuter = g.outer[iCut][S / 2];
			const Vec3 centreInner = g.inner[iCut][S / 2];
			for (int32 m = 0; m < C_STEPS; m++) outer[0][m] = centreOuter;

			for (int32 k = 1; k <= C_RINGS; k++)
			{
				float sLow = 0.5f * (1.0f - tau[k]);
				float sHigh = 0.5f * (1.0f + tau[k]);
				Vec3 endLow = sampleCut(g.outer[iCut], sLow);
				Vec3 endHigh = sampleCut(g.outer[iCut], sHigh);
				float prof = QuarticLastProfile(tau[k]);
				for (int32 m = 0; m < C_STEPS; m++)
				{
					if (m == 0) { outer[k][0] = endLow; continue; }
					if (m == C_STEPS - 1) { outer[k][C_STEPS - 1] = endHigh; continue; }
					Vec2 q = anchor + (rim[m] - anchor) * tau[k];
					float uf = clamp(q.x / footLen, 0.0f, 1.0f);
					float soleZ = SoleTopZ(foot, uf);
					if (k == C_RINGS)
					{
						outer[k][m] = foot.FromFrame(q.x, q.y, soleZ);
						continue;
					}
					float ang = (float)m / (float)(C_STEPS - 1);
					float blend = sinf(3.14159265f * ang);
					float zRear = Lerp(endLow.z, endHigh.z, ang);
					float zDome = soleZ + Hcrown * prof;
					float z = max(soleZ, Lerp(zRear, zDome, blend));
					outer[k][m] = foot.FromFrame(q.x, q.y, z);
				}
			}

			// Gentle clearance lift on interior concentric vertices so no toe vertex pokes through
			float raised[C_RINGS + 1][C_STEPS] = { { 0 } };
			for (int32 pass = 0; pass < 8; pass++)
			{
				bool changed = false;
				for (const Vec3& p : foot.points)
				{
					Vec2 f = foot.ToFrame(p);
					if (f.x <= xCut) continue;
					float uf = clamp(f.x / footLen, 0.0f, 1.0f);
					if (p.z <= SoleTopZ(foot, uf)) continue;
					float tv = 0.0f, av = 0.5f;
					if (!polarOf(f, tv, av) || tv <= 0.0f || tv >= 1.0f) continue;
					int32 k = 0;
					while (k + 1 < C_RINGS && tau[k + 1] < tv) k++;
					float dt = tau[k + 1] - tau[k];
					float a = dt > 1.0e-5f ? clamp((tv - tau[k]) / dt, 0.0f, 1.0f) : 0.0f;
					float fm = av * (float)(C_STEPS - 1);
					int32 m = clamp((int32)fm, 0, C_STEPS - 2);
					float b = fm - (float)m;
					float z0 = Lerp(outer[k][m].z, outer[k + 1][m].z, a);
					float z1 = Lerp(outer[k][m + 1].z, outer[k + 1][m + 1].z, a);
					float have = Lerp(z0, z1, b);
					float need = p.z + UPPER_LINING_CLEARANCE;
					if (have >= need) continue;
					const int32 ck[4] = { k, k + 1, k + 1, k };
					const int32 cm[4] = { m, m, m + 1, m + 1 };
					const float cw[4] = { (1 - a) * (1 - b), a * (1 - b), a * b, (1 - a) * b };
					float freeW = 0.0f;
					for (int32 c = 0; c < 4; c++) if (ck[c] > 0) freeW += cw[c];   // The rim may rise, with a wall down to the sole
					if (freeW < 1.0e-4f) continue;
					float lift = (need - have) / freeW;
					for (int32 c = 0; c < 4; c++)
					{
						if (ck[c] <= 0) continue;
						outer[ck[c]][cm[c]].z += lift * cw[c];
						raised[ck[c]][cm[c]] += lift * cw[c];
					}
					changed = true;
				}
				if (!changed) break;
			}
			for (int32 pass = 0; pass < 4; pass++)
			{
				float share[C_RINGS + 1][C_STEPS];
				for (int32 k = 0; k <= C_RINGS; k++)
				{
					for (int32 m = 0; m < C_STEPS; m++)
					{
						share[k][m] = raised[k][m];
						if (k == 0) continue;
						float sum = 0.0f, wt = 0.0f;
						for (int32 dk = -1; dk <= 1; dk++)
						{
							for (int32 dm = -1; dm <= 1; dm++)
							{
								float w = (dk == 0 && dm == 0) ? 4.0f : (dk == 0 || dm == 0) ? 2.0f : 1.0f;
								int32 mm = clamp(m + dm, 0, C_STEPS - 1);
								sum += w * raised[min(k + dk, C_RINGS)][mm];
								wt += w;
							}
						}
						float fade = (m == 0 || m == C_STEPS - 1) ? 1.0f : Maths::SmoothStep01((float)min(m, C_STEPS - 1 - m) / 3.0f) * Maths::SmoothStep01((float)k / 2.0f);
						share[k][m] = max(raised[k][m], fade * sum / wt);
					}
				}
				for (int32 k = 1; k <= C_RINGS; k++)
				{
					for (int32 m = 0; m < C_STEPS; m++)
					{
						outer[k][m].z += share[k][m] - raised[k][m];
						raised[k][m] = share[k][m];
					}
				}
			}


			// The rear chord lies on ring iCut, which the front taper of the grid has brought down below ring iCut - 1, while the first concentric rings rise
			// into the toe dome: a valley across the foot behind the dome. Lift the interior chord vertices to the height of ring iCut - 1 at the same s,
			// so the stitch ribbon carries the instep straight into the dome. The sole rim ends of the chord stay put
			for (int32 m = 0; m < C_STEPS; m++) outer[0][m].z = max(outer[0][m].z, g.outer[iCut - 1][S / 2].z);
			for (int32 k = 1; k <= C_RINGS; k++)
			{
				float sLow = 0.5f * (1.0f - tau[k]);
				float sHigh = 0.5f * (1.0f + tau[k]);
				outer[k][0].z = max(outer[k][0].z, sampleCut(g.outer[iCut - 1], sLow).z);
				outer[k][C_STEPS - 1].z = max(outer[k][C_STEPS - 1].z, sampleCut(g.outer[iCut - 1], sHigh).z);
			}


			// Inner lining: exact match on the rear chord, offset inward along smooth surface normals elsewhere
			for (int32 m = 0; m < C_STEPS; m++) inner[0][m] = centreInner;
			for (int32 k = 1; k <= C_RINGS; k++)
			{
				float sLow = 0.5f * (1.0f - tau[k]);
				float sHigh = 0.5f * (1.0f + tau[k]);
				inner[k][0] = sampleCut(g.inner[iCut], sLow);
				inner[k][C_STEPS - 1] = sampleCut(g.inner[iCut], sHigh);
				for (int32 m = 1; m < C_STEPS - 1; m++)
				{
					Vec3 dr = outer[min(k + 1, C_RINGS)][m] - outer[max(k - 1, 0)][m];
					Vec3 da = outer[k][m + 1] - outer[k][m - 1];
					Vec3 n = NormalizeOr(Cross(dr, da), foot.up, 0.0f);
					// Orient the normal outward by its up component, as the grid lining does, so a normal leaning back toward the heel is not flipped
					if (Dot(n, foot.up) < 0) n = -n;
					inner[k][m] = outer[k][m] - n * UPPER_THICKNESS;
				}
			}

			// Watertight two-pointer stitch ribbon connecting ring iCut - 1 (S vertices) to the concentric rear chord (2*C_RINGS + 1 vertices)
			constexpr int32 CHORD_N = 2 * C_RINGS + 1;
			float sA[S];
			Vec3 outA[S], inA[S];
			for (int32 j = 0; j < S; j++)
			{
				sA[j] = (float)j / (float)(S - 1);
				outA[j] = g.outer[iCut - 1][j];
				inA[j] = g.inner[iCut - 1][j];
			}
			float sB[CHORD_N];
			Vec3 outB[CHORD_N], inB[CHORD_N];
			int32 bi = 0;
			for (int32 k = C_RINGS; k >= 1; k--, bi++)
			{
				sB[bi] = 0.5f * (1.0f - tau[k]);
				outB[bi] = outer[k][0];
				inB[bi] = inner[k][0];
			}
			sB[bi] = 0.5f;
			outB[bi] = centreOuter;
			inB[bi] = centreInner;
			bi++;
			for (int32 k = 1; k <= C_RINGS; k++, bi++)
			{
				sB[bi] = 0.5f * (1.0f + tau[k]);
				outB[bi] = outer[k][C_STEPS - 1];
				inB[bi] = inner[k][C_STEPS - 1];
			}

			int32 ia = 0, ib = 0;
			while (ia < S - 1 || ib < CHORD_N - 1)
			{
				bool advanceB = (ia == S - 1) || (ib < CHORD_N - 1 && sB[ib + 1] <= sA[ia + 1]);
				if (advanceB)
				{
					AddUpperTriangle(outA[ia], outB[ib], outB[ib + 1], side, UPPER_OUTER);
					AddUpperTriangle(inA[ia], inB[ib + 1], inB[ib], side, UPPER_INNER);
					ib++;
				}
				else
				{
					AddUpperTriangle(outA[ia], outB[ib], outA[ia + 1], side, UPPER_OUTER);
					AddUpperTriangle(inA[ia], inA[ia + 1], inB[ib], side, UPPER_INNER);
					ia++;
				}
			}
			// Side rim caps bridging ring iCut - 1 to the concentric rear chord endpoints
			AddUpperQuad(outA[0], outB[0], inB[0], inA[0], side, UPPER_RIM);
			AddUpperQuad(outA[S - 1], outB[CHORD_N - 1], inB[CHORD_N - 1], inA[S - 1], side, UPPER_RIM);

			// Center triangle fan (k = 0 -> 1)
			for (int32 m = 0; m < C_STEPS - 1; m++)
			{
				AddUpperTriangle(centreOuter, outer[1][m], outer[1][m + 1], side, UPPER_OUTER);
				AddUpperTriangle(centreInner, inner[1][m + 1], inner[1][m], side, UPPER_INNER);
			}
			// Concentric U-ring quads (k = 1 .. C_RINGS - 1)
			for (int32 k = 1; k < C_RINGS; k++)
			{
				for (int32 m = 0; m < C_STEPS - 1; m++)
				{
					AddUpperTriangle(outer[k][m], outer[k + 1][m], outer[k + 1][m + 1], side, UPPER_OUTER);
					AddUpperTriangle(outer[k][m], outer[k + 1][m + 1], outer[k][m + 1], side, UPPER_OUTER);
					AddUpperTriangle(inner[k][m], inner[k + 1][m + 1], inner[k + 1][m], side, UPPER_INNER);
					AddUpperTriangle(inner[k][m], inner[k][m + 1], inner[k + 1][m + 1], side, UPPER_INNER);
				}
			}
			// Rim cap all around the U-shaped sole outline, and a wall down to the sole where the rim rose over the toes
			for (int32 m = 0; m < C_STEPS - 1; m++)
			{
				const Vec3& a = outer[C_RINGS][m];
				const Vec3& b = outer[C_RINGS][m + 1];
				Vec2 fa = foot.ToFrame(a), fb = foot.ToFrame(b);
				float za = SoleTopZ(foot, clamp(fa.x / footLen, 0.0f, 1.0f)) - 0.001f;
				float zb = SoleTopZ(foot, clamp(fb.x / footLen, 0.0f, 1.0f)) - 0.001f;
					// Any rise gets a continuous skirt down to the sole, whose bottom carries the rim cap. Only a rim still on the sole keeps its cap at the top
					if (max(a.z - za, b.z - zb) <= 0.0005f)
					{
						AddUpperQuad(outer[C_RINGS][m], outer[C_RINGS][m + 1], inner[C_RINGS][m + 1], inner[C_RINGS][m], side, UPPER_RIM);
						continue;
					}
					// A skirt bottom that sinks into the sole is tucked 1.2 mm inward, onto the top face of the sole
					float az = min(za, a.z), bz = min(zb, b.z);
					Vec2 ja = az < za + 0.0005f ? InsetIntoSole(foot, fa.x, fa.y, 0.0012f) : fa;
					Vec2 jb = bz < zb + 0.0005f ? InsetIntoSole(foot, fb.x, fb.y, 0.0012f) : fb;
					Vec3 a0 = foot.FromFrame(ja.x, ja.y, az), b0 = foot.FromFrame(jb.x, jb.y, bz);
					Vec3 a0i = a0 + (inner[C_RINGS][m] - a), b0i = b0 + (inner[C_RINGS][m + 1] - b);
					a0i.z = min(a0i.z, a0.z);
					b0i.z = min(b0i.z, b0.z);
				AddUpperQuad(a0, b0, b, a, side, UPPER_WALL);
				AddUpperQuad(a0i, inner[C_RINGS][m], inner[C_RINGS][m + 1], b0i, side, UPPER_INNER);
				AddUpperQuad(a0, a0i, b0i, b0, side, UPPER_RIM);
			}
			return true;
		}

		// Dutch clog toe cap controls, for the closed shoe and the boot in every toe cap mode. Applied to the finished bind corners before the normals,
		// so the outer upper, its lining and the rim caps move together and the shoe stays watertight.
		// Match foot top: the base height of the toe cap becomes the top of the foot mesh above each point, plus the upper clearance, never below the sole top.
		// Toe cap arch: an extra lift (or, negative, a lowering) of the rounded toe cap. Both fade to 0 at the forefoot join and at the sole rim
		static constexpr float TOE_CAP_ARCH_MIN = -0.02f, TOE_CAP_ARCH_MAX = 0.06f;

		// The top of the foot at (x, y) in the foot frame: the highest foot vertex within radius, searching a little further if none is near. Falls back to the sole top
		static float FootTopAt(const FootGeometry& foot, float x, float y, float soleZ)
		{
			for (int32 pass = 0; pass < 3; pass++)
			{
				float radius = 0.007f + 0.005f * (float)pass;
				float best = -1.0e9f;
				for (const Vec3& p : foot.points)
				{
					Vec2 f = foot.ToFrame(p);
					float dx = f.x - x, dy = f.y - y;
					if (dx * dx + dy * dy <= radius * radius) best = max(best, p.z);
				}
				if (best > -1.0e8f) return max(best, soleZ);
			}
			return soleZ;
		}

		float ForefootJoinX(const FootGeometry& foot) const
		{
			float minX = 1.0e9f, maxX = -1.0e9f;
			for (auto& q : foot.outline) { minX = min(minX, q.x); maxX = max(maxX, q.x); }
			int32 join = ForefootCutRing() - 1;   // The instep ring the toe caps join: ring iCut for Quartic is one ring ahead of it
			return Lerp(minX + 0.0015f, maxX - 0.0015f, (float)join / (float)(UPPER_RINGS - 1));
		}

		void ShapeClogToeCaps()
		{
			bool closedToe = settings.upperStyle == EShoeUpperStyle::Shoe || settings.upperStyle == EShoeUpperStyle::Boot;
			float arch = clamp(settings.toeCapArch, TOE_CAP_ARCH_MIN, TOE_CAP_ARCH_MAX);
			if (!closedToe || (!settings.matchFootTop && fabsf(arch) < 1.0e-6f)) return;
			for (int32 side = 0; side < 2; side++)
			{
				const FootGeometry& foot = feet[side];
				if (foot.outline.size() < 3) continue;
				float xJoin = ForefootJoinX(foot);
				float maxX = -1.0e9f;
				for (auto& q : foot.outline) maxX = max(maxX, q.x);
				float span = max(maxX - xJoin, 0.01f);
				const int32 outlineCount = (int32)foot.outline.size();
				for (size_t c = 0; c < bindCorners.size(); c++)
				{
					if (cornerFoot[c] != side) continue;
					uint8 group = cornerGroup[c];
					if (group != UPPER_OUTER && group != UPPER_INNER && group != UPPER_RIM) continue;
					Vec3& p = bindCorners[c];
					Vec2 f = foot.ToFrame(p);
					if (f.x <= xJoin) continue;
					float uf = clamp(f.x / max(foot.Length(), 0.01f), 0.0f, 1.0f);
					float soleZ = SoleTopZ(foot, uf);
					float h = p.z - soleZ;
					if (h <= 0.0005f) continue;   // The sole rim, and the rim cap edges on it, stay put
					float t = clamp((f.x - xJoin) / span, 0.0f, 1.0f);
					float d = Maths::Triangulation::GetDistanceToPolygonBoundary(foot.outline.data(), outlineCount, f);
					// 0 at the join, rising to 1 over the first 40% of the toe cap, easing down to 0.7 at the toe tip; 0 at the sole rim; 0 at the sole top
					float wLength = Maths::SmoothStep01(t / 0.40f) * Lerp(1.0f, 0.70f, Maths::SmoothStep01((t - 0.55f) / 0.45f));
					float wRim = Maths::SmoothStep01(d / 0.012f);
					float wUp = Maths::SmoothStep01((h - 0.0005f) / 0.006f);
					float w = wLength * wRim * wUp;
					if (w <= 0.0f) continue;
					float z = p.z;
					if (settings.matchFootTop)
					{
						float base = FootTopAt(foot, f.x, f.y, soleZ) + UPPER_FOOT_CLEARANCE;
						z = Lerp(z, base, w);
					}
					// The arch is fullest over the toes and rounded: a smooth hump on top of the base shape
					z += arch * w;
					z = max(z, soleZ + 0.0005f);
					p.z = z;
				}
			}
		}

		// Toe cap diagnostics: the top of the toe cap, and any lip where the toe cap rises above the instep just behind the forefoot join
		void MeasureToeCaps(ShoeMeshDiagnostics& diag) const
		{
			for (int32 side = 0; side < 2; side++)
			{
				diag.toeCapTopZ[side] = 0;
				diag.toeCapJoinLip[side] = 0;
				const FootGeometry& foot = feet[side];
				if (foot.outline.size() < 3) continue;
				float xJoin = ForefootJoinX(foot);
				constexpr int32 BINS = 40;
				constexpr float BIN = 0.002f;
				float maxOutlineX = -1.0e9f;
				for (auto& q : foot.outline) maxOutlineX = max(maxOutlineX, q.x);
				float toeSpan = max(maxOutlineX - xJoin, 0.01f);
				float x0 = xJoin - 0.030f;
				float top[BINS];
				for (int32 b = 0; b < BINS; b++) top[b] = -1.0e9f;
				for (size_t c = 0; c < bindCorners.size(); c++)
				{
					if (cornerFoot[c] != side || cornerGroup[c] != UPPER_OUTER) continue;
					Vec2 f = foot.ToFrame(bindCorners[c]);
					int32 b = (int32)floorf((f.x - x0) / BIN);
					if (b < 0 || b >= BINS) continue;
					top[b] = max(top[b], bindCorners[c].z);
					if (f.x >= xJoin + 0.35f * toeSpan) diag.toeCapTopZ[side] = max(diag.toeCapTopZ[side], bindCorners[c].z);
				}
				int32 joinBin = (int32)floorf((xJoin - x0) / BIN);
				for (int32 b = max(joinBin - 1, 1); b < min(joinBin + 6, BINS); b++)
				{
					if (top[b] < -1.0e8f) continue;
					float behind = -1.0e9f;
					for (int32 a = max(b - 4, 0); a < b; a++) behind = max(behind, top[a]);
					if (behind > -1.0e8f) diag.toeCapJoinLip[side] = max(diag.toeCapJoinLip[side], top[b] - behind);
				}
			}
		}

		// The lining clearance: the upper lining stays at least this far below the outer upper, where the outer upper is high enough above the sole top
		static constexpr float LINING_CLEARANCE = 0.0012f;
		static constexpr float LINING_SOLE_GAP = 0.0002f;
		static constexpr float LINING_MEET_GAP = 0.00002f;

		// The highest outer upper surface of one foot over (x, y), in bind model space. False if no outer upper triangle covers the point
		// A uniform grid over the XY footprint of the triangles of one foot and one surface group, for the highest triangle over a point (x, y).
		// The lining passes ask this once per lining corner, sample point and foot vertex, and scanning every shoe triangle for each made them
		// quadratic. The query uses raw pointers, so a Debug build pays no checked indexing. The winner is the triangle a scan in corner order
		// picks: the highest, and on equal heights the earliest corner
		struct ShoeXYTriGrid
		{
			static constexpr float CELL = 0.006f;     // Grid cell size, metres: a few shoe triangles per cell
			static constexpr float MARGIN = 0.002f;   // Metres added round each triangle's XY bounds, covering the 1e-6 bounds slack and the -1e-4 barycentric slack of the point tests
			static constexpr int32 MAX_CELLS = 128;   // Most cells along one axis
			float x0 = 0.0f, y0 = 0.0f;
			float invCell = 1.0f / CELL;
			int32 nx = 1, ny = 1;
			std::vector<int32> start;    // Cell c holds items[start[c] .. start[c + 1]), as indices into tris
			std::vector<int32> items;
			std::vector<int32> tris;     // First corner of each triangle of the foot and whichGroup, in corner order
			mutable std::vector<uint32> stamp;
			mutable uint32 curStamp = 0;

			int32 CellOf(float v, float o, int32 n) const
			{
				return clamp((int32)floorf((v - o) * invCell), 0, n - 1);
			}

			void Build(const Vec3* corners, const int32* footOfCorner, const uint8* groupOfCorner, size_t cornerCount, int32 whichSide, uint8 whichGroup)
			{
				start.clear();
				items.clear();
				tris.clear();
				stamp.clear();
				curStamp = 0;
				for (size_t c = 0; c + 2 < cornerCount; c += 3)
				{
					if (footOfCorner[c] != whichSide || groupOfCorner[c] != whichGroup) continue;
					tris.push_back((int32)c);
				}
				if (tris.empty()) return;
				const int32* triPtr = tris.data();
				const int32 triCount = (int32)tris.size();

				float minX = 1.0e9f, minY = 1.0e9f, maxX = -1.0e9f, maxY = -1.0e9f;
				for (int32 i = 0; i < triCount; i++)
				{
					for (int32 k = 0; k < 3; k++)
					{
						const Vec3& p = corners[triPtr[i] + k];
						minX = min(minX, p.x); maxX = max(maxX, p.x);
						minY = min(minY, p.y); maxY = max(maxY, p.y);
					}
				}
				x0 = minX - MARGIN;
				y0 = minY - MARGIN;
				float cell = CELL;
				float span = max(maxX + MARGIN - x0, maxY + MARGIN - y0);
				if (span / cell > (float)(MAX_CELLS - 1)) cell = span / (float)(MAX_CELLS - 1);
				invCell = 1.0f / cell;
				nx = clamp((int32)floorf((maxX + MARGIN - x0) * invCell) + 1, 1, MAX_CELLS);
				ny = clamp((int32)floorf((maxY + MARGIN - y0) * invCell) + 1, 1, MAX_CELLS);

				int32 cells = nx * ny;
				start.assign((size_t)cells + 1, 0);
				int32* startPtr = start.data();
				for (int32 pass = 0; pass < 2; pass++)
				{
					if (pass == 1)
					{
						for (int32 c = 0; c < cells; c++) startPtr[c + 1] += startPtr[c];
						items.assign((size_t)startPtr[cells], 0);
					}
					int32* itemPtr = items.data();
					std::vector<int32> fill;
					int32* fillPtr = nullptr;
					if (pass == 1)
					{
						fill.assign(start.begin(), start.end() - 1);
						fillPtr = fill.data();
					}
					for (int32 i = 0; i < triCount; i++)
					{
						int32 c = triPtr[i];
						float tMinX = min(corners[c].x, min(corners[c + 1].x, corners[c + 2].x)) - MARGIN;
						float tMaxX = max(corners[c].x, max(corners[c + 1].x, corners[c + 2].x)) + MARGIN;
						float tMinY = min(corners[c].y, min(corners[c + 1].y, corners[c + 2].y)) - MARGIN;
						float tMaxY = max(corners[c].y, max(corners[c + 1].y, corners[c + 2].y)) + MARGIN;
						int32 xa = CellOf(tMinX, x0, nx), xb = CellOf(tMaxX, x0, nx);
						int32 ya = CellOf(tMinY, y0, ny), yb = CellOf(tMaxY, y0, ny);
						for (int32 y = ya; y <= yb; y++)
						{
							for (int32 x = xa; x <= xb; x++)
							{
								int32 cellIndex = y * nx + x;
								if (pass == 0) startPtr[cellIndex + 1]++;
								else itemPtr[fillPtr[cellIndex]++] = i;
							}
						}
					}
				}
				stamp.assign((size_t)triCount, 0);
			}

			// The highest triangle over (x, y): its first corner and barycentric weights, as the scan in OuterUpperZAt and LiftLiningOverFoot finds it
			bool HighestAt(const Vec3* corners, float x, float y, OUT size_t& tri, OUT float l[3], OUT float& z) const
			{
				if (items.empty() || tris.empty()) return false;
				const int32* startPtr = start.data();
				const int32* itemPtr = items.data();
				const int32* triPtr = tris.data();
				uint32* stampPtr = stamp.data();
				if (++curStamp == 0)
				{
					for (size_t k = 0; k < stamp.size(); k++) stampPtr[k] = 0;
					curStamp = 1;
				}
				int32 cell = CellOf(y, y0, ny) * nx + CellOf(x, x0, nx);
				bool found = false;
				int32 bestTri = 0x7FFFFFFF;
				float best = 0.0f;
				for (int32 s = startPtr[cell]; s < startPtr[cell + 1]; s++)
				{
					int32 i = itemPtr[s];
					if (stampPtr[i] == curStamp) continue;
					stampPtr[i] = curStamp;
					int32 c = triPtr[i];
					const Vec3& a = corners[c];
					const Vec3& b = corners[c + 1];
					const Vec3& d = corners[c + 2];
					if (x < min(a.x, min(b.x, d.x)) - 1.0e-6f || x > max(a.x, max(b.x, d.x)) + 1.0e-6f) continue;
					if (y < min(a.y, min(b.y, d.y)) - 1.0e-6f || y > max(a.y, max(b.y, d.y)) + 1.0e-6f) continue;
					float det = (b.y - d.y) * (a.x - d.x) + (d.x - b.x) * (a.y - d.y);
					if (fabsf(det) < 1.0e-12f) continue;
					float w1 = ((b.y - d.y) * (x - d.x) + (d.x - b.x) * (y - d.y)) / det;
					float w2 = ((d.y - a.y) * (x - d.x) + (a.x - d.x) * (y - d.y)) / det;
					float w3 = 1.0f - w1 - w2;
					if (w1 < -1.0e-4f || w2 < -1.0e-4f || w3 < -1.0e-4f) continue;
					float zz = w1 * a.z + w2 * b.z + w3 * d.z;
					if (!found || zz > best || (zz == best && c < bestTri))
					{
						found = true;
						best = zz;
						bestTri = c;
						l[0] = w1; l[1] = w2; l[2] = w3;
					}
				}
				if (found)
				{
					tri = (size_t)bestTri;
					z = best;
				}
				return found;
			}
		};

		bool OuterUpperZAt(int32 side, float x, float y, float& z) const
		{
			bool found = false;
			for (size_t c = 0; c + 2 < bindCorners.size(); c += 3)
			{
				if (cornerFoot[c] != side || cornerGroup[c] != UPPER_OUTER) continue;
				const Vec3& a = bindCorners[c];
				const Vec3& b = bindCorners[c + 1];
				const Vec3& d = bindCorners[c + 2];
				float minX = min(a.x, min(b.x, d.x)), maxX = max(a.x, max(b.x, d.x));
				float minY = min(a.y, min(b.y, d.y)), maxY = max(a.y, max(b.y, d.y));
				if (x < minX - 1.0e-6f || x > maxX + 1.0e-6f || y < minY - 1.0e-6f || y > maxY + 1.0e-6f) continue;
				float det = (b.y - d.y) * (a.x - d.x) + (d.x - b.x) * (a.y - d.y);
				if (fabsf(det) < 1.0e-12f) continue;
				float l1 = ((b.y - d.y) * (x - d.x) + (d.x - b.x) * (y - d.y)) / det;
				float l2 = ((d.y - a.y) * (x - d.x) + (a.x - d.x) * (y - d.y)) / det;
				float l3 = 1.0f - l1 - l2;
				if (l1 < -1.0e-4f || l2 < -1.0e-4f || l3 < -1.0e-4f) continue;
				float zz = l1 * a.z + l2 * b.z + l3 * d.z;
				if (!found || zz > z) { z = zz; found = true; }
			}
			return found;
		}

		// The highest lining height allowed at a point under the outer upper at height outerZ: LINING_CLEARANCE below it, but never below the sole top
		float LiningLimitZ(const FootGeometry& foot, float x, float y, float outerZ) const
		{
			Vec2 f = foot.ToFrame(Vec3{ x, y, outerZ });
			float uf = clamp(f.x / max(foot.Length(), 0.01f), 0.0f, 1.0f);
			float soleZ = SoleTopZ(foot, uf) + LINING_SOLE_GAP;
			// Where the outer upper comes down to the sole, the lining may meet it but not rise above it: keep a hair below, so the
			// poke-through measure is below 0 rather than exactly 0 there
			float meet = outerZ - LINING_MEET_GAP;
			return max(outerZ - LINING_CLEARANCE, min(meet, soleZ));
		}

		struct PositionKey
		{
			uint32 x = 0, y = 0, z = 0;
			bool operator == (const PositionKey& other) const { return x == other.x && y == other.y && z == other.z; }
		};

		struct PositionKeyHash
		{
			size_t operator()(const PositionKey& k) const
			{
				uint64 h = (uint64)k.x * 0x9E3779B185EBCA87ull;
				h ^= (uint64)k.y * 0xC2B2AE3D27D4EB4Full + (h << 6) + (h >> 2);
				h ^= (uint64)k.z * 0x165667B19E3779F9ull + (h << 6) + (h >> 2);
				return (size_t)h;
			}
		};

		// Corners that share a position were copied from the same vertex, so their bits match exactly
		static PositionKey KeyOf(cr_vec3 p)
		{
			PositionKey k;
			memcpy(&k.x, &p.x, 4); memcpy(&k.y, &p.y, 4); memcpy(&k.z, &p.z, 4);
			return k;
		}


		// Corners of one foot grouped by position, rebuilt when a lining pass has moved z (the key holds the z bits).
		// A sorted table replaces the hash map of vectors, which allocated a vector per position on every pass and is slow in Debug.
		// Within one position the corners stay in corner order, as the hash map stored them.
		struct ShoePositionTable
		{
			struct Entry
			{
				PositionKey key;
				uint32 corner;
			};
			std::vector<Entry> entries;
			std::vector<PositionKey> outerKeys;

			static bool LessKey(const PositionKey& a, const PositionKey& b)
			{
				if (a.x != b.x) return a.x < b.x;
				if (a.y != b.y) return a.y < b.y;
				return a.z < b.z;
			}

			void Build(const Vec3* corners, const int32* footOfCorner, const uint8* groupOfCorner, size_t cornerCount, int32 side, uint8 outerGroup)
			{
				entries.clear();
				outerKeys.clear();
				for (size_t c = 0; c < cornerCount; c++)
				{
					if (footOfCorner[c] != side) continue;
					entries.push_back(Entry{ KeyOf(corners[c]), (uint32)c });
				}
				std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b)
				{
					if (LessKey(a.key, b.key)) return true;
					if (LessKey(b.key, a.key)) return false;
					return a.corner < b.corner;
				});
				const Entry* e = entries.data();
				for (size_t i = 0; i < entries.size(); i++)
				{
					if (groupOfCorner[e[i].corner] == outerGroup) outerKeys.push_back(e[i].key);
				}
				std::sort(outerKeys.begin(), outerKeys.end(), [](const PositionKey& a, const PositionKey& b) { return LessKey(a, b); });
				outerKeys.erase(std::unique(outerKeys.begin(), outerKeys.end(), [](const PositionKey& a, const PositionKey& b) { return !LessKey(a, b) && !LessKey(b, a); }), outerKeys.end());
			}

			bool IsOuter(const PositionKey& key) const
			{
				const PositionKey* k = outerKeys.data();
				size_t lo = 0, hi = outerKeys.size();
				while (lo < hi)
				{
					size_t mid = (lo + hi) / 2;
					if (LessKey(k[mid], key)) lo = mid + 1;
					else hi = mid;
				}
				return lo < outerKeys.size() && !LessKey(k[lo], key) && !LessKey(key, k[lo]);
			}

			// Range of entries at key: [begin, end)
			void Range(const PositionKey& key, size_t& begin, size_t& end) const
			{
				const Entry* e = entries.data();
				size_t lo = 0, hi = entries.size();
				while (lo < hi)
				{
					size_t mid = (lo + hi) / 2;
					if (LessKey(e[mid].key, key)) lo = mid + 1;
					else hi = mid;
				}
				begin = lo;
				while (lo < entries.size() && !LessKey(e[lo].key, key) && !LessKey(key, e[lo].key)) lo++;
				end = lo;
			}
		};

		// Safety pass after ShapeClogToeCaps: the lining is built inside the outer upper, but the quartic and concentric linings could be offset the
		// wrong way on the back slope of the toe dome, and the clog controls move the outer upper and the lining by weights that depend on each
		// corner's own height, so the lining can end up above the outer upper. Lower every lining vertex, and every point inside a lining triangle,
		// to at least LINING_CLEARANCE below the outer upper above it. Every corner at a moved position (the lining edge of the rim caps included)
		// moves with it, and outer upper corners never move
		void TuckLiningUnderUpper()
		{
			bool closedToe = settings.upperStyle == EShoeUpperStyle::Shoe || settings.upperStyle == EShoeUpperStyle::Boot;
			if (!closedToe) return;
			for (int32 side = 0; side < 2; side++)
			{
				const FootGeometry& foot = feet[side];
				if (foot.outline.size() < 3) continue;

				// Only z moves in these passes, so the XY grid of the outer upper is built once for the side
				ShoeXYTriGrid outerGrid;
				outerGrid.Build(bindCorners.data(), cornerFoot.data(), cornerGroup.data(), bindCorners.size(), side, UPPER_OUTER);
				const Vec3* cornerPtr = bindCorners.data();
				auto outerZAt = [&](float x, float y, float& z) -> bool
				{
					size_t tri = 0;
					float l[3] = { 0.0f, 0.0f, 0.0f };
					return outerGrid.HighestAt(cornerPtr, x, y, tri, l, z);
				};

				ShoePositionTable cornersAt;
				auto mapCorners = [&]()
				{
					cornersAt.Build(bindCorners.data(), cornerFoot.data(), cornerGroup.data(), bindCorners.size(), side, UPPER_OUTER);
				};
				auto lowerTo = [&](cr_vec3 p, float newZ)
				{
					PositionKey key = KeyOf(p);
					if (cornersAt.IsOuter(key)) return;
					size_t begin = 0, end = 0;
					cornersAt.Range(key, begin, end);
					const ShoePositionTable::Entry* e = cornersAt.entries.data();
					Vec3* cornerPtrZ = bindCorners.data();
					const uint8* groupPtr = cornerGroup.data();
					for (size_t i = begin; i < end; i++)
					{
						size_t c = e[i].corner;
						if (groupPtr[c] == UPPER_INNER || groupPtr[c] == UPPER_RIM) cornerPtrZ[c].z = min(cornerPtrZ[c].z, newZ);
					}
				};

				for (int32 pass = 0; pass < 6; pass++)
				{
					mapCorners();   // The keys include z, which earlier passes changed
					bool changed = false;
					// Lining vertices
					for (size_t c = 0; c < bindCorners.size(); c++)
					{
						if (cornerFoot[c] != side || cornerGroup[c] != UPPER_INNER) continue;
						Vec3 p = bindCorners[c];
						float zo = 0;
						if (!outerZAt(p.x, p.y, zo)) continue;
						float limit = LiningLimitZ(foot, p.x, p.y, zo);
						if (p.z > limit) { lowerTo(p, limit); changed = true; }
					}
					// Points inside lining triangles: vertices, edge midpoints and the centroid
					for (size_t c = 0; c + 2 < bindCorners.size(); c += 3)
					{
						if (cornerFoot[c] != side || cornerGroup[c] != UPPER_INNER) continue;
						Vec3 v[3] = { bindCorners[c], bindCorners[c + 1], bindCorners[c + 2] };
						Vec3 samples[7] = {
							v[0], v[1], v[2],
							(v[0] + v[1]) * 0.5f, (v[1] + v[2]) * 0.5f, (v[2] + v[0]) * 0.5f,
							(v[0] + v[1] + v[2]) * (1.0f / 3.0f)
						};
						float excess = 0;
						for (const Vec3& s : samples)
						{
							float zo = 0;
							if (!outerZAt(s.x, s.y, zo)) continue;
							excess = max(excess, s.z - LiningLimitZ(foot, s.x, s.y, zo));
						}
						if (excess <= 0.0f) continue;
						for (const Vec3& q : v) lowerTo(q, q.z - excess - 0.00005f);
						changed = true;
					}
					if (!changed) break;
				}
			}
		}

		// Clearance pass after TuckLiningUnderUpper: the quartic and concentric linings are offset from the outer upper along its normal, which leans
		// forward on the front slope of the toe dome, so over the big toe tip the lining can drop below the foot while the outer upper stays well above it.
		// Lift the lining over every such foot vertex, never above LiningLimitZ under the outer upper. Every corner at a moved position moves with it, the lining edge
		// of the rim caps and the inner face of the rim walls included. Runs before FinishNormalsAndGloss, so the normals follow the moved surfaces
		void LiftLiningOverFoot()
		{
			constexpr float FOOT_GAP = 0.0008f;   // The lining ends this far above the foot vertex, well over the 0.2 mm that CountFootAboveLining allows
			for (int32 side = 0; side < 2; side++)
			{
				const FootGeometry& foot = feet[side];
				if (settings.upperStyle == EShoeUpperStyle::None || settings.upperStyle == EShoeUpperStyle::Sandal || settings.upperStyle == EShoeUpperStyle::HeeledShoe || foot.outline.size() < 3) continue;

				// Only z moves in these passes, so the XY grids of the lining and the outer upper are built once for the side
				ShoeXYTriGrid outerGrid, innerGrid;
				outerGrid.Build(bindCorners.data(), cornerFoot.data(), cornerGroup.data(), bindCorners.size(), side, UPPER_OUTER);
				innerGrid.Build(bindCorners.data(), cornerFoot.data(), cornerGroup.data(), bindCorners.size(), side, UPPER_INNER);
				const Vec3* cornerPtr = bindCorners.data();
				auto outerZAt = [&](float x, float y, float& z) -> bool
				{
					size_t tri = 0;
					float l[3] = { 0.0f, 0.0f, 0.0f };
					return outerGrid.HighestAt(cornerPtr, x, y, tri, l, z);
				};
				float minX = 1.0e9f, maxX = -1.0e9f;
				for (auto& q : foot.outline) { minX = min(minX, q.x); maxX = max(maxX, q.x); }
				float x0 = minX + 0.0015f, span = max(maxX - 0.0015f - x0, 0.01f);

				ShoePositionTable cornersAt;
				auto mapCorners = [&]()
				{
					cornersAt.Build(bindCorners.data(), cornerFoot.data(), cornerGroup.data(), bindCorners.size(), side, UPPER_OUTER);
				};
				// Move every lining corner at p, and the rim corners that share its position, to newZ. Outer upper corners never move here
				auto setLining = [&](cr_vec3 p, float newZ)
				{
					PositionKey key = KeyOf(p);
					if (cornersAt.IsOuter(key)) return;
					size_t begin = 0, end = 0;
					cornersAt.Range(key, begin, end);
					const ShoePositionTable::Entry* e = cornersAt.entries.data();
					Vec3* cornerPtrZ = bindCorners.data();
					const uint8* groupPtr = cornerGroup.data();
					for (size_t i = begin; i < end; i++)
					{
						size_t c = e[i].corner;
						if (groupPtr[c] == UPPER_INNER) cornerPtrZ[c].z = newZ;
						else if (groupPtr[c] == UPPER_RIM)
						{
							// Rim caps on the sole stay on the sole; only rim corners up on the upper follow the lining
							Vec2 fr = foot.ToFrame(cornerPtrZ[c]);
							if (cornerPtrZ[c].z > SoleTopZ(foot, clamp(fr.x / max(foot.Length(), 0.01f), 0.0f, 1.0f)) + 0.003f) cornerPtrZ[c].z = newZ;
						}
					}
				};
				// The highest triangle of a group over (x, y): its index and barycentric weights. False if none covers the point
				auto topTriangleAt = [&](uint8 group, float x, float y, size_t& tri, float l[3]) -> bool
				{
					float z = 0.0f;
					return (group == UPPER_INNER ? innerGrid : outerGrid).HighestAt(cornerPtr, x, y, tri, l, z);
				};
				for (int32 pass = 0; pass < 8; pass++)
				{
					mapCorners();
					bool changed = false;
					for (const Vec3& p : foot.points)
					{
						Vec2 f = foot.ToFrame(p);
						float uf = clamp(f.x / max(foot.Length(), 0.01f), 0.0f, 1.0f);
						if (p.z <= SoleTopZ(foot, uf) + 0.001f) continue;
						float yLow, yHigh;
						if (!OutlineSpan(foot, f.x, yLow, yHigh)) continue;
						float u = (f.x - x0) / span;
						if (settings.upperStyle == EShoeUpperStyle::OpenToe && u > OPEN_TOE_CUT + 0.005f) continue;
						size_t tri = 0;
						float l[3] = { 0, 0, 0 };
						if (!topTriangleAt(UPPER_INNER, p.x, p.y, tri, l)) continue;
						float z = l[0] * bindCorners[tri].z + l[1] * bindCorners[tri + 1].z + l[2] * bindCorners[tri + 2].z;
						float target = p.z + FOOT_GAP;
						if (z >= target) continue;

						// The highest the lining may go over the foot vertex
						float limit = target;
						float zo = 0;
						bool hasOuter = outerZAt(p.x, p.y, zo);
						if (hasOuter) limit = LiningLimitZ(foot, p.x, p.y, zo);
						float want = min(target, limit);
						if (want <= z) continue;

						// Lift the triangle corners in proportion to their weight, but never above their own limit under the outer upper
						float room[3] = { 0, 0, 0 };
						float sumWL = 0, sumW2 = 0;
						for (int32 k = 0; k < 3; k++)
						{
							const Vec3& v = bindCorners[tri + k];
							float zv = 0;
							room[k] = outerZAt(v.x, v.y, zv) ? max(LiningLimitZ(foot, v.x, v.y, zv) - v.z, 0.0f) : 1.0e9f;
							float w = max(l[k], 0.0f);
							sumWL += w * room[k];
							sumW2 += w * w;
						}
						if (sumW2 < 1.0e-6f) continue;
						float amount = (want - z) / sumW2;
						for (int32 k = 0; k < 3; k++)
						{
							Vec3 v = bindCorners[tri + k];
							float dz = min(amount * max(l[k], 0.0f), room[k]);
							if (dz > 0) { setLining(v, v.z + dz); changed = true; }
						}
					}
					if (!changed) break;
				}
			}
		}

		// Diagnostics: the worst height of the lining above the outer upper, over the lining vertices, edge midpoints and centroids of one foot.
		// 0 or less when the lining stays inside the outer upper everywhere
		float MaxLiningPokeThrough(int32 side) const
		{
			float worst = -1.0e9f;
			for (size_t c = 0; c + 2 < bindCorners.size(); c += 3)
			{
				if (cornerFoot[c] != side || cornerGroup[c] != UPPER_INNER) continue;
				const Vec3& a = bindCorners[c];
				const Vec3& b = bindCorners[c + 1];
				const Vec3& d = bindCorners[c + 2];
				Vec3 samples[7] = {
					a, b, d,
					(a + b) * 0.5f, (b + d) * 0.5f, (d + a) * 0.5f,
					(a + b + d) * (1.0f / 3.0f)
				};
				for (const Vec3& s : samples)
				{
					float zo = 0;
					if (!OuterUpperZAt(side, s.x, s.y, zo)) continue;
					worst = max(worst, s.z - zo);
				}
			}
			// Below a micrometre the difference is float rounding of shared rim positions, not a visible poke-through
			return worst < 1.0e-6f ? min(worst, 0.0f) : worst;
		}

		// Boot mode: the shoe's raised quarters leave a shelf of upper between the collar opening, where the shaft starts, and the outer rim of the
		// quarters, which stands outside the shaft as a raised lip. Move that shelf, and the top of the quarter walls, onto the collar edge, so the
		// quarter walls meet the shaft ring 0 and the shaft continues them upward. The vamp ahead of the throat, the collar edge itself and the shaft stay put
		void CollapseBootCollarShelf()
		{
			if (settings.upperStyle != EShoeUpperStyle::Boot) return;
			const size_t n = bindCorners.size();
			if (n == 0 || n % 3 != 0) return;
			std::vector<uint8> movedCorner(n, 0);
			std::vector<uint8> dropTriangle(n / 3, 0);
			for (int32 side = 0; side < 2; side++)
			{
				const FootGeometry& foot = feet[side];
				const std::vector<Vec3>& edge = collarEdge[side];
				const size_t ne = edge.size();
				if (ne < 3 || foot.outline.size() < 3) continue;
				const float footLen = max(foot.Length(), 0.05f);
				std::vector<Vec2> loop(ne, Vec2{ 0, 0 });
				float throatX = -1.0e9f;
				for (size_t k = 0; k < ne; k++)
				{
					loop[k] = foot.ToFrame(edge[k]);
					throatX = max(throatX, loop[k].x);
				}
				const Vec2 centre = collarCentre[side];
				for (size_t c = 0; c < n; c++)
				{
					if (cornerFoot[c] != side || cornerUpper[c] == 0) continue;
					const uint8 grp = cornerGroup[c];
					if (grp != UPPER_OUTER && grp != UPPER_WALL && grp != UPPER_INNER && grp != UPPER_RIM) continue;
					if (IsBootShaftCorner(c, side)) continue;
					if (c >= bootShaftStartCorner[side] && bootShaftEndCorner[side] > bootShaftStartCorner[side]) continue;   // The join collar and folded rim at the top opening
					const Vec3 p = bindCorners[c];
					const Vec2 f = foot.ToFrame(p);
					if (f.x > throatX + 0.001f) continue;   // The vamp ahead of the throat
					// Inside the collar edge: not part of the shelf
					bool inside = false;
					for (size_t k = 0, m = ne - 1; k < ne; m = k++)
					{
						const Vec2& a = loop[k];
						const Vec2& b = loop[m];
						if ((a.y > f.y) != (b.y > f.y))
						{
							float xi = a.x + (f.y - a.y) * (b.x - a.x) / (b.y - a.y);
							if (f.x < xi) inside = !inside;
						}
					}
					if (inside) continue;
					// Nearest point on the collar edge segments (for smooth intermediate wall tapering) and nearest exact vertex (for watertight top-edge welding)
					float best = 1.0e9f;
					Vec2 bestXY{ 0, 0 };
					float bestZ = p.z;
					size_t bestVert = 0;
					float bestVertDistSq = 1.0e18f;
					for (size_t k = 0; k < ne; k++)
					{
						const Vec2& a = loop[k];
						const Vec2& b = loop[(k + 1) % ne];
						float vd2 = LengthSq(f - a);
						if (vd2 < bestVertDistSq) { bestVertDistSq = vd2; bestVert = k; }
						Vec2 ab = b - a;
						float len2 = Dot(ab, ab);
						float segT = len2 > 1.0e-12f ? clamp(Dot(f - a, ab) / len2, 0.0f, 1.0f) : 0.0f;
						Vec2 q = a + ab * segT;
						float d = Length(f - q);
						if (d < best)
						{
							best = d;
							bestXY = q;
							bestZ = Lerp(edge[k].z, edge[(k + 1) % ne].z, segT);
						}
					}
					if (p.z < bestZ - 0.008f)
					{
						// Lower rows of the quarter walls: smoothly taper inward from the sole rim (t = 0) to vertical tangent at the collar edge (t = 1)
						if (grp != UPPER_WALL && grp != UPPER_INNER) continue;
						float soleZ = SoleTopZ(foot, clamp(f.x / footLen, 0.0f, 1.0f));
						float hFrac = clamp((p.z - soleZ) / max(bestZ - soleZ, 0.01f), 0.0f, 1.0f);
						if (hFrac <= 0.02f) continue;   // Anchored in the sole
						float blend = Maths::SmoothStep01(hFrac);
						Vec2 goalXY = bestXY;
						if (grp == UPPER_INNER)
						{
							Vec2 inward = centre - bestXY;
							float li = Length(inward);
							if (li > 1.0e-6f) goalXY = bestXY + inward * (UPPER_THICKNESS / li);
						}
						Vec2 target = Lerp(f, goalXY, blend);
						bindCorners[c] = foot.FromFrame(target.x, target.y, p.z);
						movedCorner[c] = 1;
						continue;
					}
					if (best < 0.0003f && bestVertDistSq < 0.0003f * 0.0003f) continue;   // Already on a collar edge vertex
					if (grp == UPPER_INNER)
					{
						// The lining follows, kept UPPER_THICKNESS inside the collar edge
						Vec2 target = loop[bestVert];
						Vec2 inward = centre - target;
						float li = Length(inward);
						if (li > 1.0e-6f) target = target + inward * (UPPER_THICKNESS / li);
						float targetZ = min(p.z, edge[bestVert].z - UPPER_THICKNESS * 0.5f);
						bindCorners[c] = foot.FromFrame(target.x, target.y, targetZ);
					}
					else
					{
						// Snap to the exact collarEdge vertex so the wall shares vertices and smooth normals with shaft ring 0
						bindCorners[c] = edge[bestVert];
					}
					movedCorner[c] = 1;
				}
			}
			// Shelf triangles now lie flat along the collar edge: drop those whose three corners all ended on the collar edge, and slivers
			std::vector<uint8> onEdge(n, 0);
			for (int32 side = 0; side < 2; side++)
			{
				const FootGeometry& foot = feet[side];
				const std::vector<Vec3>& edge = collarEdge[side];
				const size_t ne = edge.size();
				if (ne < 3 || foot.outline.size() < 3) continue;
				std::vector<Vec2> loop(ne, Vec2{ 0, 0 });
				for (size_t k = 0; k < ne; k++) loop[k] = foot.ToFrame(edge[k]);
				for (size_t c = 0; c < n; c++)
				{
					if (cornerFoot[c] != side || cornerUpper[c] == 0 || IsBootShaftCorner(c, side)) continue;
					const Vec2 f = foot.ToFrame(bindCorners[c]);
					float best = 1.0e9f;
					for (size_t k = 0; k < ne; k++)
					{
						const Vec2& a = loop[k];
						const Vec2& b = loop[(k + 1) % ne];
						Vec2 ab = b - a;
						float len2 = Dot(ab, ab);
						float segT = len2 > 1.0e-12f ? clamp(Dot(f - a, ab) / len2, 0.0f, 1.0f) : 0.0f;
						best = min(best, Length(f - (a + ab * segT)));
					}
					if (best < 0.0005f && fabsf(bindCorners[c].z - edge[0].z) < 0.02f) onEdge[c] = 1;
				}
			}
			bool anyDrop = false;
			for (size_t t = 0; t < n / 3; t++)
			{
				size_t c = 3 * t;
				if (!movedCorner[c] && !movedCorner[c + 1] && !movedCorner[c + 2]) continue;
				int32 side = cornerFoot[c] == 1 ? 1 : 0;
				if (IsBootShaftCorner(c, side)) continue;
				const Vec3& a = bindCorners[c];
				const Vec3& b = bindCorners[c + 1];
				const Vec3& d = bindCorners[c + 2];
				float area2 = Length(Cross(b - a, d - a));
				float longest = max(Length(b - a), max(Length(d - b), Length(a - d)));
				// area2 / longest is twice the shortest altitude: under 0.3 mm the triangle is a sliver along the edge
				bool collapsed = onEdge[c] && onEdge[c + 1] && onEdge[c + 2] && cornerGroup[c] != UPPER_INNER;
				if (collapsed || longest < 1.0e-6f || area2 / longest < 0.0003f)
				{
					dropTriangle[t] = 1;
					anyDrop = true;
				}
			}
			if (anyDrop)
			{
				auto compact = [&](auto& v)
				{
					if (v.size() < n) return;
					size_t w = 0;
					for (size_t t = 0; t < n / 3; t++)
					{
						if (dropTriangle[t]) continue;
						for (size_t k = 0; k < 3; k++) { if (w != 3 * t + k) v[w] = v[3 * t + k]; w++; }
					}
					v.resize(w);
				};
				compact(bindCorners);
				compact(bindNormals);
				compact(cornerUVs);
				compact(cornerFoot);
				compact(cornerUpper);
				compact(cornerGroup);
				compact(cornerAO);
				compact(beadRefs);
				// Shaft corner ranges move back by the corners dropped before them
				for (int32 side = 0; side < 2; side++)
				{
					size_t shiftStart = 0, shiftEnd = 0;
					for (size_t t = 0; t < n / 3; t++)
					{
						if (!dropTriangle[t]) continue;
						if (3 * t < bootShaftStartCorner[side]) shiftStart += 3;
						if (3 * t < bootShaftEndCorner[side]) shiftEnd += 3;
					}
					bootShaftStartCorner[side] -= shiftStart;
					bootShaftEndCorner[side] -= shiftEnd;
				}
			}

			// Fan any non-shaft upper/wall triangle whose top edge spans multiple collarEdge segments across every intermediate collarEdge vertex,
			// eliminating T-junctions and pinhole gaps along the shoe-to-shaft join
			const size_t nAfter = bindCorners.size();
			const size_t triAfter = nAfter / 3;
			for (size_t t = 0; t < triAfter; t++)
			{
				size_t c = 3 * t;
				uint8 grp = cornerGroup[c];
				if (grp != UPPER_WALL && grp != UPPER_OUTER) continue;
				int32 side = cornerFoot[c] == 1 ? 1 : 0;
				if (IsBootShaftCorner(c, side)) continue;
				const std::vector<Vec3>& edge = collarEdge[side];
				const size_t ne = edge.size();
				if (ne < 3) continue;
				int32 eIdx[3] = { -1, -1, -1 };
				int32 onCount = 0;
				for (int32 m = 0; m < 3; m++)
				{
					const Vec3& cp = bindCorners[c + (size_t)m];
					for (size_t k = 0; k < ne; k++)
					{
						if (LengthSq(cp - edge[k]) < 1.0e-7f) { eIdx[m] = (int32)k; onCount++; break; }
					}
				}
				if (onCount != 2) continue;
				int32 offSlot = eIdx[0] < 0 ? 0 : (eIdx[1] < 0 ? 1 : 2);
				int32 slotA = (offSlot + 1) % 3;
				int32 slotB = (offSlot + 2) % 3;
				int32 k0 = eIdx[slotA];
				int32 k1 = eIdx[slotB];
				int32 fwd = (k1 - k0 + (int32)ne) % (int32)ne;
				int32 bwd = (k0 - k1 + (int32)ne) % (int32)ne;
				int32 steps = min(fwd, bwd);
				if (steps < 2 || steps > 8) continue;
				int32 dir = fwd <= bwd ? 1 : -1;
				const Vec3 pOff = bindCorners[c + (size_t)offSlot];
				for (int32 s = 0; s < steps; s++)
				{
					int32 ka = (k0 + dir * s + (int32)ne) % (int32)ne;
					int32 kb = (k0 + dir * (s + 1) + (int32)ne) % (int32)ne;
					Vec3 triPos[3] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
					triPos[offSlot] = pOff;
					triPos[slotA] = edge[(size_t)ka];
					triPos[slotB] = edge[(size_t)kb];
					if (s == 0)
					{
						bindCorners[c + 0] = triPos[0];
						bindCorners[c + 1] = triPos[1];
						bindCorners[c + 2] = triPos[2];
					}
					else
					{
						AddUpperTriangle(triPos[0], triPos[1], triPos[2], side, grp);
						beadRefs.resize(bindCorners.size(), Vec3{ 0, 0, 1 });
					}
				}
			}
		}

		void BuildUpper(int32 side)
		{
			const FootGeometry& foot = feet[side];
			if (settings.upperStyle == EShoeUpperStyle::None || foot.outline.size() < 3) return;
			if (settings.upperStyle == EShoeUpperStyle::Sandal || settings.upperStyle == EShoeUpperStyle::HeeledShoe)
			{
				collarLoop[side].clear();   // No collar on a sandal or heeled shoe, so no collar skinning is carried over
				BuildSandalStrap(side);
				return;
			}
			if (IsWellingtonLike(settings.upperStyle))
			{
				collarLoop[side].clear();   // No ankle collar on a Wellington/Sabaton; skinning blends across wellingtonAnkleZ instead
				BuildWellington(side);
				return;
			}
			UpperGrid g;
			BuildUpperGrid(foot, g);
			collarPoly.clear();
			const bool boot = settings.upperStyle == EShoeUpperStyle::Boot;
			bool quarters = settings.upperStyle == EShoeUpperStyle::Shoe || settings.upperStyle == EShoeUpperStyle::OpenToe || boot;
			if (quarters) FitCollarToAnkle(foot, g, side);
			if (quarters) RaiseQuarters(foot, g, side);
			LiftUpperOverFoot(foot, g);
			bool closedToe = settings.upperStyle == EShoeUpperStyle::Shoe || boot;
			toeCapRounded[side] = false;
			int32 wallMaxRing = UPPER_RINGS - 1;
			if (quarters)
			{
				RoundToeCap(foot, g);
				if (closedToe) SmoothToeRingsAcross(g);
				RecomputeUpperLining(foot, g);
			}
			collarSegments.clear();
			if (closedToe)
			{
				int32 iCut = ForefootCutRing();
				bool emitted = false;
				if (settings.toeCapMode == EShoeToeCapMode::Concentric)
				{
					for (int32 i = 0; i < iCut - 1; i++)
					{
						for (int32 j = 0; j < UPPER_STEPS - 1; j++) EmitUpperCell(g, i, j, side);
					}
					emitted = EmitConcentricToeCap(foot, g, iCut, side);
					if (emitted) wallMaxRing = iCut - 1;   // The Concentric cap stitches back to ring iCut - 1
					else for (int32 j = 0; j < UPPER_STEPS - 1; j++) EmitUpperCell(g, iCut - 1, j, side);   // Fall back to Quartic, which starts one ring ahead
				}
				else
				{
					for (int32 i = 0; i < iCut; i++)
					{
						for (int32 j = 0; j < UPPER_STEPS - 1; j++) EmitUpperCell(g, i, j, side);
					}
				}
				if (!emitted)
				{
					emitted = EmitQuarticToeCap(foot, g, iCut, side);
					if (emitted) wallMaxRing = iCut;   // The Quartic cap starts on ring iCut
				}
				if (!emitted)
				{
					// Degenerate forefoot that neither cap could build: close the toe with the grid rings ahead of the cut, rounded over the toe tip
					for (int32 i = iCut; i < UPPER_RINGS - 1; i++)
					{
						if (i == UPPER_RINGS - 2) { EmitRoundedToeCap(foot, g, side); if (toeCapRounded[side]) continue; }
						for (int32 j = 0; j < UPPER_STEPS - 1; j++) EmitUpperCell(g, i, j, side);
					}
				}
			}
			else
			{
				for (int32 i = 0; i < UPPER_RINGS - 1; i++)
				{
					for (int32 j = 0; j < UPPER_STEPS - 1; j++) EmitUpperCell(g, i, j, side);
				}
			}
			if (quarters) BuildQuarterWalls(foot, g, side, wallMaxRing);
			if (boot) BuildBootShaft(g, side);   // The shaft extends the shoe upper from its collar boundary and carries the folded rim at its top
			else BuildCollarBead(g, side);
		}

		// Almost all human feet have much the same curvature along the toes, which is why shoes only need a shoe size. So the sole outline is a canonical
		// shoe-last outline, scaled to this foot, rather than the silhouette of this foot's own vertices: a rounded heel, a gentle waist, a broad ball and
		// a smooth, rounded, asymmetric toe, as seen in overhead views of shoes and in shoe-last bottom patterns. It is a closed centripetal Catmull-Rom
		// spline through 26 control points, in units of the last length: u from 0 at the back of the heel to 1 at the toe tip, m toward the medial side
		static constexpr int32 LAST_CONTROL_POINTS = 26;
		static constexpr Vec2 LAST_CONTROLS[LAST_CONTROL_POINTS] =
		{
			{ 0.000f,  0.00000f }, { 0.012f, -0.06760f }, { 0.055f, -0.11310f }, { 0.130f, -0.13000f },
			{ 0.220f, -0.13260f }, { 0.330f, -0.13000f }, { 0.450f, -0.16000f }, { 0.560f, -0.18050f },
			{ 0.640f, -0.19000f }, { 0.740f, -0.18240f }, { 0.830f, -0.16000f }, { 0.910f, -0.12600f },
			{ 0.974f, -0.06800f }, { 1.000f,  0.02000f }, { 0.968f,  0.07600f }, { 0.905f,  0.10400f },
			{ 0.820f,  0.12555f }, { 0.700f,  0.13500f }, { 0.600f,  0.13400f }, { 0.500f,  0.12750f },
			{ 0.400f,  0.12000f }, { 0.300f,  0.11760f }, { 0.210f,  0.13260f }, { 0.120f,  0.12740f },
			{ 0.050f,  0.10920f }, { 0.012f,  0.06500f },
		};
		static constexpr float LAST_CLEARANCE = 0.002f;   // The least distance from a foot vertex to the dense last curve, metres. The 64 chords cut a little inside it
		static constexpr float FOOT_FORWARD = 0.003f;     // How far the shoe sits forward on the foot: the heel gains this much room behind the foot while the toe keeps its margin

		// One span of a centripetal Catmull-Rom spline (Barry-Goldman), from p1 to p2, t from 0 to 1
		static Vec2 CentripetalCatmullRom(const Vec2& p0, const Vec2& p1, const Vec2& p2, const Vec2& p3, float s)
		{
			float t0 = 0.0f;
			float t1 = t0 + sqrtf(Length(p1 - p0));
			float t2 = t1 + sqrtf(Length(p2 - p1));
			float t3 = t2 + sqrtf(Length(p3 - p2));
			float t = t1 + (t2 - t1) * s;
			auto lerp = [&](const Vec2& a, const Vec2& b, float ta, float tb) { return tb - ta < 1.0e-12f ? a : a + (b - a) * ((t - ta) / (tb - ta)); };
			Vec2 a1 = lerp(p0, p1, t0, t1), a2 = lerp(p1, p2, t1, t2), a3 = lerp(p2, p3, t2, t3);
			Vec2 b1 = lerp(a1, a2, t0, t2), b2 = lerp(a2, a3, t1, t3);
			return lerp(b1, b2, t1, t2);
		}

		// Resamples a closed polygon to count points spaced evenly by arc length, starting at poly[0]
		static std::vector<Vec2> ResampleClosedEvenly(const std::vector<Vec2>& poly, int32 count)
		{
			size_t n = poly.size();
			std::vector<float> cum(n + 1, 0.0f);
			for (size_t i = 0; i < n; i++) cum[i + 1] = cum[i] + Length(poly[(i + 1) % n] - poly[i]);
			float total = cum[n];
			std::vector<Vec2> out;
			out.reserve(count);
			size_t k = 0;
			for (int32 j = 0; j < count; j++)
			{
				float s = total * (float)j / (float)count;
				while (k < n - 1 && cum[k + 1] < s) k++;
				float seg = cum[k + 1] - cum[k];
				float f = seg < 1.0e-12f ? 0.0f : (s - cum[k]) / seg;
				out.push_back(poly[k] + (poly[(k + 1) % n] - poly[k]) * f);
			}
			return out;
		}

		// The half width of the canonical last at u on one side: sign -1 lateral (m < 0), +1 medial (m > 0). Negative if the line misses that side
		static float LastHalfWidth(const std::vector<Vec2>& can, float u, float sign)
		{
			float best = -1.0f;
			size_t n = can.size();
			for (size_t i = 0; i < n; i++)
			{
				const Vec2& a = can[i];
				const Vec2& b = can[(i + 1) % n];
				if ((a.x - u) * (b.x - u) <= 0.0f && a.x != b.x)
				{
					float m = a.y + (b.y - a.y) * (u - a.x) / (b.x - a.x);
					if (m * sign >= -1.0e-9f) best = max(best, fabsf(m));
				}
			}
			return best;
		}

		// Replaces the radial silhouette in foot.outline with the canonical shoe last, fitted to this foot:
		//  - The last is aligned with the foot's own heel-to-toe axis (from the middle of the heel band to the middle of the toe band), so the left and
		//    right lasts mirror each other along their own axes, whichever way the feet toe out
		//  - The medial side is found from the foremost vertices, which lie toward the big toe
		//  - The last runs from SOLE_MARGIN + FOOT_FORWARD behind the heel to SOLE_MARGIN ahead of the toe
		//  - The medial and lateral half widths are scaled apart, each just enough that every foot vertex on that side stays LAST_CLEARANCE inside the curve
		// The result is 64 points spaced evenly by arc length, anticlockwise in the foot frame
		static void BuildParametricLastOutline(FootGeometry& foot)
		{
			if (foot.points.size() < 8) return;
			std::vector<Vec2> flat;
			flat.reserve(foot.points.size());
			float L = -1.0e9f;
			for (auto& p : foot.points)
			{
				flat.push_back(foot.ToFrame(p));
				L = max(L, flat.back().x);
			}
			if (L < 0.05f) return;

			// The heel-to-toe axis
			auto bandCentre = [&](float a, float b, Vec2& c) -> bool
			{
				float minY = 1.0e9f, maxY = -1.0e9f;
				for (auto& q : flat)
				{
					if (q.x < a * L || q.x > b * L) continue;
					minY = min(minY, q.y);
					maxY = max(maxY, q.y);
				}
				if (minY > maxY) return false;
				c = Vec2{ 0.5f * (a + b) * L, 0.5f * (minY + maxY) };
				return true;
			};
			Vec2 h, t;
			if (!bandCentre(0.06f, 0.16f, h) || !bandCentre(0.90f, 1.0f, t)) return;
			Vec2 ax = t - h;
			float axLen = Length(ax);
			if (axLen < 0.01f) return;
			ax = ax * (1.0f / axLen);
			Vec2 left{ -ax.y, ax.x };

			// Foot vertices along the axis (s) and across it (l)
			std::vector<Vec2> lp;
			lp.reserve(flat.size());
			float sMax = -1.0e9f;
			for (auto& q : flat)
			{
				Vec2 d = q - h;
				lp.push_back(Vec2{ Dot(d, ax), Dot(d, left) });
				sMax = max(sMax, lp.back().x);
			}
			float frontSum = 0.0f;
			int32 frontCount = 0;
			for (auto& a : lp)
			{
				if (a.x > sMax - 0.03f * L) { frontSum += a.y; frontCount++; }
			}
			float ms = frontCount > 0 && frontSum < 0.0f ? -1.0f : 1.0f;   // Sign of the medial side along left
			float sMin = 1.0e9f;
			for (auto& a : lp) { a.y *= ms; sMin = min(sMin, a.x); }   // Now y is toward the medial side

			float back = sMin - (SOLE_MARGIN + FOOT_FORWARD);
			float tip = sMax + SOLE_MARGIN;
			float LL = tip - back;
			if (LL < 0.05f) return;

			// The dense canonical curve, sampled evenly
			std::vector<Vec2> dense;
			constexpr int32 PER_SPAN = 48;
			for (int32 i = 0; i < LAST_CONTROL_POINTS; i++)
			{
				const Vec2& p0 = LAST_CONTROLS[(i + LAST_CONTROL_POINTS - 1) % LAST_CONTROL_POINTS];
				const Vec2& p1 = LAST_CONTROLS[i];
				const Vec2& p2 = LAST_CONTROLS[(i + 1) % LAST_CONTROL_POINTS];
				const Vec2& p3 = LAST_CONTROLS[(i + 2) % LAST_CONTROL_POINTS];
				for (int32 k = 0; k < PER_SPAN; k++) dense.push_back(CentripetalCatmullRom(p0, p1, p2, p3, (float)k / (float)PER_SPAN));
			}
			std::vector<Vec2> can = ResampleClosedEvenly(dense, 512);

			// Scale each side so that every foot vertex on it, plus the clearance, is inside the curve
			// Bin the canonical segments by u, so each foot vertex only tests the segments that can cross its u
			constexpr int32 LAST_BINS = 64;
			float canMinX = can[0].x, canMaxX = can[0].x;
			for (const Vec2& q : can) { canMinX = min(canMinX, q.x); canMaxX = max(canMaxX, q.x); }
			float canSpan = max(canMaxX - canMinX, 1.0e-6f);
			std::vector<int32> lastBinStart((size_t)LAST_BINS + 1, 0);
			auto lastBinOf = [&](float x) -> int32
			{
				return clamp((int32)floorf((x - canMinX) / canSpan * (float)LAST_BINS), 0, LAST_BINS - 1);
			};
			for (size_t i = 0; i < can.size(); i++)
			{
				const Vec2& a = can[i];
				const Vec2& b = can[(i + 1) % can.size()];
				if (a.x == b.x) continue;
				int32 ba = lastBinOf(min(a.x, b.x));
				int32 bb = lastBinOf(max(a.x, b.x));
				for (int32 bin = ba; bin <= bb; bin++) lastBinStart[(size_t)bin + 1]++;
			}
			for (int32 bin = 0; bin < LAST_BINS; bin++) lastBinStart[(size_t)bin + 1] += lastBinStart[(size_t)bin];
			std::vector<int32> lastBinItems((size_t)lastBinStart[(size_t)LAST_BINS], 0);
			std::vector<int32> lastBinFill(lastBinStart.begin(), lastBinStart.end() - 1);
			for (size_t i = 0; i < can.size(); i++)
			{
				const Vec2& a = can[i];
				const Vec2& b = can[(i + 1) % can.size()];
				if (a.x == b.x) continue;
				int32 ba = lastBinOf(min(a.x, b.x));
				int32 bb = lastBinOf(max(a.x, b.x));
				for (int32 bin = ba; bin <= bb; bin++) lastBinItems[(size_t)lastBinFill[(size_t)bin]++] = (int32)i;
			}

			float sMed = 0.0f, sLat = 0.0f;
			for (auto& a : lp)
			{
				float u = (a.x - back) / LL;
				for (int32 side = 0; side < 2; side++)
				{
					float sign = side == 0 ? 1.0f : -1.0f;
					if (a.y * sign <= 0.0f) continue;
					float w = -1.0f;
					if (u >= canMinX && u <= canMaxX)
					{
						int32 bin = lastBinOf(u);
						const Vec2* canPtr = can.data();
						const int32* itemPtr = lastBinItems.data();
						size_t canN = can.size();
						for (int32 s = lastBinStart[(size_t)bin]; s < lastBinStart[(size_t)bin + 1]; s++)
						{
							size_t i = (size_t)itemPtr[s];
							const Vec2& p0 = canPtr[i];
							const Vec2& p1 = canPtr[(i + 1) % canN];
							if ((p0.x - u) * (p1.x - u) <= 0.0f && p0.x != p1.x)
							{
								float m = p0.y + (p1.y - p0.y) * (u - p0.x) / (p1.x - p0.x);
								if (m * sign >= -1.0e-9f) w = max(w, fabsf(m));
							}
						}
					}
					else
					{
						w = LastHalfWidth(can, u, sign);
					}
					if (w < 1.0e-4f) continue;
					float need = (a.y * sign + LAST_CLEARANCE) / (w * LL);
					if (side == 0) sMed = max(sMed, need); else sLat = max(sLat, need);
				}
			}
			if (sMed <= 0.0f || sLat <= 0.0f) return;

			std::vector<Vec2> curve;
			curve.reserve(can.size());
			for (auto& c : can) curve.push_back(Vec2{ back + c.x * LL, (c.y >= 0.0f ? c.y * sMed : c.y * sLat) * LL });
			std::vector<Vec2> samp = ResampleClosedEvenly(curve, 64);

			std::vector<Vec2> out;
			out.reserve(64);
			for (auto& q : samp)
			{
				float l = q.y * ms;
				out.push_back(h + ax * q.x + left * l);
			}
			float area = 0.0f;
			for (size_t i = 0; i < out.size(); i++)
			{
				const Vec2& a = out[i];
				const Vec2& b = out[(i + 1) % out.size()];
				area += a.x * b.y - b.x * a.y;
			}
			if (area < 0.0f) std::reverse(out.begin(), out.end());
			foot.outline.swap(out);
		}

		// Moves the shoe back on the foot by FOOT_FORWARD, keeping the toe where it was: the outline is shifted back by FOOT_FORWARD and stretched
		// forward so its toe end stays put, so the heel and the collar gain FOOT_FORWARD of room behind and beside the ankle while the toe keeps its margin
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

		// Real shoes do not follow the scallops between the toes: the sole and the toe cap spread evenly around one smooth, rounded shoe-last curve.
		// The forefoot and toe arc of the outline, from about 60% of its length forward on both sides, is replaced by its outer convex hull, the points
		// are spread evenly along that hull by their original share of the arc length, the hull path is faired, and the change blends back to the
		// original outline at both ends of the arc. The hull never lies inside the original outline, so no foot vertex is left outside the sole
		struct OutlineArc
		{
			std::vector<int32> arc;   // Outline indices from anchor A to anchor B, in outline order, around the toe tip
		};

		static float Cross2(const Vec2& o, const Vec2& a, const Vec2& b)
		{
			return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
		}

		static float DistanceToSegment(const Vec2& p, const Vec2& a, const Vec2& b)
		{
			Vec2 e = b - a;
			float lenSq = Dot(e, e);
			float t = lenSq < 1.0e-18f ? 0.0f : clamp(Dot(p - a, e) / lenSq, 0.0f, 1.0f);
			return Length(p - (a + e * t));
		}

		// The convex hull of the points, anticlockwise, without collinear points (Andrew's monotone chain)
		static std::vector<Vec2> ConvexHull2D(std::vector<Vec2> pts)
		{
			std::sort(pts.begin(), pts.end(), [](const Vec2& a, const Vec2& b) { return a.x < b.x || (a.x == b.x && a.y < b.y); });
			pts.erase(std::unique(pts.begin(), pts.end(), [](const Vec2& a, const Vec2& b) { return a.x == b.x && a.y == b.y; }), pts.end());
			std::vector<Vec2> hull;
			if (pts.size() < 3) return pts;
			for (int32 half = 0; half < 2; half++)
			{
				size_t base = hull.size();
				for (size_t k = 0; k < pts.size(); k++)
				{
					const Vec2& p = half == 0 ? pts[k] : pts[pts.size() - 1 - k];
					while (hull.size() >= base + 2 && Cross2(hull[hull.size() - 2], hull.back(), p) <= 0.0f) hull.pop_back();
					hull.push_back(p);
				}
				hull.pop_back();
			}
			return hull;
		}

		// The forefoot and toe arc: from the outline point before the arc on one side of the toe tip, round the tip, to the outline point before the arc
		// on the other side, where the arc is the part of the outline ahead of 60% of the outline's length. The anchors are then moved back to the
		// nearest vertices of the convex hull of the arc extended by 3 points at each end, so the smoothed arc meets the unchanged outline on the hull
		static bool FindForefootArc(const std::vector<Vec2>& o, OutlineArc& out)
		{
			out.arc.clear();
			int32 n = (int32)o.size();
			if (n < 8) return false;
			float minX = 1.0e9f, maxX = -1.0e9f;
			int32 tip = 0;
			for (int32 i = 0; i < n; i++)
			{
				minX = min(minX, o[i].x);
				if (o[i].x > maxX) { maxX = o[i].x; tip = i; }
			}
			float span = maxX - minX;
			if (span < 0.01f) return false;
			float xa = minX + 0.60f * span;
			int32 a = tip, b = tip;
			for (int32 guard = 0; guard < n && o[(a - 1 + n) % n].x >= xa; guard++) a = (a - 1 + n) % n;
			for (int32 guard = 0; guard < n && o[(b + 1) % n].x >= xa; guard++) b = (b + 1) % n;

			std::vector<Vec2> ext;
			for (int32 i = (a - 3 + n) % n; ; i = (i + 1) % n)
			{
				ext.push_back(o[i]);
				if (i == (b + 3) % n || (int32)ext.size() > n) break;
			}
			std::vector<Vec2> hull = ConvexHull2D(ext);
			if (hull.size() < 3) return false;
			auto onHull = [&](const Vec2& p)
			{
				float best = 1.0e9f;
				for (size_t k = 0; k < hull.size(); k++) best = min(best, DistanceToSegment(p, hull[k], hull[(k + 1) % hull.size()]));
				return best < 1.0e-6f;
			};
			int32 A = a, B = b;
			for (int32 guard = 0; guard < n && !onHull(o[A]); guard++) A = (A - 1 + n) % n;
			for (int32 guard = 0; guard < n && !onHull(o[B]); guard++) B = (B + 1) % n;
			if (A == B) return false;
			for (int32 i = A; ; i = (i + 1) % n)
			{
				out.arc.push_back(i);
				if (i == B || (int32)out.arc.size() > n) break;
			}
			return out.arc.size() >= 4 && out.arc.size() < (size_t)n;
		}

		static void SmoothForefootOutline(FootGeometry& foot)
		{
			std::vector<Vec2>& o = foot.outline;
			OutlineArc fa;
			if (!FindForefootArc(o, fa)) return;
			const std::vector<Vec2> original = o;
			const int32 n = (int32)o.size();
			const std::vector<int32>& arc = fa.arc;
			const int32 m = (int32)arc.size();

			float minX = 1.0e9f, maxX = -1.0e9f;
			for (auto& q : o) { minX = min(minX, q.x); maxX = max(maxX, q.x); }
			float span = maxX - minX;

			// The hull of the arc extended by 3 points at each end, as in FindForefootArc
			std::vector<Vec2> ext;
			int32 a = arc.front(), b = arc.back();
			for (int32 i = (a - 3 + n) % n; ; i = (i + 1) % n)
			{
				ext.push_back(original[i]);
				if (i == (b + 3) % n || (int32)ext.size() > (size_t)n) break;
			}
			std::vector<Vec2> hull = ConvexHull2D(ext);
			int32 hn = (int32)hull.size();
			if (hn < 3) return;
			auto hullIndexOf = [&](const Vec2& p) -> int32
			{
				for (int32 k = 0; k < hn; k++) if (Length(hull[k] - p) < 1.0e-6f) return k;
				return -1;
			};
			int32 hi = hullIndexOf(original[a]);
			if (hi < 0 || hullIndexOf(original[b]) < 0) return;

			// The hull path from A to B in outline order (both anticlockwise)
			std::vector<Vec2> path{ hull[hi] };
			for (int32 k = hi; Length(hull[k] - original[b]) > 1.0e-6f; )
			{
				k = (k + 1) % hn;
				path.push_back(hull[k]);
				if ((int32)path.size() > hn + 1) return;
			}
			std::vector<float> cum(path.size(), 0.0f);
			for (size_t j = 1; j < path.size(); j++) cum[j] = cum[j - 1] + Length(path[j] - path[j - 1]);
			float total = cum.back();
			std::vector<float> along(m, 0.0f);
			for (int32 j = 1; j < m; j++) along[j] = along[j - 1] + Length(original[arc[j]] - original[arc[j - 1]]);
			if (along.back() < 1.0e-4f || total < 1.0e-4f) return;

			// Spread the arc points evenly along the hull path, keeping their original share of the arc length
			std::vector<Vec2> tgt(m);
			for (int32 j = 0; j < m; j++)
			{
				float s = along[j] / along.back() * total;
				Vec2 q = path.back();
				for (size_t k = 1; k < path.size(); k++)
				{
					if (s <= cum[k] + 1.0e-9f)
					{
						float seg = cum[k] - cum[k - 1];
						float f = seg > 1.0e-9f ? clamp((s - cum[k - 1]) / seg, 0.0f, 1.0f) : 0.0f;
						q = Lerp(path[k - 1], path[k], f);
						break;
					}
				}
				tgt[j] = q;
			}

			// Fair the target polyline, then push any point that ended up inside the hull, or closer than the margin, back out to the margin
			for (int32 it = 0; it < 30; it++)
			{
				std::vector<Vec2> next = tgt;
				for (int32 j = 1; j < m - 1; j++) next[j] = tgt[j] + ((tgt[j - 1] + tgt[j + 1]) * 0.5f - tgt[j]) * 0.5f;
				tgt.swap(next);
			}
			constexpr float HULL_MARGIN = 0.0006f;
			for (int32 j = 1; j < m - 1; j++)
			{
				Vec2 q = tgt[j];
				float best = 1.0e9f;
				int32 bk = 0;
				bool inside = true;
				for (int32 k = 0; k < hn; k++)
				{
					float d = DistanceToSegment(q, hull[k], hull[(k + 1) % hn]);
					if (d < best) { best = d; bk = k; }
					if (Cross2(hull[k], hull[(k + 1) % hn], q) < -1.0e-9f) inside = false;
				}
				float sd = inside ? -best : best;
				if (sd < HULL_MARGIN)
				{
					Vec2 e = hull[(bk + 1) % hn] - hull[bk];
					float el = Length(e);
					if (el < 1.0e-9f) continue;
					Vec2 outward{ e.y / el, -e.x / el };   // The hull is anticlockwise, so its right normal points out
					tgt[j] = q + outward * (HULL_MARGIN - sd);
				}
			}

			// Blend from the unchanged anchors to the smoothed arc over 5% of the outline length
			std::vector<Vec2> res = original;
			float blend = 0.05f * span;
			for (int32 j = 0; j < m; j++)
			{
				float s = min(along[j], along.back() - along[j]);
				float w = Maths::SmoothStep01(s / max(blend, 1.0e-5f));
				res[arc[j]] = Lerp(original[arc[j]], tgt[j], w);
			}

			// Repair any concave turn left along the arc by moving the point to the middle of its neighbours
			for (int32 round = 0; round < 40; round++)
			{
				bool changed = false;
				for (int32 i : arc)
				{
					const Vec2& pa = res[(i - 1 + n) % n];
					const Vec2& pb = res[i];
					const Vec2& pc = res[(i + 1) % n];
					if (Cross2(pa, pb, pc) < -1.0e-12f)
					{
						res[i] = (pa + pc) * 0.5f;
						changed = true;
					}
				}
				if (!changed) break;
			}
			o.swap(res);
		}

		// The number of concave turns (right turns on the anticlockwise outline) along the forefoot and toe arc of the sole outline
		static int32 CountForefootConcaveTurns(const std::vector<Vec2>& o)
		{
			OutlineArc fa;
			if (!FindForefootArc(o, fa)) return 0;
			int32 n = (int32)o.size();
			int32 count = 0;
			for (int32 i : fa.arc)
			{
				const Vec2& pa = o[(i - 1 + n) % n];
				const Vec2& pb = o[i];
				const Vec2& pc = o[(i + 1) % n];
				Vec2 e1 = pb - pa, e2 = pc - pb;
				float turn = atan2f(e1.x * e2.y - e1.y * e2.x, Dot(e1, e2));
				if (turn < -0.002f) count++;   // About -0.1 degrees: ignore rounding noise on straight runs
			}
			return count;
		}

		// The largest turning angle, in degrees, between consecutive edges of the sole outline along the front toe arc: the outline vertices ahead of
		// 85% of the outline's length. A rounded shoe-last nose turns gradually, a pointed one turns sharply at the tip
		static float MaxToeTipTurnDegrees(const std::vector<Vec2>& o)
		{
			int32 n = (int32)o.size();
			if (n < 3) return 0.0f;
			float minX = 1.0e9f, maxX = -1.0e9f;
			for (auto& q : o) { minX = min(minX, q.x); maxX = max(maxX, q.x); }
			float span = maxX - minX;
			if (span < 0.01f) return 0.0f;
			float xa = minX + 0.85f * span;
			float maxTurn = 0.0f;
			for (int32 i = 0; i < n; i++)
			{
				if (o[i].x < xa) continue;
				Vec2 e1 = o[i] - o[(i - 1 + n) % n];
				Vec2 e2 = o[(i + 1) % n] - o[i];
				float turn = atan2f(e1.x * e2.y - e1.y * e2.x, Dot(e1, e2));
				maxTurn = max(maxTurn, fabsf(turn) * (180.0f / 3.14159265f));
			}
			return maxTurn;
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
			if (cornerBoningGroup.size() < n) cornerBoningGroup.resize(n, 0);
			struct Key { int64 x, y, z; int32 group; int32 boning; int32 foot; };
			std::vector<Vec3> sum(n, Vec3{ 0, 0, 0 });
			auto keyOf = [&](size_t c) -> Key
			{
				const Vec3& p = bindCorners[c];
				return Key{ (int64)floorf(p.x * 20000.0f + 0.5f), (int64)floorf(p.y * 20000.0f + 0.5f), (int64)floorf(p.z * 20000.0f + 0.5f), (int32)cornerGroup[c], (int32)cornerBoningGroup[c], cornerFoot[c] };
			};
			auto less = [](const Key& a, const Key& b)
			{
				if (a.group != b.group) return a.group < b.group;
				if (a.boning != b.boning) return a.boning < b.boning;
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
				uint8 part = cornerGroup[tri] == SOLE_TOP ? 1 : cornerGroup[tri] == SOLE_BOTTOM ? 2 : cornerGroup[tri] == SOLE_SIDE ? 3 : 0;
				for (size_t k = 0; k < 3; k++) solePart[tri + k] = part;
			}
			for (size_t tri = 0; tri + 2 < n; tri += 3)
			{
				if (!IsSoleGroup(cornerGroup[tri])) continue;
				Vec3 fn = faceN[tri];
				bool flip = false;
				if (solePart[tri] == 1) flip = fn.z < 0;
				else if (solePart[tri] == 2) flip = fn.z > 0;
				else if (solePart[tri] == 3)
				{
					// Outward is the outline's own outward normal, which faces out all round the perimeter, the toe and heel tips included
					const FootGeometry& f = feet[cornerFoot[tri] == 1 ? 1 : 0];
					Vec3 centre = (bindCorners[tri] + bindCorners[tri + 1] + bindCorners[tri + 2]) * (1.0f / 3.0f);
					Vec2 q = f.ToFrame(centre);
					Vec2 o = OutlineOutwardAt(f, q.x, q.y);
					Vec3 outward = f.forward * o.x + f.lateral * o.y;
					flip = Dot(fn, outward) < 0;
				}
				if (flip) for (size_t k = 0; k < 3; k++) faceN[tri + k] = -faceN[tri + k];
			}
			// Turn every curved face the same way before averaging, so faces of opposite winding do not cancel at shared vertices and leave a facet
			if (beadRefs.size() < n) beadRefs.resize(n, Vec3{ 0, 0, 1 });
			for (size_t tri = 0; tri + 2 < n; tri += 3)
			{
				uint8 grp = cornerGroup[tri];
				if (IsSoleGroup(grp)) continue;
				Vec3 fn = faceN[tri];
				bool flip = false;
				if (grp == UPPER_BEAD || IsBoningRiser(cornerBoningGroup[tri]))
				{
					Vec3 outward = beadRefs[tri] + beadRefs[tri + 1] + beadRefs[tri + 2];
					flip = Dot(fn, outward) < 0;
				}
				else if (grp == UPPER_WALL)
				{
					int32 sd = cornerFoot[tri] == 1 ? 1 : 0;
					const FootGeometry& f = feet[sd];
					Vec3 centre = (bindCorners[tri] + bindCorners[tri + 1] + bindCorners[tri + 2]) * (1.0f / 3.0f);
					Vec2 q = f.ToFrame(centre);
					Vec3 outward = centre - f.FromFrame(q.x, 0.0f, centre.z);
					outward = outward - f.up * Dot(outward, f.up);
					if (q.x < 0.02f) outward = outward - f.forward * (0.02f - q.x);
					flip = Dot(fn, outward) < 0;
				}
				else if (grp == UPPER_OUTER && (settings.upperStyle == EShoeUpperStyle::Boot || IsWellingtonLike(settings.upperStyle)))
				{
					int32 sd = cornerFoot[tri] == 1 ? 1 : 0;
					const FootGeometry& f = feet[sd];
					if (IsBootShaftCorner(tri, sd))
					{
						Vec3 centre = (bindCorners[tri] + bindCorners[tri + 1] + bindCorners[tri + 2]) * (1.0f / 3.0f);
						Vec3 outward = centre - f.FromFrame(collarCentre[sd].x, collarCentre[sd].y, centre.z);
						outward = outward - f.up * Dot(outward, f.up);
						flip = Dot(fn, outward) < 0;
					}
					else
					{
						// The Wellington's triangles are small (under about 60 mm2, a cross under 1.3e-4), shorter than NormalizeOr's default
						// minimum length (3.2e-4), so the unit normal fell back to f.up and every side triangle was treated as a top face and
						// turned by the sign of its z alone: side triangles that lean down were flipped inward, leaving inward and split normals
						// along the sides of the heel and ankle. Accept any non zero cross for the Wellington; the Boot keeps its test
						Vec3 unitN = NormalizeOr(fn, f.up, IsWellingtonLike(settings.upperStyle) ? 0.0f : NORMALIZE_MIN_LENGTH);
						if (fabsf(Dot(unitN, f.up)) > 0.5f)
						{
							flip = Dot(fn, f.up) < 0;
						}
						else
						{
							Vec3 centre = (bindCorners[tri] + bindCorners[tri + 1] + bindCorners[tri + 2]) * (1.0f / 3.0f);
							Vec3 outward = centre - f.FromFrame(collarCentre[sd].x, collarCentre[sd].y, centre.z);
							outward = outward - f.up * Dot(outward, f.up);
							flip = Dot(fn, outward) < 0;
						}
					}
				}
				if (flip) for (size_t k = 0; k < 3; k++) faceN[tri + k] = -faceN[tri + k];
			}
			for (size_t c = 0; c < n; c++) { keys[c] = keyOf(c); }
			// The quarter walls meet the raised rim of the upper along the sole outline: shade across that join as one smooth surface
			for (size_t c = 0; c < n; c++) if (keys[c].group == UPPER_WALL) keys[c].group = UPPER_OUTER;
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
					bindNormals[c] = NormalizeOr(acc, bindNormals[c], 0.0f);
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
					float up = Maths::SmoothStep01((bindNormals[c].z - 0.35f) / 0.5f);
					cornerGloss[c] = Lerp(upperSide, upperTop, up);
				}
				else if (cornerGroup[c] == UPPER_BEAD)
				{
					// The folded rim: the upper's side gloss on the outer lip, falling to a matte 0.03 on the darkened inner lip
					float ao = c < cornerAO.size() ? cornerAO[c] : 1.0f;
					float fold = clamp((1.0f - ao) / (1.0f - AO_DARK), 0.0f, 1.0f);
					cornerGloss[c] = Lerp(upperSide, min(upperSide, AO_LIP_GLOSS), fold);
				}
				else if (!IsSoleGroup(cornerGroup[c])) cornerGloss[c] = upperSide;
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
					float up = Maths::SmoothStep01((bindNormals[c].z - 0.35f) / 0.5f);
					cornerGloss[c] = Lerp(upperSide, upperTop, up);
				}
				else if (cornerGroup[c] == UPPER_BEAD)
				{
					// The folded rim: the upper's side gloss on the outer lip, falling to a matte 0.03 on the darkened inner lip
					float ao = c < cornerAO.size() ? cornerAO[c] : 1.0f;
					float fold = clamp((1.0f - ao) / (1.0f - AO_DARK), 0.0f, 1.0f);
					cornerGloss[c] = Lerp(upperSide, min(upperSide, AO_LIP_GLOSS), fold);
				}
				else if (!IsSoleGroup(cornerGroup[c])) cornerGloss[c] = upperSide;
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
					if (beadRefs.size() > t + 2) std::swap(beadRefs[t + 1], beadRefs[t + 2]);
					if (cornerAO.size() > t + 2) std::swap(cornerAO[t + 1], cornerAO[t + 2]);
					if (cornerBoningGroup.size() > t + 2) std::swap(cornerBoningGroup[t + 1], cornerBoningGroup[t + 2]);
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
			float back = 1.0f - Maths::SmoothStep01((u - 0.14f) / 0.24f);
			if (back <= 0.0f) return 0.0f;
			float h = p.z - SoleTopZ(foot, clamp(u, 0.0f, 1.0f));
			float top = max(0.02f, 0.75f * settings.collarHeight);
			float height = Maths::SmoothStep01((h - 0.008f) / max(0.005f, top - 0.008f));
			return back * height;
		}

		// How much a corner of the collar and its folded rim follows the nearby ankle and lower leg skin: the folded rim all round the opening,
		// so its inner lip stays embedded in the flesh as the ankle bends, and the upper within COLLAR_SKIN_REACH of the collar edge, fading out
		float CollarSkinBlend(const FootGeometry& foot, int32 side, cr_vec3 p, bool rim) const
		{
			const std::vector<Vec2>& loop = collarLoop[side];
			if (loop.size() < 3) return 0.0f;
			Vec2 f = foot.ToFrame(p);
			float u = f.x / max(foot.Length(), 0.01f);
			float h = p.z - SoleTopZ(foot, clamp(u, 0.0f, 1.0f));
			float height = Maths::SmoothStep01((h - 0.008f) / 0.02f);
			if (rim) return max(height, 0.6f);
			float best = Maths::Triangulation::GetDistanceToPolygonBoundary(loop.data(), (int32)loop.size(), f);
			return height * (1.0f - Maths::SmoothStep01(best / COLLAR_SKIN_REACH));
		}

		static constexpr float COLLAR_SKIN_REACH = 0.02f;   // How far from the collar edge the upper takes on the ankle skinning, metres

		// Gives every corner its skinning bones, after the winding is final. Body vertices are in the same bind model space as the bind corners
		// A uniform grid of body vertex indices, for the 4 nearest vertices of a shoe corner. Raw pointers in the query, so Debug pays no checked indexing.
		struct FootVertexGrid
		{
			Vec3 lo{ 0, 0, 0 };
			float cell = 0.02f;
			float invCell = 50.0f;
			int32 nx = 1, ny = 1, nz = 1;
			std::vector<int32> start;
			std::vector<int32> items;

			int32 CellOf(float v, float o, int32 n) const
			{
				return clamp((int32)floorf((v - o) * invCell), 0, n - 1);
			}

			int32 UnclampedCell(float v, float o) const
			{
				return (int32)floorf((v - o) * invCell);
			}

			int32 Index(int32 x, int32 y, int32 z) const { return (z * ny + y) * nx + x; }

			void Build(const Vec3* positions, const int32* ids, int32 count)
			{
				start.clear();
				items.clear();
				if (!positions || !ids || count <= 0) return;
				Vec3 bMin = positions[ids[0]];
				Vec3 bMax = bMin;
				for (int32 i = 1; i < count; i++)
				{
					Vec3 q = positions[ids[i]];
					bMin.x = min(bMin.x, q.x); bMin.y = min(bMin.y, q.y); bMin.z = min(bMin.z, q.z);
					bMax.x = max(bMax.x, q.x); bMax.y = max(bMax.y, q.y); bMax.z = max(bMax.z, q.z);
				}
				lo = bMin;
				cell = 0.02f;
				invCell = 1.0f / cell;
				auto countAxis = [&](float a, float b) { int32 n = (int32)floorf((b - a) * invCell) + 1; return n < 1 ? 1 : (n > 128 ? 128 : n); };
				nx = countAxis(bMin.x, bMax.x);
				ny = countAxis(bMin.y, bMax.y);
				nz = countAxis(bMin.z, bMax.z);
				float span = max(bMax.x - bMin.x, max(bMax.y - bMin.y, bMax.z - bMin.z));
				if (span / cell > 127.0f)
				{
					cell = span / 127.0f;
					invCell = 1.0f / cell;
					nx = countAxis(bMin.x, bMax.x);
					ny = countAxis(bMin.y, bMax.y);
					nz = countAxis(bMin.z, bMax.z);
				}
				int32 cells = nx * ny * nz;
				start.assign((size_t)cells + 1, 0);
				int32* startPtr = start.data();
				for (int32 i = 0; i < count; i++)
				{
					Vec3 q = positions[ids[i]];
					startPtr[Index(CellOf(q.x, lo.x, nx), CellOf(q.y, lo.y, ny), CellOf(q.z, lo.z, nz)) + 1]++;
				}
				for (int32 c = 0; c < cells; c++) startPtr[c + 1] += startPtr[c];
				items.assign((size_t)startPtr[cells], 0);
				std::vector<int32> fill(start.begin(), start.end() - 1);
				int32* fillPtr = fill.data();
				int32* itemPtr = items.data();
				for (int32 i = 0; i < count; i++)
				{
					Vec3 q = positions[ids[i]];
					int32 c = Index(CellOf(q.x, lo.x, nx), CellOf(q.y, lo.y, ny), CellOf(q.z, lo.z, nz));
					itemPtr[fillPtr[c]++] = ids[i];
				}
			}

			// The NEAREST nearest vertex indices, ordered by squared distance, then by vertex index, as a scan in increasing index order with a strict < insertion does
			void Nearest4(cr_vec3 p, const Vec3* positions, int32 nearest, float* bestD, int32* bestV) const
			{
				for (int32 k = 0; k < nearest; k++) { bestD[k] = 1.0e30f; bestV[k] = -1; }
				if (items.empty() || !positions) return;
				const int32* startPtr = start.data();
				const int32* itemPtr = items.data();
				int32 cx = UnclampedCell(p.x, lo.x);
				int32 cy = UnclampedCell(p.y, lo.y);
				int32 cz = UnclampedCell(p.z, lo.z);
				int32 outside = 0;
				if (cx < 0) outside = max(outside, -cx);
				if (cy < 0) outside = max(outside, -cy);
				if (cz < 0) outside = max(outside, -cz);
				if (cx >= nx) outside = max(outside, cx - nx + 1);
				if (cy >= ny) outside = max(outside, cy - ny + 1);
				if (cz >= nz) outside = max(outside, cz - nz + 1);
				int32 maxRing = max(nx, max(ny, nz)) + outside + 1;
				int32 found = 0;
				for (int32 r = 0; r <= maxRing; r++)
				{
					if (found >= nearest && r > 1)
					{
						float minPossible = (float)(r - 1) * cell;
						if (minPossible > 0.0f && minPossible * minPossible > bestD[nearest - 1]) break;
					}
					int32 x0 = cx - r, x1 = cx + r;
					int32 y0 = cy - r, y1 = cy + r;
					int32 z0 = cz - r, z1 = cz + r;
					for (int32 z = z0; z <= z1; z++)
					{
						if (z < 0 || z >= nz) continue;
						bool zShell = (z == z0 || z == z1);
						for (int32 y = y0; y <= y1; y++)
						{
							if (y < 0 || y >= ny) continue;
							bool yzShell = zShell || (y == y0 || y == y1);
							for (int32 x = x0; x <= x1; x++)
							{
								if (x < 0 || x >= nx) continue;
								if (!yzShell && x != x0 && x != x1) continue;
								int32 c = Index(x, y, z);
								for (int32 k = startPtr[c]; k < startPtr[c + 1]; k++)
								{
									int32 v = itemPtr[k];
									float d = LengthSq(positions[v] - p);
									for (int32 m = 0; m < nearest; m++)
									{
										bool better = d < bestD[m] || (d == bestD[m] && bestV[m] >= 0 && v < bestV[m]);
										if (better)
										{
											for (int32 s = nearest - 1; s > m; s--) { bestD[s] = bestD[s - 1]; bestV[s] = bestV[s - 1]; }
											bestD[m] = d;
											bestV[m] = v;
											if (found < nearest) found++;
											break;
										}
									}
								}
							}
						}
					}
				}
			}
		};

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
					float reach = (settings.upperStyle == EShoeUpperStyle::Boot || IsWellingtonLike(settings.upperStyle)) ? max(0.25f, settings.bootHeight + 0.08f) : 0.25f;
					if (q.z > foot.lowestZ + reach) continue;
					nearFoot[side].push_back((int32)v);
				}
			}
			FootVertexGrid footGrid[2];
			std::vector<Vec3> bodyPositions(vertices.nElements);
			for (size_t v = 0; v < vertices.nElements; v++) bodyPositions[v] = vertices.data[v].position;
			const Vec3* bodyPosPtr = bodyPositions.data();
			for (int32 side = 0; side < 2; side++)
			{
				if (!nearFoot[side].empty()) footGrid[side].Build(bodyPosPtr, nearFoot[side].data(), (int32)nearFoot[side].size());
			}

			for (size_t c = 0; c < n; c++)
			{
				if (cornerUpper[c] == 0) continue;
				const FootGeometry& foot = feet[cornerFoot[c] == 1 ? 1 : 0];
				if (foot.footBone < 0 || foot.footBone >= boneCount || foot.outline.size() < 3) continue;
				float blend = max(HeelSkinBlend(foot, bindCorners[c]), CollarSkinBlend(foot, cornerFoot[c] == 1 ? 1 : 0, bindCorners[c], cornerGroup[c] == UPPER_BEAD));
				if (settings.upperStyle == EShoeUpperStyle::Boot)
				{
					// The boot shaft, from the ankle collar up, and its top rim follow the nearby leg skin, fully from a little above the collar
					int32 sd = cornerFoot[c] == 1 ? 1 : 0;
					const std::vector<Vec3>& edge = collarEdge[sd];
					if (!edge.empty())
					{
						float edgeZ = 0;
						for (const Vec3& e : edge) edgeZ += e.z;
						edgeZ /= (float)edge.size();
						float z = bindCorners[c].z;
						if (z >= edgeZ - 0.004f)
						{
							float up = Maths::SmoothStep01((z - edgeZ + 0.004f) / 0.05f);
							blend = max(blend, Lerp(max(blend, 0.6f), 1.0f, up));
						}
					}
				}
				else if (IsWellingtonLike(settings.upperStyle))
				{
					// The Wellington top rim and shaft follow the nearby leg skin, blending smoothly across the ankle so ankle flexion deforms cleanly
					int32 sd = cornerFoot[c] == 1 ? 1 : 0;
					if (cornerGroup[c] == UPPER_BEAD)
					{
						blend = 1.0f;
					}
					else
					{
						float zRef = wellingtonAnkleZ[sd];
						float z = bindCorners[c].z;
						float up = Maths::SmoothStep01((z - (zRef - 0.045f)) / 0.060f);
						blend = max(blend, up);
					}
				}
				if (blend <= 0.0f) continue;

				// The nearest body vertices of this side of the doll, within reach of this foot
				float bestD[NEAREST] = { 1.0e30f, 1.0e30f, 1.0e30f, 1.0e30f };
				int32 bestV[NEAREST] = { -1, -1, -1, -1 };
				footGrid[cornerFoot[c] == 1 ? 1 : 0].Nearest4(bindCorners[c], bodyPosPtr, NEAREST, bestD, bestV);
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

		// ---- Collar opening fitted to the ankle: the opening is widened until its edge stands outside the ankle and lower leg all round ----

		static constexpr int32 COLLAR_BINS = 64;
		static constexpr float COLLAR_CLEARANCE = 0.0055f;   // How far outside the ankle and lower leg the collar edge stands, metres
		static constexpr float COLLAR_WALL = 0.0004f;        // Least width of upper left between the collar edge and the sole outline, metres
		std::vector<Vec2> collarLoop[2];     // Foot frame xy of the fitted collar edge, per foot, for the skinning of the collar and its rim
		Vec2 collarCentre[2] = { { 0, 0 }, { 0, 0 } };

		// The (u, s) of the upper surface point above the foot frame point (x, y)
		static bool ParamAtFrame(const FootGeometry& foot, const UpperGrid& g, float x, float y, Vec2& us)
		{
			float span = g.x[UPPER_RINGS - 1] - g.x[0];
			if (span < 0.01f) return false;
			float yLow = 0, yHigh = 0;
			if (!OutlineSpan(foot, x, yLow, yHigh)) return false;
			us = Vec2{ (x - g.x[0]) / span, (y - yLow) / (yHigh - yLow) };
			return true;
		}

		// Widens the collar opening of one foot so that its edge is COLLAR_CLEARANCE outside the ankle and lower leg, measured from the doll's own
		// vertices in the band around the collar, but never inside the default oval, and never closer than COLLAR_WALL to the sole outline
		void FitCollarToAnkle(const FootGeometry& foot, const UpperGrid& g, int32 side)
		{
			collarLoop[side].clear();
			float grow = clamp((settings.collarHeight - 0.055f) / 0.065f, -1.0f, 1.0f);
			float halfWidth = 0.26f + 0.05f * grow;
			float throat = 0.46f + 0.05f * grow;
			float back = 0.10f - 0.02f * grow;
			float cu = 0.5f * (back + throat), ru = 0.5f * (throat - back);

			// The default oval, sampled evenly by angle in (u, s)
			std::vector<Vec2> ovalFrame;
			Vec2 centre{ 0, 0 };
			for (int32 k = 0; k < COLLAR_BINS; k++)
			{
				float a = 6.2831853f * (float)k / (float)COLLAR_BINS;
				Vec3 p = SurfaceAt(g, cu + ru * cosf(a), 0.5f + halfWidth * sinf(a), false);
				ovalFrame.push_back(foot.ToFrame(p));
				centre = centre + ovalFrame.back();
			}
			centre = centre * (1.0f / (float)COLLAR_BINS);
			collarCentre[side] = centre;
			float throatX = foot.ToFrame(SurfaceAt(g, throat, 0.5f, false)).x;

			// Radius of the default oval from the centre, per angular bin
			float ovalR[COLLAR_BINS];
			for (int32 b = 0; b < COLLAR_BINS; b++) ovalR[b] = -1.0f;
			for (int32 k = 0; k < COLLAR_BINS; k++)
			{
				Vec2 a = ovalFrame[(size_t)k] - centre;
				Vec2 b = ovalFrame[(size_t)((k + 1) % COLLAR_BINS)] - centre;
				for (int32 m = 0; m < 8; m++)
				{
					Vec2 q = Lerp(a, b, (float)m / 8.0f);
					float r = Length(q);
					if (r < 1.0e-5f) continue;
					float ang = atan2f(q.y, q.x);
					if (ang < 0) ang += 6.2831853f;
					int32 bin = clamp((int32)(ang / 6.2831853f * COLLAR_BINS), 0, COLLAR_BINS - 1);
					ovalR[bin] = ovalR[bin] < 0 ? r : min(ovalR[bin], r);
				}
			}
			for (int32 b = 0; b < COLLAR_BINS; b++)
			{
				if (ovalR[b] >= 0) continue;
				for (int32 k = 1; k < COLLAR_BINS; k++)
				{
					float a = ovalR[(b + k) % COLLAR_BINS];
					if (a >= 0) { ovalR[b] = a; break; }
				}
				if (ovalR[b] < 0) return;
			}

			// The ankle and lower leg: vertices in the band around the collar, behind the throat of the opening (the instep and toes in front of it are
			// covered by the vamp, not enclosed by the collar)
			float soleTop = SoleTopZ(foot, 0.28f);
			float zLow = soleTop + 0.5f * settings.collarHeight;
			float zHigh = soleTop + settings.collarHeight + 0.03f;
			float legR[COLLAR_BINS];
			for (int32 b = 0; b < COLLAR_BINS; b++) legR[b] = -1.0f;
			for (const Vec3& p : foot.legPoints)
			{
				if (p.z < zLow || p.z > zHigh) continue;
				Vec2 f = foot.ToFrame(p);
				if (f.x > throatX + 0.004f) continue;
				Vec2 q = f - centre;
				float r = Length(q);
				if (r < 1.0e-5f || r > 0.09f) continue;
				float ang = atan2f(q.y, q.x);
				if (ang < 0) ang += 6.2831853f;
				int32 bin = clamp((int32)(ang / 6.2831853f * COLLAR_BINS), 0, COLLAR_BINS - 1);
				legR[bin] = max(legR[bin], r);
			}

			float target[COLLAR_BINS];
			for (int32 b = 0; b < COLLAR_BINS; b++)
			{
				// Take the leg radius of this bin and its neighbours, so a sparse band still covers the surface between its vertices
				float leg = legR[b];
				leg = max(leg, legR[(b + COLLAR_BINS - 1) % COLLAR_BINS]);
				leg = max(leg, legR[(b + 1) % COLLAR_BINS]);
				target[b] = leg >= 0 ? max(ovalR[b], leg + COLLAR_CLEARANCE) : ovalR[b];
			}
			// Smooth the widening, keeping it outside the target
			for (int32 pass = 0; pass < 2; pass++)
			{
				float sm[COLLAR_BINS];
				for (int32 b = 0; b < COLLAR_BINS; b++)
				{
					float a = target[(b + COLLAR_BINS - 1) % COLLAR_BINS], c = target[(b + 1) % COLLAR_BINS];
					sm[b] = max(target[b], 0.25f * a + 0.5f * target[b] + 0.25f * c);
				}
				for (int32 b = 0; b < COLLAR_BINS; b++) target[b] = sm[b];
			}

			// Keep the edge on the upper: inside the sole outline by COLLAR_WALL, but never inside the default oval
			std::vector<Vec2> poly;
			for (int32 b = 0; b < COLLAR_BINS; b++)
			{
				float ang = 6.2831853f * ((float)b + 0.5f) / (float)COLLAR_BINS;
				Vec2 dir{ cosf(ang), sinf(ang) };
				float limit = target[b];
				for (float t = 0.0f; t < 0.15f; t += 0.0005f)
				{
					Vec2 p = centre + dir * t;
					float yLow = 0, yHigh = 0;
					if (!OutlineSpan(foot, p.x, yLow, yHigh) || p.y < yLow + COLLAR_WALL || p.y > yHigh - COLLAR_WALL) { limit = t; break; }
				}
				float r = min(target[b], max(limit, ovalR[b]));
				Vec2 p = centre + dir * r;
				Vec2 us{ 0, 0 };
				if (!ParamAtFrame(foot, g, p.x, p.y, us)) return;
				poly.push_back(us);
				collarLoop[side].push_back(p);
			}
			collarPoly.swap(poly);
		}

		// ---- Folded AO collar rim: the collar edge rolls over a rounded shoulder and folds inward and down into the ankle ----

		struct CollarSegment
		{
			UpperParam a, b;
		};
		std::vector<CollarSegment> collarSegments;

		static constexpr float AO_SHOULDER = 0.0025f;   // Radius of the rounded shoulder over the collar edge, metres
		static constexpr float AO_SKIRT = 0.0025f;      // How far the rim overlaps the outer upper below the edge, metres
		static constexpr float AO_INWARD = 0.009f;      // How far the fold reaches inward from the shoulder, metres
		static constexpr float AO_DROP = 0.005f;        // How far the inner lip of the fold drops below the top of the shoulder, metres
		static constexpr float AO_DARK = 0.20f;
		static constexpr float AO_LIP_GLOSS = 0.03f;   // Gloss of the inner lip of the fold         // Brightness of the upper colour at the inner lip of the fold
		static constexpr int32 AO_ARC = 4;              // Steps of the rounded shoulder
		static constexpr int32 AO_FOLD = 4;             // Steps of the inward fold
		static constexpr uint8 UPPER_BEAD = 4;

		// True if a cut edge lies on the collar opening (not on the open-toe cut)
		bool IsCollarEdge(const UpperParam& a, const UpperParam& b) const
		{
			if (settings.upperStyle == EShoeUpperStyle::Boot) return true;
			if (settings.upperStyle != EShoeUpperStyle::Shoe && settings.upperStyle != EShoeUpperStyle::OpenToe) return false;
			float mu = 0.5f * (a.u + b.u), ms = 0.5f * (a.s + b.s);
			// The polygon field is a distance in (u, s); the default oval's field is quadratic
			return fabsf(CollarCover(mu, ms)) < (collarPoly.size() < 3 ? 0.02f : 0.004f);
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
			// The folded rim is a closed ring around the fitted collar polygon, sampled once per polygon vertex, so no segment can be lost where the
			// clipped collar edges fail to chain (T-junctions leave a segment with ends that match neither neighbour, and a chain of one segment was dropped)
			const bool ring = collarPoly.size() >= 3;
			if (!ring && nSeg < 3) return;
			std::vector<uint8> used(nSeg, ring ? 1 : 0);

			// Opening centre, for the outward direction away from the ankle
			float grow = clamp((settings.collarHeight - 0.055f) / 0.065f, -1.0f, 1.0f);
			float throat = 0.46f + 0.05f * grow;
			float back = 0.10f - 0.02f * grow;
			Vec3 centre = SurfaceAt(g, 0.5f * (back + throat), 0.5f, false);

			for (size_t start = 0; start < (ring ? 1 : nSeg); start++)
			{
				if (!ring && used[start]) continue;
				// Chain segments into a loop or a run
				std::vector<UpperParam> chain;
				bool closed = false;
				if (ring)
				{
					for (const Vec2& p : collarPoly) chain.push_back(UpperParam{ p.x, p.y });
					closed = true;
				}
				else used[start] = 1;
				if (!ring)
				{
					chain.push_back(collarSegments[start].a);
					chain.push_back(collarSegments[start].b);
				}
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

				// Profile points per ring: the outer surface below the edge, the outer lip, the rounded shoulder over the top, then the inward fold
				// down into the ankle
				constexpr int32 PROFILE = AO_ARC + 2 + AO_FOLD;
				std::vector<Vec3> rings(n * PROFILE, Vec3{ 0, 0, 0 });
				std::vector<Vec3> ringRef(n * PROFILE, Vec3{ 0, 0, 1 });   // Direction the visible side of the rim faces, per profile point
				std::vector<float> profileAO(PROFILE, 1.0f);                  // Brightness of the upper colour along the profile
				for (int32 k = 0; k < PROFILE; k++)
				{
					if (k <= 1) profileAO[(size_t)k] = 1.0f;
					else if (k < 2 + AO_ARC) profileAO[(size_t)k] = Lerp(1.0f, 0.8f, (float)(k - 1) / (float)AO_ARC);
					else profileAO[(size_t)k] = Lerp(0.8f, AO_DARK, (float)(k - 1 - AO_ARC) / (float)AO_FOLD);
				}
				std::vector<Vec3> ringOut(n, Vec3{ 0, 0, 0 });
				std::vector<Vec3> ringTan(n, Vec3{ 1, 0, 0 });
				for (size_t p = 0; p < n; p++)
				{
					const UpperParam& q = chain[p];
					Vec3 o = SurfaceAt(g, q.u, q.s, false);

					// Tangent along the loop
					size_t prev = p > 0 ? p - 1 : (closed ? n - 1 : 0);
					size_t next = p + 1 < n ? p + 1 : (closed ? 0 : n - 1);
					Vec3 tangent = SurfaceAt(g, chain[next].u, chain[next].s, false) - SurfaceAt(g, chain[prev].u, chain[prev].s, false);
					tangent = NormalizeOr(tangent, foot.forward);
					ringTan[p] = tangent;

					// Horizontal outward: away from the centre of the opening, across the tangent
					Vec3 c3 = foot.FromFrame(collarCentre[side].x, collarCentre[side].y, 0.0f);
					Vec3 outward = o - c3;
					outward = outward - foot.up * Dot(outward, foot.up);
					outward = outward - tangent * Dot(outward, tangent);
					outward = NormalizeOr(outward, NormalizeOr(Cross(tangent, foot.up), foot.forward));
					Vec3 flat = o - c3;
					flat = flat - foot.up * Dot(flat, foot.up);
					if (Dot(outward, flat) < 0) outward = -outward;
					ringOut[p] = outward;
					Vec3 up = foot.up;

					// Outer skirt: the outer surface a little below the edge, so the rim joins the upper without a gap
					size_t w = p * PROFILE;
					rings[w + 0] = o - up * AO_SKIRT;
					// Outer lip, level with the edge
					rings[w + 1] = o;
					// Rounded shoulder over the top, from facing outward to facing up
					constexpr float HALF_PI = 1.5707963f;
					for (int32 k = 1; k <= AO_ARC; k++)
					{
						float t = HALF_PI * (float)k / (float)AO_ARC;
						rings[w + 1 + (size_t)k] = o + outward * (AO_SHOULDER * cosf(t)) + up * (AO_SHOULDER * sinf(t));
					}
					// The inward fold: from the top of the shoulder, inward toward the ankle and down, ending inside the flesh
					Vec3 top = o + up * AO_SHOULDER;
					for (int32 k = 1; k <= AO_FOLD; k++)
					{
						float t = (float)k / (float)AO_FOLD;
						// Ease the fold: it leaves the shoulder heading inward, and steepens a little as it goes down
						rings[w + 1 + AO_ARC + (size_t)k] = top - outward * (AO_INWARD * t) - up * (AO_DROP * t * t);
					}
					// Centre the shoulder on the edge rather than outside it, so the lip rolls over the edge itself
					for (int32 k = 1; k <= AO_ARC; k++) rings[w + 1 + (size_t)k] = rings[w + 1 + (size_t)k] - outward * AO_SHOULDER;
					for (int32 k = 1; k <= AO_FOLD; k++) rings[w + 1 + AO_ARC + (size_t)k] = rings[w + 1 + AO_ARC + (size_t)k] - outward * AO_SHOULDER;
				}

				// The visible side of each profile point: perpendicular to the profile, facing up, or toward the opening where the profile is upright
				for (size_t p = 0; p < n; p++)
				{
					for (int32 k = 0; k < PROFILE; k++)
					{
						int32 ka = max(k - 1, 0), kb = min(k + 1, PROFILE - 1);
						Vec3 d = rings[p * PROFILE + (size_t)kb] - rings[p * PROFILE + (size_t)ka];
						Vec3 nrm = Cross(ringTan[p], d);
						nrm = nrm - ringTan[p] * Dot(nrm, ringTan[p]);
						nrm = NormalizeOr(nrm, foot.up);
						float upness = Dot(nrm, foot.up);
						// The outer skirt below the edge is seen from outside; the rest of the rim is seen from above, or from the opening where it is upright
						bool faceOutward = k == 0;
						if (fabsf(upness) > 0.05f && !faceOutward) { if (upness < 0) nrm = -nrm; }
						else if (faceOutward) { if (Dot(nrm, ringOut[p]) < 0) nrm = -nrm; }
						else if (Dot(nrm, ringOut[p]) > 0) nrm = -nrm;
						ringRef[p * PROFILE + (size_t)k] = nrm;
					}
				}

				size_t last = closed ? n : n - 1;
				for (size_t p = 0; p < last; p++)
				{
					size_t q = (p + 1) % n;
					for (int32 k = 0; k + 1 < PROFILE; k++)
					{
						Vec3 a = rings[p * PROFILE + (size_t)k], b = rings[q * PROFILE + (size_t)k];
						Vec3 c = rings[q * PROFILE + (size_t)k + 1], d = rings[p * PROFILE + (size_t)k + 1];
						Vec3 ra = ringRef[p * PROFILE + (size_t)k] + ringRef[q * PROFILE + (size_t)k];
						Vec3 rb = ringRef[p * PROFILE + (size_t)k + 1] + ringRef[q * PROFILE + (size_t)k + 1];
						float ao0 = profileAO[(size_t)k], ao1 = profileAO[(size_t)k + 1];
						AddBeadTriangleAO(a, b, c, side, ra, ao0, ao0, ao1);
						AddBeadTriangleAO(a, c, d, side, rb, ao0, ao1, ao1);
					}
				}
				if (!closed)
				{
					// Cap the ends of an open run
					for (int32 end = 0; end < 2; end++)
					{
						size_t p = end == 0 ? 0 : n - 1;
						Vec3 mid{ 0, 0, 0 };
						for (int32 k = 0; k < PROFILE; k++) mid = mid + rings[p * PROFILE + (size_t)k];
						mid = mid * (1.0f / (float)PROFILE);
						Vec3 along = end == 0 ? -ringTan[p] : ringTan[p];
						for (int32 k = 0; k + 1 < PROFILE; k++)
						{
							AddBeadTriangleAO(mid, rings[p * PROFILE + (size_t)k], rings[p * PROFILE + (size_t)k + 1], side, along, 1.0f, profileAO[(size_t)k], profileAO[(size_t)k + 1]);
						}
					}
				}
			}
			collarSegments.clear();
		}

		std::vector<Vec3> beadRefs;    // Per corner, the direction the visible side of the rim faces, meaningful when cornerGroup is UPPER_BEAD
		std::vector<float> cornerAO;   // Per corner, brightness of the colour: 1 everywhere but the folded collar rim, down to AO_DARK at its inner lip

		void AddBeadTriangleAO(const Vec3& a, const Vec3& b, const Vec3& c, int32 side, cr_vec3 visibleSide, float aoA, float aoB, float aoC)
		{
			AddUpperTriangle(a, b, c, side, UPPER_BEAD);
			beadRefs.resize(bindCorners.size(), Vec3{ 0, 0, 1 });
			cornerAO.resize(bindCorners.size(), 1.0f);
			const float ao[3] = { aoA, aoB, aoC };
			for (size_t k = 0; k < 3; k++)
			{
				beadRefs[bindCorners.size() - 3 + k] = visibleSide;
				cornerAO[bindCorners.size() - 3 + k] = ao[k];
			}
		}

		// The rim's normals face its visible side: up over the shoulder and the fold, outward on the outer skirt. Run after FinishNormalsAndGloss,
		// before OrientWindingToNormals
		void OrientBeadNormals()
		{
			size_t n = bindCorners.size();
			if (beadRefs.size() < n) beadRefs.resize(n, Vec3{ 0, 0, 1 });
			for (size_t t = 0; t + 2 < n; t += 3)
			{
				if (cornerGroup[t] != UPPER_BEAD) continue;
				Vec3 outward = beadRefs[t] + beadRefs[t + 1] + beadRefs[t + 2];
				Vec3 nrm = bindNormals[t] + bindNormals[t + 1] + bindNormals[t + 2];
				if (Dot(nrm, outward) < 0)
				{
					for (size_t k = 0; k < 3; k++) bindNormals[t + k] = -bindNormals[t + k];
				}
			}
		}

		// The quarter walls face out of the shoe, away from the middle line of their foot. Run after FinishNormalsAndGloss, before OrientWindingToNormals
		void OrientWallNormals()
		{
			size_t n = bindCorners.size();
			for (size_t t = 0; t + 2 < n; t += 3)
			{
				if (cornerGroup[t] != UPPER_WALL) continue;
				const FootGeometry& f = feet[cornerFoot[t] == 1 ? 1 : 0];
				Vec3 c = (bindCorners[t] + bindCorners[t + 1] + bindCorners[t + 2]) * (1.0f / 3.0f);
				Vec2 q = f.ToFrame(c);
				Vec3 outward = c - f.FromFrame(q.x, 0.0f, c.z);
				if (q.x < 0.01f) outward = outward - f.forward * 0.01f;
				Vec3 nrm = bindNormals[t] + bindNormals[t + 1] + bindNormals[t + 2];
				if (Dot(nrm, outward) < 0)
				{
					for (size_t k = 0; k < 3; k++) bindNormals[t + k] = -bindNormals[t + k];
				}
			}
		}

		// ---- Outward orientation of every shoe layer ----
		// Rococo draws clockwise triangles as front faces, so the visible front of a triangle faces against Cross(b - a, c - a). The stored normals decide
		// the winding (OrientWindingToNormals), so each layer's normals must point to its true visible side: out of the shoe for the sole, the outer upper,
		// the quarter walls, the boot shaft, the rim caps and the collar rim, and into the shoe cavity for the lining


		struct ShoeTriInfo
		{
			Vec3 c{ 0, 0, 0 };       // Centroid, bind model space
			Vec3 front{ 0, 0, 1 };   // Unit direction the front face looks along, -Cross(b - a, c - a)
			float area = 0;
			int32 side = 0;
			uint8 group = 0;
		};

		static Vec3 TriangleFront(cr_vec3 a, cr_vec3 b, cr_vec3 c, float& area)
		{
			Vec3 fn = Cross(b - a, c - a);
			float len = Length(fn);
			area = 0.5f * len;
			return len > 1.0e-12f ? -fn / len : Vec3{ 0, 0, 0 };
		}

		// A uniform 3D grid of triangle centroids of one foot, for the nearest triangle centroid of given groups. OrientShoeLayersOutward asked this
		// for nearly every triangle and scanned every other triangle each time, which was quadratic in the shoe's triangle count. Raw pointers in the
		// query keep it cheap in Debug. The result is the one the scan in increasing triangle order found: the nearest, and on equal distances the earliest
		struct ShoeCentroidGrid
		{
			static constexpr float CELL = 0.006f;    // Grid cell size, metres
			static constexpr int32 MAX_CELLS = 128;  // Most cells along one axis
			Vec3 lo{ 0, 0, 0 };
			float cell = CELL;
			float invCell = 1.0f / CELL;
			int32 nx = 1, ny = 1, nz = 1;
			std::vector<int32> start;
			std::vector<int32> items;    // Triangle indices, grouped by cell
			std::vector<int32> order;    // Every triangle of the foot, for the scan when the nearest is farther than the rings search cheaply

			int32 CellOf(float v, float o, int32 n) const
			{
				return clamp((int32)floorf((v - o) * invCell), 0, n - 1);
			}

			int32 Index(int32 x, int32 y, int32 z) const { return (z * ny + y) * nx + x; }

			void Build(const ShoeTriInfo* info, size_t triCount, int32 side)
			{
				start.clear();
				items.clear();
				order.clear();
				for (size_t t = 0; t < triCount; t++) if (info[t].side == side) order.push_back((int32)t);
				if (order.empty()) return;
				const int32* ord = order.data();
				const int32 count = (int32)order.size();
				Vec3 bMin = info[ord[0]].c, bMax = bMin;
				for (int32 i = 1; i < count; i++)
				{
					const Vec3& q = info[ord[i]].c;
					bMin.x = min(bMin.x, q.x); bMin.y = min(bMin.y, q.y); bMin.z = min(bMin.z, q.z);
					bMax.x = max(bMax.x, q.x); bMax.y = max(bMax.y, q.y); bMax.z = max(bMax.z, q.z);
				}
				lo = bMin;
				cell = CELL;
				float span = max(bMax.x - bMin.x, max(bMax.y - bMin.y, bMax.z - bMin.z));
				if (span / cell > (float)(MAX_CELLS - 1)) cell = span / (float)(MAX_CELLS - 1);
				invCell = 1.0f / cell;
				auto countAxis = [&](float a, float b) { return clamp((int32)floorf((b - a) * invCell) + 1, 1, MAX_CELLS); };
				nx = countAxis(bMin.x, bMax.x);
				ny = countAxis(bMin.y, bMax.y);
				nz = countAxis(bMin.z, bMax.z);
				int32 cells = nx * ny * nz;
				start.assign((size_t)cells + 1, 0);
				int32* startPtr = start.data();
				for (int32 i = 0; i < count; i++)
				{
					const Vec3& q = info[ord[i]].c;
					startPtr[Index(CellOf(q.x, lo.x, nx), CellOf(q.y, lo.y, ny), CellOf(q.z, lo.z, nz)) + 1]++;
				}
				for (int32 c = 0; c < cells; c++) startPtr[c + 1] += startPtr[c];
				items.assign((size_t)startPtr[cells], 0);
				std::vector<int32> fill(start.begin(), start.end() - 1);
				int32* fillPtr = fill.data();
				int32* itemPtr = items.data();
				for (int32 i = 0; i < count; i++)
				{
					const Vec3& q = info[ord[i]].c;
					itemPtr[fillPtr[Index(CellOf(q.x, lo.x, nx), CellOf(q.y, lo.y, ny), CellOf(q.z, lo.z, nz))]++] = ord[i];
				}
			}

			int32 Nearest(const ShoeTriInfo* info, size_t t, uint32 groupMask, float minDistance) const
			{
				int32 best = -1;
				float bestD = 1.0e9f;
				if (items.empty()) return best;
				const int32* startPtr = start.data();
				const int32* itemPtr = items.data();
				const Vec3 p = info[t].c;
				const int32 side = info[t].side;
				auto consider = [&](int32 u)
				{
					if ((size_t)u == t || info[u].side != side || ((groupMask >> info[u].group) & 1u) == 0) return;
					float d = Length(info[u].c - p);
					if (d < minDistance) return;
					if (d < bestD || (d == bestD && best >= 0 && u < best)) { bestD = d; best = u; }
				};
				int32 cx = CellOf(p.x, lo.x, nx), cy = CellOf(p.y, lo.y, ny), cz = CellOf(p.z, lo.z, nz);
				int32 maxRing = max(nx, max(ny, nz));
				// Rings beyond this many cells cost more to walk than a scan of the foot's triangles
				constexpr int32 MAX_RINGS_BEFORE_SCAN = 6;
				for (int32 r = 0; r <= maxRing; r++)
				{
					if (best >= 0)
					{
						// Every cell outside this ring is at least (r - 1) cells away from p
						float minPossible = (float)(r - 1) * cell;
						if (r > 1 && minPossible > bestD) return best;
					}
					if (r > MAX_RINGS_BEFORE_SCAN)
					{
						best = -1;
						bestD = 1.0e9f;
						const int32* ord = order.data();
						for (size_t i = 0; i < order.size(); i++) consider(ord[i]);
						return best;
					}
					int32 x0 = cx - r, x1 = cx + r, y0 = cy - r, y1 = cy + r, z0 = cz - r, z1 = cz + r;
					for (int32 z = z0; z <= z1; z++)
					{
						if (z < 0 || z >= nz) continue;
						bool zShell = (z == z0 || z == z1);
						for (int32 y = y0; y <= y1; y++)
						{
							if (y < 0 || y >= ny) continue;
							bool yzShell = zShell || (y == y0 || y == y1);
							for (int32 x = x0; x <= x1; x++)
							{
								if (x < 0 || x >= nx) continue;
								if (!yzShell && x != x0 && x != x1) continue;
								int32 c = Index(x, y, z);
								for (int32 k = startPtr[c]; k < startPtr[c + 1]; k++) consider(itemPtr[k]);
							}
						}
					}
				}
				return best;
			}
		};


		// The horizontal outward direction of the sole outline at the outline point nearest to (x, y), in the foot frame. The outline is anticlockwise
		static Vec2 OutlineOutwardAt(const FootGeometry& foot, float x, float y)
		{
			const auto& o = foot.outline;
			size_t n = o.size();
			float best = 1.0e9f;
			Vec2 result{ 1, 0 };
			for (size_t i = 0; i < n; i++)
			{
				const Vec2& a = o[i];
				const Vec2& b = o[(i + 1) % n];
				float dx = b.x - a.x, dy = b.y - a.y;
				float l2 = dx * dx + dy * dy;
				float t = l2 > 0 ? clamp(((x - a.x) * dx + (y - a.y) * dy) / l2, 0.0f, 1.0f) : 0.0f;
				float px = a.x + t * dx, py = a.y + t * dy;
				float d = (x - px) * (x - px) + (y - py) * (y - py);
				if (d < best && l2 > 0)
				{
					best = d;
					float l = sqrtf(l2);
					result = Vec2{ dy / l, -dx / l };
				}
			}
			return result;
		}

		void OrientShoeLayersOutward()
		{
			size_t n = bindCorners.size();
			if (n < 3) { return; }
			if (beadRefs.size() < n) beadRefs.resize(n, Vec3{ 0, 0, 1 });
			size_t triCount = n / 3;
			std::vector<ShoeTriInfo> info(triCount);
			for (size_t t = 0; t < triCount; t++)
			{
				size_t k = 3 * t;
				ShoeTriInfo& s = info[t];
				s.c = (bindCorners[k] + bindCorners[k + 1] + bindCorners[k + 2]) * (1.0f / 3.0f);
				s.front = TriangleFront(bindCorners[k], bindCorners[k + 1], bindCorners[k + 2], s.area);
				s.side = cornerFoot[k] == 1 ? 1 : 0;
				s.group = cornerGroup[k];
			}

			// Nearest triangle centroid of the given groups on the same foot, ignoring triangles closer than minDistance (a rim cap shares its edges
			// with the surfaces it joins, so their centroids are the nearest ones lying inside the material)
			ShoeCentroidGrid centroidGrid[2];
			centroidGrid[0].Build(info.data(), triCount, 0);
			centroidGrid[1].Build(info.data(), triCount, 1);
			const ShoeTriInfo* infoPtr = info.data();
			auto nearestOf = [&](size_t t, uint32 groupMask, float minDistance) -> int32
			{
				return centroidGrid[infoPtr[t].side == 1 ? 1 : 0].Nearest(infoPtr, t, groupMask, minDistance);
			};
			const uint32 INNER_BIT = 1u << UPPER_INNER;
			const uint32 OUTER_BITS = (1u << UPPER_OUTER) | (1u << UPPER_WALL);

			std::vector<Vec3> want(triCount, Vec3{ 0, 0, 0 });
			for (size_t t = 0; t < triCount; t++)
			{
				const ShoeTriInfo& s = info[t];
				if (s.area < 1.0e-12f) continue;
				const FootGeometry& f = feet[s.side];
				Vec2 q = f.ToFrame(s.c);
				switch (s.group)
				{
				case SOLE_GROUP:
				case SOLE_TOP:
				case SOLE_BOTTOM:
				case SOLE_SIDE:
				{
					if (settings.upperStyle == EShoeUpperStyle::HeeledShoe) break;
					if (s.group == SOLE_TOP) want[t] = f.up;
					else if (s.group == SOLE_BOTTOM) want[t] = -f.up;
					else
					{
						Vec2 o = OutlineOutwardAt(f, q.x, q.y);
						want[t] = f.forward * o.x + f.lateral * o.y;
					}
					break;
				}
				case UPPER_OUTER:
				case UPPER_WALL:
				{
					if (s.group == UPPER_OUTER && 3 * t + 2 < cornerBoningGroup.size() && IsBoningRiser(cornerBoningGroup[3 * t]))
					{
						want[t] = beadRefs[3 * t] + beadRefs[3 * t + 1] + beadRefs[3 * t + 2];
						break;
					}
					if (s.group == UPPER_OUTER && (settings.upperStyle == EShoeUpperStyle::Boot || IsWellingtonLike(settings.upperStyle)) && IsBootShaftCorner(3 * t, s.side))
					{
						Vec3 outward = s.c - f.FromFrame(collarCentre[s.side].x, collarCentre[s.side].y, s.c.z);
						want[t] = outward - f.up * Dot(outward, f.up);
						break;
					}
					// Away from the lining just across the leather (only when the lining lies across this face, not on a perpendicular surface)
					int32 u = nearestOf(t, INNER_BIT, 0.0f);
					if (u >= 0 && Length(s.c - info[(size_t)u].c) < 0.006f && fabsf(Dot(s.front, NormalizeOr(s.c - info[(size_t)u].c, s.front))) > 0.5f) want[t] = s.c - info[(size_t)u].c;
					else if (fabsf(Dot(s.front, f.up)) > 0.5f) want[t] = f.up;
					else if (settings.upperStyle == EShoeUpperStyle::Boot || IsWellingtonLike(settings.upperStyle))
					{
						Vec3 outward = s.c - f.FromFrame(collarCentre[s.side].x, collarCentre[s.side].y, s.c.z);
						want[t] = outward - f.up * Dot(outward, f.up);
					}
					else { Vec2 o = OutlineOutwardAt(f, q.x, q.y); want[t] = f.forward * o.x + f.lateral * o.y; }
					break;
				}
				case UPPER_INNER:
				{
					// The lining faces into the shoe cavity, away from the outer surface across the leather
					int32 u = nearestOf(t, OUTER_BITS, 0.0f);
					if (u >= 0 && Length(s.c - info[(size_t)u].c) < 0.006f) want[t] = s.c - info[(size_t)u].c;
					else if (fabsf(Dot(s.front, f.up)) > 0.5f) want[t] = -f.up;
					else { Vec2 o = OutlineOutwardAt(f, q.x, q.y); want[t] = -(f.forward * o.x + f.lateral * o.y); }
					break;
				}
				case UPPER_RIM:
				{
					// The edge caps face out of the leather: away from the upper surfaces that meet them
					Vec3 material{ 0, 0, 0 };
					int32 u = nearestOf(t, OUTER_BITS, 0.0008f);
					if (u >= 0) material = material + NormalizeOr(info[(size_t)u].c - s.c, Vec3{ 0, 0, 0 });
					int32 v = nearestOf(t, INNER_BIT, 0.0008f);
					if (v >= 0) material = material + NormalizeOr(info[(size_t)v].c - s.c, Vec3{ 0, 0, 0 });
					want[t] = -material;
					if (Length(want[t]) < 0.05f)
					{
						Vec2 o = OutlineOutwardAt(f, q.x, q.y);
						want[t] = f.forward * o.x + f.lateral * o.y;
					}
					break;
				}
				case UPPER_BEAD:
				{
					// The folded collar rim: the visible side stored per corner when the rim was built, outward on the outer skirt, up over the
					// shoulder and toward the opening on the upright inner fold
					size_t k = 3 * t;
					want[t] = beadRefs[k] + beadRefs[k + 1] + beadRefs[k + 2];
					break;
				}
				default:
					break;
				}
			}

			for (size_t t = 0; t < triCount; t++)
			{
				if (Length(want[t]) < 1.0e-9f || info[t].area < 1.0e-12f) continue;
				Vec3 w = NormalizeOr(want[t], Vec3{ 0, 0, 1 });
				size_t k = 3 * t;
				const Vec3& face = info[t].front;
				float side = Dot(face, w);
				if (cornerGroup[k] == UPPER_RIM && fabsf(side) < 0.25f)
				{
					// The material reference lay along the cap: a cap lying flat on the sole faces down, an upright cap faces out of the sole outline
					const FootGeometry& f = feet[info[t].side];
					if (fabsf(Dot(face, f.up)) > 0.6f) w = -f.up;
					else
					{
						Vec2 q = f.ToFrame(info[t].c);
						Vec2 o = OutlineOutwardAt(f, q.x, q.y);
						w = f.forward * o.x + f.lateral * o.y;
					}
					side = Dot(face, w);
				}
				// The visible side, exactly along the face normal so the winding always follows it
				Vec3 visible = side >= 0 ? face : -face;
				Vec3 avg = bindNormals[k] + bindNormals[k + 1] + bindNormals[k + 2];
				// Keep the smooth vertex normals of the finished surfaces: the sole side wall shades smoothly round the perimeter, with crisp edges only
				// where it meets the top and bottom caps. Where the smooth normals face the other way they are flipped, not flattened to the face normal;
				// only a degenerate or nearly perpendicular smooth normal falls back to the face normal
				// The folded collar rim keeps its smooth normals too: replacing them with the face normal shaded every rim segment flat
				if (Length(avg) > 1.0e-6f)
				{
					float align = Dot(NormalizeOr(avg, visible), visible);
					// A few sliver triangles of the boot's top rim have a face normal almost across their smooth normals, so for the collar rim the
					// smooth normals are kept whatever the face, and only turned to the rim's visible side stored when the rim was built
					if (cornerGroup[k] == UPPER_BEAD)
					{
						if (Dot(avg, want[t]) < 0.0f)
						{
							for (size_t c = 0; c < 3; c++) bindNormals[k + c] = -bindNormals[k + c];
						}
						continue;
					}
					if (align > 0.35f) continue;
					if (align < -0.35f)
					{
						for (size_t c = 0; c < 3; c++) bindNormals[k + c] = -bindNormals[k + c];
						continue;
					}
				}
				for (size_t c = 0; c < 3; c++) bindNormals[k + c] = visible;
			}
		}

		// The rim caps' outward test (away from the nearest upper and lining triangles) is unreliable where the edge turns, such as the ends of the
		// open cuts, so it flipped some rim cap triangles and not their neighbours, leaving 180 degree normal splits along an otherwise smooth rim.
		// FinishNormalsAndGloss gives every rim cap corner shared by neighbouring triangles one smooth normal, so make each connected strip of rim caps
		// agree again: starting from its largest triangle, turn every neighbour that faces against the strip across their shared edge
		void MakeRimCapNormalsConsistent()
		{
			size_t n = bindCorners.size();
			std::vector<size_t> rimTris;
			for (size_t t = 0; t + 2 < n; t += 3) if (cornerGroup[t] == UPPER_RIM) rimTris.push_back(t);
			if (rimTris.size() < 2) return;

			struct CornerKey
			{
				int64 x, y, z;
				int32 foot;
				bool operator < (const CornerKey& o) const
				{
					if (foot != o.foot) return foot < o.foot;
					if (x != o.x) return x < o.x;
					if (y != o.y) return y < o.y;
					return z < o.z;
				}
			};
			auto keyOf = [&](size_t c) -> CornerKey
			{
				const Vec3& p = bindCorners[c];
				return CornerKey{ (int64)floorf(p.x * 20000.0f + 0.5f), (int64)floorf(p.y * 20000.0f + 0.5f), (int64)floorf(p.z * 20000.0f + 0.5f), cornerFoot[c] == 1 ? 1 : 0 };
			};

			// Corners of the rim caps, sorted by position, so the triangles meeting at a position are found together
			std::vector<size_t> corners;
			for (size_t t : rimTris) for (size_t c = 0; c < 3; c++) corners.push_back(t + c);
			std::sort(corners.begin(), corners.end(), [&](size_t a, size_t b) { return keyOf(a) < keyOf(b); });
			auto sameKey = [&](size_t a, size_t b) { CornerKey ka = keyOf(a), kb = keyOf(b); return !(ka < kb) && !(kb < ka); };

			std::vector<size_t> parent(n / 3);
			for (size_t i = 0; i < parent.size(); i++) parent[i] = i;
			auto findRoot = [&](size_t x) { while (parent[x] != x) { parent[x] = parent[parent[x]]; x = parent[x]; } return x; };
			for (size_t a = 0; a < corners.size();)
			{
				size_t b = a + 1;
				while (b < corners.size() && sameKey(corners[a], corners[b])) b++;
				for (size_t k = a + 1; k < b; k++) parent[findRoot(corners[k] / 3)] = findRoot(corners[a] / 3);
				a = b;
			}

			// The normal a triangle gives the position of corner c
			auto normalAt = [&](size_t tri, size_t c) -> Vec3
			{
				for (size_t k = 0; k < 3; k++) if (sameKey(tri + k, c)) return bindNormals[tri + k];
				return bindNormals[tri];
			};
			auto flip = [&](size_t tri) { for (size_t k = 0; k < 3; k++) bindNormals[tri + k] = -bindNormals[tri + k]; };

			// Group the rim triangles by strip once, in rim order, so the largest triangle of a strip is found without scanning every rim triangle per strip
			std::vector<size_t> rimRoot(rimTris.size());
			std::vector<size_t> stripOrder(rimTris.size());
			for (size_t i = 0; i < rimTris.size(); i++)
			{
				rimRoot[i] = findRoot(rimTris[i] / 3);
				stripOrder[i] = i;
			}
			std::sort(stripOrder.begin(), stripOrder.end(), [&](size_t a, size_t b)
			{
				if (rimRoot[a] != rimRoot[b]) return rimRoot[a] < rimRoot[b];
				return a < b;
			});
			std::vector<int32> stripStart(n / 3 + 1, -1);
			std::vector<int32> stripCount(n / 3, 0);
			for (size_t i = 0; i < stripOrder.size();)
			{
				size_t j = i + 1;
				while (j < stripOrder.size() && rimRoot[stripOrder[j]] == rimRoot[stripOrder[i]]) j++;
				stripStart[rimRoot[stripOrder[i]]] = (int32)i;
				stripCount[rimRoot[stripOrder[i]]] = (int32)(j - i);
				i = j;
			}

			std::vector<uint8> visited(n / 3, 0);
			for (size_t seed : rimTris)
			{
				size_t root = findRoot(seed / 3);
				if (visited[root]) continue;
				visited[root] = 1;
				// Seed: the largest triangle of this strip, the earliest in rim order on equal areas
				size_t start = seed;
				float bestArea = -1.0f;
				int32 from = stripStart[root];
				int32 count = stripCount[root];
				for (int32 k = 0; from >= 0 && k < count; k++)
				{
					size_t t = rimTris[stripOrder[(size_t)from + (size_t)k]];
					float area = Length(Cross(bindCorners[t + 1] - bindCorners[t], bindCorners[t + 2] - bindCorners[t]));
					if (area > bestArea) { bestArea = area; start = t; }
				}
				std::vector<size_t> stack{ start };
				std::vector<uint8> seen(n / 3, 0);
				seen[start / 3] = 1;
				while (!stack.empty())
				{
					size_t t = stack.back();
					stack.pop_back();
					for (size_t c = 0; c < 3; c++)
					{
						size_t corner = t + c;
						auto lo = std::lower_bound(corners.begin(), corners.end(), corner, [&](size_t a, size_t b) { return keyOf(a) < keyOf(b); });
						for (auto it = lo; it != corners.end() && sameKey(*it, corner); ++it)
						{
							size_t u = (*it / 3) * 3;
							if (seen[u / 3]) continue;
							seen[u / 3] = 1;
							if (Dot(normalAt(u, corner), bindNormals[corner]) < 0.0f) flip(u);
							stack.push_back(u);
						}
					}
				}
			}
		}

		void Build(const DollApparelSource& doll, const ShoeSettings& solesSettings) override
		{
			Clear();
			settings = solesSettings;
			settings.soleHeight = clamp(settings.soleHeight, 0.005f, 0.05f);
			settings.toeRise = clamp(settings.toeRise, 0.0f, 0.03f);
			settings.heelElevation = clamp(settings.heelElevation, 0.0f, 0.03f);
			settings.collarHeight = clamp(settings.collarHeight, 0.02f, 0.12f);
			settings.toeCapArch = clamp(settings.toeCapArch, TOE_CAP_ARCH_MIN, TOE_CAP_ARCH_MAX);
			settings.heelSlope = clamp(settings.heelSlope, HEEL_SLOPE_MIN, HEEL_SLOPE_MAX);
			settings.wellingtonToeCapThickness = clamp(settings.wellingtonToeCapThickness, 0.001f, 0.003f);
			settings.sabatonLameCount = clamp(settings.sabatonLameCount, 3, 10);
			settings.sabatonLameThickness = clamp(settings.sabatonLameThickness, 0.002f, 0.008f);
			settings.sabatonToePoint = clamp(settings.sabatonToePoint, 0.0f, 0.045f);

			auto* subModel = doll.body;
			if (!subModel)
			{
				Throw(0, "IShoeGeometry::Build: the shoes cannot be made because the doll has no body sub model. Give DollApparelSource::body the doll's body");
			}
			const auto* appendageModels = doll.appendages;
			const int32 appendageCount = doll.appendageCount;

			try
			{
				ApparelProfileScope footwearBuildScope(EApparelProfileSlot::GenFootwear);
				ApparelProfilePhase footwearPhase;
				auto bones = subModel->GetBoneArray();
				const Dolls::Skinning::ISkeletonPose* bindPose = doll.pose;
				AutoFree<Dolls::Skinning::ISkeletonPose> ownedBindPose;
				if (!bindPose && bones.nElements > 0)
				{
					ownedBindPose = Dolls::Skinning::CreateSkeletonPose(bones);
					bindPose = ownedBindPose;
				}
				float lowest = 1.0e9f;
				int32 built = 0;
				for (int32 side = 0; side < 2; side++)
				{
					FootGeometry& foot = feet[side];
					foot = FootGeometry();
					foot.footBone = LastBoneOfChain(bones, side == 0 ? doll.leftLeg : doll.rightLeg);
					foot.legBone = LastBoneOfChain(bones, side == 0 ? doll.leftLeg : doll.rightLeg, true);
					if (foot.footBone < 0)
					{
						Throw(0, "The shoes of the body %s: the %s foot bone was not found: no bone of the (%s %s) chain is in her skeleton. Name the %s leg bones, hip to ankle, in (%s ...) of the doll file", subModel->Name(), side == 0 ? "left" : "right", side == 0 ? "LeftLeg" : "RightLeg", side == 0 ? doll.leftLeg : doll.rightLeg, side == 0 ? "left" : "right", side == 0 ? "LeftLeg" : "RightLeg");
					}
					std::vector<uint8> marks;
					MarkFootBones(bones, foot.footBone, marks);
					AppendFootVertices(*subModel, nullptr, marks, foot.points);
					for (int32 i = 0; appendageModels && i < appendageCount; i++)
					{
						auto* appendageModel = appendageModels[i];
						if (!appendageModel) continue;
						auto appendageBones = appendageModel->GetBoneArray();
						std::vector<int32> boneMap(appendageBones.nElements, -1);
						if (!boneMap.empty()) Dolls::IK::MapBonesByName(bones, appendageBones, boneMap.data(), (int32)boneMap.size());
						AppendFootVertices(*appendageModel, boneMap.data(), marks, foot.points);
					}
					if (!FitFoot(foot, doll.modelForward))
					{
						Throw(0, "The shoes of the body %s: the %s foot could not be fitted from the vertices skinned to it and its toes: there are too few of them, the foot is too short, or its outline has a gap. Check the skin weights of the %s foot in the doll", subModel->Name(), side == 0 ? "left" : "right", side == 0 ? "left" : "right");
					}
					foot.ballBone = -1;
					foot.ballX = 0.68f * foot.Length();
					foot.ankleRiseZ = 0.0f;
					if (bindPose && foot.footBone >= 0 && foot.footBone < bindPose->BoneCount())
					{
						foot.ankleBindOrigin = bindPose->BindOrigin(foot.footBone);
						float furthest = 0.0f;
						for (size_t i = (size_t)foot.footBone + 1; i < bones.nElements; i++)
						{
							if (bones.data[i].parentBoneId == foot.footBone)
							{
								Vec3 cPos = bindPose->BindOrigin((int32)i);
								float dx = cPos.x - foot.ankleBindOrigin.x;
								float dy = cPos.y - foot.ankleBindOrigin.y;
								float across = dx * dx + dy * dy;
								if (across > furthest)
								{
									furthest = across;
									foot.ballBone = (int32)i;
									foot.ballBindOrigin = cPos;
								}
							}
						}
						if (foot.ballBone >= 0)
						{
							foot.ballX = clamp(Dot(foot.ballBindOrigin, foot.forward) - foot.heelS, 0.45f * foot.Length(), 0.85f * foot.Length());
						}
						if (settings.upperStyle == EShoeUpperStyle::HeeledShoe)
						{
							float theta = Radians(Degrees{ settings.heelSlope });
							float ankleX = Dot(foot.ankleBindOrigin, foot.forward) - foot.heelS;
							float posedAnkleX = 0.0f, posedAnkleZ = 0.0f;
							RotateFootXZ(ankleX, foot.ankleBindOrigin.z, foot.ballX, foot.lowestZ, theta, posedAnkleX, posedAnkleZ);
							foot.ankleRiseZ = max(0.0f, posedAnkleZ - foot.ankleBindOrigin.z);
						}
					}
					BuildParametricLastOutline(foot);
					AppendNearbyVertices(*subModel, foot);
					for (int32 i = 0; appendageModels && i < appendageCount; i++)
					{
						auto* appendageModel = appendageModels[i];
						if (appendageModel) AppendNearbyVertices(*appendageModel, foot);
					}
					lowest = min(lowest, foot.lowestZ);
					built++;
				}
				if (built == 0)
				{
					Throw(0, "The shoes of the body %s: neither foot was built", subModel->Name());
				}

				footwearPhase.Next(EApparelProfileSlot::GenFootwearFitFeet);
				AutoFree<Graphics::IRimTesselatorSupervisor> rim = Graphics::CreateRimTesselator();
				bindCorners.clear();
				bindNormals.clear();
				cornerUVs.clear();
				cornerFoot.clear();
				cornerUpper.clear();
				cornerGroup.clear();
				cornerBoningGroup.clear();
				triGridTags.clear();
				nextQuadId = 0;
				beadRefs.clear();
				cornerAO.clear();
				collarSegments.clear();
				for (int32 side = 0; side < 2; side++)
				{
					if (feet[side].outline.size() >= 3) BuildSole(*rim, side);
				}
				footwearPhase.Next(EApparelProfileSlot::GenFootwearSoles);
				for (int32 side = 0; side < 2; side++) BuildUpper(side);
				CollapseBootCollarShelf();   // Boot mode: bring the quarter rim onto the collar edge, where the shaft starts
				ShapeClogToeCaps();
				TuckLiningUnderUpper();
				LiftLiningOverFoot();
				TuckLiningUnderUpper();
				footwearPhase.Next(EApparelProfileSlot::GenFootwearUppers);
				FinishNormalsAndGloss();
				OrientBeadNormals();
				OrientShoeLayersOutward();
				MakeRimCapNormalsConsistent();
				OrientWindingToNormals();
				footwearPhase.Next(EApparelProfileSlot::GenFootwearFinish);
				ComputeCornerSkinning(*subModel);
				footwearPhase.Next(EApparelProfileSlot::GenFootwearSkinning);
				ComputeHiddenFootTriangles(*subModel);
				if (bindCorners.empty())
				{
					Throw(0, "The shoes of the body %s: no shoe triangles were built from her feet", subModel->Name());
				}

				// The bottom of the soles rests on the floor once the doll is raised by this
				if (settings.upperStyle == EShoeUpperStyle::HeeledShoe)
				{
					float lowestGround = min(feet[0].heeledGroundZ, feet[1].heeledGroundZ);
					lift = -lowestGround;
				}
				else
				{
					lift = settings.soleHeight - lowest;
				}

				posedCorners.clear();
				posedNormals.clear();
				footwearPhase.Next(EApparelProfileSlot::GenFootwearHiddenFeet);
				isBuilt = true;
			}
			catch (IException&)
			{
				// Leave nothing half built, and let the caller see why the shoes could not be made
				Clear();
				throw;
			}
		}

		void SetAppearance(const ShoeSettings& appearance) override
		{
			settings.colour = appearance.colour;
			settings.upperColour = appearance.upperColour;
			settings.soleGloss = appearance.soleGloss;
			settings.upperGloss = appearance.upperGloss;
			if (!isBuilt) return;
			UpdateGloss();
			posedCorners.clear();
			posedNormals.clear();
		}

		void PrepareShoePosePlan(bool skinned)
		{
			size_t n = bindCorners.size();
			const Vec3* bind = bindCorners.data();
			const Vec3* bindN = bindNormals.data();
			const uint8* upper = cornerUpper.data();
			const int32* foot = cornerFoot.data();
			const int32* bones = cornerBones.data();
			const float* weights = cornerWeights.data();

			shoePoseSource.resize(n);
			shoePoseBones.clear();
			size_t* source = shoePoseSource.data();
			size_t capacity = 16;
			while (capacity < n * 2) capacity *= 2;
			std::vector<int32> table(capacity, -1);
			int32* slots = table.data();
			size_t mask = capacity - 1;

			for (size_t i = 0; i < n; i++)
			{
				source[i] = i;
				if (i >= n - n % 3) continue;
				const bool blend = skinned && upper[i] != 0;
				uint32 h = 2166136261u;   // FNV-1a over the exact bits, so only corners that give the same result are merged
				auto mix = [&](const void* data, size_t words)
				{
					const uint8* bytes = static_cast<const uint8*>(data);
					for (size_t w = 0; w < words; w++)
					{
						uint32 v = 0;
						memcpy(&v, bytes + w * 4, 4);
						h = (h ^ v) * 16777619u;
					}
				};
				mix(&bind[i], 3);
				mix(&bindN[i], 3);
				int32 footSideNow = foot[i] == 1 ? 1 : 0;
				mix(&footSideNow, 1);
				uint32 blendBits = blend ? 1u : 0u;
				mix(&blendBits, 1);
				if (blend)
				{
					mix(bones + i * SHOE_INFLUENCES, SHOE_INFLUENCES);
					mix(weights + i * SHOE_INFLUENCES, SHOE_INFLUENCES);
					for (int32 k = 0; k < SHOE_INFLUENCES; k++)
					{
						int32 b = bones[i * SHOE_INFLUENCES + (size_t)k];
						if (weights[i * SHOE_INFLUENCES + (size_t)k] > 0.0f && b >= 0) shoePoseBones.push_back(b);
					}
				}
				size_t slot = (size_t)(h ^ (h >> 16)) & mask;
				while (slots[slot] >= 0)
				{
					size_t j = (size_t)slots[slot];
					const bool otherBlend = skinned && upper[j] != 0;
					bool same = blend == otherBlend && (foot[j] == 1) == (foot[i] == 1)
						&& memcmp(&bind[i], &bind[j], sizeof(Vec3)) == 0
						&& memcmp(&bindN[i], &bindN[j], sizeof(Vec3)) == 0;
					if (same && blend)
					{
						same = memcmp(bones + i * SHOE_INFLUENCES, bones + j * SHOE_INFLUENCES, SHOE_INFLUENCES * sizeof(int32)) == 0
							&& memcmp(weights + i * SHOE_INFLUENCES, weights + j * SHOE_INFLUENCES, SHOE_INFLUENCES * sizeof(float)) == 0;
					}
					if (same)
					{
						source[i] = j;
						break;
					}
					slot = (slot + 1) & mask;
				}
				if (slots[slot] < 0) slots[slot] = (int32)i;
			}
			std::sort(shoePoseBones.begin(), shoePoseBones.end());
			shoePoseBones.erase(std::unique(shoePoseBones.begin(), shoePoseBones.end()), shoePoseBones.end());
			shoePosePlanReady = true;
			shoePoseCacheValid = false;
		}

		void Pose(Dolls::Skinning::ISkeletonPose& dollPose) override
		{
			auto* pose = &dollPose;
			if (!isBuilt || bindCorners.empty()) return;

			Matrix4x4 skin[2] = { Matrix4x4::Identity(), Matrix4x4::Identity() };
			for (int32 side = 0; side < 2; side++)
			{
				if (feet[side].footBone >= 0 && feet[side].footBone < pose->BoneCount()) skin[side] = pose->GetSkinMatrix(feet[side].footBone);
				footPoseSkin[side] = skin[side];
			}
			int32 boneCount = pose->BoneCount();
			bool skinned = cornerBones.size() == bindCorners.size() * SHOE_INFLUENCES && cornerWeights.size() == cornerBones.size();

			// The mesh holds both sides of every triangle, in the order RebuildMesh added them
			size_t n = bindCorners.size();
			if (!shoePosePlanReady || shoePoseSource.size() != n || shoePoseLastRigidReady != !skinned) PrepareShoePosePlan(skinned);
			shoePoseLastRigidReady = !skinned;

			bool unchanged = shoePoseCacheValid && posedCorners.size() == 2 * n && posedNormals.size() == 2 * n;
			if (memcmp(shoePoseLastFeet, skin, sizeof(skin)) != 0)
			{
				unchanged = false;
				memcpy(shoePoseLastFeet, skin, sizeof(skin));
			}
			// Each GetSkinMatrix walks the bone's chain to the root, so read only the bones this shoe uses, not the whole skeleton
			size_t boneSlots = (size_t)max(boneCount, 0);
			if (shoePoseMatrices.size() != boneSlots)
			{
				shoePoseMatrices.assign(boneSlots, Matrix4x4::Identity());
				unchanged = false;
			}
			Matrix4x4* boneSkin = shoePoseMatrices.data();
			const int32* usedBones = shoePoseBones.data();
			for (size_t u = 0; u < shoePoseBones.size(); u++)
			{
				int32 b = usedBones[u];
				if (b >= boneCount) continue;
				Matrix4x4 m = pose->GetSkinMatrix(b);
				if (memcmp(&boneSkin[b], &m, sizeof(Matrix4x4)) != 0)
				{
					unchanged = false;
					boneSkin[b] = m;
				}
			}
			if (unchanged) return;

			if (posedCorners.size() != 2 * n) posedCorners.resize(2 * n);
			if (posedNormals.size() != 2 * n) posedNormals.resize(2 * n);
			const Vec3* bind = bindCorners.data();
			const Vec3* bindN = bindNormals.data();
			const uint8* upper = cornerUpper.data();
			const int32* foot = cornerFoot.data();
			const int32* bones = cornerBones.data();
			const float* weights = cornerWeights.data();
			const size_t* source = shoePoseSource.data();
			Vec3* outPos = posedCorners.data();
			Vec3* outNrm = posedNormals.data();
			size_t whole = n - n % 3;
			for (size_t tri = 0; tri < whole; tri += 3)
			{
				for (size_t j = 0; j < 3; j++)
				{
					size_t i = tri + j;
					size_t earlier = source[i];
					if (earlier != i)
					{
						outPos[i] = outPos[earlier];
						outNrm[i] = outNrm[earlier];
						continue;
					}
					const Vec3 p = bind[i];
					const Vec3 normal = bindN[i];
					float px = 0.0f, py = 0.0f, pz = 0.0f;
					float nx = 0.0f, ny = 0.0f, nz = 0.0f;
					bool blended = false;
					if (skinned && upper[i] != 0)
					{
						float sw = 0.0f;
						const int32* cb = bones + i * SHOE_INFLUENCES;
						const float* cw = weights + i * SHOE_INFLUENCES;
						for (int32 k = 0; k < SHOE_INFLUENCES; k++)
						{
							float w = cw[k];
							int32 b = cb[k];
							if (w <= 0.0f || b < 0 || b >= boneCount) continue;
							const Matrix4x4& m = boneSkin[b];
							px = px + (m.row0.x * p.x + m.row0.y * p.y + m.row0.z * p.z + m.row0.w) * w;
							py = py + (m.row1.x * p.x + m.row1.y * p.y + m.row1.z * p.z + m.row1.w) * w;
							pz = pz + (m.row2.x * p.x + m.row2.y * p.y + m.row2.z * p.z + m.row2.w) * w;
							nx = nx + (m.row0.x * normal.x + m.row0.y * normal.y + m.row0.z * normal.z) * w;
							ny = ny + (m.row1.x * normal.x + m.row1.y * normal.y + m.row1.z * normal.z) * w;
							nz = nz + (m.row2.x * normal.x + m.row2.y * normal.y + m.row2.z * normal.z) * w;
							sw += w;
						}
						blended = sw > 0.5f;
					}
					if (!blended)
					{
						const Matrix4x4& m = skin[foot[i] == 1 ? 1 : 0];
						px = m.row0.x * p.x + m.row0.y * p.y + m.row0.z * p.z + m.row0.w;
						py = m.row1.x * p.x + m.row1.y * p.y + m.row1.z * p.z + m.row1.w;
						pz = m.row2.x * p.x + m.row2.y * p.y + m.row2.z * p.z + m.row2.w;
						nx = m.row0.x * normal.x + m.row0.y * normal.y + m.row0.z * normal.z;
						ny = m.row1.x * normal.x + m.row1.y * normal.y + m.row1.z * normal.z;
						nz = m.row2.x * normal.x + m.row2.y * normal.y + m.row2.z * normal.z;
					}
					outPos[i] = Vec3{ px, py, pz };
					float lengthSq = nx * nx + ny * ny + nz * nz;
					if (lengthSq > NORMALIZE_MIN_LENGTH * NORMALIZE_MIN_LENGTH && lengthSq <= FLT_MAX)
					{
						float k = 1.0f / sqrtf(lengthSq);
						outNrm[i] = Vec3{ nx * k, ny * k, nz * k };
					}
					else outNrm[i] = normal;
				}
				// The back side reverses the winding of the last two corners and turns the normals over
				size_t back = n + tri;
				outPos[back] = outPos[tri];
				outPos[back + 1] = outPos[tri + 2];
				outPos[back + 2] = outPos[tri + 1];
				for (size_t j = 0; j < 3; j++)
				{
					size_t from = tri + (j == 0 ? 0 : 3 - j);
					const Vec3 nn = outNrm[from];
					outNrm[back + j] = Vec3{ -nn.x, -nn.y, -nn.z };
				}
			}
			for (size_t i = whole; i < n; i++)
			{
				outPos[i] = outPos[n + i] = Vec3{ 0, 0, 0 };
				outNrm[i] = outNrm[n + i] = Vec3{ 0, 0, 1 };
			}
			shoePoseCacheValid = true;
		}

		float PoseBindFeetForHeel(Dolls::Skinning::ISkeletonPose& dollPose) const override
		{
			if (!isBuilt || settings.upperStyle != EShoeUpperStyle::HeeledShoe) return 0.0f;
			float theta = Radians(Degrees{ clamp(settings.heelSlope, HEEL_SLOPE_MIN, HEEL_SLOPE_MAX) });
			int32 boneCount = dollPose.BoneCount();
			auto rotateBone = [&](int32 bone, cr_vec3 axis, float rad)
			{
				Matrix4x4 current = dollPose.GetBoneWorld(bone);
				Matrix4x4 rotated = Maths::Kinematics::RotationAboutAxis(axis, rad) * current;
				rotated.SetPosition(current.GetPosition());
				Matrix4x4 existing = Matrix4x4::Identity();
				if (!dollPose.TryGetIKCorrection(bone, OUT existing)) existing = Matrix4x4::Identity();
				dollPose.SetIKCorrection(bone, existing * InvertMatrix(current) * rotated);
			};
			// The foot turns about the same pivot as the heeled sole, the ball on the floor, so the ankle travels with the heel.
			// Turning it about the ankle instead leaves the heel of the foot behind the raised heel seat.
			auto pitchFootAboutBall = [&](const FootGeometry& f)
			{
				Matrix4x4 current = dollPose.GetBoneWorld(f.footBone);
				Matrix4x4 rotation = Maths::Kinematics::RotationAboutAxis(f.lateral, theta);
				Matrix4x4 rotated = rotation * current;
				Vec3 pivot = f.FromFrame(f.ballX, f.ToFrame(f.ankleBindOrigin).y, f.lowestZ);
				Vec3 offset = current.GetPosition() - pivot;
				Vec4 turned = rotation * Vec4{ offset.x, offset.y, offset.z, 0.0f };
				rotated.SetPosition(pivot + Vec3{ turned.x, turned.y, turned.z });
				Matrix4x4 existing = Matrix4x4::Identity();
				if (!dollPose.TryGetIKCorrection(f.footBone, OUT existing)) existing = Matrix4x4::Identity();
				dollPose.SetIKCorrection(f.footBone, existing * InvertMatrix(current) * rotated);
			};
			float extraLift = 0.0f;
			for (int32 side = 0; side < 2; side++)
			{
				const FootGeometry& f = feet[side];
				if (f.footBone < 0 || f.footBone >= boneCount) continue;
				pitchFootAboutBall(f);
				if (f.ballBone >= 0 && f.ballBone < boneCount)
				{
					rotateBone(f.ballBone, f.lateral, -theta);
				}
				extraLift = max(extraLift, f.ankleRiseZ);
			}
			return extraLift;
		}

		void MoveLegsToHeeledFeet(Dolls::Skinning::ISkeletonPose& dollPose) const override
		{
			if (!isBuilt || settings.upperStyle != EShoeUpperStyle::HeeledShoe) return;
			int32 boneCount = dollPose.BoneCount();
			for (int32 side = 0; side < 2; side++)
			{
				const FootGeometry& f = feet[side];
				int32 foot = f.footBone;
				int32 leg = f.legBone;
				if (foot < 0 || foot >= boneCount || leg < 0 || leg >= foot) continue;

				// Only move a leg that carries this foot
				int32 ancestor = dollPose.Parent(foot);
				while (ancestor >= 0 && ancestor != leg) ancestor = dollPose.Parent(ancestor);
				if (ancestor != leg) continue;

				// Where the leg as it is now carries the ankle joint of the bind pose, and where the heeled foot has taken it
				int32 parent = dollPose.Parent(foot);
				Vec3 legAnkle = TransformPosition(dollPose.GetSkinMatrix(parent), dollPose.BindOrigin(foot));
				Matrix4x4 footWorld = dollPose.GetBoneWorld(foot);
				Vec3 delta = footWorld.GetPosition() - legAnkle;

				// Translate the whole leg, so the knee stays as smooth as the ankle and the shin stays upright
				Matrix4x4 legWorld = dollPose.GetBoneWorld(leg);
				Matrix4x4 movedLeg = legWorld;
				movedLeg.SetPosition(legWorld.GetPosition() + delta);
				Matrix4x4 correction = Matrix4x4::Identity();
				if (!dollPose.TryGetIKCorrection(leg, OUT correction)) correction = Matrix4x4::Identity();
				dollPose.SetIKCorrection(leg, correction * InvertMatrix(legWorld) * movedLeg);

				// The leg carried the foot with it: put the foot back on the shoe, with its toes
				Matrix4x4 carriedFoot = dollPose.GetBoneWorld(foot);
				correction = Matrix4x4::Identity();
				if (!dollPose.TryGetIKCorrection(foot, OUT correction)) correction = Matrix4x4::Identity();
				dollPose.SetIKCorrection(foot, correction * InvertMatrix(carriedFoot) * footWorld);
			}
		}

		void BendFeetAtAnkle(Dolls::Skinning::ISkeletonPose& dollPose, Degrees bend) override
		{
			if (!isBuilt) return;
			float degrees = clamp(bend.degrees, -90.0f, 90.0f);
			if (fabsf(degrees) < 1.0e-4f) return;
			// Right-handed about +lateral pitches the toes down, so lifting the toes is a negative turn
			float radians = -Radians(Degrees{ degrees });
			int32 boneCount = dollPose.BoneCount();
			for (int32 side = 0; side < 2; side++)
			{
				const FootGeometry& f = feet[side];
				if (f.footBone < 0 || f.footBone >= boneCount || f.outline.size() < 3) continue;
				// About the ankle joint, where the foot bone has its origin now, so the leg above stays where it is
				Matrix4x4 current = dollPose.GetBoneWorld(f.footBone);
				Matrix4x4 rotated = Maths::Kinematics::RotationAboutAxis(f.lateral, radians) * current;
				rotated.SetPosition(current.GetPosition());
				Matrix4x4 existing = Matrix4x4::Identity();
				if (!dollPose.TryGetIKCorrection(f.footBone, OUT existing)) existing = Matrix4x4::Identity();
				dollPose.SetIKCorrection(f.footBone, existing * InvertMatrix(current) * rotated);
			}
		}

		void SeatHeeledToes(Dolls::Skinning::ISkeletonPose& dollPose) const override
		{
			if (!isBuilt || settings.upperStyle != EShoeUpperStyle::HeeledShoe) return;
			float heelRad = Radians(Degrees{ clamp(settings.heelSlope, HEEL_SLOPE_MIN, HEEL_SLOPE_MAX) });
			if (heelRad <= 1.0e-4f) return;
			float ch = cosf(heelRad);
			float sh = sinf(heelRad);
			int32 boneCount = dollPose.BoneCount();
			for (int32 side = 0; side < 2; side++)
			{
				const FootGeometry& f = feet[side];
				if (f.footBone < 0 || f.footBone >= boneCount || f.ballBone < 0 || f.ballBone >= boneCount) continue;

				// The heeled shoe is rigid on footBone at heelRad, and DriveBall / Weapons turns ballBone back by -heelRad.
				// Seat the ball joint back along the shoe's own forefoot plane by the shift of heelRad, so swinging feet in running and yawed feet in combat stay seated on the sole
				Vec2 ball = f.ToFrame(f.ballBindOrigin);
				float rx = 0.0f, rz = 0.0f;
				RotateFootXZ(ball.x, f.ballBindOrigin.z, f.ballX, f.lowestZ, heelRad, rx, rz);
				float forwardShift = rx - ball.x;
				if (forwardShift <= 1.0e-6f) continue;

				Matrix4x4 footSkin = dollPose.GetSkinMatrix(f.footBone);
				Vec3 localForefootDir = f.forward * ch + f.up * sh;
				Vec3 shoeForefootDir = TransformDirection(footSkin, localForefootDir);
				float len = Length(shoeForefootDir);
				if (len < 1.0e-4f) continue;
				Vec3 delta = shoeForefootDir * (-forwardShift / len);

				// The ball joint as the foot bone alone places it, before any seating: the ball bone is a child of the foot bone and is only turned, not moved, by the walker or the bind heel pose.
				// Seating sets the ball there, moved back, rather than moving it from where it is now, so seating the same pose again, as the Locomotion stage does when it refreshes the dresser with a zero step, leaves the toes where one seating put them
				int32 bone = f.ballBone;
				Vec3 unseated = TransformPosition(footSkin, f.ballBindOrigin);
				Matrix4x4 current = dollPose.GetBoneWorld(bone);
				Matrix4x4 moved = current;
				moved.SetPosition(unseated + delta);
				Matrix4x4 existing = Matrix4x4::Identity();
				if (!dollPose.TryGetIKCorrection(bone, OUT existing)) existing = Matrix4x4::Identity();
				dollPose.SetIKCorrection(bone, existing * InvertMatrix(current) * moved);
			}
		}

		// Foot triangles of the body hidden by a closed shoe, or foot and lower leg triangles hidden by a boot: triangles weighted mostly to a foot or its toes, below the collar entrance.
		// Open-toe shoes leave the toes in front of the cutout visible. Sole only and sandals hide nothing.
		void ComputeHiddenFootTriangles(const Dolls::Geometry::ISubModel& subModel)
		{
			hiddenFootTriangles.clear();
			if (subModel.GetLODCount() <= 0) return;
			auto& lod = subModel.Lod(0);
			int32 triangleCount = 0;
			for (int32 s = 0; s < lod.GetSectionCount(); s++) triangleCount += (int32)lod.GetSection(s).GetTriangleArray().nElements;
			hiddenFootTriangles.assign((size_t)triangleCount, 0);
			const bool boot = settings.upperStyle == EShoeUpperStyle::Boot || IsWellingtonLike(settings.upperStyle);
			if (settings.upperStyle != EShoeUpperStyle::Shoe && settings.upperStyle != EShoeUpperStyle::OpenToe && !boot) return;

			auto bones = subModel.GetBoneArray();
			std::vector<uint8> side(bones.nElements, 0); // 1 left foot, 2 right foot
			for (int32 k = 0; k < 2; k++)
			{
				if (feet[k].footBone < 0 || feet[k].outline.size() < 3) continue;
				std::vector<uint8> marks;
				MarkFootBones(bones, feet[k].footBone, marks);
				if (boot)
				{
					// A boot also covers the lower leg: mark the calf, the parent of the foot, and its descendants, but not the thigh above the knee
					int32 calf = (size_t)feet[k].footBone < bones.nElements ? bones.data[feet[k].footBone].parentBoneId : -1;
					if (calf >= 0 && (size_t)calf < bones.nElements)
					{
						std::vector<uint8> legMarks;
						MarkFootBones(bones, calf, legMarks);
						for (size_t b = 0; b < marks.size() && b < legMarks.size(); b++) if (legMarks[b]) marks[b] = 1;
					}
				}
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
					float soleTop = SoleTopZ(f, 0.28f);
					if (boot)
					{
						// Inside this leg's own corridor only, so the other leg is never touched, and only where all of the triangle is below the cull,
						// 18 mm below the top rim, so the leg skin runs on down past the inner lip of the top rim and meets it in one smooth line
						Vec2 fc = f.ToFrame(centre);
						if (fc.x < -0.10f || fc.x > f.Length() + 0.06f || fabsf(fc.y) > 0.11f) continue;
						float top = bootTopZ[foot] > 0 ? bootTopZ[foot] : soleTop + max(settings.collarHeight + 0.02f, settings.bootHeight);
						float cull = soleTop + max(0.010f, top - soleTop - 0.018f);
						float highest = max(vertices.data[tri.A].position.z, max(vertices.data[tri.B].position.z, vertices.data[tri.C].position.z));
						if (highest < cull) hiddenFootTriangles[(size_t)index] = 1;
						continue;
					}
					if (u > 0.48f)
					{
						// Under the closed vamp and toe: hidden below the collar entrance, as before
						if (centre.z < soleTop + settings.collarHeight) hiddenFootTriangles[(size_t)index] = 1;
						continue;
					}
					// Around the ankle opening the cull stops well below the inner lip of the folded AO rim, so the ankle skin runs on down past the
					// rim and meets it in one smooth line, instead of showing the jagged edge of the culled triangles inside the opening.
					// A triangle is hidden only if all of it is below the cull, so no triangle reaching above it is lost
					float cull = soleTop + max(0.010f, settings.collarHeight - 0.018f);
					float highest = max(vertices.data[tri.A].position.z, max(vertices.data[tri.B].position.z, vertices.data[tri.C].position.z));
					if (highest < cull) hiddenFootTriangles[(size_t)index] = 1;
				}
			}
		}

		const uint8* CoveredFootTriangles(OUT int32& count) const override
		{
			count = isBuilt ? (int32)hiddenFootTriangles.size() : 0;
			return count > 0 ? hiddenFootTriangles.data() : nullptr;
		}

		static void EmitRibbonSegment(const Vec3& a, const Vec3& b, float halfWidth, RGBAb colour, IApparelDrawSink& sink)
		{
			Vec3 d = b - a;
			float len = Length(d);
			if (len < 1.0e-6f) return;
			Vec3 dir = d * (1.0f / len);
			Vec3 ref = fabsf(dir.z) < 0.9f ? Vec3{ 0, 0, 1 } : Vec3{ 1, 0, 0 };
			Vec3 u = NormalizeOr(Cross(dir, ref), Vec3{ 0, 1, 0 }) * halfWidth;
			Vec3 v = NormalizeOr(Cross(dir, u), Vec3{ 0, 0, 1 }) * halfWidth;

			auto emitQuad = [&](const Vec3& offset)
			{
				Vec3 n = NormalizeOr(Cross(dir, offset), Vec3{ 0, 0, 1 });
				Vec3 q[4] = { a - offset, b - offset, b + offset, a + offset };
				GarmentMaterial mat;
				mat.colour = RGBAb(colour.red, colour.green, colour.blue, 0);
				mat.gloss = 0.0f;
				mat.keepsTextures = false;

				auto makeCorner = [&](const Vec3& p, const Vec3& norm)
				{
					GarmentDrawCorner c;
					c.position = p;
					c.normal = norm;
					c.uv = Vec2{ 0, 0 };
					c.material = mat;
					return c;
				};

				// Front and back faces so the ribbon is visible from every angle
				sink.AddTriangle(makeCorner(q[0], n), makeCorner(q[1], n), makeCorner(q[2], n));
				sink.AddTriangle(makeCorner(q[0], n), makeCorner(q[2], n), makeCorner(q[3], n));
				sink.AddTriangle(makeCorner(q[0], -n), makeCorner(q[2], -n), makeCorner(q[1], -n));
				sink.AddTriangle(makeCorner(q[0], -n), makeCorner(q[3], -n), makeCorner(q[2], -n));
			};

			emitQuad(u);
			emitQuad(v);
		}

		void ActiveSingleSided(OUT const Vec3*& pos, OUT const Vec3*& nrm, OUT size_t& count) const
		{
			size_t n = bindCorners.size();
			if (!posedCorners.empty() && posedCorners.size() == 2 * n && posedNormals.size() == 2 * n)
			{
				pos = posedCorners.data();
				nrm = posedNormals.data();
				count = n;
			}
			else
			{
				pos = bindCorners.data();
				nrm = bindNormals.data();
				count = n;
			}
		}

		// Moeller-Trumbore: distance along the unit direction dir to the triangle, or -1 when the ray misses it or it lies behind the origin
		static float RayTriangleDistance(cr_vec3 origin, cr_vec3 dir, cr_vec3 a, cr_vec3 b, cr_vec3 c)
		{
			Vec3 e1 = b - a, e2 = c - a;
			Vec3 p = Cross(dir, e2);
			float det = Dot(e1, p);
			if (fabsf(det) < 1.0e-12f) return -1.0f;
			float inv = 1.0f / det;
			Vec3 t = origin - a;
			float u = Dot(t, p) * inv;
			if (u < 0.0f || u > 1.0f) return -1.0f;
			Vec3 q = Cross(t, e1);
			float v = Dot(dir, q) * inv;
			if (v < 0.0f || u + v > 1.0f) return -1.0f;
			float d = Dot(e2, q) * inv;
			return d > 1.0e-5f ? d : -1.0f;
		}

		void PickTriangle(cr_vec3 rayOrigin, cr_vec3 rayDir, const EShoeLayerRenderMode* layerModes, OUT ShoeTrianglePick& pick) const override
		{
			pick = ShoeTrianglePick();
			if (!isBuilt) return;
			float dirLen = Length(rayDir);
			if (dirLen < 1.0e-9f) return;
			Vec3 dir = rayDir / dirLen;

			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			size_t n = 0;
			ActiveSingleSided(pos, nrm, n);
			if (!pos || !nrm || n < 3) return;

			int32 layerCounts[(int32)EShoeLayer::Count] = { 0 };
			float best = 1.0e30f;
			for (size_t i = 0; i + 2 < n; i += 3)
			{
				int32 layerIdx = i < cornerGroup.size() ? LayerOfGroup(cornerGroup[i]) : 0;
				if (layerIdx < 0 || layerIdx >= (int32)EShoeLayer::Count) layerIdx = 0;
				int32 layerTriangle = layerCounts[layerIdx]++;
				if (layerModes && layerModes[layerIdx] == EShoeLayerRenderMode::Hidden) continue;
				float d = RayTriangleDistance(rayOrigin, dir, pos[i], pos[i + 1], pos[i + 2]);
				if (d < 0.0f || d >= best) continue;
				best = d;
				pick.hit = true;
				pick.triangleIndex = (int32)(i / 3);
				pick.layerTriangleIndex = layerTriangle;
				pick.layer = (EShoeLayer)layerIdx;
				pick.footSide = cornerFoot[i] == 1 ? 1 : 0;
				pick.distance = d;
				pick.hitPoint = rayOrigin + dir * d;
				for (size_t k = 0; k < 3; k++) pick.vertices[k] = pos[i + k];
				float area = 0;
				pick.faceNormal = TriangleFront(pos[i], pos[i + 1], pos[i + 2], area);
				pick.isDegenerate = area < 1.0e-10f;
				Vec3 avg = nrm[i] + nrm[i + 1] + nrm[i + 2];
				pick.storedNormal = NormalizeOr(avg, pick.faceNormal);
				Vec3 fn = Cross(pos[i + 1] - pos[i], pos[i + 2] - pos[i]);
				pick.isOutwardWound = !pick.isDegenerate && Dot(fn, avg) < 0.0f;
			}
		}

		// Height of the highest triangle of a group over (x, y), as OuterUpperZAt does for the outer upper
		bool GroupZAt(int32 side, uint8 group, float x, float y, float& z) const
		{
			bool found = false;
			for (size_t c = 0; c + 2 < bindCorners.size(); c += 3)
			{
				if (cornerFoot[c] != side || cornerGroup[c] != group) continue;
				const Vec3& a = bindCorners[c];
				const Vec3& b = bindCorners[c + 1];
				const Vec3& d = bindCorners[c + 2];
				if (x < min(a.x, min(b.x, d.x)) - 1.0e-6f || x > max(a.x, max(b.x, d.x)) + 1.0e-6f) continue;
				if (y < min(a.y, min(b.y, d.y)) - 1.0e-6f || y > max(a.y, max(b.y, d.y)) + 1.0e-6f) continue;
				float det = (b.y - d.y) * (a.x - d.x) + (d.x - b.x) * (a.y - d.y);
				if (fabsf(det) < 1.0e-12f) continue;
				float l1 = ((b.y - d.y) * (x - d.x) + (d.x - b.x) * (y - d.y)) / det;
				float l2 = ((d.y - a.y) * (x - d.x) + (a.x - d.x) * (y - d.y)) / det;
				float l3 = 1.0f - l1 - l2;
				if (l1 < -1.0e-4f || l2 < -1.0e-4f || l3 < -1.0e-4f) continue;
				float zz = l1 * a.z + l2 * b.z + l3 * d.z;
				if (!found || zz > z) { z = zz; found = true; }
			}
			return found;
		}

		// Foot vertices under this style's upper that poke above the lining. The ankle and lower leg inside the collar opening are not under the upper
		int32 CountFootAboveLining(int32 side) const
		{
			const FootGeometry& foot = feet[side];
			if (settings.upperStyle == EShoeUpperStyle::None || settings.upperStyle == EShoeUpperStyle::Sandal || settings.upperStyle == EShoeUpperStyle::HeeledShoe || foot.outline.size() < 3) return 0;
			float minX = 1.0e9f, maxX = -1.0e9f;
			for (auto& q : foot.outline) { minX = min(minX, q.x); maxX = max(maxX, q.x); }
			float x0 = minX + 0.0015f, span = max(maxX - 0.0015f - x0, 0.01f);
			int32 count = 0;
			for (const Vec3& p : foot.points)
			{
				Vec2 f = foot.ToFrame(p);
				float uf = clamp(f.x / max(foot.Length(), 0.01f), 0.0f, 1.0f);
				if (p.z <= SoleTopZ(foot, uf) + 0.001f) continue;
				float yLow, yHigh;
				if (!OutlineSpan(foot, f.x, yLow, yHigh)) continue;
				float u = (f.x - x0) / span;
				(void)yLow; (void)yHigh;
				if (settings.upperStyle == EShoeUpperStyle::OpenToe && u > OPEN_TOE_CUT + 0.005f) continue;
				float z = 0;
				if (!GroupZAt(side, UPPER_INNER, p.x, p.y, z) && !GroupZAt(side, UPPER_OUTER, p.x, p.y, z)) continue;
				if (p.z > z + 0.0002f) count++;
			}
			return count;
		}

		// The largest zig-zag of the lower side edge of the outer upper, where the quarter fades into the vamp: along each side, between 45% and 85% of
		// the foot length, the lowest outer upper vertex in each 4 mm slice along the foot is the side edge there, and a needle spike shows as one slice
		// standing well above or dropping well below both neighbouring slices
		float MaxSideNeedleSpan(int32 side) const
		{
			const FootGeometry& foot = feet[side];
			if (foot.outline.size() < 3) return 0.0f;
			constexpr int32 BINS = 64;
			float length = max(foot.Length(), 0.01f);
			float low[2][BINS];
			for (int32 e = 0; e < 2; e++) for (int32 b = 0; b < BINS; b++) low[e][b] = 1.0e9f;
			for (size_t c = 0; c < bindCorners.size(); c++)
			{
				if (cornerFoot[c] != side || cornerGroup[c] != UPPER_OUTER) continue;
				Vec2 f = foot.ToFrame(bindCorners[c]);
				float yLow, yHigh;
				if (!OutlineSpan(foot, f.x, yLow, yHigh)) continue;
				float sv = (f.y - yLow) / (yHigh - yLow);
				int32 e = sv < 0.06f ? 0 : sv > 0.94f ? 1 : -1;
				if (e < 0) continue;
				int32 b = (int32)floorf(f.x / length * (float)BINS);
				if (b < 0 || b >= BINS) continue;
				low[e][b] = min(low[e][b], bindCorners[c].z);
			}
			float worst = 0.0f;
			for (int32 e = 0; e < 2; e++)
			{
				for (int32 b = 1; b < BINS - 1; b++)
				{
					float u = ((float)b + 0.5f) / (float)BINS;
					if (u < 0.45f || u > 0.85f) continue;
					if (low[e][b] > 1.0e8f || low[e][b - 1] > 1.0e8f || low[e][b + 1] > 1.0e8f) continue;
					worst = max(worst, fabsf(low[e][b] - 0.5f * (low[e][b - 1] + low[e][b + 1])));
				}
			}
			return worst;
		}

		void GetDiagnostics(OUT ShoeMeshDiagnostics& outDiag) const override
		{
			outDiag = ShoeMeshDiagnostics();
			if (!isBuilt) return;

			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			size_t n = 0;
			ActiveSingleSided(pos, nrm, n);
			if (!pos || !nrm || n < 3) return;

			for (size_t i = 0; i + 2 < n; i += 3)
			{
				int32 layerIdx = i < cornerGroup.size() ? LayerOfGroup(cornerGroup[i]) : 0;
				if (layerIdx < 0 || layerIdx >= (int32)EShoeLayer::Count) layerIdx = 0;

				auto& ls = outDiag.layers[layerIdx];
				ls.triangleCount++;
				ls.vertexCount += 3;
				outDiag.totalTriangles++;
				outDiag.totalVertices += 3;

				Vec3 fn = Cross(pos[i + 1] - pos[i], pos[i + 2] - pos[i]);
				float fnLen = Length(fn);
				if (fnLen < 1.0e-8f)
				{
					ls.degenerateCount++;
					outDiag.degenerateCount++;
				}
				else
				{
					Vec3 avgN = nrm[i] + nrm[i + 1] + nrm[i + 2];
					// Rococo clockwise front faces have Cross(b - a, c - a) opposite to outward normal
					if (Dot(fn, avgN) < 0.0f)
					{
						ls.outwardWoundCount++;
						outDiag.outwardWoundCount++;
					}
					else
					{
						ls.inwardWoundCount++;
						outDiag.inwardWoundCount++;
					}
				}
			}

			for (int32 side = 0; side < 2; side++)
			{
				const auto& f = feet[side];
				float midS = 0.5f * (f.heelS + f.toeS);
				Vec3 bindCentre = f.forward * midS + f.lateral * f.centreT + f.up * (f.lowestZ + 0.04f);
				Vec3 centre = TransformPosition(footPoseSkin[side], bindCentre);   // Where the foot is drawn, after the heel pitch and the foot bend
				if (side == 0)
				{
					outDiag.leftFootCentre = centre;
					outDiag.leftFootLength = f.Length();
				}
				else
				{
					outDiag.rightFootCentre = centre;
					outDiag.rightFootLength = f.Length();
				}
				MeasureToeCaps(outDiag);
				outDiag.forefootConcaveCount[0] = CountForefootConcaveTurns(feet[0].outline);
				outDiag.forefootConcaveCount[1] = CountForefootConcaveTurns(feet[1].outline);
				outDiag.maxLiningPokeThrough[0] = MaxLiningPokeThrough(0);
				outDiag.maxLiningPokeThrough[1] = MaxLiningPokeThrough(1);
				outDiag.toeTipMaxTurnDeg[0] = MaxToeTipTurnDegrees(feet[0].outline);
				outDiag.toeTipMaxTurnDeg[1] = MaxToeTipTurnDegrees(feet[1].outline);
			}
			for (int32 side = 0; side < 2; side++)
			{
				outDiag.footAboveLiningCount[side] = CountFootAboveLining(side);
				outDiag.maxSideNeedleSpan[side] = MaxSideNeedleSpan(side);
			}
		}

		void WriteLayerDrawCorners(EShoeLayer layer, const ShoeSettings& shoeSettings, bool windingColourMode, IApparelDrawSink& sink) const override
		{
			if (!isBuilt) return;
			int32 targetGroup = (int32)layer;
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			size_t n = 0;
			ActiveSingleSided(pos, nrm, n);
			if (!pos || !nrm || n < 3) return;

			for (int32 pass = 0; pass < 2; pass++)
			{
				for (size_t i = 0; i + 2 < n; i += 3)
				{
					if (i >= cornerGroup.size() || LayerOfGroup(cornerGroup[i]) != targetGroup) continue;

					RGBAb windingCol(48, 205, 88, 0);
					if (windingColourMode)
					{
						if (pass == 1)
						{
							windingCol = RGBAb(58, 118, 218, 0);
						}
						else
						{
							Vec3 fn = Cross(pos[i + 1] - pos[i], pos[i + 2] - pos[i]);
							float fnLen = Length(fn);
							if (fnLen < 1.0e-8f)
							{
								windingCol = RGBAb(240, 220, 48, 0);
							}
							else
							{
								Vec3 avgN = nrm[i] + nrm[i + 1] + nrm[i + 2];
								windingCol = Dot(fn, avgN) < 0.0f ? RGBAb(48, 205, 88, 0) : RGBAb(232, 48, 48, 0);
							}
						}
					}

					const int32 order[3] = { 0, pass == 0 ? 1 : 2, pass == 0 ? 2 : 1 };
					GarmentDrawCorner c[3];
					for (int32 j = 0; j < 3; j++)
					{
						size_t k = i + (size_t)order[j];
						c[j].position = pos[k];
						c[j].normal = pass == 0 ? nrm[k] : -nrm[k];
						c[j].uv = k < cornerUVs.size() ? cornerUVs[k] : Vec2{ 0, 0 };
						c[j].material = GarmentMaterial();
						if (windingColourMode)
						{
							c[j].material.colour = windingCol;
							c[j].material.gloss = 0.08f;
						}
						else
						{
							bool isUpper = k < cornerUpper.size() && cornerUpper[k] != 0;
							float ao = k < cornerAO.size() ? cornerAO[k] : 1.0f;
							int32 triIdx = (int32)(i / 3);
							auto pit = paintedTriangles.find(triIdx);
							c[j].material.colour = pit != paintedTriangles.end() ? ApplyShoeAO(pit->second, ao) : ShoeCornerColour(shoeSettings, isUpper, ao);
							c[j].material.gloss = k < cornerGloss.size() ? cornerGloss[k] : 0.0f;
						}
						c[j].material.keepsTextures = false;
					}
					sink.AddTriangle(c[0], c[1], c[2]);
				}
			}
		}

		void WriteLayerWireframe(EShoeLayer layer, float ribbonHalfWidth, RGBAb colour, IApparelDrawSink& sink) const override
		{
			if (!isBuilt) return;
			int32 targetGroup = (int32)layer;
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			size_t n = 0;
			ActiveSingleSided(pos, nrm, n);
			if (!pos || !nrm || n < 3) return;

			float hw = max(ribbonHalfWidth, 0.00015f);
			auto quantHash = [](const Vec3& p) -> uint64
			{
				uint64 hx = (uint64)(int64)floorf(p.x * 10000.0f + 0.5f) & 0x1FFFFFull;
				uint64 hy = (uint64)(int64)floorf(p.y * 10000.0f + 0.5f) & 0x1FFFFFull;
				uint64 hz = (uint64)(int64)floorf(p.z * 10000.0f + 0.5f) & 0x1FFFFFull;
				return (hx << 42) | (hy << 21) | hz;
			};

			std::unordered_set<uint64> seenEdges;
			for (size_t i = 0; i + 2 < n; i += 3)
			{
				if (i >= cornerGroup.size() || LayerOfGroup(cornerGroup[i]) != targetGroup) continue;
				for (int32 e = 0; e < 3; e++)
				{
					const Vec3& a = pos[i + (size_t)e];
					const Vec3& b = pos[i + (size_t)((e + 1) % 3)];
					uint64 ha = quantHash(a);
					uint64 hb = quantHash(b);
					if (ha > hb) std::swap(ha, hb);
					uint64 edgeKey = ha ^ (hb * 0x9E3779B97F4A7C15ull);
					if (seenEdges.insert(edgeKey).second)
					{
						EmitRibbonSegment(a, b, hw, colour, sink);
					}
				}
			}
		}

		void WriteNormalsOverlay(const uint8 layerMask[(int32)EShoeLayer::Count], float normalLength, float ribbonHalfWidth, IApparelDrawSink& sink) const override
		{
			if (!isBuilt || !layerMask) return;
			const Vec3* pos = nullptr;
			const Vec3* nrm = nullptr;
			size_t n = 0;
			ActiveSingleSided(pos, nrm, n);
			if (!pos || !nrm || n < 3) return;

			float len = clamp(normalLength, 0.002f, 0.05f);
			float hw = max(ribbonHalfWidth, 0.00015f);

			for (size_t i = 0; i + 2 < n; i += 3)
			{
				int32 layerIdx = i < cornerGroup.size() ? LayerOfGroup(cornerGroup[i]) : 0;
				if (layerIdx < 0 || layerIdx >= (int32)EShoeLayer::Count || !layerMask[layerIdx]) continue;

				Vec3 centroid = (pos[i] + pos[i + 1] + pos[i + 2]) * (1.0f / 3.0f);
				Vec3 avgN = NormalizeOr(nrm[i] + nrm[i + 1] + nrm[i + 2], Vec3{ 0, 0, 1 });
				Vec3 fn = Cross(pos[i + 1] - pos[i], pos[i + 2] - pos[i]);
				// Cyan for properly wound outward normals, bright red if winding disagrees with normal
				RGBAb col = Dot(fn, avgN) < 0.0f ? RGBAb(60, 230, 245, 0) : RGBAb(245, 50, 50, 0);
				EmitRibbonSegment(centroid, centroid + avgN * len, hw, col, sink);
			}
		}

		void GetBootOpenings(OUT BootOpening& leftBoot, OUT BootOpening& rightBoot) const override
		{
			if (!isBuilt)
			{
				leftBoot = BootOpening{};
				rightBoot = BootOpening{};
				return;
			}
			leftBoot = bootOpenings[0];
			rightBoot = bootOpenings[1];
		}

		void Clear() override
		{
			isBuilt = false;
			bindCorners.clear();
			bindNormals.clear();
			cornerUVs.clear();
			cornerFoot.clear();
			cornerUpper.clear();
			cornerGroup.clear();
			cornerBoningGroup.clear();
			triGridTags.clear();
			nextQuadId = 0;
			beadRefs.clear();
			cornerAO.clear();
			collarSegments.clear();
			bootShaftStartCorner[0] = bootShaftStartCorner[1] = 0;
			bootTopZ[0] = bootTopZ[1] = 0.0f;
			bootOpenings[0] = BootOpening{};
			bootOpenings[1] = BootOpening{};
			wellingtonAnkleZ[0] = wellingtonAnkleZ[1] = 0.0f;
			bootShaftEndCorner[0] = bootShaftEndCorner[1] = 0;
			hiddenFootTriangles.clear();
			posedCorners.clear();
			posedNormals.clear();
			cornerBones.clear();
			shoePosePlanReady = false;
			shoePoseCacheValid = false;
			cornerWeights.clear();
			cornerPaletteWeights.clear();
			lift = 0;
			footPoseSkin[0] = Matrix4x4::Identity();
			footPoseSkin[1] = Matrix4x4::Identity();
		}

		void Free() override { delete this; }
	};

	cstr ShoeLayerName(EShoeLayer layer)
	{
		switch (layer)
		{
		case EShoeLayer::Sole: return "Sole";
		case EShoeLayer::UpperOuter: return "Upper Outer";
		case EShoeLayer::UpperInner: return "Upper Inner";
		case EShoeLayer::RimCaps: return "Rim Caps";
		case EShoeLayer::CollarRim: return "Collar Rim";
		case EShoeLayer::QuarterWalls: return "Quarter Walls";
		default: return "Unknown";
		}
	}

	cstr ShoeLayerRenderModeName(EShoeLayerRenderMode mode)
	{
		switch (mode)
		{
		case EShoeLayerRenderMode::Opaque: return "Opaque";
		case EShoeLayerRenderMode::Translucent: return "Translucent";
		case EShoeLayerRenderMode::Wireframe: return "Wireframe";
		case EShoeLayerRenderMode::Hidden: return "Hidden";
		default: return "Unknown";
		}
	}

	IShoeGeometry* CreateShoeGeometry()
	{
		return new ShoeGeometry();
	}
}
