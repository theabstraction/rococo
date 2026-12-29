// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Procedural 256x2048 hair card strip generator for the Animatrix Hair Editor.
// Rasterises 20..256 single-pixel-wide strands from root (top, V=0) to tip (bottom, V=1) in orthographic projection,
// derives tangent-space normal, gloss (SRMF), AO and strand tangent maps, dilates colours into transparent texels,
// and builds full 12-level mip chains with coverage-preserving alpha and renormalised normals.

#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.maths.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <algorithm>
#include <math.h>
#include <string.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Graphics;

namespace Rococo::Animatrix
{
	namespace
	{
		constexpr uint32 STRIP_W = HAIR_CARD_WIDTH;
		constexpr uint32 STRIP_H = HAIR_CARD_HEIGHT;
		constexpr uint32 MIP_COUNT = HAIR_CARD_MIP_COUNT; // 256x2048 -> 1x1 (12 levels)
		constexpr float PI_F = 3.14159265f;

		inline uint32 SplitMix32(uint32& state)
		{
			state += 0x9E3779B9u;
			uint32 z = state;
			z = (z ^ (z >> 16)) * 0x85EBCA6Bu;
			z = (z ^ (z >> 13)) * 0xC2B2AE35u;
			return z ^ (z >> 16);
		}

		inline float Rand01(uint32& state)
		{
			return (float)(SplitMix32(state) >> 8) * (1.0f / 16777216.0f);
		}

		inline uint8 ToByte(float v)
		{
			float c = clamp(v, 0.0f, 1.0f);
			return (uint8)(c * 255.0f + 0.5f);
		}

		inline bool SameColours(const HairCardSettings& a, const HairCardSettings& b)
		{
			return a.rootColour.red == b.rootColour.red &&
				a.rootColour.green == b.rootColour.green &&
				a.rootColour.blue == b.rootColour.blue &&
				a.tipColour.red == b.tipColour.red &&
				a.tipColour.green == b.tipColour.green &&
				a.tipColour.blue == b.tipColour.blue &&
				a.variationColour.red == b.variationColour.red &&
				a.variationColour.green == b.variationColour.green &&
				a.variationColour.blue == b.variationColour.blue;
		}

		inline bool SameSettings(const HairCardSettings& a, const HairCardSettings& b)
		{
			return a.strandCount == b.strandCount &&
				fabsf(a.hairLength - b.hairLength) < 1.0e-5f &&
				fabsf(a.tangleChance - b.tangleChance) < 1.0e-5f &&
				fabsf(a.tangleAmount - b.tangleAmount) < 1.0e-5f &&
				a.seed == b.seed;
		}

		struct MipChain
		{
			std::vector<RGBAb> levels[MIP_COUNT];
			const RGBAb* ptrs[MIP_COUNT] = {};

			void Allocate()
			{
				uint32 w = STRIP_W;
				uint32 h = STRIP_H;
				for (uint32 m = 0; m < MIP_COUNT; m++)
				{
					levels[m].resize((size_t)w * (size_t)h);
					ptrs[m] = levels[m].data();
					w = w > 1 ? (w >> 1) : 1;
					h = h > 1 ? (h >> 1) : 1;
				}
			}
		};

		// Dilates RGB of opaque texels into adjacent transparent texels (leaving alpha=0 untouched) to prevent dark fringes
		void DilateRGB(std::vector<RGBAb>& img, uint32 w, uint32 h, int32 passes)
		{
			std::vector<uint8> valid((size_t)w * (size_t)h, 0);
			for (size_t i = 0; i < img.size(); i++)
			{
				valid[i] = img[i].alpha > 0 ? 1 : 0;
			}
			std::vector<RGBAb> next = img;
			std::vector<uint8> nextValid = valid;
			for (int32 pass = 0; pass < passes; pass++)
			{
				bool anyChanged = false;
				for (uint32 y = 0; y < h; y++)
				{
					for (uint32 x = 0; x < w; x++)
					{
						size_t idx = (size_t)y * (size_t)w + (size_t)x;
						if (valid[idx]) continue;
						int32 sr = 0, sg = 0, sb = 0, cnt = 0;
						const int32 ox[4] = { -1, 1, 0, 0 };
						const int32 oy[4] = { 0, 0, -1, 1 };
						for (int32 k = 0; k < 4; k++)
						{
							int32 nx = (int32)x + ox[k];
							int32 ny = (int32)y + oy[k];
							if (nx < 0 || ny < 0 || nx >= (int32)w || ny >= (int32)h) continue;
							size_t nidx = (size_t)ny * (size_t)w + (size_t)nx;
							if (valid[nidx])
							{
								sr += img[nidx].red;
								sg += img[nidx].green;
								sb += img[nidx].blue;
								cnt++;
							}
						}
						if (cnt > 0)
						{
							next[idx].red = (uint8)(sr / cnt);
							next[idx].green = (uint8)(sg / cnt);
							next[idx].blue = (uint8)(sb / cnt);
							nextValid[idx] = 1;
							anyChanged = true;
						}
					}
				}
				// Copy back rather than swap, so img keeps its own buffer and the mip pointers taken by Allocate stay valid
				img = next;
				valid.swap(nextValid);
				if (!anyChanged) break;
			}
		}

