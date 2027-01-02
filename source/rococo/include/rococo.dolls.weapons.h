// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once
#include <rococo.dolls.combat.h>
#include <rococo.strings.h>

// Weapons of the dolls: what a doll holds a weapon with and what the weapon must miss (the weapon hands and body capsules of a doll), the weapons, stances, guards and swings,
// the weapon's geometry, poses and the collision solver that keeps it out of the floor and the body, the boxer's footwork and the legwork of attacks, the fighter that picks moves,
// and the attack dummy with its vulnerable spots. Moved from the animatrix, whose Weapons mode is built on it. Implemented in rococo.dolls.weapons*.cpp, part of rococo.dolls
//
// Nothing here knows a bone name or a doll: bone names are strings the host gives from its configuration, such as the doll file of the animatrix.
// The SEXML parsing of those files stays with the host (animatrix.config.cpp)
// Positions are metres, times seconds. Facing space: x ahead of the fighter, towards the opponent, y to the fighter's left, z up from the floor

#ifndef ROCOCO_DOLLS_API
# define ROCOCO_DOLLS_API ROCOCO_API_IMPORT
#endif

namespace Rococo::Dolls::Weapons
{
	using Rococo::Strings::HString;

	enum
	{
		MAX_WEAPONS = 8,          // (Weapon ...) directives of a weapons file
		MAX_GUARDS = 32,          // (Guard ...) directives
		MAX_SWINGS = 32,          // (Swing ...) directives
		MAX_SWING_KEYS = 8,       // (Key ...) children of a (Swing ...)
		MAX_BODY_CAPSULES = 24    // (BodyCapsule ...) directives of a doll file
	};

	// ---- The Weapons mode: what of the doll holds a weapon and what the weapon must miss. From the doll file, as each doll has its own hands and body ----

	enum class EWeaponHand : int32
	{
		Left = 0,
		Right = 1
	};

	// What a body capsule of the doll stands for. The weapon is kept out of every capsule but those of the forearms, which hold it, and its hilt out of none of the arms
	enum class EBodyPart : int32
	{
		Pelvis = 0,
		Torso,
		Head,
		UpperArm,
		Forearm,
		Thigh,
		Shin,
		Count
	};

	// A hand that holds a weapon: (WeaponHand (Side Left|Right) ...) in the doll file. The arm is the LeftArm or RightArm chain of the (Doll ...)
	struct WeaponHandSettings
	{
		bool isDefined = false;
		HString clavicle;            // The bone that follows a far reach (IDollRig::SetLimbReachBones), or blank
		HString fingers;             // The finger chains that close round the grip, separated by semicolons, each 2 to 4 bones root first, listed from the index finger to the little finger, or blank
		HString thumb;               // The thumb chain, 2 to 4 bones root first, or blank
		Vec3 palmCentre{ 0, 0, 0 };  // The centre of the palm, in the space of the hand bone, metres. Used only by a hand without finger chains, whose grip point is PalmDepth plus the radius of the grip along PalmNormal from it
		Vec3 palmNormal{ 0, 0, 1 };  // Roughly the way the palm faces, in the space of the hand bone. The palm frame is built from the finger bones; this only picks which of its two faces is the palm
		float palmDepth = 0.015f;    // Metres from the finger bases to the skin of the palm: the axis of the grip is this plus the grip's radius off the palm
		// The grasp: the hand is turned so that the grip runs diagonally across the palm, from the base of the index finger towards the heel of the hand, and each finger joint closes until its phalanx touches the grip
		Degrees gripDiagonal{ 25.0f };   // The angle of the grip's axis from the knuckle line (index base to little finger base), turned towards the wrist on the little finger side
		float gripInset = 0.012f;        // How far towards the wrist from the base of the index finger the grip's axis crosses, metres
		float fingerRadius = 0.009f;     // The radius of the capsule of each phalanx, metres
		float tipLength = 0.8f;          // The length of the last phalanx of a chain, which has no child bone to end it, as a fraction of the phalanx before it
		Degrees fingerFlex[3] = { Degrees{ 90.0f }, Degrees{ 100.0f }, Degrees{ 80.0f } }; // The most each joint of a finger closes, root first. A fourth joint takes the third's limit
		Degrees thumbFlex[3] = { Degrees{ 40.0f }, Degrees{ 60.0f }, Degrees{ 80.0f } };   // The same for the thumb, which closes towards the grip
		Degrees thumbOpposition{ 50.0f };  // The most the base of the thumb swings across the palm, so the thumb wraps round the grip rather than lying along it
		Vec3 rest{ 0.05f, 0.2f, 0.95f }; // Where the hand goes when the weapon does not need it, such as on the hip, in her facing space (x ahead, y to her left, z up from the floor), metres
	};

	// A capsule of her body, from the origin of one bone to the origin of another, the same bone for a sphere, plus offsets in her model space, which do not turn with the bone
	struct BodyCapsuleSettings
	{
		HString name;
		EBodyPart part = EBodyPart::Torso;
		HString from;
		HString to;
		Vec3 fromOffset{ 0, 0, 0 };
		Vec3 toOffset{ 0, 0, 0 };
		float radius = 0.1f;
	};

	struct WeaponRigSettings
	{
		WeaponHandSettings hands[2];   // Indexed by EWeaponHand
		BodyCapsuleSettings capsules[MAX_BODY_CAPSULES];
		int32 capsuleCount = 0;
	};

