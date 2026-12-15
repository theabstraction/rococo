// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The CPU decoder of render target snapshots, see rococo.renderer.snapshots.h
#include <rococo.types.h>
#include <rococo.renderer.snapshots.h>
#include <math.h>
#include <string.h>

namespace Rococo::Graphics::Snapshots
{
	namespace
	{
		struct Texel
		{
			float r = 0;
			float g = 0;
			float b = 0;
			float a = 1.0f;
		};

		float ReadFloat(const uint8* p)
		{
			float f;
			memcpy(&f, p, sizeof f);
			return f;
		}

		uint16 ReadUInt16(const uint8* p)
		{
			uint16 u;
			memcpy(&u, p, sizeof u);
			return u;
		}

		float ReadSNorm16(const uint8* p)
		{
			int16 i;
			memcpy(&i, p, sizeof i);
			float f = (float)i / 32767.0f;
			return f < -1.0f ? -1.0f : f;
		}

		Texel ReadTexel(const uint8* p, ESnapshotTexelFormat format)
		{
			Texel t;

			switch (format)
			{
			case ESnapshotTexelFormat::RGBA8_UNorm:
				t.r = p[0] / 255.0f;
				t.g = p[1] / 255.0f;
				t.b = p[2] / 255.0f;
				t.a = p[3] / 255.0f;
				break;
			case ESnapshotTexelFormat::BGRA8_UNorm:
				t.b = p[0] / 255.0f;
				t.g = p[1] / 255.0f;
				t.r = p[2] / 255.0f;
				t.a = p[3] / 255.0f;
				break;
			case ESnapshotTexelFormat::R8_UNorm:
				t.r = p[0] / 255.0f;
				break;
			case ESnapshotTexelFormat::R16_Float:
				t.r = HalfToFloat(ReadUInt16(p));
				break;
			case ESnapshotTexelFormat::R32_Float:
				t.r = ReadFloat(p);
				break;
			case ESnapshotTexelFormat::RG32_Float:
				t.r = ReadFloat(p);
				t.g = ReadFloat(p + 4);
				break;
			case ESnapshotTexelFormat::RGBA16_Float:
				t.r = HalfToFloat(ReadUInt16(p));
				t.g = HalfToFloat(ReadUInt16(p + 2));
				t.b = HalfToFloat(ReadUInt16(p + 4));
				t.a = HalfToFloat(ReadUInt16(p + 6));
				break;
			case ESnapshotTexelFormat::RGBA16_SNorm:
				t.r = ReadSNorm16(p);
				t.g = ReadSNorm16(p + 2);
				t.b = ReadSNorm16(p + 4);
				t.a = ReadSNorm16(p + 6);
				break;
			case ESnapshotTexelFormat::RGBA32_Float:
				t.r = ReadFloat(p);
				t.g = ReadFloat(p + 4);
				t.b = ReadFloat(p + 8);
				t.a = ReadFloat(p + 12);
				break;
			case ESnapshotTexelFormat::D24_UNorm_S8_UInt:
				{
					uint32 word;
					memcpy(&word, p, sizeof word);
					t.r = (float)(word & 0x00FFFFFF) / 16777215.0f;
				}
				break;
			default:
				Throw(0, "%s: unknown texel format %d", __ROCOCO_FUNCTION__, (int32)format);
			}

			return t;
		}

		bool IsFinite(float x)
		{
			return isfinite(x) != 0;
		}

		uint8 ToByte(float x)
		{
			if (!(x > 0.0f)) return 0; // Also catches NaN
			if (x >= 1.0f) return 255;
			return (uint8)(x * 255.0f + 0.5f);
		}

		float Ranged(float x, float minValue, float maxValue)
		{
			float span = maxValue - minValue;
			if (span <= 0)
			{
				return 0.5f;
			}

			return (x - minValue) / span;
		}

		float Tonemap(float x)
		{
			if (!(x > 0.0f)) return 0;
			float reinhard = x / (1.0f + x);
			return powf(reinhard, 1.0f / 2.2f);
		}

