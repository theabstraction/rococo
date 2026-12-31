#include <rococo.dolls.combat.h>
#include <rococo.maths.h>
#include <rococo.random.h>
#include <rococo.strings.h>
#include <math.h>

// Combat for NPCs and the fighters of the animatrix: see rococo.dolls.combat.h for the rules

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Dolls::Combat;

namespace Rococo::Dolls::Combat
{
	namespace
	{
		[[nodiscard]] float HorizontalLength(cr_vec3 v)
		{
			return sqrtf(v.x * v.x + v.y * v.y);
		}

		[[nodiscard]] Vec3 HorizontalUnit(cr_vec3 v)
		{
			return NormalizeOr(Vec3{ v.x, v.y, 0 }, Vec3{ 1, 0, 0 });
		}
	}

	VulnerableSpotSet AnySpots()
	{
		VulnerableSpotSet set;
		for (int32 i = 0; i < (int32)EVulnerableSpot::Count; i++)
		{
			set = WithSpot(set, (EVulnerableSpot)i);
		}
		return set;
	}

	VulnerableSpotSet WithSpot(VulnerableSpotSet set, EVulnerableSpot spot)
	{
		int32 i = (int32)spot;
		if (i >= 0 && i < (int32)EVulnerableSpot::Count)
		{
			set.bits |= (1u << i);
		}
		return set;
	}

	bool HasSpot(VulnerableSpotSet set, EVulnerableSpot spot)
	{
		int32 i = (int32)spot;
		return i >= 0 && i < (int32)EVulnerableSpot::Count && (set.bits & (1u << i)) != 0;
	}

	TargetSpotIndex FindSpot(const ITargetBody& body, EVulnerableSpot spot)
	{
		VulnerableSpot s;
		for (int32 i = 0; i < body.SpotCount(); i++)
		{
			TargetSpotIndex index{ i };
			if (body.TryGetSpot(index, OUT s) && s.spot == spot) return index;
		}
		return TargetSpotIndex::Invalid();
	}

	TargetSpotIndex PickSpot(const ITargetBody& body, float roll01, VulnerableSpotSet allowed)
	{
		float total = 0;
		VulnerableSpot s;
		for (int32 i = 0; i < body.SpotCount(); i++)
		{
			if (!body.TryGetSpot(TargetSpotIndex{ i }, OUT s)) continue;
			if (allowed.bits != 0 && !HasSpot(allowed, s.spot)) continue;
			total += max(0.0f, s.weight);
		}
		if (!(total > 0)) return TargetSpotIndex::Invalid();

		float pick = Maths::Clamp01(roll01) * total;
		for (int32 i = 0; i < body.SpotCount(); i++)
		{
			if (!body.TryGetSpot(TargetSpotIndex{ i }, OUT s)) continue;
			if (allowed.bits != 0 && !HasSpot(allowed, s.spot)) continue;
			float w = max(0.0f, s.weight);
			if (w <= 0) continue;
			if (pick <= w) return TargetSpotIndex{ i };
			pick -= w;
		}

		for (int32 i = body.SpotCount() - 1; i >= 0; i--)
		{
			if (!body.TryGetSpot(TargetSpotIndex{ i }, OUT s)) continue;
			if (allowed.bits != 0 && !HasSpot(allowed, s.spot)) continue;
			if (s.weight > 0) return TargetSpotIndex{ i };
		}
		return TargetSpotIndex::Invalid();
	}

	float GetDistanceAlongFacing(cr_vec3 base, cr_vec3 point, cr_vec3 facing)
	{
		return Dot(point - base, HorizontalUnit(facing));
	}

	EAttackEntry ChooseAttackEntry(float distance, const AttackProfile& attack, const CombatBalanceSettings& settings)
	{
		float reach = max(0.0f, attack.strikeReach);
		float excess = distance - reach;
		float tol = max(0.0f, settings.rangeTolerance);
		if (excess <= tol) return EAttackEntry::StandStill;
		if (attack.canStep && excess <= settings.stepDistance + tol) return EAttackEntry::Step;
		if (attack.canLunge && excess <= settings.lungeDistance + tol) return EAttackEntry::Lunge;
		return EAttackEntry::Charge;
	}

