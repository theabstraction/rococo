#pragma once
#include <rococo.dolls.ik.h>

// Reaching out to press and pull: a hand goes out to a button or the grip of a lever, holds it while the host moves the target (a lever's handle along its arc), and comes back. Implemented in rococo.dolls.reach.cpp, part of rococo.dolls
//
// A reach is a small state machine on top of IDollRig::SetHandContact: Idle -> Reaching -> Contact -> Acting -> Releasing -> Idle.
//  - Start chooses a hand (the one asked for, or with EReachHand::Auto the nearest free arm that can reach, else the nearest busy one), gives it a hand contact for the target and eases it in. Reaching.
//  - Once the hand's point is within contactMetres of its goal on the target, not stopped short by the reach of the arm, the reach is in Contact. The host does what the contact does, such as pressing a button, and then Acts or Releases.
//  - Acting holds the contact while the host moves the target each frame (MoveTarget), as for the handle of a lever being pulled along its arc.
//  - Release eases the hand off, back to what it did before, and once the contact has eased out the reach is Idle again, with the end offset the limb had before the reach.
//  - A reach whose hand has stopped short of its target, its weight nearly full and the gap no longer closing, for outOfReachSeconds, or that has not made contact in maxReachSeconds, gives up: it is out of reach and releases. It never makes contact, so nothing fires.
//    Unless DollReachSettings.stretchMetres is set: then a target within that much beyond the arm is reached for as far as the arm goes, the hand stopping short along the line to it, and the stopped hand is in Contact (ReachStatus.isStretched).
// The reach knows no bone names: the host gives it the two arms (SetArms) and the points of the hands (SetFingertip, SetPalm). Any two armed doll reaches.
// Positions and directions are world space, metres, as for hand contacts. Advance is called before each solve of the rig, with the pose it will be solved on.

namespace Rococo::Dolls::IK
{
	// A hand of a reach. Auto asks the reach to choose the hand. None is no hand
	enum class EReachHand : int32
	{
		None = 0,
		Left = 1,
		Right = 2,
		Auto = 3
	};

	// What the hand does at the target
	enum class EReachKind : int32
	{
		Press = 0, // A button: the fingertip point (SetFingertip) goes onto the target, the fingers point along the forearm to the button and the palm keeps the roll the pose gives it (EHandContactKind::Poke), so the wrist barely bends and the forearm does not twist
		Grip = 1   // A handle: the palm point (SetPalm) goes to the grip, the knuckles along the handle's axis (EHandContactKind::DoorHandle)
	};

	// Where a reach is. See the top of this file
	enum class EReachState : int32
	{
		Idle = 0,
		Reaching = 1,
		Contact = 2,
		Acting = 3,
		Releasing = 4
	};

	// The target of a reach, world space
	struct ReachTarget
	{
		Vec3 worldPoint{ 0, 0, 0 };    // The point pressed, or the middle of the grip of a handle
		Vec3 worldNormal{ 0, -1, 0 };  // Out of the surface towards the doll, or for a handle the side the hand comes from. Normalized
		Vec3 worldAxis{ 0, 0, 1 };     // Press: up the surface, used only when the arm points straight into it. Grip: the handle's axis. Made perpendicular to the normal; may not be parallel to it
		EReachKind kind = EReachKind::Press;
	};

	struct DollReachSettings
	{
		float blendRate = 8.0f;          // How fast the hand eases onto the target and off it, per second (HandContactTarget.blendRate). 0.1 to 100
		float maxReachFraction = 0.95f;  // The furthest the hand goes from the shoulder, as a fraction of the arm (HandContactTarget.maxReachFraction). 0.1 to 1
		float pressOffset = 0.005f;      // How far off the surface the fingertip stops on a press, metres. 0 to 0.1
		float gripOffset = 0.02f;        // How far off the grip the palm point stays, such as half the thickness of the hand, metres. 0 to 0.1
		float contactMetres = 0.01f;     // The hand's point within this of its goal, and not stopped short by the reach of the arm, is a contact, metres. 0.0005 to 0.1
		float outOfReachSeconds = 0.25f; // A hand stopped short of its target, with a weight of at least 0.97 and its gap closing by less than a millimetre, for this long is out of reach. 0 to 10
		float maxReachSeconds = 2.0f;    // A reach that has made no contact this long after Start is out of reach. 0.1 to 30
		float extraReachMetres = 0.1f;   // ChooseHand and Start take a shoulder this much further than maxReachFraction of the arm from the target as in reach, for the follow-through of the clavicle and spine (IDollRig::SetLimbReachBones). 0 to 1
		float stretchMetres = 0.0f;      // Zero: a target out of the arm's reach is out of reach. Otherwise a target up to this much further than the arm and extraReachMetres is reached for as far as the arm goes, and the reach comes into Contact, with
		                                 // ReachStatus.isStretched set, once the arm is at full stretch and the hand has stopped short of the target. For a host that must use the control, such as a button across the room, and has the hand go out towards it. 0 to 5
	};