		// Builds coverage-preserving colour+alpha mipmaps so 1-pixel strands do not vanish under alpha clipping (threshold 0.5).
		// Each level is filtered from the previous unscaled average, not from the alpha already adjusted for clipping.
		// A plain scale cannot hit the target when many texels share one alpha, so the texels that pass the clip are chosen by rank:
		// the highest unscaled alpha first, ties broken by a fixed hash of the texel index.
		void BuildColourAlphaMips(MipChain& chain)
		{
			const auto& mip0 = chain.levels[0];
			size_t opaqueCount0 = 0;
			for (const RGBAb& p : mip0)
			{
				if (p.alpha >= 128) opaqueCount0++;
			}
			float targetCoverage = mip0.empty() ? 0.0f : (float)opaqueCount0 / (float)mip0.size();

			std::vector<float> unscaledPrev(mip0.size(), 0.0f);
			for (size_t i = 0; i < mip0.size(); i++)
			{
				unscaledPrev[i] = (float)mip0[i].alpha * (1.0f / 255.0f);
			}

			uint32 sw = STRIP_W;
			uint32 sh = STRIP_H;
			for (uint32 m = 1; m < MIP_COUNT; m++)
			{
				uint32 dw = sw > 1 ? (sw >> 1) : 1;
				uint32 dh = sh > 1 ? (sh >> 1) : 1;
				const auto& src = chain.levels[m - 1];
				auto& dst = chain.levels[m];

				std::vector<float> rawAlpha((size_t)dw * (size_t)dh, 0.0f);
				for (uint32 dy = 0; dy < dh; dy++)
				{
					uint32 sy0 = dy * 2;
					uint32 sy1 = (sy0 + 1 < sh) ? (sy0 + 1) : sy0;
					for (uint32 dx = 0; dx < dw; dx++)
					{
						uint32 sx0 = dx * 2;
						uint32 sx1 = (sx0 + 1 < sw) ? (sx0 + 1) : sx0;

						const RGBAb s[4] = {
							src[(size_t)sy0 * sw + sx0],
							src[(size_t)sy0 * sw + sx1],
							src[(size_t)sy1 * sw + sx0],
							src[(size_t)sy1 * sw + sx1]
						};

						float wSum = 0.0f;
						float rSum = 0.0f, gSum = 0.0f, bSum = 0.0f;
						float rPlain = 0.0f, gPlain = 0.0f, bPlain = 0.0f;
						for (int32 k = 0; k < 4; k++)
						{
							float a = (float)s[k].alpha * (1.0f / 255.0f);
							wSum += a;
							rSum += (float)s[k].red * a;
							gSum += (float)s[k].green * a;
							bSum += (float)s[k].blue * a;
							rPlain += (float)s[k].red;
							gPlain += (float)s[k].green;
							bPlain += (float)s[k].blue;
						}

						size_t didx = (size_t)dy * dw + dx;
						if (wSum > 1.0e-5f)
						{
							dst[didx].red = (uint8)clamp(rSum / wSum + 0.5f, 0.0f, 255.0f);
							dst[didx].green = (uint8)clamp(gSum / wSum + 0.5f, 0.0f, 255.0f);
							dst[didx].blue = (uint8)clamp(bSum / wSum + 0.5f, 0.0f, 255.0f);
						}
						else
						{
							dst[didx].red = (uint8)clamp(rPlain * 0.25f + 0.5f, 0.0f, 255.0f);
							dst[didx].green = (uint8)clamp(gPlain * 0.25f + 0.5f, 0.0f, 255.0f);
							dst[didx].blue = (uint8)clamp(bPlain * 0.25f + 0.5f, 0.0f, 255.0f);
						}

						float a00 = unscaledPrev[(size_t)sy0 * sw + sx0];
						float a10 = unscaledPrev[(size_t)sy0 * sw + sx1];
						float a01 = unscaledPrev[(size_t)sy1 * sw + sx0];
						float a11 = unscaledPrev[(size_t)sy1 * sw + sx1];
						rawAlpha[didx] = 0.25f * (a00 + a10 + a01 + a11);
					}
				}

				size_t texelCount = rawAlpha.size();
				size_t keepCount = 0;
				if (targetCoverage > 1.0e-5f && texelCount > 0)
				{
					keepCount = (size_t)(targetCoverage * (float)texelCount + 0.5f);
					if (keepCount > texelCount) keepCount = texelCount;
				}

				std::vector<int32> order(texelCount, 0);
				for (size_t i = 0; i < texelCount; i++) order[i] = (int32)i;
				std::sort(order.begin(), order.end(), [&](int32 lhs, int32 rhs)
				{
					float al = rawAlpha[(size_t)lhs];
					float ar = rawAlpha[(size_t)rhs];
					if (al != ar) return al > ar;
					uint32 hl = (uint32)lhs * 2654435761u;
					uint32 hr = (uint32)rhs * 2654435761u;
					if (hl != hr) return hl < hr;
					return lhs < rhs;
				});

				std::vector<uint8> keep(texelCount, 0);
				for (size_t i = 0; i < keepCount; i++) keep[(size_t)order[i]] = 1;

				for (size_t i = 0; i < texelCount; i++)
				{
					float a = rawAlpha[i];
					if (keep[i])
					{
						if (a < 0.5f) a = 0.5f;
					}
					else if (a >= 0.5f)
					{
						a = 127.0f / 255.0f;
					}
					dst[i].alpha = ToByte(a);
				}

				unscaledPrev.swap(rawAlpha);
				sw = dw;
				sh = dh;
			}
		}

