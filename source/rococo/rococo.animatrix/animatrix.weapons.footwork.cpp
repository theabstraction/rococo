// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The AI mode of the Weapons mode: the boxer's footwork, a system of its own, and the fighter that picks her moves.
// Footwork: two sets, planted (feet flat, a wider braced base, knees flexed) and arched (heels up on the balls of the feet, bouncing), blended over a short time when she changes.
// The step-drags of an advance move the lead foot first and drag the rear after it; a retreat moves the rear foot first. Her body travels smoothly over the whole step.
// A bob dips her from the knees and hips and pitches her spine forward; a weave slips her under and out to one side in a U, rolling her spine into it.
// The fighter is a random scheduler, seeded from the weapons file so a run repeats: at random intervals it picks a move by its weight, never one that cannot start.
// Nothing here knows a bone or a doll: the stage turns the pose into ankle targets, her model and her spine
#include "animatrix.h"
#include <rococo.random.h>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Animatrix;

namespace
{
	constexpr float HALF_TURN = 3.14159265f;

	// 0 at the ends of the move, 1 in the middle
	float Hump(float t)
	{
		return sinf(HALF_TURN * clamp(t, 0.0f, 1.0f));
	}

	class BoxerFootwork final : public IBoxerFootwork
	{
		FootworkSettings settings;
		EFootworkSet set = EFootworkSet::Planted;
		float arched = 0;
		float travel = 0;        // Where her body is at rest between moves
		float leadAt = 0;        // Where each foot is at rest between moves
		float rearAt = 0;
		float bounceClock = 0;

		EFighterMove move = EFighterMove::Hold;
		float moveClock = 0;
		float moveSeconds = 0;
		float stepLength = 0;    // Signed: forward positive

	public:
		BoxerFootwork(const FootworkSettings& _settings) : settings(_settings)
		{
		}

		void Free() override
		{
			delete this;
		}

		void Reset(EFootworkSet newSet) override
		{
			set = newSet;
			arched = set == EFootworkSet::Arched ? 1.0f : 0.0f;
			travel = leadAt = rearAt = 0;
			bounceClock = 0;
			move = EFighterMove::Hold;
			moveClock = moveSeconds = stepLength = 0;
		}

		void SetFootwork(EFootworkSet newSet) override
		{
			set = newSet;
		}

		EFootworkSet Footwork() const override
		{
			return set;
		}

		bool IsBusy() const override
		{
			return move != EFighterMove::Hold;
		}

		float Travel() const override
		{
			return travel;
		}

		float ByArch(float planted, float archedValue) const
		{
			return planted + (archedValue - planted) * arched;
		}

		bool TryStart(EFighterMove newMove) override
		{
			if (IsBusy()) return false;
			switch (newMove)
			{
			case EFighterMove::Advance:
			case EFighterMove::Retreat:
				{
					float length = ByArch(settings.plantedStep, settings.archedStep);
					float limit = max(0.0f, settings.maxTravel);
					float to = travel + (newMove == EFighterMove::Advance ? length : -length);
					to = clamp(to, -limit, limit);
					stepLength = to - travel;
					if (fabsf(stepLength) < 0.01f) return false;
					moveSeconds = max(0.05f, ByArch(settings.plantedStepSeconds, settings.archedStepSeconds));
				}
				break;
			case EFighterMove::Bob:
				moveSeconds = max(0.05f, settings.bobSeconds);
				break;
			case EFighterMove::WeaveLeft:
			case EFighterMove::WeaveRight:
				moveSeconds = max(0.05f, settings.weaveSeconds);
				break;
			default:
				return false;
			}
			move = newMove;
			moveClock = 0;
			return true;
		}

		void Update(float dt, OUT FootworkPose& pose) override
		{
			pose = FootworkPose();
			float step = max(0.0f, dt);

			float target = set == EFootworkSet::Arched ? 1.0f : 0.0f;
			arched = Maths::Smoothing::GetExponentialAverage(arched, target, step, settings.setBlendSeconds, false);

			float leadX = leadAt;
			float rearX = rearAt;
			float bodyX = travel;
			float leadLift = 0;
			float rearLift = 0;
			float dip = 0;
			float slip = 0;
			Degrees lean{ 0 };
			Degrees roll{ 0 };

			if (move != EFighterMove::Hold)
			{
				moveClock += step;
				float t = moveSeconds > 0 ? clamp(moveClock / moveSeconds, 0.0f, 1.0f) : 1.0f;
				switch (move)
				{
				case EFighterMove::Advance:
				case EFighterMove::Retreat:
					{
						// Step-drag: the foot on the side she goes moves in the first half, the other follows in the second. Her body goes over the whole step
						bool isAdvance = move == EFighterMove::Advance;
						float first = Maths::SmoothStep01(t * 2.0f);
						float second = Maths::SmoothStep01(t * 2.0f - 1.0f);
						float firstLift = t < 0.5f ? Hump(t * 2.0f) : 0.0f;
						float secondLift = t >= 0.5f ? Hump(t * 2.0f - 1.0f) : 0.0f;
						float lift = max(0.0f, settings.stepLift);
						if (isAdvance)
						{
							leadX = leadAt + stepLength * first;
							rearX = rearAt + stepLength * second;
							leadLift = lift * firstLift;
							rearLift = lift * secondLift;
						}
						else
						{
							rearX = rearAt + stepLength * first;
							leadX = leadAt + stepLength * second;
							rearLift = lift * firstLift;
							leadLift = lift * secondLift;
						}
						bodyX = travel + stepLength * Maths::SmoothStep01(t);
						if (t >= 1.0f)
						{
							travel += stepLength;
							leadAt += stepLength;
							rearAt += stepLength;
							leadX = leadAt;
							rearX = rearAt;
							bodyX = travel;
						}
					}
					break;
				case EFighterMove::Bob:
					{
						float h = Hump(t);
						dip = settings.bobDepth * h;
						lean = Degrees{ settings.bobLean.degrees * h };
					}
					break;
				case EFighterMove::WeaveLeft:
				case EFighterMove::WeaveRight:
					{
						float side = move == EFighterMove::WeaveLeft ? 1.0f : -1.0f;
						float h = Hump(t);
						slip = side * settings.weaveWidth * h;
						dip = settings.weaveDepth * h;
						roll = Degrees{ side * settings.weaveRoll.degrees * h };
						lean = Degrees{ 0.4f * settings.bobLean.degrees * h };
					}
					break;
				default:
					break;
				}

				pose.move = move;
				if (t >= 1.0f)
				{
					move = EFighterMove::Hold;
				}
			}

			// The bounce of the arched set: a light dip at the bounce rate, which bends her knees, her feet staying on their balls
			bounceClock += step;
			float rate = max(0.0f, settings.bounceRate);
			if (rate > 0)
			{
				float period = 1.0f / rate;
				while (bounceClock >= period) bounceClock -= period;
			}
			float bounce = rate > 0 ? 0.5f * (1.0f - cosf(2.0f * HALF_TURN * rate * bounceClock)) : 0.0f;
			float crouch = ByArch(settings.plantedCrouch, settings.archedCrouch) + arched * settings.bounceHeight * bounce;

			pose.leadFootShift = Vec3{ leadX, 0, leadLift };
			pose.rearFootShift = Vec3{ rearX, 0, rearLift };
			pose.spread = ByArch(settings.plantedWidth, settings.archedWidth);
			pose.heelLift = arched * max(0.0f, settings.heelLift);
			pose.bodyShift = Vec3{ bodyX, slip, -crouch - dip };
			pose.leanForward = lean;
			pose.rollLeft = roll;
			pose.arched = arched;
			pose.set = set;
		}
	};