	// ---- The Weapons mode: the weapons, guards and swings of a weapons file, such as content/animatrix/weapons.sexml, which a preset names with (Animatrix (WeaponsFile "<ping path>")) ----
	// Positions are in her facing space: x ahead of her, towards her opponent, y to her left, z up from the floor, metres, with her standing, before her stance lowers her

	enum class EWeaponMaterial : int32
	{
		Steel = 0,
		Wood = 1
	};

	// What a swing is doing, as the keys of the swing name it
	enum class ESwingPhase : int32
	{
		None = 0,       // Not swinging: in guard
		Approach,       // From the guard she was in to the guard the swing starts from
		WindUp,
		Strike,
		FollowThrough,
		Recovery        // Back to the guard she was in
	};

	// Where a hand holds a weapon, metres along it from its butt, the end opposite the point
	// Which way the thumb of a gripping hand points along the weapon
	enum class EGripThumb : int32
	{
		Point = 0,  // Towards the point, as a sword or a spear is held
		Butt = 1    // Towards the butt, as an icepick grip
	};

	struct WeaponGrip
	{
		EWeaponHand hand = EWeaponHand::Right;
		float along = 0;
	};

	// A weapon: a rod along its length, from the butt (0) to the point, with an optional crosspiece across it and a pommel sphere at the butt. The grips say which hands hold it and where
	struct WeaponSettings
	{
		HString name;
		EWeaponMaterial material = EWeaponMaterial::Steel;
		float length = 1.0f;
		float radius = 0.015f;
		float tipRadius = 0;      // The radius at the point, which the rod tapers to. 0 is the radius, no taper
		float crossAlong = 0;     // Where the crosspiece is, metres from the butt. Its length is 0 for none
		float crossLength = 0;
		float crossRadius = 0.01f;
		float pommelRadius = 0;   // 0 for none
		float handleLength = 0;   // The length from the butt that is wrapped, drawn darker. 0 for none
		float gripRadius = 0;     // The radius the hands close round. 0 is the radius of the rod as drawn where it is held (WeaponGripRadius)
		float mass = 0;           // Kilograms, for the physics of the AI mode. 0 is 1.2
		float balanceAlong = -1;  // Its centre of mass, metres from the butt. Below 0 is a third of its length
		EGripThumb thumbs[2] = { EGripThumb::Point, EGripThumb::Point }; // Indexed by EWeaponHand
		WeaponGrip grips[2];
		int32 gripCount = 0;
		bool isUnarmed = false;   // Unarmed combat: no held weapon or shield, kickboxing attacks
	};

	// How she stands in guard, for a guard that leads with her left foot. A guard that leads with the right foot is the mirror image, left for right
	struct WeaponStance
	{
		Vec3 leadFoot{ 0.22f, 0.15f, 0 };   // Her ankles on the floor, facing space. The z is ignored: the ankle stays as high as it is in the bind pose
		Vec3 rearFoot{ -0.24f, -0.17f, 0 };
		Degrees leadFootYaw{ 10.0f };     // The turn of each foot from straight ahead, anticlockwise seen from above
		Degrees rearFootYaw{ -35.0f };
		EWeaponHand lead = EWeaponHand::Left; // The leading foot
		float crouch = 0.06f;             // How far her pelvis sinks, metres, which bends her knees
		Degrees hipYaw{ -20.0f };         // Her hips turned from facing ahead, anticlockwise seen from above: a left lead blades her right side back
		Degrees twist{ 10.0f };           // The turn of her spine above the hips (IDollRig::SetBodyTwist)
		Degrees lean{ 0.0f };             // Her spine pitched forward (IDollRig::SetBodyLean)
		float kneePole = 0.5f;            // How far ahead of the leg the knees bend towards, metres
	};

	// A guard: where the weapon is held and how it points, and how she stands. Unset stance attributes take those of the (Stance ...)
	struct GuardSettings
	{
		HString name;
		HString weapons;          // The names of the weapons that use it, separated by spaces
		Vec3 hold{ 0.3f, -0.1f, 1.0f };   // The hold of the weapon, the middle of its grips, facing space
		Vec3 point{ 1, 0, 0 };    // The way its point goes
		Vec3 edge{ 0, 0, -1 };    // The way its edge faces, made perpendicular to the point
		EWeaponHand lead = EWeaponHand::Left;
		float crouch = 0;
		Degrees twist{ 0 };
		Degrees lean{ 0 };
		bool hasLead = false;
		bool hasCrouch = false;
		bool hasTwist = false;
		bool hasLean = false;
	};

	// Unarmed kickboxing attack type for a swing of an unarmed weapon
	enum class EUnarmedMove : int32
	{
		None = 0,
		StraightJab,
		Uppercut,
		LowKick,
		RoundhouseKick,
		HighKick
	};

	// A key of a swing: the weapon at a time, seconds from the start of the swing proper (after the approach to the From guard), and the phase the swing is in up to it
	struct SwingKey
	{
		float time = 0;
		ESwingPhase phase = ESwingPhase::Strike;
		Vec3 hold{ 0.3f, -0.1f, 1.0f };
		Vec3 point{ 1, 0, 0 };
		Vec3 edge{ 0, 0, -1 };
	};

