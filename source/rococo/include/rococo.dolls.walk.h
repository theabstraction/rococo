#pragma once
#include <rococo.dolls.ik.h>

// Procedural walking for dolls: a gait that is a small state machine and solver, not a walk animation. Implemented in rococo.dolls.walk.cpp, part of rococo.dolls. It was prototyped in Sexy as T3D.Walk (t3d.walk.sxy)
//
// The walker knows no bone names. It is given two legs, two bone chains such as "thigh_l calf_l foot_l", and optionally arms that swing, and it measures them at the bind pose of the skeleton. Any two legged doll walks.
// Each frame (IDollWalker::Advance) it moves the body over the floor (IDollFloorQuery), plants and swings the feet, and drives the legs and free arms through limb targets of the doll's rig (IDollRig::SetLimbTarget, SetLimbEndOrientation).
// The host puts the body at IDollWalker::Model() before the rig is solved. IDollHouse does all of this for an entity (StartWalk), and HV can use a walker with its own rig and floor directly.
//
// The rules:
//  - A planted foot is pinned in world space, position and heading, while the body moves over it, so it never slides.
//  - Only one foot swings at a time. When the body moves, the foot behind the other along the heading swings once it is triggerMetres behind its place under the hip, or turnTriggerMetres from that place,
//    or turned more than maxFootTwist from the body's heading. A foot its leg can hardly reach (forcedStepReach) steps first whatever the rules say. Both feet are planted for doubleSupportSeconds between steps.
//  - The swinging foot aims half a stride ahead of where the body will be when it lands, on the floor, re-aiming until 75% of the swing. It lifts liftMetres along a sine arc, rising early when it steps up and dropping late when it steps down.
//  - When the body stops, feet that are more than settleMetres from their places step into them, so the doll ends standing with its feet together.
//  - The pelvis follows the floor of the stance feet less crouchMetres, bobs at mid swing, shifts towards the stance foot, and drops so each leg reaches its foot. It rises smoothly and drops at once. A planted leg near the end of its reach, or one that would pull the pelvis down too far, slows the body (the leash).
//    A planted foot behind the body that its leg cannot reach raises its heel, turning about the ball up to toeOffPitch, before the pelvis drops for it.
//  - Each foot lands on its own line, under its hip, or with WalkSettings.tightrope on the centre line of the body, one foot directly in front of the other. Standing, and strafing, the feet keep their own lines.
//  - Feet planted on a slope align to the floor normal within the ankle limits. A swinging foot rolls: toes down as it pushes off (toeOffPitch), toes up before it lands (heelStrikePitch), and after touchdown it eases flat onto the floor (footSettleRate).
//  - The facing (WalkIntent.facing) may differ from the travel: the stride then runs along the travel, the leading foot of a sideways step reaching out and the trailing one closing up beside it, never crossing (footClearanceMetres),
//    backwards steps land ball first, and the knees point along the facing. With no speed and a facing to turn to the doll turns on the spot in pivot steps.
//  - Asked for more than runThresholdSpeed, the walk blends into a run: shorter, longer, higher swings, and the next foot lifts before the swinging one lands, so both feet are in the air (the flight), the pelvis lowest at mid stance.
//  - Landing from flight, a step down or a host's NotifyLanding dips the pelvis on a damped spring. The torso leans into acceleration and banks into turns (IDollRig::SetBodyLean on the spine of SetLeanSpine).
//  - Free arms swing against the leg on their side, hung from the shoulder as the torso leans and banks: their targets are fixed to the bone that carries the arm (IDollRig::SetLimbTargetOnBone), so they ride the lean.
//  - The posture of the rig (IDollRig::SetPosture) scales the speed by IDollRig::PostureSpeedFraction: a crouching doll walks slower, and lower, as the rig drops its pelvis over the walk's feet, and does not run; a seated doll stops.
//    An arm the host is using (SetArmBusy, which IDollHouse sets itself when a script gives the arm a target) is left to the host.
//  - Stairs: a step onto a floor stairMinRiseMetres or more above or below the foot's own is a stair step. The stride shortens (stairStrideFraction) and the body slows with it, the swinging foot lifts higher (stairLiftExtraMetres) and earlier going up,
//    its landing moves so the whole sole is on one tread, and a swinging heel or ball that would clip a riser or a step's nose is lifted clear of it. The torso pitches forward climbing (stairLeanUp) and leans back a little descending (stairLeanDown).
//    No heel or ball goes below its floor: WalkReport.worstSolePenetration measures it.
//
// Conventions as in rococo.dolls.ik.h: world space metres, Z up. Angles are Degrees, rates are per second (a rate r closes the fraction 1 - exp(-r dt) of a gap each frame, 0 is instant).
// The body frame of the walker is x forward (the rig's model forward), y left, z up, from the model origin, which is on the floor under the doll.

