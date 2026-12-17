#pragma once
#include <rococo.dolls.ik.h>

// The ragdoll of a doll: her body falling limp under gravity onto the floor, as when she is killed, and settling at rest. Implemented in rococo.dolls.ragdoll.cpp, part of rococo.dolls,
// on the particle physics of rococo.maths (Maths::Physics::IntegrateParticles and the rest), which knows nothing of dolls.
//
// The rules:
//  - Nothing here knows a bone name. The host gives the bones of the doll by index (RagdollBody): her pelvis, the chains of her spine and head, her legs and arms, her clavicles, and the
//    volumes of her body, as its doll file names them. Every bone between those and the pelvis is simulated too, so the ragdoll is the tree of her skeleton from the pelvis out to the chains.
//  - Each simulated bone is a particle at its origin. A bone that ends a chain (a foot, a hand, the head) has a tip particle too, at the far end of its volume or of its farthest child, so it
//    has a direction of its own. Links keep every bone its length. Where the body branches (the pelvis, the chest), the bone, its parent, its children, and the bones out to the roots of the
//    limbs that hang from it are one rigid cluster, so the hips and the shoulder girdle keep their shape. A cluster is held by matching its shape (SolveParticleRigidShape), not by its links
//    alone, as its points are nearly in a plane and links would let it fold through that plane, swinging the frames and joint limits on it and spinning her as she fell.
//  - Joint limits keep her anatomy: knees and elbows are hinges that do not bend backwards, about the axis they bend on when she dies; hips, shoulders, ankles, wrists, the spine and the
//    neck are cones about their bind pose directions from their parents. Particles of parts that are not neighbours keep apart, so her limbs do not pass through each other or her trunk.
//  - The floor holds each particle's ball above it, with no bounce, Coulomb friction and damping, and the ragdoll sleeps once it has come to rest.
//  - It starts from the pose exactly as it is (Start), so there is no pop the frame she dies, and is written back to the pose as IK corrections of the simulated bones (Apply); the bones it does
//    not simulate, such as fingers, keep their poses relative to their parents. The frames of the bones are found from the pelvis out: each bone turns with its parent, then
//    by the least turn of its own segment from its joint's axis, so no bone twists against its parent and the skin does not pinch at a knee, the waist or a shoulder.
//  - The floor's lift gives no upward speed and no particle moves faster than maxSpeed, so a body that starts touching the floor, or whose constraints fight, is not flung about.
// Positions are world space, metres, z up. Speeds metres a second, times seconds

namespace Rococo::Dolls::Ragdoll
{
	// A volume of her body, from bone to bone, the offsets in her model space as she starts: it gives the particles of its bones their radius, their mass, and a chain's end its tip
	struct RagdollVolume
	{
		IK::BoneIndex from;
		IK::BoneIndex to;
		Vec3 fromOffset{ 0, 0, 0 };
		Vec3 toOffset{ 0, 0, 0 };
		float radius = 0.05f;
	};

	enum class ERagdollLimb : int32
	{
		LeftLeg = 0,
		RightLeg,
		LeftArm,
		RightArm,
		Count
	};

	// The bones of the doll that make the ragdoll. The arrays are the host's, read only while the ragdoll is made
	struct RagdollBody
	{
		IK::BoneIndex pelvis;                       // The root of the ragdoll
		const IK::BoneIndex* spine = nullptr;       // Root first, or none
		int32 spineCount = 0;
		const IK::BoneIndex* head = nullptr;        // The neck to the head, root first, or none
		int32 headCount = 0;
		IK::BoneIndex limbs[(int32)ERagdollLimb::Count][3]; // Each: root, middle and end, as the hip, knee and ankle, or the shoulder, elbow and wrist
		IK::BoneIndex clavicles[2];                 // Left and right, or invalid
		const RagdollVolume* volumes = nullptr;
		int32 volumeCount = 0;
		Vec3 modelForward{ 1, 0, 0 };               // The way the doll faces in its model space, for a knee or elbow that is straight when she dies
	};

