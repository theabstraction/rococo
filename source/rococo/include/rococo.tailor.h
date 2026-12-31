#pragma once
// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Rococo tailoring (rococo.tailor.dll): garments cut from pattern pieces to fit a body, and the cloth physics that drapes them, apart from any doll system or renderer.
// The body is seen only through ITailoringBody, a handful of capsules with what part of the body each is, and the way it faces, so a third party character system plugs in with a small adapter.
// The pattern pieces are cut and sewn by MPlat's IClothTesselator (rococo.cloth.tesselator.h); IClothPhysics simulates a cloth from it, or from a grid, with the stateless particle, link,
// capsule and wind functions of Maths::Physics in rococo.maths. World space is the caller's: metres, any up
#include <rococo.types.h>
#include <rococo.maths.h>
#include <rococo.time.h>
#include <rococo.cloth.tesselator.h>

#ifndef ROCOCO_TAILOR_API
# define ROCOCO_TAILOR_API ROCOCO_API_IMPORT
#endif

namespace Rococo::Graphics
{
	struct IGPUClothSolver;
}

namespace Rococo::Tailor
{
	// What part of the body a capsule is
	enum class ETailorBodyPart : int32
	{
		Pelvis = 0,
		Torso,
		Head,
		UpperArm,
		Forearm,
		Thigh,
		Shin,
		Other
	};

	// A capsule of the body: the points within radius of the segment a to b, world space
	struct TailorCapsule
	{
		Vec3 a{ 0, 0, 0 };
		Vec3 b{ 0, 0, 0 };
		float radius = 0;
		ETailorBodyPart part = ETailorBodyPart::Other;
	};

	// All that tailoring needs of a body: its capsules and its frame. A doll or a third party character implements it with an adapter
	ROCOCO_INTERFACE ITailoringBody
	{
		[[nodiscard]] virtual int32 BodyCapsuleCount() const = 0;
		[[nodiscard]] virtual TailorCapsule GetBodyCapsule(int32 index) const = 0;

		// The way the body faces and its up, unit vectors, world space
		virtual void GetBodyFrame(OUT Vec3& forward, OUT Vec3& up) const = 0;
	};

	// The measurements of a body that a pattern is drafted from, world space. Left and right are the body's own. Heights are along up from the world origin
	struct TailorMeasurements
	{
		Vec3 forward{ 1, 0, 0 };
		Vec3 up{ 0, 0, 1 };
		Vec3 left{ 0, 1, 0 };
		Vec3 torsoAxis{ 0, 0, 0 };     // A point on the upright line through the middle of the torso
		float halfWidth = 0;           // Of the torso, from the axis to the side, to the outside of the shoulders at least
		float halfDepth = 0;           // Of the torso, from the axis to the front and back
		float waistHeight = 0;         // The bottom of the torso capsules
		float neckBaseHeight = 0;      // The top of the torso capsules' axes
		float shoulderTopHeight = 0;   // The top of the shoulders, over the arm sockets
		float neckRadius = 0;
		Vec3 shoulders[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };           // The arm sockets, left then right: the ends of the upper arms nearer the torso
		Vec3 elbows[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
		Vec3 wrists[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };              // The far ends of the forearms, left then right (zero if no Forearm capsules)
		float armRadius = 0;           // Of the upper arms
		float forearmRadius = 0;       // Of the forearms (defaults to armRadius if no Forearm capsules)
		bool hasArms = false;
		bool hasForearms = false;
	};

	enum class EShirtCollar : int32
	{
		None = 0,
		Collar = 1,
		Lapel = 2
	};

	// Whether the front bodice is a continuous closed panel or split down the centre into two open panels
	enum class EShirtFront : int32
	{
		Closed = 0,
		Open = 1
	};

