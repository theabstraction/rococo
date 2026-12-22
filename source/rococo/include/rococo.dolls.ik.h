#pragma once
#include <rococo.dolls.skinning.h>
#include <rococo.SI.h>
#include <rococo.maths.h>

// Inverse kinematics for dolls: look-at, two bone limbs with hand orientation and clavicle and spine follow-through, finger grips and foot planting. Implemented in rococo.dolls.ik.cpp, which is part of rococo.dolls
//
// Where it runs: after animation sampling (IAnimationMixer::Sample sets the local transforms of the pose) and before skinning (ISkeletonPose::ComputePalette).
// A rig reads the posed skeleton, solves, and writes its result as IK corrections of the pose (ISkeletonPose::SetIKCorrection), a layer above the animation and SetRotation, so the animation is never overwritten
// and the rig can be solved again each frame from the animated pose.
//
// Conventions:
//  - Rig positions and directions are in doll model space: metres, right handed, Z up, the doll standing on z = 0. Targets and floors are given in world space and mapped with the model matrix of the body, which must be rigid.
//  - Angles in settings are degrees, rates are per second. A rate r moves a value towards its goal by the fraction 1 - exp(-r dt) each frame. A rate of 0 or less is taken as instant.
//  - Each solver has a weight from 0 to 1 that eases towards the weight asked for at its blend rate, so IK fades in and out instead of popping.

namespace Rococo::Dolls::IK
{
	// The index of a bone in the bone array of a sub model. Invalid is -1
	ROCOCO_ID(BoneIndex, int32, -1);

	// ---- Pure solvers, used by the rig and open to tests ----

	// The two bone solve and the rotation routines are general maths, written once in rococo.maths (Maths::Kinematics), where they are documented
	using Maths::Kinematics::TwoBoneSolution;
	using Maths::Kinematics::SolveTwoBone;
	using Maths::Kinematics::RotationBetween;
	using Maths::Kinematics::RotationAboutAxis;
	using Maths::Kinematics::RotationAngle;
	using Maths::Kinematics::ClampRotation;
	using Maths::Kinematics::TwistAbout;
	using Maths::Kinematics::TryMakeFrame;

	// Yaw and pitch of a direction in the frame of a character facing forward, with Z up. Yaw is anticlockwise about Z from forward (positive to the left), pitch is up from the horizontal. Degrees
	struct YawPitch
	{
		float yaw;
		float pitch;
	};

	[[nodiscard]] ROCOCO_DOLLS_API YawPitch GetYawPitch(cr_vec3 direction, cr_vec3 forward);

	// The direction with the given yaw and pitch, the inverse of GetYawPitch
	[[nodiscard]] ROCOCO_DOLLS_API Vec3 DirectionFromYawPitch(YawPitch angles, cr_vec3 forward);

	// Clamps yaw to [-yawLimit, yawLimit] and pitch to [-pitchDownLimit, pitchUpLimit]. Limits are degrees and taken as positive
	[[nodiscard]] ROCOCO_DOLLS_API YawPitch ClampYawPitch(YawPitch angles, float yawLimit, float pitchUpLimit, float pitchDownLimit);

	// ---- What the host tells the rig about the world around the doll ----

	struct FloorHit
	{
		float height; // World z of the floor
		Vec3 normal;  // World normal of the floor, unit length, pointing up
	};

	// Supplied by the host, and called about once per foot per frame, so it should be cheap. HV casts a short vertical ray against the floor triangles of the sector the doll is in (or the two sectors either side of a gap the body crosses).
	// MHost and the tests use a step floor (CreateStepFloor).
	ROCOCO_INTERFACE IDollFloorQuery
	{
		// Finds the highest floor under footWorldPos between footWorldPos.z - searchDown and footWorldPos.z + searchUp. footWorldPos is the point of the sole under the ankle, as animated.
		// Returns false if there is no floor in that range, in which case the foot is left as animated
		[[nodiscard]] virtual bool TryGetFloor(cr_vec3 footWorldPos, Metres searchUp, Metres searchDown, OUT FloorHit& outHit) const = 0;
	};

	// The queries a rig may make of the world. Each may be null, which disables the solvers that need it. More queries, such as walls for hands, are added here so Solve keeps its signature
	struct DollSurroundings
	{
		const IDollFloorQuery* floor = nullptr;
	};

	// A test floor: a plane through (0, 0, baseHeight) with a normal, under axis aligned boxes with flat tops, such as stair steps, and ramps. The highest surface in the search range wins
	ROCOCO_INTERFACE IStepFloorSupervisor : IDollFloorQuery
	{
		virtual void Free() = 0;

		// Removes the boxes and the plane. With neither there is no floor, and TryGetFloor returns false
		virtual void Clear() = 0;

		// Sets the plane. The normal is normalized and has to point up (z > 0.1). Throws otherwise
		virtual void SetPlane(float baseHeight, cr_vec3 normal) = 0;

		// Adds a box from (x0, y0) to (x1, y1), in any order, whose top is at the height. Throws if the box has no area or the values are not finite
		virtual void AddStep(float x0, float y0, float x1, float y1, float height) = 0;

		// Adds a ramp: a plane rising in a straight line from the edge through start, at startHeight, to the edge through end, at endHeight, width metres across. The highest surface in range wins, as with steps,
		// and its normal is the ramp's. Throws if a value is not finite, start and end are less than a centimetre apart, the width is not positive, or the ramp is steeper than 80 degrees
		virtual void AddRamp(cr_vec2 start, cr_vec2 end, float width, float startHeight, float endHeight) = 0;

		[[nodiscard]] virtual bool IsEmpty() const = 0;
	};

	// The caller owns the result and has to call Free() on it
	[[nodiscard]] ROCOCO_DOLLS_API IStepFloorSupervisor* CreateStepFloor();

	// ---- Settings, scriptable through IDollHouse ----

	struct LookAtSettings
	{
		float yawLimit = 70.0f;        // How far the head turns left or right of the body's forward, degrees
		float pitchUpLimit = 35.0f;    // How far it looks up, degrees
		float pitchDownLimit = 45.0f;  // How far it looks down, degrees
		float eyeYawLimit = 30.0f;     // How far the eyes turn left or right of the head's forward, degrees
		float eyePitchLimit = 20.0f;   // How far the eyes turn up or down, degrees
		float turnRate = 8.0f;         // How fast the look direction follows the target, per second
		float blendRate = 4.0f;        // How fast the look-at weight eases in and out, per second
	};