	class FighterAI final : public IFighterAI
	{
		FighterAISettings settings;
		Random::RandomMT rng;
		float clock = 0;
		float nextDecision = 0;

		float NextFloat(float lo, float hi)
		{
			return Random::NextFloat(rng, lo, hi);
		}

	public:
		FighterAI(const FighterAISettings& _settings) : settings(_settings), rng(_settings.seed)
		{
			Reset();
		}

		void Free() override
		{
			delete this;
		}

		void Reset() override
		{
			if (settings.seed != 0) rng.Seed(settings.seed);
			clock = 0;
			nextDecision = max(0.05f, settings.minThink);
		}

		FighterDecision Think(float dt, const FighterSense& sense) override
		{
			FighterDecision decision;
			clock += max(0.0f, dt);
			if (clock < nextDecision || sense.isFootworkBusy || sense.isSwinging) return decision;

			// The moves that can start now, by weight
			float weights[(int32)EFighterMove::Count] = { 0 };
			float total = 0;
			for (int32 i = 0; i < (int32)EFighterMove::Count; i++)
			{
				auto m = (EFighterMove)i;
				float w = max(0.0f, settings.weights[i]);
				float nearEdge = 0.85f * sense.maxTravel;
				if (m == EFighterMove::Advance && sense.travel > nearEdge) w = 0;
				if (m == EFighterMove::Retreat && sense.travel < -nearEdge) w = 0;
				if (m == EFighterMove::Swing && sense.swingChoices <= 0) w = 0;
				if (m == EFighterMove::ChangeGuard && sense.guardChoices <= 1) w = 0;
				weights[i] = w;
				total += w;
			}

			float lo = max(0.05f, settings.minThink);
			float hi = max(lo, settings.maxThink);
			clock = 0;
			nextDecision = NextFloat(lo, hi);
			if (total <= 0) return decision;

			float pick = NextFloat(0, total);
			for (int32 i = 0; i < (int32)EFighterMove::Count; i++)
			{
				if (weights[i] <= 0) continue;
				if (pick <= weights[i])
				{
					decision.move = (EFighterMove)i;
					break;
				}
				pick -= weights[i];
			}
			if (decision.move == EFighterMove::Hold && total > 0)
			{
				// Rounding left the pick past the last weight: the last move with a weight
				for (int32 i = (int32)EFighterMove::Count - 1; i >= 0; i--)
				{
					if (weights[i] > 0) { decision.move = (EFighterMove)i; break; }
				}
			}

			if (decision.move == EFighterMove::Swing) decision.choice = (int32)Random::Next(rng, (uint32)sense.swingChoices);
			if (decision.move == EFighterMove::ChangeGuard) decision.choice = (int32)Random::Next(rng, (uint32)sense.guardChoices);
			return decision;
		}
	};
}

namespace Rococo::Animatrix
{
	IBoxerFootwork* CreateBoxerFootwork(const FootworkSettings& settings)
	{
		return new BoxerFootwork(settings);
	}

	IFighterAI* CreateFighterAI(const FighterAISettings& settings)
	{
		return new FighterAI(settings);
	}

	cstr FootworkSetName(EFootworkSet set)
	{
		return set == EFootworkSet::Arched ? "arched" : "planted";
	}

	cstr FighterMoveName(EFighterMove move)
	{
		switch (move)
		{
		case EFighterMove::Hold: return "hold";
		case EFighterMove::Advance: return "advance";
		case EFighterMove::Retreat: return "retreat";
		case EFighterMove::Bob: return "bob";
		case EFighterMove::WeaveLeft: return "weave left";
		case EFighterMove::WeaveRight: return "weave right";
		case EFighterMove::SwitchFootwork: return "switch footwork";
		case EFighterMove::Swing: return "swing";
		case EFighterMove::ChangeGuard: return "change guard";
		default: return "?";
		}
	}
}