	float GetEntryTravel(EAttackEntry entry, float distance, const AttackProfile& attack, const CombatBalanceSettings& settings)
	{
		float excess = max(0.0f, distance - max(0.0f, attack.strikeReach));
		switch (entry)
		{
		case EAttackEntry::Step: return min(excess, max(0.0f, settings.stepDistance));
		case EAttackEntry::Lunge: return min(excess, max(0.0f, settings.lungeDistance));
		default: return 0;
		}
	}

	int32 ChooseAttack(const AttackProfile* attacks, int32 count, EVulnerableSpot spot, float spotHeight, float distance, float roll01, const CombatBalanceSettings& settings)
	{
		if (!attacks || count <= 0) return -1;

		float weights[64] = { 0 };
		float total = 0;
		int32 n = min(count, 64);
		for (int32 i = 0; i < n; i++)
		{
			auto& a = attacks[i];
			bool beyondStep = distance - a.strikeReach > settings.stepDistance + settings.rangeTolerance; // A thrust is favoured from further out
			if (a.targets.bits != 0 && !HasSpot(a.targets, spot)) continue;
			float heightGap = fabsf(a.strikeHeight - spotHeight);
			float heightScore = 1.0f / (0.15f + heightGap);
			float kindScore = a.kind == EAttackKind::Thrust ? (beyondStep ? 1.4f : 0.85f) : (beyondStep ? 0.85f : 1.2f);
			float w = heightScore * kindScore;
			weights[i] = w;
			total += w;
		}
		if (!(total > 0)) return -1;

		float pick = Maths::Clamp01(roll01) * total;
		for (int32 i = 0; i < n; i++)
		{
			if (weights[i] <= 0) continue;
			if (pick <= weights[i]) return i;
			pick -= weights[i];
		}
		for (int32 i = n - 1; i >= 0; i--)
		{
			if (weights[i] > 0) return i;
		}
		return -1;
	}

	AttackFitness GetAttackFitness(const AttackProfile& attack, EVulnerableSpot spot, float spotHeight, float distance, float heightTolerance, const CombatBalanceSettings& settings)
	{
		AttackFitness f;
		f.isDirect = attack.targets.bits == 0 || HasSpot(attack.targets, spot);
		f.heightGap = fabsf(attack.strikeHeight - spotHeight);
		f.isEffective = f.isDirect && f.heightGap <= max(0.0f, heightTolerance);

		bool beyondStep = distance - attack.strikeReach > settings.stepDistance + settings.rangeTolerance; // A thrust is favoured from further out
		float heightScore = 1.0f / (0.15f + f.heightGap);
		float kindScore = attack.kind == EAttackKind::Thrust ? (beyondStep ? 1.4f : 0.85f) : (beyondStep ? 0.85f : 1.2f);
		f.score = heightScore * kindScore * (f.isDirect ? 1.0f : 0.25f);
		return f;
	}

	int32 ChooseAttackForSpot(const AttackProfile* attacks, int32 count, int32 candidate, EVulnerableSpot spot, float spotHeight, float distance, float roll01, float heightTolerance, const CombatBalanceSettings& settings, OUT bool& effective)
	{
		effective = false;
		if (!attacks || count <= 0) return -1;
		int32 n = min(count, 64);

		AttackFitness fitness[64];
		for (int32 i = 0; i < n; i++)
		{
			fitness[i] = GetAttackFitness(attacks[i], spot, spotHeight, distance, heightTolerance, settings);
		}

		if (candidate >= 0 && candidate < n && fitness[candidate].isEffective)
		{
			effective = true;
			return candidate;
		}

		// The effective attacks, by score
		float total = 0;
		for (int32 i = 0; i < n; i++)
		{
			if (fitness[i].isEffective) total += max(0.0f, fitness[i].score);
		}
		if (total > 0)
		{
			effective = true;
			float pick = Maths::Clamp01(roll01) * total;
			for (int32 i = 0; i < n; i++)
			{
				if (!fitness[i].isEffective || fitness[i].score <= 0) continue;
				if (pick <= fitness[i].score) return i;
				pick -= fitness[i].score;
			}
			for (int32 i = n - 1; i >= 0; i--)
			{
				if (fitness[i].isEffective && fitness[i].score > 0) return i;
			}
		}

		// None effective: the closest. One meant for the spot but off in height first, then the nearest in strike height
		int32 best = -1;
		for (int32 pass = 0; pass < 2 && best < 0; pass++)
		{
			for (int32 i = 0; i < n; i++)
			{
				if (pass == 0 && !fitness[i].isDirect) continue;
				if (best < 0 || fitness[i].heightGap < fitness[best].heightGap) best = i;
			}
		}
		return best;
	}