	// A swing: from the guard she is in to the From guard, through the keys to the To guard at Duration, and back to her guard over Recovery
	struct SwingSettings
	{
		HString name;
		HString weapons;          // The names of the weapons that can make it, separated by spaces
		HString from;             // The guard it starts from, or blank for the guard she is in
		HString to;               // The guard it ends in, or blank for the guard she is in
		float approach = 0.3f;    // Seconds from her guard to the From guard, if they differ
		float duration = 0.6f;    // Seconds from the From guard to the To guard
		float recovery = 0.5f;    // Seconds back to her guard
		float lunge = 0;          // How far she steps forward at full extension, metres, eased in over the approach and the swing and out over the recovery
		float slide = 0;          // How far the weapon slides forward through her hands at full extension, metres: its grips move back along it by this, towards the butt
		Dolls::Combat::EAttackKind kind = Dolls::Combat::EAttackKind::Cut; // (Kind Cut|Thrust): how it strikes, for the AI's choice of attack
		Dolls::Combat::VulnerableSpotSet targets; // (Targets "Head Throat ..."): the spots of a target it is meant for. None is any
		float reach = 0;          // (Reach ...): how far ahead of her its striking point gets, standing, metres. 0 measures it from the Strike keys
		EUnarmedMove unarmedMove = EUnarmedMove::None; // For an unarmed weapon: which kickboxing move drives the limbs
		float frequency = 1.0f;   // Relative AI selection frequency (0..1; below 1 makes a move occasional, such as a high kick)
		bool buttStrike = false;  // (ButtStrike true): strikes with the butt end (along 0) rather than the tip or blade
		float maxRange = 0.0f;    // (MaxRange ...): furthest target distance (metres) at which AI chooses this swing; 0 is unlimited
		SwingKey keys[MAX_SWING_KEYS];
		int32 keyCount = 0;
	};

	// The scene of the Weapons mode, its own and not the track's
	struct WeaponArenaSettings
	{
		float cameraDistance = 3.0f;
		float cameraHeight = 1.1f;      // Metres above the floor the camera looks at
		Degrees cameraYaw{ 50.0f };     // From ahead of her, anticlockwise seen from above
		Degrees cameraPitch{ 8.0f };
		float floorSize = 8.0f;
		float clearance = 0.02f;        // The gap the solver keeps between the weapon and the floor or her body, metres
		int32 solverIterations = 8;
		float handClearance = 0.1f;     // The length of the weapon beyond the top grip that may touch her arms and hands, metres
		float cameraFollowHz = 0.8f;    // How quickly the camera follows the fighters, the natural frequency of a critically damped spring, Hz. 0 follows at once
	};

	// ---- The AI mode of the Weapons mode: boxer's footwork, a fighter that picks moves, physics of the arms and weapon, and the balance of her lower body. Set by the weapons file ----

	// The two sets of footwork
	enum class EFootworkSet : int32
	{
		Planted = 0, // Both feet flat, a wide braced base, the knees flexed to take momentum
		Arched = 1   // Up on the balls of the feet, bouncing lightly, for quick advances and retreats
	};

	// The moves the fighter can make
	enum class EFighterMove : int32
	{
		Hold = 0,        // Keep doing what she is doing
		Advance,         // A step-drag forward: the lead foot, then the rear
		Retreat,         // A step-drag back: the rear foot, then the lead
		Bob,             // A dip from the knees and hips
		WeaveLeft,       // A U shaped slip under and out to her left
		WeaveRight,
		SwitchFootwork,  // Planted to arched or arched to planted
		Swing,           // One of the weapon's swings
		ChangeGuard,     // One of the weapon's guards
		Count
	};

	// (Footwork ...): the boxer's footwork of the AI mode. Metres, seconds and degrees
	struct FootworkSettings
	{
		float plantedWidth = 0.06f;       // How much further out to its side each foot goes from the guard's stance, planted
		float plantedCrouch = 0.06f;      // How much further her pelvis sinks, planted
		float archedWidth = 0.0f;
		float archedCrouch = 0.02f;
		float heelLift = 0.045f;          // How high the heels rise, arched, at the ankle, the foot pivoting about its ball
		float ankleToBall = 0.14f;        // From the ankle to the ball of the foot along the floor
		float bounceHeight = 0.02f;       // The dip of the bounce, arched
		float bounceRate = 2.2f;          // Bounces a second
		float plantedStep = 0.12f;        // The length of a step-drag, planted
		float archedStep = 0.24f;
		float plantedStepSeconds = 0.5f;  // The time of a whole step-drag, both feet
		float archedStepSeconds = 0.26f;
		float stepLift = 0.035f;          // How high a stepping foot clears the floor
		float setBlendSeconds = 0.25f;    // The time constant of the change from one set to the other
		float bobDepth = 0.12f;
		float bobSeconds = 0.45f;
		Degrees bobLean{ 10.0f };         // Her spine pitches forward in a bob, at the bottom
		float weaveWidth = 0.14f;         // How far her body slips to the side in a weave
		float weaveDepth = 0.08f;         // And how far it dips under
		float weaveSeconds = 0.6f;
		Degrees weaveRoll{ 9.0f };        // Her spine rolls into the slip
		float maxTravel = 1.2f;           // How far she may go ahead of or behind the middle of the floor
	};

