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

namespace Rococo::Animatrix
{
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

	ROCOCO_INTERFACE IHairPartingSystem
	{
		virtual void Clear() = 0;
		virtual void BeginNewParting() = 0;
		virtual void CancelNewParting() = 0;
		[[nodiscard]] virtual bool IsCreatingParting() const = 0;
		virtual void SelectParting(int32 index) = 0;
		virtual void DeleteSelectedParting() = 0;
		virtual void MoveSelectedPartingUp() = 0;
		virtual void MoveSelectedPartingDown() = 0;
		virtual void SetSideSettings(int32 side, const HairPartingSideSettings& settings) = 0;
		[[nodiscard]] virtual HairPartingSideSettings SideSettings(int32 side) const = 0;
		virtual void MarkAllDirty() = 0;
		virtual void HoverAt(Vec2i cursor, cr_vec3 rayOrig, cr_vec3 rayDir, const Matrix4x4& worldToScreen, Vec2i screenSpan, const IHairHeadSurface& surface) = 0;
		virtual bool ClickAt(cr_vec3 rayOrig, cr_vec3 rayDir, const IHairHeadSurface& surface, OUT HString& outStatus) = 0;
		virtual bool BeginVertexDrag(Vec2i cursor, cr_vec3 eyePos, const Matrix4x4& worldToScreen, Vec2i screenSpan, const IHairHeadSurface& surface) = 0;
		virtual void DragVertexAt(Vec2i cursor, cr_vec3 rayOrig, cr_vec3 rayDir, const IHairHeadSurface& surface, OUT HString& outStatus) = 0;
		virtual void DragVertex(cr_vec3 rayOrig, cr_vec3 rayDir, const IHairHeadSurface& surface, OUT HString& outStatus) = 0;
		virtual void EndVertexDrag() = 0;
		[[nodiscard]] virtual bool IsDraggingVertex() const = 0;
		virtual bool GenerateSelectedSide(int32 side, const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings) = 0;
		virtual bool ClearSelectedSide(int32 side) = 0;
		virtual void RefreshTextures(IHairCardTextures& textures) = 0;
		virtual void InvalidateHover() = 0;
		virtual void AppendSceneEntities(Graphics::ISceneBuilder& sb) const = 0;
		virtual void GetOverlay(OUT HairPartingOverlay& overlay) const = 0;
		virtual void FillTelemetry(OUT HairCardTelemetry& telemetry) const = 0;
		virtual HairPartingDebug& Debug() = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IHairPartingSystem* CreateHairPartingSystem(Platform& platform);
}
