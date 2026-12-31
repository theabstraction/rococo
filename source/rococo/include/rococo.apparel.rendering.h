// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// rococo.apparel.rendering (rococo.apparel.rendering.dll): the doll dresser as a whole, from the doll SEXML to the garment entities an mplat app adds to its scene.
// A doll dresser, IDollDresser, dresses one doll, whose body entity is given when it is made and cannot be changed afterwards. In a game, a doll dresser is made by the ECS component
// of the doll's body entity, IDollDresserComponent: Rococo::Components::API::ForIDollDresserComponent::Add(bodyId) makes the component, and so the dresser, of that body,
// and Dresser() gives the dresser. The app names the doll SEXML as the animatrix does, or gives the doll description of an animatrix config that defines its doll inline.
// It sets the outfit, the wind of the live-physics shirt and the doll's placement, and calls Update each frame. The doll dresser makes and poses the garments, layers the shirt with the trousers,
// lifts the doll onto its soles and hides the body triangles the garments cover. The app enumerates the garment entities that are shown with ForEachGarment, for example to add them to its own scene
// as it rebuilds its scene list. When the dresser is freed, or its component or body entity is deprecated, it puts the body's own mesh back and takes its garment entities away

#include <rococo.apparel.h>
#include <components/rococo.ecs.ex.h>
#include "../rococo.apparel.rendering/code-gen/dolldresser.sxh.h"
#include <rococo.dolls.weapons.h>

#ifndef ROCOCO_APPAREL_RENDERING_API
# define ROCOCO_APPAREL_RENDERING_API ROCOCO_API_IMPORT
#endif

namespace Rococo
{
	struct Platform;
	namespace Graphics
	{
		DECLARE_ROCOCO_INTERFACE ISceneBuilder;
	}
}

namespace Rococo::Apparel
{
	// ---- The doll description: what a doll file gives, or an animatrix config that defines its doll inline ----

	enum
	{
		MAX_DOLL_APPENDAGES = 4,   // Sub models that follow the IK of the body, such as a Face and Hair
		MAX_DOLL_SECTIONS = 32,    // (Section ...) directives
		MAX_DOLL_SKIN_FOLDS = 4,   // (SkinFold ...) directives
		MAX_DOLL_BODY_CAPSULES = Dolls::Weapons::MAX_BODY_CAPSULES // (BodyCapsule ...) directives
	};

	// A section of a sub model of the doll: its textures, whether it is drawn, and hair shading. Blank paths leave the section as it is
	struct DollSectionDescription
	{
		HString subModel;
		int32 index = 0;
		HString colour;
		HString normal;
		HString srmf;
		HString hairTangent;
		bool alphaClip = false;
		bool hidden = false;
		bool twoSided = false;   // Backs of the faces drawn too, as hair cards want
	};

	// The helper bones of a sub model, such as twist and corrective bones that nothing animates, whose skin weights are given to their nearest ancestors that are not helpers
	struct DollSkinFoldDescription
	{
		HString subModel;
		HString helperBones; // Bone names separated by spaces or commas, in which * matches any run of characters
	};

	// The doll and the names of its parts, as the (Doll ...), (Section ...), (SkinFold ...) and (BodyCapsule ...) directives of a doll file give them.
	// The (FaceNode ...), (WeaponHand ...), (Gaze ...) and (TargetSpot ...) directives of a doll file are for the animatrix and the Weapons mode, and are not kept.
	// Nothing here has a default: the SEXML file names every bone
	struct DollDescription
	{
		HString path;                        // Ping path of the doll, such as !models/<name>.doll.s
		HString assetFolder;                 // The ping folder, such as !textures/dolls/, whose files -assets:<dir> takes from the cooked assets instead of content/. Blank if the doll has none
		HString body;                        // The sub model that walks, such as Body
		HString appendages[MAX_DOLL_APPENDAGES]; // Sub models that follow the body's IK (IDollHouse.FollowIK)
		int32 appendageCount = 0;
		HString leftLeg;                     // Two bone chains root first, hip to ankle
		HString rightLeg;
		HString leftArm;                     // Two bone chains root first, shoulder to hand. Blank for an arm that does not swing
		HString rightArm;
		HString spine;                       // The spine the walk leans, root first, or blank
		HString pelvis;                      // A bone whose height the telemetry shows, such as the pelvis, or blank
		Vec3 modelForward{ 1, 0, 0 };        // The direction the doll faces in the model space of its bind pose
		HString face;                        // The appendage whose vertices are sculpted, such as Face. Blank for a doll without one
		bool armSwing = true;                // False: the arms are not given to the walk
		DollSectionDescription sections[MAX_DOLL_SECTIONS];
		int32 sectionCount = 0;
		DollSkinFoldDescription skinFolds[MAX_DOLL_SKIN_FOLDS];
		int32 skinFoldCount = 0;
		Dolls::Weapons::BodyCapsuleSettings capsules[MAX_DOLL_BODY_CAPSULES]; // The capsules the shirts and trousers are drafted and settled on
		int32 capsuleCount = 0;
	};

