// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// GPU-generated three strand plait textures for Animatrix braided buns and ponytails.
// All four maps (colour scales, normal, SRMF, strand tangent) and their mip chains are computed on the GPU
// by hair.braid.cs.hlsl via ITextureManager::DispatchComputeToTextures + GenerateTextureMips.
// SampleRelief evaluates the exact same analytic three-strand elliptical height function at mesh vertices
// for geometric tube displacement, with zero CPU texture generation.

#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.maths.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <rococo.strings.h>
#include <math.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;

namespace Rococo::Animatrix
{
	namespace
	{
		constexpr uint32 BRAID_SIZE = 512;                // Texels, square, power of two
		constexpr uint32 BRAID_GROUP_SIZE = 8;            // Matches [numthreads(8, 8, 1)] in hair.braid.cs.hlsl
		constexpr int32 BRAID_STRANDS = 3;                // Strands in the plait
		constexpr float BRAID_SWING_ACROSS = 0.45f;       // A, amplitude of strand centre across the plait, in model units
		constexpr float BRAID_SWING_OUT = 0.32f;          // B, amplitude of strand centre out of the plait, in model units
		constexpr float BRAID_STRAND_HALF_WIDTH = 0.44f;  // Half width of a strand across its path, in model units
		constexpr float BRAID_STRAND_HALF_DEPTH = 0.28f;  // Half thickness of a strand out of the plait, in model units
		constexpr float BRAID_TILE_WIDTH = 1.62f;         // Width of one plait across U, in model units
		constexpr float BRAID_PERIOD_LENGTH = 3.0f;       // Length of one braid period along the bundle, in model units
		constexpr float BRAID_REPEAT_LENGTH = BRAID_PERIOD_LENGTH * (float)HAIR_BRAID_PERIODS_PER_REPEAT;
		constexpr float BRAID_CORE_HEIGHT = -0.05f;       // Height of the core filling gaps between strands, in model units
		constexpr float BRAID_H_MIN = -0.05f;             // Minimum analytic height (core)
		constexpr float BRAID_H_RANGE = 0.65f;            // Analytic height span (-0.05 to +0.60)
		constexpr float BRAID_DEPTH_RANGE = 2.0f;         // Maximum depth strength; the slider runs 0 to this
		constexpr float BRAID_RELIEF_OF_TUBE = 0.42f;     // Relief range as a fraction of the tube radius, at depth strength 1
		constexpr float BRAID_ROUGHNESS_MIN = 0.64f;      // Lobe-top roughness -> gloss 0.18 (matt hair range, soft environment reflection)
		constexpr float BRAID_ROUGHNESS_MAX = 0.80f;      // Crevice roughness -> gloss 0.10
		constexpr float BRAID_FILAMENT_SLOPE = 0.28f;     // Fine hair normal perturbation across strands
		constexpr float BRAID_AO_FLOOR = 0.40f;           // Darkest crevice occlusion, 0 to 1
		constexpr float TWO_PI_F = 6.28318530718f;

		// Must match cbuffer BraidParams : register(b0) in hair.braid.cs.hlsl
		struct BraidComputeCB
		{
			uint32 texSize = BRAID_SIZE;
			float depthStrength = 1.0f;
			float twistTurns = 0.0f;
			float roughnessMin = BRAID_ROUGHNESS_MIN;
			float roughnessMax = BRAID_ROUGHNESS_MAX;
			float filamentSlope = BRAID_FILAMENT_SLOPE;
			float aoFloor = BRAID_AO_FLOOR;
			float pad0 = 0.0f;
		};
		static_assert(sizeof(BraidComputeCB) == 32, "BraidComputeCB must be 32 bytes (2x float4)");

		inline float WrapTile(float dx)
		{
			return dx - BRAID_TILE_WIDTH * floorf(dx / BRAID_TILE_WIDTH + 0.5f);
		}

		inline Vec3 NormalizeOrBraid(cr_vec3 v, cr_vec3 fallback)
		{
			const float len2 = v.x * v.x + v.y * v.y + v.z * v.z;
			if (len2 > 1.0e-12f)
			{
				const float inv = 1.0f / sqrtf(len2);
				return Vec3{ v.x * inv, v.y * inv, v.z * inv };
			}
			return fallback;
		}