		// Builds renormalised vector mips (used for tangent-space normal map and hair tangent map)
		void BuildRenormalisedVectorMips(MipChain& chain, const MipChain& alphaRef, bool keepSourceAlpha = false)
		{
			uint32 sw = STRIP_W;
			uint32 sh = STRIP_H;
			for (uint32 m = 1; m < MIP_COUNT; m++)
			{
				uint32 dw = sw > 1 ? (sw >> 1) : 1;
				uint32 dh = sh > 1 ? (sh >> 1) : 1;
				const auto& src = chain.levels[m - 1];
				const auto& srcAlpha = alphaRef.levels[m - 1];
				const auto& dstAlpha = alphaRef.levels[m];
				auto& dst = chain.levels[m];

				for (uint32 dy = 0; dy < dh; dy++)
				{
					uint32 sy0 = dy * 2;
					uint32 sy1 = (sy0 + 1 < sh) ? (sy0 + 1) : sy0;
					for (uint32 dx = 0; dx < dw; dx++)
					{
						uint32 sx0 = dx * 2;
						uint32 sx1 = (sx0 + 1 < sw) ? (sx0 + 1) : sx0;

						const size_t idx[4] = {
							(size_t)sy0 * sw + sx0,
							(size_t)sy0 * sw + sx1,
							(size_t)sy1 * sw + sx0,
							(size_t)sy1 * sw + sx1
						};

						Vec3 vWeighted{ 0, 0, 0 };
						Vec3 vPlain{ 0, 0, 0 };
						float wSum = 0.0f;
						for (int32 k = 0; k < 4; k++)
						{
							const RGBAb& c = src[idx[k]];
							Vec3 v{
								(float)c.red * (2.0f / 255.0f) - 1.0f,
								(float)c.green * (2.0f / 255.0f) - 1.0f,
								(float)c.blue * (2.0f / 255.0f) - 1.0f
							};
							float a = (float)srcAlpha[idx[k]].alpha * (1.0f / 255.0f);
							wSum += a;
							vWeighted = vWeighted + v * a;
							vPlain = vPlain + v;
						}

						Vec3 n = NormalizeOr(wSum > 1.0e-5f ? vWeighted : vPlain, Vec3{ 0, 0, 1 });
						size_t didx = (size_t)dy * dw + dx;
						dst[didx].red = ToByte(n.x * 0.5f + 0.5f);
						dst[didx].green = ToByte(n.y * 0.5f + 0.5f);
						dst[didx].blue = ToByte(n.z * 0.5f + 0.5f);
						if (keepSourceAlpha)
						{
							// The alpha is the per strand shade, averaged over the covered texels so transparent neighbours do not darken it
							float aW = 0.0f, aP = 0.0f;
							for (int32 k = 0; k < 4; k++)
							{
								float w = (float)srcAlpha[idx[k]].alpha * (1.0f / 255.0f);
								aW += (float)src[idx[k]].alpha * w;
								aP += (float)src[idx[k]].alpha;
							}
							dst[didx].alpha = (uint8)clamp((wSum > 1.0e-5f ? aW / wSum : aP * 0.25f) + 0.5f, 0.0f, 255.0f);
						}
						else
						{
							dst[didx].alpha = dstAlpha[didx].alpha;
						}
					}
				}

				sw = dw;
				sh = dh;
			}
		}

		// Builds alpha-weighted linear data mips (used for SRMF, Gloss preview and AO preview)
		void BuildLinearDataMips(MipChain& chain, const MipChain& alphaRef, bool copyCoverageAlpha)
		{
			uint32 sw = STRIP_W;
			uint32 sh = STRIP_H;
			for (uint32 m = 1; m < MIP_COUNT; m++)
			{
				uint32 dw = sw > 1 ? (sw >> 1) : 1;
				uint32 dh = sh > 1 ? (sh >> 1) : 1;
				const auto& src = chain.levels[m - 1];
				const auto& srcAlpha = alphaRef.levels[m - 1];
				const auto& dstAlpha = alphaRef.levels[m];
				auto& dst = chain.levels[m];

				for (uint32 dy = 0; dy < dh; dy++)
				{
					uint32 sy0 = dy * 2;
					uint32 sy1 = (sy0 + 1 < sh) ? (sy0 + 1) : sy0;
					for (uint32 dx = 0; dx < dw; dx++)
					{
						uint32 sx0 = dx * 2;
						uint32 sx1 = (sx0 + 1 < sw) ? (sx0 + 1) : sx0;

						const size_t idx[4] = {
							(size_t)sy0 * sw + sx0,
							(size_t)sy0 * sw + sx1,
							(size_t)sy1 * sw + sx0,
							(size_t)sy1 * sw + sx1
						};

						float wSum = 0.0f;
						float rW = 0.0f, gW = 0.0f, bW = 0.0f, aW = 0.0f;
						float rP = 0.0f, gP = 0.0f, bP = 0.0f, aP = 0.0f;
						for (int32 k = 0; k < 4; k++)
						{
							const RGBAb& c = src[idx[k]];
							float w = (float)srcAlpha[idx[k]].alpha * (1.0f / 255.0f);
							wSum += w;
							rW += (float)c.red * w;
							gW += (float)c.green * w;
							bW += (float)c.blue * w;
							aW += (float)c.alpha * w;
							rP += (float)c.red;
							gP += (float)c.green;
							bP += (float)c.blue;
							aP += (float)c.alpha;
						}

						size_t didx = (size_t)dy * dw + dx;
						if (wSum > 1.0e-5f)
						{
							dst[didx].red = (uint8)clamp(rW / wSum + 0.5f, 0.0f, 255.0f);
							dst[didx].green = (uint8)clamp(gW / wSum + 0.5f, 0.0f, 255.0f);
							dst[didx].blue = (uint8)clamp(bW / wSum + 0.5f, 0.0f, 255.0f);
							dst[didx].alpha = copyCoverageAlpha ? dstAlpha[didx].alpha : (uint8)clamp(aW / wSum + 0.5f, 0.0f, 255.0f);
						}
						else
						{
							dst[didx].red = (uint8)clamp(rP * 0.25f + 0.5f, 0.0f, 255.0f);
							dst[didx].green = (uint8)clamp(gP * 0.25f + 0.5f, 0.0f, 255.0f);
							dst[didx].blue = (uint8)clamp(bP * 0.25f + 0.5f, 0.0f, 255.0f);
							dst[didx].alpha = copyCoverageAlpha ? dstAlpha[didx].alpha : (uint8)clamp(aP * 0.25f + 0.5f, 0.0f, 255.0f);
						}
					}
				}

				sw = dw;
				sh = dh;
			}
		}


