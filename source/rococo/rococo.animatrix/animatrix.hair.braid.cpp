// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Procedural three strand plait texture for the Animatrix hair buns.
// Each strand is a tube with a wide elliptical cross section, swept along a 3D sine curve:
// with t along the bundle, strand i has phase p = 2*pi*i/3, x = A*sin(t+p) across the plait and y = B*sin(2*(t+p)) out of it,
// so the strands alternate over and under where they cross. The plait is laid on the cylinder of a bun ring tube, repeated round it,
// and the whole pattern is twisted by one turn per texture repeat. The tube surfaces are rasterized into a height field, keeping the
// nearest surface, and gaps are filled with a core of hair. The maps tile seamlessly in both directions.
// Texture axes: V (rows) runs along the bundle, the direction of the strands, because the hair shader turns strand directions to +V.
// U (columns) runs around the cylinder, across the tube of a bun ring. One texture repeat holds two braid periods along V and one plait across U.

#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.maths.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <rococo.strings.h>
#include <math.h>
#include <vector>
#include <algorithm>

using namespace Rococo;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;

namespace Rococo::Animatrix
{
	namespace
	{
		constexpr uint32 BRAID_SIZE = 512;                // Texels, square, a power of two
		constexpr uint32 BRAID_MIP_COUNT = 10;            // 512x512 down to 1x1
		constexpr int32 BRAID_TWIST_TURNS = 1;            // Whole turns the plait travels round the cylinder over one texture repeat
		constexpr int32 BRAID_STRANDS = 3;                // Strands in the plait
		constexpr float BRAID_SWING_ACROSS = 0.45f;       // A, amplitude of the strand centre across the plait, in model units
		constexpr float BRAID_SWING_OUT = 0.32f;          // B, amplitude of the strand centre out of the plait, in model units
		constexpr float BRAID_STRAND_HALF_WIDTH = 0.44f;  // Half width of a strand across its path, in model units; neighbours press together
		constexpr float BRAID_STRAND_HALF_DEPTH = 0.28f;  // Half thickness of a strand out of the plait, in model units
		constexpr float BRAID_TILE_WIDTH = 1.62f;         // Width of one plait across U, in model units; neighbouring plaits overlap
		constexpr float BRAID_PERIOD_LENGTH = 3.0f;       // Length of one braid period along the bundle, in model units
		constexpr float BRAID_REPEAT_LENGTH = BRAID_PERIOD_LENGTH * (float)HAIR_BRAID_PERIODS_PER_REPEAT;
		constexpr int32 BRAID_PERIOD_TEXELS = 256;        // Rows in one braid period; one period later the twist has also moved the plait 256 columns
		constexpr int32 BRAID_HAIRS_PER_STRAND = 72;      // Fine hairs round one strand cross section
		constexpr int32 BRAID_HAIRS_CORE = 128;           // Fine hairs across one plait width on the core
		constexpr int32 BRAID_HAIR_TABLE = 4096;          // Samples in the periodic filament table
		constexpr float BRAID_FILAMENT_SLOPE = 0.48f;     // Filament normal tilt; filaments shade the strand without changing its outline
		constexpr float BRAID_CORE_HEIGHT = -0.05f;       // Height of the core that fills gaps between strands, in model units
		constexpr int32 BRAID_LENGTH_STEPS = 150;         // Tube segments along one braid period
		constexpr int32 BRAID_SECTION_STEPS = 56;         // Tube segments round one strand cross section
		constexpr int32 BRAID_AO_RADIUS = 8;              // Texels, radius of the crevice search
		constexpr float BRAID_AO_FLOOR = 0.40f;           // Darkest crevice occlusion, 0 to 1
		constexpr float BRAID_DEPTH_RANGE = 2.0f;         // Maximum depth strength; the slider runs 0 to this
		constexpr float BRAID_RELIEF_OF_TUBE = 0.42f;     // Relief range as a fraction of the tube radius, at depth strength 1
		constexpr float TWO_PI_F = 6.28318530718f;

		static_assert(BRAID_PERIOD_TEXELS * HAIR_BRAID_PERIODS_PER_REPEAT == (int32)BRAID_SIZE, "The braid periods must fill the texture rows");
		static_assert(BRAID_TWIST_TURNS * (int32)BRAID_SIZE == BRAID_PERIOD_TEXELS * HAIR_BRAID_PERIODS_PER_REPEAT, "One braid period must shift the twisted plait by whole texels");