	// (FighterAI ...): the fighter that picks the moves of the AI mode. The weights are relative chances of each move when she decides
	struct FighterAISettings
	{
		uint32 seed = 1789;               // The seed of its random choices, so a run can be seen again. 0 takes a seed from the clock
		float minThink = 0.35f;           // Seconds from one decision to the next, at random between these
		float maxThink = 1.1f;
		EFootworkSet startFootwork = EFootworkSet::Arched;
		float weights[(int32)EFighterMove::Count] = { 2, 3, 3, 2, 1.5f, 1.5f, 1, 2, 1 }; // Indexed by EFighterMove
		float unarmedGuardSwitchMin = 1.5f; // Unarmed: seconds from one guard change to the next, at random between these. Armed fighters change guard only by the AI's choice
		float unarmedGuardSwitchMax = 3.0f;
		float unarmedGuardBlendSeconds = 0.80f; // Unarmed: seconds the eased blend would take to reach a guard in full. She sets off for another guard before then
		float unarmedGuardSwitchMinShare = 0.10f; // Unarmed: share of the blend toward a guard, 0.10 to 0.99, at which she sets off for another guard, at random between these
		float unarmedGuardSwitchMaxShare = 0.99f;
		float unarmedGuardMinSwitchSeconds = 0.70f; // Unarmed: shortest time a guard-hand blend runs before she may set off for another guard, seconds
		float unarmedGuardSpringHz = 1.8f;         // Unarmed: frequency of the critically damped spring that carries her guard hands toward the guard, hertz
		float unarmedOneTwoChance = 0.35f;         // Unarmed: chance that a jab the AI throws is the first blow of a one-two, the rear-hand cross following it
		float unarmedOneTwoJabSpeed = 1.35f;       // Unarmed one-two: how much faster the jab is thrown than a plain jab
		float unarmedOneTwoJabForce = 0.45f;       // Unarmed one-two: force of the jab, as a share of a plain jab. The jab is there to draw a guard, not to hurt
		float unarmedOneTwoCrossForce = 1.35f;     // Unarmed one-two: force of the cross, as a share of a plain punch
		float unarmedOneTwoCrossShare = 0.50f;     // Unarmed one-two: 0.50 launches the cross as the jab is back in guard; higher values delay the cross
		float unarmedOneTwoCrossSeconds = 0.18f;   // Unarmed one-two: seconds from the launch of the cross to its contact
		float unarmedOneTwoCrossRecovery = 0.24f;  // Unarmed one-two: seconds for the cross to return to the guard
		float unarmedOneTwoOpeningMetres = 0.09f;  // Unarmed one-two: how far the cross is aimed past a guard arm the jab moved, metres
		float unarmedJabRetractSeconds = 0.10f;    // Unarmed one-two: seconds, at normal swing speed, for the lead jab to return to guard after reaching full extension
		float unarmedRelaxMargin = 0.25f;         // Unarmed: metres beyond the guard distance at which she drops her arms to the relaxed hang. She raises them again inside the guard distance
		float unarmedRelaxSeconds = 0.45f;        // Unarmed: seconds to ease the relaxed twitches in or out
		float unarmedArmLagMinSeconds = 0.06f;    // Unarmed: seconds the second arm waits after the first before it follows a guard change or a drop or raise of the arms, at random between these
		float unarmedArmLagMaxSeconds = 0.20f;
		float unarmedArmSpringSpread = 0.15f;     // Unarmed: how far each arm's spring frequency differs from UnarmedGuardSpringHz, as a share of it, up to this
		float unarmedArmArcForward = 0.06f;       // Unarmed: metres a hand swings forward at the middle of a large guard change, drop or raise, so it moves on an arc
		float unarmedArmArcInward = 0.04f;        // Unarmed: metres a hand swings inward, toward her centre line, at the middle of such a change
		float unarmedArmArcSeconds = 0.45f;       // Unarmed: seconds the arc swing lasts after an arm sets off
		float unarmedFighterRelaxDelayMax = 0.35f; // Unarmed: seconds, up to this, by which a fighter's own timing holds back dropping or raising her arms out of range, so two fighters do not move together
		float unarmedFighterRelaxSpread = 0.08f;  // Unarmed: metres, up to this, by which a fighter's own timing moves the distances at which she drops and raises her arms
		float unarmedRelaxKickMargin = 0.70f;     // Unarmed: metres beyond the opponent's standing reach at which she may drop her arms relaxed, and taunt. Inside it she keeps her guard
		float unarmedTauntMinSeconds = 30.0f;      // Unarmed: seconds from the start of one taunt to the next, of any kind, at least
		float unarmedTauntCooldownMin = 14.0f;  // Unarmed: seconds from the end of one taunt to the next taunt being allowed, at random between these
		float unarmedTauntCooldownMax = 26.0f;
		float unarmedTauntChance = 0.06f;      // Unarmed: chance, each time the AI reconsiders while at range in guard, of starting a taunt once the cooldown is over. Armed fighters use 0.30
		float unarmedPunchBlockShare = 0.40f;      // Unarmed defence: chance of blocking a straight punch with a guard arm. The rest is split between slip and dodge
		float unarmedPunchSlipShare = 0.35f;       // Unarmed defence: chance of slipping a straight punch or uppercut
		float unarmedUppercutBlockShare = 0.55f;   // Unarmed defence: chance of blocking an uppercut
		float unarmedKickBlockShare = 0.30f;       // Unarmed defence: chance of blocking a kick
		float unarmedKickWeaveShare = 0.40f;       // Unarmed defence: chance of weaving under a kick
		float unarmedKickCounterChance = 0.45f;    // Unarmed defence: chance, after weaving or dodging a kick, of punching back as the kicker recovers
		float unarmedSlipDegrees = 18.0f;          // Unarmed slip: how far the torso turns off the line, degrees
		float unarmedSlipLeanDegrees = 6.0f;       // Unarmed slip: how far she leans, degrees
		float unarmedWeaveTurnDegrees = 12.0f;     // Unarmed weave: how far the torso turns, degrees
		float unarmedWeaveLeanDegrees = 14.0f;     // Unarmed weave: how far she leans forward, degrees
		float unarmedWeaveDrop = 0.10f;            // Unarmed weave: how far the pelvis drops so the knees bend, metres
	};