namespace Rococo::Dolls
{
	// A foot, or a leg or arm by its side. None while no foot swings
	enum class EWalkSide : int32
	{
		None = 0,
		Left = 1,
		Right = 2
	};

	// What the walker is doing. Off: not walking. Standing: both feet planted and in place. Walking: the body wants to move. Settling: the body has stopped and a foot is stepping into place.
	// EasingIn: just started, the legs are easing onto the walker's feet (HandSettings.limbBlendRate), and the body waits for them before it moves, so no foot slides
	enum class EWalkState : int32
	{
		Off = 0,
		Standing = 1,
		Walking = 2,
		Settling = 3,
		EasingIn = 4
	};
}

namespace Rococo::Dolls::IK
{
	struct WalkSettings
	{
		// ---- Pace ----
		float speed = 0.9f;                   // The fastest walk, metres a second. SetIntent asks for a speed up to this
		float stepSeconds = 0.5f;             // How long a foot swings
		float doubleSupportSeconds = 0.06f;   // How long both feet stay planted between steps
		float maxStepMetres = 0.6f;           // The longest stride. The speed is capped at maxStepMetres / (stepSeconds + doubleSupportSeconds)
		float acceleration = 1.5f;            // Metres a second a second, speeding up and slowing down
		Degrees turnRate{ 120.0f };           // How fast the heading turns towards the direction asked for, degrees a second
		Degrees turnSlowdown{ 60.0f };        // The body slows smoothly as the direction asked for turns away from the heading, and stands to turn when it is this far off or more. 90 or more: the speed only falls as the cosine of the angle

		// ---- When a foot steps ----
		float triggerMetres = 0.04f;          // Moving, the trailing foot swings once it is this far behind its place under the hip
		float turnTriggerMetres = 0.15f;      // Or once it is this far from its place, seen from above, as the body turns
		Degrees maxFootTwist{ 35.0f };        // Or once the body's heading has turned this far from the heading of the planted foot
		float settleMetres = 0.04f;           // Stopped, a foot further than this from its place steps into it
		float forcedStepReach = 0.8f;         // A planted foot further from under its hip than this fraction of the leg's reach steps first, whatever the rules say
		float leashStartReach = 0.4f;         // A planted foot this fraction of its leg's reach from under its hip starts to slow the body...
		float leashEndReach = 0.55f;          // ...which stops at this fraction until the other foot steps
		float leashStartDropMetres = 0.025f;  // And a planted foot to the side of its hip whose leg would pull the pelvis this far below its natural height, with its heel raised, starts to slow the body...
		float leashEndDropMetres = 0.055f;    // ...which stops at this drop. The drop counts by how much the foot is to the side rather than behind (the sine of its angle from the heading), or turned from the heading (up to maxFootTwist), so it holds the body back in a sharp turn and leaves the stride alone