		inline uint8 ToByte(float v)
		{
			return (uint8)(clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
		}

		inline int32 WrapTexel(int32 v)
		{
			return v & ((int32)BRAID_SIZE - 1);
		}

		uint32 HashU32(uint32 v)
		{
			v ^= v >> 16;
			v *= 0x7feb352du;
			v ^= v >> 15;
			v *= 0x846ca68bu;
			v ^= v >> 16;
			return v;
		}

		float Random01(uint32 strand, uint32 hair, uint32 salt)
		{
			const uint32 h = HashU32(strand * 0x9e3779b9u ^ HashU32(hair * 0x85ebca6bu + salt * 0xc2b2ae35u));
			return (float)(h & 0x00ffffffu) / (float)0x01000000u;
		}

		struct HairSample
		{
			float slope = 0.0f;  // Across the hair
			float shade = 0.0f;  // Added to the strand shade
		};

		// Periodic tables of irregular fine hairs: three strands, then the core
		struct HairTables
		{
			std::vector<HairSample> table[BRAID_STRANDS + 1];

			HairTables()
			{
				for (int32 s = 0; s <= BRAID_STRANDS; s++)
				{
					const int32 count = s < BRAID_STRANDS ? BRAID_HAIRS_PER_STRAND : BRAID_HAIRS_CORE;
					std::vector<float> edges((size_t)count + 1, 0.0f);
					for (int32 i = 0; i < count; i++)
					{
						edges[(size_t)i + 1] = edges[(size_t)i] + 0.65f + 0.70f * Random01((uint32)s, (uint32)i, 1u);
					}
					const float sum = edges[(size_t)count];
					for (float& e : edges) e /= sum;

					std::vector<HairSample>& out = table[s];
					out.assign((size_t)BRAID_HAIR_TABLE, HairSample{});
					int32 hair = 0;
					for (int32 k = 0; k < BRAID_HAIR_TABLE; k++)
					{
						const float a = ((float)k + 0.5f) / (float)BRAID_HAIR_TABLE;
						while (hair + 1 < count && a >= edges[(size_t)hair + 1]) hair++;
						const float lo = edges[(size_t)hair];
						const float hi = edges[(size_t)hair + 1];
						const float f = clamp((a - lo) / (hi - lo), 0.0f, 1.0f);
						const float strength = 0.45f + 0.55f * Random01((uint32)s, (uint32)hair, 2u);
						const float profile = sinf(0.5f * TWO_PI_F * f); // sin(pi*f), written as half of 2*pi
						const float lift = profile * profile;
						// Derivative of a rounded hair: zero at the centre and at the grooves between hairs
						out[(size_t)k].slope = -strength * sinf(TWO_PI_F * f);
						out[(size_t)k].shade = (Random01((uint32)s, (uint32)hair, 3u) - 0.5f) * 0.20f - 0.10f * (1.0f - lift);
					}
					// Low pass the table so neighbouring hairs do not alias
					std::vector<HairSample> filtered((size_t)BRAID_HAIR_TABLE);
					for (int32 k = 0; k < BRAID_HAIR_TABLE; k++)
					{
						const HairSample& l = out[(size_t)((k + BRAID_HAIR_TABLE - 1) % BRAID_HAIR_TABLE)];
						const HairSample& c = out[(size_t)k];
						const HairSample& r = out[(size_t)((k + 1) % BRAID_HAIR_TABLE)];
						filtered[(size_t)k].slope = 0.25f * l.slope + 0.5f * c.slope + 0.25f * r.slope;
						filtered[(size_t)k].shade = 0.25f * l.shade + 0.5f * c.shade + 0.25f * r.shade;
					}
					out.swap(filtered);
				}
			}

			HairSample Sample(int32 s, float turns) const
			{
				const float f = (turns - floorf(turns)) * (float)BRAID_HAIR_TABLE;
				const int32 i = (int32)f;
				const float w = f - (float)i;
				const std::vector<HairSample>& t = table[s];
				const HairSample& a = t[(size_t)(i % BRAID_HAIR_TABLE)];
				const HairSample& b = t[(size_t)((i + 1) % BRAID_HAIR_TABLE)];
				HairSample h;
				h.slope = a.slope + (b.slope - a.slope) * w;
				h.shade = a.shade + (b.shade - a.shade) * w;
				return h;
			}
		};

		struct SurfacePoint
		{
			float x = 0.0f;      // Across the plait, model units
			float y = 0.0f;      // Out of the plait, model units
			float z = 0.0f;      // Along the bundle, model units
			float nx = 0.0f;     // Surface normal, across
			float ny = 1.0f;     // Surface normal, out
			float nz = 0.0f;     // Surface normal, along
			float ax = 1.0f;     // Direction round the strand cross section, across
			float ay = 0.0f;     // Direction round the strand cross section, out
			float az = 0.0f;     // Direction round the strand cross section, along
			float dirX = 0.0f;   // Strand direction, across
			float dirZ = 1.0f;   // Strand direction, along
			float around = 0.0f; // Cross section position, 0 to 1
			float t = 0.0f;      // Curve parameter
		};

		struct CurveFrame
		{
			Vec3 centre{ 0.0f, 0.0f, 0.0f };
			Vec3 d{ 0.0f, 0.0f, 1.0f };
			Vec3 side{ 1.0f, 0.0f, 0.0f };
			Vec3 up{ 0.0f, 1.0f, 0.0f };
			float t = 0.0f;
		};

		CurveFrame StrandFrame(int32 i, float t)
		{
			const float p = TWO_PI_F * (float)i / (float)BRAID_STRANDS;
			CurveFrame f;
			f.t = t;
			f.centre = Vec3{ BRAID_SWING_ACROSS * sinf(t + p), BRAID_SWING_OUT * sinf(2.0f * (t + p)), BRAID_PERIOD_LENGTH * t / TWO_PI_F };
			f.d = NormalizeOr(Vec3{ BRAID_SWING_ACROSS * cosf(t + p), 2.0f * BRAID_SWING_OUT * cosf(2.0f * (t + p)), BRAID_PERIOD_LENGTH / TWO_PI_F }, Vec3{ 0.0f, 0.0f, 1.0f });
			f.side = NormalizeOr(Vec3{ f.d.z, 0.0f, -f.d.x }, Vec3{ 1.0f, 0.0f, 0.0f });
			f.up = NormalizeOr(Cross(f.d, f.side), Vec3{ 0.0f, 1.0f, 0.0f });
			return f;
		}

		SurfacePoint StrandSurface(const CurveFrame& f, float cs, float sn, float around, float shear)
		{
			const Vec3 offset = f.side * (BRAID_STRAND_HALF_WIDTH * cs) + f.up * (BRAID_STRAND_HALF_DEPTH * sn);
			const Vec3 n = NormalizeOr(f.side * (cs / BRAID_STRAND_HALF_WIDTH) + f.up * (sn / BRAID_STRAND_HALF_DEPTH), f.up);
			const Vec3 a = NormalizeOr(f.side * (-BRAID_STRAND_HALF_WIDTH * sn) + f.up * (BRAID_STRAND_HALF_DEPTH * cs), f.side);
			const float z = f.centre.z + offset.z;

			SurfacePoint s;
			s.x = f.centre.x + offset.x + shear * z;
			s.y = f.centre.y + offset.y;
			s.z = z;
			// The shear x' = x + shear*z tilts the normal by the inverse transpose
			s.nx = n.x;
			s.ny = n.y;
			s.nz = n.z - shear * n.x;
			s.ax = a.x;
			s.ay = a.y;
			s.az = a.z - shear * a.x;
			s.dirX = f.d.x + shear * f.d.z;
			s.dirZ = f.d.z;
			s.around = around;
			s.t = f.t;
			return s;
		}

		// Depth-independent surface. Normals are stored in the cylinder's tangent frame: x along +U, y along +V, z out of the cylinder
		struct BraidField
		{
			std::vector<float> height;
			std::vector<Vec3> normal;
			std::vector<Vec3> across;
			std::vector<float> dirX;
			std::vector<float> dirZ;
			std::vector<float> around;
			std::vector<float> t;
			std::vector<int32> strand;

			std::vector<float> relief;   // 0 in the deepest crease to 1 on the highest lobe
			float heightRange = 1.0f;    // Model units from the lowest to the highest point of the generated surface
			std::vector<float> ao;       // Crevice occlusion at full depth
			std::vector<float> shade;    // Per strand and per hair shade
		};

		void RasterTriangle(BraidField& buf, const SurfacePoint& a, const SurfacePoint& b, const SurfacePoint& c, int32 strand, int32 twistTurns)
		{
			// The inner side of a tube never forms the outer surface
			if (a.ny < -0.1f && b.ny < -0.1f && c.ny < -0.1f) return;

			const float scaleX = (float)BRAID_SIZE / BRAID_TILE_WIDTH;
			const float scaleZ = (float)BRAID_SIZE / BRAID_REPEAT_LENGTH;
			const float ax = a.x * scaleX - 0.5f;
			const float az = a.z * scaleZ - 0.5f;
			const float bx = b.x * scaleX - 0.5f;
			const float bz = b.z * scaleZ - 0.5f;
			const float cx = c.x * scaleX - 0.5f;
			const float cz = c.z * scaleZ - 0.5f;
			const int32 x0 = (int32)ceilf(min(ax, min(bx, cx)) - 0.01f);
			const int32 x1 = (int32)floorf(max(ax, max(bx, cx)) + 0.01f);
			const int32 z0 = (int32)ceilf(min(az, min(bz, cz)) - 0.01f);
			const int32 z1 = (int32)floorf(max(az, max(bz, cz)) + 0.01f);
			if (x0 > x1 || z0 > z1) return;
			const float den = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz);
			if (fabsf(den) < 1.0e-9f) return;
			const float invDen = 1.0f / den;
			const float dw0x = (bz - cz) * invDen;
			const float dw0z = (cx - bx) * invDen;
			const float dw1x = (cz - az) * invDen;
			const float dw1z = (ax - cx) * invDen;

			for (int32 zz = z0; zz <= z1; zz++)
			{
				for (int32 xx = x0; xx <= x1; xx++)
				{
					const float px = (float)xx - cx;
					const float pz = (float)zz - cz;
					const float w0 = dw0x * px + dw0z * pz;
					const float w1 = dw1x * px + dw1z * pz;
					const float w2 = 1.0f - w0 - w1;
					if (w0 < -0.0005f || w1 < -0.0005f || w2 < -0.0005f) continue;
					const float y = w0 * a.y + w1 * b.y + w2 * c.y;

					// Fold into the first braid period. One period along the bundle shifts the twisted plait by half the texture width
					int32 foldX = xx;
					int32 foldZ = zz;
					while (foldZ < 0) { foldZ += BRAID_PERIOD_TEXELS; foldX += twistTurns * BRAID_PERIOD_TEXELS; }
					while (foldZ >= BRAID_PERIOD_TEXELS) { foldZ -= BRAID_PERIOD_TEXELS; foldX -= twistTurns * BRAID_PERIOD_TEXELS; }
					const size_t idx = (size_t)foldZ * BRAID_SIZE + (size_t)WrapTexel(foldX);
					if (y > buf.height[idx])
					{
						buf.height[idx] = y;
						buf.strand[idx] = strand;
						buf.normal[idx] = Vec3{
							w0 * a.nx + w1 * b.nx + w2 * c.nx,
							w0 * a.nz + w1 * b.nz + w2 * c.nz,
							w0 * a.ny + w1 * b.ny + w2 * c.ny };
						buf.across[idx] = Vec3{
							w0 * a.ax + w1 * b.ax + w2 * c.ax,
							w0 * a.az + w1 * b.az + w2 * c.az,
							w0 * a.ay + w1 * b.ay + w2 * c.ay };
						buf.dirX[idx] = w0 * a.dirX + w1 * b.dirX + w2 * c.dirX;
						buf.dirZ[idx] = w0 * a.dirZ + w1 * b.dirZ + w2 * c.dirZ;
						buf.around[idx] = w0 * a.around + w1 * b.around + w2 * c.around;
						buf.t[idx] = w0 * a.t + w1 * b.t + w2 * c.t;
					}
				}
			}
		}

