#pragma once
#include <rococo.dolls.ik.h>
#include <rococo.strings.h>

// The interfaces between the parts of the doll rig. rococo.dolls.rig.core.cpp holds the skeleton and the pose scratch of a solve (RigCore, behind IRigCore),
// each feature of the rig is a component in its own rococo.dolls.rig.<feature>.cpp, and rococo.dolls.rig.cpp is the master IDollRig that owns them and runs the solve.
// This header declares interfaces, their factories and plain values only. No implementation class or its storage is declared here, and no interface returns a container,
// or a reference or pointer to the state of the part that implements it: lists are read by count and index, and other state comes back by value.
// Components do not read each other's state. Each asks another component through one of the small query interfaces below, such as IRigFeetQuery::Pelvis

using namespace Rococo::Dolls::Geometry;
using namespace Rococo::Dolls::Skinning;
using namespace Rococo::Strings;

namespace Rococo::Dolls::IK
{
	using namespace Rococo::Maths;
	using namespace Rococo::Maths::Kinematics;
	using Rococo::Maths::Smoothing::GetEaseFraction;
	using Rococo::Maths::Smoothing::EaseTowards;

	constexpr float TINY = 1.0e-6f;
	inline const Vec3 MODEL_UP{ 0, 0, 1 };

	inline Vec3 Horizontal(cr_vec3 v)
	{
		return Vec3{ v.x, v.y, 0 };
	}

	// ---- Plain values passed between the parts by value ----

	// A two bone chain, root, middle and end, such as a leg or an arm. A value, not storage: it is copied wherever it goes
	struct BoneChain2
	{
		BoneIndex root;
		BoneIndex mid;
		BoneIndex end;

		[[nodiscard]] bool IsValid() const
		{
			return root && mid && end;
		}

		[[nodiscard]] bool operator == (const BoneChain2& other) const
		{
			return root == other.root && mid == other.mid && end == other.end;
		}
	};

	enum { LEG_COUNT = 2 };
	enum { MAX_LIMBS = 4, MAX_GRIPS = 4, MAX_FINGERS = 5, MAX_FINGER_JOINTS = 4, MAX_SPINE_BONES = 8 };

	// What the reach follow-through needs of the limb with a chain: whether it has a target with a weight, and if so its end offset, world target and eased weight
	struct RigLimbTarget
	{
		bool isFound = false;
		Vec3 endOffset{ 0, 0, 0 };
		Vec3 worldTarget{ 0, 0, 0 };
		float weight = 0;
	};

	// ---- What the components ask each other about their state. Lists are read by count and index ----

	// The legs and pelvis of IDollFeet. The legs are numbered 0 (left) and 1 (right), and a leg that has not been given has invalid bones
	ROCOCO_INTERFACE IRigFeetQuery
	{
		[[nodiscard]] virtual BoneIndex Pelvis() const = 0;
		[[nodiscard]] virtual BoneChain2 Leg(int32 index) const = 0;
	};

	// The look-at chain and the eyes of IDollLookAt and IDollEyes
	ROCOCO_INTERFACE IRigLookAtQuery
	{
		[[nodiscard]] virtual int32 LookChainCount() const = 0;
		[[nodiscard]] virtual BoneIndex LookChainBone(int32 index) const = 0;
		[[nodiscard]] virtual int32 EyeBoneCount() const = 0;
		[[nodiscard]] virtual BoneIndex EyeBone(int32 index) const = 0;
	};

	// The lean spine of IDollSpine
	ROCOCO_INTERFACE IRigSpineQuery
	{
		[[nodiscard]] virtual int32 LeanSpineCount() const = 0;
		[[nodiscard]] virtual BoneIndex LeanSpineBone(int32 index) const = 0;
	};

	// The reach spine and settings of IDollReachFollowThrough
	ROCOCO_INTERFACE IRigReachQuery
	{
		[[nodiscard]] virtual int32 ReachSpineCount() const = 0;
		[[nodiscard]] virtual BoneIndex ReachSpineBone(int32 index) const = 0;
		[[nodiscard]] virtual ReachSettings Settings() const = 0;
	};

	// The posture settings and its eased blends
	ROCOCO_INTERFACE IRigPostureQuery
	{
		[[nodiscard]] virtual PostureSettings Settings() const = 0;
		[[nodiscard]] virtual float CrouchBlend() const = 0;
		[[nodiscard]] virtual float SeatBlend() const = 0;
	};

	// The hand settings, which also hold the grip and limb blend rates, and the limb slots
	ROCOCO_INTERFACE IRigLimbQuery
	{
		[[nodiscard]] virtual HandSettings Hand() const = 0;
		[[nodiscard]] virtual RigLimbTarget FindTargetedLimb(BoneChain2 chain) const = 0;
	};