	// (ArmPhysics ...): the physics of her arms and the weapon. The guard or the swing and the solvers give the intention; the weapon and the masses of her hands and forearms, lumped
	// at the grips, are a rigid body driven towards it by stable PD muscles, so they lag, overshoot a little and keep correcting
	struct ArmPhysicsSettings
	{
		int32 substepHz = 360;            // Substeps a second, 240 to 1000
		float frequencyHz = 5.0f;         // The natural frequency of the muscles' response
		float dampingRatio = 0.55f;       // Below 1 overshoots a little
		float maxForce = 260.0f;          // Newtons
		float maxTorque = 70.0f;          // Newton metres
		float gravityFeedForward = 1.0f;  // The fraction of the weight the muscles carry before the PD
		float velocityFeedForward = 0.4f; // The fraction of the intention's own velocity the muscles chase: 0 lags most, 1 least
		float handMass = 1.2f;            // Kilograms of each gripping hand and forearm, at its grip
		bool inManualMode = false;        // Also run the physics when the AI is off
	};

	// (Balance ...): her lower body against the swing: the hips and lower torso turn against the angular momentum of the arms and weapon about the vertical,
	// and the pelvis shifts to keep her centre of mass over her feet
	struct BalanceSettings
	{
		float bodyMass = 58.0f;           // Kilograms of her body without the gripping hands and forearms
		float pelvisHeight = 0.95f;       // The height of her centre of mass standing, metres
		float trunkInertia = 1.6f;        // Kilogram square metres of her hips and lower torso about the vertical
		float counterFrequencyHz = 2.0f;  // The spring that brings the counter turn back
		float counterDampingRatio = 0.9f;
		Degrees maxCounterTurn{ 25.0f };
		float pelvisShiftSeconds = 0.12f; // The time constant of the shift of the pelvis
		float maxPelvisShift = 0.08f;     // Metres
		float footLength = 0.24f;         // Heel to toe, metres
		float footWidth = 0.09f;
		float heelToAnkle = 0.06f;        // From the back of the heel forward to the ankle
	};

	// (Dummy ...): the attack dummy of the Weapons mode, a wooden pell with a head, shoulders, arms and legs, in front of her along +x, facing her. Metres, degrees and hertz
	// What she fights in the Weapons mode: nothing, the attack dummy, or an opponent, a second doll that fights her as she fights it
	enum class ESparringMode : int32
	{
		None = 0,
		Dummy,
		Opponent,
		Count
	};

	struct DummySettings
	{
		ESparringMode mode = ESparringMode::Dummy; // At the start. (Mode None|Dummy|Opponent); (Shown false) is None. The panel's three way Dummy toggle sets it
		float distance = 2.6f;         // From the middle of the floor, where she starts, to its post
		float minDistance = 0.8f;      // The range of the panel's Dummy distance
		float maxDistance = 4.5f;
		float baseRadius = 0.28f;      // Its round foot
		float baseHeight = 0.06f;
		float hipHeight = 0.92f;       // The top of its legs
		float legSpread = 0.11f;       // Each leg's distance from the middle
		float legRadius = 0.05f;
		float waistRadius = 0.13f;
		float chestRadius = 0.17f;
		float shoulderHeight = 1.42f;
		float shoulderWidth = 0.42f;   // Shoulder to shoulder
		float armLength = 0.48f;
		float armRadius = 0.04f;
		float neckLength = 0.1f;
		float neckRadius = 0.05f;
		float headRadius = 0.11f;
		bool isMoving = false;         // It bobs and turns at the start. The panel's Moving toggles it
		float bobHeight = 0.05f;       // Up and down, either way
		float bobRate = 0.45f;         // Bobs a second
		Degrees turnAmplitude{ 25.0f }; // It turns this far either way about its post
		float turnRate = 0.18f;        // Turns a second
	};

	// (Attack ...): how the AI mode goes into an attack on the dummy: the entries and the charge (Dolls::Combat::CombatBalanceSettings), and how her legs and body carry each
	struct AttackSettings
	{
		Dolls::Combat::CombatBalanceSettings balance;
		float lungeCrouch = 0.12f;       // How much further her pelvis sinks at the full extension of a lunge
		Degrees lungeLean{ 12.0f };      // Her spine pitches forward this much into a lunge
		float lungeBodyShare = 0.6f;     // Her body goes this fraction of the lead foot's lunge, the rear foot anchored
		float lungePlantHoldSeconds = 0.18f; // After the lead foot lands a lunge, it stays planted this long, through the follow-through, before the recovery step back, seconds
		float stepBodyShare = 1.0f;      // And of an attacking step, the rear foot following
		float chargeStepSeconds = 0.2f;  // Each foot's quick step as she charges, arched
		float chargeStepLift = 0.06f;
		Degrees chargeLean{ 8.0f };      // Her spine pitches forward at full charge speed
		float brakeCrouch = 0.08f;       // Her pelvis sinks this much as she brakes at full deceleration, to absorb her momentum
		Degrees brakeLean{ 6.0f };       // And her spine pitches back this much
		float brakeWidth = 0.05f;        // Her feet go this much wider to brace
		float minStandOff = 1.0f;        // The closest she goes to the dummy's post, metres
		float maxAimShift = 0.18f;       // The most the strike is raised, lowered or moved aside to meet its spot, metres
		float thrustMaxAimShift = 0.38f; // The same for an armed thrust, which may also have to make up the dip of her lunge and brake, metres
		Degrees aimAngle{ 75.0f };       // The most an armed strike is turned about the grip to bring its point or edge to a spot above or below its authored line
		float centreOfMassHeight = 0.95f; // For the limit of her braking (Maths::Physics::GetMaxBalancedAcceleration)
		float supportAhead = 0.32f;      // From her centre of mass to the toes of her lead foot as she brakes
	};