	class CombatApproach final : public ICombatApproach
	{
		CombatBalanceSettings settings;
		AttackProfile attack;
		EApproachPhase phase = EApproachPhase::Idle;
		float speed = 0;
		float plantClock = 0;
		bool hasAttack = false;

	public:
		CombatApproach(const CombatBalanceSettings& _settings) : settings(_settings)
		{
		}

		void Free() override
		{
			delete this;
		}

		void SetSettings(const CombatBalanceSettings& s) override
		{
			settings = s;
		}

		const CombatBalanceSettings& Settings() const override
		{
			return settings;
		}

		void Cancel() override
		{
			phase = EApproachPhase::Idle;
			speed = 0;
			plantClock = 0;
			hasAttack = false;
		}

		void Start(const AttackProfile& a, const ApproachSense& sense) override
		{
			attack = a;
			hasAttack = true;
			plantClock = 0;
			speed = HorizontalLength(sense.velocity);
			float distance = GetDistanceAlongFacing(sense.base, sense.target, sense.facing);
			EAttackEntry entry = ChooseAttackEntry(distance, attack, settings);
			if (entry == EAttackEntry::Charge)
			{
				phase = EApproachPhase::Charging;
			}
			else
			{
				phase = EApproachPhase::Ready;
				speed = 0;
			}
		}

		ApproachCommand Advance(float dt, const ApproachSense& sense) override
		{
			ApproachCommand command;
			if (!hasAttack)
			{
				command.phase = EApproachPhase::Idle;
				return command;
			}

			float distance = GetDistanceAlongFacing(sense.base, sense.target, sense.facing);
			float alongSpeed = Dot(sense.velocity, HorizontalUnit(sense.facing));
			if (alongSpeed > speed) speed = alongSpeed; // Keep up if the host has already moved her

			float brakeCap = Maths::Physics::GetMaxBalancedAcceleration(sense.centreOfMassHeight, sense.supportAhead);
			float brake = settings.brakeDeceleration > 0 && brakeCap > 0 ? min(settings.brakeDeceleration, brakeCap) : max(settings.brakeDeceleration, brakeCap);
			float stop = Maths::Physics::GetStoppingDistance(max(0.0f, speed), brake) + max(0.0f, settings.stoppingMargin);
			float lungeReach = max(0.0f, attack.strikeReach) + max(0.0f, settings.lungeDistance) * Maths::Clamp01(settings.lungeSlack);
			float gap = distance - lungeReach; // How much further than the point a lunge reaches

			command.distance = distance;
			command.gap = gap;
			command.stoppingDistance = stop;
			command.deceleration = brake;

			float step = max(0.0f, dt);
			switch (phase)
			{
			case EApproachPhase::Charging:
				{
					if (gap <= stop)
					{
						phase = EApproachPhase::StoppingCharge;
					}
					else
					{
						speed = Maths::Physics::StepSpeedTowards(speed, settings.maxChargeSpeed, settings.chargeAcceleration, brake, step);
					}
				}
				break;
			case EApproachPhase::StoppingCharge:
				{
					speed = Maths::Physics::StepSpeedTowards(speed, 0, 0, brake, step);
					if (speed <= settings.settleSpeed || gap <= settings.rangeTolerance)
					{
						speed = 0;
						phase = EApproachPhase::Planting;
						plantClock = 0;
					}
				}
				break;
			case EApproachPhase::Planting:
				{
					speed = 0;
					plantClock += step;
					if (plantClock >= max(0.0f, settings.plantSeconds))
					{
						phase = EApproachPhase::Ready;
					}
				}
				break;
			case EApproachPhase::Ready:
				speed = 0;
				break;
			default:
				break;
			}

			// A charge that has closed far enough that a lunge reaches while still Charging is Ready at once, without overshooting
			if (phase == EApproachPhase::Charging && gap <= settings.rangeTolerance)
			{
				speed = 0;
				phase = EApproachPhase::Ready;
			}

			command.phase = phase;
			command.speed = speed;
			command.entry = ChooseAttackEntry(distance, attack, settings);
			command.entryTravel = GetEntryTravel(command.entry, distance, attack, settings);
			return command;
		}