		// Analytic three-strand elliptical plait height at texture coordinates (u, v); matches EvalBraidHeight in hair.braid.cs.hlsl
		float EvalBraidHeight(float u, float v, float twistTurns)
		{
			const float shear = twistTurns * BRAID_TILE_WIDTH / BRAID_REPEAT_LENGTH;
			const float z = v * BRAID_REPEAT_LENGTH;
			const float x = WrapTile(u * BRAID_TILE_WIDTH - shear * z);
			const float dcz = BRAID_PERIOD_LENGTH / TWO_PI_F;
			float bestH = BRAID_CORE_HEIGHT;

			for (int32 i = 0; i < BRAID_STRANDS; i++)
			{
				const float p = TWO_PI_F * (float)i / (float)BRAID_STRANDS;
				float t = TWO_PI_F * z / BRAID_PERIOD_LENGTH;

				for (int32 iter = 0; iter < 2; iter++)
				{
					const float ph = t + p;
					const float cx = BRAID_SWING_ACROSS * sinf(ph);
					const float cz = BRAID_PERIOD_LENGTH * t / TWO_PI_F;
					const float dcx = BRAID_SWING_ACROSS * cosf(ph);
					const float rx = WrapTile(x - cx);
					const float rz = z - cz;
					t += (rx * dcx + rz * dcz) / (dcx * dcx + dcz * dcz);
				}

				const float ph = t + p;
				const float cx = BRAID_SWING_ACROSS * sinf(ph);
				const float cy = BRAID_SWING_OUT * sinf(2.0f * ph);
				const float cz = BRAID_PERIOD_LENGTH * t / TWO_PI_F;
				const Vec3 d = NormalizeOrBraid(Vec3{ BRAID_SWING_ACROSS * cosf(ph), 2.0f * BRAID_SWING_OUT * cosf(2.0f * ph), dcz }, Vec3{ 0.0f, 0.0f, 1.0f });
				const Vec3 side = NormalizeOrBraid(Vec3{ d.z, 0.0f, -d.x }, Vec3{ 1.0f, 0.0f, 0.0f });
				const Vec3 up = NormalizeOrBraid(Cross(d, side), Vec3{ 0.0f, 1.0f, 0.0f });

				const float rx = WrapTile(x - cx);
				const float rz = z - cz;
				const float uCross = rx * side.x + rz * side.z;
				const float cs = uCross / BRAID_STRAND_HALF_WIDTH;
				if (fabsf(cs) < 1.0f)
				{
					const float sn = sqrtf(max(1.0f - cs * cs, 0.0f));
					const float h = cy + BRAID_STRAND_HALF_DEPTH * sn * up.y;
					if (h > bestH) bestH = h;
				}
			}
			return bestH;
		}

		class HairBraidTextures final : public IHairBraidTextures
		{
			Platform& platform;
			struct Entry
			{
				int32 depthKey = 0;
				ID_TEXTURE scales;
				ID_TEXTURE normal;
				ID_TEXTURE srmf;
				ID_TEXTURE tangent;
				bool isGenerated = false;  // False while the compiled compute shader is missing
				int32 callsUntilRetry = 0;
			};
			std::vector<Entry> entries;
			std::vector<Entry> straightEntries;
			struct CombinedMesh
			{
				HString name;
				std::vector<float> depths;
			};
			std::vector<CombinedMesh> combinedMeshes;
			uint32 serial = 0;

			static int32 DepthKey(float depthStrength)
			{
				return (int32)(clamp(depthStrength, 0.0f, BRAID_DEPTH_RANGE) * 100.0f + 0.5f);
			}

			void ReleaseEntry(Entry& e)
			{
				auto& tm = platform.graphics.renderer.Textures();
				if (e.scales) tm.ReleaseTexture(e.scales);
				if (e.normal) tm.ReleaseTexture(e.normal);
				if (e.srmf) tm.ReleaseTexture(e.srmf);
				if (e.tangent) tm.ReleaseTexture(e.tangent);
				e.scales = ID_TEXTURE();
				e.normal = ID_TEXTURE();
				e.srmf = ID_TEXTURE();
				e.tangent = ID_TEXTURE();
			}