		// Copies the alpha of covered texels into neighbouring transparent texels, so filtering the shade stored in the normal map alpha does not darken strand edges
		void DilateAlpha(std::vector<RGBAb>& img, uint32 w, uint32 h, int32 passes)
		{
			std::vector<uint8> valid((size_t)w * (size_t)h, 0);
			for (size_t i = 0; i < img.size(); i++) valid[i] = img[i].alpha > 0 ? 1 : 0;
			for (int32 pass = 0; pass < passes; pass++)
			{
				std::vector<RGBAb> next = img;
				std::vector<uint8> nextValid = valid;
				bool anyChanged = false;
				for (uint32 y = 0; y < h; y++)
				{
					for (uint32 x = 0; x < w; x++)
					{
						size_t idx = (size_t)y * w + x;
						if (valid[idx]) continue;
						int32 sum = 0, cnt = 0;
						const int32 ox[4] = { -1, 1, 0, 0 };
						const int32 oy[4] = { 0, 0, -1, 1 };
						for (int32 k = 0; k < 4; k++)
						{
							int32 nx = (int32)x + ox[k];
							int32 ny = (int32)y + oy[k];
							if (nx < 0 || ny < 0 || nx >= (int32)w || ny >= (int32)h) continue;
							size_t nidx = (size_t)ny * w + (size_t)nx;
							if (!valid[nidx]) continue;
							sum += img[nidx].alpha;
							cnt++;
						}
						if (cnt > 0)
						{
							next[idx].alpha = (uint8)(sum / cnt);
							nextValid[idx] = 1;
							anyChanged = true;
						}
					}
				}
				img = next;
				valid.swap(nextValid);
				if (!anyChanged) break;
			}
		}

		class HairCardTextures final : public IHairCardTextures
		{
			Platform& platform;
			HairCardSettings cachedSettings;
			bool hasGenerated = false;

			MipChain colourMips;
			std::vector<uint8> scaleMips[MIP_COUNT];
			const uint8* scalePtrs[MIP_COUNT] = {};
			RGBAb palette[4] = {};
			MipChain normalMips;
			MipChain srmfMips;
			MipChain tangentMips;
			MipChain glossPreviewMips;
			MipChain aoPreviewMips;

			ID_TEXTURE texColour;         // R8G8_UNORM colour scales for 3D hair cards: R 0 transparent else main scale 1..255, G third colour blend
			ID_TEXTURE texPalette;        // 4x1 RGBA8 UNORM: root, tip and variation colours as sRGB bytes
			ID_TEXTURE texColourPreview;  // Linear/UNORM for GUI display
			ID_TEXTURE texNormal;
			ID_TEXTURE texSrmf;
			ID_TEXTURE texTangent;
			ID_TEXTURE texGlossPreview;
			ID_TEXTURE texAoPreview;