	// The eyes of the look-at (IDollRig::SetLookAtBones or SetEyeBones). Each eye turns towards the target faster than the head and neck do, so the gaze leads and the head follows, within its limits of the head's forward.
	// The eyes hold their direction in the body's frame between frames, so as the head turns under them they stay on the target. maxYaw and maxPitch are LookAtSettings.eyeYawLimit and eyePitchLimit: setting either struct sets both
	struct EyeSettings
	{
		Degrees maxYaw{ 30.0f };            // How far an eye turns left or right of the head's forward
		Degrees maxPitch{ 20.0f };          // How far it turns up or down
		float trackRate = 25.0f;            // How fast the eyes follow the target, per second. 0 is instant, as are the eyes of a look-at whose LookAtSettings.turnRate is 0, so a test that snaps the head snaps the eyes too.
		                                    // Never slower than the head: the rate used is the larger of this and LookAtSettings.turnRate
		float saccadeSeconds = 1.5f;        // Saccades: the gaze jumps to a new point near the target about this often, from 0.6 to 1.4 times it, by a hash of saccadeSeed and the jump's number, so every run is the same
		Degrees saccadeAmplitude{ 0.0f };   // How far, at most, the gaze jumps from the target, in yaw and half that in pitch. 0, the default, turns saccades off
		int32 saccadeSeed = 1;
	};

	struct FootSettings
	{
		float maxPelvisDrop = 0.35f;   // How far the pelvis drops to let a foot reach a lower floor, metres
		float maxPelvisRaise = 0.1f;   // How far the pelvis rises when both feet are on higher floor, metres
		float maxStepUp = 0.6f;        // Floors more than this above the animated sole are ignored, metres
		float maxStepDown = 0.6f;      // Floors more than this below the animated sole are ignored, metres
		float maxFootTilt = 30.0f;     // How far a foot tilts to lie on a sloped floor, degrees
		float rate = 12.0f;            // How fast the pelvis and feet follow changes of the floor, per second
		float blendRate = 4.0f;        // How fast the foot IK weight eases in and out, per second
		float maxLegStretch = 0.98f;   // The most a leg straightens to reach a floor the pelvis cannot drop to (beyond maxPelvisDrop), as a fraction of its full length, thigh plus calf, so the knee never locks straight. A leg animated straighter than this is only kept as it is. 0.5 to 1
		bool allowPelvisLift = true;   // Push down: a foot the animation pushes below its sole plane (the model's z = 0), as in a push off, a jump or a squat to stand, would sink into the floor. Instead the pelvis rises by the deepest push, so the foot
		                               // stays on the floor and the body is lifted, as the push would lift it. The other foot keeps its height above its floor if its leg reaches, and otherwise lifts with the body. False leaves the feet in the floor, as before
		float maxPelvisLift = 0.3f;    // The most the push down lifts the pelvis, metres
	};

	// The physical secondary motion of the torso, head and limbs (IDollRig::ApplySpineImpulse, ApplyHeadImpulse, ApplyLimbImpulse): an impulse sets a damped spring moving, x'' = -stiffness x - damping x', which swings out and settles back to rest,
	// added on top of the animation, the lean, the look-at and the limb targets, as for a hit, the recoil of a weapon or the follow-through of a heavy swing. Damping below 2 sqrt(stiffness) overshoots, at it the spring is critically damped
	struct SpringSettings
	{
		float stiffness = 120.0f;       // Per second per second
		float damping = 12.0f;          // Per second. 120 and 12 overshoot a little and settle in about 0.6 s
		Degrees maxAngle{ 25.0f };      // The most the spine or head springs turn about each axis
		float maxOffset = 0.15f;        // The most a limb spring moves the end of its limb, metres
	};

	// Breathing (IDollRig::SetBreathingBones): the chest bones pitch back and the shoulder bones rise as the doll breathes in, on a smooth cycle, more deeply and faster when exerted (IDollRig::SetExertion, or exertion here).
	// Off by default, so poses and tests are unchanged until it is turned on
	struct BreathingSettings
	{
		bool enabled = false;
		float rateHz = 0.25f;           // Breaths a second at rest
		Degrees chestPitch{ 1.5f };     // How far the chest pitches back at the top of a breath at rest, spread over the chest bones
		float shoulderLift = 0.006f;    // How far the shoulder bones rise at the top of a breath at rest, metres
		float exertedRateScale = 2.2f;  // Fully exerted, the rate is this many times faster...
		float exertedDepthScale = 2.0f; // ...and the breath this many times deeper
		float exertion = 0;             // The least exertion, 0 to 1. The larger of this and SetExertion counts
	};

	// The limbs (IDollRig::SetLimbTarget), their end orientations (IDollRig::SetLimbEndOrientation) and the grips of the hands (IDollRig::SetGrip)
	struct HandSettings
	{
		float maxWristSwing = 70.0f;    // How far an end orientation may turn the hand from its bind pose relation to the forearm, in any direction, degrees. A target further than this is clamped to it
		float maxForearmTwist = 90.0f;  // How far the forearm twists about its length to carry the roll of an end orientation, degrees. The wrist does not roll, so the roll goes to the forearm, as it does in pronation
		float maxCurl[4] = { 80.0f, 100.0f, 70.0f, 60.0f }; // The bend at full curl of the first to fourth joint of each finger of a grip, root first, degrees
		float limbBlendRate = 4.0f;     // How fast the weights of limb targets and end orientations ease in on SetLimbTarget and SetLimbEndOrientation, and out on ClearLimbTarget, per second. 0 is instant
		float gripBlendRate = 6.0f;     // How fast the weights and curls of grips ease in on SetGrip and out on ClearGrip, per second. 0 is instant
	};

	// The follow-through of the clavicles and spine when a limb reaches far (IDollRig::SetLimbReachBones, SetReachSpine). A limb that reaches beyond startFraction of its full length turns its clavicle and the spine towards its target,
	// which brings the shoulder nearer, so the two bone solve reaches further and keeps a bend in the elbow. The follow-through grows smoothly from 0 at startFraction to its full turn at full length, times the limb's eased weight
	struct ReachSettings
	{
		float startFraction = 0.85f;         // The fraction of the limb's full length, from its root to its target, at which follow-through starts. 1 or more turns it off
		Degrees maxClavicleTurn{ 15.0f };    // The most a limb's clavicle turns towards its target, about the clavicle's origin
		Degrees maxSpineTurn{ 20.0f };       // The most the spine turns towards the targets, spread evenly over the spine bones, root first. With two limbs reaching, the spine turns to the sum of their demands, so turns to opposite sides cancel
		float blendRate = 8.0f;              // How fast the follow-through eases towards its demand, per second, so a target crossing startFraction or jumping does not snap the torso. 0 is instant
	};