	// ---- The outfit ----

	// Which shirt the doll wears
	enum class EShirtKind : int32
	{
		Skinned = 0,   // Drafted and settled once in the doll's bind pose, skinned to the body, and posed each frame with the doll's pose
		Cloth    // Drafted to the doll and simulated every frame by the cloth physics in the world, so it drapes and moves in the wind
	};

	// What the doll wears: the settings of each garment, whether each is shown, and which shirt. The shirt is tucked into the trousers by shirt.tucked, as in the animatrix
	struct Outfit
	{
		ShirtSettings shirt;
		TrousersSettings trousers;
		ShoeSettings soles;
		TightsSettings tights;
		BodywearSettings bodywear;
		bool isShirtShown = false;
		bool isTrousersShown = false;
		bool isSolesShown = false;
		bool isTightsShown = false;
		bool isBodywearShown = false;
		EShirtKind shirtKind = EShirtKind::Skinned;
	};

	// ---- The doll dresser ----

	ROCOCO_INTERFACE IDollDresser
	{
		// Loads the doll SEXML. A name that starts with ! or # is a ping path, as it is. Any other name is a doll file in the doll folder:
		// marysue is !animatrix/dolls/marysue.doll.sexml, and marysue.doll.sexml is the same file. Replaces any doll loaded before
		virtual void LoadDollFile(cstr dollSexml) = 0;

		// Takes the doll description of an animatrix config that defines its doll inline, or one the app fills in itself. Replaces any doll loaded before.
		// The description is copied
		virtual void SetDollDescription(const DollDescription& doll) = 0;

		// Gives the doll dresser the entities of the doll's appendages, in the order of the doll description's appendages, bound to the doll with BindSkinnedBody.
		// The body entity is the one the dresser was made for, and cannot be changed. The garments are made again by the next Update. The appendage array is copied.
		// Throws Rococo::Throw when the count is negative or above MAX_DOLL_APPENDAGES, or positive with no array
		virtual void SetAppendages(const Components::ROID* appendageIds, int32 appendageCount) = 0;

		// Sets what the doll wears. The garments that changed are made again by the next Update
		virtual void SetOutfit(const Outfit& outfit) = 0;
		// Per-triangle colour overrides for a garment target (Shirt, Trousers, Shoes). Null or count <= 0 clears overrides
		virtual void SetPaintedTriangles(EGarmentPaintTarget target, const TriangleColourOverride* overrides, int32 count) = 0;

		// The wind of the live-physics shirt, in the world, metres a second. Only its horizontal part is used: the cloth's gusting wind is a speed and a yaw, and always blows horizontally.
		// gustiness is 0 to 1, as Maths::Physics::GustingWind.gustiness. Off when isWindOn is false. The skinned shirt ignores it
		virtual void SetWind(cr_vec3 wind, bool isWindOn, float gustiness) = 0;

		// The bend stiffness (0 to 1) and damping (0 to 2 a second) of the live-physics shirt, as the animatrix's Cloth mode sets them. 0.35 and 0.3 until set
		virtual void SetClothStiffnessAndDamping(float bendStiffness, float damping) = 0;

		// Puts the live-physics shirt back as it was drafted, as the animatrix's Cloth mode resets it
		virtual void ResetClothShirt() = 0;

		// Where the doll was put when it was made or last placed by the app, before the sole lift: the model matrix the live-physics shirt is drafted round, in the world.
		// Give the placement the app gave the doll, not the body's model matrix after the sole lift or the walk moved it. When it changes, the live-physics shirt is drafted again
		// round the new placement. The skinned garments follow the body's model matrix as it is, so they do not use it
		virtual void SetPlacement(const Matrix4x4& dollModel) = 0;

		// Advances the doll dresser by dt seconds: makes the garments that changed, advances the live-physics shirt, applies the outfit order,
		// poses the garments, lifts the doll onto its soles and hides the body triangles the garments cover.
		// For a dresser owned by a doll dresser component, this is called by the doll house once a frame, after it has posed the dolls, when the app calls
		// ISceneSupervisor::AdvanceAnimations, so the app does not call it. A standalone dresser made with CreateDollDresser is updated by its owner
		virtual void Update(float dt) = 0;

		// Calls lambda for each garment entity that is shown: the shirt, the trousers and the soles. The app can add them to its own scene
		virtual void ForEachGarment(Rococo::Function<void(Components::ROID)> lambda) const = 0;

		// How far the soles raise the doll, metres, or 0 when no soles are worn
		[[nodiscard]] virtual float SoleLift() const = 0;

		// The entities of the garments, for the app's debug draws, or a null ROID when the garment is not made
		[[nodiscard]] virtual Components::ROID ShirtEntityId() const = 0;
		[[nodiscard]] virtual Components::ROID TrousersEntityId() const = 0;
		[[nodiscard]] virtual Components::ROID SolesEntityId() const = 0;
		// True when the current soles entity (e.g. sabatons) is GPU-skinned with the body's shared bone palette and belongs in scene dynamics
		[[nodiscard]] virtual bool IsSolesGpuSkinned() const = 0;
		[[nodiscard]] virtual Components::ROID TightsEntityId() const = 0;
		[[nodiscard]] virtual Components::ROID BodywearEntityId() const = 0;
		// The bodywear entity and the nude bodysuit overlays that follow skin appendages
		[[nodiscard]] virtual bool IsBodywearEntity(Components::ROID id) const = 0;

		// Inspects the apparel geometry of each garment through a callback, for the app's debug draws: the skin link draws, the diagnostic overlays, the snapshots,
		// the Cloth mode's wireframe and its telemetry. Returns false without calling lambda when that garment is not made (or, for the live-physics shirt, when the outfit does not use it)
		virtual bool InspectSkinnedShirt(Rococo::Function<void(const ISkinnedShirtGeometry&)> lambda) const = 0;
		virtual bool InspectSkinnedTrousers(Rococo::Function<void(const ISkinnedTrousersGeometry&)> lambda) const = 0;
		virtual bool InspectTights(Rococo::Function<void(const ITightsGeometry&)> lambda) const = 0;
		virtual bool InspectBodywear(Rococo::Function<void(const IBodywearGeometry&)> lambda) const = 0;
		virtual bool InspectClothShirt(Rococo::Function<void(const IClothShirtGeometry&)> lambda) const = 0;

		// Bind-pose top openings of the left (0) and right (1) boot shafts when boots or Wellingtons are built. Inactive otherwise
		virtual void GetBootOpenings(OUT BootOpening& leftBoot, OUT BootOpening& rightBoot) const = 0;

		// Skins the body vertices from the doll's current pose for the skinned shirt's or trousers' skin link debug draw. Does nothing when that garment is not made
		virtual void UpdateSkinnedShirtSkinLinks() = 0;
		virtual void UpdateTrousersSkinLinks() = 0;

		// Rewrites the wireframe draw arrays of the live-physics shirt from its current particles, for the Cloth mode's wireframe debug draw. Does nothing when no live-physics shirt is made
		virtual void RefreshClothShirtWireDraw() = 0;

		// The CPU time, milliseconds, of the physics of the live-physics shirt in the last Update, as the animatrix's Cloth mode shows it. 0 when no live-physics shirt is made
		[[nodiscard]] virtual float ClothShirtSimulationMs() const = 0;

		// The CPU time, milliseconds, of the normals and the vertex update of the live-physics shirt in the last Update. 0 when no live-physics shirt is made
		[[nodiscard]] virtual float ClothShirtMeshMs() const = 0;

		// The body entity the dresser was made for
		[[nodiscard]] virtual Components::ROID BodyId() const = 0;

		// Puts the body's own mesh back, takes the garment entities away and frees the doll dresser
		virtual void Free() = 0;
	};