			void GenerateCpuMaps(const HairCardSettings& s)
			{
				colourMips.Allocate();
				normalMips.Allocate();
				srmfMips.Allocate();
				tangentMips.Allocate();
				glossPreviewMips.Allocate();
				aoPreviewMips.Allocate();

				const size_t total = (size_t)STRIP_W * (size_t)STRIP_H;
				std::vector<float> topDepth(total, -1.0f);
				std::vector<float> topTx(total, 0.0f);
				std::vector<float> topTy(total, 1.0f);
				std::vector<float> topCross(total, 0.0f);
				std::vector<float> topScale(total, 0.0f);
				std::vector<float> topBlend(total, 0.0f);
				std::vector<float> topShade(total, 1.0f);
				std::vector<uint16> overlap(total, 0);

				const int32 strandCount = clamp(s.strandCount, 20, 256);
				const float lengthBias = clamp(s.hairLength, 0.1f, 1.0f);
				const float tangleChance = clamp(s.tangleChance, 0.0f, 1.0f);
				const float tangleAmount = clamp(s.tangleAmount, 0.0f, 1.0f);
				const uint32 seedBase = (uint32)clamp(s.seed, 1, 999) * 7919u + 17u;

				const float rootR = (float)s.rootColour.red * (1.0f / 255.0f);
				const float rootG = (float)s.rootColour.green * (1.0f / 255.0f);
				const float rootB = (float)s.rootColour.blue * (1.0f / 255.0f);
				const float tipR = (float)s.tipColour.red * (1.0f / 255.0f);
				const float tipG = (float)s.tipColour.green * (1.0f / 255.0f);
				const float tipB = (float)s.tipColour.blue * (1.0f / 255.0f);
				const float varR = (float)s.variationColour.red * (1.0f / 255.0f);
				const float varG = (float)s.variationColour.green * (1.0f / 255.0f);
				const float varB = (float)s.variationColour.blue * (1.0f / 255.0f);

				uint32 globalRng = seedBase ^ 0xA511E9B3u;
				float xPhase0 = Rand01(globalRng);

				for (int32 i = 0; i < strandCount; i++)
				{
					uint32 rng = seedBase ^ ((uint32)(i + 1) * 2654435761u);
					// Low-discrepancy base X so changing strandCount keeps existing strands in place and fills evenly
					float uBase = fmodf(xPhase0 + (float)i * 0.61803398875f, 1.0f);
					float jitter = (Rand01(rng) - 0.5f) * 0.015f;
					float baseX = clamp(uBase + jitter, 0.01f, 0.99f) * (float)(STRIP_W - 1);

					float depth = Rand01(rng);
					float varMix = powf(Rand01(rng), 2.0f) * 0.65f;
					float shadeMul = 0.86f + 0.28f * Rand01(rng);

					// Keep the strand's existing random stream where it was, so seeds keep their tangle. Lengths come from a separate stream
					(void)Rand01(rng);
					(void)Rand01(rng);
					uint32 lengthSeed = seedBase ^ ((uint32)(i + 1) * 0x85EBCA6Bu) ^ 0xC2B2AE35u;
					uint32 lengthRng = SplitMix32(lengthSeed);

					// Every strand covers the first half of the strip and ends somewhere in the second half.
					// Lower values of lengthBias put more tips near the middle; at 1 the tips are spread evenly over the second half
					float u = Rand01(lengthRng);
					float q = powf(u, 1.0f / lengthBias);
					float strandLen = 0.5f + 0.5f * q;
					int32 endY = clamp((int32)(strandLen * (float)(STRIP_H - 1) + 0.5f), 1, (int32)STRIP_H - 1);

					// Tangle path parameters
					float uTangle = Rand01(rng);
					bool isTangled = (tangleChance > 0.0f) && (uTangle < tangleChance);
					float ampScale = isTangled ? (0.45f + 0.55f * Rand01(rng)) * tangleAmount : 0.0f;
					float freq1 = 1.2f + 2.8f * Rand01(rng);
					float freq2 = 3.5f + 5.0f * Rand01(rng);
					float phase1 = Rand01(rng) * 2.0f * PI_F;
					float phase2 = Rand01(rng) * 2.0f * PI_F;
					float driftDir = (Rand01(rng) - 0.5f) * 2.0f;

					auto evalX = [&](int32 y) -> float
					{
						float v = (float)y / (float)(STRIP_H - 1);
						float env = Maths::SmoothStep01(clamp(v * 7.5f, 0.0f, 1.0f));
						float wave = sinf(v * freq1 * 2.0f * PI_F + phase1) * 14.0f
							+ sinf(v * freq2 * 2.0f * PI_F + phase2) * 5.5f
							+ driftDir * v * v * 16.0f;
						float x = baseX + env * ampScale * wave;
						// Soft reflection inside [1, STRIP_W - 2] so strands stay on the strip
						float lo = 1.0f;
						float hi = (float)(STRIP_W - 2);
						if (x < lo) x = lo + (lo - x) * 0.5f;
						if (x > hi) x = hi - (x - hi) * 0.5f;
						return clamp(x, lo, hi);
					};

					float prevXf = evalX(0);
					int32 prevXi = clamp((int32)(prevXf + 0.5f), 0, (int32)STRIP_W - 1);

					for (int32 y = 0; y <= endY; y++)
					{
						float xf = evalX(y);
						float dxStep = xf - prevXf;
						float invLen = 1.0f / sqrtf(dxStep * dxStep + 1.0f);
						float tx = dxStep * invLen;
						float ty = invLen;

						float v = (float)y / (float)(STRIP_H - 1);

						int32 curXi = clamp((int32)(xf + 0.5f), 0, (int32)STRIP_W - 1);
						int32 step = curXi >= prevXi ? 1 : -1;
						int32 px = prevXi;
						for (;;)
						{
							size_t idx = (size_t)y * STRIP_W + (size_t)px;
							if (overlap[idx] < 65535) overlap[idx]++;
							if (depth >= topDepth[idx])
							{
								topDepth[idx] = depth;
								topTx[idx] = tx;
								topTy[idx] = ty;
								// Sub-pixel cylindrical cross-section offset across the 1-px thread
								topCross[idx] = clamp(((float)px + 0.5f - xf) * 1.45f, -0.82f, 0.82f);
								topScale[idx] = v;
								topBlend[idx] = varMix;
								topShade[idx] = shadeMul;
							}
							if (px == curXi) break;
							px += step;
						}
						prevXf = xf;
						prevXi = curXi;
					}
				}

				auto& col0 = colourMips.levels[0];
				{
					uint32 sw = STRIP_W, sh = STRIP_H;
					for (uint32 m = 0; m < MIP_COUNT; m++)
					{
						scaleMips[m].assign((size_t)sw * sh * 2, 0);
						sw = sw > 1 ? sw >> 1 : 1;
						sh = sh > 1 ? sh >> 1 : 1;
					}
				}
				auto& nrm0 = normalMips.levels[0];
				auto& srmf0 = srmfMips.levels[0];
				auto& tan0 = tangentMips.levels[0];
				auto& gloss0 = glossPreviewMips.levels[0];
				auto& ao0 = aoPreviewMips.levels[0];

				for (uint32 y = 0; y < STRIP_H; y++)
				{
					float v = (float)y / (float)(STRIP_H - 1);
					float rootAo = Lerp(0.78f, 1.0f, clamp((float)y / 140.0f, 0.0f, 1.0f));
					float lengthGloss = 0.54f + 0.28f * sinf(v * PI_F);

					for (uint32 x = 0; x < STRIP_W; x++)
					{
						size_t idx = (size_t)y * STRIP_W + (size_t)x;
						float d = topDepth[idx];
						if (d < 0.0f)
						{
							col0[idx] = RGBAb(0, 0, 0, 0);
							nrm0[idx] = RGBAb(128, 128, 255, 0);
							srmf0[idx] = RGBAb(255, 160, 0, 255);
							tan0[idx] = RGBAb(128, 255, 128, 0);
							gloss0[idx] = RGBAb(0, 0, 0, 0);
							ao0[idx] = RGBAb(0, 0, 0, 0);
							continue;
						}

						// Orthographic AO: occlusion from nearby strands in front of this strand + clump depth + root cavity
						float occ = 0.0f;
						float occWeight = 0.0f;
						for (int32 dx = -4; dx <= 4; dx++)
						{
							if (dx == 0) continue;
							int32 nx = (int32)x + dx;
							if (nx < 0 || nx >= (int32)STRIP_W) continue;
							float w = 1.0f / (float)(1 + (dx < 0 ? -dx : dx));
							occWeight += w;
							float nd = topDepth[(size_t)y * STRIP_W + (size_t)nx];
							if (nd > d)
							{
								occ += w * clamp((nd - d) * 2.2f + 0.25f, 0.0f, 1.0f);
							}
						}
						float neighbourAo = occWeight > 0.0f ? (1.0f - 0.50f * (occ / occWeight)) : 1.0f;
						float overlapAo = overlap[idx] > 1 ? max(0.72f, 1.0f - 0.06f * (float)(overlap[idx] - 1)) : 1.0f;
						float depthAo = 0.74f + 0.26f * d;
						float ao = clamp(neighbourAo * overlapAo * depthAo * rootAo, 0.32f, 1.0f);

						// Orthographic cylindrical normal: perpendicular to strand tangent + local depth relief
						float tx = topTx[idx];
						float ty = topTy[idx];
						float perpX = -ty;
						float perpY = tx;
						float cross = topCross[idx];

						float dL = (x > 0 && topDepth[idx - 1] >= 0.0f) ? topDepth[idx - 1] : 0.0f;
						float dR = (x + 1 < STRIP_W && topDepth[idx + 1] >= 0.0f) ? topDepth[idx + 1] : 0.0f;
						float reliefX = (dL - dR) * 0.45f;

						Vec3 n = NormalizeOr(Vec3{ perpX * cross + reliefX, perpY * cross, 0.65f }, Vec3{ 0, 0, 1 });
						float glossVal = clamp((lengthGloss + 0.12f * d) * (0.62f + 0.38f * ao), 0.18f, 0.94f);
						uint8 glossByte = ToByte(glossVal);
						uint8 aoByte = ToByte(ao);

						// Bake AO into colour RGB so doll.g.cns.clip.hair.ps shows inter-strand occlusion immediately
						float cr = Lerp(Lerp(rootR, tipR, topScale[idx]), varR, topBlend[idx]) * topShade[idx];
						float cg = Lerp(Lerp(rootG, tipG, topScale[idx]), varG, topBlend[idx]) * topShade[idx];
						float cb = Lerp(Lerp(rootB, tipB, topScale[idx]), varB, topBlend[idx]) * topShade[idx];
						col0[idx] = RGBAb(ToByte(cr * ao), ToByte(cg * ao), ToByte(cb * ao), 255);
						scaleMips[0][idx * 2] = (uint8)(1 + (int32)(clamp(topScale[idx], 0.0f, 1.0f) * 254.0f + 0.5f));
						scaleMips[0][idx * 2 + 1] = ToByte(topBlend[idx]);
						// Alpha holds the per strand shade, divided by 1.25 so that the largest shade (1.14) fits in 8 bits. The scales shader multiplies it back
						nrm0[idx] = RGBAb(ToByte(n.x * 0.5f + 0.5f), ToByte(n.y * 0.5f + 0.5f), ToByte(n.z * 0.5f + 0.5f), ToByte(topShade[idx] / 1.25f));
						// SRMF: R=specular (1.0), G=roughness (1-gloss), B=metallic (0), A=AO
						srmf0[idx] = RGBAb(255, ToByte(1.0f - glossVal), 0, aoByte);
						tan0[idx] = RGBAb(ToByte(tx * 0.5f + 0.5f), ToByte(ty * 0.5f + 0.5f), 128, 255);
						gloss0[idx] = RGBAb(glossByte, glossByte, glossByte, 255);
						ao0[idx] = RGBAb(aoByte, aoByte, aoByte, 255);
					}
				}

				// Dilate RGB into transparent texels before mip generation so edges never bleed dark fringes
				DilateRGB(col0, STRIP_W, STRIP_H, 5);
				DilateRGB(nrm0, STRIP_W, STRIP_H, 5);
				DilateAlpha(nrm0, STRIP_W, STRIP_H, 5);
				DilateRGB(srmf0, STRIP_W, STRIP_H, 5);
				DilateRGB(tan0, STRIP_W, STRIP_H, 5);
				DilateRGB(gloss0, STRIP_W, STRIP_H, 5);
				DilateRGB(ao0, STRIP_W, STRIP_H, 5);

				// Build full 12-level mip chains
				BuildColourAlphaMips(colourMips);
				BuildScaleMips();
				palette[0] = RGBAb(s.rootColour.red, s.rootColour.green, s.rootColour.blue, 255);
				palette[1] = RGBAb(s.tipColour.red, s.tipColour.green, s.tipColour.blue, 255);
				palette[2] = RGBAb(s.variationColour.red, s.variationColour.green, s.variationColour.blue, 255);
				palette[3] = RGBAb(255, 255, 255, 255);
				BuildRenormalisedVectorMips(normalMips, colourMips, true);
				BuildRenormalisedVectorMips(tangentMips, colourMips);
				BuildLinearDataMips(srmfMips, colourMips, false);
				BuildLinearDataMips(glossPreviewMips, colourMips, true);
				BuildLinearDataMips(aoPreviewMips, colourMips, true);
			}