	struct RagdollSettings
	{
		float gravity = 9.81f;
		int32 substeps = 8;          // Of each frame, clamped to 1...32
		int32 passes = 4;            // Of the constraints each substep, clamped to 1...16. They move the particles without changing their velocities
		int32 velocityPasses = 4;    // Of the velocity solve each substep, after the constraint passes, clamped to 1...16. It takes from each constraint in force only the velocity that would break it, so constraints never add energy
		float maxFrameSeconds = 1.0f / 30.0f; // A longer frame is simulated as this, so a stall does not make it explode
		float floorHeight = 0;
		float friction = 0.8f;
		float restingSpeed = 0.03f;
		float contactTolerance = 0.001f; // Metres: how near the floor, or the least distance of a separation, a particle counts as touching it in the velocity solve
		Degrees limitTolerance = 0.6_degrees; // How near the edge of a cone or hinge limit a joint counts as at it in the velocity solve
		float linearDamping = 0.15f;   // Per second, of the motion of the whole body
		float relativeDamping = 2.5f;  // Per second, of the motion of its parts relative to the whole, its turning and flailing
		float headDamping = 16.0f;     // Per second, of the motion of the head chain, its tip and the top of the spine relative to one another, so the head slumps with her chest rather than whipping and lolling about
		float maxSpeed = 7.0f;         // No particle moves faster, metres a second: faster than a fall from her height, so it only stops constraints that fight from flinging her
		float sleepSpeed = 0.04f;      // The ragdoll sleeps once no particle has moved faster than this for sleepSeconds
		float sleepSeconds = 0.6f;
		float defaultRadius = 0.04f;   // Of a particle no volume gives a radius
		Degrees spineCone{ 18.0f };    // Of each bone of the spine from its parent
		Degrees neckCone{ 35.0f };     // Of each bone of the head chain
		Degrees hipCone{ 85.0f };
		Degrees shoulderCone{ 110.0f };
		Degrees ankleCone{ 35.0f };
		Degrees wristCone{ 60.0f };
		Degrees kneeBend{ 150.0f };    // The most a knee bends from straight; none backwards
		Degrees elbowBend{ 150.0f };
	};

	// How she starts to fall: the velocity of her whole body, how fast her knees buckle forward of her legs, and a push of her upper body, all metres a second
	struct RagdollStart
	{
		Matrix4x4 modelToWorld = Matrix4x4::Identity(); // Of her body, rigid. Apply maps the ragdoll back through it
		Vec3 velocity{ 0, 0, 0 };
		float kneeBuckleSpeed = 0.6f;
		Vec3 upperBodyPush{ 0, 0, 0 };
	};

	ROCOCO_INTERFACE IDollRagdoll
	{
		virtual void Free() = 0;

		// Starts the ragdoll from the pose as it is now, with the velocities of start. Throws if the pose is not of the skeleton the ragdoll was made for
		virtual void Start(const Skinning::ISkeletonPose& pose, const RagdollStart& start) = 0;

		// Stops it, so Apply does nothing until it starts again
		virtual void Stop() = 0;
		[[nodiscard]] virtual bool IsRunning() const = 0;

		// Simulates dt seconds, clamped to the settings' maxFrameSeconds. Nothing while it sleeps or is stopped
		virtual void Advance(float dt) = 0;

		// Writes the simulated bones into the pose as IK corrections, from the pelvis out, leaving the corrections of the bones it does not simulate. Nothing if it is stopped
		virtual void Apply(Skinning::ISkeletonPose& pose) const = 0;

		[[nodiscard]] virtual bool IsAsleep() const = 0;

		// Where her pelvis is in the world, or the origin if the ragdoll has not started
		[[nodiscard]] virtual Vec3 PelvisInWorld() const = 0;

		// The bones simulated, and the particles, the bones and the tips of the chains
		[[nodiscard]] virtual int32 BoneCount() const = 0;
		[[nodiscard]] virtual int32 ParticleCount() const = 0;
	};

	// Makes the ragdoll of the skeleton of the pose. Throws if a bone is out of range, or a chain, limb or clavicle bone is not below the pelvis. The caller owns the result and has to call Free() on it
	[[nodiscard]] ROCOCO_DOLLS_API IDollRagdoll* CreateDollRagdoll(const Skinning::ISkeletonPose& pose, const RagdollBody& body, const RagdollSettings& settings);
}
