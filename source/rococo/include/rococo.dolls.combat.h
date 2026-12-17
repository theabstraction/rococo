#pragma once
#include <rococo.dolls.ik.h>

// Combat for NPCs and the fighters of the animatrix: which vulnerable spot of a target to strike, which attack strikes it, how to enter the attack from the distance between them, and how to close that distance
// and stop a charge without losing balance. Implemented in rococo.dolls.combat.cpp, part of rococo.dolls. Its braking and balance maths are in rococo.maths (Maths::Physics::GetStoppingDistance and the rest)
//
// The rules:
//  - A target is anything with vulnerable spots: a training dummy, a doll, a player (ITargetBody). Its spots are queried live each frame, by index, so a host that keeps the index of a spot, not its position, tracks it as the target moves.
//  - An attack (AttackProfile) is the host's: a swing or thrust with the spots it is meant for, how far its striking point reaches from the fighter's base standing still, and its timing. Nothing here knows a bone, a weapon or a swing.
//  - The entry of an attack is chosen by the distance along the fighter's facing from her base to the spot, past the strike's reach (the excess):
//      StandStill  the excess is within rangeTolerance: the strike reaches as she stands
//      Step        a step-drag forward of up to stepDistance closes it, the lead foot landing as the strike lands
//      Lunge       a lunge of up to lungeDistance closes it: the lead foot drives forward, the rear foot anchored, and she recovers back to guard
//      Charge      further: she runs in (ICombatApproach), brakes into a planted base and then steps, lunges or strikes from where she stopped
//  - A charge brakes before it is in range, not at it: once the gap to the point from which a lunge reaches is no more than the stopping distance v^2 / (2 a) plus stoppingMargin, she brakes at a,
//    the smaller of brakeDeceleration and what her support allows without tipping (Maths::Physics::GetMaxBalancedAcceleration of her centre of mass height and the reach of her feet ahead of it).
//    So her momentum is absorbed into a planted base short of the target, never carried past it, and she holds the plant for plantSeconds before she commits.
//  - Gaze (IGazeScheduler): every intervalSeconds, give or take jitterSeconds, the eyes pick a spot of the target by its weight, or with attackBias the spot being attacked. The same spot may be picked again.
//    The host looks at the live position of the picked spot every frame, so the eyes hold their lock as the target moves.
// Positions and directions are world space, metres, z up. Speeds metres a second, times seconds

namespace Rococo::Dolls::Combat
{
	// The spots of a body a fighter aims at. Left and right are the target's own
	enum class EVulnerableSpot : int32
	{
		Head = 0,
		Throat,
		Chest,
		LeftShoulder,
		RightShoulder,
		Abdomen,
		Groin,
		LeftLeg,
		RightLeg,
		Count
	};

	// A set of EVulnerableSpot, bit (1 << spot). Zero is no spot; AnySpots() every one
	struct VulnerableSpotSet
	{
		uint32 bits = 0;
	};

	[[nodiscard]] ROCOCO_DOLLS_API VulnerableSpotSet AnySpots();
	[[nodiscard]] ROCOCO_DOLLS_API VulnerableSpotSet WithSpot(VulnerableSpotSet set, EVulnerableSpot spot);
	[[nodiscard]] ROCOCO_DOLLS_API bool HasSpot(VulnerableSpotSet set, EVulnerableSpot spot);

	// The index of a spot of an ITargetBody, 0 to SpotCount() - 1. Invalid is -1
	ROCOCO_ID(TargetSpotIndex, int32, -1);

	struct VulnerableSpot
	{
		EVulnerableSpot spot = EVulnerableSpot::Chest;
		Vec3 worldPosition{ 0, 0, 0 }; // Its centre, on or just under the surface the strike meets
		float radius = 0.05f;          // How big it is, metres
		float weight = 1.0f;           // Its relative chance of being chosen, 0 for never
	};

	// Something that can be struck: a dummy, a doll, a player. Spots are live: their positions are this frame's
	ROCOCO_INTERFACE ITargetBody
	{
		[[nodiscard]] virtual int32 SpotCount() const = 0;
		// The spot at its position now. False, leaving spot as it was, if the index is not of a spot
		[[nodiscard]] virtual bool TryGetSpot(TargetSpotIndex index, OUT VulnerableSpot& spot) const = 0;
	};