		// ---- Body ----
		float liftMetres = 0.08f;             // How high a swinging ankle lifts at mid swing on the flat
		float crouchMetres = 0.03f;           // How far the pelvis is below standing height while walking
		float bobMetres = 0.015f;             // How far the pelvis rises at mid swing
		float shiftMetres = 0.03f;            // How far the pelvis shifts towards the stance foot at mid swing. The share of it that the feet's tightrope puts on the line goes to the hips alone, the upper body staying over the line
		float pelvisForwardMetres = 0.0f;     // How far the pelvis, and the body above it, sits ahead of its place over the feet along the heading when walking, -0.3 to 0.3 m. The feet still land about the root, so the centre of gravity moves ahead of them. It fades in with the speed as walkLean does: none standing, so she stands balanced, all of it by 0.2 m/s, back when backpedalling, none strafing, and half as much again running
		float legStretch = 0.97f;             // The reach of a leg as a fraction of its length at the bind pose, hip to ankle
		float riseRate = 10.0f;               // How fast the pelvis rises. It drops at once, so a leg can always reach
		float maxPelvisDropMetres = 0.2f;     // The pelvis drops at most this far below the lower stance floor less crouchMetres
		float kneePoleMetres = 0.6f;          // The knees bend towards a point this far ahead of the middle of each leg
		float maxStepUpMetres = 0.5f;         // Floors more than this above the stance floor are not stepped onto, nor more than maxStepDownMetres below it
		float maxStepDownMetres = 0.8f;

		// ---- Feet ----
		bool orientFeet = true;               // True: the walker turns the feet (SetLimbEndOrientation), with the heading of the foot, the floor and the roll. False: the feet are left as the leg IK leaves them
		bool alignToFloor = true;             // True: planted feet align to the floor normal, within maxAnklePitch and maxAnkleRoll. False: feet stay flat, level with the world
		Degrees maxAnklePitch{ 25.0f };       // The most a foot pitches (toes up or down) to lie on a slope. 0 keeps feet flat
		Degrees maxAnkleRoll{ 15.0f };        // The most a foot rolls to its side to lie on a slope. 0 keeps feet flat across a slope
		Degrees toeOffPitch{ 20.0f };         // How far the toes point down as the foot pushes off, early in the swing, the foot turning about the ball
		Degrees heelStrikePitch{ 15.0f };     // How far the toes point up as the heel strikes, at the end of the swing, the foot turning about the heel
		float footSettleRate = 12.0f;         // How fast a landed foot eases from heel strike flat onto the floor, and how fast a planted foot follows changes of its floor's alignment
		float tightrope = 0.0f;               // 0 to 1: how far the feet are brought in from their own sides towards the centre line walking forwards or backwards. 0 each foot lands on its own line, under its hip. 1 they land one directly in front of the other, as on a tightrope or a catwalk, the swinging foot bowing out to pass the planted one, and the hips taking the pelvis shift towards the stance foot alone (IDollRig::SetHipSway), so the torso, arms and head stay level over the line. Less as the travel turns sideways, and none standing still, so a stop opens the feet out to their hip width again

		// ---- Arms ----
		float armSwingMetres = 0.15f;         // How far a free hand swings forwards and back against the foot on its side
		float armHangFraction = 0.8f;         // How far below the shoulder a free hand hangs, as a fraction of the arm's length
		float armOutwardsMetres = 0.12f;      // How far out to its side a free hand hangs

		// ---- Any direction: strafing and backpedalling (WalkIntent.facing) and turning on the spot ----
		float strafeSpeedFraction = 0.6f;     // The fastest walk sideways, as a fraction of speed. Between, the fastest speed blends by the direction of travel relative to the facing
		float backpedalSpeedFraction = 0.55f; // The fastest walk backwards, as a fraction of speed
		float footClearanceMetres = 0.06f;    // With a facing (WalkIntent.facing), the least gap across the facing between the ankles: a foot never lands nearer the other foot's side than this, so strafing and backpedalling feet never cross
		float strafeSwingOutMetres = 0.03f;   // Stepping sideways the swinging foot arcs this far out from the other foot at mid swing
		Degrees ballStrikePitch{ 10.0f };     // Stepping backwards a foot lands ball first, toes down by this, then the heel lowers. Toe off and heel strike fade as the travel turns sideways, and fade out backwards
		Degrees pivotTurnRate{ 120.0f };      // How fast the facing turns while the body is nearly still (under 0.2 m/s), as when turning on the spot. With a facing the turn also waits for a planted foot twisted more than twice maxFootTwist from it to step