			Entry GenerateGpuEntry(int32 key, bool straight)
			{
				auto& tm = platform.graphics.renderer.Textures();
				char name[96] = {};
				Entry e;
				e.depthKey = key;

				SafeFormat(name, straight ? "animatrix.hair.braid.%u.straight.scales.%d" : "animatrix.hair.braid.%u.scales.%d", serial, key);
				e.scales = tm.CreateComputeTexture(name, BRAID_SIZE, BRAID_SIZE, TextureFormat::F_RG8_UNORM, true);
				SafeFormat(name, straight ? "animatrix.hair.braid.%u.straight.normal.%d" : "animatrix.hair.braid.%u.normal.%d", serial, key);
				e.normal = tm.CreateComputeTexture(name, BRAID_SIZE, BRAID_SIZE, TextureFormat::F_RGBA_32_BIT, true);
				SafeFormat(name, straight ? "animatrix.hair.braid.%u.straight.srmf.%d" : "animatrix.hair.braid.%u.srmf.%d", serial, key);
				e.srmf = tm.CreateComputeTexture(name, BRAID_SIZE, BRAID_SIZE, TextureFormat::F_RGBA_32_BIT, true);
				SafeFormat(name, straight ? "animatrix.hair.braid.%u.straight.tangent.%d" : "animatrix.hair.braid.%u.tangent.%d", serial, key);
				e.tangent = tm.CreateComputeTexture(name, BRAID_SIZE, BRAID_SIZE, TextureFormat::F_RGBA_32_BIT, true);

				RunGenerator(e, straight);
				return e;
			}

			// Fills the textures of the entry on the GPU. If the shader has not been compiled yet, GetMaps tries again later, so the braid appears without a restart
			void RunGenerator(Entry& e, bool straight)
			{
				constexpr int32 CALLS_BETWEEN_RETRIES = 60;
				auto& tm = platform.graphics.renderer.Textures();
				BraidComputeCB cb{};
				cb.texSize = BRAID_SIZE;
				cb.depthStrength = (float)e.depthKey / 100.0f;
				cb.twistTurns = straight ? 0.0f : 1.0f;
				cb.roughnessMin = BRAID_ROUGHNESS_MIN;
				cb.roughnessMax = BRAID_ROUGHNESS_MAX;
				cb.filamentSlope = BRAID_FILAMENT_SLOPE;
				cb.aoFloor = BRAID_AO_FLOOR;

				const ID_TEXTURE outputs[4] = { e.scales, e.normal, e.srmf, e.tangent };
				const uint32 groups = (BRAID_SIZE + BRAID_GROUP_SIZE - 1u) / BRAID_GROUP_SIZE;
				e.isGenerated = tm.DispatchComputeToTextures("!shaders/compiled/hair.braid.cs", &cb, (uint32)sizeof(cb), outputs, 4, groups, groups, 1);
				if (!e.isGenerated)
				{
					e.callsUntilRetry = CALLS_BETWEEN_RETRIES;
					return;
				}

				tm.GenerateTextureMips(e.scales);
				tm.GenerateTextureMips(e.normal);
				tm.GenerateTextureMips(e.srmf);
				tm.GenerateTextureMips(e.tangent);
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
				for (auto& e : entries) ReleaseEntry(e);
				for (auto& e : straightEntries) ReleaseEntry(e);
			}

			void Free() override { delete this; }

			float SampleRelief(float depthStrength, float u, float v, bool straight) const override
			{
				const float depth = clamp(depthStrength, 0.0f, BRAID_DEPTH_RANGE);
				if (depth <= 0.0f) return 0.0f;
				const float h = EvalBraidHeight(u - floorf(u), v - floorf(v), straight ? 0.0f : 1.0f);
				const float relief = clamp((h - BRAID_H_MIN) / BRAID_H_RANGE, 0.0f, 1.0f);
				return (relief - 0.5f) * BRAID_RELIEF_OF_TUBE * depth;
			}

			float SampleRelief(float depthStrength, float u, float v) const override
			{
				return SampleRelief(depthStrength, u, v, false);
			}

			void GetMaps(float depthStrength, OUT ID_TEXTURE& outScales, OUT ID_TEXTURE& outNormal, OUT ID_TEXTURE& outSrmf, OUT ID_TEXTURE& outTangent) override
			{
				GetMaps(depthStrength, false, OUT outScales, OUT outNormal, OUT outSrmf, OUT outTangent);
			}

			void GetMaps(float depthStrength, bool straight, OUT ID_TEXTURE& outScales, OUT ID_TEXTURE& outNormal, OUT ID_TEXTURE& outSrmf, OUT ID_TEXTURE& outTangent) override
			{
				std::vector<Entry>& entryList = straight ? straightEntries : entries;
				const int32 key = DepthKey(depthStrength);
				size_t found = entryList.size();
				for (size_t i = 0; i < entryList.size(); i++)
				{
					if (entryList[i].depthKey == key) { found = i; break; }
				}
				if (found == entryList.size())
				{
					entryList.push_back(GenerateGpuEntry(key, straight));
				}
				else if (!entryList[found].isGenerated && --entryList[found].callsUntilRetry <= 0)
				{
					RunGenerator(entryList[found], straight);
				}
				outScales = entryList[found].scales;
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
