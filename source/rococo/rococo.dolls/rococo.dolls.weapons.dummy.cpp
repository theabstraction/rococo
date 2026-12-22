// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The attack dummy of the Weapons mode: a wooden pell on a round foot, with legs, a tapering trunk, shoulders, arms, a neck and a head, standing in front of her along +x and facing her.
// Its vulnerable spots are measured from its dimensions in its own space and given in world space each frame, so her eyes and the AI's attacks follow it as it bobs and turns.
// The mesh is built by the stage with the rod tesselator; this file knows only where the dummy is and where its spots are
#include <rococo.dolls.weapons.h>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Dolls::Weapons;
using namespace Rococo::Dolls;

namespace
{
	constexpr float FULL_TURN = 6.28318531f;
	constexpr float MOTION_EASE_RATE = 2.0f; // Per second: the bob and turn ease in when it starts moving and out when it stops

	class AttackDummy final : public IAttackDummy
	{
		DummySettings settings;
		float distance = 2.6f;
		bool isMoving = false;
		float clock = 0;
		float motion = 0;     // 0 still, 1 moving fully
		Matrix4x4 frame = Matrix4x4::Identity();

		enum { SPOT_COUNT = (int32)Combat::EVulnerableSpot::Count };
		Combat::VulnerableSpot localSpots[SPOT_COUNT];

		void MeasureSpots()
		{
			auto& s = settings;
			float neckBase = s.shoulderHeight;
			float headCentre = neckBase + s.neckLength + s.headRadius;
			float halfShoulders = 0.5f * s.shoulderWidth;
			auto set = [this](Combat::EVulnerableSpot spot, cr_vec3 at, float radius, float weight)
			{
				auto& v = localSpots[(int32)spot];
				v.spot = spot;
				v.worldPosition = at;
				v.radius = radius;
				v.weight = weight;
			};
			using E = Combat::EVulnerableSpot;
			set(E::Head, Vec3{ 0.9f * s.headRadius, 0, headCentre }, 0.6f * s.headRadius, 1.0f);
			set(E::Throat, Vec3{ 0.9f * s.neckRadius, 0, neckBase + 0.5f * s.neckLength }, 0.035f, 0.7f);
			set(E::Chest, Vec3{ 0.9f * s.chestRadius, 0, s.shoulderHeight - 0.17f }, 0.09f, 1.5f);
			set(E::LeftShoulder, Vec3{ 0.3f * s.chestRadius, halfShoulders, s.shoulderHeight }, 0.06f, 0.8f);
			set(E::RightShoulder, Vec3{ 0.3f * s.chestRadius, -halfShoulders, s.shoulderHeight }, 0.06f, 0.8f);
			set(E::Abdomen, Vec3{ 0.95f * s.waistRadius, 0, s.hipHeight + 0.2f }, 0.08f, 1.2f);
			set(E::Groin, Vec3{ 0.7f * s.waistRadius, 0, s.hipHeight - 0.03f }, 0.05f, 0.5f);
			set(E::LeftLeg, Vec3{ s.legRadius, s.legSpread, 0.55f * s.hipHeight }, s.legRadius, 0.7f);
			set(E::RightLeg, Vec3{ s.legRadius, -s.legSpread, 0.55f * s.hipHeight }, s.legRadius, 0.7f);
		}

		void UpdateFrame()
		{
			float bob = motion * settings.bobHeight * sinf(FULL_TURN * settings.bobRate * clock);
			float turn = motion * settings.turnAmplitude.degrees * sinf(FULL_TURN * settings.turnRate * clock);
			// Its +x faces her: turned half round from the world's +x, and then by its turn
			frame = Maths::GetHeadingMatrix(Vec3{ 1, 0, 0 }, Degrees{ 180.0f + turn }, Vec3{ distance, 0, bob });
		}

	public:
		AttackDummy(const DummySettings& _settings) : settings(_settings)
		{
			distance = clamp(settings.distance, settings.minDistance, max(settings.minDistance, settings.maxDistance));
			isMoving = settings.isMoving;
			MeasureSpots();
			Reset();
		}

		void Free() override
		{
			delete this;
		}

		void Reset() override
		{
			clock = 0;
			motion = isMoving ? 1.0f : 0.0f;
			UpdateFrame();
		}

		void SetDistance(float metres) override
		{
			distance = clamp(metres, settings.minDistance, max(settings.minDistance, settings.maxDistance));
			UpdateFrame();
		}

		float Distance() const override
		{
			return distance;
		}

		void SetMoving(bool moving) override
		{
			isMoving = moving;
		}

		bool IsMoving() const override
		{
			return isMoving;
		}

		void Advance(float dt) override
		{
			float step = max(0.0f, dt);
			motion = Maths::Smoothing::EaseTowards(motion, isMoving ? 1.0f : 0.0f, MOTION_EASE_RATE, step);
			if (motion > 0) clock += step; // Still, it keeps the phase it stopped in, so it eases out and back in where it was
			UpdateFrame();
		}

		Matrix4x4 DummyToWorld() const override
		{
			return frame;
		}

		int32 SpotCount() const override
		{
			return SPOT_COUNT;
		}

		bool TryGetLocalSpot(Combat::TargetSpotIndex index, OUT Combat::VulnerableSpot& spot) const override
		{
			if (index.value < 0 || index.value >= SPOT_COUNT) return false;
			spot = localSpots[index.value];
			return true;
		}

		bool TryGetSpot(Combat::TargetSpotIndex index, OUT Combat::VulnerableSpot& spot) const override
		{
			if (!TryGetLocalSpot(index, OUT spot)) return false;
			spot.worldPosition = TransformPosition(frame, spot.worldPosition);
			return true;
		}
	};
}

namespace Rococo::Dolls::Weapons
{
	IAttackDummy* CreateAttackDummy(const DummySettings& settings)
	{
		return new AttackDummy(settings);
	}
}