		// Copies the first braid period into the second, shifted across by the twist
		template<class T> void CopySecondPeriod(std::vector<T>& values, int32 twistTurns)
		{
			const int32 shift = twistTurns * BRAID_PERIOD_TEXELS;
			for (int32 y = 0; y < BRAID_PERIOD_TEXELS; y++)
			{
				for (int32 x = 0; x < (int32)BRAID_SIZE; x++)
				{
					values[(size_t)(y + BRAID_PERIOD_TEXELS) * BRAID_SIZE + (size_t)WrapTexel(x + shift)] = values[(size_t)y * BRAID_SIZE + (size_t)x];
				}
			}
		}

		void GenerateBraidField(OUT BraidField& field, int32 twistTurns)
		{
			const float shear = (float)twistTurns * BRAID_TILE_WIDTH / BRAID_REPEAT_LENGTH;
			const size_t total = (size_t)BRAID_SIZE * BRAID_SIZE;
			field.height.assign(total, -10.0f);
			field.normal.assign(total, Vec3{ 0.0f, 0.0f, 1.0f });
			field.across.assign(total, Vec3{ 1.0f, 0.0f, 0.0f });
			field.dirX.assign(total, 0.0f);
			field.dirZ.assign(total, 1.0f);
			field.around.assign(total, 0.0f);
			field.t.assign(total, 0.0f);
			field.strand.assign(total, -1);
			field.relief.assign(total, 0.0f);
			field.ao.assign(total, 1.0f);
			field.shade.assign(total, 1.0f);

			float cosines[BRAID_SECTION_STEPS + 1] = {};
			float sines[BRAID_SECTION_STEPS + 1] = {};
			for (int32 q = 0; q <= BRAID_SECTION_STEPS; q++)
			{
				const float phi = TWO_PI_F * (float)q / (float)BRAID_SECTION_STEPS;
				cosines[q] = cosf(phi);
				sines[q] = sinf(phi);
			}

			// Only one period of one plait is rasterized: neighbouring plaits are whole texture widths apart, and the second period repeats the first
			std::vector<SurfacePoint> previous((size_t)BRAID_SECTION_STEPS + 1);
			std::vector<SurfacePoint> current((size_t)BRAID_SECTION_STEPS + 1);
			for (int32 i = 0; i < BRAID_STRANDS; i++)
			{
				for (int32 s = 0; s <= BRAID_LENGTH_STEPS; s++)
				{
					const CurveFrame frame = StrandFrame(i, TWO_PI_F * (float)s / (float)BRAID_LENGTH_STEPS);
					for (int32 q = 0; q <= BRAID_SECTION_STEPS; q++)
					{
						current[(size_t)q] = StrandSurface(frame, cosines[q], sines[q], (float)q / (float)BRAID_SECTION_STEPS, shear);
					}
					if (s > 0)
					{
						for (int32 q = 0; q < BRAID_SECTION_STEPS; q++)
						{
							const size_t k = (size_t)q;
							RasterTriangle(field, previous[k], current[k], current[k + 1], i, twistTurns);
							RasterTriangle(field, previous[k], current[k + 1], previous[k + 1], i, twistTurns);
						}
					}
					previous.swap(current);
				}
			}

			const HairTables hairs;
			for (int32 y = 0; y < BRAID_PERIOD_TEXELS; y++)
			{
				for (int32 x = 0; x < (int32)BRAID_SIZE; x++)
				{
					const size_t idx = (size_t)y * BRAID_SIZE + (size_t)x;
					HairSample hair;
					if (field.strand[idx] < 0)
					{
						// Core of hair in any gap the strands leave, with filaments along the bundle, twisted with the plait
						const float u = ((float)x + 0.5f) / (float)BRAID_SIZE;
						const float v = ((float)y + 0.5f) / (float)BRAID_SIZE;
						const float uu = u - (float)twistTurns * v + 0.002f * sinf(TWO_PI_F * v * (float)HAIR_BRAID_PERIODS_PER_REPEAT);
						hair = hairs.Sample(BRAID_STRANDS, uu);
						field.height[idx] = BRAID_CORE_HEIGHT;
						field.strand[idx] = -2;
						field.normal[idx] = Vec3{ 0.0f, 0.0f, 1.0f };
						field.across[idx] = Vec3{ 1.0f, -shear, 0.0f };
						field.dirX[idx] = shear;
						field.dirZ[idx] = 1.0f;
					}
					else
					{
						// Slight periodic drift of the hairs along the strand
						const int32 strand = field.strand[idx];
						const float t = field.t[idx];
						const float drift = 0.0018f * sinf(2.0f * t + (float)strand + TWO_PI_F * 3.0f * field.around[idx])
							+ 0.0012f * sinf(5.0f * t - 2.0f * (float)strand + TWO_PI_F * 5.0f * field.around[idx]);
						hair = hairs.Sample(strand, field.around[idx] + drift);
					}
					const Vec3 n = NormalizeOr(field.normal[idx], Vec3{ 0.0f, 0.0f, 1.0f });
					const Vec3 a = NormalizeOr(field.across[idx], Vec3{ 1.0f, 0.0f, 0.0f });
					field.normal[idx] = NormalizeOr(n + a * (BRAID_FILAMENT_SLOPE * hair.slope), n);
					const float strandShade = field.strand[idx] >= 0 ? 0.98f + 0.03f * (float)field.strand[idx] : 0.90f;
					field.shade[idx] = clamp(strandShade + hair.shade, 0.5f, 1.25f);
				}
			}
			CopySecondPeriod(field.height, twistTurns);
			CopySecondPeriod(field.normal, twistTurns);
			CopySecondPeriod(field.shade, twistTurns);
			CopySecondPeriod(field.dirX, twistTurns);
			CopySecondPeriod(field.dirZ, twistTurns);

			float hMin = 1.0e9f;
			float hMax = -1.0e9f;
			for (size_t i = 0; i < total; i++)
			{
				hMin = min(hMin, field.height[i]);
				hMax = max(hMax, field.height[i]);
			}
			const float hRange = max(hMax - hMin, 1.0e-4f);
			field.heightRange = hRange;
			for (size_t i = 0; i < total; i++) field.relief[i] = (field.height[i] - hMin) / hRange;

			struct AOSample
			{
				int32 x = 0;
				int32 y = 0;
				float w = 0.0f;
			};
			std::vector<AOSample> samples;
			float weightSum = 0.0f;
			for (int32 oy = -BRAID_AO_RADIUS; oy <= BRAID_AO_RADIUS; oy += 2)
			{
				for (int32 ox = -BRAID_AO_RADIUS; ox <= BRAID_AO_RADIUS; ox += 2)
				{
					AOSample s;
					s.x = ox;
					s.y = oy;
					s.w = 1.0f / (1.0f + sqrtf((float)(ox * ox + oy * oy)));
					weightSum += s.w;
					samples.push_back(s);
				}
			}
			for (int32 y = 0; y < BRAID_PERIOD_TEXELS; y++)
			{
				for (int32 x = 0; x < (int32)BRAID_SIZE; x++)
				{
					const size_t idx = (size_t)y * BRAID_SIZE + (size_t)x;
					// Crevice occlusion: nearby surface standing above this texel, weighted to nearby samples so broad slopes stay light
					const float hc = field.height[idx];
					float occ = 0.0f;
					for (const AOSample& s : samples)
					{
						const float dh = field.height[(size_t)WrapTexel(y + s.y) * BRAID_SIZE + (size_t)WrapTexel(x + s.x)] - hc;
						if (dh > 0.0f) occ += s.w * min(dh / 0.25f, 1.0f);
					}
					field.ao[idx] = clamp(1.0f - 2.2f * occ / weightSum, BRAID_AO_FLOOR, 1.0f);
				}
			}
			CopySecondPeriod(field.ao, twistTurns);

			// Free the data only needed while building the field
			field.height = std::vector<float>();
			field.across = std::vector<Vec3>();
			field.around = std::vector<float>();
			field.t = std::vector<float>();
			field.strand = std::vector<int32>();
		}