	// ---- The skeleton, the bind pose and the scratch of a solve, shared by every component. Implemented by RigCore in rococo.dolls.rig.core.cpp ----
	ROCOCO_INTERFACE IRigCore
	{
		virtual void Free() = 0;

		// The components the forward is guessed from, set by the master once they are made
		virtual void ConnectForwardSources(const IRigFeetQuery& feet, const IRigLookAtQuery& lookAt) = 0;

		[[nodiscard]] virtual int32 BoneCount() const = 0;
		[[nodiscard]] virtual BoneIndex FindBone(cstr name) const = 0;
		// The name of the bone, as the skeleton gave it
		[[nodiscard]] virtual cstr BoneName(BoneIndex bone) const = 0;
		// The index of the parent bone, or -1 for a root
		[[nodiscard]] virtual int32 ParentIndex(BoneIndex bone) const = 0;
		[[nodiscard]] virtual bool IsDescendant(BoneIndex bone, BoneIndex ancestor) const = 0;
		[[nodiscard]] virtual Vec3 BindOrigin(BoneIndex b) const = 0;
		// The bind pose of the bone, model space
		[[nodiscard]] virtual Matrix4x4 BindWorld(BoneIndex bone) const = 0;
		// The pose of the bone in the solve under way, model space
		[[nodiscard]] virtual Matrix4x4 World(BoneIndex bone) const = 0;
		[[nodiscard]] virtual Vec3 ModelForward() const = 0;
		// Sets the model forward, as SetModelForward does: from then on the bones no longer guess it
		virtual void SetModelForward(cr_vec3 forward) = 0;
		// The model matrix of the last solve, for GetHandContactStatus
		[[nodiscard]] virtual Matrix4x4 LastModel() const = 0;
		virtual void SetLastModel(cr_m4x4 model) = 0;

		[[nodiscard]] virtual RigReport Report() const = 0;
		virtual void SetReport(const RigReport& report) = 0;

		// Changes the report of the solve under way: edit is called with a copy of it, and the edited copy is stored back
		template<class EDIT>
		void EditReport(EDIT edit)
		{
			RigReport report = Report();
			edit(report);
			SetReport(report);
		}

		virtual void UpdateGuessedForward() = 0;
		// Parses "a b c" or "a,b,c" into bones, and returns how many. The bones are then read with ParsedBone. Throws on unknown names
		[[nodiscard]] virtual int32 ParseBoneList(cstr functionName, cstr list) const = 0;
		[[nodiscard]] virtual BoneIndex ParsedBone(int32 index) const = 0;
		// Parses three bones, root, middle and end, each a descendant of the one before it. Throws otherwise
		[[nodiscard]] virtual BoneChain2 ParseChain2(cstr functionName, cstr list) const = 0;
		// The bones directly under the bone, in index order
		[[nodiscard]] virtual int32 ChildCount(BoneIndex bone) const = 0;
		[[nodiscard]] virtual BoneIndex Child(BoneIndex bone, int32 index) const = 0;
		[[nodiscard]] virtual BoneIndex MainChild(BoneIndex bone) const = 0;
		[[nodiscard]] virtual bool TryGetBindBendAxis(const BoneIndex* chain, int32 count, OUT Vec3& unitAxis) const = 0;
		[[nodiscard]] virtual BoneIndex BallOf(BoneIndex end) const = 0;
		[[nodiscard]] virtual Matrix4x4 PoseWorld(const ISkeletonPose& pose, int32 bone) const = 0;
		virtual void SetBoneWorld(BoneIndex bone, cr_m4x4 newWorld) = 0;
		virtual void RotateBone(BoneIndex bone, cr_m4x4 rotation) = 0;
		virtual void TranslateBone(BoneIndex bone, cr_vec3 delta) = 0;
		[[nodiscard]] virtual Vec3 Position(BoneIndex bone) const = 0;
		[[nodiscard]] virtual Vec3 Forward(BoneIndex bone) const = 0;
		virtual bool SolveChain(BoneChain2 chain, cr_vec3 target, cr_vec3 pole) = 0;
		[[nodiscard]] virtual Vec3 DefaultPole(BoneChain2 chain) const = 0;
		// Turns each bone of the chain by an even share of a pitch forward about the body's left, a roll to the left about its forward and a yaw to the left about up, radians
		virtual void TurnBones(const BoneIndex* chain, int32 count, float pitch, float roll, float yaw) = 0;

		// Starts a solve: clears the report, copies the pose into the scratch and works out the model space pose of each bone
		virtual void BeginSolve(const ISkeletonPose& pose) = 0;
		// Ends a solve: writes the corrections of the bones the solve touched back to the pose
		virtual void EndSolve(ISkeletonPose& pose) = 0;
	};

	// Makes the core for the skeleton. Throws if the skeleton has no bones, or a bone's parent does not precede it. The caller owns the result and calls Free() on it
	[[nodiscard]] IRigCore* CreateRigCore(ArrayInternal<Bone> bones);

	// ---- The components. Each implements the public sub-interfaces of its feature, and the master drives its part of the solve ----