			void BuildScaleMips()
			{
				uint32 sw = STRIP_W;
				uint32 sh = STRIP_H;
				for (uint32 m = 1; m < MIP_COUNT; m++)
				{
					uint32 dw = sw > 1 ? (sw >> 1) : 1;
					uint32 dh = sh > 1 ? (sh >> 1) : 1;
					const auto& src = scaleMips[m - 1];
					const auto& srcAlpha = colourMips.levels[m - 1];
					const auto& dstAlpha = colourMips.levels[m];
					auto& dst = scaleMips[m];

					for (uint32 dy = 0; dy < dh; dy++)
					{
						uint32 sy0 = dy * 2;
						uint32 sy1 = (sy0 + 1 < sh) ? (sy0 + 1) : sy0;
						for (uint32 dx = 0; dx < dw; dx++)
						{
							uint32 sx0 = dx * 2;
							uint32 sx1 = (sx0 + 1 < sw) ? (sx0 + 1) : sx0;
							const size_t idx[4] = {
								(size_t)sy0 * sw + sx0,
								(size_t)sy0 * sw + sx1,
								(size_t)sy1 * sw + sx0,
								(size_t)sy1 * sw + sx1
							};

							float wSum = 0.0f;
							float sW = 0.0f, bW = 0.0f;
							float sP = 0.0f, bP = 0.0f;
							int32 covered = 0;
							for (int32 k = 0; k < 4; k++)
							{
								uint8 r = src[idx[k] * 2];
								if (r == 0) continue;
								float scale = (float)(r - 1) * (1.0f / 254.0f);
								float blend = (float)src[idx[k] * 2 + 1] * (1.0f / 255.0f);
								float w = (float)srcAlpha[idx[k]].alpha * (1.0f / 255.0f);
								wSum += w;
								sW += scale * w;
								bW += blend * w;
								sP += scale;
								bP += blend;
								covered++;
							}

							size_t didx = (size_t)dy * dw + dx;
							if (dstAlpha[didx].alpha < 128 || covered == 0)
							{
								dst[didx * 2] = 0;
								dst[didx * 2 + 1] = 0;
								continue;
							}

							float scale = wSum > 1.0e-5f ? sW / wSum : sP / (float)covered;
							float blend = wSum > 1.0e-5f ? bW / wSum : bP / (float)covered;
							int32 encoded = 1 + (int32)(clamp(scale, 0.0f, 1.0f) * 254.0f + 0.5f);
							dst[didx * 2] = (uint8)clamp(encoded, 1, 255);
							dst[didx * 2 + 1] = ToByte(blend);
						}
					}
					sw = dw;
					sh = dh;
				}
			}