	// The cut of a T-shirt with drop shoulders: front and back bodices and two sleeves
	struct ShirtStyle
	{
		float ease = 0.02f;             // Metres the shirt stands off the body all round, beyond its capsules, at the chest and the hips
		float lengthBelowWaist = 0.04f; // Of the hem: a classic T-shirt ends at the high hip
		float sleeveLength = 0.6f;      // 0..1 fraction of the upper arm (shoulder to elbow); 1..2 extends down the forearm to the wrist
		float frontNeckDepth = 0.08f;   // Of the neckline below the shoulder line, in the pattern
		float backNeckDepth = 0.045f;
		float neckEase = 0.012f;        // Metres the neckline stands off the neck at the sides
		float edgeLength = 0.03f;       // Of the triangles, metres
		float sleeveEase = 0.025f;      // Metres the sleeve cap and the armhole stand off the upper arm, where the sleeve meets the shoulder
		float cuffEase = 0.008f;        // Metres the cuff stands off the upper arm: the sleeve tapers from the cap to 2 pi (armRadius + cuffEase) at the cuff
		float waistWidthFraction = 0.72f;    // The half width of the shirt at the waist, as a fraction of its half width at the chest: under 1 a shaped waist
		float hemWidthFraction = 0.96f;      // And at the hem, over the hips
		float shoulderDrop = 0.05f;     // Metres the outer end of the shoulder seam is lowered from the top of the shoulders, so it follows the shoulder's slope
		float sleeveCapCrownFraction = 0.16f; // Crown height of the sleeve cap as a fraction of the full armscye for hanging arms (scaled by arm downward angle): ~0.16 for a flat T-shirt sleeve, ~0.33 for a tailored woven sleeve (Aldrich)
		float sleeveCapEase = 0.005f;         // Fraction of the armhole length added as ease to the sleeve cap curve: ~0.005 for a flat T-shirt insertion, ~0.03 for a tailored woven sleeve (Aldrich)
		float fit = 0.0f;              // Bodice fit adjustment: 0 default, positive narrower/more fitted (up to 1), negative wider/looser (down to -1)
		float upperArmTaper = 0.0f;           // Upper-arm sleeve taper: 0 default, positive tighter at bicep/elbow (up to 1), negative wider/flared (down to -1)
		float wristTaper = 0.0f;              // Cuff/wrist sleeve taper: 0 default, positive tighter at cuff/wrist (up to 1), negative wider/flared (down to -1)
		float cuffHeight = 0.025f;            // Metres of the turned cuff band at the end of each sleeve, down the arm from the sleeve's end. 0 for no cuffs
		float cuffTurnIn = 0.006f;            // Metres the turned-in hem lip at the mouth of the cuff folds inward, toward the arm
		EShirtCollar collarStyle = EShirtCollar::None; // None, folded shirt Collar, or notched collar and Lapel
		bool princessSeams = false;                    // When true, front and back bodices are drafted as princess-line panels sewn along smooth curves from mid-armhole to hem
		EShirtFront frontStyle = EShirtFront::Closed;  // Closed continuous front, or Open split down centre-front into left and right panels
	};


	enum class EShirtPanel : int32
	{
		Front = 0,
		Back = 1,
		LeftSleeve = 2,
		RightSleeve = 3,
		LeftCuff = 4,   // The turned cuff band and its turned-in hem lip, only when ShirtStyle::cuffHeight > 0
		RightCuff = 5,
		Collar = 6      // Optional folded collar or notched collar-and-lapel, only when ShirtStyle::collarStyle != None
	};


	// ---- Trousers: four leg panels drafted from the pelvis and leg capsules ----

	enum class ETrousersLength : int32
	{
		Shorts = 0, // Mid thigh
		Knee = 1,   // Just below the knee
		Capri = 2,  // Midway between the knee and the ankle
		Full = 3    // To the ankle
	};

	enum class ETrousersPanel : int32
	{
		FrontLeft = 0,
		FrontRight = 1,
		BackLeft = 2,
		BackRight = 3,
		Count = 4
	};

	struct TrousersStyle
	{
		ETrousersLength length = ETrousersLength::Full;
		float ease = 0.018f;       // Metres the trousers stand off the body all round
		float fit = 0.0f;          // -1 loose to +1 close fitting, added to or taken from the ease
		float waistRise = 0.0f;    // Metres the waistband is raised above the waist
		float hemFlare = 0.0f;     // -1 tapered to +1 flared at the hem
		float edgeLength = 0.025f; // Of the triangles, metres
	};

	// One leg, left then right, from the pelvis and leg capsules
	struct TrousersLegMeasurements
	{
		Vec3 hip{ 0, 0, 0 };    // The top of the thigh capsule
		Vec3 knee{ 0, 0, 0 };   // Where the thigh meets the shin
		Vec3 ankle{ 0, 0, 0 };  // The bottom of the shin capsule
		float thighRadius = 0;
		float kneeRadius = 0;
		float ankleRadius = 0;
	};

	struct TrousersMeasurements
	{
		TailorMeasurements body;
		TrousersLegMeasurements legs[2];
		float waistHeight = 0;
		float crotchHeight = 0;  // The bottom of the pelvis, where the legs divide
		float hipRadius = 0;     // Of the pelvis
		bool hasLegs = false;
	};

