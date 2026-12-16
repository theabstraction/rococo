// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The self-tests of the weapons of the Weapons mode, apart from the app: the weapons file parses, what it does not know is an error, the weapons have their lengths, and the solver keeps the weapon above the floor.
// Only the fundamentals are tested, through the functions of animatrix.h, so the internals can change. No pose or angle is asserted. They run in well under a second
#include "animatrix.h"
#include <rococo.strings.h>
#include <math.h>
#include <stdarg.h>
#include <string.h> // strstr

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Animatrix;

namespace
{
	cstr const TEST_WEAPONS =
		"(Weapon (Name OneHandSword) (Material Steel) (Length 1.0668) (Radius 0.012) (TipRadius 0.003) (CrossAlong 0.15) (CrossLength 0.2) (CrossRadius 0.008) (PommelRadius 0.02) (HandleLength 0.15) (RightGrip 0.08))\n"
		"(Weapon (Name Staff) (Material Wood) (Length 1.6764) (Radius 0.016) (LeftGrip 0.5) (RightGrip 1.1))\n"
		"(Weapon (Name TwoHandSword) (Material Steel) (Length 1.524) (Radius 0.013) (TipRadius 0.003) (CrossAlong 0.28) (CrossLength 0.3048) (CrossRadius 0.01) (PommelRadius 0.025) (HandleLength 0.28) (LeftGrip 0.07) (RightGrip 0.22))\n"
		"(Stance (#Vec3 LeadFoot 0.22 0.15 0) (#Vec3 RearFoot -0.24 -0.17 0) (Crouch 0.06))\n"
		"(Guard (Name Low) (#List Weapons TwoHandSword Staff) (#Vec3 Hold 0.3 0 0.9) (#Vec3 Point 1 0 -0.6))\n"
		"(Guard (Name High) (#List Weapons TwoHandSword) (#Vec3 Hold 0.1 -0.1 1.5) (#Vec3 Point -0.3 0 1))\n"
		"(Swing (Name Down) (#List Weapons TwoHandSword) (From High) (To Low) (Duration 0.5) :\n"
		"  (Key (Time 0.1) (Phase WindUp) (#Vec3 Hold 0.05 -0.1 1.6) (#Vec3 Point -0.5 0 0.8))\n"
		"  (Key (Time 0.3) (Phase Strike) (#Vec3 Hold 0.45 0 1.1) (#Vec3 Point 1 0 -0.2))\n"
		")\n"
		"(Arena (Clearance 0.02) (SolverIterations 8))\n";

	struct WeaponTests
	{
		int32 checks = 0;
		int32 failures = 0;

		void Check(bool isOk, cstr format, ...)
		{
			char text[512];
			va_list args;
			va_start(args, format);
			SafeVFormat(text, sizeof text, format, args);
			va_end(args);

			checks++;
			if (!isOk) failures++;
			SelfTestPrintf("  %s: %s\n", isOk ? "ok" : "FAILED", text);
		}

		bool Throws(cstr text, HString& message)
		{
			try
			{
				WeaponsSettings ws;
				ParseWeaponsFile("selftest.weapons", text, ws);
				return false;
			}
			catch (IException& ex)
			{
				message = ex.Message();
				return true;
			}
		}

		void TestParse(WeaponsSettings& ws)
		{
			try
			{
				ParseWeaponsFile("selftest.weapons", TEST_WEAPONS, ws);
				Check(ws.weaponCount == 3 && ws.guardCount == 2 && ws.swingCount == 1, "the weapons text parses: %d weapons, %d guards, %d swings", ws.weaponCount, ws.guardCount, ws.swingCount);
				Check(ws.swingCount == 1 && ws.swings[0].keyCount == 2, "the swing has its two keys");
			}
			catch (IException& ex)
			{
				Check(false, "the weapons text parses: %s", ex.Message());
			}

			HString message;
			bool isThrown = Throws("(Spear (Name Pike))", message);
			Check(isThrown && strstr(message.c_str(), "Spear") != nullptr, "an unknown directive is an error that names it: %s", message.c_str());

			isThrown = Throws("(Weapon (Name A) (Length 1) (Radius 0.01) (RightGrip 0.1) (Colour Red))", message);
			Check(isThrown && strstr(message.c_str(), "Colour") != nullptr, "an unknown attribute is an error that names it: %s", message.c_str());

			isThrown = Throws("(Guard (Name G) (#List Weapons Halberd) (#Vec3 Hold 0 0 1) (#Vec3 Point 1 0 0))", message);
			Check(isThrown, "a guard for an unknown weapon is an error: %s", message.c_str());
		}