	// What a hand does at a contact (IDollRig::SetHandContact). The kind sets how the end of the limb turns to the surface, from the surface's normal, which points out of it towards the doll, and its up.
	// The end bone's own fingers and palm come from the bind pose, as for SetLimbEndOrientation, so any skeleton can brace, grab and hold
	enum class EHandContactKind : int32
	{
		None = 0,       // No contact: SetHandContact with None clears the contact, as ClearHandContact does
		WallBrace = 1,  // The palm flat on the surface, facing into it (-worldNormal), the fingers along worldUp, as when leaning on a wall
		LedgeGrab = 2,  // The palm down on the top of a ledge (facing -worldUp), the fingers over its edge, away from the doll (-worldNormal), where worldNormal is the outward normal of the ledge's face
		DoorHandle = 3, // The palm towards the handle (facing -worldNormal) with the knuckles along the handle's axis, worldUp, and the fingers pointing down across it (or across it either way for an upright handle), so a grip wraps them round it
		PropReach = 4,  // The palm towards the point (facing -worldNormal), the fingers along worldUp, as when touching or picking up a prop
		Poke = 5        // The fingers point from the elbow to the point, as the hand carries on the forearm, and the palm keeps the roll the hand has as posed, turned only as far as the fingers need, so the wrist barely bends and the forearm does not twist, as when
		                // pressing a button with a fingertip (SetLimbEndOffset). The normal says which side of the surface the point is, for palmOffset; worldUp is not used, but may not be parallel to the normal
	};

	// A contact of a hand with the world (IDollRig::SetHandContact). Positions and directions are in world space
	struct HandContactTarget
	{
		Vec3 worldPoint{ 0, 0, 0 };     // The point on the surface the palm goes to
		Vec3 worldNormal{ 0, -1, 0 };   // The surface normal at the point, pointing out of the surface, towards the doll. Normalized
		Vec3 worldUp{ 0, 0, 1 };        // Up along the surface, or the axis of a handle. Made perpendicular to the normal; it may not be parallel to it
		EHandContactKind kind = EHandContactKind::WallBrace;
		float weight = 1.0f;            // 0 to 1, clamped. The contact eases to it at blendRate
		float blendRate = 6.0f;         // How fast the contact eases in and out, per second, for the hand's position and its turn. 0 is instant
		float maxReachFraction = 0.95f; // The furthest the hand goes from the limb's root, as a fraction of its length (upper and lower bones plus the end offset). A point further away is reached for along the line to it, and not touched. 0.1 to 1
		float palmOffset = 0.02f;       // How far off the surface the palm point (the end offset of the limb, SetLimbEndOffset, or the end bone's origin) stays, along the normal (along the up for LedgeGrab, as the palm is on the top), metres,
		                                // such as half the thickness of the hand. 0 to 0.5
	};

	// A two bone limb measured on a pose (IDollRig::MeasureLimb), for a controller that chooses a hand before it reaches, such as IDollReach
	struct LimbMeasure
	{
		Vec3 rootWorld{ 0, 0, 0 }; // The root of the chain, such as the shoulder, in world space, on the pose as it is
		float length = 0;          // The upper and lower bones plus the end offset (SetLimbEndOffset), metres
	};

	// How the hand contact of one limb went in the last solve (IDollRig::GetHandContactStatus). World space
	struct HandContactStatus
	{
		bool hasContact = false;      // The limb has a contact, easing in, held or easing out
		bool isSolved = false;        // The contact has been solved since it was set, so gap and effectorWorld are of it
		bool isClamped = false;       // Its palm point was beyond maxReachFraction of the limb from the root (after the reach follow-through), so the hand stopped short
		float weight = 0;             // The eased weight
		float goalWeight = 0;         // The weight it eases to: 0 once it is cleared
		float gap = 0;                // The distance of the end effector from the palm point's goal on the surface, metres
		Vec3 effectorWorld{ 0, 0, 0 }; // The end effector after the solve: the end offset of the limb, or the end bone's origin
	};

	// The posture of the body (IDollRig::SetPosture): the pelvis drops, the knees bend forward over the feet and the spine pitches forward, on top of the animation, foot planting and walking
	enum class EPosture : int32
	{
		Standing = 0,  // As animated
		Crouching = 1, // The pelvis drops crouchDropMetres and the torso pitches crouchSpinePitch. A walking doll walks at crouchSpeedFraction of its speed, and does not run
		Seated = 2     // The pelvis drops seatDropMetres to a seat, the feet kept where they were, and the torso pitches seatSpinePitch. A walking doll stops
	};

	struct PostureSettings
	{
		float crouchDropMetres = 0.3f;   // How far the pelvis drops in a crouch, 0 to 1.5 metres
		float seatDropMetres = 0.45f;    // How far the pelvis drops to sit, 0 to 1.5 metres
		float blendRate = 4.0f;          // How fast the posture eases from one to another, per second. 0 is instant
		float crouchSpeedFraction = 0.5f; // The fraction of the walking speed a crouching doll walks at, 0.05 to 1
		Degrees crouchSpinePitch{ 15.0f }; // The forward pitch of the lean spine (SetLeanSpine) in a crouch, -60 to 60 degrees
		Degrees seatSpinePitch{ 5.0f };    // ...and when seated
	};