	// The first spot of the body that is the given spot, or Invalid
	[[nodiscard]] ROCOCO_DOLLS_API TargetSpotIndex FindSpot(const ITargetBody& body, EVulnerableSpot spot);

	// A spot of the body in the allowed set picked by weight, with roll from 0 to 1 (a uniform random number of the host's). Invalid if no spot of the set has a weight
	[[nodiscard]] ROCOCO_DOLLS_API TargetSpotIndex PickSpot(const ITargetBody& body, float roll01, VulnerableSpotSet allowed);

	// ---- Attacks ----

	enum class EAttackKind : int32
	{
		Cut = 0,
		Thrust = 1
	};

	// How a fighter goes into an attack from the distance she is at. See the top of this file
	enum class EAttackEntry : int32
	{
		StandStill = 0,
		Step,
		Lunge,
		Charge,
		Count
	};

	// An attack the fighter can make, as the host describes it
	struct AttackProfile
	{
		int32 id = -1;                 // The host's own index of the attack, such as of a swing
		EAttackKind kind = EAttackKind::Cut;
		VulnerableSpotSet targets;     // The spots it is meant for. None is any spot
		float strikeReach = 1.0f;      // How far ahead of her base, along her facing, its striking point gets standing still, metres
		float strikeHeight = 1.2f;     // How high above the floor its striking point is at the strike, standing, metres
		float commitSeconds = 0.5f;    // From its start to the strike
		float recoverySeconds = 0.5f;  // From the strike back to guard
		bool canStep = true;           // It may be entered with a step
		bool canLunge = true;          // It may be entered with a lunge
	};

	// How far she steps and lunges, how she charges and how hard she can brake
	struct CombatBalanceSettings
	{
		float stepDistance = 0.35f;      // The longest attacking step-drag, metres
		float lungeDistance = 0.8f;      // The longest lunge of the lead foot, metres
		float rangeTolerance = 0.08f;    // A strike this much short of its spot still lands, metres
		float maxChargeSpeed = 3.0f;     // Metres a second
		float chargeAcceleration = 4.0f; // Metres a second squared
		float brakeDeceleration = 4.5f;  // The hardest she brakes, metres a second squared, before the limit of her support
		float stoppingMargin = 0.15f;    // She starts braking this much further out than her stopping distance, metres
		float lungeSlack = 0.8f;         // A charge aims to stop where a lunge of this fraction of lungeDistance reaches, so the lunge has room to spare
		float plantSeconds = 0.18f;      // She holds the plant this long after the charge stops, before she commits
		float settleSpeed = 0.12f;       // Below this she has stopped, metres a second
	};

	// The distance from a fighter's base to a point along her facing, on the floor: Dot(point - base, facing) with facing made horizontal
	[[nodiscard]] ROCOCO_DOLLS_API float GetDistanceAlongFacing(cr_vec3 base, cr_vec3 point, cr_vec3 facing);

	// The entry of the attack from the distance along her facing from her base to its spot. See the top of this file
	[[nodiscard]] ROCOCO_DOLLS_API EAttackEntry ChooseAttackEntry(float distance, const AttackProfile& attack, const CombatBalanceSettings& settings);

	// How far the entry carries her lead foot towards the spot, metres: the excess for Step and Lunge, at most stepDistance or lungeDistance, and 0 for StandStill and Charge
	[[nodiscard]] ROCOCO_DOLLS_API float GetEntryTravel(EAttackEntry entry, float distance, const AttackProfile& attack, const CombatBalanceSettings& settings);

	// The attack, an index into attacks, for the spot at the distance and height, by roll from 0 to 1: attacks meant for the spot first, weighted by how near their strike height is to the spot's,
	// thrusts favoured beyond a step, cuts within it. -1 if there are none
	[[nodiscard]] ROCOCO_DOLLS_API int32 ChooseAttack(const AttackProfile* attacks, int32 count, EVulnerableSpot spot, float spotHeight, float distance, float roll01, const CombatBalanceSettings& settings);

	// ---- Closing the distance ----

	enum class EApproachPhase : int32
	{
		Idle = 0,        // No attack under way
		Charging,        // Running in, speeding up to maxChargeSpeed
		StoppingCharge,  // Braking, short of range, to absorb her momentum
		Planting,        // Stopped, holding the plant for plantSeconds
		Ready,           // Commit now: the command's entry and entryTravel are the attack's from where she is
		Count
	};

