// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The AI mode of the Weapons mode: the boxer's footwork, a system of its own, and the fighter that picks her moves.
// Footwork: two sets, planted (feet flat, a wider braced base, knees flexed) and arched (heels up on the balls of the feet, bouncing), blended over a short time when she changes.
// The step-drags of an advance move the lead foot first and drag the rear after it; a retreat moves the rear foot first. Her body travels smoothly over the whole step.
// A bob dips her from the knees and hips and pitches her spine forward; a weave slips her under and out to one side in a U, rolling her spine into it.
// The legwork of an attack: an attacking step lands the lead foot with the strike and drags the rear after it; a lunge drives the lead foot out, deep and leaning, the rear anchored, and comes back to guard.
// The charge runs her body forward with quick alternating steps of the feet under it, and its braking plants a wider, lower base, leaning back against her momentum, the feet stopping where she will.
// The fighter is a random scheduler, seeded from the weapons file so a run repeats: at random intervals it picks a move by its weight, never one that cannot start.
// Nothing here knows a bone or a doll: the stage turns the pose into ankle targets, her model and her spine
#include <rococo.dolls.weapons.h>
#include <rococo.random.h>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Dolls::Weapons;
using namespace Rococo::Dolls;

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
		AttackSettings attack;
		EFootworkSet set = EFootworkSet::Planted;
		float arched = 0;
		float travel = 0;        // Where her body is at rest between moves
		float leadAt = 0;        // Where each foot is at rest between moves
		float rearAt = 0;
		float bounceClock = 0;
		float limitBehind = 0;   // The travel she keeps within
		float limitAhead = 0;

		EFighterMove move = EFighterMove::Hold;
		float moveClock = 0;
		float moveSeconds = 0;
		float stepLength = 0;    // Signed: forward positive

		// The legwork of an attack
		Combat::EAttackEntry entry = Combat::EAttackEntry::StandStill;
		bool isEntering = false;
		float entryClock = 0;
		float entryMetres = 0;
		float strikeSeconds = 0;
		float recoverySeconds = 0;

		// The charge: her body runs at chargeSpeed and her feet step under it, one at a time
		bool isCharging = false;     // From the first SetCharge with a speed until her feet have closed under her again
		bool isBraking = false;
		float chargeSpeed = 0;
		float chargeDeceleration = 0;
		float bodySpeed = 0;
		float brakeWeight = 0;       // Eases in and out with the braking
		bool isFootStepping = false;
		bool isLeadStepping = false;
		float footClock = 0;
		float footFrom = 0;
		float footTo = 0;

		// Diagnostics for the combat log; nothing in the simulation reads these
		bool logWasReset = true;
		float logChargeX = 0;
		float logClampX = 0;
		Vec3 logPreviousBody{ 0, 0, 0 };
		float logPreviousTravel = 0;

	public:
		BoxerFootwork(const FootworkSettings& _settings, const AttackSettings& _attack) : settings(_settings), attack(_attack)
		{
			limitBehind = -max(0.0f, settings.maxTravel);
			limitAhead = max(0.0f, settings.maxTravel);
		}

		void Free() override
		{
			delete this;
		}

		void Reset(EFootworkSet newSet) override
		{
			logWasReset = true;
			set = newSet;
			arched = set == EFootworkSet::Arched ? 1.0f : 0.0f;
			travel = leadAt = rearAt = 0;
			bounceClock = 0;
			move = EFighterMove::Hold;
			moveClock = moveSeconds = stepLength = 0;
			isEntering = false;
			entry = Combat::EAttackEntry::StandStill;
			entryClock = entryMetres = strikeSeconds = recoverySeconds = 0;
			isCharging = isBraking = false;
			chargeSpeed = chargeDeceleration = bodySpeed = brakeWeight = 0;
			isFootStepping = false;
			footClock = footFrom = footTo = 0;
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
			return move != EFighterMove::Hold || isEntering || isCharging;
		}

		float Travel() const override
		{
			return travel;
		}

		float Speed() const override
		{
			return bodySpeed;
		}

		void SetTravelLimits(float behind, float ahead) override
		{
			limitBehind = min(0.0f, behind);
			limitAhead = max(limitBehind, ahead);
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
					float to = travel + (newMove == EFighterMove::Advance ? length : -length);
					to = clamp(to, limitBehind, limitAhead);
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

		bool TryStartAttackEntry(Combat::EAttackEntry newEntry, float metres, float strike, float recovery) override
		{
			if (newEntry == Combat::EAttackEntry::StandStill) return true;
			if (newEntry != Combat::EAttackEntry::Step && newEntry != Combat::EAttackEntry::Lunge) return false;
			if (IsBusy()) return false;
			float room = newEntry == Combat::EAttackEntry::Step ? limitAhead - travel : 1.0e9f; // A lunge comes back, so it may reach past the limit
			entryMetres = clamp(metres, 0.0f, max(0.0f, room));
			strikeSeconds = max(0.05f, strike);
			recoverySeconds = max(0.05f, recovery);
			entry = newEntry;
			entryClock = 0;
			isEntering = true;
			return true;
		}

		void SetCharge(float speed, float deceleration, bool braking) override
		{
			chargeSpeed = max(0.0f, speed);
			chargeDeceleration = max(0.0f, deceleration);
			isBraking = braking;
			if (chargeSpeed > 0 || isBraking)
			{
				isCharging = true;
				set = isBraking ? EFootworkSet::Planted : EFootworkSet::Arched;
			}
		}

		// The charge: her body at the speed, and her feet stepping under and ahead of it, the one further behind first. Once the charge has stopped her feet close under her and the charge is over
		void UpdateCharge(float step, float& leadX, float& rearX, float& leadLift, float& rearLift)
		{
			bodySpeed = chargeSpeed;
			const float logBefore = travel;
			travel += bodySpeed * step;
			logChargeX = travel - logBefore;
			if (travel >= limitAhead)
			{
				logClampX = limitAhead - travel;
				travel = limitAhead;
				bodySpeed = 0;
			}

			float stepSeconds = max(0.08f, attack.chargeStepSeconds);
			float target = travel;
			if (isBraking)
			{
				target = travel + min(0.6f, Maths::Physics::GetStoppingDistance(bodySpeed, max(0.1f, chargeDeceleration)));
			}
			else if (bodySpeed > 0)
			{
				target = travel + bodySpeed * stepSeconds;
			}
			target = min(target, limitAhead);

			if (!isFootStepping)
			{
				bool isLeadBehind = leadAt <= rearAt;
				float behind = isLeadBehind ? leadAt : rearAt;
				float other = isLeadBehind ? rearAt : leadAt;
				// The foot further behind steps to the target, or the other if that one is further from it
				bool stepLead = isLeadBehind;
				if (fabsf(target - other) > fabsf(target - behind)) stepLead = !isLeadBehind;
				float from = stepLead ? leadAt : rearAt;
				if (fabsf(target - from) > 0.03f)
				{
					isFootStepping = true;
					isLeadStepping = stepLead;
					footClock = 0;
					footFrom = from;
					footTo = target;
				}
			}

			if (isFootStepping)
			{
				footClock += step;
				float t = clamp(footClock / stepSeconds, 0.0f, 1.0f);
				float x = footFrom + (footTo - footFrom) * Maths::SmoothStep01(t);
				float lift = max(0.0f, attack.chargeStepLift) * Hump(t);
				if (isLeadStepping)
				{
					leadX = x;
					leadLift = lift;
				}
				else
				{
					rearX = x;
					rearLift = lift;
				}
				if (t >= 1.0f)
				{
					if (isLeadStepping) leadAt = footTo; else rearAt = footTo;
					isFootStepping = false;
				}
			}

			// Over once she has stopped and both feet are back under her
			if (chargeSpeed <= 0 && !isBraking && !isFootStepping && fabsf(leadAt - travel) <= 0.03f && fabsf(rearAt - travel) <= 0.03f)
			{
				leadAt = rearAt = travel;
				leadX = rearX = travel;
				isCharging = false;
				bodySpeed = 0;
			}
		}

		// An attacking step or lunge, timed so the lead foot lands with the strike
		void UpdateEntry(float step, float& leadX, float& rearX, float& bodyX, float& leadLift, float& rearLift, float& dip, float& leanDegrees)
		{
			entryClock += step;
			float T = strikeSeconds;
			float R = recoverySeconds;
			float m = entryMetres;
			float c = entryClock;
			float lift = max(0.0f, settings.stepLift);

			if (entry == Combat::EAttackEntry::Step)
			{
				float leadT = clamp((c - 0.15f * T) / (0.85f * T), 0.0f, 1.0f);
				float rearSeconds = 0.6f * R;
				float rearT = clamp((c - T) / rearSeconds, 0.0f, 1.0f);
				float share = clamp(attack.stepBodyShare, 0.0f, 1.0f);
				leadX = leadAt + m * Maths::SmoothStep01(leadT);
				rearX = rearAt + m * Maths::SmoothStep01(rearT);
				leadLift = lift * Hump(leadT);
				rearLift = lift * Hump(rearT);
				bodyX = travel + m * (share * Maths::SmoothStep01(clamp(c / T, 0.0f, 1.0f)) + (1.0f - share) * Maths::SmoothStep01(rearT));
				if (c >= T + rearSeconds)
				{
					travel += m;
					leadAt += m;
					rearAt += m;
					leadX = leadAt;
					rearX = rearAt;
					bodyX = travel;
					isEntering = false;
				}
			}
			else
			{
				// The lunge: out with the lead foot over the strike, the rear foot anchored, a plant at full extension through the follow-through,
				// then a lifted step back whose length sets its time, and her body comes back with that step
				float outT = clamp((c - 0.1f * T) / (0.9f * T), 0.0f, 1.0f);
				float hold = max(0.0f, attack.lungePlantHoldSeconds);
				constexpr float LUNGE_RETURN_METRES_PER_SECOND = 3.5f; // A 1.2 m return takes about 0.34 s, a step rather than a glide over the whole recovery
				constexpr float LUNGE_RETURN_MIN_SECONDS = 0.22f;
				constexpr float LUNGE_RETURN_MAX_SECONDS = 0.42f;
				float returnSeconds = clamp(m / LUNGE_RETURN_METRES_PER_SECOND, LUNGE_RETURN_MIN_SECONDS, LUNGE_RETURN_MAX_SECONDS);
				float backStart = T + hold;
				float backT = clamp((c - backStart) / returnSeconds, 0.0f, 1.0f);
				float extension = Maths::SmoothStep01(outT) * (1.0f - Maths::SmoothStep01(backT));
				leadX = leadAt + m * extension;
				if (c < T) leadLift = 1.5f * lift * Hump(outT);
				else if (c < backStart) leadLift = 0.0f;
				else leadLift = max(1.5f * lift, max(0.0f, attack.chargeStepLift)) * Hump(backT);
				bodyX = travel + m * clamp(attack.lungeBodyShare, 0.0f, 1.0f) * extension;
				dip += max(0.0f, attack.lungeCrouch) * extension;
				leanDegrees += attack.lungeLean.degrees * extension;
				if (c >= backStart + returnSeconds)
				{
					leadX = leadAt;
					bodyX = travel;
					leadLift = 0.0f;
					isEntering = false;
				}
			}
		}

		void Update(float dt, OUT FootworkPose& pose) override
		{
			const Vec3 logPrevious = logPreviousBody;
			const float logPrevTravel = logPreviousTravel;
			const float logStartTravel = travel;
			const EFighterMove logMove = move;
			logChargeX = 0;
			logClampX = 0;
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
			float leanDegrees = 0;
			Degrees roll{ 0 };
			bool wasCharging = isCharging;
			bool wasEntering = isEntering;
			Combat::EAttackEntry entryShown = entry;

			if (isCharging)
			{
				UpdateCharge(step, leadX, rearX, leadLift, rearLift);
				bodyX = travel;
			}
			else
			{
				bodySpeed = 0;
			}

			if (isEntering)
			{
				UpdateEntry(step, leadX, rearX, bodyX, leadLift, rearLift, dip, leanDegrees);
			}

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
						dip += settings.bobDepth * h;
						leanDegrees += settings.bobLean.degrees * h;
					}
					break;
				case EFighterMove::WeaveLeft:
				case EFighterMove::WeaveRight:
					{
						float side = move == EFighterMove::WeaveLeft ? 1.0f : -1.0f;
						float h = Hump(t);
						slip = side * settings.weaveWidth * h;
						dip += settings.weaveDepth * h;
						roll = Degrees{ side * settings.weaveRoll.degrees * h };
						leanDegrees += 0.4f * settings.bobLean.degrees * h;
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

			// Braking: she sinks into a wider base and leans back against her momentum, by how hard she brakes. Charging: she leans into the run
			float brakeGoal = 0;
			if (isCharging && isBraking)
			{
				float hardest = max(0.1f, attack.balance.brakeDeceleration);
				brakeGoal = clamp(chargeDeceleration / hardest, 0.0f, 1.0f);
			}
			brakeWeight = Maths::Smoothing::EaseTowards(brakeWeight, brakeGoal, 12.0f, step);
			dip += max(0.0f, attack.brakeCrouch) * brakeWeight;
			leanDegrees -= attack.brakeLean.degrees * brakeWeight;
			if (isCharging && attack.balance.maxChargeSpeed > 0)
			{
				leanDegrees += attack.chargeLean.degrees * clamp(bodySpeed / attack.balance.maxChargeSpeed, 0.0f, 1.0f);
			}

			// The bounce of the arched set: a light dip at the bounce rate, which bends her knees, her feet staying on their balls. Not while she runs in
			bounceClock += step;
			float rate = max(0.0f, settings.bounceRate);
			if (rate > 0)
			{
				float period = 1.0f / rate;
				while (bounceClock >= period) bounceClock -= period;
			}
			float bounce = rate > 0 && !isCharging ? 0.5f * (1.0f - cosf(2.0f * HALF_TURN * rate * bounceClock)) : 0.0f;
			float crouch = ByArch(settings.plantedCrouch, settings.archedCrouch) + arched * settings.bounceHeight * bounce;

			pose.leadFootShift = Vec3{ leadX, 0, leadLift };
			pose.rearFootShift = Vec3{ rearX, 0, rearLift };
			pose.spread = ByArch(settings.plantedWidth, settings.archedWidth) + max(0.0f, attack.brakeWidth) * brakeWeight;
			pose.heelLift = arched * max(0.0f, settings.heelLift);
			pose.bodyShift = Vec3{ bodyX, slip, -crouch - dip };
			pose.leanForward = Degrees{ leanDegrees };
			pose.rollLeft = roll;
			pose.arched = arched;
			pose.set = set;
			pose.isAttacking = isEntering || wasEntering;
			pose.entry = pose.isAttacking ? entryShown : wasCharging ? Combat::EAttackEntry::Charge : Combat::EAttackEntry::StandStill;
			pose.isCharging = wasCharging && !isBraking;
			pose.isBraking = wasCharging && isBraking;
			pose.speed = bodySpeed;

			// Diagnostics: split the change from the previous pose into the sources above
			Vec3* logD = pose.logShift;
			Vec3 logFrom = logPrevious;
			float logFromTravel = logPrevTravel;
			if (logWasReset)
			{
				logD[(int32)EFootworkLog::Reset] = -logPrevious;
				logFrom = Vec3{ 0, 0, 0 };
				logFromTravel = 0;
				logWasReset = false;
			}
			const float logDiscontinuity = logStartTravel - logFromTravel;
			logD[(int32)EFootworkLog::Reset].x += logDiscontinuity;
			logD[(int32)(isBraking ? EFootworkLog::ChargeBraking : EFootworkLog::Charge)].x += logChargeX;
			logD[(int32)EFootworkLog::ChargeClamp].x += logClampX;
			const float logRemaining = (pose.bodyShift.x - logFrom.x) - logDiscontinuity - logChargeX - logClampX;
			if (logRemaining != 0.0f)
			{
				if (wasEntering)
				{
					EFootworkLog tag = EFootworkLog::ApproachStep;
					if (entryShown != Combat::EAttackEntry::Step)
					{
						tag = entryClock > strikeSeconds ? EFootworkLog::EntryRecovery : EFootworkLog::EntryLunge;
					}
					logD[(int32)tag].x += logRemaining;
				}
				else if (logMove == EFighterMove::Advance)
				{
					logD[(int32)EFootworkLog::Advance].x += logRemaining;
				}
				else if (logMove == EFighterMove::Retreat)
				{
					logD[(int32)EFootworkLog::Retreat].x += logRemaining;
				}
				// Any other change is left out, and the combat log shows it as unattributed
			}
			logD[(int32)EFootworkLog::Weave].y = pose.bodyShift.y - logFrom.y;
			logD[(int32)EFootworkLog::Vertical].z = pose.bodyShift.z - logFrom.z;
			pose.logTravel = travel;
			pose.logPreviousBody = logPrevious;
			logPreviousBody = pose.bodyShift;
			logPreviousTravel = travel;

			if (isFootStepping)
			{
				int32 i = isLeadStepping ? 0 : 1;
				pose.logSwinging[i] = true;
				pose.logStepPhase[i] = clamp(footClock / max(0.08f, attack.chargeStepSeconds), 0.0f, 1.0f);
				pose.logStride[i] = fabsf(footTo - footFrom);
			}
			if (isEntering)
			{
				const float c = entryClock;
				const float T = strikeSeconds;
				if (entry == Combat::EAttackEntry::Step)
				{
					const float t[2] = { clamp((c - 0.15f * T) / (0.85f * T), 0.0f, 1.0f), clamp((c - T) / (0.6f * recoverySeconds), 0.0f, 1.0f) };
					for (int32 i = 0; i < 2; i++)
					{
						if (t[i] > 0.0f && t[i] < 1.0f)
						{
							pose.logSwinging[i] = true;
							pose.logStepPhase[i] = t[i];
							pose.logStride[i] = fabsf(entryMetres);
						}
					}
				}
				else if (c > 0.1f * T && fabsf(entryMetres) > 0.0f)
				{
					float hold = max(0.0f, attack.lungePlantHoldSeconds);
					constexpr float LUNGE_RETURN_METRES_PER_SECOND = 3.5f;
					constexpr float LUNGE_RETURN_MIN_SECONDS = 0.22f;
					constexpr float LUNGE_RETURN_MAX_SECONDS = 0.42f;
					float returnSeconds = clamp(fabsf(entryMetres) / LUNGE_RETURN_METRES_PER_SECOND, LUNGE_RETURN_MIN_SECONDS, LUNGE_RETURN_MAX_SECONDS);
					float backStart = T + hold;
					if (c < T)
					{
						pose.logSwinging[0] = true;
						pose.logStepPhase[0] = clamp((c - 0.1f * T) / (0.9f * T), 0.0f, 1.0f);
						pose.logStride[0] = fabsf(entryMetres);
					}
					else if (c >= backStart && c < backStart + returnSeconds)
					{
						pose.logSwinging[0] = true;
						pose.logStepPhase[0] = clamp((c - backStart) / returnSeconds, 0.0f, 1.0f);
						pose.logStride[0] = fabsf(entryMetres);
					}
				}
			}
			if ((logMove == EFighterMove::Advance || logMove == EFighterMove::Retreat) && move != EFighterMove::Hold)
			{
				const float t = moveSeconds > 0 ? clamp(moveClock / moveSeconds, 0.0f, 1.0f) : 1.0f;
				const bool firstHalf = t < 0.5f;
				const bool lead = (logMove == EFighterMove::Advance) == firstHalf;
				const int32 i = lead ? 0 : 1;
				pose.logSwinging[i] = true;
				pose.logStepPhase[i] = firstHalf ? t * 2.0f : t * 2.0f - 1.0f;
				pose.logStride[i] = fabsf(stepLength);
			}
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

namespace Rococo::Dolls::Weapons
{
	IBoxerFootwork* CreateBoxerFootwork(const FootworkSettings& settings, const AttackSettings& attack)
	{
		return new BoxerFootwork(settings, attack);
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