	// Makes a doll dresser for the body entity bodyId, with no doll loaded. The body entity is bound to its doll with BindSkinnedBody, and cannot be changed afterwards.
	// platform must outlive the doll dresser: it gives the installation that loads the doll files, the meshes, the ECS and the renderer.
	// Throws Rococo::Throw when no body entity is given
	[[nodiscard]] ROCOCO_APPAREL_RENDERING_API IDollDresser* CreateDollDresser(Platform& platform, Components::ROID bodyId);
}

namespace Rococo::Components
{
	// The doll dresser of a doll, as an ECS component of the doll's body entity. ForIDollDresserComponent::Add(bodyId) makes it for that body, and with it the dresser of that body,
	// whose BodyId() is that body entity for the life of the dresser: no method changes it. ForIDollDresserComponent::Get(bodyId) finds it, and ForIDollDresserComponent::ForEach enumerates every dresser.
	// Sexy scripts see it as Rococo.Components.DollDresser.IDollDresser, made with Rococo.Components.DollDresser.AddDollDresser and found with GetDollDresser.
	// The methods of the generated base, IDollDresserBase, are routed to the dresser.
	// The dresser is updated by the doll house once a frame, after the dolls are posed, when the app calls ISceneSupervisor::AdvanceAnimations(dt).
	// AdvanceAnimations(Seconds{ 0 }) refreshes the dressers without advancing the dolls, for example after the outfit changes while paused.
	// Deprecating the component, or its body entity, frees the dresser, which puts the body's own mesh back and takes the garment entities away
	ROCOCO_INTERFACE IDollDresserComponent : Generated::IDollDresserBase
	{
		// The doll dresser of the body entity, which lives as long as the component. C++ callers use it for all that the dresser does, including the debug inspection callbacks and ForEachGarment
		[[nodiscard]] virtual Rococo::Apparel::IDollDresser& Dresser() = 0;
		[[nodiscard]] virtual const Rococo::Apparel::IDollDresser& Dresser() const = 0;
	};
}