	// The panels of the last DraftTrousers, stored by the ids the tesselator gave them, never by position
	struct TrousersDraft
	{
		Graphics::ID_CLOTH_PANEL panels[(int32)ETrousersPanel::Count];
	};
	ROCOCO_INTERFACE ITailor
	{
		// Measures the body from its capsules: the torso from those of the Pelvis and Torso, the shoulders and elbows from the UpperArms, the neck from the Head. False if there is no Torso
		[[nodiscard]] virtual bool TryMeasure(const ITailoringBody& body, OUT TailorMeasurements& measurements) const = 0;

		// Drafts a T-shirt to the measurements onto the tesselator, which it clears, and builds it, placed round the body. Its panels are those of EShirtPanel, in order. Shoulder, side, armhole
		// and underarm seams are sewn; the hem, neckline and cuffs are open. Throws if the body has no arms
		virtual void DraftShirt(const TailorMeasurements& measurements, const ShirtStyle& style, Graphics::IClothTesselator& tesselator) = 0;

		// The capsules a garment should rest on and keep out of: the body's, with the tops of the Torso capsules brought down to the shoulders, and capsules added over the shoulders and
		// round the neck, which a body's capsules seldom cover. Returns the number written, at most capacity
		virtual int32 GetGarmentColliders(const ITailoringBody& body, const TailorMeasurements& measurements, Maths::Physics::ParticleCapsule* colliders, int32 capacity) const = 0;
	};