		// ---- Running: asked for more than runThresholdSpeed, the gait blends to a run with a flight phase (both feet in the air) ----
		float runThresholdSpeed = 1.8f;       // A speed asked for above this runs, if the travel is within 25 degrees of the facing. Below it the walk is capped at speed
		float runSpeed = 3.0f;                // The fastest run, metres a second
		float runStepSeconds = 0.42f;         // How long a foot swings when running
		float runFlightSeconds = 0.1f;        // How long both feet are in the air between steps when running fully: the next foot lifts this long before the swinging one lands
		float runMaxStepMetres = 1.1f;        // The longest stride running. The run's speed is capped at runMaxStepMetres / (runStepSeconds - runFlightSeconds)
		float runLiftMetres = 0.16f;          // How high a swinging ankle lifts when running
		float runCrouchMetres = 0.06f;        // How far the pelvis is below standing height when running
		float runBounceMetres = 0.05f;        // The pelvis rises and falls this much, top to bottom, highest in flight and lowest at mid stance
		float runAcceleration = 3.0f;         // Metres a second a second when running
		float runBlendRate = 3.0f;            // How fast the gait blends between walking and running, per second
		float runArmSwingMetres = 0.28f;      // Running, the hands pump further and hang higher, the elbows bent
		float runArmHangFraction = 0.55f;
		float runLandingImpact = 0.6f;        // Landing from flight compresses the pelvis as an impact of this many metres a second does (NotifyLanding), times the run blend

		// ---- Landing: an impact (NotifyLanding, a step down more than autoLandingDropMetres, or a landing from flight) dips the pelvis on a damped spring ----
		float landingDipMetres = 0.05f;       // The deepest dip for each metre a second of impact speed...
		float maxLandingDipMetres = 0.2f;     // ...up to this
		float landingStiffness = 150.0f;      // The spring: its stiffness, per second per second, and its damping, per second. 150 and 16 recover in about half a second with little overshoot
		float landingDamping = 16.0f;
		float autoLandingDropMetres = 0.12f;  // A foot landing more than this below the floor it left is an impact of the speed of a fall from the height above it

		// ---- Torso lean, applied by the rig to the spine of IDollRig::SetLeanSpine ----
		Degrees leanPerAcceleration{ 3.0f };  // Pitch forward for each metre a second a second of acceleration along the facing; braking pitches back
		Degrees runLean{ 8.0f };              // Pitch forward when running fully
		Degrees walkLean{ 0.0f };             // Pitch forward when walking, -20 to 30 degrees: none standing, all of it by WALK_LEAN_FULL_SPEED (0.2 m/s), backwards when backpedalling, none strafing, blending into runLean as the gait runs
		Degrees bankPerAcceleration{ 4.0f };  // Roll into the turn for each metre a second a second of acceleration across the facing, such as the centripetal speed times turn rate
		Degrees maxLeanPitch{ 30.0f };        // The most the torso pitches, 0 to 45 degrees
		Degrees maxLeanRoll{ 10.0f };
		float leanRate = 5.0f;                // How fast the lean follows its goal, per second