DECLARE_SINGLETON_METHODS_WITH_LINK_ARG(ROCOCO_APPAREL_RENDERING_API, IDollDresserComponent, Rococo::Platform&)

namespace Rococo::Apparel
{
	// Links the doll dresser component table to the ECS of an mplat platform, so that games and mplat apps can add dressers with ForIDollDresserComponent::Add.
	// It also makes the doll house update every doll dresser component once a frame, after it has posed the dolls, through IDollHouseSupervisor::SetPostPoseAnimator,
	// so ISceneSupervisor::AdvanceAnimations(dt) advances the dolls and then their dressers.
	// Call it once, before any ROID is made, for example in the app constructor: the ECS refuses a table linked after the first ROID. Throws Rococo::Throw when it cannot.
	// Linking again does nothing. The table is released by ReleaseDollDresserComponents after the platform, and so its ECS, has gone
	ROCOCO_APPAREL_RENDERING_API void LinkDollDresserComponents(Platform& platform);

	// Releases the doll dresser component table. Call it after the platform has gone, as the component tables must outlive the ECS that references them
	ROCOCO_APPAREL_RENDERING_API void ReleaseDollDresserComponents();


	// ---- Clothing profiler (rococo.apparel.rendering.cpp) ----
	// Cheap CPU timers around clothing generation and the per-frame clothing updates, shown in the Profiling section of the Animatrix apparel panel.
	// Slots are a fixed array: adding to one is two clock reads and an add, with no allocation and no strings

	enum class EApparelProfileSlot : int32
	{
		Dresser,                 // The whole doll dresser update of a frame
		DresserMakeGarments,     // MakeChangedGarments: making again the garments whose settings changed
		DresserLayer,            // Layering the shirt with the trousers
		DresserSoles,            // UpdateSoles: heel pose, sole lift and the soles update
		DresserBodyCover,        // Hiding the body triangles the garments cover

		Shirt,                   // Skinned shirt, per frame
		ShirtPose,               // Skinning its control points, and CPU Phong tessellation when that fallback is on
		ShirtUpload,             // GPU Phong control points, or the CPU draw arrays
		ShirtPlacement,          // Following the doll's model matrix
		ShirtGenerate,           // Last build: Create or a mesh rebuild
		ShirtBuildShape,         // geometry->Build
		ShirtBuildMesh,          // RebuildMesh: draw corners into the renderer mesh, and the Phong samples

		LiveShirt,               // Live-physics shirt, per frame
		LiveShirtSimulate,       // Cloth physics
		LiveShirtMesh,           // Normals and the vertex upload
		LiveShirtGenerate,
		LiveShirtBuildShape,
		LiveShirtBuildMesh,

