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

	// How well an attack suits the spot she looks at: whether it is meant for it, and how near its strike height is to the spot's
	struct AttackFitness
	{
		bool isEffective = false;  // It is meant for the spot (or for any), and its strike height is within heightTolerance of the spot's
		bool isDirect = false;     // It is meant for the spot, or for any
		float heightGap = 0;       // Between its strike height and the spot's, metres
		float score = 0;           // Higher is better: directness, the height gap, and the kind against the distance
	};

	[[nodiscard]] ROCOCO_DOLLS_API AttackFitness GetAttackFitness(const AttackProfile& attack, EVulnerableSpot spot, float spotHeight, float distance, float heightTolerance, const CombatBalanceSettings& settings);

	// The attack for the spot she looks at. The candidate (an index into attacks, -1 for none) is kept if it is effective there. Otherwise the effective attacks are
	// picked among by score and roll from 0 to 1. If none is effective, the closest is taken: one meant for the spot, else the nearest in strike height, so she never stalls.
	// effective says whether the attack returned is effective there. -1 only if there are no attacks
	[[nodiscard]] ROCOCO_DOLLS_API int32 ChooseAttackForSpot(const AttackProfile* attacks, int32 count, int32 candidate, EVulnerableSpot spot, float spotHeight, float distance, float roll01, float heightTolerance, const CombatBalanceSettings& settings, OUT bool& effective);

	// ---- Closing the distance ----

	enum class EApproachPhase : int32
	{
		Idle = 0,        // No attack under way
		Charging,        // Running in, speeding up to maxChargeSpeed
		StoppingCharge,  // Braking, short of range, to absorb her momentum
		Planting,        // Stopped, holding the plant for plantSeconds
		Ready,           // Commit now: the command's entry and entryTravel are the attack's from where she is
		Withdrawing,     // After her sequence of attacks: going back out of measure (ICombatExchange)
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

	// ---- Exchanges: sequences of attacks, withdrawal, and the wait set by aggression ----

	enum class EExchangePhase : int32
	{
		Waiting = 0,  // Between sequences: she holds her guard and the wait set by aggression runs down. Ready once it has
		Engaged,      // A sequence: an attack is under way, or a follow up of the sequence is about to start
		Withdrawing,  // The sequence is over: she goes back out to the stand off
		Count
	};

	// How many attacks she makes in a sequence, how far she withdraws, and how long she waits between sequences by aggression
	struct ExchangeSettings
	{
		int32 minAttacks = 1;             // Attacks in a sequence, at least
		int32 maxAttacks = 2;             // And at most
		float aggression = 0.5f;         // 0 cautious to 1 aggressive: the wait between sequences, and the chance of the longer sequence
		float cautiousWaitMin = 3.5f;    // Seconds she waits between sequences at aggression 0
		float cautiousWaitMax = 4.5f;
		float balancedWaitMin = 1.2f;    // Seconds she waits between sequences at aggression 0.5
		float balancedWaitMax = 1.8f;
		float aggressiveWaitMin = 0.0f;  // And at aggression 1: none, she attacks relentlessly
		float aggressiveWaitMax = 0.0f;
		float waitJitter = 0.1f;         // Each wait is this fraction shorter or longer, at random
		float twoAttackChanceCalm = 0.2f;       // The chance a sequence has maxAttacks attacks, at aggression 0
		float twoAttackChanceAggressive = 1.0f; // And at aggression 1
		float withdrawDistance = 0.6f;   // After a sequence she goes back at least this far, metres
		float standOffDistance = 1.8f;   // And until she is at least this far from the target, along her facing, metres
		float withdrawSpeed = 1.0f;      // Metres a second going back
		float relentlessAggression = 0.9f; // Above this aggression her withdrawal after a sequence shortens, to none at 1, where she attacks on without going back
		float heightTolerance = 0.35f;   // An attack whose strike height is further than this from the spot's is not effective there, metres
		uint32 seed = 7;                 // Of its random choices, so a run repeats
	};

	// What the exchange asks of her this frame
	struct ExchangeCommand
	{
		EExchangePhase phase = EExchangePhase::Waiting;
		bool mayStartAttack = false;   // Waiting and ready, or a follow up of the sequence is due: an attack on the spot she looks at may start
		bool isFollowUp = false;       // mayStartAttack is a follow up within the sequence
		float withdrawSpeed = 0;       // While withdrawing: how fast she goes back, metres a second, slowing to a stop at the stand off
		float withdrawn = 0;           // While withdrawing: how far she has gone back since it began, metres
	};

	// The exchanges of one fighter: sequences of 1 or 2 attacks on the spot she looks at, a withdrawal after each sequence, and a wait before the next set by aggression.
	// The host starts attacks when the command allows, tells it when each attack starts and ends, and while it withdraws takes her back at the command's speed
	ROCOCO_INTERFACE ICombatExchange
	{
		virtual void Free() = 0;
		virtual void SetSettings(const ExchangeSettings& settings) = 0;
		[[nodiscard]] virtual const ExchangeSettings& Settings() const = 0;
		// 0 cautious to 1 aggressive. A wait already running is scaled to the new aggression
		virtual void SetAggression(float aggression) = 0;
		[[nodiscard]] virtual float Aggression() const = 0;
		// Back to Waiting with a fresh wait, the seed too
		virtual void Reset() = 0;
		// Advances the wait and the withdrawal. distanceToTarget is along her facing to the target, metres; canWithdraw is false once she can go back no further
		[[nodiscard]] virtual ExchangeCommand Advance(float dt, float distanceToTarget, bool canWithdraw) = 0;
		// An attack started, as the command allowed. The first of a sequence draws how many the sequence has
		virtual void OnAttackStarted() = 0;
		// The attack under way ended. After the last of the sequence she withdraws
		virtual void OnAttackEnded() = 0;
		[[nodiscard]] virtual EExchangePhase Phase() const = 0;
		[[nodiscard]] virtual float WaitRemaining() const = 0;  // Of the wait between sequences, seconds
		[[nodiscard]] virtual int32 AttacksInSequence() const = 0; // Started in this sequence
		[[nodiscard]] virtual int32 SequenceLength() const = 0;    // The attacks this sequence has
		[[nodiscard]] virtual int32 Sequences() const = 0;         // Finished since Reset
	};

	[[nodiscard]] ROCOCO_DOLLS_API ICombatExchange* CreateCombatExchange(const ExchangeSettings& settings);

	// A wait between sequences at this aggression, seconds: the cautious range at 0 to the balanced range at 0.5, then to the aggressive range at 1 (smoothly above 0.5), with jitter01 from 0 to 1
	[[nodiscard]] ROCOCO_DOLLS_API float GetExchangeWait(const ExchangeSettings& settings, float aggression, float jitter01);

	// How much of her withdrawal after a sequence she makes at this aggression: all of it up to relentlessAggression, then less, to none at 1
	[[nodiscard]] ROCOCO_DOLLS_API float GetWithdrawalShare(const ExchangeSettings& settings, float aggression);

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
		// Locks the eyes on a spot, which Advance then returns without picking, until Invalid releases them and the scanning goes on
		virtual void Lock(TargetSpotIndex spot) = 0;
		[[nodiscard]] virtual TargetSpotIndex Locked() const = 0;
	};

	[[nodiscard]] ROCOCO_DOLLS_API IGazeScheduler* CreateGazeScheduler(const GazeScheduleSettings& settings);

	// ---- A doll as a target ----

	// A vulnerable spot on the bones of a doll: at a bone, or a share of the way from it to another, plus an offset in the doll's model space, which turns with the doll.
	// The bones are indices of the sub model whose pose is given to IDollTargetBody::Update; the host resolves them from the names of its doll file, so nothing here knows a bone
	struct DollSpotBinding
	{
		EVulnerableSpot spot = EVulnerableSpot::Chest;
		IK::BoneIndex bone;            // Where the spot is
		IK::BoneIndex toBone;          // Invalid for the bone alone, else the spot is along from bone towards it
		float along = 0;               // 0 at bone to 1 at toBone
		Vec3 offset{ 0, 0, 0 };        // Model space, metres, added after the bones
		float radius = 0.05f;          // Metres
		float weight = 1.0f;           // Its relative chance of being chosen, 0 for never
	};

	// A posed doll as a target, so a fighter attacks a doll as she does a dummy. Its spots are where Update last put them
	ROCOCO_INTERFACE IDollTargetBody : ITargetBody
	{
		virtual void Free() = 0;
		// Replaces the bindings, at most MAX_DOLL_TARGET_SPOTS of them; the rest are ignored. The spots stay at the origin until Update
		virtual void SetSpots(const DollSpotBinding* bindings, int32 count) = 0;
		// Puts the spots on the pose, its model space mapped to the world by modelToWorld, which must be rigid. A binding with a bone out of the range of the pose stays where it was
		virtual void Update(const Skinning::ISkeletonPose& pose, cr_m4x4 modelToWorld) = 0;
	};

	enum { MAX_DOLL_TARGET_SPOTS = 32 };

	[[nodiscard]] ROCOCO_DOLLS_API IDollTargetBody* CreateDollTargetBody();

	// A target as another frame sees it: the spots of a body mapped by a matrix, such as from the world into a fighter's own facing space, so that fighter can be placed and turned anywhere.
	// It holds a pointer to the body, which must outlive it or be replaced first. With no body it has no spots
	ROCOCO_INTERFACE ITargetBodyView : ITargetBody
	{
		virtual void Free() = 0;
		// The body, or null, and the matrix, which must be rigid, from the body's frame to the view's
		virtual void SetBody(const ITargetBody* body, cr_m4x4 bodyToView) = 0;
		[[nodiscard]] virtual const ITargetBody* Body() const = 0;
	};

	[[nodiscard]] ROCOCO_DOLLS_API ITargetBodyView* CreateTargetBodyView();

	// ---- Names, as SEXML and panels give them ----

	[[nodiscard]] ROCOCO_DOLLS_API cstr VulnerableSpotName(EVulnerableSpot spot);
	// False, leaving spot as it was, if the name is not of a spot
	[[nodiscard]] ROCOCO_DOLLS_API bool TryParseVulnerableSpot(cstr name, OUT EVulnerableSpot& spot);
	[[nodiscard]] ROCOCO_DOLLS_API cstr AttackEntryName(EAttackEntry entry);
	[[nodiscard]] ROCOCO_DOLLS_API cstr ApproachPhaseName(EApproachPhase phase);
	[[nodiscard]] ROCOCO_DOLLS_API cstr ExchangePhaseName(EExchangePhase phase);
}