		EApproachPhase Phase() const override
		{
			return phase;
		}
	};

	ICombatApproach* CreateCombatApproach(const CombatBalanceSettings& settings)
	{
		return new CombatApproach(settings);
	}

	float GetExchangeWait(const ExchangeSettings& settings, float aggression, float jitter01)
	{
		float a = Maths::Clamp01(aggression);
		float lo = 0;
		float hi = 0;
		if (a <= 0.5f)
		{
			lo = Lerp(max(0.0f, settings.cautiousWaitMin), max(0.0f, settings.balancedWaitMin), 2.0f * a);
			hi = Lerp(max(0.0f, settings.cautiousWaitMax), max(0.0f, settings.balancedWaitMax), 2.0f * a);
		}
		else
		{
			// Smoothly down to the aggressive range, which is no wait at all by default, so the top of the slider is relentless
			float u = Maths::SmoothStep01(2.0f * a - 1.0f);
			lo = Lerp(max(0.0f, settings.balancedWaitMin), max(0.0f, settings.aggressiveWaitMin), u);
			hi = Lerp(max(0.0f, settings.balancedWaitMax), max(0.0f, settings.aggressiveWaitMax), u);
		}
		if (hi < lo)
		{
			float t = lo;
			lo = hi;
			hi = t;
		}
		float wait = lo + (hi - lo) * Maths::Clamp01(jitter01);
		float jitter = clamp(settings.waitJitter, 0.0f, 0.9f);
		return max(0.0f, wait * (1.0f + jitter * (2.0f * Maths::Clamp01(jitter01) - 1.0f)));
	}

	float GetWithdrawalShare(const ExchangeSettings& settings, float aggression)
	{
		float a = Maths::Clamp01(aggression);
		float from = clamp(settings.relentlessAggression, 0.0f, 0.999f);
		if (a <= from) return 1.0f;
		return 1.0f - Maths::SmoothStep01((a - from) / (1.0f - from));
	}

	class CombatExchange final : public ICombatExchange
	{
		ExchangeSettings settings;
		Random::RandomMT rng;
		EExchangePhase phase = EExchangePhase::Waiting;
		float waitTotal = 0;
		float waitLeft = 0;
		int32 attacksInSequence = 0;
		int32 sequenceLength = 0;
		int32 sequences = 0;
		bool isAttackUnderWay = false;
		float withdrawn = 0;
		float lastDistance = 0;
		bool hasLastDistance = false;
		float withdrawalShare = 1.0f;   // Of the withdrawal, by aggression: less near 1, none at 1
		bool isRiposteDue = false;      // GrantRiposte: she may attack at once

		float Roll()
		{
			return Random::NextFloat(rng, 0.0f, 1.0f);
		}

		void BeginWait()
		{
			phase = EExchangePhase::Waiting;
			waitTotal = GetExchangeWait(settings, settings.aggression, Roll());
			waitLeft = waitTotal;
			attacksInSequence = 0;
			sequenceLength = 0;
			isAttackUnderWay = false;
			withdrawn = 0;
			hasLastDistance = false;
			isRiposteDue = false;
		}

		int32 DrawSequenceLength()
		{
			int32 lo = max(1, settings.minAttacks);
			int32 hi = max(lo, settings.maxAttacks);
			if (hi == lo) return lo;
			float a = Maths::Clamp01(settings.aggression);
			float chance = Maths::Clamp01(Lerp(settings.twoAttackChanceCalm, settings.twoAttackChanceAggressive, a));
			return Roll() < chance ? hi : lo;
		}

	public:
		CombatExchange(const ExchangeSettings& _settings) : settings(_settings), rng(_settings.seed)
		{
			settings.aggression = Maths::Clamp01(settings.aggression);
			Reset();
		}

		void Free() override
		{
			delete this;
		}

		void SetSettings(const ExchangeSettings& s) override
		{
			settings = s;
			settings.aggression = Maths::Clamp01(settings.aggression);
		}

		const ExchangeSettings& Settings() const override
		{
			return settings;
		}