	struct WeaponsSettings
	{
		WeaponSettings weapons[MAX_WEAPONS];
		int32 weaponCount = 0;
		WeaponStance stance;
		GuardSettings guards[MAX_GUARDS];
		int32 guardCount = 0;
		SwingSettings swings[MAX_SWINGS];
		int32 swingCount = 0;
		WeaponArenaSettings arena;
		FootworkSettings footwork;
		FighterAISettings fighter;
		ArmPhysicsSettings armPhysics;
		BalanceSettings balance;
		DummySettings dummy;                         // (Dummy ...)
		AttackSettings attack;                       // (Attack ...)
		Dolls::Combat::GazeScheduleSettings gaze;    // (Gaze ...): how often her eyes pick a spot of the dummy
		Dolls::Combat::ExchangeSettings exchange;    // (Exchange ...): sequences of attacks on the spot she looks at, withdrawal, and the wait by aggression
		Dolls::Combat::ParrySettings parry;          // (Parry ...): parries from an active guard, the forced guard of a parried attacker, and hits
	};

	// ---- rococo.dolls.weapons.cpp: the geometry, the guards, the swings and the collision solver of the Weapons mode, apart from any scene ----

	// A weapon in a space: its hold, the middle of its grips, and its turn. The weapon's own axes are its edge (x), its flat (y) and its point (z)
	struct WeaponPose
	{
		Vec3 hold{ 0, 0, 0 };
		Quat rotation;
	};

	// The middle of the grips, metres from the butt, or half the length for a weapon with no grips
	[[nodiscard]] ROCOCO_DOLLS_API float WeaponHoldAlong(const WeaponSettings& weapon);

	// The pose with the hold at hold, the point along point and the edge as near edge as it can be, perpendicular to the point. False if point is zero or edge is parallel to it and no other way serves
	[[nodiscard]] ROCOCO_DOLLS_API bool TryMakeWeaponPose(cr_vec3 hold, cr_vec3 point, cr_vec3 edge, WeaponPose& pose);

	// The weapon's space to the pose's space: the weapon's axes, and its origin at the hold, so that a point of the weapon is (x, y, metres along from the butt minus WeaponHoldAlong)
	[[nodiscard]] ROCOCO_DOLLS_API Matrix4x4 WeaponPoseMatrix(const WeaponPose& pose);

	// The point of the weapon at metres along from its butt, on its axis, in the space of the frame
	[[nodiscard]] ROCOCO_DOLLS_API Vec3 WeaponPointAt(const WeaponSettings& weapon, cr_m4x4 frame, float along);

	// The radius the hands close round: (GripRadius ...) of the weapon, else the radius of its handle as drawn, else its radius
	[[nodiscard]] ROCOCO_DOLLS_API float WeaponGripRadius(const WeaponSettings& weapon);

	// True if the name is one of the names of the list, separated by spaces or commas
	[[nodiscard]] ROCOCO_DOLLS_API bool IsNamedIn(cstr nameList, cstr name);

	// The index of the weapon or guard of the name, or -1
	[[nodiscard]] ROCOCO_DOLLS_API int32 FindWeapon(const WeaponsSettings& weapons, cstr name);
	[[nodiscard]] ROCOCO_DOLLS_API int32 FindGuard(const WeaponsSettings& weapons, cstr name);

	// The stance of the guard: that of (Stance ...), mirrored for a right lead, with what the guard sets of its own
	ROCOCO_DOLLS_API void ResolveGuardStance(const WeaponsSettings& weapons, const GuardSettings& guard, WeaponStance& stance);

	// The pose of the weapon in the guard, facing space, lowered by the crouch of her stance
	[[nodiscard]] ROCOCO_DOLLS_API bool TryGetGuardPose(const GuardSettings& guard, float crouch, WeaponPose& pose);

	struct SwingSample
	{
		WeaponPose pose;
		ESwingPhase phase = ESwingPhase::None;
		bool isFinished = false;   // The time is past the recovery: the pose is her guard
	};

	// The pose of the weapon at seconds into the swing, facing space: positions on a Catmull-Rom spline through the keys, turns slerped between them. guard is the pose she swings from, and recovers to unless the swing has a To guard,
	// from and to are the poses of its From and To guards, or nullptr for her guard. The holds of the keys are lowered by the crouch, as the guards' are
	ROCOCO_DOLLS_API void SampleSwing(const SwingSettings& swing, const WeaponPose& guard, const WeaponPose* from, const WeaponPose* to, float crouch, float seconds, SwingSample& sample);

	// The seconds of the whole swing, from her guard back to it
	[[nodiscard]] ROCOCO_DOLLS_API float SwingTotalSeconds(const SwingSettings& swing, bool hasApproach);

	enum class EWeaponPart : int32
	{
		Rod = 0,
		Cross = 1,
		Pommel = 2
	};