		const RGBAb NON_FINITE_COLOUR(255, 0, 255, 255);

		float Channel(const Texel& t, int32 index)
		{
			switch (index)
			{
			case 0: return t.r;
			case 1: return t.g;
			case 2: return t.b;
			default: return t.a;
			}
		}

		// The value that decides whether a texel is shown as not finite: the channels that the view shows
		bool IsShownFinite(const Texel& t, ESnapshotView view)
		{
			switch (view)
			{
			case ESnapshotView::Range: return IsFinite(t.r);
			case ESnapshotView::AlphaRange: return IsFinite(t.a);
			default: return IsFinite(t.r) && IsFinite(t.g) && IsFinite(t.b);
			}
		}
	}

	float HalfToFloat(uint16 h)
	{
		uint32 sign = (uint32)(h & 0x8000) << 16;
		uint32 exponent = (h >> 10) & 0x1F;
		uint32 mantissa = h & 0x3FF;

		uint32 bits;

		if (exponent == 0)
		{
			if (mantissa == 0)
			{
				bits = sign;
			}
			else
			{
				// A subnormal half is a normal float
				float value = (float)mantissa * (1.0f / 16777216.0f); // mantissa * 2^-24
				return (h & 0x8000) ? -value : value;
			}
		}
		else if (exponent == 31)
		{
			bits = sign | 0x7F800000 | (mantissa << 13);
		}
		else
		{
			bits = sign | ((exponent + 112) << 23) | (mantissa << 13);
		}

		float f;
		memcpy(&f, &bits, sizeof f);
		return f;
	}

	int32 BytesPerTexel(ESnapshotTexelFormat format)
	{
		switch (format)
		{
		case ESnapshotTexelFormat::RGBA8_UNorm:
		case ESnapshotTexelFormat::BGRA8_UNorm:
		case ESnapshotTexelFormat::R32_Float:
		case ESnapshotTexelFormat::D24_UNorm_S8_UInt:
			return 4;
		case ESnapshotTexelFormat::R8_UNorm:
			return 1;
		case ESnapshotTexelFormat::R16_Float:
			return 2;
		case ESnapshotTexelFormat::RGBA16_Float:
		case ESnapshotTexelFormat::RGBA16_SNorm:
		case ESnapshotTexelFormat::RG32_Float:
			return 8;
		case ESnapshotTexelFormat::RGBA32_Float:
			return 16;
		default:
			return 0;
		}
	}

	ESnapshotView ChooseView(ESnapshotTexelFormat format, cstr targetName)
	{
		switch (format)
		{
		case ESnapshotTexelFormat::RGBA8_UNorm:
		case ESnapshotTexelFormat::BGRA8_UNorm:
			return ESnapshotView::Colour;
		case ESnapshotTexelFormat::R8_UNorm:
		case ESnapshotTexelFormat::R16_Float:
		case ESnapshotTexelFormat::R32_Float:
		case ESnapshotTexelFormat::RG32_Float:
		case ESnapshotTexelFormat::D24_UNorm_S8_UInt:
			return ESnapshotView::Range;
		case ESnapshotTexelFormat::RGBA16_SNorm:
			return ESnapshotView::Normal;
		case ESnapshotTexelFormat::RGBA16_Float:
			return (targetName && strstr(targetName, "AmbientOcclusion") != nullptr) ? ESnapshotView::AlphaRange : ESnapshotView::HDR;
		case ESnapshotTexelFormat::RGBA32_Float:
			return ESnapshotView::ChannelRange;
		default:
			return ESnapshotView::Colour;
		}
	}