		Trousers,
		TrousersAdvance,         // Advance: skinning, and the wind simulation when the wind is on
		TrousersUpload,
		TrousersPlacement,
		TrousersGenerate,
		TrousersBuildShape,
		TrousersBuildMesh,

		Footwear,                // Soles, shoes, boots and Wellingtons
		FootwearPose,            // CPU skinning of every shoe corner, both sides
		FootwearUpload,          // UpdateDynamicPositionsAndNormals
		FootwearPlacement,
		FootwearGenerate,
		FootwearBuildShape,
		FootwearBuildMesh,

		Tights,                  // Skinned on the GPU: only the placement each frame
		TightsGenerate,
		TightsBuildShape,
		TightsBuildMesh,

		Bodywear,                // Skinned on the GPU: only the placement each frame
		BodywearGenerate,
		BodywearBuildShape,
		BodywearBuildMesh,

		Count
	};

	// One row per slot. Per-frame slots give the smoothed milliseconds of a frame; generation slots give the last build
	struct ApparelProfileSnapshot
	{
		float solveMs = 0;       // Smoothed CPU time of the scene update, as the solve figure of the overlay
		float slotMs[(int32)EApparelProfileSlot::Count] = {};     // Smoothed milliseconds a frame, summed over every doll dresser
		float lastMs[(int32)EApparelProfileSlot::Count] = {};     // Milliseconds of the last frame in which the slot ran, summed over that frame: the last build, for generation slots
	};

	// Starts a frame: clears the frame sums. Call it before the scene update
	ROCOCO_APPAREL_RENDERING_API void BeginApparelProfileFrame();

	// Ends a frame: smooths the slots and records the solve time. Call it after the scene update
	ROCOCO_APPAREL_RENDERING_API void EndApparelProfileFrame(Time::ticks solveTicks);

	ROCOCO_APPAREL_RENDERING_API void GetApparelProfile(OUT ApparelProfileSnapshot& snapshot);

	// Adds the time since construction to a slot. Used through the scopes in rococo.apparel.rendering.internal.h
	ROCOCO_APPAREL_RENDERING_API void AddApparelProfileTime(EApparelProfileSlot slot, Time::ticks elapsed);

	// While suppressed, AdvanceAnimations still poses the dolls but does not update the doll dressers.
	// The locomotion stage uses this for its simulation steps, whose garment poses are not drawn, and updates the dressers once afterwards.
	ROCOCO_APPAREL_RENDERING_API void SetDollDresserPostPoseUpdatesEnabled(bool enabled);

	// ---- Shoe Design Studio renderer (rococo.apparel.rendering.shoestudio.cpp) ----

	// How the lower leg beneath the knee is displayed in the Shoe Design stage
	enum class ELegDisplayMode : int32
	{
		Opaque = 0,
		Translucent = 1,
		TranslucentWire = 2,
		Wireframe = 3,
		Hidden = 4
	};

	[[nodiscard]] ROCOCO_APPAREL_RENDERING_API cstr LegDisplayModeName(ELegDisplayMode mode);

