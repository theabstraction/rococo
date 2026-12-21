// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// rococo.animatrix: interfaces shared between the implementation files of the animatrix, kept apart from the public animatrix.h

#include "animatrix.h"
#include <components/rococo.ecs.roid.h>
#include <components/rococo.components.skeleton.h>
#include <rococo.tailor.h>
#include <vector>

namespace Rococo::Animatrix
{
	namespace ApparelInput
	{
	// Gathers the doll for rococo.apparel from the animatrix's ECS entities: the body's sub model and pose, and the followers' sub models.
	// A follower named "Hair" is not skin, so it is passed as nullptr, as the animatrix used to skip it
	inline bool GatherDollApparelInput(const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount,
		std::vector<const Dolls::Geometry::ISubModel*>& followerModels, OUT Apparel::DollApparelInput& input)
	{
		auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
		auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
		auto* pose = skeleton ? skeleton->DollPose() : nullptr;
		if (!subModel || !pose) return false;
		followerModels.assign((size_t)max(followerCount, 0), nullptr);
		for (int32 i = 0; followerIds && i < followerCount; i++)
		{
			if (i < doll.followerCount && Strings::EqI(doll.followers[i].c_str(), "Hair")) continue;
			auto followerSkel = Components::API::ForISkeletonComponent::Get(followerIds[i]);
			followerModels[(size_t)i] = followerSkel ? followerSkel->DollSubModel() : nullptr;
		}
		input.body = subModel;
		input.pose = pose;
		input.followers = followerModels.empty() ? nullptr : followerModels.data();
		input.followerCount = followerCount;
		input.leftLeg = doll.leftLeg.c_str();
		input.rightLeg = doll.rightLeg.c_str();
		input.modelForward = doll.modelForward;
		input.capsules = doll.weaponRig.capsules;
		input.capsuleCount = doll.weaponRig.capsuleCount;
		return true;
	}
	}

	// ---- animatrix.skinned.shirt.cpp ----

	// What the skin link debug draw of a skinned shirt shows
	enum class ESkinLinkDebug : int32
	{
		Off = 0,
		All,               // A rod from every cloth particle to the body point it took its skin weights from
		SeamsAndSuspects   // Only the seam particles (such as the armholes) and the suspect links: mismatched, fallback, unmatched or longer than 3 cm
	};

