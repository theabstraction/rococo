// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The render target snapshots of the null renderer. It has no GPU targets, so it offers test pattern targets, one for each kind of view, whose texels it makes itself.
// Their snapshots go through the same decoder as the DX11 renderer's, so headless self-tests can check the decoder and what a debugger does with the results
#include "null.renderer.internal.h"
#include <rococo.renderer.snapshots.h>
#include <rococo.strings.h>
#include <vector>
#include <string.h>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Graphics;
using namespace Rococo::Graphics::NullRenderer;
using namespace Rococo::Strings;

namespace
{
	struct TestPattern
	{
		cstr name;
		ESnapshotTexelFormat format;
		std::vector<uint8> texels;
	};

	struct NullSnapshots final : IRenderTargetSnapshotsSupervisor
	{
		NullRendererContext& context;
		INullTextureManagerSupervisor& textures;
		TestPattern patterns[4];
		std::vector<RGBAb> pixels;

		NullSnapshots(NullRendererContext& _context, INullTextureManagerSupervisor& _textures) : context(_context), textures(_textures)
		{
			patterns[0].name = "Null.TestPattern.Colour";
			patterns[0].format = ESnapshotTexelFormat::RGBA8_UNorm;
			patterns[1].name = "Null.TestPattern.Depth";
			patterns[1].format = ESnapshotTexelFormat::R32_Float;
			patterns[2].name = "Null.TestPattern.Normal";
			patterns[2].format = ESnapshotTexelFormat::RGBA16_SNorm;
			patterns[3].name = "Null.TestPattern.Position";
			patterns[3].format = ESnapshotTexelFormat::RGBA32_Float;

			for (auto& p : patterns)
			{
				p.texels.resize((size_t)Snapshots::BytesPerTexel(p.format) * TEST_PATTERN_SPAN.x * TEST_PATTERN_SPAN.y);
			}

			for (int32 y = 0; y < TEST_PATTERN_SPAN.y; y++)
			{
				for (int32 x = 0; x < TEST_PATTERN_SPAN.x; x++)
				{
					size_t i = (size_t)(x + y * TEST_PATTERN_SPAN.x);
					float u = (float)x / (float)(TEST_PATTERN_SPAN.x - 1);
					float v = (float)y / (float)(TEST_PATTERN_SPAN.y - 1);

					uint8* colour = patterns[0].texels.data() + 4 * i;
					colour[0] = (uint8)(255.0f * u);
					colour[1] = (uint8)(255.0f * v);
					colour[2] = 128;
					colour[3] = 255;

					// The depth runs from 1 to 1 + width + height, and the first texel is not a number, which every view shows in magenta
					float depth = (x == 0 && y == 0) ? nanf("") : 1.0f + (float)(x + y);
					memcpy(patterns[1].texels.data() + 4 * i, &depth, 4);

					float nx = 2.0f * u - 1.0f;
					float ny = 2.0f * v - 1.0f;
					float nz2 = 1.0f - 0.5f * (nx * nx + ny * ny);
					float nz = sqrtf(nz2 > 0 ? nz2 : 0);
					int16 normal[4] = { (int16)(nx * 0.7f * 32767.0f), (int16)(ny * 0.7f * 32767.0f), (int16)(nz * 32767.0f), 32767 };
					memcpy(patterns[2].texels.data() + 8 * i, normal, 8);

					float position[4] = { 10.0f * u - 5.0f, 2.0f, 20.0f * v, 1.0f };
					memcpy(patterns[3].texels.data() + 16 * i, position, 16);
				}
			}
		}

		void Free() override
		{
			delete this;
		}

		int32 TargetCount() override
		{
			return 4;
		}

		bool TryGetTarget(int32 index, OUT SnapshotTargetInfo& info) override
		{
			if (index < 0 || index >= 4)
			{
				return false;
			}

			auto& p = patterns[index];
			info.name = p.name;
			info.span = TEST_PATTERN_SPAN;
			info.format = p.format;
			info.defaultView = Snapshots::ChooseView(p.format, p.name);
			return true;
		}

		SnapshotResult TakeSnapshot(cstr targetName, ESnapshotView view, Vec2i maxSpan) override
		{
			if (targetName == nullptr || *targetName == 0)
			{
				Throw(0, "%s: blank target name", __ROCOCO_FUNCTION__);
			}

			for (auto& p : patterns)
			{
				if (Eq(p.name, targetName))
				{
					Vec2i outSpan = Snapshots::FitSpan(TEST_PATTERN_SPAN, maxSpan);
					pixels.resize((size_t)outSpan.x * (size_t)outSpan.y);

					Snapshots::SnapshotSource source;
					source.texels = p.texels.data();
					source.rowPitch = (size_t)Snapshots::BytesPerTexel(p.format) * TEST_PATTERN_SPAN.x;
					source.span = TEST_PATTERN_SPAN;
					source.format = p.format;

					auto decoded = Snapshots::Decode(source, view, targetName, pixels.data(), outSpan);

					char bitmapName[128];
					SafeFormat(bitmapName, "#snapshot/%s", targetName);

					SnapshotResult result;
					result.bitmap = textures.SetVolatileBitmapPixels(bitmapName, outSpan);
					result.span = outSpan;
					result.sourceSpan = TEST_PATTERN_SPAN;
					result.format = p.format;
					result.view = decoded.view;
					result.minValue = decoded.minValue;
					result.maxValue = decoded.maxValue;
					result.nonFiniteCount = decoded.nonFiniteCount;
					result.checksum = Snapshots::Checksum(pixels.data(), pixels.size());

					context.log.Log("snapshot of %s: %d x %d, %s view, range %g to %g", targetName, outSpan.x, outSpan.y, Snapshots::ToString(result.view), result.minValue, result.maxValue);
					return result;
				}
			}

			Throw(0, "%s: there is no render target named %s", __ROCOCO_FUNCTION__, targetName);
		}
	};
}

namespace Rococo::Graphics::NullRenderer
{
	IRenderTargetSnapshotsSupervisor* CreateNullSnapshots(NullRendererContext& context, INullTextureManagerSupervisor& textures)
	{
		return new NullSnapshots(context, textures);
	}
}