	// What the rig did in its last solve, for self checks and debugging. Positions and directions are in doll model space
	struct RigReport
	{
		float lookWeight;        // The eased look-at weight
		YawPitch lookGoal;       // The clamped and smoothed look direction relative to the body's forward
		Vec3 lookDirection;      // The forward of the last bone of the look-at chain after the solve, unit length
		float footWeight;        // The eased foot IK weight
		float pelvisOffset;      // The vertical move of the pelvis, metres. Negative is down
		float footLift[2];       // The vertical move of the left and right foot targets, before the pelvis move
		bool footPlanted[2];     // True if the left or right foot reached the floor found under it. False with no floor in range, when foot IK is off, or when the floor was further down than maxPelvisDrop plus FootSettings.maxLegStretch let the leg reach
		int32 limbsSolved;       // The two bone limbs solved, feet included
		int32 limbsOutOfReach;   // Those whose target was out of reach
		int32 endsOriented;      // The limb ends turned by SetLimbEndOrientation
		int32 endsClamped;       // Those whose target was beyond HandSettings.maxWristSwing of the forearm, or whose roll was beyond maxForearmTwist
		int32 fingersCurled;     // The fingers curled by grips
		int32 limbsAssisted;     // The limbs whose clavicle or spine followed through (ReachSettings) in this solve
		Degrees spineTurn;       // The turn of the spine for reach follow-through, summed over the spine bones
		Degrees clavicleTurn;    // The largest turn of a clavicle for reach follow-through
		Degrees eyeYaw;          // The first eye after the solve relative to the forward of its parent, the head: yaw (left positive) and pitch (up positive). Zero without eyes or look-at
		Degrees eyePitch;
		Vec3 eyeDirection;       // The forward of the first eye after the solve, unit length, or the doll's forward without eyes or look-at
		Degrees leanPitch;       // The torso lean applied (SetBodyLean), forward positive...
		Degrees leanRoll;        // ...and to the left positive
		Degrees bodyTwist;       // The torso twist applied (SetBodyTwist), to the left positive
		float pelvisLift;        // How far the push down of the feet lifted the pelvis, metres (FootSettings.allowPelvisLift). Part of pelvisOffset
		float footPush[2];       // How far the animation pushed the left and right foot below its sole plane, metres, 0 if not
		Degrees springSpinePitch; // The spine spring: pitch forward, roll to the left and yaw to the left (ApplySpineImpulse)
		Degrees springSpineRoll;
		Degrees springSpineYaw;
		Degrees springHeadPitch; // The head spring: pitch forward (a nod) and yaw to the left (ApplyHeadImpulse)
		Degrees springHeadYaw;
		float springLimbOffset;  // The largest move of the end of a limb by its spring, metres (ApplyLimbImpulse)
		Degrees breathPitch;     // The chest pitch of breathing, back positive, and the shoulder lift, metres
		float breathLift;
		float breathPhase;       // The phase of the breath, 0 to 1, 0 at the bottom of the breath
		int32 contactsActive;    // The hand contacts (SetHandContact) with a weight, easing in, held or easing out
		int32 contactsReached;   // Those whose palm point is on its contact, within a millimetre, at full weight
		float contactWeight;     // The largest eased weight of a hand contact
		float contactGap;        // The largest distance of an active contact's palm point from where it should be, metres: 0 once reached, more while easing or when the contact is out of reach
		float postureDrop;       // How far the posture lowered the pelvis, metres (SetPosture). Not part of pelvisOffset
		float crouchBlend;       // The eased share of the crouch and of the seat, 0 to 1
		float seatBlend;
		Degrees posturePitch;    // The forward pitch of the lean spine for the posture
	};

	// ---- The features of the rig, each with its own interface, reached from IDollRig below (rig.Eyes().SetEyeBones(...)) ----
	// The methods keep the names and the behaviour they had on IDollRig. Error messages still name them as IDollRig.<method>

	// The look-at: the head and neck chain that turns towards a target. Reached with IDollRig::LookAt()
	ROCOCO_INTERFACE IDollLookAt
	{
		// The bones of the look-at chain, root first, such as "neck_01 neck_02 head", and the eye bones, each of which aims on its own, such as "facial_l_eye facial_r_eye". Separated by spaces or commas. Either may be blank.
		// The turn is spread over the chain, more of it to the bones nearer the head. Throws if a bone is not in the skeleton, or a chain bone is not a descendant of the one before it
		virtual void SetLookAtBones(cstr chainBones, cstr eyeBones) = 0;
		// Looks at the world target with the weight, 0 to 1, clamped. The weight eases towards it at the blend rate. Throws if the rig has no look-at chain and no eyes (SetLookAtBones)
		virtual void SetLookAt(cr_vec3 worldTarget, float weight) = 0;
		// Eases the look-at weight to 0, after which the look-at chain is as animated
		virtual void ClearLookAt() = 0;
		virtual void SetLookAtSettings(const LookAtSettings& settings) = 0;
		[[nodiscard]] virtual const LookAtSettings& GetLookAtSettings() const = 0;
	};

	// The eyes of the look-at, which aim on their own and lead the head. Reached with IDollRig::Eyes()
	ROCOCO_INTERFACE IDollEyes
	{
		// Replaces the eye bones of SetLookAtBones, keeping the look-at chain, such as "facial_l_eye facial_r_eye". Blank for none. Throws if a bone is not in the skeleton, in which case the eyes are unchanged
		virtual void SetEyeBones(cstr eyeBones) = 0;
		// Throws if a value is not finite or out of range: limits 0 to 89 degrees, rates 0 to 1000, saccadeSeconds 0.05 to 60, saccadeAmplitude 0 to 10 degrees
		virtual void SetEyeSettings(const EyeSettings& settings) = 0;
		[[nodiscard]] virtual const EyeSettings& GetEyeSettings() const = 0;
	};

	// The torso: the lean spine, its lean and twist, and the hip sway. Reached with IDollRig::Spine()
	ROCOCO_INTERFACE IDollSpine
	{
		// The spine that leans the torso (SetBodyLean), root first, such as "spine_01 spine_02 spine_03", up to 8 bones. Blank for none. The lean is spread evenly over the bones and solved after the feet and before reach follow-through,
		// the limbs and the look-at, so they work from the leaning body, and the head looks at its target from it. Throws as SetReachSpine does: a bone not found, not a descendant of the one before, or carrying the legs of SetFootBones
		virtual void SetLeanSpine(cstr spineBones) = 0;
		// Leans the torso of the lean spine in the body's frame: pitch forward (positive) or back, and roll to the doll's left (positive) or right. The lean eases to it at ReachSettings.blendRate. IDollWalker sets it each frame as the body accelerates and turns.
		// Zero eases the torso upright. Throws if not finite or beyond 45 degrees
		virtual void SetBodyLean(Degrees pitchForward, Degrees rollLeft) = 0;
		// Twists the torso of the lean spine about the doll's up axis, to the doll's left (positive) or right, spread evenly over the bones, so the shoulders, arms and head turn from the pelvis and the feet. Applied as given: the caller eases it.
		// IDollWalker sets it each frame to turn the torso to the facing (WalkSettings.maxTorsoTwist) while the feet and pelvis catch up. Zero is straight. Throws if not finite or beyond 120 degrees
		virtual void SetBodyTwist(Degrees yawLeft) = 0;
		// Shifts the hips sideways, to the doll's left (positive) or right, by metres: the pelvis, with the legs that hang from it, goes over while the torso, from the first bone of the lean spine (SetLeanSpine) up, the arms, shoulders and head stay
		// where they were, so the hips do the work of a catwalk walk and the upper body stays over its line. Applied as given, before the lean, and the legs are for the host to put back on their feet (a walker's limb targets are solved after it).
		// Without a lean spine the whole body goes with the pelvis. Needs foot bones (SetFootBones), else does nothing. Zero is straight. Throws if not finite or beyond half a metre
		virtual void SetHipSway(float metresToLeft) = 0;
	};