			void UploadOrUpdateScales()
			{
				for (uint32 m = 0; m < MIP_COUNT; m++) scalePtrs[m] = scaleMips[m].data();
				auto& tm = platform.graphics.renderer.Textures();
				if (!texColour)
				{
					texColour = tm.CreateRG8Texture("animatrix.hair.card.scales", STRIP_W, STRIP_H, MIP_COUNT, scalePtrs);
				}
				else
				{
					tm.UpdateRG8Texture(texColour, MIP_COUNT, scalePtrs);
				}
			}

			void UploadOrUpdatePalette()
			{
				auto& tm = platform.graphics.renderer.Textures();
				const RGBAb* mips[1] = { palette };
				if (!texPalette)
				{
					texPalette = tm.CreateRGBATexture("animatrix.hair.card.palette", 4, 1, 1, false, mips);
				}
				else
				{
					tm.UpdateRGBATexture(texPalette, 1, mips);
				}
			}

			// Rebuilds the composited colour preview from the stored scales, shade and AO, so a colour change does not regenerate the strip
			void RebuildColourPreview(const HairCardSettings& s)
			{
				const float rootR = (float)s.rootColour.red / 255.0f;
				const float rootG = (float)s.rootColour.green / 255.0f;
				const float rootB = (float)s.rootColour.blue / 255.0f;
				const float tipR = (float)s.tipColour.red / 255.0f;
				const float tipG = (float)s.tipColour.green / 255.0f;
				const float tipB = (float)s.tipColour.blue / 255.0f;
				const float varR = (float)s.variationColour.red / 255.0f;
				const float varG = (float)s.variationColour.green / 255.0f;
				const float varB = (float)s.variationColour.blue / 255.0f;

				auto& col0 = colourMips.levels[0];
				const auto& nrm0 = normalMips.levels[0];
				const auto& srmf0 = srmfMips.levels[0];
				const auto& scales = scaleMips[0];
				for (size_t i = 0; i < col0.size(); i++)
				{
					uint8 r = scales[i * 2];
					if (r == 0)
					{
						col0[i] = RGBAb(0, 0, 0, 0);
						continue;
					}
					float scale = (float)(r - 1) / 254.0f;
					float blend = (float)scales[i * 2 + 1] / 255.0f;
					float shade = (float)nrm0[i].alpha / 255.0f * 1.25f;
					float ao = (float)srmf0[i].alpha / 255.0f;
					float cr = Lerp(Lerp(rootR, tipR, scale), varR, blend) * shade;
					float cg = Lerp(Lerp(rootG, tipG, scale), varG, blend) * shade;
					float cb = Lerp(Lerp(rootB, tipB, scale), varB, blend) * shade;
					col0[i] = RGBAb(ToByte(cr * ao), ToByte(cg * ao), ToByte(cb * ao), 255);
				}
				DilateRGB(col0, STRIP_W, STRIP_H, 5);
				BuildColourAlphaMips(colourMips);
				palette[0] = RGBAb(s.rootColour.red, s.rootColour.green, s.rootColour.blue, 255);
				palette[1] = RGBAb(s.tipColour.red, s.tipColour.green, s.tipColour.blue, 255);
				palette[2] = RGBAb(s.variationColour.red, s.variationColour.green, s.variationColour.blue, 255);
				palette[3] = RGBAb(255, 255, 255, 255);
			}