	Vec2i FitSpan(Vec2i source, Vec2i maxSpan)
	{
		if (source.x <= 0 || source.y <= 0 || maxSpan.x <= 0 || maxSpan.y <= 0)
		{
			Throw(0, "%s: spans must be positive. Source %d x %d, maximum %d x %d", __ROCOCO_FUNCTION__, source.x, source.y, maxSpan.x, maxSpan.y);
		}

		double scaleX = (double)maxSpan.x / (double)source.x;
		double scaleY = (double)maxSpan.y / (double)source.y;
		double scale = scaleX < scaleY ? scaleX : scaleY;
		if (scale > 1.0) scale = 1.0;

		int32 x = (int32)(source.x * scale + 0.5);
		int32 y = (int32)(source.y * scale + 0.5);

		x = x < 1 ? 1 : (x > maxSpan.x ? maxSpan.x : x);
		y = y < 1 ? 1 : (y > maxSpan.y ? maxSpan.y : y);

		return { x, y };
	}

	cstr ToString(ESnapshotView view)
	{
		switch (view)
		{
		case ESnapshotView::Auto: return "Auto";
		case ESnapshotView::Colour: return "Colour";
		case ESnapshotView::Range: return "Range";
		case ESnapshotView::Normal: return "Normal";
		case ESnapshotView::HDR: return "HDR";
		case ESnapshotView::AlphaRange: return "AlphaRange";
		case ESnapshotView::ChannelRange: return "ChannelRange";
		default: return "?";
		}
	}

	cstr ToString(ESnapshotTexelFormat format)
	{
		switch (format)
		{
		case ESnapshotTexelFormat::RGBA8_UNorm: return "RGBA8";
		case ESnapshotTexelFormat::BGRA8_UNorm: return "BGRA8";
		case ESnapshotTexelFormat::R8_UNorm: return "R8";
		case ESnapshotTexelFormat::R16_Float: return "R16F";
		case ESnapshotTexelFormat::R32_Float: return "R32F";
		case ESnapshotTexelFormat::RGBA16_Float: return "RGBA16F";
		case ESnapshotTexelFormat::RGBA16_SNorm: return "RGBA16SN";
		case ESnapshotTexelFormat::RGBA32_Float: return "RGBA32F";
		case ESnapshotTexelFormat::D24_UNorm_S8_UInt: return "D24S8";
		case ESnapshotTexelFormat::RG32_Float: return "RG32F";
		default: return "Unknown";
		}
	}