	// Secondary motion: the damped springs of the spine, head and limbs, set moving by impulses. Reached with IDollRig::Springs()
	ROCOCO_INTERFACE IDollSprings
	{
		// ---- Secondary motion: springs and breathing ----

		// Sets the spine spring moving: angular velocities in degrees a second, pitch forward, roll to the doll's left and yaw to its left, added to the velocity it has. The spring turns the lean spine (SetLeanSpine), spread evenly over its bones,
		// after the lean and before the limbs, so the arms ride the torso. Throws if a value is not finite or beyond 10000 degrees a second, or the rig has no lean spine
		virtual void ApplySpineImpulse(Degrees pitchRate, Degrees rollRate, Degrees yawRate) = 0;
		// Sets the head spring moving: pitch forward (a nod) and yaw to the left, degrees a second. It turns the look-at chain (SetLookAtBones), spread evenly, after the look-at. Throws if not finite or beyond 10000 degrees a second, or there is no look-at chain
		virtual void ApplyHeadImpulse(Degrees pitchRate, Degrees yawRate) = 0;
		// Sets the spring of a two bone chain, such as "upperarm_r lowerarm_r hand_r", moving with a world velocity, metres a second: the end of the limb is moved by the spring after the limbs are solved, with or without a limb target, and its end keeps its turn.
		// Up to 4 limbs have springs; one that has settled frees its slot. Throws if the velocity is not finite or faster than 100 m/s, a bone is not found, the chain is not parent to child, or there is no room
		virtual void ApplyLimbImpulse(cstr chainBones, cr_vec3 worldVelocity) = 0;
		// Throws if a value is not finite or out of range: stiffness 1 to 10000, damping 0 to 1000, maxAngle 0 to 89 degrees, maxOffset 0 to 1 metres
		virtual void SetSpringSettings(const SpringSettings& settings) = 0;
		[[nodiscard]] virtual const SpringSettings& GetSpringSettings() const = 0;
	};

	// Breathing of the chest and shoulders, and the exertion that deepens it. Reached with IDollRig::Breathing()
	ROCOCO_INTERFACE IDollBreathing
	{
		// The chest bones that pitch as the doll breathes, root first, such as "spine_02 spine_03", up to 8, and the shoulder bones that rise, such as "clavicle_l clavicle_r", up to 4. Either may be blank; a blank chest uses the lean spine.
		// Throws if a bone is not found, a chest bone is not a descendant of the one before it or carries the legs (SetFootBones), or there are too many
		virtual void SetBreathingBones(cstr chestBones, cstr shoulderBones) = 0;
		// Throws if a value is not finite or out of range: rateHz 0.01 to 5, chestPitch 0 to 10 degrees, shoulderLift 0 to 0.05 metres, the scales 1 to 5, exertion 0 to 1
		virtual void SetBreathingSettings(const BreathingSettings& settings) = 0;
		[[nodiscard]] virtual const BreathingSettings& GetBreathingSettings() const = 0;
		// How exerted the doll is, 0 at rest to 1, clamped. IDollWalker sets it each frame from its run blend and stair climbing; a host can set it otherwise. Breathing quickens and deepens with it
		virtual void SetExertion(float exertion) = 0;
	};

	// Foot planting on the floor, and the ball of the foot turns. Reached with IDollRig::Feet()
	ROCOCO_INTERFACE IDollFeet
	{
		// The bones of each leg, root first, such as "thigh_l calf_l foot_l" and "thigh_r calf_r foot_r", and the pelvis that drops to let the lower foot reach its floor. Throws if a bone is not in the skeleton, or the chain is not parent to child
		virtual void SetFootBones(cstr leftLeg, cstr rightLeg, cstr pelvis) = 0;
		// Turns foot planting on or off. The weight eases in or out at the blend rate. Throws if there are no foot bones
		virtual void EnableFootIK(bool isEnabled) = 0;
		virtual void SetFootSettings(const FootSettings& settings) = 0;
		[[nodiscard]] virtual const FootSettings& GetFootSettings() const = 0;
		// Turns the ball of the foot at the end of a chain, such as foot_l of "thigh_l calf_l foot_l", about a world axis through its own origin by angle, after the limbs are solved, so the toes carried by the ball bend against the foot as it was placed.
		// The ball is the child of the end bone furthest from it across the floor at the bind pose, as foot planting takes it, so helper bones about the ankle are passed over; the bones beyond it follow. A walker turns the foot's left axis by minus the roll of a raised heel to keep the toes flat on the floor
		// The turn belongs to the chain, whether or not it has a target, until it is set again; an angle of zero forgets it. An end bone with no child has no ball and the call does nothing. Up to 8 chains have turns
		// Throws if the axis is not finite or is zero, the angle is not finite or is more than 90 degrees either way, a bone is not found, the chain is not parent to child or there is no room
		virtual void SetFootBallTurn(cstr chainBones, cr_vec3 worldAxis, Degrees angle) = 0;
	};