		// ---- Stairs: a step to a floor at least stairMinRiseMetres above or below the foot's own (up to maxStepUpMetres and maxStepDownMetres) ----
		float stairMinRiseMetres = 0.06f;     // The least rise or drop of a step that counts as a stair
		float stairStrideFraction = 0.6f;     // On stairs the stride, and the speed with it, is this fraction of that on the flat
		float stairLiftExtraMetres = 0.05f;   // A swinging foot lifts this much higher stepping up, half of it stepping down, and rises earlier stepping up
		Degrees stairLeanUp{ 6.0f };          // The torso pitches forward this much climbing...
		Degrees stairLeanDown{ 3.0f };        // ...and back this much descending, on top of the lean of acceleration
		float stairBlendRate = 4.0f;          // How fast the stair gait blends in and out, per second

		// ---- Looking round with a facing (WalkIntent.facing): a first person body whose view turns with the mouse ----
		Degrees facingDeadZone{ 0.0f };       // While the body is nearly still, a facing within this of the heading is a turn of the head: the body keeps its heading and its feet stay put. Once the facing is further than this the body turns to it,
		                                      // and keeps turning until it faces it (within a degree) and the facing has stopped turning. Moving, the body always turns to the facing. 0 turns the body to every change of facing, 0 to 89 degrees
		Degrees maxTorsoTwist{ 0.0f };        // The torso twists to the facing (IDollRig::SetBodyTwist on the lean spine) by the facing's angle beyond the dead zone, up to this much, eased at torsoTwistRate, so the shoulders and arms are never more than the dead zone from a view
		                                      // that turns faster than the feet and pelvis can, or while they catch up. 0 keeps the torso with the pelvis, 0 to 120 degrees
		float torsoTwistRate = 60.0f;         // How fast the torso twist eases to its goal, per second
	};

	// What the host wants the body to do. The walker steers towards it
	struct WalkIntent
	{
		Vec3 direction{ 1, 0, 0 };  // World direction to walk in. Only x and y count. Zero keeps the direction asked for before
		float speed = 0;            // Metres a second. Up to runThresholdSpeed the walk is capped at WalkSettings.speed (less sideways and backwards), above it the doll runs up to runSpeed. 0 stops the body, and then it settles its feet
		Vec3 facing{ 0, 0, 0 };     // World direction to face, x and y. Zero, the default, faces the way the body travels (letting go of a facing with a zero direction keeps the body facing as it is). Otherwise the body turns to face it, and walks in direction whichever way that is: sideways strafes, backwards backpedals, and with speed 0 it turns on the spot
	};

	// One foot as the walker left it after the last Advance, world space
	struct WalkFootReport
	{
		Vec3 ankle;          // The target of the ankle: pinned while planted, on its arc while swinging, turned about the ball or heel by the roll
		Vec3 floorNormal;    // The unit normal of the floor under the foot (the landing spot while it swings)
		Vec3 soleUp;         // The up direction of the foot as the walker turns it: the floor alignment and the roll
		Vec3 heel;           // The sole under the ankle, and the sole under the ball of the foot, as the foot is turned. A planted foot turns about one of them, which stays put: the heel while toes are up, the ball while the heel is raised
		Vec3 ball;
		float floorHeight;   // World z of the floor under the foot
		Degrees roll;        // The roll of the foot about its side: toes down positive (toe off), toes up negative (heel strike), 0 when flat on its floor
		Degrees slopePitch;  // The pitch of the floor alignment, toes down positive, after the ankle limits
		Degrees slopeRoll;   // The roll of the floor alignment about the foot's forward, after the ankle limits
		float reach;         // Hip to ankle target as a fraction of the leg's length, thigh plus calf at the bind pose. 1 or more is out of reach
		bool isPlanted;
		float swingPhase = 0;    // Diagnostic: 0 to 1 through this foot's swing, 0 when planted
		float swingStride = 0;   // Diagnostic: horizontal length of this foot's latest swing, metres
	};