	// Owns the lower-leg-only doll body, inner bone visualizer, per-layer shoe meshes, and normal/winding/wireframe overlays for the Shoe Design stage
	ROCOCO_INTERFACE IShoeStudioRenderer
	{
		virtual void SetDoll(const DollDescription& doll) = 0;
		virtual void SetShoeSettings(const ShoeSettings& settings) = 0;
		virtual void SetLayerMode(EShoeLayer layer, EShoeLayerRenderMode mode) = 0;
		[[nodiscard]] virtual EShoeLayerRenderMode LayerMode(EShoeLayer layer) const = 0;
		virtual void SetAllLayersMode(EShoeLayerRenderMode mode) = 0;
		virtual void SetLegMode(ELegDisplayMode mode) = 0;
		[[nodiscard]] virtual ELegDisplayMode LegMode() const = 0;
		virtual void SetShowBones(bool show) = 0;
		[[nodiscard]] virtual bool ShowBones() const = 0;
		virtual void SetShowNormals(bool show) = 0;
		[[nodiscard]] virtual bool ShowNormals() const = 0;
		virtual void SetShowWinding(bool show) = 0;
		[[nodiscard]] virtual bool ShowWinding() const = 0;
		virtual void SetShowWireframeOverlay(bool show) = 0;
		[[nodiscard]] virtual bool ShowWireframeOverlay() const = 0;
		// Bends both feet relative to the lower legs at the ankles: positive lifts the toes (dorsiflexion), negative points them down (plantarflexion). 0 is the unbent pose
		virtual void SetFootBend(Degrees bend) = 0;
		[[nodiscard]] virtual Degrees FootBend() const = 0;
		// Rebuilds any dirty body, shoe layer, bone or overlay meshes
		virtual void RebuildIfDirty() = 0;
		// Adds all active entities (lower leg, bones, shoe layers, overlays) to the scene builder
		virtual void AddToScene(Graphics::ISceneBuilder& sb) const = 0;
		virtual void GetDiagnostics(OUT ShoeMeshDiagnostics& outDiag) const = 0;
		// The nearest visible shoe triangle hit by the world-space ray, skipping layers drawn as Hidden. pick.hit is false when nothing is hit
		// pick.hitPoint, vertices and normals are in world space
		virtual void PickShoeTriangle(cr_vec3 worldRayOrigin, cr_vec3 worldRayDir, OUT ShoeTrianglePick& pick) const = 0;
		// Highlights one shoe triangle, by ShoeTrianglePick::triangleIndex, with a bright outline and fill in the viewport
		virtual void SetHighlightedTriangle(int32 triangleIndex) = 0;
		virtual void ClearHighlightedTriangle() = 0;
		virtual void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) = 0;
		[[nodiscard]] virtual int32 CollectPaintFillTriangles(int32 seedTriangle, EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const = 0;
		// World-space centre and length of the focused foot (left foot, or fallback origin) for close-up camera framing
		virtual void GetFocusFoot(OUT Vec3& outCentre, OUT float& outLength) const = 0;
		[[nodiscard]] virtual float SoleLift() const = 0;
		[[nodiscard]] virtual bool HasDoll() const = 0;
		virtual void Clear() = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_RENDERING_API IShoeStudioRenderer* CreateShoeStudioRenderer(Platform& platform);

	// ---- Garment Design Studio renderer (rococo.apparel.rendering.garmentstudio.cpp) ----

	// Which garment debugging stage a studio renderer serves
	enum class EGarmentStudioKind : int32
	{
		Shirt = 0,     // Tailored skinned shirt alone on the doll
		Trousers = 1,  // Tailored skinned trousers alone on the doll
		Outfit = 2,    // Tailored skinned shirt and trousers layered together on the doll
		Tights = 3,    // Form-fitting sheer tights with banded waist on the full doll
		Bodywear = 4,  // Tight-fitting bodywear overlaying the body mesh (e.g. V cut briefs)
		Count = 5
	};

	[[nodiscard]] ROCOCO_APPAREL_RENDERING_API cstr GarmentStudioKindName(EGarmentStudioKind kind);

	// Structural layers / surface groups inspected in the garment debugging stages
	enum class EGarmentLayer : int32
	{
		Bodice = 0,
		Sleeves = 1,
		Cuffs = 2,
		Collar = 3,
		Trousers = 4,
		TightsWaistband = 5,
		TightsBrief = 6,
		TightsLegs = 7,
		BodywearFabric = 8,
		Count = 9
	};

	[[nodiscard]] ROCOCO_APPAREL_RENDERING_API cstr GarmentLayerName(EGarmentLayer layer);

	struct GarmentLayerStats
	{
		int32 triangleCount = 0;
		int32 vertexCount = 0;
		int32 outwardWoundCount = 0;
		int32 inwardWoundCount = 0;
		int32 degenerateCount = 0;
	};

	struct GarmentMeshDiagnostics
	{
		int32 totalTriangles = 0;
		int32 totalVertices = 0;
		int32 shirtTriangles = 0;
		int32 trousersTriangles = 0;
		int32 tightsTriangles = 0;
		int32 bodywearTriangles = 0;
		int32 outwardWoundCount = 0;
		int32 inwardWoundCount = 0;
		int32 degenerateCount = 0;
		int32 seamEdgeCount = 0;
		int32 pinnedParticleCount = 0;
		float waistHeight = 0.0f;
		bool isTucked = false;
		GarmentLayerStats layers[(int32)EGarmentLayer::Count];
		Vec3 focusCentre{ 0, 0, 1.0f };
		float focusRadius = 0.45f;
	};

	struct GarmentTrianglePick
	{
		bool hit = false;
		int32 triangleIndex = -1;       // Front-face triangle index within the studio
		int32 sourceTriangleIndex = -1; // Front-face draw triangle index in its source geometry (shirt or trousers)
		int32 layerTriangleIndex = -1;  // Front-face triangle index within its layer
		EGarmentLayer layer = EGarmentLayer::Bodice;
		bool isOutwardWound = true;
		bool isDegenerate = false;
		Vec3 hitPoint{ 0, 0, 0 };
		Vec3 vertices[3] = { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } };
		Vec3 faceNormal{ 0, 0, 0 };
		Vec3 storedNormal{ 0, 0, 0 };
		float distance = 0.0f;
	};