	// Two bone limbs: targets, end orientations, end offsets, targets anchored to bones, and the hand settings. Reached with IDollRig::Limbs()
	ROCOCO_INTERFACE IDollLimbs
	{
		// Reaches the end of a two bone chain, such as "upperarm_l lowerarm_l hand_l", for the world target, bending the middle joint towards the world pole. Weight 0 to 1, eased.
		// The weight eases at HandSettings.limbBlendRate, and the end effector moves from where the animation puts it to the target by the eased weight, so the limb glides onto the target.
		// Setting the same chain again moves its target, and keeps the weight it has. Up to 4 limbs, feet aside. Throws if a bone is not found, the chain is not parent to child, or there is no room
		virtual void SetLimbTarget(cstr chainBones, cr_vec3 worldTarget, cr_vec3 worldPole, float weight) = 0;
		// Eases the weight of the limb to 0, and of its end orientation, at HandSettings.limbBlendRate. The target, pole, offset and orientation are kept while it eases out, so the limb glides back to the animation,
		// and the slot is freed once both weights reach 0. The end offset stays with the chain (SetLimbEndOffset). Setting the limb again before then eases back in from the weight it has. Does nothing if there is no such limb
		virtual void ClearLimbTarget(cstr chainBones) = 0;
		// Takes the limb to its target at once: the weights of the limb and of its end orientation jump to the ones SetLimbTarget and SetLimbEndOrientation asked for, as with a HandSettings.limbBlendRate of 0, for this limb only.
		// For a limb whose target is the pose it already has, so there is nothing to glide over, as a walk that starts under a running body. Does nothing if the chain has no slot. Throws if a bone is not found or the chain is not parent to child
		virtual void SnapLimbToTarget(cstr chainBones) = 0;
		// The eased weight of the limb's target, 0 to 1, as of the last solve, or 0 if the chain has no slot (it was never set, or it has eased out). Throws if a bone is not found or the chain is not parent to child
		[[nodiscard]] virtual float LimbWeight(cstr chainBones) const = 0;
		// Turns the end bone of a two bone chain, such as hand_r of "upperarm_r lowerarm_r hand_r", so that its fingers point along the world direction fingers and its palm faces the world direction palm. palm need only be roughly perpendicular to fingers.
		// It is solved after the position of the limb, with its own weight, 0 to 1, eased at the look-at blend rate, and keeps the position of the end. It shares the slot of the limb, so it works with or without SetLimbTarget, and ClearLimbTarget clears both.
		// The end bone's own finger and palm directions come from the bind pose: the fingers point from the end bone to the mean of its descendants (else along the middle bone), and the palm faces the side the finger chains below it bend to (else the model forward).
		// The roll of the target about the middle bone becomes a twist of the middle bone, up to HandSettings.maxForearmTwist, and the rest is clamped to a cone of maxWristSwing about the bind pose relation of the end to the middle bone, so a bad target cannot snap the hand back.
		// Throws if the directions are not finite, are zero or parallel, a bone is not found, the chain is not parent to child, or there is no room
		virtual void SetLimbEndOrientation(cstr chainBones, cr_vec3 worldFingers, cr_vec3 worldPalm, float weight) = 0;
		// The point of the end bone that SetLimbTarget puts on the target, in the end bone's own space, metres, such as the centre of the palm rather than the wrist. Zero, the default, is the bone's origin.
		// With an end orientation the point is placed for the orientation the hand ends up with, so the palm centre lands on the target and the hand turns about it. The offset belongs to the chain, whether or not it has a target, until it is set again; zero forgets it.
		// Up to 8 chains have offsets. Throws if the offset is not finite or longer than a metre, a bone is not found or there is no room
		virtual void SetLimbEndOffset(cstr chainBones, cr_vec3 localOffset) = 0;
		// Reaches the end of a two bone chain for a point fixed to another bone, the anchor, such as a grip point on a staff held in the other hand. anchorPoint is in the anchor bone's own space, metres, and goes into the world each solve
		// from where the anchor ended up, so the end stays locked to it as the anchor moves. Limbs with an anchored target or orientation are solved after the others, so an anchor that is the end of another limb, such as hand_l, is used after its own IK.
		// The pole is in world space, as for SetLimbTarget, and the weight eases in the same way. Setting the chain again moves the point and keeps the weight it has. SetLimbTarget on the chain replaces the anchored target with a world one.
		// Throws if a bone is not found, the chain is not parent to child, the anchor is in the chain or carried by its root (it would move with the limb), a value is not finite, or there is no room
		virtual void SetLimbTargetOnBone(cstr chainBones, cstr anchorBone, cr_vec3 anchorPoint, cr_vec3 worldPole, float weight) = 0;
		// Turns the end of a two bone chain, as SetLimbEndOrientation does, to finger and palm directions fixed in the anchor bone's own space, which go into the world each solve from where the anchor ended up.
		// SetLimbEndOrientation on the chain replaces the anchored orientation with a world one. Throws as SetLimbTargetOnBone does, or if the directions are zero or parallel
		virtual void SetLimbEndOrientationOnBone(cstr chainBones, cstr anchorBone, cr_vec3 anchorFingers, cr_vec3 anchorPalm, float weight) = 0;
		// As SetLimbTarget, with no pole: each solve the middle joint bends towards the side the limb bends to as posed (as animated, after the feet, lean and posture), or, for a straight limb, the side it bent to at the bind pose, or forward.
		// For targets that move with something else, such as another doll's hand (IDollHouse.SetLimbTargetOnDollBone), where no fixed pole would do. Throws as SetLimbTarget does
		virtual void SetLimbTargetBending(cstr chainBones, cr_vec3 worldTarget, float weight) = 0;
		// The root of a two bone chain, such as the shoulder of "upperarm_r lowerarm_r hand_r", on the pose as it is now (the animation and any IK corrections in it) in the world of the model matrix,
		// and the length of the limb, bones and end offset. Needs no solve. Throws if a bone is not found, the chain is not parent to child, or the pose does not have the rig's bone count
		[[nodiscard]] virtual LimbMeasure MeasureLimb(const Skinning::ISkeletonPose& pose, cr_m4x4 model, cstr chainBones) const = 0;
		// The end offset of the chain (SetLimbEndOffset), zero if it has none. Throws if a bone is not found or the chain is not parent to child
		[[nodiscard]] virtual Vec3 GetLimbEndOffset(cstr chainBones) const = 0;
		// The frame of the end bone of the chain that SetLimbEndOrientation turns, in the end bone's own space: the columns are the fingers, the palm (the direction it faces) and their cross product, and the translation is the end offset of the limb (SetLimbEndOffset), or zero.
		// It comes from the bind pose, as described at SetLimbEndOrientation, so a host can place a prop in a hand without knowing how the hand bone's axes are laid out. Throws if a bone is not found or the chain is not parent to child
		[[nodiscard]] virtual Matrix4x4 LimbEndFrame(cstr chainBones) const = 0;
		virtual void SetHandSettings(const HandSettings& settings) = 0;
		[[nodiscard]] virtual const HandSettings& GetHandSettings() const = 0;
	};