		void SetAggression(float aggression) override
		{
			float a = Maths::Clamp01(aggression);
			if (phase == EExchangePhase::Waiting && waitTotal > 0)
			{
				// The wait under way keeps its fraction, scaled to the new aggression's range
				float before = GetExchangeWait(settings, settings.aggression, 0.5f);
				float after = GetExchangeWait(settings, a, 0.5f);
				if (before > 0)
				{
					float scale = after / before;
					waitTotal *= scale;
					waitLeft *= scale;
				}
			}
			settings.aggression = a;
		}

		float Aggression() const override
		{
			return settings.aggression;
		}

		void Reset() override
		{
			if (settings.seed != 0) rng.Seed(settings.seed);
			sequences = 0;
			BeginWait();
		}

		ExchangeCommand Advance(float dt, float distanceToTarget, bool canWithdraw) override
		{
			float step = max(0.0f, dt);
			ExchangeCommand command;

			switch (phase)
			{
			case EExchangePhase::Waiting:
				waitLeft = max(0.0f, waitLeft - step);
				command.mayStartAttack = waitLeft <= 0;
				command.isRiposte = isRiposteDue;
				break;
			case EExchangePhase::Engaged:
				if (!isAttackUnderWay && attacksInSequence < sequenceLength)
				{
					command.mayStartAttack = true;
					command.isFollowUp = attacksInSequence > 0;
					command.isRiposte = isRiposteDue;
				}
				break;
			case EExchangePhase::Withdrawing:
				{
					withdrawalShare = GetWithdrawalShare(settings, settings.aggression);
					if (hasLastDistance && distanceToTarget > lastDistance)
					{
						withdrawn += distanceToTarget - lastDistance;
					}
					lastDistance = distanceToTarget;
					hasLastDistance = true;

					float toStandOff = withdrawalShare * max(0.0f, settings.standOffDistance - distanceToTarget);
					float toDistance = max(0.0f, withdrawalShare * settings.withdrawDistance - withdrawn);
					// Out of measure once she is at the stand off: going back the withdraw distance as well carried her past it when she began close to it
					float left = distanceToTarget >= settings.standOffDistance ? 0.0f : max(toStandOff, toDistance);
					if (left <= 0.02f || !canWithdraw)
					{
						sequences++;
						BeginWait();
						break;
					}

					float speed = max(0.05f, settings.withdrawSpeed);
					command.withdrawSpeed = min(speed, max(0.15f, 2.5f * left)); // Slowing into the stand off
					command.withdrawn = withdrawn;
				}
				break;
			default:
				break;
			}

			command.phase = phase;
			return command;
		}

		void OnAttackStarted() override
		{
			if (phase == EExchangePhase::Waiting)
			{
				phase = EExchangePhase::Engaged;
				attacksInSequence = 0;
				sequenceLength = DrawSequenceLength();
			}
			if (phase != EExchangePhase::Engaged) return;
			attacksInSequence++;
			isAttackUnderWay = true;
			isRiposteDue = false;
		}

		void OnParried() override
		{
			if (phase != EExchangePhase::Engaged) return;
			sequences++;
			BeginWait();
		}

		void GrantRiposte() override
		{
			if (phase == EExchangePhase::Engaged)
			{
				// A follow up is due as soon as the attack under way, if any, ends; with none under way it is due now
				if (!isAttackUnderWay) isRiposteDue = true;
				return;
			}

			// Waiting or withdrawing: over, and she may attack at once
			if (phase == EExchangePhase::Withdrawing) sequences++;
			BeginWait();
			waitTotal = waitLeft = 0;
			isRiposteDue = true;
		}

		void OnAttackEnded() override
		{
			if (phase != EExchangePhase::Engaged || !isAttackUnderWay) return;
			isAttackUnderWay = false;
			if (attacksInSequence >= sequenceLength)
			{
				withdrawalShare = GetWithdrawalShare(settings, settings.aggression);
				if (withdrawalShare <= 0.0f)
				{
					// Relentless: no going back and no wait, the next sequence starts as soon as this attack's swing and footwork are done
					sequences++;
					attacksInSequence = 0;
					sequenceLength = DrawSequenceLength();
					return;
				}
				phase = EExchangePhase::Withdrawing;
				withdrawn = 0;
				hasLastDistance = false;
			}
		}

		EExchangePhase Phase() const override
		{
			return phase;
		}

