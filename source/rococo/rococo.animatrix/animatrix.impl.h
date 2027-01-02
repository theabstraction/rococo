// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// rococo.animatrix: interfaces shared between the implementation files of the animatrix, kept apart from the public animatrix.h

#include "animatrix.h"
#include <components/rococo.ecs.roid.h>
#include <components/rococo.components.skeleton.h>
#include <rococo.tailor.h>
#include <rococo.apparel.rendering.h>
#include <chrono>
#include <vector>

#include <rococo.renderer.types.h>
#include <rococo.io.h>
#include <rococo.mplat.h>
#include <rococo.sexml.h>
#include <rococo.strings.h>

namespace Rococo::Graphics { ROCOCO_INTERFACE IParticles; } // For the combat effects, drawn as plasma particles

namespace Rococo::Animatrix
{
	// True only while saved files are being hot reloaded. Those edits may keep a status message, so a half-written file can be corrected and saved again
	inline thread_local bool isHotReloadingDoll = false;

	struct HotReloadDollScope
	{
		bool previous;
		explicit HotReloadDollScope(bool enabled): previous(isHotReloadingDoll)
		{
			isHotReloadingDoll = enabled;
		}
		~HotReloadDollScope()
		{
			isHotReloadingDoll = previous;
		}
		HotReloadDollScope(const HotReloadDollScope&) = delete;
		HotReloadDollScope& operator=(const HotReloadDollScope&) = delete;
	};

	// ---- The debug draws of the garments that rococo.apparel.rendering makes for the locomotion stage ----

	// The skin link debug draw, the diagnostic overlay and the snapshot of the skinned shirt that the doll dresser of rococo.apparel.rendering owns.
	// It draws nothing of the shirt itself: it reads the shirt through dresser->InspectSkinnedShirt(...) and dresser->ShirtEntityId()
	ROCOCO_INTERFACE ISkinnedShirtDebug
	{
		// The doll dresser whose shirt is drawn, which must outlive this object, or nullptr for none
		virtual void SetDollDresser(Apparel::IDollDresser* dresser) = 0;
		virtual void SetLinkDebugMode(ESkinLinkDebug mode) = 0;
		[[nodiscard]] virtual ESkinLinkDebug LinkDebugMode() const = 0;
		// The entity of the rods of the links, while the mode is not Off and the shirt is made
		[[nodiscard]] virtual Components::ROID LinkDebugEntityId() const = 0;
		virtual void SetDiagOverlay(bool isOn) = 0;
		[[nodiscard]] virtual bool IsDiagOverlay() const = 0;
		[[nodiscard]] virtual Components::ROID DiagOverlayEntityId() const = 0;
		// Draws the links and the overlay for the shirt as posed now, and sets the shirt's transparency while the links show. Call it after the doll dresser's Update.
		// settings are the animatrix's shirt settings, which the snapshot records
		virtual void Update(Platform& platform, Components::ROID bodyId, const ShirtSettings& settings) = 0;
		// Removes the debug entities
		virtual void Destroy(Platform& platform) = 0;
		virtual bool DumpSnapshot(cstr dollName, const ShirtSettings& settings, OUT char* outPath, size_t outPathCapacity, OUT char* outError, size_t outErrorCapacity) const = 0;
		virtual void Free() = 0;
	};

	// meshPrefix is the stage's own, such as animatrix.stage or animatrix.weapons: the debug meshes are named <meshPrefix>.shirt.skinlinks and <meshPrefix>.shirt.diag
	[[nodiscard]] ISkinnedShirtDebug* CreateSkinnedShirtDebug(cstr meshPrefix);

	// The skin link debug draw of the trousers that the doll dresser of rococo.apparel.rendering owns, read through dresser->InspectSkinnedTrousers(...) and dresser->TrousersEntityId()
	ROCOCO_INTERFACE ISkinnedTrousersDebug
	{
		virtual void SetDollDresser(Apparel::IDollDresser* dresser) = 0;
		virtual void SetLinkDebugMode(ESkinLinkDebug mode) = 0;
		[[nodiscard]] virtual ESkinLinkDebug LinkDebugMode() const = 0;
		[[nodiscard]] virtual Components::ROID LinkDebugEntityId() const = 0;
		// Draws the links for the trousers as posed now, and sets the trousers' transparency while the links show. Call it after the doll dresser's Update
		virtual void Update(Platform& platform, Components::ROID bodyId) = 0;
		virtual void Destroy(Platform& platform) = 0;
		virtual void Free() = 0;
	};

	// meshPrefix is the stage's own, such as animatrix.stage or animatrix.weapons: the debug mesh is named <meshPrefix>.trousers.skinlinks
	[[nodiscard]] ISkinnedTrousersDebug* CreateSkinnedTrousersDebug(cstr meshPrefix);

	// ---- animatrix.armour.cpp: procedural headwear and plate armour skinned to the doll's live pose ----

	// Narrow footwear clip info for chainmail/scale mail: hides leg/foot mail below the Wellington top rim
	struct MailFootwearClip
	{
		bool clipWellington = false;
		float bootHeight = 0.25f;
		float heelElevation = 0.0f;
		Apparel::BootOpening bootOpenings[2];
	};

	struct ShieldGrip
	{
		int32 handSlot = -1; // 0 = left, 1 = right
		int32 handBone = -1;
		Vec3 localCentre{ 0, 0, 0 }; // Handle bar centre in handBone local space
		Vec3 localAxis{ 0, 0, 1 };   // Unit handle bar axis in handBone local space
		float radius = 0.012f;
	};

	// Which bits of the hair a headwear type covers, and so which bits are flattened against the scalp.
	// The hair mesh honours these flags. Covered hair stays drawn. None leaves every bit of hair as it was.
	enum EHairOcclusion : int32
	{
		HAIR_OCCLUSION_NONE = 0,
		HAIR_OCCLUSION_TOP = 1 << 0,    // The crown
		HAIR_OCCLUSION_BACK = 1 << 1,   // The back of the head. A bonnet's rear, down to its lower rim
		HAIR_OCCLUSION_SIDES = 1 << 2,  // The sides of the head
		HAIR_OCCLUSION_FRONT = 1 << 3   // The front of the scalp, above the brow or the brim
	};

	// The bits of hair that this headwear covers. Bowler and top hat: the crown and the upper sides, back and front, above the brim.
	// Armet: the top, back, sides and front of the scalp, down to its lower rim. Bascinet: the same, except the open face below the brow.
	// Poke, spoon and capote bonnets: the rear, down to the lower rim of the crown.
	[[nodiscard]] int32 HairOcclusionFlags(EHeadwearType type);

	ROCOCO_INTERFACE IArmourRig
	{
		virtual void Free() = 0;
		[[nodiscard]] virtual bool IsCreated() const = 0;
		[[nodiscard]] virtual Components::ROID EntityId() const = 0;
		// The chainmail or scale mail suit, a separate mesh drawn with the mail sprite shader
		[[nodiscard]] virtual Components::ROID MailEntityId() const = 0;
		virtual void Destroy() = 0;
		virtual void Build(Components::ROID bodyId, const Components::ROID* appendageIds, int32 appendageCount, const DollSettings& doll, const ArmourSettings& settings, bool allowShield = true, const MailFootwearClip& footwearClip = MailFootwearClip{}) = 0;
		virtual void Update(Components::ROID bodyId) = 0;
		[[nodiscard]] virtual bool TryGetShieldGrip(OUT ShieldGrip& grip) const = 0;
	};

	[[nodiscard]] IArmourRig* CreateArmourRig(Platform& platform, cstr ownerName);

	// Bind-pose triangles of the worn plate armour (headwear, cuirass, limb plates, gauntlets), without held shields.
	// A chainmail or scale mail sprite that they cover by more than 85% is not generated
	struct MailArmourOccluders
	{
		std::vector<Vec3> positions; // 3 per triangle
		std::vector<int32> bones;    // Dominant bone of each triangle, or -1
	};

