// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Neck skin colour: the average of 10 raw albedo texels on the neck of the face colour map, used as the default mesh bodysuit colour.

#include "animatrix.impl.h"
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.strings.h>
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable: 4244 4505)
#endif
#define BCDEC_IMPLEMENTATION
#define BCDEC_STATIC
#include "bcdec.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif
#include <math.h>
#include <vector>

namespace Rococo::Animatrix
{
using namespace Rococo::Strings;

struct NeckTextureBytes : IO::IBinaryFileLoader
{
	std::vector<uint8> bytes;
	uint8* LockWriter(size_t length) override
	{
		bytes.resize(length);
		return bytes.empty() ? nullptr : bytes.data();
	}
	void Unlock() override {}
};

static uint32 ReadU32LE(const uint8* p)
{
	return (uint32)p[0] | ((uint32)p[1] << 8) | ((uint32)p[2] << 16) | ((uint32)p[3] << 24);
}

static float SrgbByteToLinear(uint8 c)
{
	float s = c / 255.0f;
	return s <= 0.04045f ? s / 12.92f : powf((s + 0.055f) / 1.055f, 2.4f);
}

static uint8 LinearToSrgbByte(float c)
{
	c = clamp(c, 0.0f, 1.0f);
	float s = c <= 0.0031308f ? 12.92f * c : 1.055f * powf(c, 1.0f / 2.4f) - 0.055f;
	return (uint8)clamp((int32)(s * 255.0f + 0.5f), 0, 255);
}

// Average of 10 raw albedo texels on the neck skin of the face colour map, above the grey underwear bands.
bool TrySampleNeckSkinColour(Platform& platform, cstr pingPath, OUT RGBAb& colour)
{
	colour = RGBAb{ 26, 26, 30, 255 };
	if (!pingPath || !pingPath[0]) return false;
	NeckTextureBytes loader;
	try
	{
		WideFilePath sysPath;
		platform.os.installation.ConvertPingPathToSysPath(pingPath, OUT sysPath);
		IO::LoadBinaryFile(loader, sysPath, 64 * 1024 * 1024);
	}
	catch (IException&)
	{
		return false;
	}
	const std::vector<uint8>& d = loader.bytes;
	if (d.size() < 128 || d[0] != 'D' || d[1] != 'D' || d[2] != 'S' || d[3] != ' ') return false;
	uint32 height = ReadU32LE(d.data() + 12);
	uint32 width = ReadU32LE(d.data() + 16);
	if (width < 4 || height < 4 || width > 8192 || height > 8192) return false;
	uint32 fourcc = ReadU32LE(d.data() + 84);
	uint32 dxgi = 0;
	size_t dataOffset = 128;
	bool srgb = false;
	enum class ETexelFormat { Unknown, BC1, BC3, BC7, RGBA8, BGRA8 };
	ETexelFormat format = ETexelFormat::Unknown;
	if (fourcc == 0x30315844) // "DX10"
	{
		if (d.size() < 148) return false;
		dxgi = ReadU32LE(d.data() + 128);
		dataOffset = 148;
		if (dxgi == 71 || dxgi == 72) format = ETexelFormat::BC1;
		else if (dxgi == 77 || dxgi == 78) format = ETexelFormat::BC3;
		else if (dxgi == 98 || dxgi == 99) format = ETexelFormat::BC7;
		else if (dxgi == 28 || dxgi == 29) format = ETexelFormat::RGBA8;
		else if (dxgi == 87 || dxgi == 91) format = ETexelFormat::BGRA8;
		srgb = dxgi == 72 || dxgi == 78 || dxgi == 99 || dxgi == 29 || dxgi == 91;
	}
	else if (fourcc == 0x31545844) format = ETexelFormat::BC1; // DXT1
	else if (fourcc == 0x35545844) format = ETexelFormat::BC3; // DXT5
	if (format == ETexelFormat::Unknown) return false;

	constexpr float NECK_U[5] = { 0.30f, 0.40f, 0.50f, 0.60f, 0.70f }; // Across the neck skin of the face colour map
	constexpr float NECK_V[2] = { 0.875f, 0.895f }; // Below the jaw and above the grey underwear bands at the bottom of Head.dds
	float sumR = 0, sumG = 0, sumB = 0;
	int32 samples = 0;
	uint32 blocksX = (width + 3) / 4;
	for (int32 iv = 0; iv < 2; iv++)
	{
		for (int32 iu = 0; iu < 5; iu++)
		{
			uint32 x = (uint32)clamp((int32)(NECK_U[iu] * width), 0, (int32)width - 1);
			uint32 y = (uint32)clamp((int32)(NECK_V[iv] * height), 0, (int32)height - 1);
			uint8 rgb[3] = { 0, 0, 0 };
			if (format == ETexelFormat::RGBA8 || format == ETexelFormat::BGRA8)
			{
				size_t at = dataOffset + ((size_t)y * width + x) * 4;
				if (at + 4 > d.size()) return false;
				if (format == ETexelFormat::BGRA8)
				{
					rgb[0] = d[at + 2]; rgb[1] = d[at + 1]; rgb[2] = d[at + 0];
				}
				else
				{
					rgb[0] = d[at + 0]; rgb[1] = d[at + 1]; rgb[2] = d[at + 2];
				}
			}
			else
			{
				uint32 blockBytes = format == ETexelFormat::BC1 ? 8u : 16u;
				size_t at = dataOffset + ((size_t)(y / 4) * blocksX + (x / 4)) * blockBytes;
				if (at + blockBytes > d.size()) return false;
				uint8 block[4 * 4 * 4] = { 0 };
				if (format == ETexelFormat::BC7) bcdec_bc7(d.data() + at, block, 16);
				else if (format == ETexelFormat::BC3) bcdec_bc3(d.data() + at, block, 16);
				else bcdec_bc1(d.data() + at, block, 16);
				const uint8* p = block + ((y % 4) * 4 + (x % 4)) * 4;
				rgb[0] = p[0]; rgb[1] = p[1]; rgb[2] = p[2];
			}
			if (srgb)
			{
				sumR += SrgbByteToLinear(rgb[0]);
				sumG += SrgbByteToLinear(rgb[1]);
				sumB += SrgbByteToLinear(rgb[2]);
			}
			else
			{
				sumR += rgb[0] / 255.0f;
				sumG += rgb[1] / 255.0f;
				sumB += rgb[2] / 255.0f;
			}
			samples++;
		}
	}
	if (samples != 10) return false;
	if (srgb)
	{
		colour = RGBAb{ LinearToSrgbByte(sumR / 10.0f), LinearToSrgbByte(sumG / 10.0f), LinearToSrgbByte(sumB / 10.0f), 255 };
	}
	else
	{
		colour = RGBAb{ (uint8)clamp((int32)(sumR / 10.0f * 255.0f + 0.5f), 0, 255), (uint8)clamp((int32)(sumG / 10.0f * 255.0f + 0.5f), 0, 255), (uint8)clamp((int32)(sumB / 10.0f * 255.0f + 0.5f), 0, 255), 255 };
	}
	return true;
}

cstr NeckColourTexture(const AnimatrixConfig& config)
{
	cstr face = config.doll.face.c_str();
	cstr body = config.doll.body.c_str();
	cstr bodyColour = nullptr;
	for (int32 i = 0; i < config.doll.sectionCount; i++)
	{
		const SectionSettings& s = config.doll.sections[i];
		if (s.index != 0 || s.colour.length() == 0) continue;
		if (face && face[0] && EqI(s.subModel.c_str(), face)) return s.colour.c_str();
		if (body && EqI(s.subModel.c_str(), body) && !bodyColour) bodyColour = s.colour.c_str();
	}
	return bodyColour;
}
}