		bool IsAttackUnderWay() const override
		{
			return isAttackUnderWay;
		}

		float WaitRemaining() const override
		{
			return phase == EExchangePhase::Waiting ? waitLeft : 0.0f;
		}

		int32 AttacksInSequence() const override
		{
			return attacksInSequence;
		}

		int32 SequenceLength() const override
		{
			return sequenceLength;
		}

		int32 Sequences() const override
		{
			return sequences;
		}
	};

	ICombatExchange* CreateCombatExchange(const ExchangeSettings& settings)
	{
		return new CombatExchange(settings);
	}

	class CombatDefence final : public ICombatDefence
	{
		ParrySettings settings;
		EDefencePhase phase = EDefencePhase::Open;
		float clock = 0;
		float weight = 0;
		float returnFrom = 0;   // The weight the return started from
		int32 parries = 0;
		int32 failedParries = 0;

		void BeginReturn()
		{
			phase = EDefencePhase::Returning;
			clock = 0;
			returnFrom = weight;
		}

	public:
		CombatDefence(const ParrySettings& _settings) : settings(_settings)
		{
		}

		void Free() override
		{
			delete this;
		}

		void SetSettings(const ParrySettings& s) override
		{
			settings = s;
		}

		const ParrySettings& Settings() const override
		{
			return settings;
		}

		void Reset() override
		{
			Cancel();
			parries = 0;
			failedParries = 0;
		}

		DefenceCommand Advance(float dt, const DefenceSense& sense) override
		{
			float step = max(0.0f, dt);
			DefenceCommand command;
			switch (phase)
			{
			case EDefencePhase::Open:
			case EDefencePhase::Guarding:
				weight = 0;
				phase = sense.isGuardActive ? EDefencePhase::Guarding : EDefencePhase::Open;
				if (phase == EDefencePhase::Guarding && sense.isStrikeIncoming && sense.incomingDistance <= settings.triggerRange)
				{
					// Only from an active guard
					phase = EDefencePhase::Parrying;
					clock = 0;
					command.isParryStarted = true;
				}
				break;
			case EDefencePhase::Parrying:
				clock += step;
				weight = Maths::SmoothStep01(clock / max(0.001f, settings.parrySeconds));
				if (clock >= max(settings.parrySeconds, settings.missSeconds)) BeginReturn();
				break;
			case EDefencePhase::Binding:
				clock += step;
				weight = 1.0f;
				if (clock >= settings.bindSeconds) BeginReturn();
				break;
			case EDefencePhase::Returning:
				clock += step;
				weight = returnFrom * (1.0f - Maths::SmoothStep01(clock / max(0.001f, settings.returnSeconds)));
				if (clock >= settings.returnSeconds)
				{
					weight = 0;
					phase = EDefencePhase::Open;
				}
				break;
			default:
				break;
			}

			command.phase = phase;
			command.parryWeight = weight;
			return command;
		}

		bool OnParried() override
		{
			if (!IsParrying()) return false;
			if (phase == EDefencePhase::Parrying) parries++;
			phase = EDefencePhase::Binding;
			clock = 0;
			return true;
		}

		bool OnHit() override
		{
			if (!IsParrying()) return false;
			failedParries++;
			BeginReturn();
			return true;
		}

		void Cancel() override
		{
			phase = EDefencePhase::Open;
			clock = 0;
			weight = 0;
			returnFrom = 0;
		}

		EDefencePhase Phase() const override
		{
			return phase;
		}

		bool IsParrying() const override
		{
			return phase == EDefencePhase::Parrying || phase == EDefencePhase::Binding;
		}

		int32 Parries() const override
		{
			return parries;
		}

		int32 FailedParries() const override
		{
			return failedParries;
		}
	};

	ICombatDefence* CreateCombatDefence(const ParrySettings& settings)
	{
		return new CombatDefence(settings);
	}

	EStrikeOutcome JudgeStrike(const StrikeContact& contact, const ParrySettings& settings)
	{
		if (contact.isDefenderParrying && contact.weaponGap <= settings.contactRadius) return EStrikeOutcome::Parried;
		if (contact.bodyGap <= 0) return EStrikeOutcome::Hit;
		return EStrikeOutcome::None;
	}