	// Owns the bind-pose doll body, inner bone visualizer, per-layer shirt and/or trousers meshes, and wireframe/normal/winding/seam overlays for the garment debugging stages
	ROCOCO_INTERFACE IGarmentStudioRenderer
	{
		[[nodiscard]] virtual EGarmentStudioKind Kind() const = 0;
		virtual void SetDoll(const DollDescription& doll) = 0;
		virtual void SetShirtSettings(const ShirtSettings& settings) = 0;
		virtual void SetTrousersSettings(const TrousersSettings& settings) = 0;
		virtual void SetTightsSettings(const TightsSettings& settings) = 0;
		virtual void SetBodywearSettings(const BodywearSettings& settings) = 0;
		virtual void SetLayerMode(EGarmentLayer layer, EShoeLayerRenderMode mode) = 0;
		[[nodiscard]] virtual EShoeLayerRenderMode LayerMode(EGarmentLayer layer) const = 0;
		virtual void SetAllLayersMode(EShoeLayerRenderMode mode) = 0;
		virtual void SetBodyMode(ELegDisplayMode mode) = 0;
		[[nodiscard]] virtual ELegDisplayMode BodyMode() const = 0;
		virtual void SetShowBones(bool show) = 0;
		[[nodiscard]] virtual bool ShowBones() const = 0;
		virtual void SetShowNormals(bool show) = 0;
		[[nodiscard]] virtual bool ShowNormals() const = 0;
		virtual void SetShowWinding(bool show) = 0;
		[[nodiscard]] virtual bool ShowWinding() const = 0;
		virtual void SetShowWireframeOverlay(bool show) = 0;
		[[nodiscard]] virtual bool ShowWireframeOverlay() const = 0;
		virtual void SetShowSeamsOverlay(bool show) = 0;
		[[nodiscard]] virtual bool ShowSeamsOverlay() const = 0;
		virtual void RebuildIfDirty() = 0;
		virtual void AddToScene(Graphics::ISceneBuilder& sb) const = 0;
		virtual void GetDiagnostics(OUT GarmentMeshDiagnostics& outDiag) const = 0;
		virtual void PickGarmentTriangle(cr_vec3 worldRayOrigin, cr_vec3 worldRayDir, OUT GarmentTrianglePick& pick) const = 0;
		virtual void SetHighlightedTriangle(int32 triangleIndex) = 0;
		virtual void ClearHighlightedTriangle() = 0;
		virtual void SetPaintedTriangles(EGarmentPaintTarget target, const TriangleColourOverride* overrides, int32 count) = 0;
		[[nodiscard]] virtual int32 CollectTightsPaintFillTriangles(int32 seedTriangle, EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const = 0;
		[[nodiscard]] virtual int32 CollectBodywearPaintFillTriangles(int32 seedTriangle, EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const = 0;
		virtual void GetFocusRegion(OUT Vec3& outCentre, OUT float& outRadius) const = 0;
		// The skin links of the shirt as posed now, in the doll's model space, for the design screen's skin link debug draw. False when no shirt is made
		virtual bool TryGetShirtSkinLinks(OUT Apparel::SkinLinks& links) = 0;
		// The doll's model matrix, which places its model space in the world
		virtual Matrix4x4 DollModelMatrix() const = 0;
		// Dithers the shirt layers away while the skin links show, as the other modes do, and puts each layer's own transparency back when they do not
		virtual void SetShirtLayersSeeThrough(bool isSeeThrough) = 0;
		[[nodiscard]] virtual bool HasDoll() const = 0;
		virtual void Clear() = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_RENDERING_API IGarmentStudioRenderer* CreateGarmentStudioRenderer(Platform& platform, EGarmentStudioKind kind);

}