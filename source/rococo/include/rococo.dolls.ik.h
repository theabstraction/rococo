#pragma once
#include <rococo.dolls.skinning.h>
#include <rococo.SI.h>

// Inverse kinematics for dolls: look-at, two bone limbs and foot planting. Implemented in rococo.dolls.ik.cpp, which is part of rococo.dolls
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

	struct TwoBoneSolution
	{
		Vec3 mid;        // The new position of the middle joint, such as the knee or elbow
		Vec3 end;        // The new position of the end joint, such as the ankle or wrist. It is the target if it was in reach
		bool isInReach;  // False if the end is more than a millimetre from the target, as the target was further than the limb can reach, or nearer than it can fold. The end is then on the line to it
	};

	// Closed form two bone IK. root, mid and end are the joint positions of the limb as it is posed. The bone lengths |mid - root| and |end - mid| are kept.
	// The middle joint bends towards the pole, a point such as one in front of the knee. If the pole is on the line from the root to the target, the limb keeps the side it bends to now, and if it is straight, an arbitrary perpendicular is used.
	// A target out of reach gives a nearly straight limb pointing at it, kept short of full extension by a millimetre, so the knee does not snap. A target at the root keeps the current direction of the limb. Never returns non finite values for finite input
	[[nodiscard]] ROCOCO_DOLLS_API TwoBoneSolution SolveTwoBone(cr_vec3 root, cr_vec3 mid, cr_vec3 end, cr_vec3 target, cr_vec3 pole);

	// The rotation that takes unit vector a to unit vector b by the shortest arc, as a matrix that rotates column vectors. Opposite vectors rotate by 180 degrees about any perpendicular axis
	[[nodiscard]] ROCOCO_DOLLS_API Matrix4x4 RotationBetween(cr_vec3 a, cr_vec3 b);

	// A rotation of radians about the axis, anticlockwise looking down the axis towards the origin. The axis is normalized. A zero axis gives the identity
	[[nodiscard]] ROCOCO_DOLLS_API Matrix4x4 RotationAboutAxis(cr_vec3 axis, float radians);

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

	// A test floor: a plane through (0, 0, baseHeight) with a normal, under axis aligned boxes with flat tops, such as stair steps. The highest surface in the search range wins
	ROCOCO_INTERFACE IStepFloorSupervisor : IDollFloorQuery
	{
		virtual void Free() = 0;

		// Removes the boxes and the plane. With neither there is no floor, and TryGetFloor returns false
		virtual void Clear() = 0;

		// Sets the plane. The normal is normalized and has to point up (z > 0.1). Throws otherwise
		virtual void SetPlane(float baseHeight, cr_vec3 normal) = 0;

		// Adds a box from (x0, y0) to (x1, y1), in any order, whose top is at the height. Throws if the box has no area or the values are not finite
		virtual void AddStep(float x0, float y0, float x1, float y1, float height) = 0;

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

	struct FootSettings
	{
		float maxPelvisDrop = 0.35f;   // How far the pelvis drops to let a foot reach a lower floor, metres
		float maxPelvisRaise = 0.1f;   // How far the pelvis rises when both feet are on higher floor, metres
		float maxStepUp = 0.6f;        // Floors more than this above the animated sole are ignored, metres
		float maxStepDown = 0.6f;      // Floors more than this below the animated sole are ignored, metres
		float maxFootTilt = 30.0f;     // How far a foot tilts to lie on a sloped floor, degrees
		float rate = 12.0f;            // How fast the pelvis and feet follow changes of the floor, per second
		float blendRate = 4.0f;        // How fast the foot IK weight eases in and out, per second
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
		int32 limbsSolved;       // The two bone limbs solved, feet included
		int32 limbsOutOfReach;   // Those whose target was out of reach
	};

	// The IK of one skinned body. It refers to the bones by index, so it is only used with poses of the skeleton it was made for.
	ROCOCO_INTERFACE IDollRig
	{
		virtual void Free() = 0;

		[[nodiscard]] virtual int32 BoneCount() const = 0;

		// The bones of the look-at chain, root first, such as "neck_01 neck_02 head", and the eye bones, each of which aims on its own, such as "facial_l_eye facial_r_eye". Separated by spaces or commas. Either may be blank.
		// The turn is spread over the chain, more of it to the bones nearer the head. Throws if a bone is not in the skeleton, or a chain bone is not a descendant of the one before it
		virtual void SetLookAtBones(cstr chainBones, cstr eyeBones) = 0;

		// Looks at the world target with the weight, 0 to 1, clamped. The weight eases towards it at the blend rate
		virtual void SetLookAt(cr_vec3 worldTarget, float weight) = 0;

		// Eases the look-at weight to 0, after which the look-at chain is as animated
		virtual void ClearLookAt() = 0;

		virtual void SetLookAtSettings(const LookAtSettings& settings) = 0;
		[[nodiscard]] virtual const LookAtSettings& GetLookAtSettings() const = 0;

		// The bones of each leg, root first, such as "thigh_l calf_l foot_l" and "thigh_r calf_r foot_r", and the pelvis that drops to let the lower foot reach its floor. Throws if a bone is not in the skeleton, or the chain is not parent to child
		virtual void SetFootBones(cstr leftLeg, cstr rightLeg, cstr pelvis) = 0;

		// Turns foot planting on or off. The weight eases in or out at the blend rate. Throws if there are no foot bones
		virtual void EnableFootIK(bool isEnabled) = 0;

		virtual void SetFootSettings(const FootSettings& settings) = 0;
		[[nodiscard]] virtual const FootSettings& GetFootSettings() const = 0;

		// Reaches the end of a two bone chain, such as "upperarm_l lowerarm_l hand_l", for the world target, bending the middle joint towards the world pole. Weight 0 to 1, eased.
		// Setting the same chain again moves its target. Up to 4 limbs, feet aside. Limb weights ease at the look-at blend rate. Throws if a bone is not found, the chain is not parent to child, or there is no room
		virtual void SetLimbTarget(cstr chainBones, cr_vec3 worldTarget, cr_vec3 worldPole, float weight) = 0;

		// Eases the weight of the limb to 0. Does nothing if there is no such limb
		virtual void ClearLimbTarget(cstr chainBones) = 0;

		// The direction the doll faces in model space at the bind pose. Initially it is taken from the feet (foot to ball), or the eyes (head to eyes), and is +Y without either. Horizontal, normalized. Throws if it is vertical or zero
		virtual void SetModelForward(cr_vec3 forward) = 0;
		[[nodiscard]] virtual Vec3 ModelForward() const = 0;

		// True if any solver has a weight above zero, or is easing towards one. A rig that is not active leaves the pose alone
		[[nodiscard]] virtual bool IsActive() const = 0;

		// Solves the rig on the pose as it is now, the animated pose plus any IK corrections already in it (such as those copied from a leader body), and adds its corrections.
		// model is the model matrix of the body. Foot planting needs surroundings.floor, and is skipped without it. dt is the time since the last solve, in seconds, for the easing. Throws if the pose does not have the rig's bone count
		virtual void Solve(Skinning::ISkeletonPose& pose, cr_m4x4 model, float dt, const DollSurroundings& surroundings) = 0;

		[[nodiscard]] virtual const RigReport& LastReport() const = 0;
	};

	// Makes a rig for the skeleton, with the default look-at bones (neck_01 neck_02 head, and facial_l_eye facial_r_eye) and foot bones (thigh_x calf_x foot_x, pelvis) of those that the skeleton has.
	// The caller owns the result and has to call Free() on it
	[[nodiscard]] ROCOCO_DOLLS_API IDollRig* CreateDollRig(ArrayInternal<Geometry::Bone> bones);

	// Copies the IK corrections of the bones of the leader pose to the bones of the same name in the follower pose, so a face or hair skinned to its own skeleton follows the body's IK.
	// map[i] is the leader bone of follower bone i, or -1, as MapBonesByName builds it
	ROCOCO_DOLLS_API void CopyIKCorrections(const Skinning::ISkeletonPose& leader, Skinning::ISkeletonPose& follower, ArrayInternal<int32> map);

	// Fills the map for CopyIKCorrections: one entry per follower bone. Returns the number of bones matched
	ROCOCO_DOLLS_API int32 MapBonesByName(ArrayInternal<Geometry::Bone> leaderBones, ArrayInternal<Geometry::Bone> followerBones, int32* map, int32 mapCapacity);
}