	// Finger grips that curl the fingers of a hand. Reached with IDollRig::Grips()
	ROCOCO_INTERFACE IDollGrips
	{
		// Curls fingers on top of the animation. fingerChains lists fingers separated by semicolons, each 1 to 4 bones root first, separated by spaces or commas, such as "index_01_r index_02_r index_03_r; middle_01_r middle_02_r middle_03_r".
		// curl 0 leaves the fingers as animated, 1 bends joint k of each finger by HandSettings.maxCurl[k]. Both curl and weight are clamped to 0 to 1. The weight eases at HandSettings.gripBlendRate, and so does the curl
		// when the same chains are set again, so the fingers close and open smoothly; a new grip starts at its curl with a weight of 0.
		// Each finger bends about the axis of its bend at the bind pose, from the bone before its root to its last bone, so a rig needs fingers that are slightly bent at the bind pose, as most are. A straight finger takes the mean axis of the others in the grip.
		// Up to 4 grips of up to 5 fingers each. Throws if a bone is not found, a finger is not parent to child or has more than 4 bones, the curl is not finite, every finger is straight at the bind pose, or there is no room
		virtual void SetGrip(cstr fingerChains, float curl, float weight) = 0;
		// Eases the weight of the grip with exactly those chains to 0 at HandSettings.gripBlendRate, keeping its curl, and frees it once the weight reaches 0. Does nothing if there is no such grip
		virtual void ClearGrip(cstr fingerChains) = 0;
		// The eased weight of the grip with exactly those chains, 0 to 1, as of the last solve, or 0 if there is no such grip. Throws if the chains are not a valid grip
		[[nodiscard]] virtual float GripWeight(cstr fingerChains) const = 0;
	};

	// Hand contacts: bracing on a wall, grabbing a ledge, holding a handle, reaching for a prop. Reached with IDollRig::Contacts()
	ROCOCO_INTERFACE IDollContacts
	{
		// ---- Hand contacts: bracing on a wall, grabbing a ledge, holding a handle, reaching for a prop ----

		// Puts the palm of a two bone limb, such as "upperarm_r lowerarm_r hand_r", on a surface: the palm point (the end offset of SetLimbEndOffset, or the end bone's origin) goes to target.worldPoint + target.worldNormal * palmOffset (the up for a ledge),
		// and the end turns to the surface as target.kind says (EHandContactKind), within HandSettings.maxWristSwing and maxForearmTwist. The elbow bends the way the arm bends as posed (SetLimbTargetBending).
		// Position and turn ease in and out together at target.blendRate. A point beyond maxReachFraction of the limb's length from its root, as the reach follow-through leaves the root, is reached for along the line to it, so the hand stops short,
		// never in the surface. The limb's reach follow-through (SetLimbReachBones) turns the clavicle and spine towards the point itself, so it brings the shoulder nearer a far contact. The contact shares the limb's slot: SetLimbTarget, SetLimbTargetOnBone, SetLimbEndOrientation and its OnBone form replace it,
		// and setting the contact replaces them. Setting it again moves it, keeping the weight it has. Kind None clears it. Up to 4 limbs. See RigReport.contactsActive, contactsReached, contactWeight and contactGap.
		// Throws if a bone is not found, the chain is not parent to child, a value is not finite or out of range (blendRate 0 to 1000, maxReachFraction 0.1 to 1, palmOffset 0 to 0.5), the normal is zero, the up is zero or parallel to the normal,
		// the kind is unknown, or there is no room
		virtual void SetHandContact(cstr chainBones, const HandContactTarget& target) = 0;
		// Eases the contact of the limb out at its blendRate, after which the limb is as animated and its slot is freed. Does nothing if the limb has no contact. Throws if a bone is not found or the chain is not parent to child
		virtual void ClearHandContact(cstr chainBones) = 0;
		// True if the limb has a contact, easing in, held or easing out. Throws as ClearHandContact does
		[[nodiscard]] virtual bool HasHandContact(cstr chainBones) const = 0;
		// How the contact of the limb went in the last solve. A limb with no contact gives hasContact false and zeros. Throws as ClearHandContact does
		[[nodiscard]] virtual HandContactStatus GetHandContactStatus(cstr chainBones) const = 0;
	};

	// Posture: standing, crouching and seated. Reached with IDollRig::Posture()
	ROCOCO_INTERFACE IDollPosture
	{
		// ---- Posture: standing, crouching and seated ----

		// Eases the body to the posture at PostureSettings.blendRate: the pelvis (SetFootBones) drops by the posture's drop, the legs bend with the knees forward over the feet, which stay where they were (on their floors with foot IK,
		// or where the walk or the animation put them), and the lean spine (SetLeanSpine), if any, pitches forward. Standing, the default, changes nothing. Throws if the posture is unknown or the rig has no foot bones (SetFootBones)
		virtual void SetPosture(EPosture posture) = 0;
		[[nodiscard]] virtual EPosture GetPosture() const = 0;
		// Throws if a value is not finite or out of range, see PostureSettings
		virtual void SetPostureSettings(const PostureSettings& settings) = 0;
		[[nodiscard]] virtual const PostureSettings& GetPostureSettings() const = 0;
		// The fraction of its speed the doll can walk at in its posture as eased now: 1 standing, PostureSettings.crouchSpeedFraction crouched and 0 seated, blending between them. IDollWalker scales its speed by it
		[[nodiscard]] virtual float PostureSpeedFraction() const = 0;
	};

	// Reach follow-through: the clavicles and the spine that turn towards limbs reaching far. Reached with IDollRig::Reach()
	ROCOCO_INTERFACE IDollReachFollowThrough
	{
		// Lets the limb, a two bone chain such as "upperarm_r lowerarm_r hand_r", follow through with its clavicle, such as "clavicle_r", and with the spine of SetReachSpine, when its target is far (ReachSettings).
		// The clavicle may be blank, for spine follow-through alone. Up to 4 limbs, kept until ClearLimbReachBones, whether or not the limb has a target. Setting the same chain again replaces its clavicle.
		// Throws if a bone is not found, the chain is not parent to child, the clavicle is not an ancestor of the chain's root, the clavicle is in the spine, the last spine bone is not an ancestor of the clavicle (or of the chain's root without one), or there is no room
		virtual void SetLimbReachBones(cstr chainBones, cstr clavicleBone) = 0;
		// Stops the follow-through of the limb, which eases out. Does nothing if the chain has none. Throws if a bone is not found or the chain is not parent to child
		virtual void ClearLimbReachBones(cstr chainBones) = 0;
		// The spine that turns for the limbs of SetLimbReachBones, root first, such as "spine_01 spine_02 spine_03", up to 8 bones. Blank for none. Throws if a bone is not found, a bone is not a descendant of the one before it,
		// the last is not an ancestor of every reaching limb's clavicle (or root), a spine bone is a reaching limb's clavicle, or a spine bone carries the legs (SetFootBones), as turning it would undo foot planting
		virtual void SetReachSpine(cstr spineBones) = 0;
		virtual void SetReachSettings(const ReachSettings& settings) = 0;
		[[nodiscard]] virtual const ReachSettings& GetReachSettings() const = 0;
	};