	ROCOCO_INTERFACE ITailorSupervisor : ITailor
	{
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_TAILOR_API ITailorSupervisor* CreateTailor();

	// ---- Skinning weight transfer: bind a draped garment to a skinned body without coupling rococo.tailor to any doll system ----

	// Four bone influences on a vertex, weights normalized to add to 1. Unused slots have weight 0 and the heaviest bone index
	struct GarmentSkinWeights
	{
		int32 bone[4] = { 0, 0, 0, 0 };
		float weight[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
	};

	struct SkinWeightTransferParams
	{
		int32 smoothingPasses = 2;    // Laplacian passes along cloth edges to soften transitions across creases such as armpits
		float smoothingFactor = 0.5f; // Blend towards the mean of edge neighbours each pass (0 none, 0.5 half)
		float normalAlignmentWeight = 0.05f; // Metres added to a body triangle's distance per unit of (1 - cos) between the cloth vertex's outward normal and the triangle's outward normal, so a vertex prefers the surface facing the same way (e.g. the arm, not the ribcage, under the armpit). 0 chooses by proximity alone, as does a null clothTriangles
	};

	// ---- Body regions: which part of the body a garment piece lies on, so skin weights are taken from that part only ----

	// Bits of the body, combined into masks. Left and right are the body's own
	namespace BodyRegionMask
	{
		constexpr uint32 None = 0;
		constexpr uint32 Torso = 1u << 0;
		constexpr uint32 Pelvis = 1u << 1;
		constexpr uint32 Head = 1u << 2;
		constexpr uint32 LeftArm = 1u << 3;
		constexpr uint32 RightArm = 1u << 4;
		constexpr uint32 LeftLeg = 1u << 5;
		constexpr uint32 RightLeg = 1u << 6;
		constexpr uint32 Any = 0xFFFFFFFFu;
	}

	// Gives each body triangle the region of the body capsule its centroid is nearest to, by the distance to the capsule's segment less its radius
	// (Maths::Kinematics::GetDistanceFromPointToSegment). The arms are UpperArm and Forearm, the legs Thigh and Shin, sided by which side of the torso axis
	// the capsule's middle is on (the centroid's side if that middle is on the axis). A triangle nearest a capsule of no known part, or a body with no capsules, is Any.
	// Writes bodyTriangleCount entries to outTriangleRegions
	ROCOCO_TAILOR_API void ClassifyBodyTrianglesByRegion(
		const ITailoringBody& body,
		const TailorMeasurements& measurements,
		const Vec3* bodyVertices,
		int32 bodyVertexCount,
		const Maths::Triangulation::IndexTriangle* bodyTriangles,
		int32 bodyTriangleCount,
		OUT uint32* outTriangleRegions);

	// Gives each cloth particle the regions of the panels it belongs to, from the caller's region mask of each panel (panelRegions[panel], panelRegionCount of them):
	// a particle of one panel gets that panel's mask, a particle welded from panels of a seam gets the union of theirs, so seam particles may take weights from either side.
	// A panel beyond panelRegionCount, or a particle no vertex uses, is Any. Writes tesselator.ParticleCount() entries to outParticleRegions
	ROCOCO_TAILOR_API void ClassifyClothParticlesByPanelRegions(
		const Graphics::IClothTesselator& tesselator,
		const uint32* panelRegions,
		int32 panelRegionCount,
		OUT uint32* outParticleRegions);

	// Drops the triangles from firstAppendageTriangle to the end of a collider mesh made of a body followed by its appendages (a head and neck mesh, say), whose centroids lie under the
	// surface of the body, the triangles before firstAppendageTriangle. A appendage often has surfaces inside the body, such as the inside of its neck, mouth or eye sockets, and a cloth
	// particle inside the body but outside such a surface would take it for the nearest surface and be left inside the body. Triangles of a appendage on or outside the body, such as a
	// neck that closes an opening of the body, are kept. The body's outward side is taken from the volume its triangles enclose, so either winding does. triangleCount is the count on
	// entry. Returns the count kept, the triangles compacted in place
	ROCOCO_TAILOR_API int32 RemoveAppendageTrianglesInsideBody(
		const Vec3* vertices,
		int32 vertexCount,
		Maths::Triangulation::IndexTriangle* triangles,
		int32 triangleCount,
		int32 firstAppendageTriangle);

	// What the skin weight transfer did for one cloth vertex, for debug drawing. The matched body point is bind pose: bodyVertices[tri.a] * bodyBarycentric.x + [tri.b] * .y + [tri.c] * .z
	// of the matched body triangle, so a caller can follow it on the live posed body by blending the triangle's three skinned body vertices the same way
	struct SkinTransferDebugLink
	{
		uint32 bodyTriangleIndex = 0xFFFFFFFFu; // The body triangle the vertex was matched to, or ~0u if none
		Vec3 bodyBarycentric{ 1.0f, 0.0f, 0.0f }; // Weights of the matched point on the corners a, b and c of that triangle
		uint32 clothRegion = BodyRegionMask::Any;  // The vertex's region mask, as given (Any if no regions were given)
		uint32 bodyRegion = BodyRegionMask::Any;   // The region of the matched body triangle (Any if no regions were given)
		int32 dominantBoneIndex = 0;               // The heaviest bone of the vertex's weights after smoothing
		float dominantBoneWeight = 0;
		float linkDistance = 0;                    // Bind pose distance from the cloth vertex to the matched body point, metres
		bool isSeam = false;                       // The vertex's mask spans more than one part (the body, an arm, a leg), such as a particle welded from a bodice and a sleeve
		bool isFallback = false;                   // No body triangle shared a region with the vertex, so it was matched against every triangle
	};

	// Transfers skinning weights from a triangulated body surface onto a cloth mesh in the same bind/rest pose space.
	// Each cloth vertex samples the closest point on the body triangle with the lowest distance + normalAlignmentWeight * (1 - cos of the outward normals) (Maths::Physics::GetClosestPointOnTriangle), interpolates its three corners' weights
	// by barycentric coordinates, keeps the four heaviest influences normalized to 1, and smooths along the cloth's triangle edges.
	// If clothVertexRegions (clothVertexCount masks) and bodyTriangleRegions (bodyTriangleCount masks) are both given, a cloth vertex only takes weights from body triangles whose
	// region shares a bit with its own mask, so a bodice ignores the arms and a sleeve ignores the torso; a vertex with no such triangle, or mask None, uses every triangle.
	// Writes clothVertexCount entries to outClothWeights.
	// If outDebugLinks is given, it gets clothVertexCount SkinTransferDebugLinks: the body triangle and point each cloth vertex took its weights from, before the smoothing passes

	ROCOCO_TAILOR_API void TransferSkinWeights(
		const Vec3* clothVertices,
		int32 clothVertexCount,
		const Maths::Physics::ParticleTriangle* clothTriangles,
		int32 clothTriangleCount,
		const Vec3* bodyVertices,
		const GarmentSkinWeights* bodyWeights,
		int32 bodyVertexCount,
		const Maths::Triangulation::IndexTriangle* bodyTriangles,
		int32 bodyTriangleCount,
		const SkinWeightTransferParams& settings,
		OUT GarmentSkinWeights* outClothWeights,
		const uint32* clothVertexRegions = nullptr,
		const uint32* bodyTriangleRegions = nullptr,
		OUT SkinTransferDebugLink* outDebugLinks = nullptr);

	// Measures the legs of a body from its Thigh and Shin capsules, sided by which side of the torso axis they are on, and the pelvis: the crotch height from the bottom of the
	// Pelvis capsules, the hip radius. measurements is the result of TryMeasure. False if the body has no Thigh capsules on both sides
	ROCOCO_TAILOR_API bool TryMeasureTrousers(const ITailoringBody& body, const TailorMeasurements& measurements, OUT TrousersMeasurements& trousers);

	// Drafts trousers to the measurements onto the tesselator, which it clears, and builds them, wrapped round the pelvis and legs. Four panels, Front Left, Front Right, Back Left,
	// Back Right, whose ids are returned in draft. The centre front rise, centre back seat, outseams and inseams are sewn; the waist and the hems are open. Throws if there are no legs
	ROCOCO_TAILOR_API void DraftTrousers(const TrousersMeasurements& measurements, const TrousersStyle& spec, Graphics::IClothTesselator& tesselator, OUT TrousersDraft& draft);

	// ---- Cloth physics: the state of a cloth and its steps, over the stateless functions of Maths::Physics ----

	struct ClothPhysicsSettings
	{
		float arealDensity = 0.25f;     // kg/m^2, a light wool
		float particleRadius = 0.012f;  // The thickness the colliders and the floor keep the cloth off by
		float bendStiffness = 0.35f;    // 0 limp to 1 stiff
		float damping = 0.3f;           // Per second, of the motion of the cloth relative to its mean
		float friction = 0.5f;          // Coulomb, of the cloth on the colliders
		float maxSpeed = 20.0f;         // Metres a second, a guard
		float floorHeight = 0;          // World z, if hasFloor. Gravity is along -z
		bool hasFloor = true;
		int32 substeps = 8;             // A step
		int32 structuralPasses = 3;     // Of the stretch links a substep
		float stepSeconds = 1.0f / 60.0f;
		int32 maxStepsPerAdvance = 4;   // A slow frame drops time rather than spiralling
		float windRampSeconds = 1.5f;   // The wind rises from calm after a reset, so the cloth is not snapped
		bool snapPinnedRingToSkin = false; // Pinned particles, such as a trouser waist, are snapped horizontally onto the collider mesh at their own height, all the way round, instead of as a shirt neckline
		bool skipPinnedSnap = false;       // Leave pinned particles at their loaded positions when a collider mesh is set (e.g. a pre-fitted trouser waistband)
	};

	struct ClothPhysicsStats
	{
		int32 particles = 0;
		int32 links = 0;
		int32 triangles = 0;
		int32 substeps = 0;        // Of the last Advance
		float maxSpeed = 0;        // Of the fastest particle, metres a second
		float maxStretch = 0;      // Of the most stretched stretch link, a fraction over its rest length
		float kineticEnergy = 0;   // Joules
		float gustNow = 0;         // The speed of the wind at the middle of the cloth now
		int32 meshTriangles = 0;  // Of the collider mesh kept, 0 if it has none
		int32 meshContacts = 0;   // Particles the collider mesh pushed in the last substep
	};

	ROCOCO_INTERFACE IClothPhysics
	{
		// Takes the cloth of the tesselator's last Build: its particles as placed and pinned, triangles and links. Replaces any cloth it had and resets it
		virtual void LoadFromTesselator(const Graphics::IClothTesselator& tesselator) = 0;

		// Takes a sheet of columns x rows particles at the positions, row by row, with stretch, shear and bend links of the grid; pinned, if not null, pins particle i if pinned[i]. Resets it
		virtual void LoadGrid(const Vec3* positions, const bool* pinned, int32 columns, int32 rows) = 0;

		virtual void SetSettings(const ClothPhysicsSettings& settings) = 0;
		[[nodiscard]] virtual const ClothPhysicsSettings& Settings() const = 0;

		virtual void SetWind(const Maths::Physics::GustingWind& wind, bool isOn) = 0;

		// The solids the cloth wraps round and rests on, copied. Call each frame for moving ones
		virtual void SetColliders(const Maths::Physics::ParticleCapsule* colliders, int32 count) = 0;

		// A still triangle mesh the cloth keeps clearance off, world space, such as the posed body a garment is on: vertices and triangles of indices into them, either winding, copied.
		// Its triangles more than 15 cm from the cloth as loaded are dropped, so load the cloth first. Particles under its surface now, to a depth of 8 cm, are moved out at once, and again at
		// each Reset. It works alongside the capsules of SetColliders, which inside it are a backstop for anything that gets deeper than it looks. A clearance of 0 or less is the particle radius.
		// No triangles removes it
		virtual void SetColliderMesh(const Vec3* vertices, int32 vertexCount, const Maths::Triangulation::IndexTriangle* triangles, int32 triangleCount, float clearance) = 0;

		// The cloth back to where it was loaded, at rest, and the wind ramped up again
		virtual void Reset() = 0;

		// Runs the fixed steps that dt, seconds, brings due. A cloth that blows up is reset. Returns the substeps run
		virtual int32 Advance(float dt) = 0;

		[[nodiscard]] virtual int32 ParticleCount() const = 0;
		[[nodiscard]] virtual const Maths::Physics::PhysicsParticle* Particles() const = 0;

		[[nodiscard]] virtual int32 TriangleCount() const = 0;
		[[nodiscard]] virtual const Maths::Physics::ParticleTriangle* Triangles() const = 0;

		// The unit normal of each particle, from its triangles, as UpdateNormals last made them
		virtual void UpdateNormals() = 0;
		[[nodiscard]] virtual const Vec3* Normals() const = 0;

		virtual void GetStats(OUT ClothPhysicsStats& stats) const = 0;

		// Takes an arbitrary manifold cloth mesh: particle positions, optional pinned flags (non-zero = pinned), triangles, and stretch/shear/bend links. Resets it
		virtual void LoadMesh(
			const Vec3* positions,
			const uint8* pinned,
			int32 particleCount,
			const Maths::Physics::ParticleTriangle* triangles,
			int32 triangleCount,
			const Maths::Physics::ParticleLink* stretchLinks,
			int32 stretchLinkCount,
			const Maths::Physics::ParticleLink* shearLinks,
			int32 shearLinkCount,
			const Maths::Physics::ParticleLink* bendLinks,
			int32 bendLinkCount) = 0;

		// Optional half-space partition plane (e.g. sagittal midline separating trouser legs): free particles with side > 0 stay at Dot(p - planeOrigin, planeNormal) >= minGap,
		// those with side < 0 at <= -minGap, and those with side == 0 are unconstrained. Null or count <= 0 clears it
		virtual void SetPartitionPlane(cr_vec3 planeOrigin, cr_vec3 planeNormal, const int8* particleSides, int32 count, float minGap) = 0;

		// Sets target positions for pinned particles for the next Advance. Pinned particles glide linearly to these positions across the substeps, and snap to them if 0 substeps run.
		// Non-pinned particles are unaffected. Null or count <= 0 clears any pending pinned targets
		virtual void SetPinnedTargets(const Vec3* positions, int32 count) = 0;

		// Optional per-particle soft tether and max-distance backstop toward target positions, applied each substep before collider pushout so collisions always win.
		// stiffness[i] in [0, 1] pulls particle i toward targets[i]; maxDistance[i] > 0 clamps particle i within maxDistance[i] of targets[i] (0 or negative disables the clamp).
		// Pass null targets or count <= 0 to clear tethers
		virtual void SetParticleTethers(const Vec3* targets, const float* stiffness, const float* maxDistance, int32 count) = 0;

		// Moves every particle to positions[i] at rest (position = previous = positions[i]) without clearing links, colliders or settings, and zeroes the step accumulator
		virtual void SnapPositions(const Vec3* positions, int32 count) = 0;

		// Transforms every particle's position and previous position by transform (e.g. Inverse(currModel) * prevModel to preserve world-space inertia in a moving local frame)
		virtual void TransformState(const Matrix4x4& transform) = 0;

		// Configures a stiffened boning band along the given seam edges (pairs of particle indices, 2 * edgeCount entries).
		// bandHalfWidth is the edge-graph geodesic distance in metres around the seam edges over which stiffness falls off.
		// boningStiffness in [0, 1] raises bend stiffness in the band and adds along-seam bone chords and band stretch/shear passes (0 clears the band)
		virtual void SetBoningBand(const int32* seamEdgePairs, int32 edgeCount, float bandHalfWidth, float boningStiffness) = 0;

		// Optional GPU compute solver (e.g. from IRenderer::GPUClothSolver()). Pass null to force CPU.
		// When set and available, Advance and UpdateNormals run on the GPU; if unavailable or if a mesh collider lacks an SDF, the CPU solver runs automatically
		virtual void SetGPUSolver(Graphics::IGPUClothSolver* solver) = 0;
		[[nodiscard]] virtual bool IsUsingGPU() const = 0;

		// Controls whether SetColliderMesh builds the narrow-band 3D SDF on the GPU when a GPU solver with SDF build shaders is available (default true)
		virtual void SetUseGpuSdf(bool enabled) = 0;

		struct ColliderSetupTimings
		{
			Time::ticks weldAndGridTicks = 0;
			Time::ticks sdfBuildTicks = 0;
			Time::ticks sdfUploadTicks = 0;
			Time::ticks pinSnapTicks = 0;
			Time::ticks armholeConformTicks = 0;
			Time::ticks projectOutTicks = 0;
			int32 keptTriangles = 0;
			int32 sdfVoxels = 0;
			bool sdfBuiltOnGpu = false;
			bool projectOutOnGpu = false;
		};
		virtual void GetLastColliderSetupTimings(OUT ColliderSetupTimings& timings) const = 0;
	};

	ROCOCO_INTERFACE IClothPhysicsSupervisor : IClothPhysics
	{
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_TAILOR_API IClothPhysicsSupervisor* CreateClothPhysics();

	// ---- Garment diagnostics: seam/panel metadata and collider-surface evaluation (shared by Animatrix and headless tools) ----

	enum class EShirtSeamKind : int32
	{
		Neckline = 0,
		Shoulder = 1,
		Armhole = 2,
		Side = 3,
		Underarm = 4,
		Hem = 5,
		Cuff = 6,
		Princess = 7,
		FrontOpening = 8
	};

	// One edge along a named shirt seam or open boundary, in particle indices of the tesselator/cloth
	struct ShirtSeamEdge
	{
		int32 a = 0;
		int32 b = 0;
		EShirtSeamKind kind = EShirtSeamKind::Neckline;
		int32 panel = 0; // EShirtPanel index
	};

	// Extracts the named shirt seam and boundary edges (neckline, shoulder, armhole, side, underarm, hem, cuff) from a tesselator
	// built by ITailor::DraftShirt, deduplicating welded seam edges. Returns the total edge count; writes up to capacity if outEdges is non-null
	ROCOCO_TAILOR_API int32 ExtractShirtSeamEdges(
		const Graphics::IClothTesselator& tesselator,
		OUT ShirtSeamEdge* outEdges,
		int32 capacity);

	// Writes the EShirtPanel index (0 Front, 1 Back, 2 LeftSleeve, 3 RightSleeve) for each triangle of tesselator.
	// Returns total triangle count; writes up to capacity if outTrianglePanels is non-null
	ROCOCO_TAILOR_API int32 ExtractShirtTrianglePanels(
		const Graphics::IClothTesselator& tesselator,
		OUT int32* outTrianglePanels,
		int32 capacity);

	// Returns a short ASCII name for a seam kind ("neckline", "shoulder", "armhole", "side", "underarm", "hem", "cuff")
	// Marks the bind-pose body triangles that a settled garment covers, so a renderer can hide them under an opaque garment instead of letting the body show through it.
	// clothVertices/clothTriangles are the settled garment in bind pose, bodyVertices/bodyTriangles the bind-pose body. bodyTriangleRegions, if given, is the region mask of each
	// body triangle (ClassifyBodyTrianglesByRegion), and only triangles whose region is within allowedRegionMask can be covered (Torso | Pelvis | LeftArm | RightArm for a shirt, Pelvis | LeftLeg | RightLeg for trousers), so other regions never are (none are covered if bodyTriangleRegions is null). A cloth edge shared by only one cloth triangle is an open boundary (neckline, cuff mouths,
	// hem, lapel edges), and a body triangle with any vertex nearer than boundaryMargin (about 0.020 m) to an open-boundary cloth vertex is not covered. Otherwise a body triangle is
	// covered when an outward ray along its normal, from 0.015 m inside to 0.080 m outside its centroid, hits a cloth triangle whose plane is roughly parallel to it (|Dot| > 0.25),
	// and each of its three vertices is either hit the same way or within 0.030 m of the cloth. The body's outward side is taken from the volume it encloses. Uses spatial grids.
	// Writes bodyTriangleCount entries (1 covered, 0 not) to outBodyTriangleCovered
	ROCOCO_TAILOR_API void ComputeCoveredBodyTriangles(
		const Vec3* clothVertices,
		int32 clothVertexCount,
		const Maths::Physics::ParticleTriangle* clothTriangles,
		int32 clothTriangleCount,
		const Vec3* bodyVertices,
		int32 bodyVertexCount,
		const Maths::Triangulation::IndexTriangle* bodyTriangles,
		int32 bodyTriangleCount,
		const uint32* bodyTriangleRegions,
		float boundaryMargin,
		OUT uint8* outBodyTriangleCovered,
		uint32 allowedRegionMask = BodyRegionMask::Torso | BodyRegionMask::Pelvis | BodyRegionMask::LeftArm | BodyRegionMask::RightArm);

	// Moves collar or lapel particles that are nearer than clearance in front of the front bodice, or behind it, out along the bodice's outward normal until they are clearance in
	// front of it. trianglePanels gives the panel of each triangle, frontPanel and collarPanel are panel indices, forward the body's forward. Collar particles further than maxReach
	// from the front bodice are left alone. Returns the number of particles moved. See rococo.tailor.diag.cpp
	ROCOCO_TAILOR_API int32 LiftCollarInFrontOfBodice(
		Vec3* positions,
		int32 particleCount,
		const Maths::Physics::ParticleTriangle* triangles,
		int32 triangleCount,
		const int32* trianglePanels,
		int32 frontPanel,
		int32 collarPanel,
		Vec3 forward,
		float clearance,
		float maxReach);

	[[nodiscard]] ROCOCO_TAILOR_API cstr ShirtSeamKindName(EShirtSeamKind kind);

	// Returns a short ASCII name for a shirt panel ("front", "back", "left_sleeve", "right_sleeve")
	[[nodiscard]] ROCOCO_TAILOR_API cstr ShirtPanelName(EShirtPanel panel);

	// Per-particle surface diagnostic against a collider mesh
	struct GarmentParticleDiag
	{
		float signedDistance = 0;    // Metres: negative means under the collider surface
		float penetrationDepth = 0;  // Metres inside the collider (> 0 only when isInside != 0)
		int32 nearestBodyTriangle = -1;
		uint8 isInside = 0;          // 1 if signedDistance < -1.5 mm (and not over an open body rim)
		uint8 isPinned = 0;          // 1 if particle is pinned
		uint8 pad[2] = { 0, 0 };
	};

	// Per-triangle diagnostic against a collider mesh
	struct GarmentTriangleDiag
	{
		float area = 0;              // Triangle area, m^2
		float normalDotBody = 0;     // Dot(clothNormal, nearestBodyOutwardNormal): negative means flipped inward
		uint8 isInverted = 0;        // 1 if triangle faces strongly inward relative to the body surface
		uint8 isPenetrating = 0;     // 1 if any vertex or the centroid is inside the collider
		uint8 isDegenerate = 0;      // 1 if near-zero area
		uint8 pad = 0;
	};

	// Summary metrics of one garment evaluation
	struct GarmentDiagnosticsSummary
	{
		int32 particleCount = 0;
		int32 triangleCount = 0;
		int32 pinnedCount = 0;
		int32 insideParticleCount = 0;
		int32 penetratingTriangleCount = 0;
		int32 invertedTriangleCount = 0;
		int32 degenerateTriangleCount = 0;
		float maxPenetrationDepth = 0;      // Metres
		int32 worstPenetrationParticle = -1;
		Vec3 worstPenetrationPos{ 0, 0, 0 };
		float hemZ = 0;                     // Lowest Z of bodice (or all particles if panels omitted)
		float topZ = 0;                     // Highest Z of garment
		float lateFrameMaxMotion = 0;       // Max free-particle displacement from prevPositions, metres (0 if prevPositions is null)
		float waistReversalMetres = 0;      // Z span of inward-folded bodice triangles in the waist band
		bool isWaistMonotonic = true;       // False if waistReversalMetres > 1.5 cm
	};

	// Evaluates garment particle and triangle diagnostics against a collider mesh in the same world/model space.
	// pinnedFlags (optional, particleCount), trianglePanels (optional, triangleCount), prevPositions (optional, particleCount),
	// outParticleDiags (optional, particleCount) and outTriangleDiags (optional, triangleCount) may each be null
	ROCOCO_TAILOR_API void EvaluateGarmentDiagnostics(
		const Vec3* clothPositions,
		int32 particleCount,
		const Maths::Physics::ParticleTriangle* clothTriangles,
		int32 triangleCount,
		const Vec3* bodyVertices,
		int32 bodyVertexCount,
		const Maths::Triangulation::IndexTriangle* bodyTriangles,
		int32 bodyTriangleCount,
		const uint8* pinnedFlags,
		const int32* trianglePanels,
		const Vec3* prevPositions,
		OUT GarmentDiagnosticsSummary& summary,
		OUT GarmentParticleDiag* outParticleDiags,
		OUT GarmentTriangleDiag* outTriangleDiags);
}