	// A part of the weapon as a capsule, a to b, of the radius. A pommel is a sphere, a equal to b. alongA and alongB are the metres from the butt of the ends of a Rod
	struct WeaponSegment
	{
		Vec3 a{ 0, 0, 0 };
		Vec3 b{ 0, 0, 0 };
		float radius = 0;
		EWeaponPart part = EWeaponPart::Rod;
		float alongA = 0;
		float alongB = 0;
	};

	// The parts of the weapon in the frame (WeaponPoseMatrix of its pose): the rod, then the crosspiece and the pommel if it has them. Returns how many, at most 3
	ROCOCO_DOLLS_API int32 GetWeaponSegments(const WeaponSettings& weapon, cr_m4x4 frame, WeaponSegment* segments, int32 capacity);

	// A capsule of her body, world space
	struct BodyCapsule
	{
		Vec3 a{ 0, 0, 0 };
		Vec3 b{ 0, 0, 0 };
		float radius = 0;
		EBodyPart part = EBodyPart::Torso;
	};

	// Where the solver pushed the weapon out: the point of the weapon, the way it was pushed and how deep it was. capsule is the index of the body capsule, or -1 for the floor
	struct WeaponContact
	{
		Vec3 point{ 0, 0, 0 };
		Vec3 normal{ 0, 0, 1 };
		float depth = 0;
		int32 capsule = -1;
	};

	struct WeaponSolveResult
	{
		int32 iterations = 0;
		int32 contactCount = 0;    // Contacts written, at most the capacity
		float firstDepth = 0;      // The deepest penetration of the pose as it was given, metres, 0 if none
		float residualDepth = 0;   // The deepest left when the solver stopped, 0 if none
	};

	// Pushes the weapon out of the floor (z = floorZ) and the capsules, keeping clearance: each iteration takes the deepest penetration and turns the weapon about its hold, so the hands keep their grips,
	// to lift that point out, or, for a point near the hold or after half the iterations, moves it bodily. The rod is tested against the capsules only beyond handClearance past its top grip, and from the butt to there against the trunk (pelvis, torso, head) only, and no part against forearms;
	// the crosspiece and pommel are not tested against the arms. Reaching the pose matters less than not penetrating: the frame is changed in place
	ROCOCO_DOLLS_API WeaponSolveResult ResolveWeaponCollisions(const WeaponSettings& weapon, Matrix4x4& frame, const BodyCapsule* capsules, int32 capsuleCount, float floorZ, const WeaponArenaSettings& arena, WeaponContact* contacts, int32 contactCapacity);

	// Keeps both grips of a two handed weapon in front of her trunk, before the arm IK: a grip inside a trunk capsule (pelvis, torso, head), or behind the middle of the trunk within its width and not above her shoulders,
	// is brought forward by turning the weapon about the upright through the other grip, to its own side, or by moving the weapon forward bodily if both grips fail or turning cannot. Returns how many times it moved the weapon
	ROCOCO_DOLLS_API int32 KeepWeaponGripsInFront(const WeaponSettings& weapon, Matrix4x4& frame, const BodyCapsule* capsules, int32 capsuleCount, float clearance);

	// The lowest point of the weapon's surface, world z
	[[nodiscard]] ROCOCO_DOLLS_API float WeaponLowestPoint(const WeaponSettings& weapon, cr_m4x4 frame);

	[[nodiscard]] ROCOCO_DOLLS_API cstr SwingPhaseName(ESwingPhase phase);
	[[nodiscard]] ROCOCO_DOLLS_API cstr BodyPartName(EBodyPart part);

	// ---- rococo.dolls.weapons.footwork.cpp ----

	// What the footwork does to her this frame, added to the guard's stance. Facing space, metres
	// Sources of the body shift of one footwork update, for the combat log only
	enum class EFootworkLog : int32
	{
		Charge = 0,
		ChargeBraking,
		ChargeClamp,
		ApproachStep,
		EntryLunge,
		EntryRecovery,
		Advance,
		Retreat,
		Weave,
		Vertical,
		Reset,
		Count
	};
	constexpr int32 FOOTWORK_LOG_COUNT = (int32)EFootworkLog::Count;

	struct FootworkPose
	{
		Vec3 leadFootShift{ 0, 0, 0 };   // Added to the lead ankle: the travel, the step and, in z, the lift of a stepping foot
		Vec3 rearFootShift{ 0, 0, 0 };
		float spread = 0;                // Each foot moves this much further out to its own side
		float heelLift = 0;              // How high both heels are raised at the ankle, pivoting about the balls of the feet
		Vec3 bodyShift{ 0, 0, 0 };       // Added to her model and carried by the weapon's intention: the travel, the bob, the weave, the bounce and the extra crouch (negative z)
		Degrees leanForward{ 0 };        // Added to the stance's lean
		Degrees rollLeft{ 0 };           // The roll of her spine to her left
		float arched = 0;                // 0 planted, 1 arched, between while it changes
		EFootworkSet set = EFootworkSet::Planted;
		EFighterMove move = EFighterMove::Hold; // The footwork move under way, or Hold
		Dolls::Combat::EAttackEntry entry = Dolls::Combat::EAttackEntry::StandStill; // The legwork of an attack under way, StandStill for none
		bool isAttacking = false;        // An attacking step or lunge is under way
		bool isCharging = false;         // She runs in
		bool isBraking = false;          // She brakes a charge into a planted base
		float speed = 0;                 // Of her body forward, metres a second
		Vec3 logShift[FOOTWORK_LOG_COUNT] = {}; // Diagnostic: this update's change of bodyShift by source, metres in facing space
		Vec3 logPreviousBody{ 0, 0, 0 }; // Diagnostic: the body shift this update's logShift starts from
		float logTravel = 0;             // Diagnostic: travel when this pose was made, metres
		bool logSwinging[2] = {};        // Diagnostic: lead and rear foot are in a step
		float logStepPhase[2] = {};      // Diagnostic: 0 to 1 through the current step of the lead and rear foot
		float logStride[2] = {};         // Diagnostic: planned length of that step, metres
	};