		void BuildWrappedMips(std::vector<RGBAb>* levels, bool renormalise)
		{
			uint32 sw = BRAID_SIZE;
			for (uint32 m = 1; m < BRAID_MIP_COUNT; m++)
			{
				const uint32 dw = sw >> 1;
				const auto& src = levels[m - 1];
				auto& dst = levels[m];
				dst.resize((size_t)dw * dw);
				for (uint32 y = 0; y < dw; y++)
				{
					for (uint32 x = 0; x < dw; x++)
					{
						const RGBAb& c00 = src[(size_t)(y * 2) * sw + (x * 2)];
						const RGBAb& c01 = src[(size_t)(y * 2) * sw + (x * 2 + 1)];
						const RGBAb& c10 = src[(size_t)(y * 2 + 1) * sw + (x * 2)];
						const RGBAb& c11 = src[(size_t)(y * 2 + 1) * sw + (x * 2 + 1)];
						float r = (float)(c00.red + c01.red + c10.red + c11.red) * (1.0f / (4.0f * 255.0f));
						float g = (float)(c00.green + c01.green + c10.green + c11.green) * (1.0f / (4.0f * 255.0f));
						float b = (float)(c00.blue + c01.blue + c10.blue + c11.blue) * (1.0f / (4.0f * 255.0f));
						const float a = (float)(c00.alpha + c01.alpha + c10.alpha + c11.alpha) * (1.0f / (4.0f * 255.0f));
						if (renormalise)
						{
							const Vec3 v = NormalizeOr(Vec3{ r * 2.0f - 1.0f, g * 2.0f - 1.0f, b * 2.0f - 1.0f }, Vec3{ 0.0f, 0.0f, 1.0f });
							r = v.x * 0.5f + 0.5f;
							g = v.y * 0.5f + 0.5f;
							b = v.z * 0.5f + 0.5f;
						}
						dst[(size_t)y * dw + x] = RGBAb(ToByte(r), ToByte(g), ToByte(b), ToByte(a));
					}
				}
				sw = dw;
			}
		}