	// A tailored shirt drafted and settled in the doll's bind model space, skinned from the body and its skin followers, and deformed each frame from the doll's live pose
	ROCOCO_INTERFACE ISkinnedShirt
	{
		[[nodiscard]] virtual bool IsCreated() const = 0;
		// The body triangles, LOD 0 in the order the renderer mesh bakes them (section by section), that the settled shirt covers (Tailor::ComputeCoveredBodyTriangles).
		// Empty while the shirt is not created
		// Writes the count and returns the flags, one per body triangle
		[[nodiscard]] virtual const uint8* CoveredBodyTriangles(OUT int32& count) const = 0;
		// The ECS entity of the shirt, valid while it is created
		[[nodiscard]] virtual Components::ROID EntityId() const = 0;
		// Drafts and settles the shirt for the doll bodyId, named meshName, and skins it from the body and followerIds. Destroys any earlier shirt. False if it could not be made
		virtual bool Create(Platform& platform, cstr meshName, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount, const ShirtSettings& shirtSettings = ShirtSettings()) = 0;
		// Updates only the body colour on the existing shirt mesh immediately, without re-draping
		virtual void SetBodyColour(Platform& platform, EShirtSleeveColour colour) = 0;
		// Updates only the sleeve colour on the existing shirt mesh immediately, without re-draping
		virtual void SetSleeveColour(Platform& platform, EShirtSleeveColour colour) = 0;
		// Takes the body, sleeve and cuff colours of the settings, presets or colours chosen with the colour picker, without re-draping
		virtual void SetColours(Platform& platform, const ShirtSettings& settings) = 0;
		// Updates only the cuff colour on the existing shirt mesh immediately, without re-draping
		virtual void SetCuffColour(Platform& platform, EShirtSleeveColour colour) = 0;
		// Swaps the procedural weave pixel shader on the existing shirt mesh immediately, without re-draping
		virtual void SetWeave(Platform& platform, EShirtWeave weave) = 0;
		// Changes the fabric subdivision density exponent (0..6 -> ~10k * 2^n mesh points) without re-draping
		virtual void SetMeshDensityExp(Platform& platform, int32 densityExp) = 0;
		// Layers the shirt with the trousers: tucked hides the shirt below the trouser waist, untucked lets its bottom out over the trouser surface. Null trousers means no trousers
		virtual void SetTrouserLayer(const Vec3* trouserBindPositions, int32 trouserCount, float waistHeight, cr_vec3 up, bool tucked) = 0;
		// Moves the shirt with the doll bodyId and skins it from the doll's pose
		virtual void Update(Platform& platform, Components::ROID bodyId) = 0;
		// Removes the shirt's entity
		virtual void Destroy(Platform& platform) = 0;
		// The skin link debug draw: which mode it is in, and the entity of its rods, which is added to the scene while it is not Off
		virtual void SetLinkDebugMode(ESkinLinkDebug mode) = 0;
		[[nodiscard]] virtual ESkinLinkDebug LinkDebugMode() const = 0;
		[[nodiscard]] virtual Components::ROID LinkDebugEntityId() const = 0;
		// Seam, pin and penetration/inverted-triangle debug overlay (off by default, zero cost when off)
		virtual void SetDiagOverlay(bool isOn) = 0;
		[[nodiscard]] virtual bool IsDiagOverlay() const = 0;
		[[nodiscard]] virtual Components::ROID DiagOverlayEntityId() const = 0;
		// Dumps the current posed body collider, skinned shirt mesh and animatrix.cloth.dump.sexml
		virtual bool DumpSnapshot(cstr dollName, OUT char* outPath, size_t outPathCapacity, OUT char* outError, size_t outErrorCapacity) const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ISkinnedShirt* CreateSkinnedShirt();

	// Layers a shirt with the trousers, in one space (animatrix.skinned.shirt.cpp): tucked draws it in inside the trousers, untucked lets it out over them. The tucked clip is the drawer's
	void LayerShirtOverTrousers(const Vec3* shirt, int32 shirtCount, const Vec3* trousers, int32 trouserCount, float waistHeight, cr_vec3 up, bool tucked, std::vector<Vec3>& layered);


		// ---- animatrix.skinned.trousers.cpp ----

		// Tailored trousers drafted and settled in the doll's bind model space, skinned from the body, and deformed each frame from the doll's pose
		ROCOCO_INTERFACE ISkinnedTrousers
		{
			[[nodiscard]] virtual bool IsCreated() const = 0;
			// The body triangles, LOD 0 in the order the renderer mesh bakes them, that the settled trousers cover, within the pelvis and the legs only
			[[nodiscard]] virtual const uint8* CoveredBodyTriangles(OUT int32& count) const = 0;
			[[nodiscard]] virtual Components::ROID EntityId() const = 0;
			virtual bool Create(Platform& platform, cstr meshName, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount, const TrousersSettings& settings) = 0;
			// Changes the colour or the weave on the existing mesh, without re-drafting
			virtual void SetColour(Platform& platform, EShirtSleeveColour colour) = 0;
		// Takes the colour, preset or chosen with the colour picker, and the weave of the settings, without re-drafting
		virtual void SetAppearance(Platform& platform, const TrousersSettings& settings) = 0;
			virtual void SetWeave(Platform& platform, EShirtWeave weave) = 0;
			virtual void Update(Platform& platform, Components::ROID bodyId) = 0;
			// The skin link debug draw, as the shirt's: which mode it is in, and the entity of its rods, which is added to the scene while it is not Off
			virtual void SetLinkDebugMode(ESkinLinkDebug mode) = 0;
			[[nodiscard]] virtual ESkinLinkDebug LinkDebugMode() const = 0;
			[[nodiscard]] virtual Components::ROID LinkDebugEntityId() const = 0;
			virtual void Destroy(Platform& platform) = 0;
			// The height of the trouser waist, along the body up axis, while the trousers are created. 0 otherwise
			[[nodiscard]] virtual float WaistHeight() const = 0;
			// Flares the top 3 cm of the waistband out radially by up to flareMetres at the waist, so a tucked shirt stays hidden behind it. 0 restores the settled waistband
		virtual void SetWaistbandFlare(float flareMetres) = 0;
		// The settled bind-pose trouser particles, valid while the trousers are created
			[[nodiscard]] virtual const Vec3* BindPositions(OUT int32& count) const = 0;
			virtual void Free() = 0;
		};

		[[nodiscard]] ISkinnedTrousers* CreateSkinnedTrousers();
	// ---- animatrix.soles.cpp ----

	// Shoe soles fitted to the doll's own feet, built from the bind-pose foot geometry with the rim tesselator, and attached rigidly to the foot bones
	ROCOCO_INTERFACE IShoeSoles
	{
		[[nodiscard]] virtual bool IsCreated() const = 0;
		// The ECS entity of the soles, valid while they are created
		[[nodiscard]] virtual Components::ROID EntityId() const = 0;
		// How far wearing the soles raises the doll, so the bottom of the soles rests on the floor. 0 while they are not created
		[[nodiscard]] virtual float LiftHeight() const = 0;
		// Builds the soles for the doll bodyId from its feet and those of its followers. Destroys any earlier soles. False if the feet could not be found
		virtual bool Create(Platform& platform, cstr meshName, const DollSettings& doll, Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount, const SolesSettings& settings) = 0;
		// Changes only the colour, without rebuilding
		virtual void SetAppearance(Platform& platform, const SolesSettings& settings) = 0;
		// Moves the soles with the doll and attaches each rigidly to its foot bone, as posed now
		virtual void Update(Platform& platform, Components::ROID bodyId) = 0;
		virtual void Destroy(Platform& platform) = 0;
		// The body triangles, LOD 0 in the order the renderer mesh bakes them, of the feet hidden below the entrance of a closed shoe or open-toe shoe. All 0 for soles only and sandals
		[[nodiscard]] virtual const uint8* HiddenFootTriangles(OUT int32& count) const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IShoeSoles* CreateShoeSoles();

	// What ApplySoleLift last did to a doll's bodies, so a lift is never added twice when nothing else moved the doll
	struct SoleLiftState
	{
		bool applied = false;
		float lift = 0;
		float lastZ = 0;
	};

	// Raises the doll body and its followers by lift metres along world z (0 puts them back). Call it after the doll's placement for the frame
	void ApplySoleLift(Components::ROID bodyId, const Components::ROID* followerIds, int32 followerCount, float lift, SoleLiftState& state);

	// Gives a garment entity drawn in the doll's model space (the skinned shirt, the skinned trousers and their debug draws) the doll's model matrix and scale as they are now,
	// so it follows the doll's sole lift. Call it after ApplySoleLift: a garment updated before the lift would otherwise keep the doll's unlifted placement
	void FollowDollModel(Components::ROID dollBodyId, Components::ROID garmentId);

	// Moves a garment entity drawn in world space with an identity model matrix (the Cloth mode shirt and its debug draws) up by lift metres along world z
	void LiftWorldEntity(Components::ROID garmentId, float lift);

	// Shared procedural weave shader paths and uniform k x k Phong subdivision helpers for both skinned and Cloth-mode shirts
	namespace ShirtWeave
	{
		[[nodiscard]] cstr PixelShaderPath(EShirtWeave weave);
		[[nodiscard]] bool IsShaderAvailable(Platform& platform, EShirtWeave weave);
		[[nodiscard]] int32 ChooseSubdivisionFactor(int32 baseVertices, int32 baseEdges, int32 baseTriangles, int32 densityExp, OUT int32& outActualPoints);
		[[nodiscard]] Vec3 EvalPhongPosition(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& n0, const Vec3& n1, const Vec3& n2, float u, float v, float w);
	}

	// The skin link debug draw of animatrix.skinned.shirt.cpp, shared with the shirt of the Cloth mode
	namespace SkinLinks
	{
		constexpr float SHIRT_LINK_TRANSPARENCY = 0.6f; // The shirt is dithered away this much while the links show

		// Builds (or rebuilds) the mesh of rods and balls of the links, named meshName, into debugEntityId, which is made if it is not active.
		// clothPositions (clothCount) are the cloth particles as drawn now, bodyPositions (bodyCount) the body vertices as posed now, both in the same space
		void BuildMesh(
			Platform& platform,
			cstr meshName,
			ESkinLinkDebug linkDebugMode,
			const Tailor::SkinTransferDebugLink* debugLinks,
			int32 linkCount,
			const Vec3* clothPositions,
			int32 clothCount,
			const Vec3* bodyPositions,
			int32 bodyCount,
			const Maths::Triangulation::IndexTriangle* bodyTriangles,
			int32 bodyTriangleCount,
			Components::ROID& debugEntityId);

		// Deprecates the entity of the links, if it is active
		void DestroyMesh(Platform& platform, Components::ROID& debugEntityId);
	}

	// ---- animatrix.shirt.diag.cpp: SEXML/OBJ snapshot dump and 3D seam/pin/penetration overlay, shared by Cloth and Skinned modes ----

	namespace ShirtDiag
	{
		struct SnapshotParams
		{
			cstr modeName = "cloth";
			cstr dollName = "";
			ShirtSettings shirtSettings;
			float clothStiffness = 0;
			float clothDamping = 0;
			bool isWindOn = false;
			bool isShirtWindOn = false;
			int32 skinLinkDebug = 0;
			Vec3 bodyForward{ 1, 0, 0 };
			Vec3 bodyUp{ 0, 0, 1 };
			const Tailor::TailorCapsule* capsules = nullptr;
			int32 capsuleCount = 0;
			const Vec3* clothPositions = nullptr;
			const Vec3* prevClothPositions = nullptr;
			int32 particleCount = 0;
			const Maths::Physics::ParticleTriangle* clothTriangles = nullptr;
			int32 triangleCount = 0;
			const uint8* pinnedFlags = nullptr;
			const int32* trianglePanels = nullptr;
			const Tailor::ShirtSeamEdge* seamEdges = nullptr;
			int32 seamEdgeCount = 0;
			const Vec3* bodyVertices = nullptr;
			int32 bodyVertexCount = 0;
			const Maths::Triangulation::IndexTriangle* bodyTriangles = nullptr;
			int32 bodyTriangleCount = 0;
		};

		// Writes animatrix_shirt_dump/animatrix.cloth.dump.sexml + companion body/shirt OBJs.
		// On success writes the full path to animatrix.cloth.dump.sexml into outPath and returns true.
		bool WriteSnapshot(
			const SnapshotParams& params,
			OUT char* outPath,
			size_t outPathCapacity,
			OUT char* outError,
			size_t outErrorCapacity);

		// Builds (or rebuilds) the 3D diagnostic overlay mesh (colour-coded seams, pinned vertex crosses, red penetrating/inverted triangles).
		void BuildOverlayMesh(
			Platform& platform,
			cstr meshName,
			const Vec3* clothPositions,
			int32 particleCount,
			const Maths::Physics::ParticleTriangle* clothTriangles,
			int32 triangleCount,
			const uint8* pinnedFlags,
			const int32* trianglePanels,
			const Tailor::ShirtSeamEdge* seamEdges,
			int32 seamEdgeCount,
			const Vec3* bodyVertices,
			int32 bodyVertexCount,
			const Maths::Triangulation::IndexTriangle* bodyTriangles,
			int32 bodyTriangleCount,
			Components::ROID& overlayEntityId);

		// Deprecates the overlay entity if active
		void DestroyOverlayMesh(Platform& platform, Components::ROID& overlayEntityId);

		// The skinned shirt of rococo.apparel, read through its public interface (ISkinnedShirtGeometry: GetClothData and GetSkinLinkData)
		// Writes the snapshot of the skinned shirt. settings and skinLinkDebug are the animatrix's own shirt settings and skin link debug mode
		bool WriteSkinnedShirtSnapshot(
			const Apparel::ISkinnedShirtGeometry& shirt,
			const ShirtSettings& settings,
			int32 skinLinkDebug,
			cstr dollName,
			OUT char* outPath,
			size_t outPathCapacity,
			OUT char* outError,
			size_t outErrorCapacity);

		// Builds (or rebuilds) the overlay mesh of the skinned shirt, named meshName, into overlayEntityId
		void BuildSkinnedShirtOverlayMesh(Platform& platform, cstr meshName, Apparel::ISkinnedShirtGeometry& shirt, Components::ROID& overlayEntityId);
	}
}