	// What the fighter knows, each frame
	struct ApproachSense
	{
		Vec3 base{ 0, 0, 0 };          // Her base on the floor, between her feet
		Vec3 velocity{ 0, 0, 0 };      // Of her base
		Vec3 facing{ 1, 0, 0 };        // The way she faces, horizontal
		Vec3 target{ 0, 0, 0 };        // The live position of the spot she attacks
		float centreOfMassHeight = 0.95f; // Above the floor
		float supportAhead = 0.3f;     // From her centre of mass over the floor to the front edge of her feet, metres: the room her balance has to brake in
	};

	// What the approach asks of her this frame
	struct ApproachCommand
	{
		EApproachPhase phase = EApproachPhase::Idle;
		EAttackEntry entry = EAttackEntry::StandStill; // The entry from here: once Ready, the one to launch
		float speed = 0;               // The speed of her base along her facing this frame, metres a second
		float deceleration = 0;        // The deceleration of her braking, which her base and footwork absorb
		float distance = 0;            // Along her facing to the target
		float gap = 0;                 // How much further than the charge's stopping point the target is: what the charge has left to close
		float stoppingDistance = 0;    // At the speed, with the margin
		float entryTravel = 0;         // GetEntryTravel of the entry
	};

	// The distance closer of one fighter's attack, stateful: Start it with the attack, Advance it each frame with what she senses, move her base at the command's speed, and when it is Ready launch the entry and Cancel it
	ROCOCO_INTERFACE ICombatApproach
	{
		virtual void Free() = 0;
		virtual void SetSettings(const CombatBalanceSettings& settings) = 0;
		[[nodiscard]] virtual const CombatBalanceSettings& Settings() const = 0;
		// Starts the approach: Charging if the attack is beyond a lunge, otherwise Ready at once
		virtual void Start(const AttackProfile& attack, const ApproachSense& sense) = 0;
		// Back to Idle
		virtual void Cancel() = 0;
		[[nodiscard]] virtual ApproachCommand Advance(float dt, const ApproachSense& sense) = 0;
		[[nodiscard]] virtual EApproachPhase Phase() const = 0;
	};

	[[nodiscard]] ROCOCO_DOLLS_API ICombatApproach* CreateCombatApproach(const CombatBalanceSettings& settings);

	// ---- Gaze ----

	struct GazeScheduleSettings
	{
		float intervalSeconds = 0.25f; // How often the eyes pick a spot
		float jitterSeconds = 0.05f;   // Each interval is this much shorter or longer, at random
		float attackBias = 0.5f;       // The chance, 0 to 1, that a pick is the spot being attacked, when there is one
		uint32 seed = 1;               // Of its random picks, so a run repeats
	};

	// Picks where the eyes look on a target. It keeps the index of the spot, so the host looks at its live position
	ROCOCO_INTERFACE IGazeScheduler
	{
		virtual void Free() = 0;
		virtual void SetSettings(const GazeScheduleSettings& settings) = 0;
		// Forgets the spot and starts the clock again, the seed too
		virtual void Reset() = 0;
		// Advances the clock, and each interval picks a spot of the body (the same may be picked again), or the attack spot by attackBias. Returns the spot looked at, Invalid if the body has none
		[[nodiscard]] virtual TargetSpotIndex Advance(float dt, const ITargetBody& body, TargetSpotIndex attackSpot) = 0;
		[[nodiscard]] virtual TargetSpotIndex Spot() const = 0;
		[[nodiscard]] virtual int32 Picks() const = 0; // Since Reset
	};

	[[nodiscard]] ROCOCO_DOLLS_API IGazeScheduler* CreateGazeScheduler(const GazeScheduleSettings& settings);

	// ---- Names, as SEXML and panels give them ----

	[[nodiscard]] ROCOCO_DOLLS_API cstr VulnerableSpotName(EVulnerableSpot spot);
	// False, leaving spot as it was, if the name is not of a spot
	[[nodiscard]] ROCOCO_DOLLS_API bool TryParseVulnerableSpot(cstr name, OUT EVulnerableSpot& spot);
	[[nodiscard]] ROCOCO_DOLLS_API cstr AttackEntryName(EAttackEntry entry);
	[[nodiscard]] ROCOCO_DOLLS_API cstr ApproachPhaseName(EApproachPhase phase);
}