		// Normal and occlusion maps for one depth strength
		void DeriveBraidDepthMaps(const BraidField& field, float depthStrength, OUT std::vector<RGBAb>* normal, OUT std::vector<RGBAb>* srmf)
		{
			const float relief = clamp(depthStrength, 0.0f, BRAID_DEPTH_RANGE);
			const float aoAmount = clamp(relief, 0.0f, 1.0f);
			const size_t total = (size_t)BRAID_SIZE * BRAID_SIZE;
			normal[0].resize(total);
			srmf[0].resize(total);
			for (size_t idx = 0; idx < total; idx++)
			{
				const Vec3& base = field.normal[idx];
				const Vec3 n = NormalizeOr(Vec3{ base.x * relief, base.y * relief, base.z }, Vec3{ 0.0f, 0.0f, 1.0f });
				const float ao = 1.0f - (1.0f - field.ao[idx]) * aoAmount;
				normal[0][idx] = RGBAb(ToByte(n.x * 0.5f + 0.5f), ToByte(n.y * 0.5f + 0.5f), ToByte(n.z * 0.5f + 0.5f), ToByte(field.shade[idx] / 1.25f));
				// SRMF: R specular 1, G roughness, B metallic 0, A occlusion
				// Roughness 0 marks a braid for the final pass: gloss becomes 0.5, above the hair card gloss range
				srmf[0][idx] = RGBAb(255, 0, 0, ToByte(ao));
			}
			BuildWrappedMips(normal, true);
			BuildWrappedMips(srmf, false);
		}