	// ---- animatrix.chainmail.cpp: chainmail and scale mail point sprite suits skinned to the doll's live pose ----

	ROCOCO_INTERFACE IMailRig
	{
		virtual void Free() = 0;
		[[nodiscard]] virtual Components::ROID EntityId() const = 0;
		virtual void Destroy() = 0;
		virtual void Build(Components::ROID bodyId, const DollSettings& doll, const ArmourSettings& settings, const MailFootwearClip& footwearClip = MailFootwearClip{}, const MailArmourOccluders* armourOccluders = nullptr) = 0;
		virtual void Update(Components::ROID bodyId) = 0;
	};

	[[nodiscard]] IMailRig* CreateMailRig(Platform& platform, cstr ownerName);

	// Which garments a fighter is wearing, so buttons appear only where that garment feature exists
	struct ButtonGarment
	{
		bool showShirt = false;
		Apparel::ShirtSettings shirt;
		bool showBodywear = false;
		Apparel::BodywearSettings bodywear;
	};

	// Garment buttons as sprite quads, placed and skinned like chainmail
	ROCOCO_INTERFACE IButtonRig
	{
		virtual void Free() = 0;
		[[nodiscard]] virtual Components::ROID EntityId() const = 0;
		virtual void Destroy() = 0;
		virtual void Build(Components::ROID bodyId, const DollSettings& doll, const ArmourSettings& settings, const ButtonGarment& garment) = 0;
		virtual void Update(Components::ROID bodyId) = 0;
	};

	[[nodiscard]] IButtonRig* CreateButtonRig(Platform& platform, cstr ownerName);
	// Uploads and binds the contact shadows of the buttons in the current scene, from their current positions.
	// firstPass uploads; the next pass binds the same data again. replayStrength below 0 uses each character's own strength
	void BindButtonContactShadows(Platform& platform, bool firstPass, float replayStrength);
	// ---- animatrix.soles.cpp ----

	// Gives a garment entity drawn in the doll's model space (the skinned shirt, the skinned trousers and their debug draws) the doll's model matrix and scale as they are now,
	// so it follows the doll's sole lift, which the doll dresser of rococo.apparel.rendering applies. Call it after the doll dresser's Update: a debug draw updated before the lift would otherwise keep the doll's unlifted placement
	void FollowDollModel(Components::ROID dollBodyId, Components::ROID garmentId);

	// Moves a garment entity drawn in world space with an identity model matrix (the Cloth mode shirt and its debug draws) up by lift metres along world z
	void LiftWorldEntity(Components::ROID garmentId, float lift);

	// ---- animatrix.apparel.input.cpp: the animatrix's doll and garment settings as the doll dresser of rococo.apparel.rendering takes them, shared by the locomotion, Weapons and Cloth stages ----

	// Copies the doll the animatrix config gives, whether it was read from a doll file or defined inline, into the description rococo.apparel.rendering takes
	void ToDollDescription(const DollSettings& src, OUT Apparel::DollDescription& dst);

	// Builds the outfit the doll dresser is given from a stage's garment settings, which garments are shown, and which kind of shirt the stage uses
	[[nodiscard]] Apparel::Outfit MakeDressedOutfit(const ShirtSettings& shirt, const TrousersSettings& trousers, const ShoeSettings& soles, const TightsSettings& tights, const BodywearSettings& bodywear, bool isShirtShown, bool isTrousersShown, bool isSolesShown, bool isTightsShown, bool isBodywearShown, Apparel::EShirtKind shirtKind);

	// Shared procedural weave shader paths for both skinned and Cloth-mode shirts
	namespace ShirtWeave
	{
		[[nodiscard]] cstr PixelShaderPath(EShirtWeave weave);
		[[nodiscard]] bool IsShaderAvailable(Platform& platform, EShirtWeave weave);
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
		void BuildSkinnedShirtOverlayMesh(Platform& platform, cstr meshName, const Apparel::ISkinnedShirtGeometry& shirt, Components::ROID& overlayEntityId);
	}

	// ---- animatrix.pose.stage.cpp: model-agnostic bone-local pitch/yaw/roll axes shared with Combat ----

	// Unit local axes of a skeleton's bind bone frames:
	// yawAxis is the bone's long (twist) axis, pitchAxis is the flexion hinge axis, rollAxis is the remaining orthogonal axis.
	// Composed as rLocal = RotationAboutAxis(pitchAxis, pitch) * RotationAboutAxis(rollAxis, roll) * RotationAboutAxis(yawAxis, yaw), so yaw stays on the bone long axis.
	struct PoseLocalAxes
	{
		Vec3 pitchAxis{ 0.0f, 0.0f, 1.0f };
		Vec3 yawAxis{ 0.0f, 1.0f, 0.0f };
		Vec3 rollAxis{ 1.0f, 0.0f, 0.0f };
	};

	[[nodiscard]] PoseLocalAxes DetectPoseLocalAxes(const Dolls::Skinning::ISkeletonPose& pose, cr_vec3 modelForward);
	[[nodiscard]] Matrix4x4 ComposeLocalBoneRotation(const PoseLocalAxes& axes, float pitchDeg, float yawDeg, float rollDeg);
	[[nodiscard]] Matrix4x4 MirrorLocalBoneRotation(
		const Dolls::Skinning::ISkeletonPose& pose,
		int32 srcBone,
		int32 dstBone,
		const Matrix4x4& srcLocalRotation,
		cr_vec3 mirrorNormal);

	// ---- animatrix.hair.cards.cpp: procedural 256x2048 hair card strip textures and mip chains ----