	class GazeScheduler final : public IGazeScheduler
	{
		GazeScheduleSettings settings;
		Random::RandomMT rng;
		float clock = 0;
		float nextPick = 0;
		TargetSpotIndex spot = TargetSpotIndex::Invalid();
		int32 picks = 0;

		float NextInterval()
		{
			float lo = max(0.05f, settings.intervalSeconds - max(0.0f, settings.jitterSeconds));
			float hi = max(lo, settings.intervalSeconds + max(0.0f, settings.jitterSeconds));
			return Random::NextFloat(rng, lo, hi);
		}

	public:
		GazeScheduler(const GazeScheduleSettings& _settings) : settings(_settings), rng(_settings.seed)
		{
			Reset();
		}

		void Free() override
		{
			delete this;
		}

		void SetSettings(const GazeScheduleSettings& s) override
		{
			settings = s;
		}

		void Reset() override
		{
			if (settings.seed != 0) rng.Seed(settings.seed);
			clock = 0;
			nextPick = 0; // Pick at once
			spot = TargetSpotIndex::Invalid();
			lock = TargetSpotIndex::Invalid();
			picks = 0;
		}

		TargetSpotIndex Advance(float dt, const ITargetBody& body, TargetSpotIndex attackSpot) override
		{
			if (lock)
			{
				VulnerableSpot s;
				if (body.TryGetSpot(lock, OUT s))
				{
					spot = lock;
					return spot;
				}
				lock = TargetSpotIndex::Invalid();
			}
			clock += max(0.0f, dt);
			if (clock >= nextPick)
			{
				clock = 0;
				nextPick = NextInterval();
				float roll = Random::NextFloat(rng, 0.0f, 1.0f);
				bool takeAttack = attackSpot && Random::NextFloat(rng, 0.0f, 1.0f) < Maths::Clamp01(settings.attackBias);
				if (takeAttack)
				{
					VulnerableSpot s;
					if (body.TryGetSpot(attackSpot, OUT s)) spot = attackSpot;
					else spot = PickSpot(body, roll, VulnerableSpotSet());
				}
				else
				{
					spot = PickSpot(body, roll, VulnerableSpotSet());
				}
				picks++;
			}
			return spot;
		}

		TargetSpotIndex Spot() const override
		{
			return spot;
		}

		int32 Picks() const override
		{
			return picks;
		}

		void Lock(TargetSpotIndex locked) override
		{
			lock = locked;
			if (lock) spot = lock;
		}

		TargetSpotIndex Locked() const override
		{
			return lock;
		}

	private:
		TargetSpotIndex lock;
	};

	IGazeScheduler* CreateGazeScheduler(const GazeScheduleSettings& settings)
	{
		return new GazeScheduler(settings);
	}

	namespace
	{
		class DollTargetBody final : public IDollTargetBody
		{
			DollSpotBinding bindings[MAX_DOLL_TARGET_SPOTS];
			VulnerableSpot spots[MAX_DOLL_TARGET_SPOTS];
			int32 count = 0;

		public:
			void Free() override
			{
				delete this;
			}

			void SetSpots(const DollSpotBinding* newBindings, int32 newCount) override
			{
				count = 0;
				if (!newBindings) return;
				for (int32 i = 0; i < newCount && count < MAX_DOLL_TARGET_SPOTS; i++)
				{
					auto& b = newBindings[i];
					bindings[count] = b;
					auto& s = spots[count];
					s = VulnerableSpot();
					s.spot = b.spot;
					s.radius = b.radius;
					s.weight = b.weight;
					count++;
				}
			}

			void Update(const Skinning::ISkeletonPose& pose, cr_m4x4 modelToWorld) override
			{
				int32 bones = pose.BoneCount();
				auto isBone = [bones](IK::BoneIndex bone) { return bone.value >= 0 && bone.value < bones; };
				for (int32 i = 0; i < count; i++)
				{
					auto& b = bindings[i];
					if (!isBone(b.bone)) continue;
					Vec3 at = pose.GetBoneWorld(b.bone.value).GetPosition();
					if (isBone(b.toBone))
					{
						Vec3 to = pose.GetBoneWorld(b.toBone.value).GetPosition();
						at = at + (to - at) * b.along;
					}
					spots[i].worldPosition = TransformPosition(modelToWorld, at + b.offset);
				}
			}