	struct WalkReport
	{
		EWalkState state;
		EWalkSide swingFoot;         // The foot in the air, or None
		EWalkSide lastSwingFoot;     // The foot that swung last, or None before the first step
		float swingProgress;         // 0 to 1 through the swing
		int32 steps;                 // Steps taken since Start
		int32 forcedSteps;           // Steps taken out of turn because a planted foot was nearly out of reach
		int32 outOfReachFrames;      // Frames since Start in which a leg's target was out of its reach
		float speed;                 // Metres a second along the heading
		Degrees heading;             // Degrees anticlockwise from world +x
		Vec3 root;                   // The model origin of the doll, world, with the pelvis drop and the weight shift
		Vec3 forward;                // The unit heading, world
		float pelvisDrop;            // How far the root is below its natural height (stance floor less crouch plus bob), metres. The legs needed this to reach
		float stagger;               // How far apart the feet are along the heading, relative to their places, metres
		float worstOffset;           // The larger distance of a foot from its place under its hip, seen from above, metres
		WalkFootReport feet[2];      // Left, right

		Vec3 velocity;               // World velocity of the body, metres a second
		Degrees travelHeading;       // The direction the body travels, degrees anticlockwise from world +x. The heading is the facing
		bool hasFacing;              // True while WalkIntent.facing holds the facing apart from the travel
		bool isAirborne;             // Both feet in the air: the flight of a run
		int32 flightFrames;          // Frames since Start in which both feet were in the air
		float runBlend;              // 0 walking to 1 running
		int32 landings;              // Impacts since Start: NotifyLanding, steps down beyond autoLandingDropMetres and landings from flight
		float landingDip;            // How far the landing spring has the pelvis below where it would be, metres
		float footGap;               // The gap across the facing between the ankle targets, the left leg of SetLegs on its side of the right, metres. Negative would be crossed feet
		int32 crossoverFrames;       // Frames since Start in which footGap was under half of footClearanceMetres. Strafing and backpedalling should never allow it; a sharp turn of the default walk may bring the feet that close
		Degrees leanPitch;           // The torso lean given to the rig: forward positive...
		Degrees leanRoll;            // ...and to the left positive
		Degrees torsoTwist;          // The torso twist given to the rig (WalkSettings.maxTorsoTwist), to the left positive
		bool isHoldingFacing;        // With a facing, the body is nearly still and the facing is within the dead zone (WalkSettings.facingDeadZone): the body keeps its heading
		float stairBlend;            // 1 climbing stairs, -1 descending, 0 on the flat, eased between
		bool isOnStairs;             // The stair gait is mostly in: |stairBlend| > 0.5
		int32 stairSteps;            // Stair steps since Start
		float worstSolePenetration;  // The deepest a heel or ball of either foot went below the floor under it since Start, metres. 0 if never
	};