	DecodeResult Decode(const SnapshotSource& source, ESnapshotView view, cstr targetName, RGBAb* output, Vec2i outSpan)
	{
		int32 bytesPerTexel = BytesPerTexel(source.format);
		if (bytesPerTexel == 0)
		{
			Throw(0, "%s: cannot decode %s texels of %s", __ROCOCO_FUNCTION__, ToString(source.format), targetName ? targetName : "a target");
		}

		if (source.span.x <= 0 || source.span.y <= 0 || outSpan.x <= 0 || outSpan.y <= 0)
		{
			Throw(0, "%s: spans must be positive. Source %d x %d, output %d x %d", __ROCOCO_FUNCTION__, source.span.x, source.span.y, outSpan.x, outSpan.y);
		}

		if (source.texels == nullptr || output == nullptr)
		{
			Throw(0, "%s: null texels or output", __ROCOCO_FUNCTION__);
		}

		if (source.rowPitch < (size_t)bytesPerTexel * (size_t)source.span.x)
		{
			Throw(0, "%s: a row pitch of %llu bytes is too small for %d %s texels", __ROCOCO_FUNCTION__, (unsigned long long)source.rowPitch, source.span.x, ToString(source.format));
		}

		if (view == ESnapshotView::Auto)
		{
			view = ChooseView(source.format, targetName);
		}

		if ((int32)view <= 0 || view >= ESnapshotView::Count)
		{
			Throw(0, "%s: unknown view %d", __ROCOCO_FUNCTION__, (int32)view);
		}

		auto sample = [&source, bytesPerTexel, outSpan](int32 x, int32 y) -> Texel
			{
				int32 sx = (int32)(((int64)(2 * x + 1) * source.span.x) / (2 * (int64)outSpan.x));
				int32 sy = (int32)(((int64)(2 * y + 1) * source.span.y) / (2 * (int64)outSpan.y));
				const uint8* p = source.texels + source.rowPitch * (size_t)sy + (size_t)bytesPerTexel * (size_t)sx;
				return ReadTexel(p, source.format);
			};

		DecodeResult result;
		result.view = view;

		// The least and greatest values of each of the four channels, for the views that range them, and for the report of the range of every view
		float minC[4] = { 0,0,0,0 };
		float maxC[4] = { 0,0,0,0 };
		bool hasRange[4] = { false, false, false, false };

		int32 nChannelsShown = (view == ESnapshotView::Range || view == ESnapshotView::AlphaRange) ? 1 : 3;
		int32 firstChannel = view == ESnapshotView::AlphaRange ? 3 : 0;

		for (int32 y = 0; y < outSpan.y; y++)
		{
			for (int32 x = 0; x < outSpan.x; x++)
			{
				Texel t = sample(x, y);
				if (!IsShownFinite(t, view))
				{
					result.nonFiniteCount++;
					continue;
				}

				for (int32 c = firstChannel; c < firstChannel + nChannelsShown; c++)
				{
					float v = Channel(t, c);
					if (!hasRange[c])
					{
						minC[c] = maxC[c] = v;
						hasRange[c] = true;
					}
					else
					{
						if (v < minC[c]) minC[c] = v;
						if (v > maxC[c]) maxC[c] = v;
					}
				}
			}
		}

		bool anyRange = false;
		for (int32 c = firstChannel; c < firstChannel + nChannelsShown; c++)
		{
			if (!hasRange[c]) continue;

			if (!anyRange)
			{
				result.minValue = minC[c];
				result.maxValue = maxC[c];
				anyRange = true;
			}
			else
			{
				if (minC[c] < result.minValue) result.minValue = minC[c];
				if (maxC[c] > result.maxValue) result.maxValue = maxC[c];
			}
		}

		RGBAb* out = output;

		for (int32 y = 0; y < outSpan.y; y++)
		{
			for (int32 x = 0; x < outSpan.x; x++)
			{
				Texel t = sample(x, y);

				if (!IsShownFinite(t, view))
				{
					*out++ = NON_FINITE_COLOUR;
					continue;
				}

				switch (view)
				{
				case ESnapshotView::Colour:
					*out++ = RGBAb(ToByte(t.r), ToByte(t.g), ToByte(t.b), 255);
					break;
				case ESnapshotView::Range:
					{
						uint8 grey = ToByte(Ranged(t.r, minC[0], maxC[0]));
						*out++ = RGBAb(grey, grey, grey, 255);
					}
					break;
				case ESnapshotView::AlphaRange:
					{
						uint8 grey = ToByte(Ranged(t.a, minC[3], maxC[3]));
						*out++ = RGBAb(grey, grey, grey, 255);
					}
					break;
				case ESnapshotView::Normal:
					*out++ = RGBAb(ToByte(0.5f * t.r + 0.5f), ToByte(0.5f * t.g + 0.5f), ToByte(0.5f * t.b + 0.5f), 255);
					break;
				case ESnapshotView::HDR:
					*out++ = RGBAb(ToByte(Tonemap(t.r)), ToByte(Tonemap(t.g)), ToByte(Tonemap(t.b)), 255);
					break;
				case ESnapshotView::ChannelRange:
					*out++ = RGBAb(ToByte(Ranged(t.r, minC[0], maxC[0])), ToByte(Ranged(t.g, minC[1], maxC[1])), ToByte(Ranged(t.b, minC[2], maxC[2])), 255);
					break;
				default:
					*out++ = NON_FINITE_COLOUR;
					break;
				}
			}
		}

		return result;
	}

	uint32 Checksum(const RGBAb* pixels, size_t nPixels)
	{
		uint32 hash = 2166136261u;
		const uint8* bytes = reinterpret_cast<const uint8*>(pixels);
		size_t nBytes = nPixels * sizeof(RGBAb);
		for (size_t i = 0; i < nBytes; i++)
		{
			hash ^= bytes[i];
			hash *= 16777619u;
		}
		return hash;
	}
}