	// The boxer's footwork of the AI mode, a system of its own: the two sets, the step-drags, the bounce, the bobs and the weaves. One move at a time
	ROCOCO_INTERFACE IBoxerFootwork
	{
		// Back to the middle of the floor, standing still in the set
		virtual void Reset(EFootworkSet set) = 0;
		virtual void SetFootwork(EFootworkSet set) = 0;
		[[nodiscard]] virtual EFootworkSet Footwork() const = 0;
		// Starts Advance, Retreat, Bob, WeaveLeft or WeaveRight. False if a move is under way or the move is not one of the footwork's
		[[nodiscard]] virtual bool TryStart(EFighterMove move) = 0;
		[[nodiscard]] virtual bool IsBusy() const = 0;
		// How far she has travelled forward from the middle of the floor, metres
		[[nodiscard]] virtual float Travel() const = 0;
		// Her body's speed forward, metres a second
		[[nodiscard]] virtual float Speed() const = 0;
		// How far behind (negative) and ahead of the middle of the floor she may travel, as the dummy allows
		virtual void SetTravelLimits(float behind, float ahead) = 0;
		// The legwork of an attack, timed to its strike: Step, a step-drag forward by metres whose lead foot lands as the strike does, at strikeSeconds, and the rear foot follows over the recovery;
		// Lunge, the lead foot driving forward by metres, the knees deep and her trunk leaning, the rear foot anchored, landing at strikeSeconds, then back to guard over recoverySeconds. StandStill starts nothing and is true.
		// False if a move is under way or she is charging
		[[nodiscard]] virtual bool TryStartAttackEntry(Dolls::Combat::EAttackEntry entry, float metres, float strikeSeconds, float recoverySeconds) = 0;
		// The charge: her body runs forward at speed, metres a second, the feet in quick alternating steps under it. Braking, she plants a wide base, sinks and leans back by the deceleration,
		// and her feet stop where she will. Speed 0 and not braking ends the charge, her feet closing under her
		virtual void SetCharge(float speed, float deceleration, bool isBraking) = 0;
		virtual void Update(float dt, OUT FootworkPose& pose) = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_DOLLS_API IBoxerFootwork* CreateBoxerFootwork(const FootworkSettings& settings, const AttackSettings& attack);

	// ---- rococo.dolls.weapons.dummy.cpp ----

	// The attack dummy of the Weapons mode: where it stands, how it bobs and turns, and its vulnerable spots, live in world space, for her eyes and the AI's attacks (Dolls::Combat::ITargetBody).
	// Its dummy space has its post on the floor at the origin, +x the way it faces, towards her, +y its own left, z up. The mesh is the stage's
	ROCOCO_INTERFACE IAttackDummy : public Dolls::Combat::ITargetBody
	{
		virtual void Free() = 0;
		// Its clocks back to the start: standing straight at its height
		virtual void Reset() = 0;
		// Clamped to the settings' MinDistance and MaxDistance
		virtual void SetDistance(float metres) = 0;
		[[nodiscard]] virtual float Distance() const = 0;
		virtual void SetMoving(bool isMoving) = 0;
		[[nodiscard]] virtual bool IsMoving() const = 0;
		virtual void Advance(float dt) = 0;
		// Dummy space to world, this frame
		[[nodiscard]] virtual Matrix4x4 DummyToWorld() const = 0;
		// A spot in dummy space, for the marks of the mesh. False if the index is not of a spot
		[[nodiscard]] virtual bool TryGetLocalSpot(Dolls::Combat::TargetSpotIndex index, OUT Dolls::Combat::VulnerableSpot& spot) const = 0;
	};

	[[nodiscard]] ROCOCO_DOLLS_API IAttackDummy* CreateAttackDummy(const DummySettings& settings);

	// What the fighter knows when it decides
	struct FighterSense
	{
		float travel = 0;           // From the middle of the floor, metres
		float maxTravel = 1.0f;
		bool isFootworkBusy = false;
		bool isSwinging = false;
		int32 swingChoices = 0;
		int32 guardChoices = 0;
	};

	// A decision: the move, and for Swing or ChangeGuard the index of the swing or guard among the weapon's
	struct FighterDecision
	{
		EFighterMove move = EFighterMove::Hold;
		int32 choice = -1;
	};

	// The fighter of the AI mode: a random scheduler of moves, seeded so that a run repeats
	ROCOCO_INTERFACE IFighterAI
	{
		virtual void Reset() = 0;
		// Advances its clock, and when a decision is due and the move can start, decides. Otherwise Hold
		[[nodiscard]] virtual FighterDecision Think(float dt, const FighterSense& sense) = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_DOLLS_API IFighterAI* CreateFighterAI(const FighterAISettings& settings);

	[[nodiscard]] ROCOCO_DOLLS_API cstr FootworkSetName(EFootworkSet set);

	[[nodiscard]] ROCOCO_DOLLS_API cstr FighterMoveName(EFighterMove move);
}