	// The IK of one skinned body, the master interface of its features. It refers to the bones by index, so it is only used with poses of the skeleton it was made for.
	// Each feature is reached through its own interface, such as Eyes() or Feet(). The references returned live as long as the rig. Solve, IsActive and the report are of the whole rig
	ROCOCO_INTERFACE IDollRig
	{
		virtual void Free() = 0;
		[[nodiscard]] virtual int32 BoneCount() const = 0;

		// The features of the rig
		[[nodiscard]] virtual IDollLookAt& LookAt() = 0;
		[[nodiscard]] virtual const IDollLookAt& LookAt() const = 0;
		[[nodiscard]] virtual IDollEyes& Eyes() = 0;
		[[nodiscard]] virtual const IDollEyes& Eyes() const = 0;
		[[nodiscard]] virtual IDollSpine& Spine() = 0;
		[[nodiscard]] virtual const IDollSpine& Spine() const = 0;
		[[nodiscard]] virtual IDollSprings& Springs() = 0;
		[[nodiscard]] virtual const IDollSprings& Springs() const = 0;
		[[nodiscard]] virtual IDollBreathing& Breathing() = 0;
		[[nodiscard]] virtual const IDollBreathing& Breathing() const = 0;
		[[nodiscard]] virtual IDollFeet& Feet() = 0;
		[[nodiscard]] virtual const IDollFeet& Feet() const = 0;
		[[nodiscard]] virtual IDollLimbs& Limbs() = 0;
		[[nodiscard]] virtual const IDollLimbs& Limbs() const = 0;
		[[nodiscard]] virtual IDollGrips& Grips() = 0;
		[[nodiscard]] virtual const IDollGrips& Grips() const = 0;
		[[nodiscard]] virtual IDollContacts& Contacts() = 0;
		[[nodiscard]] virtual const IDollContacts& Contacts() const = 0;
		[[nodiscard]] virtual IDollPosture& Posture() = 0;
		[[nodiscard]] virtual const IDollPosture& Posture() const = 0;
		[[nodiscard]] virtual IDollReachFollowThrough& Reach() = 0;
		[[nodiscard]] virtual const IDollReachFollowThrough& Reach() const = 0;

		// The direction the doll faces in model space at the bind pose. Until it is set it is guessed from the bones given to the rig: from the end bone of each leg (SetFootBones) to the mean of its children, such as ankle to ball,
		// or else from the last bone of the look-at chain to the eyes (SetLookAtBones), and it is +Y without either. Horizontal, normalized. Once set it is kept when bones change. Throws if it is vertical or zero
		virtual void SetModelForward(cr_vec3 forward) = 0;
		[[nodiscard]] virtual Vec3 ModelForward() const = 0;
		// True if any solver has a weight above zero, or is easing towards one. A rig that is not active leaves the pose alone
		[[nodiscard]] virtual bool IsActive() const = 0;
		// Solves the rig on the pose as it is now, the animated pose plus any IK corrections already in it (such as those copied from a leader body), and adds its corrections.
		// model is the model matrix of the body. Foot planting needs surroundings.floor, and is skipped without it. dt is the time since the last solve, in seconds, for the easing. Throws if the pose does not have the rig's bone count
		virtual void Solve(Skinning::ISkeletonPose& pose, cr_m4x4 model, float dt, const DollSurroundings& surroundings) = 0;
		[[nodiscard]] virtual const RigReport& LastReport() const = 0;
	};

	// Makes a rig for the skeleton. The rig knows no bone names, so it has no look-at bones, no legs and no limbs until the caller gives them (SetLookAtBones, SetFootBones, SetLimbTarget, SetGrip): any skeleton can be rigged, MarySue's included.
	// The caller owns the result and has to call Free() on it
	[[nodiscard]] ROCOCO_DOLLS_API IDollRig* CreateDollRig(ArrayInternal<Geometry::Bone> bones);

	// Copies the IK corrections of the bones of the leader pose to the bones of the same name in the appendage pose, so a face or hair skinned to its own skeleton follows the body's IK.
	// map[i] is the leader bone of appendage bone i, or -1, as MapBonesByName builds it
	ROCOCO_DOLLS_API void CopyIKCorrections(const Skinning::ISkeletonPose& leader, Skinning::ISkeletonPose& appendage, ArrayInternal<int32> map);

	// Poses the bones of the appendage that have a leader bone (map[i] >= 0) so that each has the leader bone's skinning matrix (ISkeletonPose::GetSkinMatrix), IK corrections included, and so moves as the leader bone does.
	// Bones of the appendage without a leader bone are carried by their parents. This is what a face or hair skinned to its own skeleton needs to stay on the body: where their meshes meet the body's, the vertices have
	// the same bind position and the same bones, so they move together even where the appendage's skeleton was bound with other bone lengths, as the lower spine of the Face of a MetaHuman is.
	// Copying local transforms or IK corrections (CopyIKCorrections) moves the appendage's bones by the same rotations about its own bind pose, and so opens a seam wherever the bind poses differ.
	// The pose is set in the appendage's IK layer, replacing the corrections of the mapped bones, so call it after ClearIKCorrections and before the appendage's own rig solves, such as for its eyes. It replaces CopyIKCorrections, which it does not need.
	// map[i] is the leader bone of appendage bone i, or -1, as MapBonesByName builds it. Throws if the map does not have an entry for each appendage bone
	ROCOCO_DOLLS_API void FollowLeaderPose(const Skinning::ISkeletonPose& leader, Skinning::ISkeletonPose& appendage, ArrayInternal<int32> map);

	// Fills the map for CopyIKCorrections: one entry per appendage bone. Returns the number of bones matched
	ROCOCO_DOLLS_API int32 MapBonesByName(ArrayInternal<Geometry::Bone> leaderBones, ArrayInternal<Geometry::Bone> appendageBones, int32* map, int32 mapCapacity);
}