		void TestGeometry(const WeaponsSettings& ws)
		{
			const float expected[3] = { 1.0668f, 1.6764f, 1.524f };
			for (int32 i = 0; i < ws.weaponCount && i < 3; i++)
			{
				auto& w = ws.weapons[i];
				WeaponSegment segments[3];
				int32 n = GetWeaponSegments(w, Matrix4x4::Identity(), segments, 3);
				float length = n > 0 ? Length(segments[0].b - segments[0].a) : 0;
				Check(fabsf(length - expected[i]) < 0.001f, "%s is %.4f m long", w.name.c_str(), length);
			}

			int32 sword = FindWeapon(ws, "TwoHandSword");
			if (sword >= 0)
			{
				WeaponSegment segments[3];
				int32 n = GetWeaponSegments(ws.weapons[sword], Matrix4x4::Identity(), segments, 3);
				bool hasCross = false;
				bool hasPommel = false;
				for (int32 i = 0; i < n; i++)
				{
					if (segments[i].part == EWeaponPart::Cross)
					{
						hasCross = fabsf(Length(segments[i].b - segments[i].a) - 0.3048f) < 0.001f;
					}
					if (segments[i].part == EWeaponPart::Pommel) hasPommel = segments[i].radius > 0;
				}
				Check(hasCross && hasPommel, "the two handed sword has a 0.3048 m crosspiece and a pommel");
			}
		}

		void TestSolver(const WeaponsSettings& ws)
		{
			int32 sword = FindWeapon(ws, "TwoHandSword");
			if (sword < 0) return;
			auto& w = ws.weapons[sword];

			// A torso in the way, and a weapon thrust down through the floor in front of her
			BodyCapsule torso;
			torso.a = Vec3{ 0, 0, 0.95f };
			torso.b = Vec3{ 0, 0, 1.35f };
			torso.radius = 0.15f;
			torso.part = EBodyPart::Torso;

			WeaponPose pose;
			bool isPosed = TryMakeWeaponPose(Vec3{ 0.35f, 0, 0.6f }, Vec3{ 0.6f, 0, -1 }, Vec3{ 0, 1, 0 }, pose);
			Matrix4x4 frame = WeaponPoseMatrix(pose);
			WeaponContact contacts[8];
			auto result = ResolveWeaponCollisions(w, frame, &torso, 1, 0.0f, ws.arena, contacts, 8);
			float lowest = WeaponLowestPoint(w, frame);
			Check(isPosed && result.firstDepth > 0 && lowest > -0.01f, "the solver lifts a weapon thrust into the floor out of it: %.3f m deep before, lowest point %.3f m after", result.firstDepth, lowest);

			// A swing, sampled at its start, middle and end, stays above the floor once solved
			if (ws.swingCount > 0)
			{
				auto& swing = ws.swings[0];
				WeaponPose guard;
				WeaponPose to;
				bool hasGuard = TryMakeWeaponPose(Vec3{ 0.1f, -0.1f, 1.5f }, Vec3{ -0.3f, 0, 1 }, Vec3{ 0, 1, 0 }, guard);
				bool hasTo = TryMakeWeaponPose(Vec3{ 0.3f, 0, 0.9f }, Vec3{ 1, 0, -0.6f }, Vec3{ 0, 1, 0 }, to);
				float total = SwingTotalSeconds(swing, false);
				float times[3] = { 0, 0.5f * total, total };
				float worst = 1.0e30f;
				for (float t : times)
				{
					SwingSample sample;
					SampleSwing(swing, guard, nullptr, hasTo ? &to : nullptr, 0.06f, t, sample);
					Matrix4x4 m = WeaponPoseMatrix(sample.pose);
					auto solved = ResolveWeaponCollisions(w, m, &torso, 1, 0.0f, ws.arena, contacts, 8);
					(void)solved;
					worst = min(worst, WeaponLowestPoint(w, m));
				}
				Check(hasGuard && worst > -0.01f, "a swing stays above the floor at its start, middle and end: lowest %.3f m", worst);
			}
		}
	};
}

namespace Rococo::Animatrix
{
	int32 RunWeaponSelfTests(int32& checks)
	{
		SelfTestPrintf("Weapons:\n");
		WeaponTests tests;
		WeaponsSettings ws;
		tests.TestParse(ws);
		tests.TestGeometry(ws);
		tests.TestSolver(ws);
		checks += tests.checks;
		return tests.failures;
	}
}