		// Strand direction and colour scales, shared by every depth strength
		void DeriveBraidSharedMaps(const BraidField& field, float depthStrength, OUT std::vector<RGBAb>* tangent, OUT std::vector<uint8>* scales)
		{
			const size_t total = (size_t)BRAID_SIZE * BRAID_SIZE;
			tangent[0].resize(total);
			for (size_t idx = 0; idx < total; idx++)
			{
				const Vec3 dir = NormalizeOr(Vec3{ field.dirX[idx], field.dirZ[idx], 0.0f }, Vec3{ 0.0f, 1.0f, 0.0f });
				// Slope of the relief along the strand, at depth strength 1, so the braid shader can keep the out-of-surface part of the strand direction
				const int32 x = (int32)(idx % BRAID_SIZE);
				const int32 y = (int32)(idx / BRAID_SIZE);
				const float reliefL = field.relief[(size_t)y * BRAID_SIZE + (size_t)WrapTexel(x - 1)];
				const float reliefR = field.relief[(size_t)y * BRAID_SIZE + (size_t)WrapTexel(x + 1)];
				const float reliefD = field.relief[(size_t)WrapTexel(y - 1) * BRAID_SIZE + (size_t)x];
				const float reliefU = field.relief[(size_t)WrapTexel(y + 1) * BRAID_SIZE + (size_t)x];
				const float du = BRAID_TILE_WIDTH / (float)BRAID_SIZE;
				const float dv = BRAID_REPEAT_LENGTH / (float)BRAID_SIZE;
				// Relief is a fraction of the tube radius, BRAID_RELIEF_OF_TUBE at depth strength 1, so the slope is in those units
				const float depth = clamp(depthStrength, 0.0f, BRAID_DEPTH_RANGE);
				const float slopeU = (reliefR - reliefL) * 0.5f * BRAID_RELIEF_OF_TUBE * depth / du;
				const float slopeV = (reliefU - reliefD) * 0.5f * BRAID_RELIEF_OF_TUBE * depth / dv;
				const float slope = slopeU * dir.x + slopeV * dir.y;
				const float along = sqrtf(1.0f + slope * slope);
				const float tz = slope / along;
				const float tx = dir.x / along;
				const float ty = dir.y / along;
				// RG strand direction in the surface, B the component out of the surface. The braid shader keeps B
				tangent[0][idx] = RGBAb(ToByte(tx * 0.5f + 0.5f), ToByte(ty * 0.5f + 0.5f), ToByte(tz * 0.5f + 0.5f), 255);
			}
			BuildWrappedMips(tangent, false);
			uint32 sw = BRAID_SIZE;
			for (uint32 m = 0; m < BRAID_MIP_COUNT; m++)
			{
				scales[m].assign((size_t)sw * sw * 2, 0);
				for (size_t i = 0; i < scales[m].size(); i += 2)
				{
					// R non-zero everywhere so the bun is opaque, mid way along the root to tip gradient; G no variation colour
					scales[m][i] = 128;
				}
				sw = sw > 1 ? sw >> 1 : 1;
			}
		}