	struct ReachStatus
	{
		EReachState state = EReachState::Idle;
		EReachHand hand = EReachHand::None;  // The hand reaching, or that reached last. None before the first Start
		EReachKind kind = EReachKind::Press;
		float weight = 0;          // The eased weight of the hand's contact, 0 to 1
		float gap = 0;             // How far the hand's point is from its goal on the target, metres, as of the last solve
		float stateSeconds = 0;    // How long the reach has been in its state
		bool isOutOfReach = false; // The last reach gave up, or Start found no hand that could reach. Cleared by the next Start that reaches
		bool isStretched = false;  // The reach came into Contact with the arm at full stretch, the hand short of its target (DollReachSettings.stretchMetres), on the line of sight if there is one (SetSight). Cleared by the next Start that reaches
		int32 contacts = 0;        // The times a reach has come into Contact since the reach was made
	};

	ROCOCO_INTERFACE IDollReach
	{
		virtual void Free() = 0;

		// The arms, two bone chains root first, such as "upperarm_l lowerarm_l hand_l" and "upperarm_r lowerarm_r hand_r". Either may be blank for an arm that never reaches. Throws if a chain is not found or not parent to child.
		// Throws if a reach is under way
		virtual void SetArms(cstr leftArm, cstr rightArm) = 0;

		// The point of the end bone of the arm on the side that presses, such as the tip of the index finger, in the end bone's own space, metres. Zero, the default, is the end bone's origin. Throws if not finite, longer than a metre, or the side is not Left or Right
		virtual void SetFingertip(EReachHand side, cr_vec3 localOffset) = 0;

		// The point of the end bone that grips, such as the middle of the palm, as SetFingertip. Zero, the default, is the limb's own end offset (IDollRig::SetLimbEndOffset) as it was when the reach started
		virtual void SetPalm(EReachHand side, cr_vec3 localOffset) = 0;

		// A busy hand, such as one holding a weapon, is chosen by Auto only when no free hand can reach, and a reach can ask for it by name. Throws if the side is not Left or Right
		virtual void SetHandBusy(EReachHand side, bool isBusy) = 0;
		[[nodiscard]] virtual bool IsHandBusy(EReachHand side) const = 0;

		// The eye the reach is seen from, such as a first person camera, world space. With stretchMetres, a target beyond the arm is reached for at the furthest point on the line of sight from the eye to the target that the arm reaches,
		// so from the eye the fingertip lies over the target. A line of sight that never comes within the arm's reach, and a reach with no sight, stretch along the line from the shoulder instead. Throws if not finite
		virtual void SetSight(cr_vec3 worldEye) = 0;
		virtual void ClearSight() = 0;

		// Throws if a value is not finite or out of range, see DollReachSettings
		virtual void SetSettings(const DollReachSettings& settings) = 0;
		[[nodiscard]] virtual const DollReachSettings& Settings() const = 0;

		// The hand that would reach for the world point from the pose: Left or Right if asked for and it can reach, with Auto the nearest shoulder of a free arm that can, else of a busy arm that can (the host frees it, such as by letting go of a weapon), else None.
		// A shoulder can reach a point no further than maxReachFraction of its arm plus extraReachMetres plus stretchMetres from it. Throws if the pose does not suit the rig
		[[nodiscard]] virtual EReachHand ChooseHand(const Skinning::ISkeletonPose& pose, cr_m4x4 model, cr_vec3 worldPoint, EReachHand hand) const = 0;

		// Starts a reach for the target with the hand ChooseHand gives, replacing any reach under way (whose hand eases off unless it is the same hand), and returns it. If it gives None nothing starts:
		// the reach stays as it was, with isOutOfReach set. Throws if the target is not finite, its normal is zero or its axis is along the normal, or hand is not a hand or Auto
		[[nodiscard]] virtual EReachHand Start(const Skinning::ISkeletonPose& pose, cr_m4x4 model, const ReachTarget& target, EReachHand hand) = 0;

		// Moves the target of the reach under way, as when a lever's handle swings along its arc, keeping the weight the hand has. Does nothing while Idle or Releasing. Throws as Start does for a bad target
		virtual void MoveTarget(const ReachTarget& target) = 0;

		// From Contact to Acting: the host moves the target now. Returns false, doing nothing, in any other state
		virtual bool Act() = 0;

		// Eases the hand off the target, from any state but Idle
		virtual void Release() = 0;

		// Moves the reach on by dt seconds: reads how the hand's contact went in the last solve of the rig and gives the rig the contact for the next. Call it before each solve, with the pose and model matrix it is solved with
		virtual void Advance(float dt, const Skinning::ISkeletonPose& pose, cr_m4x4 model) = 0;

		[[nodiscard]] virtual const ReachStatus& Status() const = 0;

		// The arm chain of a side, blank if it has none. Throws if the side is not Left or Right
		[[nodiscard]] virtual cstr ArmChain(EReachHand side) const = 0;
	};

	// Makes a reach for the rig, which must outlive it. The caller owns the result and has to call Free() on it
	[[nodiscard]] ROCOCO_DOLLS_API IDollReach* CreateDollReach(IDollRig& rig);
}
