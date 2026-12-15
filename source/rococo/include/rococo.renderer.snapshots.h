// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

#include <rococo.types.h>
#include <rococo.graphics.types.h>

// Snapshots of render targets, for debuggers. A snapshot copies what the last frame left in a G-buffer, post process, shadow or other render target, decodes it on the CPU
// into an 8 bit colour image and makes that image a volatile bitmap, which StretchBitmap draws. Nothing is read back unless a snapshot is asked for, and no shader is involved
namespace Rococo::Graphics
{
	// The layout of the texels of a render target, as the snapshot decoder reads them
	enum class ESnapshotTexelFormat : int32
	{
		Unknown = 0,
		RGBA8_UNorm,		// 4 bytes, r first
		BGRA8_UNorm,		// 4 bytes, b first
		R8_UNorm,			// 1 byte
		R16_Float,			// one 16 bit float
		R32_Float,			// one 32 bit float, which is also the layout of a D32 depth buffer
		RGBA16_Float,		// four 16 bit floats
		RGBA16_SNorm,		// four signed 16 bit integers, -32767 to 32767 for -1 to 1
		RGBA32_Float,		// four 32 bit floats
		D24_UNorm_S8_UInt,	// a 24 bit depth in the low bits of a 32 bit word, and an 8 bit stencil in the high bits
		RG32_Float			// two 32 bit floats. The G-buffer depth target: x the linear depth, y the occlusion of the material's ORM map
	};

	// How a snapshot maps texels to the colours it shows. Texels that are not finite show as magenta in every view
	enum class ESnapshotView : int32
	{
		Auto = 0,		// The view that suits the format and the name of the target, see Snapshots::ChooseView
		Colour,			// rgb as stored, clamped to 0..1
		Range,			// The first channel in grey, scaled so that the least finite value is black and the greatest is white. For depth
		Normal,			// xyz from -1..1 to 0..1. For normals
		HDR,			// rgb tonemapped by x / (1 + x), then gamma corrected. For lighting and bloom
		AlphaRange,		// The fourth channel in grey, ranged as Range. For the visibility of the ambient occlusion targets
		ChannelRange,	// Each of rgb ranged independently. For world positions
		Count
	};

	// A render or depth target that a snapshot can be taken of
	struct SnapshotTargetInfo
	{
		// The name the renderer gave the target, such as G.NormalBuffer or ShadowBuffer. Valid until the next call to the snapshot interface
		cstr name = nullptr;
		Vec2i span{ 0,0 };
		ESnapshotTexelFormat format = ESnapshotTexelFormat::Unknown;
		ESnapshotView defaultView = ESnapshotView::Colour;
	};

	struct SnapshotResult
	{
		// The image, for StretchBitmap. The next snapshot of the same target replaces it
		ID_VOLATILE_BITMAP bitmap;

		// The span of the image, which fits the span asked for and keeps the aspect ratio of the target
		Vec2i span{ 0,0 };

		// The span of the target when it was copied
		Vec2i sourceSpan{ 0,0 };

		ESnapshotTexelFormat format = ESnapshotTexelFormat::Unknown;

		// The view used, never Auto
		ESnapshotView view = ESnapshotView::Colour;

		// The least and greatest finite values of the channels shown, before they were mapped to colours
		float minValue = 0;
		float maxValue = 0;

		// The number of texels sampled that were not finite
		int32 nonFiniteCount = 0;

		// A hash of the pixels of the image, so that self-tests can tell whether two snapshots differ
		uint32 checksum = 0;
	};

	ROCOCO_INTERFACE IRenderTargetSnapshots
	{
		// Refreshes the list of targets, in name order, and returns its length. Targets that have not been sized yet, and so have no texels, are left out
		[[nodiscard]] virtual int32 TargetCount() = 0;

		// Gets the target at the index in the list made by the last call to TargetCount. Returns false if the index is out of range
		[[nodiscard]] virtual bool TryGetTarget(int32 index, OUT SnapshotTargetInfo& info) = 0;

		// Copies what the last frame left in the named target, decodes it with the given view into an image that fits maxSpan and makes the image a volatile bitmap.
		// Call it outside of rendering, such as from a frame update or a key handler. Throws if no target has the name, its format cannot be decoded or maxSpan is not positive
		virtual SnapshotResult TakeSnapshot(cstr targetName, ESnapshotView view, Vec2i maxSpan) = 0;
	};

	namespace Snapshots
	{
		// The texels of a target, as mapped for reading. Rows are rowPitch bytes apart
		struct SnapshotSource
		{
			const uint8* texels = nullptr;
			size_t rowPitch = 0;
			Vec2i span{ 0,0 };
			ESnapshotTexelFormat format = ESnapshotTexelFormat::Unknown;
		};

		struct DecodeResult
		{
			ESnapshotView view = ESnapshotView::Colour;
			float minValue = 0;
			float maxValue = 0;
			int32 nonFiniteCount = 0;
		};

		// Converts an IEEE 754 half precision float to a float
		[[nodiscard]] float HalfToFloat(uint16 h);

		// The bytes per texel of the format, or 0 for Unknown
		[[nodiscard]] int32 BytesPerTexel(ESnapshotTexelFormat format);

		// The view that suits the format: Colour for 8 bit colour, Range for single channels, Normal for signed 16 bit, HDR for 16 bit floats, ChannelRange for 32 bit floats.
		// A 16 bit float target whose name contains AmbientOcclusion gets AlphaRange, as the AO passes keep the visibility in the fourth channel
		[[nodiscard]] ESnapshotView ChooseView(ESnapshotTexelFormat format, cstr targetName);

		// The largest span that fits maxSpan and has the aspect ratio of source, but no larger than source, and at least 1 x 1. Throws if a span is not positive
		[[nodiscard]] Vec2i FitSpan(Vec2i source, Vec2i maxSpan);

		[[nodiscard]] cstr ToString(ESnapshotView view);
		[[nodiscard]] cstr ToString(ESnapshotTexelFormat format);

		// Decodes the source into outSpan.x * outSpan.y pixels, a row at a time, sampling the nearest texel. Auto picks the view with ChooseView(format, targetName).
		// Throws if the format is Unknown, a span is not positive, or the source has no texels or too small a pitch
		DecodeResult Decode(const SnapshotSource& source, ESnapshotView view, cstr targetName, RGBAb* output, Vec2i outSpan);

		// The FNV-1a hash of the pixels
		[[nodiscard]] uint32 Checksum(const RGBAb* pixels, size_t nPixels);
	}
}