		class HairBraidTextures final : public IHairBraidTextures
		{
			Platform& platform;
			struct Entry
			{
				int32 depthKey = 0;
				ID_TEXTURE normal;
				ID_TEXTURE srmf;
				ID_TEXTURE tangent;
			};
			mutable BraidField field;
			mutable bool hasField = false;
			mutable BraidField straightField;
			mutable bool hasStraightField = false;
			std::vector<Entry> entries;
			std::vector<Entry> straightEntries;
			struct CombinedMesh
			{
				HString name;
				std::vector<float> depths;
			};
			std::vector<CombinedMesh> combinedMeshes;
			ID_TEXTURE scales;
			ID_TEXTURE tangent;
			ID_TEXTURE straightScales;
			ID_TEXTURE straightTangent;
			uint32 serial = 0;

			static int32 DepthKey(float depthStrength)
			{
				return (int32)(clamp(depthStrength, 0.0f, BRAID_DEPTH_RANGE) * 100.0f + 0.5f);
			}

			void EnsureField() const
			{
				if (!hasField)
				{
					GenerateBraidField(OUT field, BRAID_TWIST_TURNS);
					hasField = true;
				}
			}

			void EnsureStraightField() const
			{
				if (!hasStraightField)
				{
					// Untwisted plait for the ponytail: the braid runs straight along V and tiles along the tail
					GenerateBraidField(OUT straightField, 0);
					hasStraightField = true;
				}
			}

			void ReleaseEntry(Entry& e)
			{
				auto& tm = platform.graphics.renderer.Textures();
				if (e.normal) tm.ReleaseTexture(e.normal);
				if (e.srmf) tm.ReleaseTexture(e.srmf);
				if (e.tangent) tm.ReleaseTexture(e.tangent);
				e.normal = ID_TEXTURE();
				e.srmf = ID_TEXTURE();
				e.tangent = ID_TEXTURE();
			}

		public:
			void SetCombinedMeshDepths(cstr meshName, const std::vector<float>& depths) override
			{
				for (size_t i = 0; i < combinedMeshes.size(); i++)
				{
					if (combinedMeshes[i].name == meshName)
					{
						combinedMeshes.erase(combinedMeshes.begin() + (std::ptrdiff_t)i);
						break;
					}
				}
				if (!depths.empty())
				{
					CombinedMesh mesh;
					mesh.name = meshName;
					mesh.depths = depths;
					combinedMeshes.push_back(mesh);
				}
				std::vector<float> live;
				for (const auto& mesh : combinedMeshes)
				{
					live.insert(live.end(), mesh.depths.begin(), mesh.depths.end());
				}
				ReleaseUnused(live);
			}

			explicit HairBraidTextures(Platform& _platform) : platform(_platform)
			{
				static uint32 nextSerial = 1;
				serial = nextSerial++;
			}

			~HairBraidTextures()
			{
				auto& tm = platform.graphics.renderer.Textures();
				for (auto& e : entries) ReleaseEntry(e);
				if (scales) tm.ReleaseTexture(scales);
				if (tangent) tm.ReleaseTexture(tangent);
				for (auto& e : straightEntries) ReleaseEntry(e);
				if (straightScales) tm.ReleaseTexture(straightScales);
				if (straightTangent) tm.ReleaseTexture(straightTangent);
			}

			void Free() override { delete this; }

			float SampleRelief(float depthStrength, float u, float v, bool straight) const override
			{
				const float depth = clamp(depthStrength, 0.0f, BRAID_DEPTH_RANGE);
				if (depth <= 0.0f) return 0.0f;
				if (straight) EnsureStraightField(); else EnsureField();
				const std::vector<float>& relief = straight ? straightField.relief : field.relief;
				const float fu = (u - floorf(u)) * (float)BRAID_SIZE - 0.5f;
				const float fv = (v - floorf(v)) * (float)BRAID_SIZE - 0.5f;
				const int32 x0 = (int32)floorf(fu);
				const int32 y0 = (int32)floorf(fv);
				const float tx = fu - (float)x0;
				const float ty = fv - (float)y0;
				const size_t xa = (size_t)WrapTexel(x0);
				const size_t xb = (size_t)WrapTexel(x0 + 1);
				const size_t ya = (size_t)WrapTexel(y0) * BRAID_SIZE;
				const size_t yb = (size_t)WrapTexel(y0 + 1) * BRAID_SIZE;
				const float h0 = relief[ya + xa] * (1.0f - tx) + relief[ya + xb] * tx;
				const float h1 = relief[yb + xa] * (1.0f - tx) + relief[yb + xb] * tx;
				const float h = h0 * (1.0f - ty) + h1 * ty;
				// Signed about the middle of the relief, scaled by depth strength, as a fraction of the tube radius
				return (h - 0.5f) * BRAID_RELIEF_OF_TUBE * depth;
			}

			void GetMaps(float depthStrength, OUT ID_TEXTURE& outScales, OUT ID_TEXTURE& outNormal, OUT ID_TEXTURE& outSrmf, OUT ID_TEXTURE& outTangent) override
			{
				GetMaps(depthStrength, false, OUT outScales, OUT outNormal, OUT outSrmf, OUT outTangent);
			}

			float SampleRelief(float depthStrength, float u, float v) const override
			{
				return SampleRelief(depthStrength, u, v, false);
			}