	ROCOCO_INTERFACE IHairCardTextures
	{
		virtual void EnsureGenerated(const HairCardSettings& settings) = 0;
		[[nodiscard]] virtual ID_TEXTURE ColourTexture() const = 0;
		[[nodiscard]] virtual ID_TEXTURE PaletteTexture() const = 0;
		[[nodiscard]] virtual ID_TEXTURE NormalTexture() const = 0;
		[[nodiscard]] virtual ID_TEXTURE SrmfTexture() const = 0;
		[[nodiscard]] virtual ID_TEXTURE TangentTexture() const = 0;
		[[nodiscard]] virtual ID_TEXTURE PreviewTexture(EHairMapPreview map) const = 0;
		virtual void ReleaseGpu() = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IHairCardTextures* CreateHairCardTextures(Platform& platform);

	// ---- animatrix.hair.braid.cpp: procedural braided bundle texture for hair buns ----

	ROCOCO_INTERFACE IHairBraidTextures
	{
		// Generates, if needed, the three strand braid maps for this depth strength, and gives the colour scales, normal, SRMF and strand tangent maps
		virtual void GetMaps(float depthStrength, OUT ID_TEXTURE& scales, OUT ID_TEXTURE& normal, OUT ID_TEXTURE& srmf, OUT ID_TEXTURE& tangent) = 0;
		// The same maps for the untwisted plait used by a braided ponytail. straight selects that variant; false is the twisted bun map
		virtual void GetMaps(float depthStrength, bool straight, OUT ID_TEXTURE& scales, OUT ID_TEXTURE& normal, OUT ID_TEXTURE& srmf, OUT ID_TEXTURE& tangent) = 0;
		// Signed braid relief at texture coordinates (u, v), as a fraction of the bun tube radius, scaled by depth strength; 0 at depth 0
		virtual float SampleRelief(float depthStrength, float u, float v) const = 0;
		virtual float SampleRelief(float depthStrength, float u, float v, bool straight) const = 0;
		// Releases the depth-dependent textures of every depth not in liveDepths. The caller must list the depth of every mesh still bound to this cache,
		// because the renderer frees a released texture at once and does not track mesh sections
		virtual void ReleaseUnused(const std::vector<float>& liveDepths) = 0;
		// Records the depths bound by a combined hairstyle mesh, replacing its previous depths, and releases textures no recorded mesh uses
		virtual void SetCombinedMeshDepths(cstr meshName, const std::vector<float>& depths) = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IHairBraidTextures* CreateHairBraidTextures(Platform& platform);
	constexpr int32 HAIR_BRAID_PERIODS_PER_REPEAT = 2; // Braid periods along V in one braid texture repeat

	// A run of bun vertices inside a combined hairstyle mesh, drawn with its own braid texture
	struct HairBunVertexRange
	{
		uint32 firstVertex = 0;
		uint32 vertexCount = 0;
		float depthStrength = 1.0f;
		int32 shape = 0; // 0 ring bun, 1 braided ponytail. Older baked tails omit this and are ring buns
	};

	// ---- animatrix.hair.partings.cpp: scalp parting curves and layered fan hair card generation ----

	ROCOCO_INTERFACE IHairHeadSurface
	{
		[[nodiscard]] virtual bool IsValid() const = 0;
		[[nodiscard]] virtual Vec3 AxisOrigin() const = 0;
		[[nodiscard]] virtual Vec3 CraniumCentre() const = 0;
		[[nodiscard]] virtual Vec3 HeadFront() const = 0;
		[[nodiscard]] virtual float CrownZ() const = 0;
		[[nodiscard]] virtual float WidestZ() const = 0;
		[[nodiscard]] virtual bool IsPartingPoint(cr_vec3 p) const = 0;
		[[nodiscard]] virtual float PartingLimit(cr_vec3 p) const = 0;
		[[nodiscard]] virtual Vec3 PartingUp() const = 0;
		[[nodiscard]] virtual bool UseSphere(cr_vec3 p) const = 0;
		virtual void QueryProxy(cr_vec3 p, OUT float& outRadius, OUT float& outDrDz, OUT Vec3& outNormal) const = 0;
		[[nodiscard]] virtual float HullExcess(cr_vec3 p) const = 0;
		virtual void PushOutside(Vec3& p, float clearance, OUT Vec3* outNormal = nullptr, float hullShrink = 0.0f) const = 0;
		virtual bool RayPick(cr_vec3 orig, cr_vec3 dir, OUT Vec3& outPos, OUT Vec3& outNormal) const = 0;
		virtual void ProjectToScalp(Vec3& p, OUT Vec3& outNormal) const = 0;
	};

	struct PartingTimer
	{
		std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
		float Ms() const
		{
			return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
		}
	};

	struct PartingTimerScope
	{
		float* target = nullptr;
		const bool* skipped = nullptr;
		PartingTimer timer;
		explicit PartingTimerScope(float* t) : target(t) {}
		PartingTimerScope(const PartingTimerScope&) = delete;
		PartingTimerScope& operator=(const PartingTimerScope&) = delete;
		void Stop()
		{
			if (target && skipped && *skipped) target = nullptr;
			if (target)
			{
				*target = timer.Ms();
				target = nullptr;
			}
		}
		~PartingTimerScope() { Stop(); }
	};

	struct HairStylePartingRecord
	{
		std::vector<Vec3> controlPts;
		HairPartingSideSettings sides[2];
		bool sideGenerated[2] = { false, false };
		std::vector<Vec3> flowControlPts[2];
		float flowRootU[2] = { 0.5f, 0.5f };
		bool mirrored = false;          // Cards of each generated side are also reflected across the head's symmetry plane
	};

	// The head's symmetry plane: lateral is its unit normal, pointing to one side of the head
	struct HairMirrorPlane
	{
		bool valid = false;
		Vec3 origin{ 0.0f, 0.0f, 0.0f };
		Vec3 lateral{ 1.0f, 0.0f, 0.0f };
	};

	struct HairStyleManualCardRecord
	{
		Vec3 rootPos{ 0.0f, 0.0f, 0.0f };
		Vec3 rootNormal{ 0.0f, 0.0f, 1.0f };
		float length = 0.16f;
		float tipWidth = 0.045f;
		int32 lateralLevel = 1;
		uint32 lateralSeed = 101u;
		int32 curlLevel = 1;
		uint32 curlSeed = 202u;
	};

	struct HairStyleBunRecord
	{
		Vec3 attachPos{ 0.0f, 0.0f, 0.0f };
		Vec3 attachNormal{ 0.0f, 0.0f, 1.0f };
		HairBunSettings settings;
	};

	struct HairStyleEditableData
	{
		HairCardSettings cardSettings;
		std::vector<HairStylePartingRecord> partings;
		std::vector<HairStyleManualCardRecord> manualCards;
		std::vector<HairStyleBunRecord> buns;
	};

	// What the hair editor is showing now, for carrying it to the locomotion doll. None means leave that doll's hair as it is
	enum class EHairEditorCarry : int32
	{
		None = 0,
		Editable = 1,   // Unsaved or loaded cards, partings and buns, in head-bone space
		Baked = 2,      // A baked model being viewed, named by bakedFile
		Original = 3,   // The doll's own hair, shown by Show hair without the generated strip
		Applied = 4     // The doll's own hair with the generated strip applied by Apply to hair cards
	};

	struct HairEditorSnapshot
	{
		EHairEditorCarry kind = EHairEditorCarry::None;
		HairStyleEditableData editable;
		HString bakedFile;
		HairCardSettings appliedSettings; // Strip settings of Applied hair
	};

	struct SavedHairStyleEntry
	{
		HString fileName;
		bool isBaked = false;
	};

	ROCOCO_INTERFACE IHairPartingSystem
	{
		virtual void Clear() = 0;
		virtual void BeginNewParting() = 0;
		virtual void CancelNewParting() = 0;
		[[nodiscard]] virtual bool IsCreatingParting() const = 0;
		virtual void SelectParting(int32 index) = 0;
		virtual void DeleteSelectedParting() = 0;
		virtual void ToggleSelectedMirror(const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings, OUT HString& outStatus) = 0;
		virtual bool ToggleSelectedHidden(OUT HString& outStatus) = 0;
		virtual void MoveSelectedPartingUp() = 0;
		virtual void MoveSelectedPartingDown() = 0;
		virtual void SetSideSettings(int32 side, const HairPartingSideSettings& settings) = 0;
		[[nodiscard]] virtual HairPartingSideSettings SideSettings(int32 side) const = 0;
		virtual void MarkAllDirty() = 0;
		virtual void BeginFlowSpline(int32 side) = 0;
		virtual void ClearFlowSpline(int32 side) = 0;
		virtual bool FinishFlowSpline(OUT HString& outStatus) = 0;
		virtual bool UndoFlowSplinePoint(OUT HString& outStatus) = 0;
		virtual void CancelFlowSpline() = 0;
		[[nodiscard]] virtual bool IsDrawingFlowSpline() const = 0;
		virtual void HoverAt(Vec2i cursor, cr_vec3 rayOrig, cr_vec3 rayDir, cr_vec3 camForward, const Matrix4x4& worldToScreen, Vec2i screenSpan, const IHairHeadSurface& surface) = 0;
		virtual bool ClickAt(cr_vec3 rayOrig, cr_vec3 rayDir, cr_vec3 camForward, const IHairHeadSurface& surface, OUT HString& outStatus) = 0;
		virtual bool BeginVertexDrag(Vec2i cursor, cr_vec3 eyePos, cr_vec3 camForward, const Matrix4x4& worldToScreen, Vec2i screenSpan, const IHairHeadSurface& surface) = 0;
		virtual void DragVertexAt(Vec2i cursor, cr_vec3 rayOrig, cr_vec3 rayDir, cr_vec3 camForward, const IHairHeadSurface& surface, OUT HString& outStatus) = 0;
		virtual void DragVertex(cr_vec3 rayOrig, cr_vec3 rayDir, cr_vec3 camForward, const IHairHeadSurface& surface, OUT HString& outStatus) = 0;
		virtual void EndVertexDrag() = 0;
		[[nodiscard]] virtual bool IsDraggingVertex() const = 0;
		virtual bool GenerateSelectedSide(int32 side, const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings) = 0;
		virtual bool ClearSelectedSide(int32 side) = 0;
		virtual void RefreshTextures(IHairCardTextures& textures) = 0;
		virtual void InvalidateHover() = 0;
		virtual void RememberMirrorPlane(const IHairHeadSurface& surface) const = 0;
		virtual void AppendSceneEntities(Graphics::ISceneBuilder& sb) const = 0;
		virtual void GetOverlay(OUT HairPartingOverlay& overlay) const = 0;
		virtual void FillTelemetry(OUT HairCardTelemetry& telemetry) const = 0;
		virtual void AppendAllVertices(const Matrix4x4& worldToHeadLocal, const IHairHeadSurface& surface, OUT std::vector<Graphics::ObjectVertex>& outVerts) const = 0;
		virtual void ExportRecords(const Matrix4x4& worldToHeadLocal, OUT std::vector<HairStylePartingRecord>& outRecords) const = 0;
		virtual void ImportRecords(const std::vector<HairStylePartingRecord>& records, const Matrix4x4& headLocalToWorld, const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings) = 0;
		virtual HairPartingDebug& Debug() = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IHairPartingSystem* CreateHairPartingSystem(Platform& platform);
	void EmitHairPartingSideVertices(const IHairHeadSurface& surface, const HairStylePartingRecord& partRec, int32 partingOrder, int32 sideIdx, const HairMirrorPlane* mirrorPlane, OUT std::vector<Graphics::ObjectVertex>& outVerts);
	void EmitManualHairCardVertices(const IHairHeadSurface& surface, const HairStyleManualCardRecord& cardRec, OUT std::vector<Graphics::ObjectVertex>& outVerts);

	ROCOCO_INTERFACE IHairBunSystem
	{
		virtual void Clear() = 0;
		virtual void BeginNewBun() = 0;
		virtual void BeginMoveBun() = 0;
		virtual void CancelPick() = 0;
		[[nodiscard]] virtual int32 PickMode() const = 0;
		virtual void SelectBun(int32 index) = 0;
		virtual void DeleteSelectedBun() = 0;
		virtual void SetSelectedSettings(const HairBunSettings& settings) = 0;
		[[nodiscard]] virtual HairBunSettings SelectedSettings() const = 0;
		virtual void GetLiveBraidTextures(OUT ID_TEXTURE& scales, OUT ID_TEXTURE& normal, OUT ID_TEXTURE& srmf, OUT ID_TEXTURE& tangent, OUT bool& isStraight, OUT float& depthStrength) = 0;
		virtual void HoverAt(cr_vec3 rayOrig, cr_vec3 rayDir, const IHairHeadSurface& surface) = 0;
		virtual bool ClickAt(cr_vec3 rayOrig, cr_vec3 rayDir, const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings, OUT HString& outStatus) = 0;
		virtual bool GenerateSelected(const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings) = 0;
		virtual void RefitToScalp(const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings) = 0;
		virtual void RefreshTextures(IHairCardTextures& textures) = 0;
		virtual void AppendSceneEntities(Graphics::ISceneBuilder& sb) const = 0;
		virtual void AppendAllVertices(const Matrix4x4& worldToHeadLocal, const IHairHeadSurface& surface, OUT std::vector<Graphics::ObjectVertex>& outVerts, OUT std::vector<HairBunVertexRange>& outRanges) const = 0;
		virtual void ExportRecords(const Matrix4x4& worldToHeadLocal, OUT std::vector<HairStyleBunRecord>& outRecords) const = 0;
		virtual void ImportRecords(const std::vector<HairStyleBunRecord>& records, const Matrix4x4& headLocalToWorld, const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings) = 0;
		virtual void GetOverlay(OUT HairPartingOverlay& overlay) const = 0;
		virtual void FillTelemetry(OUT HairCardTelemetry& telemetry) const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IHairBunSystem* CreateHairBunSystem(Platform& platform);
	void EmitHairBunVertices(cr_vec3 attachPos, cr_vec3 attachNormal, const HairBunSettings& settings, const IHairBraidTextures* braids, OUT std::vector<Graphics::ObjectVertex>& outVerts);
	// Bun axis from the overall skull: the direction out of the cranium centre, averaged over the bun footprint. Independent of single triangles and of the camera
	Vec3 HairBunSkullAxis(const IHairHeadSurface& surface, cr_vec3 attachPos, float footprint, cr_vec3 fallback);
	// Seats the bun so its base rim sinks into the curved scalp: moves attachPos inward along the axis as needed
	Vec3 HairBunSeatedPos(const IHairHeadSurface& surface, cr_vec3 attachPos, cr_vec3 axis, const HairBunSettings& settings);
	void WriteBunSettingsAttributes(Sex::SEXML::ISEXMLBuilder& b, const HairBunSettings& settings);
	void ReadBunSettingsAttributes(const Sex::SEXML::ISEXMLDirective& d, OUT HairBunSettings& settings);
	bool SaveBunSpecSEXML(Platform& platform, cstr name, const HairBunSettings& settings, OUT char* errBuf, size_t errCap);
	bool LoadBunSpecSEXML(Platform& platform, cstr fileName, OUT HairBunSettings& outSettings, OUT char* errBuf, size_t errCap);
	void ListSavedBunSpecs(Platform& platform, OUT std::vector<HString>& outFiles);

	ROCOCO_INTERFACE IHairStyleTextureCache
	{
		virtual IHairCardTextures& GetOrCreate(const HairCardSettings& settings) = 0;
		virtual IHairBraidTextures& Braids() = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IHairStyleTextureCache* CreateHairStyleTextureCache(Platform& platform);
	bool SaveEditableHairStyleSEXML(Platform& platform, cstr name, const HairStyleEditableData& data, OUT char* errBuf, size_t errCap);
	bool LoadEditableHairStyleSEXML(Platform& platform, cstr fileName, OUT HairStyleEditableData& outData, OUT char* errBuf, size_t errCap);
	bool SaveBakedHairStyleModel(Platform& platform, cstr name, const HairCardSettings& cardSettings, const std::vector<Graphics::ObjectVertex>& headLocalVerts, const std::vector<HairBunVertexRange>& bunRanges, OUT char* errBuf, size_t errCap);
	bool LoadBakedHairStyleModel(Platform& platform, cstr fileName, OUT HairCardSettings& outCardSettings, OUT std::vector<Graphics::ObjectVertex>& outHeadLocalVerts, OUT std::vector<HairBunVertexRange>& outBunRanges, OUT char* errBuf, size_t errCap);
	bool IsBakedHairStyleFileName(cstr fileName);
	void ListSavedHairStyles(Platform& platform, OUT std::vector<SavedHairStyleEntry>& outEntries);
	void AppendHairStyleSections(Platform& platform, IHairCardTextures& textures, IHairBraidTextures& braids, uint32 vertexCount, const std::vector<HairBunVertexRange>& bunRanges, OUT std::vector<RAL::RALMeshSection>& outSections);
	bool BuildHairStyleMeshForHead(Platform& platform, IHairStyleTextureCache& texCache, cstr fileName, cstr meshName, const std::vector<Vec3>& fighterHeadLocalPoints, const HairMirrorPlane& mirrorPlane, OUT Components::ROID& ioEntityId, OUT char* errBuf, size_t errCap);
	bool BuildHairStyleMeshFromEditable(Platform& platform, IHairStyleTextureCache& texCache, const HairStyleEditableData& data, cstr meshName, const std::vector<Vec3>& fighterHeadLocalPoints, const HairMirrorPlane& mirrorPlane, OUT Components::ROID& ioEntityId, OUT char* errBuf, size_t errCap);
	// Builds a skinned copy of one hair appendage with the generated 256x2048 strip: its UVs remapped onto that strip, the strip maps and the hair shader.
	// srcEntity is the appendage whose current skinned sub model is copied. model is the new entity's model matrix. The entity is returned in ioEntityId
	bool BuildAppliedHairCardMesh(Platform& platform, const DollSettings& doll, Components::ROID srcEntity, cstr subName, Dolls::IdDollModel dollModelId, cr_m4x4 model, IHairCardTextures& textures, cstr meshName, OUT Components::ROID& ioEntityId);
	// The appendages the hair editor applies the generated strip to, as indices into doll.appendages. Returns the count written, at most capacity
	int32 CollectAppliedHairAppendages(const DollSettings& doll, OUT int32* outIndices, int32 capacity);

	// Shared ping-path access for hairstyle and bun resources.
	struct HairSEXMLResource
	{
		AutoFree<IExpandingBuffer> buffer = CreateExpandingBuffer(64 * 1024);

		bool TryLoad(Platform& platform, cstr pingPath)
		{
			return platform.os.installation.TryLoadResource(pingPath, *buffer, 0);
		}

		std::vector<char> Text() const
		{
			std::vector<char> text(buffer->Length() + 1, '\0');
			if (buffer->Length() > 0) memcpy(text.data(), buffer->GetData(), buffer->Length());
			return text;
		}
	};

	struct HairResourceListing : IEventCallback<crwstr>
	{
		Platform& platform;
		cstr pingDir;
		std::vector<HString> names;

		HairResourceListing(Platform& p, cstr dir) : platform(p), pingDir(dir) {}

		void OnEvent(crwstr item) override
		{
			if (!item) return;
			// IUtilities::EnumerateFiles prefixes each system path with the requested ping directory and a slash.
			size_t prefixLength = 0;
			while (pingDir[prefixLength]) ++prefixLength;
			++prefixLength;
			for (size_t i = 0; i < prefixLength; ++i)
			{
				if (!item[i]) return;
			}

			U8FilePath pingFile;
			try
			{
				platform.os.installation.ConvertSysPathToPingPath(item + prefixLength, OUT pingFile);
			}
			catch (IException&)
			{
				return;
			}
			if (Rococo::Strings::StringLength(pingFile.buf) < (int32)prefixLength) return;
			cstr name = pingFile.buf + prefixLength;
			if (!*name) return;
			for (cstr q = name; *q; ++q)
			{
				if (*q == '/' || *q == '\\') return;
			}
			if (IO::IsDirectory(item + prefixLength)) return;
			names.push_back(HString(name));
		}
	};


	// ---- animatrix.combat.recorder.cpp: rolling zero-alloc combat recorder & SEXML snapshot/clip I/O ----

	constexpr int32 COMBAT_LOG_MAX_BONES = 1024; // The most bones a doll file may have, so no doll's skeleton is cut short. Each log stores only the bones its doll has
	constexpr int32 COMBAT_LOG_MAX_FIGHTERS = 2;
	// ---- Combat effects, see animatrix.combat.effects.cpp ----

	constexpr int32 COMBAT_EFFECT_MIN_CAPACITY = 1024;   // The smallest circular buffer of combat effects, shared by both fighters
	constexpr int32 COMBAT_EFFECT_MAX_CAPACITY = 65536;  // The largest circular buffer of combat effects. The newest overwrite the oldest at whatever size is chosen

	// One recorded combat effect, written to the combat log as (E ...) in (Effects ...), so playback shows the effects of the fight as it was fought
	enum class ECombatEffectEvent : int32
	{
		Sparks = 0,  // Steel weapons met at position, strength the impulse in N*s
		Blood = 1,   // A held weapon hit flesh at position, direction the spray, strength the share of BloodCount, 0 to 1
		Cut = 2,     // A point of a cut line on fighter, bone, at position in that bone's space, direction the outward normal in bone space
		Cluster = 3, // A thrust wound on fighter, bone, at position in bone space, direction the outward normal in bone space
		Clear = 4    // The fight was reset, restarted or a fighter revived: every effect ends
	};

	struct CombatEffectEvent
	{
		uint64 frameIndex = 0;
		int32 type = 0;       // ECombatEffectEvent
		int32 fighter = 0;    // The fighter the cut is on, 0 main or 1 opponent
		int32 bone = -1;      // Her bone, by its index in the doll, which is its index in the log's bones
		uint32 seed = 0;      // Seeds the effect's own random numbers, so playback draws the same particles
		float strength = 0.0f;
		Vec3 position{ 0.0f, 0.0f, 0.0f };
		Vec3 direction{ 0.0f, 0.0f, 1.0f };
	};

	// Where the bones of the fighters are drawn, for the cut points that follow them
	ROCOCO_INTERFACE ICombatEffectBones
	{
		// The bone's frame in the world, as drawn: model to world times the bone's posed world matrix. False if she or the bone is missing
		[[nodiscard]] virtual bool TryGetBoneToWorld(int32 fighter, int32 bone, OUT Matrix4x4& boneToWorld) const = 0;
	};

	// The circular buffer of combat effect points, simulated on the CPU once a frame and drawn through the renderer's plasma particles
	ROCOCO_INTERFACE ICombatEffects
	{
		virtual void SetSettings(const CombatEffectsSettings& settings) = 0;
		virtual void Clear() = 0;
		// Plays an event into the buffer and keeps it for the recorder
		virtual void AddSparks(cr_vec3 position, float impulseJ) = 0;
		virtual void AddBlood(cr_vec3 position, cr_vec3 sprayDirection, float share) = 0;
		virtual void AddCutPoint(int32 fighter, int32 bone, cr_vec3 boneLocalPosition, cr_vec3 boneLocalNormal) = 0;
		virtual void AddCluster(int32 fighter, int32 bone, cr_vec3 boneLocalPosition, cr_vec3 boneLocalNormal) = 0;
		virtual void AddClear() = 0;
		// Ages the points by dt seconds, moves the flying ones, and lets cut points drip. bones gives where the cut points are drawn
		virtual void Advance(float dt, const ICombatEffectBones& bones) = 0;
		// Puts the live points into the renderer's plasma particles, after clearing them. Call once a frame
		virtual void Submit(Graphics::IParticles& particles, const ICombatEffectBones& bones, cr_vec3 eye) = 0;
		// The events since the last call, for the recorder. Returns how many were copied, at most capacity
		virtual int32 TakeNewEvents(CombatEffectEvent* outEvents, int32 capacity) = 0;
		virtual void DiscardNewEvents() = 0;
		// Playback: plays a recorded event into the buffer without keeping it for recording
		virtual void PlayEvent(const CombatEffectEvent& ev) = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ICombatEffects* CreateCombatEffects();

	constexpr int32 COMBAT_LOG_MAX_EQUIP_EVENTS = 256;
	constexpr size_t COMBAT_LOG_MAX_SEXML_BYTES = 256u * 1024u * 1024u; // 256 MB practical SEXML save/load cap

	// Which pose path last posed a fighter in a recorded frame. Written to the combat log as PosePath
	enum class ECombatPosePath : int32
	{
		None = 0,
		Dead,
		HitRagdoll,
		RagdollWalk,
		RagdollRise,
		Strafe,           // Strafe or evade step, still strafing at the end of the step
		StrafeThenGuard,  // The strafe ended during the step and the guard pose ran after it
		Guard,            // AdvanceFighter and PoseAt: guard, footwork, swing
		StrikeRepose      // Strike resolution re-posed her after weapon adjustment
	};

	struct CombatBonePose
	{
		Vec3 localPos{ 0.0f, 0.0f, 0.0f };
		Quat localRot{ { 0.0f, 0.0f, 0.0f }, 1.0f };
	};

	// Neck skin of the doll's face colour map (section 0 of the face appendage, else the body), the default mesh bodysuit colour.
	// Average of 10 fixed raw albedo texels, averaged in linear space when the texture is sRGB. Reads the DDS once per call.
	bool TrySampleNeckSkinColour(Platform& platform, cstr pingPath, OUT RGBAb& colour);
	cstr NeckColourTexture(const AnimatrixConfig& config);

	struct CombatFighterEquipment
	{
		char dollName[128] = { 0 };
		char weaponName[64] = { 0 };
		char hairstyle[128] = { 0 };
		bool showShirt = false;
		bool showTrousers = false;
		bool showSoles = false;
		bool showTights = false;
		bool showBodywear = false;
		bool hasMorph = false;
		ShirtSettings shirtSettings;
		TrousersSettings trousersSettings;
		ShoeSettings solesSettings;
		TightsSettings tightsSettings;
		BodywearSettings bodywearSettings;
		bool hasMeshBodysuitColour = false; // False when the combat log predates the saved bodysuit colour
		ArmourSettings armourSettings;
		DollMorphSettings morphSettings;
		char morphName[64] = { 0 };    // The saved morph chosen for her from a morph combo, or empty
		// Her reach as measured from her morphed bind pose and weapon, metres, and the lengths it comes from
		float reachArmLength = 0.0f;
		float reachLegLength = 0.0f;
		float reachStanding = 0.0f;
		float reachStep = 0.0f;
		float reachLunge = 0.0f;
		bool reachMeasured = false;   // True when her standing reach was measured from her body, false when it is the authored reach or could not be measured
	};

	enum class ERootShift : int32
	{
		Charge,
		ChargeBraking,
		TravelClamp,
		ApproachStep,
		Separation,
		FootworkAdvance,
		FootworkRetreat,
		FootworkWeave,
		FootworkVertical,
		StrikeLunge,
		UnarmedDrive,
		RecoveryReturn,
		Balance,
		Posture,
		KickBlend,
		Strafe,
		Locomotion,
		Handoff,
		Ragdoll,
		GetUp,
		WeaponRepose,
		ResetTeleport,
		Count
	};
	constexpr int32 ROOT_SHIFT_COUNT = (int32)ERootShift::Count;

	enum class EPelvisShift : int32
	{
		Pose = 0,
		Ragdoll,
		GetUp,
		RecoveryBlend,
		Strafe,
		Locomotion,
		Count
	};
	constexpr int32 PELVIS_SHIFT_COUNT = (int32)EPelvisShift::Count;

	// World-space translation diagnostics between two recorded frames. Metres, Z up
	struct CombatRootShift
	{
		int32 valid = 0;                     // 0 on the first recorded frame, which only sets the starting point
		int32 writes = 0;                    // Writes of her body matrix by instrumented paths
		Vec3 root{ 0, 0, 0 };
		Vec3 total{ 0, 0, 0 };
		Vec3 attributed{ 0, 0, 0 };
		Vec3 unattributed{ 0, 0, 0 };
		Vec3 source[ROOT_SHIFT_COUNT] = {};
		Vec3 pelvis{ 0, 0, 0 };
		Vec3 pelvisTotal{ 0, 0, 0 };
		Vec3 pelvisTurn{ 0, 0, 0 };
		Vec3 pelvisSource[PELVIS_SHIFT_COUNT] = {};
		Vec3 pelvisAttributed{ 0, 0, 0 };
		Vec3 pelvisUnattributed{ 0, 0, 0 };
		Vec3 foot[2] = {};                  // Left and right drawn foot bones, world
		int32 footPlanted[2] = {};
		int32 footSwing[2] = {};
		float footSlide[2] = {};            // Horizontal distance a foot planted in both frames moved, metres
		float footPhase[2] = {};
		float footStride[2] = {};           // Length of the current or latest step of that foot, metres
		float feetGap = 0;                   // Horizontal distance between the drawn feet, metres
		int32 sweepTest = 0;                 // 0 none, 1 dummy spot, 2 body, 3 blade, 4 fist or kick
		float sweepFraction = 1.0f;          // Contact time between the previous frame and this one
		int32 sweepMissedInstant = 0;        // 1 if the sweep hit and the current-frame test would have missed
		float aimTargetZ = 0.0f;             // World height of the spot her attack is aimed at, metres. 0 while she is not attacking
		float aimCarryComp = 0.0f;           // Metres the armed aim raised (+) or lowered (-) the weapon to make up the footwork's dip, as applied this frame
		float aimWeight = 0.0f;              // 0 to 1: how far the aim correction has come in, full from the Strike key to the end of the swing
		float aimTipGap = -1.0f;             // Distance from the weapon's tip to the attacked spot, metres. Below 0 while she is not attacking with a weapon
		float aimStrikeZ = 0.0f;             // Height of the chosen attack's striking point as carried by the footwork, facing space, metres. 0 while she is not attacking
		float aimLimit = 0.0f;               // The most the chosen attack may be raised or lowered to meet its spot, metres
		Vec3 aimIntentPos{ 0, 0, 0 };         // Intended weapon hold before the arm physics, world, metres
		Vec3 aimIntentBlade{ 1, 0, 0 };       // Intended blade direction before the arm physics, world
		Vec3 aimSwingPos{ 0, 0, 0 };          // Sampled swing hold before the aim correction, world, metres
		Vec3 aimSwingBlade{ 1, 0, 0 };        // Sampled swing blade direction before the aim correction, world
		float aimAppliedY = 0.0f;            // Aim correction applied sideways this frame, facing space, metres
		float aimAppliedZ = 0.0f;            // Aim correction applied vertically this frame, facing space, metres
		float aimTargetY = 0.0f;             // World y of the spot her attack is aimed at, metres. 0 while she is not attacking
		int32 swingMirrored = 0;             // 1 if the armed cut was reflected across her middle so it starts on the side of the spot
		float aimPredCrossTime = -1.0f;      // Predicted crossing time into the swing, seconds (-1 when inactive)
		Vec3 aimPredCrossPos{ 0, 0, 0 };     // Predicted crossing point used for aiming, world, metres
		float aimArmDelay = 0.0f;            // Smoothed arm-physics time lag estimated during windup, seconds
		int32 aimOffsetFrozen = 0;           // 1 while the aim offset is frozen from Strike through FollowThrough
		float aimMirrorBlend = 0.0f;         // 0 to 1: blend into the mirrored swing (0 at guard, 1 through strike)
	};

	struct CombatFighterFrame
	{
		Matrix4x4 bodyToWorld = Matrix4x4::Identity();
		Matrix4x4 weaponWorld = Matrix4x4::Identity();
		Matrix4x4 shieldWorld = Matrix4x4::Identity();
		uint8 isPresent = 0;
		uint8 hasWeapon = 0;
		uint8 hasShield = 0;
		uint8 isDead = 0;
		uint8 isHitRagdoll = 0;
		uint8 isAI = 0;
		uint8 isPhysics = 0;
		uint8 isAttacking = 0;
		uint8 isAttackLaunched = 0;
		uint8 isSwinging = 0;
		uint8 isGuardActive = 0;
		uint8 isWithdrawing = 0;
		uint8 isCharging = 0;
		uint8 isBraking = 0;
		uint8 isFootworkBusy = 0;
		uint8 mayStartAttack = 0;
		uint8 isExchangeAttackUnderWay = 0;
		uint8 hasExchange = 0;
		uint8 pad[2] = { 0, 0 };
		int32 weaponIndex = -1;
		int32 guardChoice = -1;
		int32 swingChoice = -1;
		int32 swingPhase = 0;
		int32 attackEntry = 0;
		int32 approachPhase = 0;
		int32 exchangePhase = 0;
		int32 defencePhase = 0;
		int32 footworkMode = 0;
		int32 lastMove = 0;
		int32 attacksInSequence = 0;
		int32 sequenceLength = 0;
		int32 scoreHits = 0;
		int32 scoreParries = 0;
		int32 scoreHitsTaken = 0;
		float swingSeconds = 0.0f;
		float swingSpeed = 1.0f;
		float slide = 0.0f;
		float gripSlide = 0.0f;
		float lunge = 0.0f;
		float travel = 0.0f;
		float targetDistance = 0.0f;
		float chargeSpeed = 0.0f;
		float waitRemaining = 0.0f;
		float aggression = 0.5f;
		float weaponLag = 0.0f;
		float balanceShift = 0.0f;
		Dolls::Weapons::FighterSense sense;
		Dolls::Weapons::FighterDecision decision;
		char weaponName[32] = { 0 };
		char guardName[32] = { 0 };
		char swingName[32] = { 0 };
		char attackSpot[24] = { 0 };
		char gazeSpot[24] = { 0 };
		char attackResult[32] = { 0 };
		char lastEvent[96] = { 0 };          // As long as the stage's own, so "Fighter 1 hit the dummy: Abdomen" is kept whole
		char intention[48] = { 0 };

		// Pose diagnostics, recorded so a single-frame pose jump can be traced to the pose path, the IK layer and the handoff blend.
		// Logs saved before these fields existed load with the defaults below.
		int32 posePath = 0;                 // ECombatPosePath: which pose path last posed her this frame
		int32 poseSolveCount = 0;           // Times the rig solved her skeleton this frame, preview solves included
		int32 ikClearCount = 0;             // Times her body pose's IK corrections were cleared this frame
		int32 blendApplyCount = 0;          // Times the recovery/handoff blend wrote IK corrections this frame
		int32 blendSkipCount = 0;           // Times the recovery/handoff blend was called but wrote nothing this frame
		uint8 strikeRepose = 0;             // ReposeAfterWeaponAdjust ran on her during strike resolution this frame
		uint8 hasRootCorrection = 0;        // Her root bone carried an IK correction when the frame was recorded
		uint8 hasPelvisCorrection = 0;      // Her pelvis bone carried an IK correction when the frame was recorded
		uint8 strafeActive = 0;
		uint8 strafeEvade = 0;
		uint8 strafeEvadeBack = 0;
		uint8 strafeFacingCorrection = 0;
		uint8 strafeFirstStep = 0;          // The next strafe step captures the drawn pose
		uint8 strafeFinishedThisFrame = 0;  // She was strafing at the start of the frame and the strafe ended during it
		uint8 guardHandoff = 0;             // isRagdollGuardHandoff: the guard is blending from a captured pose
		uint8 guardHandoffFresh = 0;
		uint8 recoverHasStart = 0;          // The blend has fixed the body matrix it maps the captured pose through
		uint8 guardTransition = 0;
		uint8 walkerFeetValid = 0;          // She has a walker, so the walker foot fields are filled
		uint8 walkerPlanted[2] = { 0, 0 };  // Walker foot planted flags, left then right
		uint8 padPose[1] = { 0 };
		int32 strafeDirSign = 0;
		int32 reactiveDefencePhase = 0;
		int32 reactiveDefenceOption = 0;
		int32 stanceLeadHand = 0;
		float strafeElapsed = 0.0f;         // Seconds
		float strafeDuration = 0.0f;        // Seconds
		float recoverWeight = 0.0f;         // Handoff blend weight, 1 at capture falling to 0
		float recoverDuration = 0.0f;       // Seconds
		float guardTransitionSeconds = 0.0f;
		float guardTransitionDuration = 0.0f;
		float stanceCrouch = 0.0f;          // Metres
		Matrix4x4 bodyAfterStep = Matrix4x4::Identity();   // Body matrix when her step ended, before strike resolution
		Matrix4x4 placementToWorld = Matrix4x4::Identity(); // Her placement, the base her model matrix is drawn from
		Matrix4x4 lastModelToPlacement = Matrix4x4::Identity();
		Matrix4x4 rootCorrection = Matrix4x4::Identity();
		Matrix4x4 pelvisCorrection = Matrix4x4::Identity();
		Matrix4x4 rootLocalUncorrected = Matrix4x4::Identity();   // Animated root local transform before its IK correction
		Matrix4x4 pelvisLocalUncorrected = Matrix4x4::Identity();
		Matrix4x4 recoverStartBody = Matrix4x4::Identity();       // Body matrix the blend maps the captured pose through
		Vec3 stanceLeadFoot{ 0.0f, 0.0f, 0.0f };   // Stance ankles, facing space
		Vec3 stanceRearFoot{ 0.0f, 0.0f, 0.0f };
		Vec3 poseBodyAnkles[2] = { Vec3{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f } }; // Where PoseBody last put her ankles, model space
		Vec3 walkerAnkles[2] = { Vec3{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f } };   // Walker ankle targets, world
		int32 onGrip[2] = { 0, 0 };            // 1 when that hand, left then right, holds its grip of the weapon as drawn
		int32 captureWasOnGrip[2] = { 0, 0 };  // 1 when that hand held its grip when the recovery blend pose was captured

		// Unarmed arm diagnostics, recorded so a twitch of the guard hands can be traced to the guard motion, the defence, the neutralised push,
		// the strike, the recovery spread or the grip clamp. Logs saved before these fields existed load with the defaults below.
		uint8 unarmedMotionLogged = 0;       // 1 when the unarmed guard motion fields below were filled
		uint8 unarmedRelaxed = 0;            // Out of range: her guard hands hang relaxed
		uint8 spreadActive = 0;              // The recovery velocity spread is holding the drawn weapon back toward where it was
		uint8 gripClampActive = 0;           // A grip reach clamp or the grip enforcement moved the weapon or a gripping hand this frame
		uint8 handTargetValid[2] = { 0, 0 }; // That arm, left then right, was given a limb target this frame
		char unarmedTargetGuard[32] = { 0 }; // The guard the unarmed guard motion is blending toward, or "Relaxed"
		char defenceChoiceName[16] = { 0 };  // None, Block, Slip, Weave, Dodge or the armed parry or evade name
		char strikePhaseName[16] = { 0 };    // None, Approach, WindUp, Strike, FollowThrough or Recovery
		float unarmedBlendProgress = 0.0f;   // 0 at the start of the guard-motion blend to 1 at its target
		float unarmedSwitchShare = 0.0f;     // The share of the blend at which she sets off for another guard
		float unarmedBlendStart = 0.0f;      // Seconds on the guard-motion clock when this blend started
		float unarmedBlendElapsed = 0.0f;    // Seconds since this blend started
		float unarmedRelaxWeight = 0.0f;     // 0 guard arms, 1 relaxed arms
		float unarmedDistance = 0.0f;        // Distance to the target's post, less her travel, metres
		float unarmedRelaxOut = 0.0f;        // She relaxes beyond this distance, metres
		float unarmedRelaxIn = 0.0f;         // She takes her guard again inside this distance, metres
		float defenceWeight = 0.0f;          // Ramp weight of the reactive defence, 0 to 1
		float neutralisedPush = 0.0f;        // Unarmed: the push of her blocking arm after a neutralised hit, 1 down to 0
		float strikeWeight = 0.0f;           // The largest unarmed punch, jab or kick weight this frame
		float spreadPull = 0.0f;             // Metres the velocity spread held the drawn weapon back from its target
		int32 strikePhase = 0;               // ESwingPhase of her swing
		int32 defenceChoice = 0;             // EReactiveDefenceOption
		Vec3 handTarget[2] = { Vec3{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f } }; // Limb target of each hand, model space, left then right
		uint8 handStagesLogged = 0;          // 1 when the hard target stages below were filled
		Vec3 handRawGuard[2] = {};                // Guard target before the relaxed twitch and later adjustments, model space
		Vec3 handAfterTwitch[2] = {};             // After the relaxed twitch
		Vec3 handAfterBlock[2] = {};              // After the unarmed block
		Vec3 handAfterRecoil[2] = {};             // After the neutralised push
		Vec3 handAfterTrunk[2] = {};              // After the trunk push
		Vec3 handSpringIn[2] = {};                // Target fed to the smoothing spring
		Vec3 handSpringPos[2] = {};               // Spring position, offset from the shoulder, facing space
		Vec3 handSpringVel[2] = {};               // Spring velocity, metres per second
		Vec3 drawnSkeleton[2] = {};               // Drawn hand offset from the shoulder, skeleton space
		Vec3 drawnFacing[2] = {};                 // The same offset turned into facing space by lastModel
		// Per-arm guard motion, left then right: which guard each arm is moving to, how long it still waits to set off, its arc phase and its spring frequency
		int32 armChase[2] = { 0, 0 };         // Guard index the arm is moving to, -1 for the relaxed arms
		float armDelay[2] = { 0.0f, 0.0f };   // Seconds until the arm sets off for the guard motion's target, 0 when it is not waiting
		float armPhase[2] = { 0.0f, 0.0f };   // 0 when the arm set off, 1 when its arc swing is over
		float armHz[2] = { 0.0f, 0.0f };      // The arm's spring frequency, hertz
		Vec3 armTarget[2] = {};               // Target offset the arm is moving to, from its shoulder, facing space, before the arc and the twitch
		float relaxDelay = 0.0f;             // Seconds this fighter holds back a drop or raise of her arms
		float relaxPendingFor = -1.0f;       // Seconds the distance has asked for the other relaxed state, -1 when it agrees
		char tauntKind[16] = "None";          // The taunt under way: None, GloveTap, BoxingBeckon, Beckon, Point, Flourish, OpenChest, LowTip or ShoulderRoll
		float tauntWeight = 0.0f;            // Weight of the taunt under way, 0 to 1
		float tauntSince = 0.0f;             // Seconds since her last taunt of any kind started
		float lastModelYawDeg = 0.0f;        // Yaw of lastModel, degrees
		int32 comboStep = 0;                 // One-two: 0 none, 1 jab, 2 cross
		char comboStepName[12] = { 0 };
		char comboConfirm[16] = { 0 };       // Pending, Blocked, Slipped, GuardShift, Clean, Missed or None
		char comboOpening[20] = { 0 };       // Straight, PastBlock, PastSlip or PastGuardShift
		Vec3 comboJabAim{ 0, 0, 0 };         // Intended jab target, facing space
		Vec3 comboCrossAim{ 0, 0, 0 };       // Intended cross target, facing space
		Vec3 handSolved[2] = { Vec3{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f } }; // Where each hand bone was drawn, model space
		Vec3 elbowPole[2] = { Vec3{ 0.0f, 0.0f, 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f } }; // Unit direction of the elbow pole given to IK, across the shoulder-to-hand line, model space
		float bustPenUpper[2] = { 0.0f, 0.0f };      // Metres the upper arm flesh, left then right, was inside either breast before the bust correction
		float bustPenFore[2] = { 0.0f, 0.0f };       // Metres the forearm or hand bone, left then right, was inside either breast before the bust correction
		float bustFlare[2] = { 0.0f, 0.0f };         // Radians each elbow, left then right, was swung outward about the shoulder-to-hand line to take the upper arm out of the bust
		float bustPenUpperAfter[2] = { 0.0f, 0.0f }; // Metres the upper arm flesh, left then right, was still inside either breast after the bust correction
		CombatRootShift rootShift;
	};


	struct CombatFrameHeader
	{
		uint64 frameIndex = 0;
		float dt = 0.0f;
		float simTime = 0.0f;
		int32 fighterCount = 0;
	};

	struct CombatEquipChangeEvent
	{
		uint64 frameIndex = 0;
		int32 fighterIndex = 0;
		CombatFighterEquipment equip;
	};

	struct CombatSessionHeader
	{
		ECombatRulesMode combatRules = ECombatRulesMode::Sport;
		ESparringMode dummyMode = ESparringMode::None;
		int32 boneCount = 0;
		char boneNames[COMBAT_LOG_MAX_BONES][48] = {};
		int32 initialFighterCount = 1;
		CombatFighterEquipment fighters[COMBAT_LOG_MAX_FIGHTERS];
	};

	struct CombatLogData
	{
		CombatSessionHeader header;
		std::vector<CombatEquipChangeEvent> equipChanges;
		std::vector<CombatFrameHeader> frames;
		std::vector<CombatFighterFrame> fighterFrames; // frames.size() * COMBAT_LOG_MAX_FIGHTERS
		std::vector<CombatBonePose> bonePoses;         // frames.size() * COMBAT_LOG_MAX_FIGHTERS * header.boneCount
		std::vector<CombatEffectEvent> effectEvents;   // Sparks, blood, cut points and clears, in frame order. Empty in logs saved before they were recorded
	};

	ROCOCO_INTERFACE ICombatRecorder
	{
		virtual bool Start(int32 capacityMB, const CombatSessionHeader& header, OUT char* outStatus, size_t outStatusCapacity) = 0;
		virtual void Stop() = 0;
		[[nodiscard]] virtual bool IsRecording() const = 0;
		virtual void RecordFrame(float dt, int32 fighterCount, const CombatFighterFrame fighters[COMBAT_LOG_MAX_FIGHTERS], const CombatBonePose* fighterBones[COMBAT_LOG_MAX_FIGHTERS], const CombatFighterEquipment currentEquip[COMBAT_LOG_MAX_FIGHTERS]) = 0;
		// Keeps the combat effect events of the frame just recorded, stamped with its frame index
		virtual void RecordEffectEvents(const CombatEffectEvent* events, int32 count) = 0;
		virtual bool SnapshotToSEXML(Platform& platform, OUT char* outSavedFileName, size_t outFileNameCapacity, OUT char* outStatus, size_t outStatusCapacity) = 0;
		[[nodiscard]] virtual int32 FrameCount() const = 0;
		[[nodiscard]] virtual uint64 TotalFramesCaptured() const = 0;
		[[nodiscard]] virtual float SecondsHeld() const = 0;
		[[nodiscard]] virtual uint64 BytesUsed() const = 0;
		[[nodiscard]] virtual uint64 BytesCapacity() const = 0;
		[[nodiscard]] virtual int32 BufferMB() const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ICombatRecorder* CreateCombatRecorder();

	void ListSavedCombatLogs(Platform& platform, OUT std::vector<HString>& outFileNames);
	bool LoadCombatLogSEXML(Platform& platform, cstr fileName, OUT CombatLogData& outLog, OUT char* outStatus, size_t outStatusCapacity);
	bool SaveCombatLogClipSEXML(Platform& platform, const CombatLogData& log, int32 startPos, int32 endPos, cstr sourceFileName, OUT char* outSavedFileName, size_t outFileNameCapacity, OUT char* outStatus, size_t outStatusCapacity);
	bool SerializeCombatLogToSEXML(const CombatSessionHeader& header, const CombatEquipChangeEvent* equipChanges, int32 equipChangeCount, const CombatFrameHeader* frames, const CombatFighterFrame* fighterFrames, const CombatBonePose* bonePoses, int32 frameCount, OUT std::vector<char>& outText, OUT char* outStatus, size_t outStatusCapacity, const CombatEffectEvent* effectEvents = nullptr, int32 effectEventCount = 0);
	bool ParseCombatLogFromSEXML(cstr text, size_t textLength, cstr sourceLabel, OUT CombatLogData& outLog, OUT char* outStatus, size_t outStatusCapacity);
	// A cut an edged blade is making in Combat rules, followed from its first contact while the blade stays in her
	struct CombatCutTrack
	{
		bool active = false;
		int32 defender = 0;          // The fighter cut, 0 main or 1 opponent
		int32 bone = -1;             // The bone of the last point, for measuring travel along her as she moves
		Vec3 lastLocal{ 0, 0, 0 };    // The last contact point, in that bone's space
		float sinceSample = 0.0f;    // Metres travelled along her since the last point was laid
	};

}
