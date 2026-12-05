#include <rococo.mplat.h>
#include <rococo.handles.h>
#include <rococo.maths.h>
#include <rococo.audio.h>

using namespace Rococo;

void Validate(bool x, cstr message) { if (!x) Throw(0, "%s", message); }
#define VALIDATE(x) Validate(x, #x);

void TestHandles()
{
	// HandleTable<int32, 0x0000000FFFFFFFFF, 36> t0("t0", 0, nullptr); -> should throw
	HandleTable<int32, 8> t1("t1", 2);
	auto h0 = t1.CreateNew();
	auto h1 = t1.CreateNew();

	auto hFirst = t1.GetFirstHandle();
	VALIDATE(hFirst == h0);

	auto hNext = t1.GetNextHandle(hFirst);
	VALIDATE(hNext == h1);

	hNext = t1.GetNextHandle(hNext);
	VALIDATE(!hNext);

	t1.Destroy(h0, 0);
}

void TestMaths()
{
	Triangle t
	{
		Vec3 { 0, 1.0f, 0.0f},
		Vec3 { -1.0f, 0.0f, 0.0f},
		Vec3 { 1.0f, 0.0f, 0.0f}
	};

	Vec3 start = { 0, 0.25f, 1.0f };
	Vec3 dir = { 0, 0, -1.0f };

	Collision c = CollideLineAndTriangle(t, start, dir);

	VALIDATE(c.t == 1.0f);

	c = CollideLineAndTriangle(t, Vec3{ 1.0f, 1.0f, 1.0f }, dir);

	VALIDATE(c.contactType == ContactType_None);

	Triangle s
	{
		Vec3 { 13.9650002f, -2.51f, 1.45f},
		Vec3 { 13.9650002f, -2.51f, 1.51f },
		Vec3 { 13.9650002f,  -2.45f, 1.51f },
	};

	Vec3 eye2{ 13.0848932f, -2.31210995f, 1.64999998f };
	Vec3 dir2{ 0.961057663f, -0.199900240f, -0.190809026f };
	c = CollideLineAndTriangle(s, eye2, dir2);
	VALIDATE(c.contactType == ContactType_Face);
	VALIDATE(c.t > 0.91f && c.t < 0.92f);
	VALIDATE(fabsf(c.touchPoint.x - 13.9650002f) < 1.0e-5f);

	// A 45-degree hit on the centre of a 2 m right triangle in z = 0.
	// The old t = (A - P).D was about 1.35 here, not the distance 1.
	Triangle flat
	{
		Vec3 { 0, 0, 0 },
		Vec3 { 2.0f, 0, 0 },
		Vec3 { 0, 2.0f, 0 }
	};
	Vec3 aim{ 0.5f, 0.5f, 0 };
	Vec3 dir45 = Normalize(Vec3{ 0, -1.0f, -1.0f });
	Vec3 eye45 = aim - dir45;
	c = CollideLineAndTriangle(flat, eye45, dir45);
	VALIDATE(c.contactType == ContactType_Face);
	VALIDATE(fabsf(c.t - 1.0f) < 1.0e-5f);
	VALIDATE(fabsf(c.touchPoint.x - 0.5f) < 1.0e-5f);
	VALIDATE(fabsf(c.touchPoint.y - 0.5f) < 1.0e-5f);
	VALIDATE(fabsf(c.touchPoint.z) < 1.0e-5f);

	c = CollideLineAndTriangle(flat, eye45, -1.0f * dir45);
	VALIDATE(c.t < 0);
}

void PerformSanityTests()
{
	/*
	Rococo::Audio::IAudioDecoder* decoder = Audio::CreateAudioDecoder_MP3_to_Stereo_16bit_int(4410);
	decoder->StreamInputFile(LR"(C:\work\rococo\content\music\intro.mp3)");
	decoder->Free();
	*/

	TestHandles();
	TestMaths();
}