			void GetMaps(float depthStrength, bool straight, OUT ID_TEXTURE& outScales, OUT ID_TEXTURE& outNormal, OUT ID_TEXTURE& outSrmf, OUT ID_TEXTURE& outTangent) override
			{
				if (straight) EnsureStraightField(); else EnsureField();
				const BraidField& src = straight ? straightField : field;
				ID_TEXTURE& scalesRef = straight ? straightScales : scales;
				ID_TEXTURE& tangentRef = straight ? straightTangent : tangent;
				std::vector<Entry>& entryList = straight ? straightEntries : entries;
				auto& tm = platform.graphics.renderer.Textures();
				char name[96] = {};
				const RGBAb* ptrs[BRAID_MIP_COUNT] = {};
				if (!scalesRef)
				{
					std::vector<RGBAb> tangentMaps[BRAID_MIP_COUNT];
					std::vector<uint8> scaleMaps[BRAID_MIP_COUNT];
					DeriveBraidSharedMaps(src, 1.0f, OUT tangentMaps, OUT scaleMaps);
					SafeFormat(name, straight ? "animatrix.hair.braid.%u.straight.tangent" : "animatrix.hair.braid.%u.tangent", serial);
					for (uint32 m = 0; m < BRAID_MIP_COUNT; m++) ptrs[m] = tangentMaps[m].data();
					tangentRef = tm.CreateRGBATexture(name, BRAID_SIZE, BRAID_SIZE, BRAID_MIP_COUNT, false, ptrs);
					const uint8* scalePtrs[BRAID_MIP_COUNT] = {};
					SafeFormat(name, straight ? "animatrix.hair.braid.%u.straight.scales" : "animatrix.hair.braid.%u.scales", serial);
					for (uint32 m = 0; m < BRAID_MIP_COUNT; m++) scalePtrs[m] = scaleMaps[m].data();
					scalesRef = tm.CreateRG8Texture(name, BRAID_SIZE, BRAID_SIZE, BRAID_MIP_COUNT, scalePtrs);
				}

				const int32 key = DepthKey(depthStrength);
				size_t found = entryList.size();
				for (size_t i = 0; i < entryList.size(); i++)
				{
					if (entryList[i].depthKey == key) { found = i; break; }
				}
				if (found == entryList.size())
				{
					std::vector<RGBAb> normalMaps[BRAID_MIP_COUNT];
					std::vector<RGBAb> srmfMaps[BRAID_MIP_COUNT];
					DeriveBraidDepthMaps(src, (float)key / 100.0f, OUT normalMaps, OUT srmfMaps);
					Entry e;
					e.depthKey = key;
					SafeFormat(name, straight ? "animatrix.hair.braid.%u.straight.normal.%d" : "animatrix.hair.braid.%u.normal.%d", serial, key);
					for (uint32 m = 0; m < BRAID_MIP_COUNT; m++) ptrs[m] = normalMaps[m].data();
					e.normal = tm.CreateRGBATexture(name, BRAID_SIZE, BRAID_SIZE, BRAID_MIP_COUNT, false, ptrs);
					SafeFormat(name, straight ? "animatrix.hair.braid.%u.straight.srmf.%d" : "animatrix.hair.braid.%u.srmf.%d", serial, key);
					for (uint32 m = 0; m < BRAID_MIP_COUNT; m++) ptrs[m] = srmfMaps[m].data();
					e.srmf = tm.CreateRGBATexture(name, BRAID_SIZE, BRAID_SIZE, BRAID_MIP_COUNT, false, ptrs);
					std::vector<RGBAb> depthTangent[BRAID_MIP_COUNT];
					std::vector<uint8> unusedScales[BRAID_MIP_COUNT];
					DeriveBraidSharedMaps(src, (float)key / 100.0f, OUT depthTangent, OUT unusedScales);
					SafeFormat(name, straight ? "animatrix.hair.braid.%u.straight.tangent.%d" : "animatrix.hair.braid.%u.tangent.%d", serial, key);
					for (uint32 m = 0; m < BRAID_MIP_COUNT; m++) ptrs[m] = depthTangent[m].data();
					e.tangent = tm.CreateRGBATexture(name, BRAID_SIZE, BRAID_SIZE, BRAID_MIP_COUNT, false, ptrs);
					entryList.push_back(e);
				}
				outScales = scalesRef;
				outNormal = entryList[found].normal;
				outSrmf = entryList[found].srmf;
				outTangent = entryList[found].tangent;
			}

			void ReleaseUnusedList(std::vector<Entry>& list, const std::vector<float>& liveDepths)
			{
				for (size_t i = 0; i < list.size(); )
				{
					bool used = false;
					for (float depth : liveDepths)
					{
						if (DepthKey(depth) == list[i].depthKey) { used = true; break; }
					}
					if (used)
					{
						i++;
					}
					else
					{
						ReleaseEntry(list[i]);
						list.erase(list.begin() + (std::ptrdiff_t)i);
					}
				}
			}

			void ReleaseUnused(const std::vector<float>& liveDepths) override
			{
				ReleaseUnusedList(entries, liveDepths);
				ReleaseUnusedList(straightEntries, liveDepths);
			}
		};
	}

	IHairBraidTextures* CreateHairBraidTextures(Platform& platform)
	{
		return new HairBraidTextures(platform);
	}

}