			int32 SpotCount() const override
			{
				return count;
			}

			bool TryGetSpot(TargetSpotIndex index, OUT VulnerableSpot& spot) const override
			{
				if (index.value < 0 || index.value >= count) return false;
				spot = spots[index.value];
				return true;
			}
		};

		class TargetBodyView final : public ITargetBodyView
		{
			const ITargetBody* body = nullptr;
			Matrix4x4 bodyToView = Matrix4x4::Identity();

		public:
			void Free() override
			{
				delete this;
			}

			void SetBody(const ITargetBody* newBody, cr_m4x4 newBodyToView) override
			{
				body = newBody;
				bodyToView = newBodyToView;
			}

			const ITargetBody* Body() const override
			{
				return body;
			}

			int32 SpotCount() const override
			{
				return body ? body->SpotCount() : 0;
			}

			bool TryGetSpot(TargetSpotIndex index, OUT VulnerableSpot& spot) const override
			{
				if (!body) return false;
				VulnerableSpot s;
				if (!body->TryGetSpot(index, OUT s)) return false;
				s.worldPosition = TransformPosition(bodyToView, s.worldPosition);
				spot = s;
				return true;
			}
		};
	}

	IDollTargetBody* CreateDollTargetBody()
	{
		return new DollTargetBody();
	}

	ITargetBodyView* CreateTargetBodyView()
	{
		return new TargetBodyView();
	}

	cstr VulnerableSpotName(EVulnerableSpot spot)
	{
		switch (spot)
		{
		case EVulnerableSpot::Head: return "Head";
		case EVulnerableSpot::Throat: return "Throat";
		case EVulnerableSpot::Chest: return "Chest";
		case EVulnerableSpot::LeftShoulder: return "LeftShoulder";
		case EVulnerableSpot::RightShoulder: return "RightShoulder";
		case EVulnerableSpot::Abdomen: return "Abdomen";
		case EVulnerableSpot::Groin: return "Groin";
		case EVulnerableSpot::LeftLeg: return "LeftLeg";
		case EVulnerableSpot::RightLeg: return "RightLeg";
		default: return "?";
		}
	}

	bool TryParseVulnerableSpot(cstr name, OUT EVulnerableSpot& spot)
	{
		for (int32 i = 0; i < (int32)EVulnerableSpot::Count; i++)
		{
			if (Eq(name, VulnerableSpotName((EVulnerableSpot)i)))
			{
				spot = (EVulnerableSpot)i;
				return true;
			}
		}
		return false;
	}

	cstr AttackEntryName(EAttackEntry entry)
	{
		switch (entry)
		{
		case EAttackEntry::StandStill: return "stand";
		case EAttackEntry::Step: return "step";
		case EAttackEntry::Lunge: return "lunge";
		case EAttackEntry::Charge: return "charge";
		default: return "?";
		}
	}

	cstr ApproachPhaseName(EApproachPhase phase)
	{
		switch (phase)
		{
		case EApproachPhase::Idle: return "idle";
		case EApproachPhase::Charging: return "charge";
		case EApproachPhase::StoppingCharge: return "brake";
		case EApproachPhase::Planting: return "plant";
		case EApproachPhase::Ready: return "ready";
		case EApproachPhase::Withdrawing: return "withdrawing";
		default: return "?";
		}
	}

	cstr ExchangePhaseName(EExchangePhase phase)
	{
		switch (phase)
		{
		case EExchangePhase::Waiting: return "waiting";
		case EExchangePhase::Engaged: return "engaged";
		case EExchangePhase::Withdrawing: return "withdrawing";
		default: return "?";
		}
	}

	cstr DefencePhaseName(EDefencePhase phase)
	{
		switch (phase)
		{
		case EDefencePhase::Open: return "open";
		case EDefencePhase::Guarding: return "guarding";
		case EDefencePhase::Parrying: return "parrying";
		case EDefencePhase::Binding: return "binding";
		case EDefencePhase::Returning: return "returning";
		default: return "?";
		}
	}

	cstr StrikeOutcomeName(EStrikeOutcome outcome)
	{
		switch (outcome)
		{
		case EStrikeOutcome::None: return "none";
		case EStrikeOutcome::Parried: return "parried";
		case EStrikeOutcome::Hit: return "hit";
		default: return "?";
		}
	}
}