	// The look-at and the eyes
	ROCOCO_INTERFACE IRigLookAtComponent : IDollLookAt, IDollEyes, IRigLookAtQuery
	{
		virtual void Free() = 0;
		virtual void EaseWeight(float dt) = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void ClearSmoothing() = 0;
		virtual void SolveLookAt(cr_m4x4 inverseModel, float dt) = 0;
	};

	// The torso: lean spine, lean, twist and hip sway
	ROCOCO_INTERFACE IRigSpineComponent : IDollSpine, IRigSpineQuery
	{
		virtual void Free() = 0;
		virtual void Connect(const IRigFeetQuery& feet, const IRigReachQuery& reachRig, const IRigPostureQuery& postureRig) = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void SolveHipSway() = 0;
		virtual void SolveLean(float dt) = 0;
	};

	ROCOCO_INTERFACE IRigSpringsComponent : IDollSprings
	{
		virtual void Free() = 0;
		virtual void Connect(const IRigSpineQuery& torso, const IRigLookAtQuery& lookAt) = 0;
		virtual void AdvanceSprings(float dt) = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void SolveSpineSpring() = 0;
		virtual void SolveLimbSprings(cr_m4x4 inverseModel) = 0;
		virtual void SolveHeadSpring() = 0;
	};

	ROCOCO_INTERFACE IRigBreathingComponent : IDollBreathing
	{
		virtual void Free() = 0;
		virtual void Connect(const IRigFeetQuery& feet, const IRigSpineQuery& torso) = 0;
		[[nodiscard]] virtual bool IsBreathing() const = 0;
		virtual void SolveBreathing(float dt) = 0;
	};

	ROCOCO_INTERFACE IRigFeetComponent : IDollFeet, IRigFeetQuery
	{
		virtual void Free() = 0;
		virtual void Connect(const IRigReachQuery& reachRig, const IRigSpineQuery& torso) = 0;
		virtual void EaseWeight(float dt) = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		[[nodiscard]] virtual bool HasBallTurns() const = 0;
		virtual void ClearHistory() = 0;
		virtual void SolveFeet(cr_m4x4 model, cr_m4x4 inverseModel, float dt, const IDollFloorQuery* floor) = 0;
		virtual void SolveBallTurns(cr_m4x4 inverseModel) = 0;
	};

	// The limbs and the hand contacts, which share the limb slots
	ROCOCO_INTERFACE IRigLimbsComponent : IDollLimbs, IDollContacts, IRigLimbQuery
	{
		virtual void Free() = 0;
		virtual void EaseWeights(float dt) = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void UpdateAnchoredGoals(cr_m4x4 model) = 0;
		virtual void UpdateContactGoals(cr_m4x4 model, cr_m4x4 inverseModel) = 0;
		virtual void ClampContactGoals(cr_m4x4 model) = 0;
		virtual void SolveLimbs(cr_m4x4 model, cr_m4x4 inverseModel) = 0;
		virtual void ReportContacts() = 0;
	};

	ROCOCO_INTERFACE IRigGripsComponent : IDollGrips
	{
		virtual void Free() = 0;
		virtual void Connect(const IRigLimbQuery& limbRig) = 0;
		virtual void EaseWeights(float dt) = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void SolveGrips() = 0;
	};

	ROCOCO_INTERFACE IRigPostureComponent : IDollPosture, IRigPostureQuery
	{
		virtual void Free() = 0;
		virtual void Connect(const IRigFeetQuery& feet) = 0;
		virtual void EasePosture(float dt) = 0;
		[[nodiscard]] virtual bool HasPosture() const = 0;
		virtual void SolvePosture() = 0;
	};

	// Reach follow-through of the clavicles and spine
	ROCOCO_INTERFACE IRigReachComponent : IDollReachFollowThrough, IRigReachQuery
	{
		virtual void Free() = 0;
		virtual void Connect(const IRigFeetQuery& feet, const IRigLimbQuery& limbRig) = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void SolveReach(cr_m4x4 inverseModel, float dt) = 0;
	};

	// The factories of the components. Each component refers to the core, which outlives it. The caller owns the result and calls Free() on it
	[[nodiscard]] IRigLookAtComponent* CreateRigLookAtComponent(IRigCore& core);
	[[nodiscard]] IRigSpineComponent* CreateRigSpineComponent(IRigCore& core);
	[[nodiscard]] IRigSpringsComponent* CreateRigSpringsComponent(IRigCore& core);
	[[nodiscard]] IRigBreathingComponent* CreateRigBreathingComponent(IRigCore& core);
	[[nodiscard]] IRigFeetComponent* CreateRigFeetComponent(IRigCore& core);
	[[nodiscard]] IRigLimbsComponent* CreateRigLimbsComponent(IRigCore& core);
	[[nodiscard]] IRigGripsComponent* CreateRigGripsComponent(IRigCore& core);
	[[nodiscard]] IRigPostureComponent* CreateRigPostureComponent(IRigCore& core);
	[[nodiscard]] IRigReachComponent* CreateRigReachComponent(IRigCore& core);
}