			void UploadOrUpdate(ID_TEXTURE& tex, cstr name, bool sRGB, MipChain& chain)
			{
				// Take the pointers again here, so a later change that moves a mip buffer cannot hand the driver a freed pointer
				for (uint32 m = 0; m < MIP_COUNT; m++)
				{
					chain.ptrs[m] = chain.levels[m].data();
				}
				auto& tm = platform.graphics.renderer.Textures();
				if (!tex)
				{
					tex = tm.CreateRGBATexture(name, STRIP_W, STRIP_H, MIP_COUNT, sRGB, chain.ptrs);
				}
				else
				{
					tm.UpdateRGBATexture(tex, MIP_COUNT, chain.ptrs);
				}
			}

		public:
			HairCardTextures(Platform& _platform) : platform(_platform) {}

			~HairCardTextures()
			{
				ReleaseGpu();
			}

			void EnsureGenerated(const HairCardSettings& settings) override
			{
				if (hasGenerated && SameSettings(settings, cachedSettings) && texColour)
				{
					if (!SameColours(settings, cachedSettings))
					{
						cachedSettings = settings;
						RebuildColourPreview(settings);
						UploadOrUpdate(texColourPreview, "animatrix.hair.card.colour.preview", false, colourMips);
						UploadOrUpdatePalette();
					}
					return;
				}
				cachedSettings = settings;
				GenerateCpuMaps(settings);
				UploadOrUpdateScales();
				UploadOrUpdatePalette();
				UploadOrUpdate(texColourPreview, "animatrix.hair.card.colour.preview", false, colourMips);
				UploadOrUpdate(texNormal, "animatrix.hair.card.normal", false, normalMips);
				UploadOrUpdate(texSrmf, "animatrix.hair.card.srmf", false, srmfMips);
				UploadOrUpdate(texTangent, "animatrix.hair.card.tangent", false, tangentMips);
				UploadOrUpdate(texGlossPreview, "animatrix.hair.card.gloss.preview", false, glossPreviewMips);
				UploadOrUpdate(texAoPreview, "animatrix.hair.card.ao.preview", false, aoPreviewMips);
				hasGenerated = true;
			}

			ID_TEXTURE ColourTexture() const override { return texColour; }
			ID_TEXTURE PaletteTexture() const override { return texPalette; }
			ID_TEXTURE NormalTexture() const override { return texNormal; }
			ID_TEXTURE SrmfTexture() const override { return texSrmf; }
			ID_TEXTURE TangentTexture() const override { return texTangent; }

			ID_TEXTURE PreviewTexture(EHairMapPreview map) const override
			{
				switch (map)
				{
				case EHairMapPreview::Normal: return texNormal;
				case EHairMapPreview::Gloss: return texGlossPreview;
				case EHairMapPreview::AO: return texAoPreview;
				case EHairMapPreview::Tangent: return texTangent;
				default: return texColourPreview;
				}
			}

			void ReleaseGpu() override
			{
				auto& tm = platform.graphics.renderer.Textures();
				auto release = [&](ID_TEXTURE& id)
				{
					if (id)
					{
						tm.ReleaseTexture(id);
						id = ID_TEXTURE::Invalid();
					}
				};
				release(texColour);
				release(texPalette);
				release(texColourPreview);
				release(texNormal);
				release(texSrmf);
				release(texTangent);
				release(texGlossPreview);
				release(texAoPreview);
				hasGenerated = false;
			}

			void Free() override
			{
				delete this;
			}
		};
	}

	IHairCardTextures* CreateHairCardTextures(Platform& platform)
	{
		return new HairCardTextures(platform);
	}
}