	// Walks one doll with its rig. Made by CreateDollWalker for the skeleton the rig was made for
	ROCOCO_INTERFACE IDollWalker
	{
		virtual void Free() = 0;

		// The legs, two bone chains root first, such as "thigh_l calf_l foot_l", measured at the bind pose. Throws if a bone is not found, a chain is not parent to child, the legs share bones, or a foot is not below its hip
		virtual void SetLegs(cstr leftLeg, cstr rightLeg) = 0;

		// The arms that swing when free, two bone chains such as "upperarm_l lowerarm_l hand_l". Either may be blank for an arm that never swings. Throws as SetLegs does
		virtual void SetArms(cstr leftArm, cstr rightArm) = 0;

		// Throws if a value is not finite or out of its range: times, speeds and lengths positive (stepSeconds over 0.05 s), fractions 0 to 1 with leashStartReach < leashEndReach, angles 0 to 89 degrees
		virtual void SetSettings(const WalkSettings& settings) = 0;
		[[nodiscard]] virtual const WalkSettings& GetSettings() const = 0;

		// Heel slope angle of a heeled shoe (0 to 45 degrees; 0 for flat shoes). While non-zero, planted feet hold this pitch about the ball, the pelvis rises by the ankle lift, and swinging feet never land flatter than this angle
		virtual void SetHeelPitch(Degrees heelPitch) = 0;
		[[nodiscard]] virtual Degrees HeelPitch() const = 0;

		// Starts walking from the pose and model matrix the doll has now: the heading of the model, the root at its origin, the feet planted on the floor under the ankles of the pose as animated, without the IK corrections of the last solve (so a restart is the same walk a first start is, whatever the rig did to the legs).
		// The walker turns off foot IK (IDollRig::EnableFootIK), as it plants the feet itself. Throws if there are no legs. Starting again restarts from the pose
		virtual void Start(const Skinning::ISkeletonPose& pose, cr_m4x4 model, const IDollFloorQuery* floor) = 0;

		// Starts as Start does for a body that is already moving at velocity (world, x and y count), metres a second: a host that restarts the walk under a player who is running, or that finds the walk lagging a player who
		// started to run at once, as a first person body does. The walk begins at that speed along it, which a walk that eases in from rest cannot keep up with, with the run blended in if the speed is a run's, and a stride in progress:
		// one foot in the air about to land half a stride ahead, the other planted just behind its place. The legs take their targets at once (IDollRig::SnapLimbToTarget) instead of easing in, so the body does not wait. The speed is held to the walk's
		// fastest (runSpeed, or speed if that is not over it). A velocity under 5 cm a second is a plain Start. Throws as Start does, or if velocity is not finite
		virtual void StartMoving(const Skinning::ISkeletonPose& pose, cr_m4x4 model, const IDollFloorQuery* floor, cr_vec3 velocity) = 0;

		// Throws if a value is not finite
		virtual void SetIntent(const WalkIntent& intent) = 0;

		// An impact the host knows of, such as the landing of a jump, at impactSpeed metres a second downwards: the pelvis dips on the landing spring (landingDipMetres) and recovers. Throws if not finite or negative. Does nothing when Off
		virtual void NotifyLanding(float impactSpeed) = 0;

		// An arm the host uses, such as a hand holding a prop, is not swung. Setting it free again lets the walk swing it back in. Does nothing for an arm SetArms left blank
		virtual void SetArmBusy(EWalkSide side, bool isBusy) = 0;

		// The side of the arm of SetArms that is the chain, or None if no arm is, or the chain does not parse
		[[nodiscard]] virtual EWalkSide ArmOfChain(cstr chainBones) const = 0;

		// Moves the walk on by dt seconds and gives the rig the limb targets of the legs and free arms. pose is the doll's pose as it is now (its shoulders hang the free arms) and floor may be null for a flat floor at the feet.
		// Afterwards the host puts the doll's body, and the bodies that follow it, at Model(), then solves the rig. Does nothing when Off
		virtual void Advance(float dt, const Skinning::ISkeletonPose& pose, const IDollFloorQuery* floor) = 0;

		// Ends the walk at once, wherever the feet are: the limb targets the walker gave the legs and arms ease out (ClearLimbTarget). Foot IK stays off until the host turns it on
		virtual void Stop() = 0;

		// The model matrix of the doll: the rotation it started with turned about z by the change of heading, at the root
		[[nodiscard]] virtual Matrix4x4 Model() const = 0;

		// A point or direction of the body frame (x forward, y left, z up, from the root) in the world as the body is now
		[[nodiscard]] virtual Vec3 ToWorldPoint(cr_vec3 bodyPoint) const = 0;
		[[nodiscard]] virtual Vec3 ToWorldDirection(cr_vec3 bodyDirection) const = 0;

		[[nodiscard]] virtual const WalkReport& Report() const = 0;
	};

	// Makes a walker for the rig, whose skeleton is bones. The rig has to outlive the walker. The caller owns the result and has to call Free() on it
	[[nodiscard]] ROCOCO_DOLLS_API IDollWalker* CreateDollWalker(IDollRig& rig, ArrayInternal<Geometry::Bone> bones);
}
