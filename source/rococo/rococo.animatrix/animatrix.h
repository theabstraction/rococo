// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// rococo.animatrix: a locomotion workbench. An MPLAT app, built as HV is, that shows a doll walking and running on a track under the procedural walk of the doll house (IDollWalker, rococo.dolls.walk.h),
// in slow motion or at any speed, with a GR overlay to drive it. Everything is set up in C++: there are no scripts. The doll, its bones, the stage and every parameter of the walk come from a SEXML file, such as
// content/animatrix/default.sexml, which is hot reloaded when it is saved. No C++ here knows a bone name or a doll path

#include <rococo.types.h>
#include <rococo.graphics.types.h>
#include <rococo.maths.h>
#include <rococo.dolls.walk.h>
#include <rococo.dolls.combat.h>
#include <rococo.dolls.weapons.h>
#include <rococo.strings.h>
#include <rococo.face.h>
#include <rococo.apparel.common.h>
#include <rococo.apparel.shirt.h>
#include <rococo.apparel.trousers.h>
#include <rococo.apparel.footwear.h>
#include <rococo.apparel.bodywear.h>
#include <rococo.apparel.rendering.h>

namespace Rococo::Graphics { ROCOCO_INTERFACE IGuiRenderContext; } // For DrawLockedClothing of the Animatrix GUI

namespace Rococo
{
	struct Platform;
	struct IApp;
	struct MouseEvent;

	namespace IO
	{
		struct IInstallation;
	}

	namespace Strings
	{
		struct StringBuilder;
	}

	namespace Dolls
	{
		struct WalkConfig;
	}
}

namespace Rococo::Animatrix
{
	using Rococo::Strings::HString;
	using Dolls::DollMorphSettings;

	// The limits of the weapons files and doll files, from Rococo::Dolls::Weapons
	constexpr int32 MAX_WEAPONS = Dolls::Weapons::MAX_WEAPONS;             // (Weapon ...) directives of a weapons file
	constexpr int32 MAX_GUARDS = Dolls::Weapons::MAX_GUARDS;               // (Guard ...) directives
	constexpr int32 MAX_SWINGS = Dolls::Weapons::MAX_SWINGS;               // (Swing ...) directives
	constexpr int32 MAX_SWING_KEYS = Dolls::Weapons::MAX_SWING_KEYS;       // (Key ...) children of a (Swing ...)
	constexpr int32 MAX_BODY_CAPSULES = Dolls::Weapons::MAX_BODY_CAPSULES; // (BodyCapsule ...) directives of a doll file

	// The meshes of the stage: the track and its apron, the lines across and along it, and the steps. None has a texture, see MaterialVertexData::Untextured
	constexpr cstr TRACK_MESH = "animatrix.track";
	constexpr cstr MARKER_MESH = "animatrix.markers";
	constexpr cstr STEPS_MESH = "animatrix.steps";

	// The 3D bones of the doll's body, built each frame from its live pose with the platform's rod tesselator while the body is see through. Untextured, and casts no shadow
	constexpr cstr BONES_MESH = "animatrix.bones";

	// How the camera follows the doll
	enum class ECameraMode : int32
	{
		Side = 0,             // Side on, from the doll's left, level with the hips: the profile of the gait
		ThreeQuarterRear = 1, // Behind and to one side, a little above
		Front = 2,            // Ahead of the doll, looking back at it
		Orbit = 3             // Free: the mouse drags it round the doll and the wheel zooms
	};

	enum
	{
		MAX_DOLL_APPENDAGES = 4,   // Sub models that follow the IK of the body, such as a Face and Hair
		MAX_DOLL_SECTIONS = 32,   // Section textures and visibility
		MAX_DOLL_SKIN_FOLDS = 4,  // Sub models whose helper bones are folded into their ancestors
		MAX_FACE_NODES = 128,     // (FaceNode ...) directives: the landmarks of the face that Character Customization drags
		MAX_STAGE_STEPS = 8,      // Steps across the track
		MAX_TARGET_SPOTS = 16     // (TargetSpot ...) directives of a doll file
	};

	// A section of a sub model of the doll: its textures, whether it is drawn, and hair shading. Blank paths leave the section as it is
	struct SectionSettings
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
		bool eye = false;        // An eyeball, drawn with the wet cornea, lid shadow and tear line shading
	};

	// The helper bones of a sub model, such as twist and corrective bones that nothing animates, whose skin weights are given to their nearest ancestors that are not helpers (IDollHouse.FoldSkinWeights)
	struct SkinFoldSettings
	{
		HString subModel;
		HString helperBones; // Bone names separated by spaces or commas, in which * matches any run of characters
	};

	// A landmark of the face that Character Customization drags (Rococo::Face::FaceNodeSpec): a bone of the Face sub model, the one direction it moves in her model space and how far, and the radius it is picked within, in metres
	struct FaceNodeSettings
	{
		HString name;
		HString bone;
		Vec3 axis{ 0, 0, 1 };
		float minOffset = -0.005f;
		float maxOffset = 0.005f;
		float pickRadius = 0.004f;
		Vec3 facing{ 0, 0, 0 };    // Optional (#Vec3 Facing ...): the way the landmark faces, model space. Zero derives it from the skin
		bool hasFacing = false;
	};

	// ---- The Weapons mode: what of the doll holds a weapon and what the weapon must miss. From the doll file, as each doll has its own hands and body ----
	// The types are Rococo::Dolls::Weapons', in rococo.dolls.weapons.h, named here as they always were

	using Dolls::Weapons::EWeaponHand;
	using Dolls::Weapons::EBodyPart;
	using Dolls::Weapons::WeaponHandSettings;
	using Dolls::Weapons::BodyCapsuleSettings;

	// (TargetSpot ...) of a doll file: a vulnerable spot of her body, where the other fighter of the Weapons mode's Opponent mode aims and looks. At a bone, or a share of the way from it to another,
	// plus an offset in her model space, which turns with her but not with the bone. Left and right are her own
	struct TargetSpotSettings
	{
		Dolls::Combat::EVulnerableSpot spot = Dolls::Combat::EVulnerableSpot::Chest;
		HString bone;
		HString to;                    // Blank for the bone alone
		float along = 0.5f;            // From the bone towards To, 0 to 1
		Vec3 offset{ 0, 0, 0 };
		float radius = 0.05f;
		float weight = 1.0f;
	};

	using Dolls::Weapons::WeaponRigSettings;

	// (Gaze ...) of the doll file: her eyes, and the head that turns slightly after them, in the Weapons mode. The bone names are the doll's: the C++ knows none
	struct DollGazeSettings
	{
		bool isDefined = false;
		HString eyesOf;                       // The appendage whose skeleton has the eye bones, such as Face, or blank for the Body
		HString eyes;                         // The eye bones, separated by spaces, such as "facial_l_eye facial_r_eye". Each looks along ModelForward at the bind pose
		HString headChain;                    // The chain of the Body that turns her head, root first, such as "neck_01 neck_02 head", or blank for the eyes alone
		Degrees maxEyeYaw{ 30.0f };           // How far the eyes turn left or right of the head's forward
		Degrees maxEyePitch{ 22.0f };         // And up or down
		float saccadeRate = 40.0f;            // Per second: how fast the eyes jump to a new spot and keep on it
		Degrees headThreshold{ 12.0f };       // The eyes alone take a spot this far off her facing; only the rest turns the head
		float headShare = 0.35f;              // The fraction of the angle beyond the threshold that the head turns, 0 to 1
		Degrees headYawLimit{ 20.0f };        // The most the head turns for the gaze
		Degrees headPitchUpLimit{ 10.0f };
		Degrees headPitchDownLimit{ 20.0f };
		float headTurnRate = 3.0f;            // Per second, slower than the eyes, so the gaze leads and the head follows
	};

	// The doll and the names of its parts. Nothing here has a default: the SEXML file names every bone
	struct DollSettings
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
		HString face;                        // The appendage whose vertices the Character Customization page sculpts and the makeovers change, such as Face. Blank for a doll without one
		bool armSwing = true;                // False: the arms are not given to the walk
		SectionSettings sections[MAX_DOLL_SECTIONS];
		int32 sectionCount = 0;
		SkinFoldSettings skinFolds[MAX_DOLL_SKIN_FOLDS];
		int32 skinFoldCount = 0;
		FaceNodeSettings faceNodes[MAX_FACE_NODES];
		int32 faceNodeCount = 0;
		WeaponRigSettings weaponRig;   // (WeaponHand ...) and (BodyCapsule ...): the Weapons mode
		DollGazeSettings gaze;         // (Gaze ...): her eyes and head in the Weapons mode
		TargetSpotSettings targetSpots[MAX_TARGET_SPOTS]; // (TargetSpot ...): her vulnerable spots, for the opponent of the Weapons mode
		int32 targetSpotCount = 0;
	};

	// A step across the whole width of the track, which the walk climbs and descends (IDollHouse.AddIKFloorStep)
	struct StepSettings
	{
		float startX = 0;   // Metres along the track from its start
		float length = 1.0f;
		float height = 0.15f;
	};

	struct StageSettings
	{
		float trackLength = 40.0f;   // Metres. The doll runs along +x from the start and is taken back to the start when it reaches the end
		float trackWidth = 3.0f;
		float floorHeight = 0;       // World z of the track
		float markerSpacing = 1.0f;  // Metres between the cross markers of the track
		bool stepsEnabled = false;   // The steps are on the track at the start
		StepSettings steps[MAX_STAGE_STEPS];
		int32 stepCount = 0;
		ECameraMode camera = ECameraMode::Side;
		float cameraDistance = 4.5f; // Metres from the doll
		float cameraHeight = 1.0f;   // Metres above the floor that the camera looks at
		Degrees cameraFov{ 45.0f };
		Degrees viewYaw{ 0.0f };     // The view starts turned this far about the doll's up axis, anticlockwise seen from above. 0 is the camera's own view, as the camera mode places it
	};

	struct PlaybackSettings
	{
		float speed = 1.4f;                  // The speed asked of the walk at the start, metres a second
		float timeScale = 1.0f;              // 1 real time, 0.25 a quarter speed, and so on
		float fixedStepSeconds = 1.0f / 60.0f; // The longest step the simulation takes. A frame advances by its time scaled, so slow motion is short steps at every frame, and a longer scaled frame is divided into steps of at most this. The single step key advances exactly this, unscaled
	};

	// How the doll is shown
	struct DisplaySettings
	{
		float bodyTransparency = 0.0f; // 0 opaque, as she always was, to 1, when only her bones show. Between, her body is drawn with that fraction of its pixels dithered away, so the bones inside show through. IBody.SetTransparency
		bool showBones = true;         // Her bones are drawn in 3D inside her, from the live pose, when her body is at all see through
	};

	// The look of the stage: the sky, the three lights and the shadow of the key light. Lights follow the doll and sit relative to the camera, so the side of her that you see is always lit.
	// The key light, a spotlight, is warm and casts the only shadow. The fill, a cool spotlight, and the rim, from behind her, cast none
	struct StageLighting
	{
		HString skyBox;                       // Ping folder of a cube map, such as !textures/t3d/skybox/YokohamaSmall/, which has posx, negx, posy, negy, posz and negz images. Blank for a plain dark sky
		HString skyBoxExtension{ "jpg" };     // The extension of those images
		float skyBrightness = 1.0f;           // IRendererConfig.SetSkyLighting: the sky as seen
		float ambient = 1.0f;                 // ...the ambient light it gives
		float reflection = 1.0f;              // ...and its reflection in shiny surfaces
		float exposure = 1.0f;                // IRendererConfig.SetExposure, the multiplier on the lit scene before the tonemap
		float keyIntensity = 4.0f;            // The diffuse of the key light, 0 to 16. 0 turns it off, and the shadow with it
		Degrees keyAzimuth{ 40.0f };          // Round the doll from the camera, towards the side she faces, so that the key lights her front. Negative goes the other way, lighting her from behind
		Degrees keyElevation{ 40.0f };        // Above the horizon, 5 to 85
		float fillIntensity = 0.5f;           // The fill light, 0 to 16, 0 off. It is cool, low, and on the other side of the camera from the key
		float rimIntensity = 1.2f;            // The rim light, 0 to 16, 0 off. It is behind her, to bring out her outline
		int32 shadowMapSize = 4096;           // Texels on a side of the shadow map, 256 to 8192. IRendererConfig.SetShadowQuality
		int32 shadowFilterRadius = 2;         // 0 to 3: the shadow edge is averaged over 2r + 1 texels
		float shadowNormalOffset = 3.0f;      // Texels, 0 to 8: how far a surface is pushed along its normal before it looks up the shadow, which stops it shadowing itself at grazing light
		int32 shadowDepthBias = 128;          // IRendererConfig.SetShadowBias: the constant raster bias of the shadow pass, 0 to 100000
		float shadowSlopeBias = 3.0f;         // ...the bias that grows with the slope of the triangles, 0 to 16
		float shadowBiasClamp = 0.005f;       // ...and its largest value, 0 to 0.1 of the depth range
	};

	// The tabs of the property panel. Stage has the presets, the camera and the telemetry, and the others the sliders of the walk, the run and sprint, and the torso and arms
	// ---- The Weapons mode: the weapons, guards and swings of a weapons file, such as content/animatrix/weapons.sexml, which a preset names with (Animatrix (WeaponsFile "<ping path>")) ----
	// The types are Rococo::Dolls::Weapons', in rococo.dolls.weapons.h, named here as they always were. So are the footwork, fighter, arm physics, balance, dummy and attack settings of the AI mode

	using Dolls::Weapons::EWeaponMaterial;
	using Dolls::Weapons::ESwingPhase;
	using Dolls::Weapons::EUnarmedMove;
	using Dolls::Weapons::EGripThumb;
	using Dolls::Weapons::WeaponGrip;
	using Dolls::Weapons::WeaponSettings;
	using Dolls::Weapons::WeaponStance;
	using Dolls::Weapons::GuardSettings;
	using Dolls::Weapons::SwingKey;
	using Dolls::Weapons::SwingSettings;
	using Dolls::Weapons::WeaponArenaSettings;
	using Dolls::Weapons::EFootworkSet;
	using Dolls::Weapons::EFighterMove;
	using Dolls::Weapons::FootworkSettings;
	using Dolls::Weapons::FighterAISettings;
	using Dolls::Weapons::ArmPhysicsSettings;
	using Dolls::Weapons::BalanceSettings;
	using Dolls::Weapons::ESparringMode;
	using Dolls::Weapons::DummySettings;
	using Dolls::Weapons::AttackSettings;
	using Dolls::Weapons::WeaponsSettings;

	enum class EPanelTab : int32
	{
		Stage = 0,
		Walk = 1,
		Run = 2,   // Run and sprint: a sprint is the run gait at the top of its speed, as the walker has no sprint parameters of its own
		Body = 3,  // The torso and the arms
		Shirt = 4, // Live tailored shirt fit and sleeve colour on the runner
		Face = 5,  // Character Customization: the landmark nodes and the makeovers. Shown by the Face tool of the toolbar, not by a tab
		Weapons = 6, // The Weapons mode: weapon, guard and swing. Shown by the Weapons tool of the toolbar, not by a tab
		Cloth = 7,   // The Cloth mode: the wind and the cloth. Shown by the Cloth tool of the toolbar, not by a tab
		ShoeDesign = 8,     // The Shoe Design mode: close-up lower leg, shoe layers, normals, winding and shoe generation controls
		ShirtDesign = 9,    // The Shirt Design mode: tailored shirt layers, seams, normals, winding and triangle picking
		TrousersDesign = 10, // The Trousers Design mode: tailored trousers inspection, normals, winding and triangle picking
		OutfitDesign = 11,  // The Shirt & Trousers Design mode: shirt and trousers layered together, tucking, normals, winding and picking
		TightsDesign = 12,  // The Tights Design mode: sheer tights with banded waist on the full model, inspector and mesh painter
		BodywearDesign = 13, // The Bodywear Design mode: tight-fitting bodywear overlaying the body mesh (e.g. V cut briefs)
		KeyFramePose = 14,  // The Key Frames pose editor: nude figure, bone group isolation, constrained bone posing and SEXML pose saving
		HairEditor = 15,    // The Hair Editor: the head alone, bald, framed by the camera
		Analysis = 16,      // Combat Analysis: replays saved combat SEXML logs frame by frame with slow motion and loop saving
		BraidEditor = 17    // Braid Editor: vertical interwoven tubes with interweave controls and hair strip texturing
	};

	// The apparel style settings and enums now live in rococo.apparel (rococo.apparel.h), which drafts, fits and skins the shoes, shirts and trousers.
	// The animatrix keeps its old names for them
	using Apparel::EGarmentColour;
	using Apparel::EShirtWeave;
	using Apparel::EShirtCollar;
	using Apparel::EShirtFront;
	using Apparel::EShirtBoning;
	using Apparel::ShirtSettings;
	using Apparel::ETrousersLength;
	using Apparel::EShoeUpperStyle;
	using Apparel::EShoeToeCapMode;
	using Apparel::ShoeSettings;
	using Apparel::TrousersSettings;
	using Apparel::ETightsStyle;
	using Apparel::ETightsLayer;
	using Apparel::TightsSettings;
	using Apparel::EBodywearStyle;
	using Apparel::ESwimsuitMeshTop;
	using Apparel::ELeotardSleeve;
	using Apparel::ELeotardNeckline;
	using Apparel::EBodywearLayer;
	using Apparel::BodywearSettings;
	using Apparel::ESkinLinkDebug;

	// The page the toolbar puts on show
	enum class EAnimatrixMode : int32
	{
		Locomotion = 0,   // The walk on the track, with the Stage, Walk, Run/Sprint and Torso/Arms tabs
		Face = 1,         // Character Customization: the walk stops, she stands at the start in her bind pose, and the camera looks at her face, which the left button sculpts
		Weapons = 2,      // Weapons: a scene of its own, not the track's, in which she stands in a fighting stance, holds a weapon in a guard and swings it. Locomotion is frozen as it was while this shows
		Cloth = 3,        // Cloth: a scene of its own, a square cloth anchored on the beam of a gallows, blown by a gusting wind. The other scenes are frozen as they were while this shows
		ShoeDesign = 4,     // Shoe Design: close-up of the lower leg beneath the knee with free WASD + mouse look, shoe layers, normals, winding and shoe generation controls
		ShirtDesign = 5,    // Shirt Design: free WASD + mouse look around the tailored shirt with part layers, seams, normals, winding and picking
		TrousersDesign = 6, // Trousers Design: free WASD + mouse look around the tailored trousers with body view, normals, winding and picking
		OutfitDesign = 7,   // Outfit Design: free WASD + mouse look around shirt and trousers layered together with tucking, layers, seams, normals, winding and picking
		TightsDesign = 8,   // Tights Design: full-model sheer tights debugger and mesh painter
		BodywearDesign = 9, // Bodywear Design: tight-fitting bodywear debugger and mesh painter
		KeyFramePose = 10,  // Key Frames: nude pose editor with bone group isolation and user-pose.sexml saving
		HairEditor = 11,    // Hair Editor: the character's head alone, bald, the hair model not shown
		Analysis = 12,      // Combat Analysis: replays saved combat SEXML logs frame by frame
		BraidEditor = 13    // Braid Editor: interwoven vertical tubes rising from a base, with the hair card texture generator on the left
	};

	// The parameters of the walk, the run and the sprint that are best judged by eye, each a field of IK::WalkSettings that the panel gives a slider on the tab of GetWalkTuning(...).tab.
	// While a slider is hovered or dragged, the bones that its parameter moves are highlighted in her skeleton, and a guide shows the size of what it sets, such as the arc of the swinging foot for the stride and lift
	enum class EWalkTuning : int32
	{
		None = -1,

		// Walk
		WalkSpeed = 0,
		StepSeconds,
		DoubleSupportSeconds,
		MaxStepMetres,
		LiftMetres,
		CrouchMetres,
		BobMetres,
		ShiftMetres,
		PelvisForward,
		WalkLean,
		LegStretch,
		KneePoleMetres,
		ToeOffPitch,
		HeelStrikePitch,
		Tightrope,

		// Run and sprint
		RunThresholdSpeed,
		RunSpeed,
		RunStepSeconds,
		RunFlightSeconds,
		RunMaxStepMetres,
		RunLiftMetres,
		RunCrouchMetres,
		RunBounceMetres,
		RunAcceleration,
		RunBlendRate,
		RunLean,
		RunLandingImpact,

		// Torso and arms
		ArmSwingMetres,
		ArmHangFraction,
		ArmOutwardsMetres,
		RunArmSwingMetres,
		RunArmHangFraction,
		LeanPerAcceleration,
		MaxLeanPitch,
		BankPerAcceleration,
		MaxLeanRoll,
		LeanRate,
		LandingDipMetres,
		MaxLandingDipMetres,

		Count
	};

	// The parts of her skeleton a tuning moves, flags. Each is found from the chains of the doll file (DollSettings), never from a bone name in C++: of a leg chain, the first bone is the thigh, the last the foot,
	// which takes its descendants (the toes), and those between are the shins. The arms are the same, upper arm, forearm and hand with the fingers. The spine is the spine chain, and the pelvis the Pelvis bone, else the parent of the left leg
	enum class EBoneGroup : uint32
	{
		None = 0,
		Pelvis = 1,
		Thighs = 2,
		Shins = 4,
		Feet = 8,
		Spine = 16,
		UpperArms = 32,
		Forearms = 64,
		Hands = 128
	};

	// The guide drawn in 3D while a tuning slider is active, sized from the walk settings as they are, so it grows and shrinks as the slider moves
	enum class EWalkGuide : int32
	{
		None = 0,
		StrideArc,      // Under each hip, the arc of the swinging ankle: as long as the stride the speed and the step times give, up to the longest stride, which a line on the floor shows, and as high as the lift
		FootPitchArc,   // At each ankle, a fan from the heel strike, toes up, to the toe off, toes down
		KneePole,       // From the middle of each leg, forwards to the point the knee bends towards
		PelvisRiseBar,  // Before the pelvis, a bar from its standing height down by the crouch, and the span of the bob of the walk or the bounce of the run
		PelvisSwayBar,  // Before the pelvis, a bar across her, the shift of the pelvis to either side
		PelvisDipBar,   // Before the pelvis, a bar down from its standing height by the dip of a landing from the flight of a run
		TorsoPitchArc,  // From the pelvis, the upright, and the torso leaned forwards by the lean
		TorsoRollArc,   // From the pelvis, the upright, and the torso rolled to either side by the bank
		ArmSwingArc,    // From each shoulder, the arc the hand swings on, hanging and out to its side as the settings have it
		PelvisForwardBar // From the pelvis, a plumb line to the floor, and on the floor a bar from the place over the feet that the walk centres on to under the pelvis: how far the pelvis sits ahead of, or behind, the feet
	};

	enum class EWalkGait : int32
	{
		Walk = 0,
		Run = 1
	};

	// A slider of a tuning: its range in the units GetWalkParameter gives (metres, seconds, metres a second, degrees, fractions), and what it highlights
	struct WalkTuningSpec
	{
		cstr label;            // The name on the panel
		cstr parameter;        // The SEXML name of the field of IK::WalkSettings, as WalkParameterName gives it
		EPanelTab tab;
		float minValue;        // Within the limits of IDollWalker.SetSettings
		float maxValue;
		float quantum;
		cstr format;           // How the panel shows the value
		uint32 boneGroups;     // EBoneGroup flags
		EWalkGuide guide;
		EWalkGait gait;        // The gait whose values size the guide
		cstr hint;             // What the slider does, in a sentence or two of plain English, which the floating hint box shows while the slider is hovered or dragged
	};

	// Everything an animatrix SEXML file holds
	// The gloss of each clothing material, 0 matte to 1 mirror
	// Headwear options on the LHS panel: hats, medieval helms, and Victorian lady's bonnets
	enum class EHeadwearType : int32
	{
		None = 0,
		Bowler = 1,
		TopHat = 2,
		Armet = 3,
		Bascinet = 4,
		PokeBonnet = 5,
		SpoonBonnet = 6,
		CapoteBonnet = 7
	};

	struct HeadwearSettings
	{
		EHeadwearType type = EHeadwearType::None;
		float scale = 1.0f;
		float clearance = 0.008f;
		float verticalOffset = 0.0f;
		float tiltDegrees = 0.0f;
		float thickness = 0.004f;
		// Bowler and top hat
		float crownHeight = 0.14f;
		float brimWidth = 0.045f;
		float brimCurl = 0.35f;
		float crownFlare = 0.08f;
		// Armet and bascinet
		int32 ringCount = 12;
		float eyeSlotHeight = 0.016f;
		float eyeSlotAngleDeg = 58.0f;
		float visorProjection = 0.032f;
		float crownPoint = 0.055f;
		float nasalLength = 0.085f;
		float nasalWidth = 0.016f;
		float nasalProjection = 0.018f;
		// Victorian bonnets
		float bonnetBrimDepth = 0.095f;
		float bonnetBrimFlare = 0.35f;
		float bonnetCrownHeight = 0.045f;
		float bonnetRibbonLength = 0.18f;
		// Appearance (hats and bonnets; Armet and Bascinet use ArmourSettings metalColour/metalGloss)
		RGBAb colour{ 64, 58, 66, 255 };
		RGBAb trimColour{ 148, 42, 54, 255 };
		float gloss = 0.22f;
	};

	struct ArmourSettings
	{
		HeadwearSettings headwear;
		// Cuirass (extruded breastplate and backplate with shoulder straps)
		bool showCuirass = false;
		bool showShoulderStraps = true;
		float cuirassClearance = 0.010f;
		float cuirassThickness = 0.004f;
		float cuirassLowerTrim = 0.0f; // 0 puts the hem at the pelvis, where the faulds hang from
		float cuirassUpperTrim = 1.0f; // 1 puts the neckline at the base of the neck, where the collar starts
		float strapWidth = 0.034f;
		float strapThickness = 0.004f;
		// Leg armour (elliptical ring cuisse/greave + spherical hull poleyn)
		bool showCuisse = false;
		bool showPoleyn = false;
		bool showGreave = false;
		int32 legRingCount = 7;
		float legClearance = 0.008f;
		float legThickness = 0.004f;
		float poleynRadius = 0.018f;
		// Arm armour (elliptical ring rerebrace/vambrace + spherical hull couter)
		bool showRerebrace = false;
		bool showCouter = false;
		bool showVambrace = false;
		int32 armRingCount = 6;
		float armClearance = 0.007f;
		float armThickness = 0.0035f;
		float couterRadius = 0.014f;
		// Gauntlets (extruded dorsal hand/finger plate + palmar finger straps)
		bool showGauntlets = false;
		float gauntletClearance = 0.003f;
		float gauntletThickness = 0.0025f;
		float fingerStrapWidth = 0.007f;
		float fingerStrapThickness = 0.002f;
		// Sabatons (knights' armoured shoes built on the Wellington model)
		bool showSabatons = false;
		int32 sabatonLameCount = 6;
		float sabatonLameThickness = 0.004f;
		float sabatonCuffHeight = 0.115f;
		float sabatonToePoint = 0.018f;
		// Shields (held with outward palm on grip + upper-arm strap)
		enum class EShieldType : int32
		{
			None = 0,
			Buckler,
			Heater,
			Kite,
			Round
		};
		EShieldType shieldType = EShieldType::None;
		// Chainmail and scale mail: point sprite suits on the body surface
		enum class EMailType : int32
		{
			None = 0,
			Chainmail,
			Scale
		};
		EMailType mailType = EMailType::None;
		float mailSize = 0.028f;      // Outer diameter of a ring, or width of a scale
		float mailDensity = 1.0f;     // Ring/scale centre density multiplier (1.0 = default spacing; higher = closer centres)
		static constexpr float REPLAY_CHAINMAIL_DENSITY = 0.25f; // Replay draws chainmail at this density, whatever was logged
		RGBAb mailColour{ 176, 180, 188, 255 };
		float shieldScale = 1.0f;
		float shieldThickness = 0.012f;
		float shieldCurvature = 0.25f;
		float shieldBossRadius = 0.065f;
		RGBAb shieldFaceColour{ 148, 38, 42, 255 };
		float shieldFaceGloss = 0.35f;
		// Shared metal and strap appearance
		RGBAb metalColour{ 186, 192, 202, 255 };
		RGBAb strapColour{ 92, 58, 36, 255 };
		float metalGloss = 0.78f;

		// Centre-back closure of a leotard: Auto follows the neckline (Halter -> Buttons, Turtleneck -> Zip, others -> None)
		enum class EBodywearClosure : int32
		{
			Auto = 0,
			Buttons = 1,
			Zip = 2,
			None = 3
		};

		// Metal finish preset of the concealed leotard zipper
		enum class EZipperMetal : int32
		{
			Brass = 0,
			Nickel = 1,
			Gunmetal = 2
		};

		// Garment buttons and concealed leotard zipper. Each shirt placement is off until chosen; leotard closure defaults to Auto.
		struct ButtonSettings
		{
			bool sleeveEnds = false; // A short row along the cuff or hem of shirt sleeves and leotard sleeves
			bool shirtFront = false; // Down the front placket of a shirt
			bool collar = false;     // Collar points of a lapel, or along the collar band of a shirt collar
			bool halterTop = false;  // Legacy flag synced with bodywearClosure for older presets and recordings
			bool halterAuto = true;  // Legacy flag synced with bodywearClosure for older presets and recordings
			RGBAb colour{ 232, 226, 210, 255 }; // Button colour, applied as the vertex colour. The button image itself is greyscale
			float sizeMm = 11.0f;    // Button diameter, millimetres
			float spacingMm = 28.0f; // Centre spacing of neighbouring buttons, millimetres
			float shadowStrength = 0.35f; // Contact shadow around each button: fraction of ambient light removed at its edge, 0 to 1
			EBodywearClosure bodywearClosure = EBodywearClosure::Auto; // Leotard centre-back closure: Auto, Buttons, Zip or None
			EZipperMetal zipperMetal = EZipperMetal::Brass;            // Metal finish for the concealed leotard zipper
			float zipperLengthMm = 260.0f;                             // Target length of the concealed back zipper, 60 to 450 mm
			float zipperPullPosition = 0.0f;                           // Position of the zipper pull along the closure, 0 (top) to 1 (bottom)
			float zipperToothSizeMm = 4.0f;                            // Pitch of the interlocking zipper teeth, 2 to 8 mm
		};
		ButtonSettings buttons;

		[[nodiscard]] bool AnyEnabled() const
		{
			return headwear.type != EHeadwearType::None || showCuirass || showCuisse || showPoleyn || showGreave || showRerebrace || showCouter || showVambrace || showGauntlets || showSabatons || shieldType != EShieldType::None || mailType != EMailType::None;
		}
	};

	[[nodiscard]] inline ArmourSettings::EBodywearClosure ResolveBodywearClosure(const ArmourSettings::ButtonSettings& b, const Apparel::BodywearSettings& bw)
	{
		if (bw.style != Apparel::EBodywearStyle::Leotard) return ArmourSettings::EBodywearClosure::None;
		if (b.bodywearClosure != ArmourSettings::EBodywearClosure::Auto) return b.bodywearClosure;
		if (bw.leotardNeckline == Apparel::ELeotardNeckline::Halter) return ArmourSettings::EBodywearClosure::Buttons;
		if (bw.leotardNeckline == Apparel::ELeotardNeckline::Turtleneck) return ArmourSettings::EBodywearClosure::Zip;
		return ArmourSettings::EBodywearClosure::None;
	}
	struct ClothingGlossSettings
	{
		float shirt = 0.05f;
		float trousers = 0.05f;
		float sole = 0.06f;
		float upper = 0.58f;
		float cloth = 0.05f;   // The hanging cloth of the Cloth mode
		bool hasUpperStyle = false;    // True if (Clothing ...) gave Upper, the shoe upper style
		EShoeUpperStyle upperStyle = EShoeUpperStyle::Shoe;
		bool hasBootHeight = false;    // True if (Clothing ...) gave BootHeight
		float bootHeight = 0.22f;
		bool hasHeelSlope = false;     // True if (Clothing ...) gave HeelSlope
		float heelSlope = 15.0f;       // 5 to 45 degrees, foot slope for Heeled-Shoe
		bool hasWellingtonToeCap = false; // True if (Clothing ...) gave WellingtonToeCap
		bool wellingtonToeCap = false;
		bool hasWellingtonToeCapThickness = false; // True if (Clothing ...) gave WellingtonToeCapThickness
		float wellingtonToeCapThickness = 0.002f;
		bool hasShirtFront = false;    // True if (Clothing ...) gave ShirtFront
		EShirtFront shirtFront = EShirtFront::Closed;
		bool hasShirtBoning = false;   // True if (Clothing ...) gave ShirtBoning
		EShirtBoning shirtBoning = EShirtBoning::None;
		bool hasShirtBoningStiffness = false;
		float shirtBoningStiffness = 0.75f;
		bool hasShirtSeamDepth = false;
		float shirtSeamDepth = 0.0025f;
		bool hasTrouserBoningSeams = false;
		bool trouserBoningSeams = true;
		bool hasTrouserBoningPockets = false;
		bool trouserBoningPockets = false;
		bool hasTightsSheerness = false;
		float tightsSheerness = 0.0f; // Dance tights are opaque
		bool hasTightsGloss = false;
		float tightsGloss = 0.16f;
		bool hasTightsBandHeightMm = false;
		float tightsBandHeightMm = 32.0f;
		bool hasTightsBandThicknessMm = false;
		float tightsBandThicknessMm = 2.0f;
		bool hasBodywearSheerness = false;
		float bodywearSheerness = 0.0f;
		bool hasBodywearGloss = false;
		float bodywearGloss = 0.16f;
		bool hasBodywearStyle = false;
		EBodywearStyle bodywearStyle = EBodywearStyle::VCutBriefs;
		bool hasBodywearVCutAngle = false;
		float bodywearVCutAngleDegrees = 30.0f;
		bool hasBodywearBriefHeight = false;
		float bodywearBriefHeight = 0.62f;
		bool hasBodywearBackCurve = false;
		float bodywearBackCurve = 0.25f;
		bool hasBodywearCupRadius = false;
		float bodywearCupRadius = 0.35f;
		bool hasBodywearMeshTop = false;
		ESwimsuitMeshTop bodywearMeshTop = ESwimsuitMeshTop::None;
		bool hasBodywearMeshTopSheerness = false;
		float bodywearMeshTopSheerness = 0.65f;
		bool hasBodywearMeshTopColour = false;
		RGBAb bodywearMeshTopColour{ 26, 26, 30, 255 };
		bool hasBodywearMeshCollarColour = false;
		RGBAb bodywearMeshCollarColour{ 26, 26, 30, 255 };
		bool hasBodywearMeshCollarSheerness = false;
		float bodywearMeshCollarSheerness = 0.0f;
		bool hasBodywearMeshCollarHeightMm = false;
		float bodywearMeshCollarHeightMm = 20.0f;
		bool hasBodywearLeotardSleeve = false;
		ELeotardSleeve bodywearLeotardSleeve = ELeotardSleeve::Sleeveless;
		bool hasBodywearMeshBodysuit = false;
		bool bodywearMeshBodysuit = false;
		bool hasBodywearMeshBodysuitSleeves = false;
		Apparel::EMeshBodysuitSleeves bodywearMeshBodysuitSleeves = Apparel::EMeshBodysuitSleeves::Sleeved;
		bool hasBodywearMeshBodysuitColour = false;
		RGBAb bodywearMeshBodysuitColour{ 26, 26, 30, 255 };
		bool hasBodywearMeshBodysuitSheerness = false;
		float bodywearMeshBodysuitSheerness = 0.0f;
		bool hasBodywearMeshBodysuitGloss = false;
		float bodywearMeshBodysuitGloss = 0.16f;
		float bodywearMeshBodysuitThicknessMm = 0.0f;
		bool hasBodywearLeotardNeckline = false;
		ELeotardNeckline bodywearLeotardNeckline = ELeotardNeckline::Scoop;
		bool hasBodywearExtrusionMm = false;
		float bodywearExtrusionMm = 0.0f;
		bool hasModelMorphWaistNipPercent = false;
		float modelMorphWaistNipPercent = 0.0f;
		bool hasModelMorphWaistAbove = false;
		float modelMorphWaistAbove = 0.14f;
		bool hasModelMorphWaistBelow = false;
		float modelMorphWaistBelow = 0.12f;
		bool hasModelMorphUpperLeg = false;
		float modelMorphUpperLeg = 0.0f;
		bool hasModelMorphLowerLeg = false;
		float modelMorphLowerLeg = 0.0f;
		bool hasModelMorphBulk = false;
		float modelMorphBulk = 1.0f;
		bool hasModelMorphTorsoLength = false;
		float modelMorphTorsoLength = 1.0f;
		bool hasModelMorphArmSize = false;
		float modelMorphArmSize = 1.0f;
		bool hasModelMorphHeadSize = false;
		float modelMorphHeadSize = 1.0f;
		bool hasModelMorphLegSize = false;
		float modelMorphLegSize = 1.0f;
		bool hasModelMorphTShape = false;
		float modelMorphTShape = 0.0f;
		bool hasArmour = false;
		ArmourSettings armour;
	};

	// ---- Combat effects: sparks where steel weapons meet, blood where a held weapon hits flesh, and bleeding cut lines. See animatrix.combat.effects.cpp ----

	// (Effects ...) of a weapons file: the combat effects. A file without it keeps these defaults
	struct CombatEffectsSettings
	{
		bool enabled = true;              // Draws the effects at all
		int32 sparkCount = 24;            // Sparks at a steel on steel contact of SparkFullImpulse or more
		float sparkFullImpulse = 6.0f;    // N*s. A weaker contact gives proportionally fewer sparks, at least a third of SparkCount
		float sparkSpeed = 1.8f;          // m/s. The fastest a spark leaves the contact, outwards and along the weapons
		float sparkLifetime = 0.2f;       // Seconds. The longest a spark lives, 0.2 to 0.6
		float sparkSize = 0.014f;         // Metres. The radius of a spark's sprite
		int32 bloodCount = 14;            // Drops of blood where an edged weapon hits flesh
		float bloodBluntShare = 0.35f;    // The share of BloodCount a blunt hit gives, such as a staff, a butt strike or a crosspiece jab
		float bloodSpeed = 1.6f;          // m/s. The fastest a drop leaves the wound
		float bloodLifetime = 0.55f;      // Seconds. The longest a drop flies before it dies
		float bloodSize = 0.009f;         // Metres. The radius of a drop's sprite
		float cutSpacing = 0.012f;        // Metres. The distance between the points of a cut line, 1 to 1.5 cm
		float cutLifetime = 20.0f;        // Seconds. How long the points of a cut stay on her
		float cutSize = 0.006f;           // Metres. The radius of a cut point's sprite
		float cutJitter = 0.003f;         // Metres. How far a cut point may wander from the line, across the surface
		float dripInterval = 2.5f;        // Seconds. The mean time between drips from one cut point. 0 for no drips
		float dripLifetime = 0.7f;        // Seconds. The longest a drip falls before it dies
		Vec3 bloodColour{ 0.30f, 0.015f, 0.02f }; // Linear RGB of blood and cut points
		Vec3 sparkColour{ 1.0f, 0.82f, 0.45f };   // Linear RGB of sparks, drawn additively so they glow
		float sparkBrightness = 1.0f;     // Multiplies the spark colour. 1 is the colour as given
		float bloodBrightness = 1.0f;     // Multiplies the blood colour, and the opacity of blood and cut points. 1 is as given
		int32 maxParticles = 1024;         // The most points live at once, 1024 to 65536. The buffer grows to this, and the newest replace the oldest
	};

	struct AnimatrixConfig
	{
		HString name;                // A title for the GUI
		HString dollFile;            // Ping path of a doll SEXML file, such as !animatrix/dolls/marysue.doll.sexml, that gives the doll, its bones and its section textures. Blank if the doll is given inline with (Doll ...) and (Section ...)
		DollSettings doll;           // The doll: from the doll file if there is one, else inline
		StageSettings stage;
		PlaybackSettings playback;
		DisplaySettings display;
		StageLighting lighting;
		Dolls::IK::WalkSettings walk; // Every parameter of the walk and the run. Those a file leaves out keep the defaults of WalkSettings
		HString weaponsFile;         // Ping path of the weapons file of the Weapons mode, (Animatrix (WeaponsFile "<ping path>")), or blank for none
		ClothingGlossSettings clothing; // The gloss of the clothing materials, from an optional (Clothing ...) directive. Save writes the gloss on show
		WeaponsSettings weapons;     // From the weapons file
		CombatEffectsSettings effects; // (Effects ...) of the weapons file: sparks, blood and cut lines
		HString mainHairstyle;       // Optional saved hairstyle filename (.hairstyle.sexml or .hairmodel) for Combat main fighter, blank = original hair
		HString opponentHairstyle;   // Optional saved hairstyle filename (.hairstyle.sexml or .hairmodel) for Combat opponent, blank = original hair
	};

	// ---- animatrix.config.cpp ----

	// Parses the text of a SEXML file into the config, which is first reset to its defaults. Throws with the file name and the position of the error (1 based): an unknown directive or attribute, a value of the wrong kind,
	// or a doll without the bones the walk needs. The doll is either inline, with (Doll ...) and (Section ...), or in a file named by (Animatrix (DollFile "<ping path>")), in which case ParseConfig sets only config.dollFile and
	// leaves config.doll for ResolveDollFile
	void ParseConfig(cstr name, cstr sexmlText, AnimatrixConfig& config);

	// Parses the text of a doll file, which holds one (Doll ...) and its (Section ...) and (SkinFold ...) directives and nothing else, into the doll settings
	void ParseDollFile(cstr name, cstr sexmlText, DollSettings& doll);

	// Loads the doll file of config.dollFile into config.doll. A blank pingOverride leaves config.dollFile as it is, and does nothing if that is blank too, the doll then being inline. Otherwise the override replaces the doll of the config, inline or not
	void ResolveDollFile(IO::IInstallation& installation, AnimatrixConfig& config, cstr pingOverride);

	// Loads and parses the file at the ping path, as ParseConfig does, and then loads the doll file, as ResolveDollFile does. On an error the config is left half filled, with its dollFile set if it got that far
	void LoadConfig(IO::IInstallation& installation, cstr pingPath, AnimatrixConfig& config, cstr dollPingOverride = nullptr);

	// Parses the text of a weapons file, which holds (Weapon ...), (Stance ...), (Guard ...), (Swing ... : (Key ...) ...) and (Arena ...) and nothing else. Throws with the position of an unknown directive or attribute,
	// a value of the wrong kind, or a guard or swing that names a weapon or guard the file does not have
	void ParseWeaponsFile(cstr name, cstr sexmlText, WeaponsSettings& weapons, CombatEffectsSettings* effects = nullptr);

	// Loads the weapons file of config.weaponsFile into config.weapons, or empties them if it is blank
	void ResolveWeaponsFile(IO::IInstallation& installation, AnimatrixConfig& config);

	// Writes the config as SEXML, every field, so that ParseConfig gives back exactly the same config
	void FormatConfig(const AnimatrixConfig& config, Strings::StringBuilder& sb);

	// Saves the config as SEXML at the system path
	void SaveConfig(crwstr sysPath, const AnimatrixConfig& config);

	// Saves the doll as a doll file at the system path, which ParseDollFile gives back
	void SaveDollFile(crwstr sysPath, const DollSettings& doll);

	// The parameters of the walk that the SEXML files hold, one for each field of IK::WalkSettings
	[[nodiscard]] int32 WalkParameterCount();
	[[nodiscard]] cstr WalkParameterName(int32 index);

	// The value of a parameter as a float: degrees for angles, 0 or 1 for flags. Throws if the index is out of range
	[[nodiscard]] float GetWalkParameter(const Dolls::IK::WalkSettings& walk, int32 index);
	void SetWalkParameter(Dolls::IK::WalkSettings& walk, int32 index, float value);
	[[nodiscard]] bool IsWalkParameterFlag(int32 index);

	// The first parameter that differs, by name, or nullptr if none does. Exact comparison
	[[nodiscard]] cstr FindWalkDifference(const Dolls::IK::WalkSettings& a, const Dolls::IK::WalkSettings& b);

	// Between the C++ settings of the walker and the settings of IDollHouse.SetWalkSettings and GetWalkSettings
	void ToWalkConfig(const Dolls::IK::WalkSettings& walk, Dolls::WalkConfig& config);
	void FromWalkConfig(const Dolls::WalkConfig& config, Dolls::IK::WalkSettings& walk);

	[[nodiscard]] cstr CameraModeName(ECameraMode mode);

	// ---- The weapon geometry, guards, swings and collision solver: Rococo::Dolls::Weapons, rococo.dolls.weapons.cpp ----

	using Dolls::Weapons::WeaponPose;
	using Dolls::Weapons::WeaponHoldAlong;
	using Dolls::Weapons::TryMakeWeaponPose;
	using Dolls::Weapons::WeaponPoseMatrix;
	using Dolls::Weapons::WeaponPointAt;
	using Dolls::Weapons::WeaponGripRadius;
	using Dolls::Weapons::IsNamedIn;
	using Dolls::Weapons::FindWeapon;

	// Moves the forward grip of a weapon with two grips back along it by slideMetres, but no nearer than 15 cm to the rear grip, as when a swing slides a staff forward through her hands.
	// This also moves its hold, see WeaponHoldAlong. The combat simulator and the playback of its logs both use it, so the weapon is drawn at the same place in her hands
	void SlideForwardGrip(Dolls::Weapons::WeaponSettings& weapon, float slideMetres);
	using Dolls::Weapons::FindGuard;
	using Dolls::Weapons::ResolveGuardStance;
	using Dolls::Weapons::TryGetGuardPose;
	using Dolls::Weapons::SwingSample;
	using Dolls::Weapons::SampleSwing;
	using Dolls::Weapons::SwingTotalSeconds;
	using Dolls::Weapons::EWeaponPart;
	using Dolls::Weapons::WeaponSegment;
	using Dolls::Weapons::GetWeaponSegments;
	using Dolls::Weapons::BodyCapsule;
	using Dolls::Weapons::WeaponContact;
	using Dolls::Weapons::WeaponSolveResult;
	using Dolls::Weapons::ResolveWeaponCollisions;
	using Dolls::Weapons::KeepWeaponGripsInFront;
	using Dolls::Weapons::WeaponLowestPoint;
	using Dolls::Weapons::SwingPhaseName;
	using Dolls::Weapons::BodyPartName;

	// The slider of the tuning. Throws if it is None or out of range
	[[nodiscard]] const WalkTuningSpec& GetWalkTuning(EWalkTuning tuning);

	// The index of the walk parameter of the tuning, for GetWalkParameter and SetWalkParameter. Throws if the tuning is out of range or names no walk parameter
	[[nodiscard]] int32 WalkTuningParameterIndex(EWalkTuning tuning);

	[[nodiscard]] float GetWalkTuningValue(const Dolls::IK::WalkSettings& walk, EWalkTuning tuning);

	// Sets the field of the tuning, clamped to the range of its slider, then brings into line the fields that IDollWalker.SetSettings requires to agree with it: the flight of the run is kept under half of its step less 0.025 s
	void SetWalkTuningValue(Dolls::IK::WalkSettings& walk, EWalkTuning tuning, float value);

	// True if the flags hold the group
	[[nodiscard]] bool HasBoneGroup(uint32 boneGroups, EBoneGroup group);

	// ---- animatrix.stage.cpp ----

	// What the stage did in the last frame, for the GUI and the self-tests
	struct StageTelemetry
	{
		bool hasDoll;           // The doll loaded and walks
		bool isPaused;
		float targetSpeed;      // Metres a second asked of the walk
		float actualSpeed;      // Metres a second the walk reports along its heading
		float timeScale;
		float simSeconds;       // Simulated seconds since the walk started
		float distance;         // Metres travelled along the track since the walk started, wraps included
		int32 steps;
		float cadence;          // Steps a minute, over the last few seconds of simulated time
		float runBlend;         // 0 walking to 1 running
		bool isAirborne;
		bool leftPlanted;
		bool rightPlanted;
		float leftFootHeight;   // The lower of heel and ball above the floor under the foot, metres
		float rightFootHeight;
		float hipHeight;        // The Pelvis bone of the doll section above the floor, metres, or 0 if the config names none
		float pelvisDrop;
		float pelvisAhead;      // The Pelvis bone ahead of the midpoint of her ankles along her heading, metres, negative behind: where her weight is over her feet. 0 with no doll
		int32 walkState;        // EWalkState
		int32 wraps;            // Times the doll was taken back to the start of the track
		ECameraMode camera;
		bool stepsEnabled;
		int32 texturedSections; // Doll sections given their colour texture
		int32 untexturedSections; // Doll sections whose colour texture was not found, such as without -assets
		int32 foldedSkinBones;  // Helper bones whose skin weights were folded into their ancestors, over all the (SkinFold ...) directives of the doll
		Degrees viewYaw;        // 0 to 360: how far the view is turned about her up axis, anticlockwise seen from above
		Degrees viewPitch;      // How far the view is tilted up from the camera's own elevation
		float viewZoom;         // The camera's distance as a multiple of the config's
		bool isSpinning;        // The turntable is turning her
		Degrees heading;        // The way she faces, degrees anticlockwise from +x seen from above
		float bodyTransparency; // 0 opaque to 1 invisible, as her body and the sub models that follow it are drawn
		bool showBones;         // The Show Bones setting
		bool showShirt;         // The tailored skinned shirt on the runner
		bool showTrousers;
		bool showTights;
		TightsSettings tights;      // The sheer tights on the runner
		bool showBodywear;
		BodywearSettings bodywear;  // Tight-fitting bodywear overlaying the body mesh
		DollMorphSettings modelMorph; // Live bind-pose waist nip and leg lengthening morph
		bool showSoles = false; // The shoe soles fitted to her feet
		ShoeSettings soles; // Thickness, toe rise, heel elevation and colour of the soles
		TrousersSettings trousers; // Length, fit, colour and weave of the trousers
		int32 trouserSkinLinkDebug = 0; // The skin link debug draw of the trousers: 0 off, 1 all links, 2 seams and suspect links
		int32 skinLinkDebug;    // The skin link debug draw of the runner's shirt: 0 off, 1 all links, 2 seams and suspect links
		bool isShirtDiag;       // The seam/pin/penetration diagnostic overlay on the runner's shirt
		ShirtSettings shirt; // Live tailored shirt fit and sleeve colour on the runner
		bool areBonesDrawn;     // The bones are in the scene: Show Bones is on, her body is see through and she has a skeleton
		int32 skeletonBones;    // Bones of the pose of her body
		int32 boneSegments;     // Bones drawn, each from its parent's joint to its own: the bones with a parent that is not a root, that are not helper bones folded by (SkinFold ...), and that are not too short to see
		int64 boneMeshBuilds;   // Times the bone mesh was built from the pose, once a frame while the bones are drawn
		EWalkTuning tuning;     // The tuning whose slider is active, whose bones are highlighted and whose guide is drawn, or None
		int32 highlightedSegments; // Bones drawn highlighted, of the boneSegments
		int32 guideTriangles;   // Triangles of the guide of the tuning. The guide is drawn while its slider is active, whether or not the bones are
		bool hasModelMetrics = false;   // Bind-pose body skin mesh, with the current model morph, was measured
		float modelHeightMetres = 0.0f; // Lowest to highest point of the body skin mesh in bind pose, with the current model morph, metres
		float modelWeightKg = 0.0f;     // Estimated mass of the body skin mesh, with the current model morph, at water density (1000 kg/m^3), kilograms
		int32 modelOpenBoundaryEdges = 0; // Unmatched directed boundary edges of the measured skin mesh after seam welding
		ArmourSettings armour;
	};

	// What the Character Customization page shows
	struct FacePageInfo
	{
		cstr makeover;          // The selected makeover, or (Default)
		int32 makeoverIndex;    // 0 for (Default), else 1 + its index among the makeovers
		int32 makeoverCount;    // Of the folder, excluding (Default)
		int32 editedVertices;   // Vertices of her face that differ from the doll file
		int32 undoDepth;
		bool isBound;           // She has a face to sculpt
	};

	// What a triangle of the bone mesh belongs to
	enum class EBoneMeshPart : int32
	{
		Bone = 0,             // A bone or joint ball, in its usual ivory and blue
		HighlightedBone = 1,  // A bone or joint ball that the active tuning moves, in amber
		Guide = 2             // The guide of the active tuning, in cyan
	};

	struct HairEditorSnapshot;

	ROCOCO_INTERFACE IStage
	{
		// Builds the track, its markers and steps, the lights, and loads, binds and starts the doll of the config. A doll that cannot be loaded is reported by DollError, and the stage runs without it
		virtual void Build(const AnimatrixConfig& config) = 0;

		// Puts the stage's own scene back: its lists of what is drawn, its lights and its camera, as another mode's scene replaced them. Its walk, pose and view are as they were left
		virtual void ActivateScene() = 0;

		// Whether the track's scene is the one on show. While it is not, the stage keeps its clothing settings but does not rebuild the scene list, which belongs to the mode on show
		virtual void SetSceneListed(bool isListed) = 0;

		// Applies a new config live: the walk settings at once, the stage and doll rebuilt only if they changed. Returns true if the doll had to be rebuilt
		virtual bool Apply(const AnimatrixConfig& config) = 0;

		// Advances the simulation by real seconds dt, in whole fixed steps scaled by the time scale, and moves the camera
		virtual void Update(Seconds dt) = 0;

		// Advances exactly one fixed step, as single stepping while paused does
		virtual void SingleStep() = 0;

		virtual void SetPaused(bool isPaused) = 0;
		[[nodiscard]] virtual bool IsPaused() const = 0;

		virtual void SetTimeScale(float scale) = 0;   // Clamped to 0.05 to 2
		[[nodiscard]] virtual float TimeScale() const = 0;

		virtual void SetTargetSpeed(float metresPerSecond) = 0; // Clamped to 0 to 6
		[[nodiscard]] virtual float TargetSpeed() const = 0;

		virtual void RestartWalk() = 0;               // Back to the start of the track, standing, then away at the target speed
		virtual void TurnAround() = 0;                // Reverses the direction of travel
		virtual void SetStepsEnabled(bool enabled) = 0;
		virtual void SetCameraMode(ECameraMode mode) = 0;

		// The see through body: 0 opaque to 1 invisible, clamped. The bones show inside her when Show Bones is on and the body is at all see through
		virtual void SetBodyTransparency(float transparency) = 0;
		[[nodiscard]] virtual float BodyTransparency() const = 0;
		virtual void SetShowBones(bool isShown) = 0;
		virtual void SetShowShirt(bool isShown) = 0;
		// The tailored skinned trousers on the runner
		virtual void SetShowTrousers(bool isShown) = 0;
		// Length, fit, colour and weave of the trousers. Changing length or fit re-drafts them (and turns them on); colour and weave alone update the mesh
		virtual void SetTrousersSettings(const TrousersSettings& settings, bool showIfOff = true) = 0;
		virtual void SetShowTights(bool isShown) = 0;
		virtual void SetTightsSettings(const TightsSettings& settings, bool showIfOff = true) = 0;
		virtual void SetShowBodywear(bool isShown) = 0;
		virtual void SetBodywearSettings(const BodywearSettings& settings, bool showIfOff = true) = 0;
		// The skin link debug draw of the trousers: 0 off, 1 all links, 2 seams and suspect links
		virtual void SetTrouserSkinLinkDebug(int32 mode) = 0;
		// The shoe soles fitted to her feet: shown or hidden. Wearing them raises the doll by the height of the soles
		virtual void SetShowSoles(bool isShown) = 0;
		// Thickness, toe rise, heel elevation and colour of the soles. Changing the shape rebuilds them from her feet
		virtual void SetSolesSettings(const ShoeSettings& settings) = 0;
		// The skin link debug draw of the shirt, 0 off, 1 all links, 2 seams and suspect links. Turns the shirt on if it is off
		virtual void SetSkinLinkDebug(int32 mode) = 0;
		// Seam, pin and penetration/inverted-triangle debug overlay on the runner's shirt (off by default, zero cost when off)
		virtual void SetShirtDiagOverlay(bool isOn) = 0;
		// Dumps the posed body collider, skinned shirt mesh and SEXML diagnostic report (animatrix.cloth.dump.sexml). Returns true on success
		virtual bool DumpShirtSnapshot(OUT char* outPath, size_t outPathCapacity, OUT char* outError, size_t outErrorCapacity) const = 0;
		// Live tailored shirt fit and sleeve colour on the runner. Changing geometry re-drapes the shirt (and turns it on); changing sleeve colour alone updates immediately
		virtual void SetShirtSettings(const ShirtSettings& settings, bool showIfOff = true) = 0;
		virtual void SetShirtSleeveColour(EGarmentColour colour) = 0;
		virtual void SetPaintedTriangles(Apparel::EGarmentPaintTarget target, const Apparel::TriangleColourOverride* overrides, int32 count) = 0;

		// The bone mesh as last built, in world space, for the self-tests: zero triangles when neither the bones nor a guide are drawn
		[[nodiscard]] virtual int32 BoneMeshTriangleCount() const = 0;
		[[nodiscard]] virtual bool TryGetBoneMeshTriangle(int32 index, Vec3& a, Vec3& b, Vec3& c) const = 0;
		[[nodiscard]] virtual EBoneMeshPart BoneMeshTrianglePart(int32 index) const = 0; // Bone if the index is out of range

		// Highlights the bones the tuning moves and draws its guide, or with None, neither. The bone mesh is rebuilt at once, paused or not
		virtual void SetTuningHighlight(EWalkTuning tuning) = 0;

		// Gives the walk settings to the doll live, mid stride, keeping them for the config the stage shows. False, with the reason, if the walker refuses them, and then nothing changes
		[[nodiscard]] virtual bool TrySetWalkSettings(const Dolls::IK::WalkSettings& walk, HString& error) = 0;

		// Turning the view about the up axis through her, so that she turns as seen, whatever camera. Only the camera and the lights move: the walk, its feet and the track are untouched, so she can be turned
		// while she runs or while paused. The yaw is anticlockwise seen from above, kept in 0 to 360 so that she can be turned all the way round
		virtual void SetViewYaw(Degrees yaw) = 0;
		virtual void RotateViewBy(Degrees turn) = 0;
		[[nodiscard]] virtual Degrees ViewYaw() const = 0;

		// The turntable: turns her at a steady rate in real time, even while paused
		virtual void SetViewSpin(bool isSpinning) = 0;
		[[nodiscard]] virtual bool IsViewSpinning() const = 0;

		// Back to the config's yaw (Stage Yaw, 0 unless the file says), no tilt and the config's distance
		virtual void ResetView() = 0;

		// A mouse drag by pixels: across turns her about the up axis, up and down tilts the view. The wheel zooms
		virtual void DragView(int32 dx, int32 dy) = 0;
		virtual void ZoomBy(int32 clicks) = 0;

		virtual void SetModelMorph(const DollMorphSettings& morph) = 0;
		virtual void SetArmourSettings(const ArmourSettings& settings) = 0;
		virtual void GetTelemetry(StageTelemetry& telemetry) const = 0;

		// The last error loading or setting up the doll, or else the sky box, or blank
		[[nodiscard]] virtual cstr DollError() const = 0;

		// The walk settings the doll house holds for the doll now (IDollHouse.GetWalkSettings). Returns false if there is no doll
		[[nodiscard]] virtual bool TryGetLiveWalkSettings(Dolls::IK::WalkSettings& walk) const = 0;

		// The camera's position and the point it looks at, world space
		virtual void GetCameraPose(Vec3& eye, Vec3& target) const = 0;
		// The vertical field of view of the camera
		[[nodiscard]] virtual Degrees CameraFov() const = 0;
		// The face view of Character Customization. On: the walk stops and she stands at the start of the track, facing along the track, in her bind pose, and the camera looks at the point modelFocus of her model space
		// from the distance in front of her. The drag turns and tilts the view about that point and the wheel zooms. Off: the walk starts again from the start, as RestartWalk, and the camera follows her as before
		virtual void SetFaceView(bool isOn, cr_vec3 modelFocus, float distance) = 0;
		[[nodiscard]] virtual bool IsFaceView() const = 0;
		// Her model matrix while the face view is on, model to world. False if the face view is off or there is no doll
		[[nodiscard]] virtual bool TryGetFaceViewModelMatrix(Matrix4x4& model) const = 0;
		// The skinning of her face as the GPU draws it now: boneSkinMatrices[b] is the skinning matrix of bone b of her face (ISkeletonPose::GetSkinMatrix), and foldTargets[b] the bone that bone b's weights are folded into.
		// boneCount bones are written if both arrays hold at least that many. False if there is no doll or an array is too small
		[[nodiscard]] virtual bool TryGetFaceSkinning(Matrix4x4* boneSkinMatrices, int32* foldTargets, int32 capacity, int32& boneCount) const = 0;
		// The name of the skinned renderer mesh of a sub model of the doll, the body or a appendage, as the doll house names it. False if the doll has no such sub model
		[[nodiscard]] virtual bool TryGetSubModelMeshName(cstr subModel, HString& meshName) const = 0;
		// The live skeleton pose of the locomotion doll body, or nullptr if none
		[[nodiscard]] virtual const Dolls::Skinning::ISkeletonPose* GetBodyPose() const = 0;
		// Puts the hair editor's current hair on the locomotion doll. None leaves the hair as it is. Original restores the doll's own hair
		virtual void ApplyHairEditorSnapshot(const HairEditorSnapshot& snapshot) = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IStage* CreateStage(Platform& platform);

	// ---- animatrix.weapons.stage.cpp ----

	// A slow-motion speech bubble shown above a fighter on the Weapons stage when their AI intention changes
	struct CombatIntentionBubble
	{
		bool isVisible = false;
		Vec3 worldAnchor{ 0, 0, 0 }; // World position above the fighter's head, metres
		cstr fighterName = "";       // e.g. "Fighter 1" or "Fighter 2"
		cstr intention = "";         // What the fighter is attempting to do
		float flash = 0.0f;          // 1 right after an intention change, fading to 0 in real time
	};

	// What the Weapons mode shows, for the panel and the self-tests. The names are valid until the stage is built again
	// Live snapshot of FighterSense and FighterDecision logged at AdvanceFighter
	struct FighterSenseLog
	{
		Dolls::Weapons::FighterSense sense;
		Dolls::Weapons::FighterDecision decision;
		char attackResult[32] = { 0 }; // Result of TryStartAttack, or why it was not called
		uint64 updates = 0; // Incremented each time the logger point is reached
	};

	// Live attack, footwork and exchange state of one fighter, updated every frame from telemetry
	struct FighterAttackStateLog
	{
		bool isAttacking = false;
		bool isAttackLaunched = false;
		bool isSwinging = false;
		bool isWithdrawing = false;
		bool isFootworkBusy = false;
		bool isCharging = false;
		bool isBraking = false;
		bool hasExchange = false;
		Dolls::Combat::EExchangePhase exchangePhase = Dolls::Combat::EExchangePhase::Waiting;
		bool mayStartAttack = false;
		bool isExchangeAttackUnderWay = false;
	};

	enum class ECombatRulesMode : int32
	{
		Sport = 0,
		Combat = 1
	};

	struct WeaponTelemetry
	{
		bool hasDoll;
		cstr error;            // Why the mode cannot show, or blank
		cstr mainHairstyle;    // Selected hairstyle filename for main fighter, or blank for original
		cstr opponentHairstyle; // Selected hairstyle filename for opponent, or blank for original
		cstr weapon;           // Blank if none
		cstr guard;
		cstr swing;
		int32 weaponIndex;     // Of the weapons file, or -1
		int32 weaponCount;
		int32 guardChoice;     // Among the guards of the weapon, or -1
		int32 guardChoices;
		int32 swingChoice;     // Among the swings of the weapon, or -1
		int32 swingChoices;
		bool isSwinging;
		ESwingPhase phase;
		float swingSeconds;
		float swingSpeed;      // 0.1 to 2, the rate of the swing's clock
		bool showVolumes;
		bool showShirt;
		int32 contacts;        // The solver's contacts this frame
		float firstDepth;      // How deep the weapon was in the floor or her body before the solver, metres
		float residualDepth;   // And after it
		float lowestPoint;     // The lowest point of the weapon above the floor, metres
		float gripGap;         // The furthest a gripping hand's grip point is from its grip on the weapon, metres, after the IK
		int32 grips;           // Hands on the weapon
		bool isAI;             // The AI mode is on
		bool isPhysics;        // The arms and weapon are driven by physics
		EFootworkSet footwork;
		EFighterMove move;     // The move under way
		float travel;          // Metres from the middle of the floor
		float weaponLag;       // How far the weapon's hold is from its intention, metres
		Degrees counterTurn;   // The turn of her hips against the swing
		float balanceShift;    // How far her pelvis has shifted to keep her centre of mass over her feet, metres
		int32 substeps;        // Of the physics this frame
		bool isMuscleLimited;  // A muscle hit its force or torque limit this frame
		bool hasDummy;         // She has a target: the attack dummy, or the opponent
		ESparringMode dummyMode;  // What she fights
		float dummyDistance;   // From the middle of the floor to its post, metres
		bool isDummyMoving;    // It bobs and turns
		cstr attackSpot;       // The spot the AI attacks, or blank
		cstr gazeSpot;         // The spot her eyes are on, or blank
		int32 gazePicks;       // The spots her eyes have picked since the mode started
		Dolls::Combat::EAttackEntry entry;     // The entry of the attack under way, or chosen
		Dolls::Combat::EApproachPhase approach; // Where the closing of the distance is
		bool isAttacking;      // An AI attack is under way, from its choice to its recovery
		float targetDistance;  // Along her facing from her to the spot attacked, or the dummy's chest, metres
		float chargeSpeed;     // Her body's speed forward, metres a second
		float aggression = 0.5f; // 0 cautious to 1 aggressive: how long she waits between attack sequences
		Dolls::Combat::EExchangePhase exchange = Dolls::Combat::EExchangePhase::Waiting; // Where the AI's exchange is
		float waitRemaining = 0;   // Of the wait before the next sequence, seconds
		int32 attacksInSequence = 0; // Started in this sequence
		int32 sequenceLength = 0;    // The attacks this sequence has
		Dolls::Combat::CombatScore score;          // Her hits, parries, failed parries and ripostes since the scene was made
		Dolls::Combat::CombatScore opponentScore;  // The opponent's, in the Opponent mode
		bool hasOpponent = false;
		bool isGuardActive = false;  // She holds a guard and has settled into it, so she can parry
		Dolls::Combat::EDefencePhase defence = Dolls::Combat::EDefencePhase::Open;
		cstr lastEvent = "";         // The last parry or hit, such as "hit Chest", or blank
		cstr opponentWeapon = "";    // The opponent's weapon in the Opponent mode, or blank
		int32 opponentWeaponIndex = -1; // Of the weapons file, or -1
		bool isDead = false;         // She was killed, and lies as a ragdoll
		bool hasRagdoll = false;     // The doll file gives the bones of her ragdoll, so Kill can work
		bool isRagdollAsleep = false; // Her ragdoll has come to rest
		bool isFreeCamera = false;    // The free camera is on, rather than the combat camera that frames the fighters
		int32 fpView = 0;             // The combat view: 0 free look, 1 first person from the main fighter, 2 from the opponent or the dummy
		float timeScale = 1.0f;                   // 0 paused to 1 normal speed, Weapons combat debugger
		float intentionInterval = 0.10f;          // Fighter 1 minimum simulation time between AI intention changes, seconds
		float opponentIntentionInterval = 0.10f;  // Fighter 2 minimum simulation time between AI intention changes, seconds
		FighterSenseLog fighterSense;             // Fighter 1 live FighterSense log from AdvanceFighter
		FighterSenseLog opponentSense;            // Fighter 2 live FighterSense log from AdvanceFighter
		FighterAttackStateLog fighterState;       // Fighter 1 live attack, footwork and exchange state
		FighterAttackStateLog opponentState;      // Fighter 2 live attack, footwork and exchange state
		bool isKeyframeMode = false;              // Combat Keyframes inspection mode: animation paused, discrete stepping
		int32 keyframeIndex = -1;                 // 0-based index of the shown attack keyframe, or -1
		int32 keyframeCount = 0;                  // Number of discrete keyframes for the selected combat attack
		cstr keyframeLabel = "";                  // Short label/phase of the shown keyframe
		bool isPoseVariationOn = false;           // Pose variation: small random turns of the limb segments on top of the combat pose
		float poseVariationRangeDeg = 2.0f;       // 1 to 4 degrees, the largest random turn
		float poseVariationPeriod = 0.25f;        // 0.1 to 0.4 s, how long each random orientation lasts in guard
		ECombatRulesMode combatRules = ECombatRulesMode::Sport;
		float hitRagdollDuration = 0.100f;        // 0 to 2 s, Combat mode ragdoll duration on hit
		float defenceReactionSeconds = 0.033f;    // 0 to 0.25 s, human reflex reaction time from guard before reactive parry/evade
		bool isHitRagdoll = false;                // Fighter 1 is currently in Combat-mode hit ragdoll
		bool isRecording = false;
		int32 recordBufferMB = 16;
		CombatEffectsSettings effects; // Sparks, blood and cut lines, as the FX section of the left panel shows them
		int32 recordedFrames = 0;
		uint64 totalRecordedFrames = 0;
		float recordedSeconds = 0.0f;
		uint64 recordBytesUsed = 0;
		uint64 recordBytesCapacity = 0;
	};

	// The scene of the Weapons mode, its own and apart from the track's IStage: its own doll entities, posed by its own rig, its floor, its weapon, camera and lights. Nothing of the walk runs in it,
	// and while it shows the track's stage is not advanced, so each keeps its state while the other shows
	ROCOCO_INTERFACE IWeaponStage
	{
		// Takes the config. Nothing is made until Activate. Errors go to the telemetry
		virtual void Build(const AnimatrixConfig& config) = 0;
		// Makes its own bodies of the doll, its floor and weapon, puts its scene, lights and camera in place, and starts her in the fighting stance of the guard, the swing stopped.
		// The doll's model must already be loaded and set up by the track's stage
		virtual void Activate() = 0;
		// Frees its bodies, so the doll's skin may be folded again by the track's stage, which binds no body of its own while another is bound
		virtual void Deactivate() = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void Update(Seconds dt) = 0;

		// Her weapon. In the Opponent mode the opponent keeps its own
		virtual void CycleWeapon(int32 delta) = 0;
		// The Opponent mode: the opponent's weapon, apart from hers
		virtual void CycleOpponentWeapon(int32 delta) = 0;
		// Kills her, the stage's own fighter, in any mode: her doll goes limp as a ragdoll and drops its weapon, and the opponent stops attacking. Pressed again, she comes back to life in her guard
		virtual void ToggleKill() = 0;
		virtual void CycleGuard(int32 delta) = 0;
		virtual void CycleSwing(int32 delta) = 0;
		virtual void PlaySwing() = 0;
		// Discrete attack keyframe inspection mode: pauses combat animation and steps through the selected attack's keyframes without interpolation
		virtual void SetKeyframeMode(bool isOn) = 0;
		virtual void CycleKeyframe(int32 delta) = 0;
		// The live skeleton pose of the main combat fighter body, or nullptr if none
		[[nodiscard]] virtual const Dolls::Skinning::ISkeletonPose* GetBodyPose() const = 0;
		// Applies a saved hairstyle (.hairstyle.sexml or .hairmodel) to fighter 0 (main) or 1 (opponent); blank restores original hair
		virtual void SetFighterHairstyle(int32 fighterIndex, cstr fileName) = 0;
		// Puts the hair editor's current hair on the main fighter. None leaves her hair as it is. Original restores her own hair. The opponent is not changed
		virtual void ApplyHairEditorSnapshot(const HairEditorSnapshot& snapshot) = 0;
		[[nodiscard]] virtual cstr FighterHairstyle(int32 fighterIndex) const = 0;
		virtual void SetSwingSpeed(float speed) = 0;
		virtual void SetPoseVariation(bool isOn) = 0;
		virtual void SetPoseVariationRange(float degrees) = 0;
		virtual void SetPoseVariationPeriod(float seconds) = 0;
		virtual void SetShowVolumes(bool isShown) = 0;
		virtual void SetShowShirt(bool isShown) = 0;
		// The tailored shirt's fit and sleeve colour, as on the runner. Changing the fit re-drafts and re-skins the shirt (and turns it on); changing the sleeve colour alone recolours it
		virtual void SetShirtSettings(const ShirtSettings& settings, bool showIfOff = true) = 0;
		virtual void SetPaintedTriangles(Apparel::EGarmentPaintTarget target, const Apparel::TriangleColourOverride* overrides, int32 count) = 0;
		// The tailored skinned trousers, as on the runner. Changing length or fit re-drafts them (and turns them on); colour and weave alone update the mesh
		virtual void SetShowTrousers(bool isShown) = 0;
		virtual void SetTrousersSettings(const TrousersSettings& settings, bool showIfOff = true) = 0;
		virtual void SetShowTights(bool isShown) = 0;
		virtual void SetTightsSettings(const TightsSettings& settings, bool showIfOff = true) = 0;
		virtual void SetShowBodywear(bool isShown) = 0;
		virtual void SetBodywearSettings(const BodywearSettings& settings, bool showIfOff = true) = 0;
		// The skin link debug draw of the trousers: 0 off, 1 all links, 2 seams and suspect links
		virtual void SetTrouserSkinLinkDebug(int32 mode) = 0;
		// The shoe soles fitted to her feet: shown or hidden. Wearing them raises the doll by the height of the soles
		virtual void SetShowSoles(bool isShown) = 0;
		// Thickness, toe rise, heel elevation and colour of the soles. Changing the shape rebuilds them from her feet
		virtual void SetSolesSettings(const ShoeSettings& settings) = 0;
		virtual void SetArmourSettings(const ArmourSettings& settings) = 0;
		// The AI mode: she moves her feet like a boxer, bobs and weaves, and picks guards and swings herself, her arms and weapon driven by physics
		virtual void SetAIMode(bool isOn) = 0;
		// The attack dummy: its distance from the middle of the floor, metres, clamped to its settings, and whether it bobs and turns
		virtual void SetDummyDistance(float metres) = 0;
		virtual void SetDummyMoving(bool isMoving) = 0;
		// What she fights: nothing, the dummy, or an opponent, a second doll at the dummy's distance that fights her as she fights it. Opponent turns her AI on, so they fight at once
		virtual void SetDummyMode(ESparringMode mode) = 0;
		// The aggression of the AI's exchanges, 0 cautious to 1 aggressive, clamped
		virtual void SetAggression(float value) = 0;
		// Combat debugger: scales simulation dt from 0 (paused) to 1 (normal speed). Below 0.2, intention speech bubbles are returned
		virtual void SetTimeScale(float scale) = 0;
		// Combat debugger: per-fighter minimum simulation time between AI intention changes, clamped to 0.03..0.30 seconds
		virtual void SetIntentionInterval(bool forOpponent, float seconds) = 0;
		// Sport mode stops vulnerable-area hits dead without penetration (with a 200 ms counterattack window for an already-in-progress strike);
		// Combat mode allows penetration, imparts swing-power impulse + equal-and-opposite weapon recoil, and enters hit ragdoll before returning to guard
		virtual void SetCombatRulesMode(ECombatRulesMode mode) = 0;
		// Combat mode hit ragdoll duration in seconds, clamped to 0..2
		virtual void SetHitRagdollDuration(float seconds) = 0;
		// Reactive defence reflex time from guard in seconds, clamped to 0..0.25 (default 0.033)
		virtual void SetDefenceReactionSeconds(float seconds) = 0;
		// Returns visible slow-motion intention speech bubbles (0 when time scale >= 0.2)
		[[nodiscard]] virtual int32 GetIntentionBubbles(CombatIntentionBubble* outBubbles, int32 capacity) const = 0;

		virtual void DragView(int32 dx, int32 dy) = 0;
		virtual void ZoomBy(int32 clicks) = 0;
		virtual void RotateViewBy(Degrees turn) = 0;
		virtual void ResetView() = 0;

		// The free camera. On: it starts exactly where the combat camera is and looking the same way, then stays where it is put: W A S D move it forward, left, back and right along
		// its view levelled to the floor, Up and Down arrows raise and lower it, and the drag and the turn keys look about it. The combat camera goes on following the fighters unseen,
		// so Off returns to it. R puts the free camera back where the combat camera is, looking the same way
		virtual void SetFreeCamera(bool isFree) = 0;
		virtual void SetFirstPersonView(int32 view) = 0; // 0 free look, 1 first person from the main fighter, 2 from the opponent or the dummy
		[[nodiscard]] virtual int32 FirstPersonView() const = 0;
		[[nodiscard]] virtual bool IsFreeCamera() const = 0;
		// Moves the free camera by its own axes: forward along its levelled view, right along its right and up along the world's up, each -1 to 1, at the given speed in metres a second, for real seconds
		virtual void MoveFreeCamera(float forward, float right, float up, float metresPerSecond, float realSeconds) = 0;

		virtual void OnDollMorphed() = 0;
		// The Opponent mode: gives the morph settings to one fighter, hers (toOpponent false) or the opponent's (true), which then keeps them while the Opponent mode lasts.
		// Both fighters start unmorphed when the Opponent mode is entered. Does nothing outside the Opponent mode
		virtual bool CheckMissingBonePalette(OUT char* warning, size_t capacity) const = 0;
		// Applies a morph to one fighter in the combat mode: in the Opponent mode to that fighter alone, otherwise to the shared model. name is the saved morph it came from, or empty
		virtual void ApplyFighterMorph(int32 fighterIndex, const DollMorphSettings& morph, cstr name) = 0;
		virtual void SetRecordBufferMB(int32 megabytes) = 0;
		virtual void SetCombatEffects(const CombatEffectsSettings& effects) = 0; // Live FX settings of the host. Not saved: the weapons file gives them again when it reloads
		[[nodiscard]] virtual CombatEffectsSettings CombatEffects() const = 0;
		virtual bool ToggleRecording(OUT char* outStatus, size_t outStatusCapacity) = 0;
		[[nodiscard]] virtual bool IsRecording() const = 0; // True while the combat recorder is logging
		virtual bool SnapshotRecording(OUT char* outSavedFileName, size_t outFileNameCapacity, OUT char* outStatus, size_t outStatusCapacity) = 0;
		virtual void GetTelemetry(WeaponTelemetry& telemetry) const = 0;

		// The clothing and armour of one combat fighter, 0 the main combatant and 1 the opposition, in the clothing fields of a StageTelemetry
		virtual void GetFighterApparel(int32 fighter, StageTelemetry& apparel) const = 0;

		// While on, the apparel setters below change the opposition's costume instead of the main combatant's
		virtual void SetApparelToOpponent(bool toOpponent) = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IWeaponStage* CreateWeaponStage(Platform& platform);

	// ---- animatrix.analysis.stage.cpp ----

	struct AnalysisFighterTelemetry
	{
		bool isPresent = false;
		char weaponName[64] = { 0 };
		char guardName[64] = { 0 };
		char swingName[64] = { 0 };
		char attackSpot[32] = { 0 };
		char gazeSpot[32] = { 0 };
		char attackResult[48] = { 0 };
		char lastEvent[48] = { 0 };
		char intention[64] = { 0 };
		char moveName[32] = { 0 };
		char aiSummary[160] = { 0 };
		char stateSummary[160] = { 0 };
		char equipSummary[160] = { 0 };
		int32 scoreHits = 0;
		int32 scoreParries = 0;
		int32 scoreHitsTaken = 0;
	};

	struct AnalysisTelemetry
	{
		bool isLoaded = false;
		bool isPlaying = false;
		bool isLooping = false;
		int32 frameCount = 0;
		int32 currentPos = 0;         // 0 .. frameCount-1
		uint64 currentFrameIndex = 0; // Original recorded frame index
		uint64 firstFrameIndex = 0;
		uint64 lastFrameIndex = 0;
		float currentTime = 0.0f;
		float totalDuration = 0.0f;
		float playbackSpeed = 1.0f;   // 0.05 .. 2.0
		int32 loopStartPos = 0;       // 0 .. frameCount-1
		int32 loopEndPos = 0;         // 0 .. frameCount-1
		uint64 loopStartFrameIndex = 0;
		uint64 loopEndFrameIndex = 0;
		char loadedFileName[160] = { 0 };
		char status[256] = { 0 };
		AnalysisFighterTelemetry fighters[2];
	};

	ROCOCO_INTERFACE IAnalysisStage
	{
		virtual void Build(const AnimatrixConfig& config) = 0;
		virtual void Activate() = 0;
		virtual void Deactivate() = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void Update(Seconds dt) = 0;

		virtual bool LoadLog(cstr fileName, OUT char* outStatus, size_t outStatusCapacity) = 0;
		virtual bool SaveLoopClip(OUT char* outSavedFileName, size_t outFileNameCapacity, OUT char* outStatus, size_t outStatusCapacity) = 0;
		virtual void TogglePlayPause() = 0;
		virtual void StepFrame(int32 delta) = 0;
		virtual void SetScrubPos(int32 pos) = 0;
		virtual void SetPlaybackSpeed(float speed) = 0;
		virtual void SetLooping(bool isLooping) = 0;
		virtual void SetLoopStartPos(int32 pos) = 0;
		virtual void SetLoopEndPos(int32 pos) = 0;

		virtual void DragView(int32 dx, int32 dy) = 0;
		virtual void ZoomBy(int32 clicks) = 0;
		virtual void RotateViewBy(Degrees turn) = 0;
		virtual void ResetView() = 0;
		virtual void MoveFreeCamera(float forward, float right, float up, float metresPerSecond, float realSeconds) = 0;

		virtual void GetTelemetry(OUT AnalysisTelemetry& telemetry) const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IAnalysisStage* CreateAnalysisStage(Platform& platform);

	// ---- animatrix.cloth.stage.cpp ----

	// What the Cloth mode shows, for the panel and the performance overlay. The names are valid until the stage is built again
	struct ClothTelemetry
	{
		bool isActive = false;
		bool isTextured = false;       // The cloth material was found; else it is a flat canvas colour
		cstr material = "";            // The ping path of the cloth's material file, or why it is flat
		int32 particles = 0;
		int32 links = 0;               // Structural, shear and bend
		int32 triangles = 0;           // Drawn, both faces
		int32 substeps = 0;            // Of the physics this frame
		float windSpeed = 0;           // The steady wind, metres a second
		Degrees windYaw{ 0 };          // The way it blows, anticlockwise from +x seen from above
		float gustiness = 0;           // 0 steady to 1 squally
		float bendStiffness = 0;       // 0 limp to 1 stiff
		float damping = 0;             // Per second
		float gustNow = 0;             // The wind at the middle of the cloth now, metres a second
		float maxSpeed = 0;            // Of its fastest particle, metres a second
		float clothGloss = 0.05f;      // The gloss of the hanging cloth
		float maxStretch = 0;          // Of its most stretched structural link, a fraction over its rest length
		float kineticEnergy = 0;       // Joules
		float simulationMs = 0;        // The CPU time of the physics this frame
		float meshMs = 0;              // The CPU time of the normals and the vertex update this frame
		bool isWindOn = true;
		bool isDollShown = false;     // The doll of the config stands beside the gallows
		bool isShirtOn = false;       // She wears the shirt tailored to her
		bool isWireframe = false;     // The cloths are drawn as their edges only
		bool isDiagOverlay = false;   // Seam, pin and penetration/inverted-triangle debug overlay on the shirt
		bool isShirtWindOn = false;   // The shirt is blown by the wind too: off, it only drapes, and its wind costs nothing
		bool hasShirt = false;        // The shirt is drafted, simulated and shown
		cstr doll = "";               // The doll, or why there is none
		cstr shirt = "";              // The shirt, or why there is none
		int32 skinLinkDebug = 0;       // The skin link debug draw of her shirt: 0 off, 1 all links, 2 seams and suspect links
		int32 shirtParticles = 0;
		int32 shirtLinks = 0;
		int32 shirtTriangles = 0;     // Drawn
		float shirtMaxStretch = 0;
		float shirtSimulationMs = 0;  // The CPU time of the shirt's physics this frame
		float shirtMeshMs = 0;        // And of its normals and vertex update
	};

	// The scene of the Cloth mode, its own and apart from the other modes': a gallows, a pole and a beam without a rope, over a floor, and a square cloth anchored along the top of the beam,
	// blown by a gusting wind. The physics is the cloth of Maths::Physics: links, the air on its triangles, and capsules for the pole and beam, which it wraps round and rests on
	ROCOCO_INTERFACE IClothStage
	{
		// Takes the lighting and the field of view of the config. Nothing is made until Activate
		virtual void Build(const AnimatrixConfig& config) = 0;
		// Makes its meshes and bodies, puts its scene, lights and camera in place and hangs the cloth afresh
		virtual void Activate() = 0;
		virtual void Deactivate() = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void Update(Seconds dt) = 0;

		// Hangs the cloth still from the beam again
		virtual void ResetCloth() = 0;
		virtual void SetWindOn(bool isOn) = 0;
		virtual void SetWindSpeed(float metresPerSecond) = 0;
		virtual void SetWindYaw(Degrees yaw) = 0;
		virtual void SetGustiness(float value) = 0;
		virtual void SetBendStiffness(float value) = 0;
		virtual void SetDamping(float perSecond) = 0;

		// The doll of the config beside the gallows, in her bind pose
		virtual void SetDollShown(bool isShown) = 0;
		// The T-shirt that rococo.tailor drafts to her body capsules, put on afresh and draped by the cloth physics. Shows the doll
		virtual void SetShirtOn(bool isOn) = 0;
		// The cloths, and only they, drawn as the edges of their triangles
		virtual void SetWireframe(bool isOn) = 0;
		// Seam, pin and penetration/inverted-triangle debug overlay on the shirt (off by default, zero cost when off)
		virtual void SetDiagOverlay(bool isOn) = 0;
		// Dumps the body collider, settled shirt mesh and SEXML diagnostic report (animatrix.cloth.dump.sexml). Returns true on success
		virtual bool DumpShirtSnapshot(OUT char* outPath, size_t outPathCapacity, OUT char* outError, size_t outErrorCapacity) const = 0;
		// The wind on the shirt, only while the wind is on: off by default, so the shirt drapes and costs nothing for the wind
		virtual void SetShirtWindOn(bool isOn) = 0;
		// The skin link debug draw of her shirt in her bind pose: 0 off, 1 all links, 2 seams and suspect links. Turns the shirt on if it was off
		virtual void SetSkinLinkDebug(int32 mode) = 0;
		// The tailored shirt's fit and sleeve colour, as on the runner. Changing the fit drafts and drapes the shirt afresh (and turns it on); changing the sleeve colour alone recolours it
		virtual void SetShirtSettings(const ShirtSettings& settings, bool showIfOff = true) = 0;
		virtual void SetPaintedTriangles(Apparel::EGarmentPaintTarget target, const Apparel::TriangleColourOverride* overrides, int32 count) = 0;
		// The tailored skinned trousers, as on the runner. Changing length or fit re-drafts them (and turns them on); colour and weave alone update the mesh
		virtual void SetShowTrousers(bool isShown) = 0;
		virtual void SetTrousersSettings(const TrousersSettings& settings, bool showIfOff = true) = 0;
		virtual void SetShowTights(bool isShown) = 0;
		virtual void SetTightsSettings(const TightsSettings& settings, bool showIfOff = true) = 0;
		virtual void SetShowBodywear(bool isShown) = 0;
		virtual void SetBodywearSettings(const BodywearSettings& settings, bool showIfOff = true) = 0;
		// The skin link debug draw of the trousers: 0 off, 1 all links, 2 seams and suspect links
		virtual void SetTrouserSkinLinkDebug(int32 mode) = 0;
		// The shoe soles fitted to her feet: shown or hidden. Wearing them raises the doll by the height of the soles
		virtual void SetShowSoles(bool isShown) = 0;
		// Thickness, toe rise, heel elevation and colour of the soles. Changing the shape rebuilds them from her feet
		virtual void SetSolesSettings(const ShoeSettings& settings) = 0;
		virtual void SetArmourSettings(const ArmourSettings& settings) = 0;
		// The gloss of the hanging cloth of the Cloth mode, 0 matte to 1 mirror. Rebuilds the cloth mesh, not the scene list
		virtual void SetClothGloss(float gloss) = 0;
		[[nodiscard]] virtual float ClothGloss() const = 0;

		// The free camera: drag looks about where the camera is, WASD and the Up and Down arrows fly it, the wheel moves it along its view
		virtual void DragView(int32 dx, int32 dy) = 0;
		virtual void ZoomBy(int32 clicks) = 0;
		virtual void RotateViewBy(Degrees turn) = 0;
		virtual void ResetView() = 0;
		// Moves the orbit camera and its target together: forward towards the target and right, level, and up vertical, at metresPerSecond for realSeconds
		virtual void MoveView(float forward, float right, float up, float metresPerSecond, float realSeconds) = 0;

		virtual void OnDollMorphed() = 0;
		virtual void GetTelemetry(ClothTelemetry& telemetry) const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IClothStage* CreateClothStage(Platform& platform);

	// ---- animatrix.shoe.stage.cpp ----

	// Live state of the Shoe Design stage, read by the GUI panel
	struct ShoeDesignTelemetry
	{
		bool isActive = false;
		bool hasDoll = false;
		float soleLift = 0;
		Apparel::ELegDisplayMode legMode = Apparel::ELegDisplayMode::Opaque;
		bool showBones = false;
		bool showNormals = false;
		bool showWinding = false;
		bool showWireframeOverlay = false;
		Apparel::EShoeLayerRenderMode layerModes[(int32)Apparel::EShoeLayer::Count];
		Apparel::ShoeMeshDiagnostics diagnostics;
		Apparel::ShoeTrianglePick pick;   // The shoe triangle picked by a clean left click, pick.hit false when none is picked
		bool paintMode = false;
		Apparel::EShoePaintFillMode paintFillMode = Apparel::EShoePaintFillMode::Triangle;
		RGBAb paintColour{ 212, 52, 52, 255 };
		int32 paintedTriangleCount = 0;
		float footBendDegrees = 0;        // The bend of the feet relative to the legs at the ankles, degrees, positive toes up
	};

	// Thin stage shell for Shoe Design: close-up free camera around the lower leg and foot, delegating all geometry, layers, bones and overlays to Apparel::IShoeStudioRenderer
	ROCOCO_INTERFACE IShoeStage
	{
		virtual void Build(const AnimatrixConfig& config) = 0;
		virtual void Activate() = 0;
		virtual void Deactivate() = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void Update(Seconds dt) = 0;

		virtual void SetSolesSettings(const ShoeSettings& settings) = 0;
		virtual void OnDollMorphed() = 0;
		virtual void CycleLayerMode(Apparel::EShoeLayer layer) = 0;
		virtual void SetAllLayersMode(Apparel::EShoeLayerRenderMode mode) = 0;
		virtual void SetLegMode(Apparel::ELegDisplayMode mode) = 0;
		virtual void SetShowBones(bool show) = 0;
		virtual void SetShowNormals(bool show) = 0;
		virtual void SetShowWinding(bool show) = 0;
		virtual void SetShowWireframeOverlay(bool show) = 0;
		// Bends both feet relative to the lower legs at the ankles, degrees: positive lifts the toes, negative points them down
		virtual void SetFootBend(Degrees bend) = 0;

		virtual void ResetView() = 0;
		virtual void MoveView(float forward, float right, float up, float metresPerSecond, float realSeconds) = 0;
		virtual void DragView(int32 dx, int32 dy) = 0;
		virtual void RotateViewBy(Degrees yaw) = 0;
		virtual void ZoomBy(int32 clicks) = 0;

		// A clean left click at a screen pixel of the viewport: picks the nearest visible shoe triangle under it and highlights it,
		// or clears the pick and the highlight when the click misses the shoes. False if nothing was hit
		virtual bool ClickAt(Vec2i cursor) = 0;
		// Picks the nearest visible shoe triangle under a screen pixel without changing highlight (for Paint mode)
		virtual bool PickAt(Vec2i cursor, OUT Apparel::ShoeTrianglePick& pick) = 0;
		// Picks and highlights the nearest visible shoe triangle along a world-space ray. False if nothing was hit
		virtual bool PickRay(cr_vec3 worldRayOrigin, cr_vec3 worldRayDir, OUT Apparel::ShoeTrianglePick& pick) = 0;
		virtual void ClearPick() = 0;
		virtual void SetPaintedTriangles(const Apparel::TriangleColourOverride* overrides, int32 count) = 0;
		[[nodiscard]] virtual int32 CollectPaintFillTriangles(int32 seedTriangle, Apparel::EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const = 0;

		virtual void GetTelemetry(OUT ShoeDesignTelemetry& telemetry) const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IShoeStage* CreateShoeStage(Platform& platform);

	// ---- animatrix.garment.stage.cpp ----

	// Live state of a Garment Design debugging stage (Shirt, Trousers, or Outfit), read by the GUI panel
	struct GarmentDesignTelemetry
	{
		Apparel::EGarmentStudioKind kind = Apparel::EGarmentStudioKind::Shirt;
		bool isActive = false;
		bool hasDoll = false;
		Apparel::ELegDisplayMode bodyMode = Apparel::ELegDisplayMode::Opaque;
		bool showBones = false;
		bool showNormals = false;
		bool showWinding = false;
		bool showWireframeOverlay = false;
		bool showSeamsOverlay = false;
		Apparel::EShoeLayerRenderMode layerModes[(int32)Apparel::EGarmentLayer::Count];
		Apparel::GarmentMeshDiagnostics diagnostics;
		Apparel::GarmentTrianglePick pick;
		bool isShirtShown = true;    // The Shirt button of the clothing panel shows the shirt layers of this design screen
		int32 skinLinkDebug = 0;     // The skin link debug draw of this design screen's shirt: 0 off, 1 all links, 2 seams and suspect links
		bool paintMode = false;
		Apparel::EShoePaintFillMode paintFillMode = Apparel::EShoePaintFillMode::Triangle;
		RGBAb paintColour{ 212, 52, 52, 255 };
		int32 paintedTriangleCount = 0;
		TightsSettings tights;
		BodywearSettings bodywear;
	};

	// Thin stage shell for Shirt, Trousers, and Outfit (Shirt & Trousers) debugging stages:
	// free camera around the garment, studio floor and lighting, delegating all geometry, layers, bones and overlays to Apparel::IGarmentStudioRenderer
	ROCOCO_INTERFACE IGarmentStage
	{
		[[nodiscard]] virtual Apparel::EGarmentStudioKind Kind() const = 0;
		virtual void Build(const AnimatrixConfig& config) = 0;
		virtual void Activate() = 0;
		virtual void Deactivate() = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void Update(Seconds dt) = 0;

		virtual void SetShirtSettings(const ShirtSettings& settings) = 0;
		virtual void SetTrousersSettings(const TrousersSettings& settings) = 0;
		virtual void SetTightsSettings(const TightsSettings& settings) = 0;
		virtual void SetBodywearSettings(const BodywearSettings& settings) = 0;
		virtual void OnDollMorphed() = 0;
		virtual void CycleLayerMode(Apparel::EGarmentLayer layer) = 0;
		virtual void SetAllLayersMode(Apparel::EShoeLayerRenderMode mode) = 0;
		// Shows or hides the shirt layers (bodice, sleeves, cuffs and collar) of this design screen, keeping the camera where it is.
		// Hiding remembers how each layer was drawn, and showing puts those modes back
		virtual void SetShirtShown(bool isShown) = 0;
		// The skin link debug draw of this design screen's shirt: 0 off, 1 all links, 2 seams and suspect links. The camera stays where it is
		virtual void SetSkinLinkDebug(int32 mode) = 0;
		virtual void SetBodyMode(Apparel::ELegDisplayMode mode) = 0;
		virtual void SetShowBones(bool show) = 0;
		virtual void SetShowNormals(bool show) = 0;
		virtual void SetShowWinding(bool show) = 0;
		virtual void SetShowWireframeOverlay(bool show) = 0;
		virtual void SetShowSeamsOverlay(bool show) = 0;

		virtual void ResetView() = 0;
		virtual void MoveView(float forward, float right, float up, float metresPerSecond, float realSeconds) = 0;
		virtual void DragView(int32 dx, int32 dy) = 0;
		virtual void RotateViewBy(Degrees yaw) = 0;
		virtual void ZoomBy(int32 clicks) = 0;

		virtual bool ClickAt(Vec2i cursor) = 0;
		virtual bool PickAt(Vec2i cursor, OUT Apparel::GarmentTrianglePick& pick) = 0;
		virtual bool PickRay(cr_vec3 worldRayOrigin, cr_vec3 worldRayDir, OUT Apparel::GarmentTrianglePick& pick) = 0;
		virtual void ClearPick() = 0;
		virtual void SetPaintedTriangles(Apparel::EGarmentPaintTarget target, const Apparel::TriangleColourOverride* overrides, int32 count) = 0;
		[[nodiscard]] virtual int32 CollectTightsPaintFillTriangles(int32 seedTriangle, Apparel::EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const = 0;
		[[nodiscard]] virtual int32 CollectBodywearPaintFillTriangles(int32 seedTriangle, Apparel::EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const = 0;

		virtual void GetTelemetry(OUT GarmentDesignTelemetry& telemetry) const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IGarmentStage* CreateGarmentStage(Platform& platform, Apparel::EGarmentStudioKind kind);

	// ---- Key-frame pose editor stage: animatrix.pose.stage.cpp ----

	enum class EPoseBoneGroup : int32
	{
		FullBody = 0,   // Full body (sans extremities)
		HeadNeck = 1,   // Head / Neck (no face bones)
		LeftArm = 2,
		RightArm = 3,
		LeftHand = 4,
		RightHand = 5,
		LeftLeg = 6,
		RightLeg = 7,
		LeftToes = 8,
		RightToes = 9,
		Count = 10
	};

	[[nodiscard]] cstr PoseBoneGroupName(EPoseBoneGroup group);
	[[nodiscard]] cstr PoseBoneGroupTitle(EPoseBoneGroup group);
	[[nodiscard]] bool TryParsePoseBoneGroup(cstr name, OUT EPoseBoneGroup& group);

	struct PoseStageTelemetry
	{
		EPoseBoneGroup group = EPoseBoneGroup::FullBody;
		int32 selectedBoneIndexInGroup = -1;
		int32 groupBoneCount = 0;
		HString selectedBoneName;
		float pitchDeg = 0.0f;
		float yawDeg = 0.0f;
		float rollDeg = 0.0f;
		float minPitchDeg = -45.0f;
		float maxPitchDeg = 45.0f;
		float minYawDeg = -45.0f;
		float maxYawDeg = 45.0f;
		float minRollDeg = -45.0f;
		float maxRollDeg = 45.0f;
		bool restrictToGroup = false;
		bool showBones = true;
		bool bodyTranslucent = false;
		Vec3 modelForward{ 1.0f, 0.0f, 0.0f };
		HString poseName;
		int32 savedPoseCount = 0;
		int32 selectedSavedPoseIndex = -1;
		HString selectedSavedPoseName;
		int32 modifiedBoneCount = 0;
		HString statusText;
	};

	ROCOCO_INTERFACE IPoseStage
	{
		virtual void Build(const AnimatrixConfig& config) = 0;
		virtual void Activate() = 0;
		virtual void Deactivate() = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void Update(Seconds dt) = 0;

		virtual void SetBoneGroup(EPoseBoneGroup group) = 0;
		virtual void CycleBone(int32 delta) = 0;
		virtual void SetSelectedBonePitch(float degrees) = 0;
		virtual void SetSelectedBoneYaw(float degrees) = 0;
		virtual void SetSelectedBoneRoll(float degrees) = 0;
		virtual void ResetSelectedBone() = 0;
		virtual void ResetGroupBones() = 0;
		virtual void ResetAllBones() = 0;
		// Sets the fingers and thumb of the left (handIndex 0) or right (1) hand: a grip round a 1 cm cylinder across the palm, or a flat palm with the fingers straightened
		virtual void SetHandPose(int32 handIndex, bool gripCylinder) = 0;

		virtual void SetRestrictToGroup(bool restrict) = 0;
		virtual void SetShowBones(bool show) = 0;
		virtual void SetBodyTranslucent(bool translucent) = 0;
		virtual void SetPoseName(cstr name) = 0;
		virtual void NewPose() = 0;
		virtual void CycleSavedPose(int32 delta) = 0;
		virtual bool SaveCurrentPose(cstr explicitName, OUT char* outStatus, size_t outStatusCapacity) = 0;
		virtual bool DeleteSelectedPose(OUT char* outStatus, size_t outStatusCapacity) = 0;
		// Captures a live skeleton pose (e.g. from Locomotion or Combat) into the Key Frames editor as bone pitch/yaw/roll
		virtual bool CaptureFromPose(const Dolls::Skinning::ISkeletonPose& srcPose, cstr sourceLabel, OUT char* outStatus, size_t outStatusCapacity) = 0;

		virtual void FocusActiveGroup() = 0;
		virtual void ResetView() = 0;
		virtual void MoveView(float forward, float right, float up, float metresPerSecond, float realSeconds) = 0;
		virtual void DragView(int32 dx, int32 dy) = 0;
		virtual void RotateViewBy(Degrees yaw) = 0;
		virtual void ZoomBy(int32 clicks) = 0;
		virtual bool ClickAt(Vec2i cursor) = 0;

		virtual void GetTelemetry(OUT PoseStageTelemetry& telemetry) const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IPoseStage* CreatePoseStage(Platform& platform);

	constexpr uint32 HAIR_CARD_WIDTH = 256;
	constexpr uint32 HAIR_CARD_HEIGHT = 2048;
	constexpr uint32 HAIR_CARD_MIP_COUNT = 12; // 256x2048 down to 1x1

	enum class EHairMapPreview : int32
	{
		Colour = 0,
		Normal = 1,
		Gloss = 2,
		AO = 3,
		Tangent = 4,
		Count = 5
	};

	enum class EHairViewAngle : int32
	{
		Front = 0,
		Back = 1,
		Left = 2,
		Right = 3,
		FrontLeft = 4,
		FrontRight = 5,
		BackThreeQuarter = 6,
		Top = 7,
		Count = 8
	};

	struct HairCardSettings
	{
		RGBAb rootColour{ 48, 30, 18, 255 };
		RGBAb tipColour{ 112, 74, 42, 255 };
		RGBAb variationColour{ 156, 114, 68, 255 };
		int32 strandCount = 128;      // 20 .. 256 single-pixel strands
		float hairLength = 0.85f;     // 0.1 .. 1.0 bias of the strand tips in the second half of the strip; 1.0 spreads them evenly
		float tangleChance = 0.35f;   // 0.0 .. 1.0 likelihood of a strand wandering laterally as it descends
		float tangleAmount = 0.30f;   // 0.0 .. 1.0 amplitude of lateral path variation
		int32 seed = 1;               // 1 .. 999 stable random seed
		EHairMapPreview previewMap = EHairMapPreview::Colour;
	};

	struct HairCardOverlay
	{
		static constexpr int32 MAX_ROWS = 17;
		bool hasOutline = false;
		bool isPreview = false;
		int32 rowCount = 0;
		Vec3 rootPos{ 0.0f, 0.0f, 0.0f };
		Vec3 rootNormal{ 0.0f, 0.0f, 1.0f };
		Vec3 leftEdge[MAX_ROWS] = {};
		Vec3 rightEdge[MAX_ROWS] = {};
		Vec3 centreLine[MAX_ROWS] = {};
	};

	struct HairPartingSideSettings
	{
		int32 cardsPerLayer = 8;        // 1 .. 24 cards distributed along the parting
		int32 layerCount = 2;           // 1 .. 6 layers stepping away from the parting
		float layerSpacing = 0.008f;    // Metres, 0.002 .. 0.030 between layers along the scalp
		float fanAngleDeg = 25.0f;      // 0 .. 90 degrees spread of card directions along the part
		float length = 0.18f;           // Metres, 0.0127 .. 0.45
		float tipWidth = 0.045f;        // Metres, 0.01 .. 0.18
		int32 lateralLevel = 2;         // 1 .. 9
		int32 curlLevel = 2;            // 1 .. 9
		int32 seed = 1;                 // 1 .. 999 base seed (each card derives its own seed)
		float gather = 0.0f;            // 0 .. 1: with a flow spline, 0 = parallel to guide, 1 = converge on guide end
	};

	struct HairBunSettings
	{
		// A bun is a stack of rings, each a tube bent round a circle, textured with a braided bundle
		int32 ringCount = 4;            // 1 .. 8 rings stacked from the scalp to the top of the bun
		float ringRadius = 0.040f;      // Metres, 0.010 .. 0.120 radius of the circle of the bottom ring, to the tube centre
		float tubeRadius = 0.014f;      // Metres, 0.004 .. 0.050 radius of the tube of each ring
		float height = 0.045f;          // Metres, 0.010 .. 0.150 from the scalp to the top of the bun
		float tiltDeg = 0.0f;           // Degrees, -60 .. 60 lean of the bun axis away from the scalp normal, towards the twist direction
		float twistDeg = 0.0f;          // Degrees, -180 .. 180 direction of the lean, and rotation of the braid pattern round the bun
		float braidPitch = 0.025f;      // Metres, 0.008 .. 0.080 length along the bundle of one braid period
		float depthStrength = 1.0f;     // 0 .. 2 relief of the braid normals, crevice darkening and ring displacement, 0 is a smooth tube
		int32 seed = 1;                 // 1 .. 999 kept from older bun specs
		int32 shape = 0;                // 0 = ring bun, 1 = braided ponytail. Missing in old files, which stay ring buns
		float tailLength = 0.35f;       // Metres, 0.05 .. 0.80 length of a braided ponytail along its centre line
		float rootRadius = 0.020f;      // Metres, 0.005 .. 0.050 radius of the ponytail at the scalp
		float tipRadius = 0.008f;       // Metres, 0.002 .. 0.040 radius of the ponytail at the tip
		float curve = 0.60f;            // 0 .. 1 how sharply the ponytail turns from the scalp normal to hanging down
	};

	struct HairPartingOverlay
	{
		static constexpr int32 MAX_CURVE_PTS = 64;
		static constexpr int32 MAX_VERTICES = 16;
		bool hasCurve = false;
		bool isPreview = false;         // True while picking the second endpoint of a new parting
		bool hasCursorMarker = false;
		bool cursorValid = false;       // True when cursor is on the scalp above eye and ear level
		Vec3 cursorPos{ 0.0f, 0.0f, 0.0f };
		int32 curveCount = 0;
		Vec3 curvePts[MAX_CURVE_PTS] = {};
		int32 vertexCount = 0;
		Vec3 vertices[MAX_VERTICES] = {};
		int32 selectedVertex = -1;
		int32 hoveredVertex = -1;
		bool cursorTooClose = false;
		int32 dragRejection = 0;        // 1 = below the allowed scalp area, 2 = off the head
		static constexpr int32 SIDE_COMB_PTS = 9;
		int32 sideCombCount = 0;
		Vec3 sideCombBase[SIDE_COMB_PTS] = {};
		Vec3 sideCombDir[SIDE_COMB_PTS] = {};
		Vec3 sideCombDirRight[SIDE_COMB_PTS] = {};
		int32 highlightSide = -1;        // 0 = Left, 1 = Right, while the cursor is over that side's Generate button, otherwise -1

		struct FlowCurve
		{
			const Vec3* curvePts = nullptr;
			int32 curveCount = 0;
			const Vec3* vertices = nullptr;
			int32 vertexCount = 0;
		};
		FlowCurve flow[2] = {};          // 0 = Left, 1 = Right committed guide flow splines
		bool isDrawingFlow = false;      // True while placing points for a side's guide flow spline
		int32 drawingFlowSide = -1;      // 0 = Left, 1 = Right
		FlowCurve draftFlow = {};
		bool hasFlowPreviewPt = false;
		Vec3 flowPreviewPt{ 0.0f, 0.0f, 0.0f };
		bool flowPreviewOnHead = false;
		int32 selectedFlowSide = -1;
		int32 selectedFlowVertex = -1;
		int32 hoveredFlowSide = -1;
		int32 hoveredFlowVertex = -1;
		int32 bunPickMode = 0;           // 0 = idle, 1 = placing new bun, 2 = moving selected bun
		bool hasBunCursor = false;
		Vec3 bunCursorPos{ 0.0f, 0.0f, 0.0f };
		bool hasSelectedBun = false;
		Vec3 selectedBunPos{ 0.0f, 0.0f, 0.0f };
		bool hasBunAxis = false;         // Base ring and axis of the selected bun, showing its orientation
		Vec3 bunAxisBase{ 0.0f, 0.0f, 0.0f };
		Vec3 bunAxisTip{ 0.0f, 0.0f, 0.0f };
		static constexpr int32 BUN_RING_PTS = 32;
		int32 bunRingCount = 0;
		Vec3 bunRing[BUN_RING_PTS] = {};
		bool isMirrored = false;         // The selected parting is mirrored across the head's symmetry plane
		int32 mirrorCurveCount = 0;
		Vec3 mirrorCurvePts[MAX_CURVE_PTS] = {};
		int32 mirrorVertexCount = 0;
		Vec3 mirrorVertices[MAX_VERTICES] = {};
		FlowCurve mirrorFlow[2] = {};    // Reflected guide flow splines, 0 = Left, 1 = Right
		FlowCurve mirrorDraftFlow = {};  // Reflected draft while drawing a flow spline
	};

	struct HairPartingDebug
	{
		static constexpr int32 LINE_COUNT = 7;
		bool hasSpot = false;
		bool hasDistance = false;
		float distance = 0.0f;   // Metres from the start point
		float height = 0.0f;     // Metres along the head's up axis
		float limit = 0.0f;
		float hoverMs = -1.0f;
		bool hoverSkipped = false;
		float previewMs = -1.0f;
		char spot[128] = "no hover yet";
		char click[128] = "no click yet";
		char mesh[160] = "no mesh yet";
	};

	struct HairCardTelemetry
	{
		static constexpr int32 MAX_PARTING_NAMES = 32;
		HairCardSettings settings;
		bool showHair = false;
		bool isApplied = false;
		bool isPlanting = false;
		bool hasSelectedCard = false;
		int32 placedCardCount = 0;
		float activeCardLength = 0.16f;      // Metres, 0.0127 (0.5 in) .. 0.45 (shoulder length)
		float activeCardTipWidth = 0.045f;   // Metres, 0.01 .. 0.18
		int32 activeCardLateralLevel = 1;    // 1 (straight) .. 9 (most lateral waviness)
		int32 activeCardCurlLevel = 1;       // 1 (straight) .. 9 (most end curl/bend)
		int32 activeCardSegments = 0;
		int32 activeCardTriangles = 0;
		bool isCreatingParting = false;
		int32 partingPickStep = 0;           // 0 = idle, 1 = pick start point, 2 = pick end point
		int32 partingCount = 0;
		int32 selectedPartingIndex = -1;
		uint32 partingIds[MAX_PARTING_NAMES] = {};
		HairPartingSideSettings sides[2];    // 0 = Left, 1 = Right
		int32 sideCardsState[2] = { 0, 0 };  // 0 = no parting selected, 1 = no cards, 2 = stale cards, 3 = generated cards
		int32 activePartingCards = 0;
		int32 activePartingTriangles = 0;
		HairPartingDebug partingDebug;
		int32 partingCardsState = 0;   // 0 = none selected, 1 = curve only, 2 = stale cards, 3 = generated cards
		bool isDrawingFlow = false;
		int32 drawingFlowSide = -1;
		int32 drawingFlowPointCount = 0;
		int32 sideFlowPointCount[2] = { 0, 0 };
		static constexpr int32 MAX_BUN_NAMES = 32;
		int32 bunPickMode = 0;               // 0 = idle, 1 = placing new bun, 2 = moving selected bun
		int32 bunCount = 0;
		int32 selectedBunIndex = -1;
		uint32 bunIds[MAX_BUN_NAMES] = {};
		bool selectedPartingMirrored = false;
		bool partingMirrored[MAX_PARTING_NAMES] = {};
		bool selectedPartingHidden = false;
		bool partingHidden[MAX_PARTING_NAMES] = {};
		HairBunSettings bunSettings;
		int32 braidChannel = 0; // 0 RGB, 1 R, 2 G, 3 B, 4 A
		int32 braidZoom = 0;    // 0 = 2x2 grid, 1 = Colour scales, 2 = Normal, 3 = SRMF, 4 = Tangent
		int32 bunState = 0;                  // 0 = none selected, 1 = no mesh, 2 = stale, 3 = generated
		int32 activeBunTriangles = 0;
		bool isViewingBakedModel = false;
		HString loadedStyleName;
		HString status;
	};

	// The Hair Editor mode: a scene of its own, the doll's head alone, framed by a free WASD + right-drag camera, with a 256x2048 hair card generator and bald-mode card editor
	ROCOCO_INTERFACE IHairStage
	{
		virtual void Build(const AnimatrixConfig& config) = 0;
		virtual void Activate() = 0;
		virtual void Deactivate() = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void Update(Seconds dt) = 0;
		virtual void DragView(int32 dx, int32 dy) = 0;
		virtual void MoveView(float forward, float right, float up, float speed, Seconds dt) = 0;
		virtual void RotateViewBy(Degrees yaw) = 0;
		virtual void ZoomBy(int32 clicks) = 0;
		virtual void SetViewAngle(EHairViewAngle angle) = 0;
		// The screen and the part of it that the panels leave free, in which the preset views frame the head
		virtual void SetViewRect(Vec2i screen, const GuiRect& visible) = 0;
		virtual void ResetView() = 0;
		virtual void SetShowHair(bool show) = 0;
		[[nodiscard]] virtual bool ShowHair() const = 0;
		virtual void SetCardSettings(const HairCardSettings& settings) = 0;
		[[nodiscard]] virtual const HairCardSettings& CardSettings() const = 0;
		virtual void ApplyToHairCards() = 0;
		virtual void BeginPlantingCard() = 0;
		virtual void CancelPlantingCard() = 0;
		[[nodiscard]] virtual bool IsPlantingCard() const = 0;
		virtual bool ConfirmPlantCard() = 0;
		virtual void RemoveSelectedCard() = 0;
		virtual void HoverAt(Vec2i cursor) = 0;
		virtual void ClickAt(Vec2i cursor) = 0;
		virtual void DeselectCard() = 0;
		[[nodiscard]] virtual bool HasSelectedCard() const = 0;
		virtual bool RotateSelectedCardBy(int32 wheelClicks) = 0;
		virtual void SetActiveCardLength(float metres) = 0;
		virtual void AdjustActiveCardLength(float deltaMetres) = 0;
		virtual void SetActiveCardTipWidth(float metres) = 0;
		virtual void AdjustActiveCardTipWidth(float deltaMetres) = 0;
		virtual void SetActiveCardLateralCurve(int32 level) = 0;
		virtual void SetActiveCardEndCurl(int32 level) = 0;
		virtual void GetCardOverlay(OUT HairCardOverlay& overlay) const = 0;
		virtual void BeginNewParting() = 0;
		virtual void CancelNewParting() = 0;
		[[nodiscard]] virtual bool IsCreatingParting() const = 0;
		virtual void SelectParting(int32 index) = 0;
		virtual void DeleteSelectedParting() = 0;
		virtual void ToggleSelectedPartingMirror() = 0;
		virtual void ToggleSelectedPartingShown() = 0;
		virtual void GenerateSelectedPartingSide(int32 side) = 0;
		virtual void ClearSelectedPartingSide(int32 side) = 0;
		virtual void MoveSelectedPartingUp() = 0;
		virtual void MoveSelectedPartingDown() = 0;
		virtual void SetPartingSideSettings(int32 side, const HairPartingSideSettings& settings) = 0;
		[[nodiscard]] virtual HairPartingSideSettings PartingSideSettings(int32 side) const = 0;
		virtual bool BeginPartingVertexDrag(Vec2i cursor) = 0;
		virtual void DragPartingVertex(Vec2i cursor) = 0;
		virtual void EndPartingVertexDrag() = 0;
		[[nodiscard]] virtual bool IsDraggingPartingVertex() const = 0;
		virtual void BeginFlowSpline(int32 side) = 0;
		virtual void ClearFlowSpline(int32 side) = 0;
		virtual void FinishFlowSpline() = 0;
		virtual void UndoFlowSplinePoint() = 0;
		virtual void CancelFlowSpline() = 0;
		[[nodiscard]] virtual bool IsDrawingFlowSpline() const = 0;
		virtual void BeginNewBun() = 0;
		virtual void BeginMoveBun() = 0;
		virtual void CancelBunPick() = 0;
		virtual void SelectBun(int32 index) = 0;
		virtual void DeleteSelectedBun() = 0;
		virtual void GenerateSelectedBun() = 0;
		virtual void SetBunSettings(const HairBunSettings& settings) = 0;
		[[nodiscard]] virtual HairBunSettings BunSettings() const = 0;
		virtual bool SaveBunSpec(cstr name) = 0;
		virtual bool LoadBunSpec(cstr fileName) = 0;
		virtual bool SaveEditableHairStyle(cstr name) = 0;
		virtual bool SaveBakedHairStyle(cstr name) = 0;
		virtual bool LoadHairStyle(cstr fileName) = 0;
		virtual void ClearBakedView() = 0;
		virtual void GetPartingOverlay(OUT HairPartingOverlay& overlay) const = 0;
		virtual HairPartingDebug& PartingDebug() = 0;
		[[nodiscard]] virtual ID_TEXTURE PreviewStripTexture() = 0;
		// Returns the actual live GPU textures bound on the edited bun or ponytail (colour scales, normal, SRMF, tangent)
		virtual void GetLiveBraidTextures(OUT ID_TEXTURE& scales, OUT ID_TEXTURE& normal, OUT ID_TEXTURE& srmf, OUT ID_TEXTURE& tangent, OUT bool& isStraight, OUT float& depthStrength) = 0;
		// Channel display mode for the Braid Textures panel: 0 = RGB, 1 = R, 2 = G, 3 = B, 4 = A
		virtual void SetBraidChannel(int32 channel) = 0;
		[[nodiscard]] virtual int32 BraidChannel() const = 0;
		// Enlarged map index for the Braid Textures panel: 0 = 2x2 grid, 1 = Colour, 2 = Normal, 3 = SRMF, 4 = Tangent
		virtual void SetBraidZoom(int32 zoom) = 0;
		[[nodiscard]] virtual int32 BraidZoom() const = 0;
		[[nodiscard]] virtual HairCardTelemetry Telemetry() const = 0;
		[[nodiscard]] virtual cstr Status() const = 0;
		// The hair the editor is showing now, including unsaved edits. Call before Deactivate, which clears the editor
		virtual void ExportCurrentHair(OUT HairEditorSnapshot& snapshot) const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IHairStage* CreateHairStage(Platform& platform);

	enum class EBraidPattern : int32
	{
		Plain = 0,    // Classic over-under flat/3-strand braid (generalises to N strands)
		Round4 = 1,   // Counter-rotating round braid (classic at 4 strands, works for any N)
		Fishtail = 2, // Two-half alternating chevron fishtail weave
		Rope = 3      // Helical twisted rope of N strands
	};

	struct BraidEditorSettings
	{
		int32 strandCount = 3;         // 2 .. 8 interwoven tubes
		EBraidPattern pattern = EBraidPattern::Plain;
		float crossingPitch = 0.08f;   // Metres, 0.02 .. 0.25 vertical distance per full crossing cycle
		float lateralSpread = 0.010f;  // Metres, 0.005 .. 0.08 horizontal half-amplitude of the weave
		float tubeRadius = 0.0055f;    // Metres, 0.003 .. 0.035 wide half-axis of each plait strand, or radius of a rope strand
		float taper = 0.35f;           // 0 .. 0.95 fraction of radius lost from base to tip
		float tightness = 0.35f;       // 0 .. 1 flattens weave depth and tube cross-section
		float totalLength = 0.50f;     // Metres, 0.10 .. 1.20 vertical height of the tubes
		int32 lengthSegments = 96;     // 16 .. 240 samples along each tube
		int32 radialSegments = 12;     // 6 .. 24 sides around each tube circumference
		int32 fibresPerBundle = 1000;  // 50 .. 5000 fibres distributed over each bundle ellipse
		bool showFibres = true;        // true draws GPU fibres, false keeps the flat tube debug view
		float strays = 0.35f;          // 0 .. 1 amount of stray drift and flyaway lift. Not saved
		int32 clumps = 14;             // 10 .. 20 clumps per braid bundle. Not saved
		float clumpTightness = 0.6f;   // 0 .. 1 pull of each fibre toward its clump centre. Not saved
		float flatness = 0.65f;        // 0 .. 1 plait flatness. 0 is the earlier depth swing of half the sideways swing, 1 is nearly flat. Not saved
	};

	struct BraidEditorTelemetry
	{
		BraidEditorSettings settings;
		HairCardSettings cardSettings;
		bool textureApplied = false;
		bool showFibres = true;
		int32 fibreCount = 0;
		float fibreBuildMs = 0.0f;
		int32 triangleCount = 0;
		int32 vertexCount = 0;
		float lastRebuildMs = 0.0f;
		HString status;
	};

	// The Braid Editor mode: a standalone scene showing vertical interwoven tubes rising from a base,
	// with orbit camera, right-hand interweave controls and the left-hand hair card texture generator
	ROCOCO_INTERFACE IBraidStage
	{
		virtual void Build(const AnimatrixConfig& config) = 0;
		virtual void Activate() = 0;
		virtual void Deactivate() = 0;
		[[nodiscard]] virtual bool IsActive() const = 0;
		virtual void Update(Seconds dt) = 0;
		virtual void DragView(int32 dx, int32 dy) = 0;
		virtual void MoveView(float forward, float right, float up, float speed, Seconds dt) = 0;
		virtual void RotateViewBy(Degrees yaw) = 0;
		virtual void ZoomBy(int32 clicks) = 0;
		virtual void ResetView() = 0;
		virtual void SetSettings(const BraidEditorSettings& settings) = 0;
		[[nodiscard]] virtual const BraidEditorSettings& Settings() const = 0;
		virtual void SetCardSettings(const HairCardSettings& settings) = 0;
		[[nodiscard]] virtual const HairCardSettings& CardSettings() const = 0;
		virtual void ApplyTextureToTubes() = 0;
		virtual void ClearTextureFromTubes() = 0;
		virtual void SetShowFibres(bool showFibres) = 0;
		virtual void DrawFibres() = 0;
		[[nodiscard]] virtual ID_TEXTURE PreviewStripTexture() = 0;
		[[nodiscard]] virtual BraidEditorTelemetry Telemetry() const = 0;
		[[nodiscard]] virtual cstr Status() const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IBraidStage* CreateBraidStage(Platform& platform);


	// ---- The boxer's footwork, the attack dummy and the fighter AI: Rococo::Dolls::Weapons, rococo.dolls.weapons.footwork.cpp and rococo.dolls.weapons.dummy.cpp ----

	using Dolls::Weapons::FootworkPose;
	using Dolls::Weapons::IBoxerFootwork;
	using Dolls::Weapons::CreateBoxerFootwork;
	using Dolls::Weapons::IAttackDummy;
	using Dolls::Weapons::CreateAttackDummy;
	using Dolls::Weapons::FighterSense;
	using Dolls::Weapons::FighterDecision;
	using Dolls::Weapons::IFighterAI;
	using Dolls::Weapons::CreateFighterAI;
	using Dolls::Weapons::FootworkSetName;
	using Dolls::Weapons::FighterMoveName;
	[[nodiscard]] cstr DummyModeName(ESparringMode mode);

	// ---- animatrix.weapons.selftest.cpp ----

	// The checks of the Weapons mode that need no scene: the weapons file parses, an unknown directive is an error, the weapons have their lengths and the solver keeps a swing out of the floor and her body.
	// Adds the checks it made to checks and returns the number that failed. Reports to the self-test log
	[[nodiscard]] int32 RunWeaponSelfTests(int32& checks);

	// ---- animatrix.face.cpp ----

	// The face of the doll in the app: a sculpt of rococo.face.dll on the doll's face sub model, the renderer that keeps her face mesh on the GPU in step with it, and the makeovers in content/save/makeovers/.
	// The app talks to rococo.face.dll only through this, and this only through the DLL's interfaces
	ROCOCO_INTERFACE IFaceStudio
	{
		// Loads the face sub model of the doll file on the CPU, adds its nodes, and attaches the renderer to the skinned mesh of the face. Throws if the doll or the sub models cannot be loaded.
		// The makeover selected before is put on again, so a doll that is rebuilt keeps her face. The nodes are the landmarks the user drags, added in order before the makeover goes on; a bad node throws
		virtual void Bind(cstr dollPingPath, cstr faceSubModel, cstr bodySubModel, cstr faceMeshName, const Face::FaceNodeSpec* nodes, int32 nodeCount) = 0;
		virtual void Unbind() = 0;
		[[nodiscard]] virtual bool IsBound() const = 0;
		// The sculpt, null if unbound
		[[nodiscard]] virtual Face::IFaceSculpt* Sculpt() = 0;
		[[nodiscard]] virtual const Face::IFaceSculpt* Sculpt() const = 0;
		// Writes the changes of the face to the GPU. Once a frame
		virtual void Flush() = 0;
		// The makeovers in content/save/makeovers/, rescanned, sorted by name. The count excludes (Default)
		virtual int32 ScanMakeovers() = 0;
		[[nodiscard]] virtual int32 MakeoverCount() const = 0;
		[[nodiscard]] virtual cstr MakeoverName(int32 index) const = 0; // Such as Elf.doll.s, or blank if out of range
		// The selected makeover, a file name of the folder, or blank for (Default), the face of the doll file
		[[nodiscard]] virtual cstr SelectedMakeover() const = 0;
		// Selects the makeover, or (Default) for blank, and puts it on the face, which can be undone. Throws if it cannot be loaded, leaving the face as it was and the selection unchanged
		virtual void SelectMakeover(cstr fileName) = 0;
		// Selects the next or the previous of (Default) and the makeovers, cycling, and puts it on the face. Throws as SelectMakeover
		virtual void CycleMakeover(int32 delta) = 0;
		// Saves the face as the makeover with the file name, such as Elf.doll.s, and selects it. Throws if the name is not a plain file name ending in .doll.s, or the file cannot be written
		virtual void SaveMakeover(cstr fileName) = 0;
		// Saves the face as face-NNN.doll.s, the first number free, selects it and returns its name
		virtual cstr SaveNewMakeover() = 0;
		// Deletes a makeover file, as the self-tests do to clean up. Selects (Default) if it was selected, without changing the face. False if there was no such file
		virtual bool DeleteMakeover(cstr fileName) = 0;
		// The system path of the folder of makeovers
		[[nodiscard]] virtual crwstr MakeoverFolder() const = 0;
		// What the S-expression null renderer has logged since it was created, or since ClearRendererLog, under -null-renderer. Blank under a real renderer
		[[nodiscard]] virtual cstr RendererLog() const = 0;
		virtual void ClearRendererLog() = 0;
		virtual void Free() = 0;
	};

	// Under a real renderer the face goes to the GPU through IMeshes::UpdateDynamicPositionsAndNormals, a dynamic vertex buffer. With isNullRenderer, through a renderer that logs what it is asked in S-expressions,
	// (face.null-renderer (create-buffer ...)) and so on, to the self-test log and to RendererLog
	[[nodiscard]] IFaceStudio* CreateFaceStudio(Platform& platform, bool isNullRenderer);

	// ---- animatrix.gui.cpp ----

	// What the overlay's buttons do, the meta data of each button
	enum class EAnimatrixAction : int64
	{
		None = 0,
		PresetNext = 9000,
		PresetPrevious,
		ReloadConfig,
		SaveConfig,
		PauseResume,
		SingleStep,
		TimeScale_0_1,
		TimeScale_0_25,
		TimeScale_0_5,
		TimeScale_1,
		TimeScaleDown,
		TimeScaleUp,
		SpeedIdle,
		SpeedWalk,
		SpeedJog,
		SpeedRun,
		SpeedSprint,
		SpeedDown,
		SpeedUp,
		RestartWalk,
		TurnAround,
		ToggleSteps,
		CameraSide,
		CameraThreeQuarter,
		CameraFront,
		CameraOrbit,
		TogglePanel,
		ViewTurnLeft,    // 15 degrees anticlockwise seen from above
		ViewTurnRight,   // 15 degrees clockwise
		ViewReset,       // The config's yaw, no tilt, config distance
		ViewSpin,        // Turntable on or off
		ToggleBones,     // Show Bones on or off
		TabStage,        // The tabs of the panel
		TabWalk,
		TabRun,
		TabBody,
		TabShirt,
		ResetWalk,       // The walk settings back to those of the preset as it was loaded, live
		FileMenu,        // Opens or closes the File menu of the toolbar
		KeyFramesMenu,   // Opens or closes the KeyFrames menu of the toolbar: Reset Group and Reset All
		FileLoad,        // Locomotion: reloads the preset. Face: puts the selected makeover on her face
		FileSave,        // Locomotion: saves the preset. Face: saves her face as the selected makeover, or as a new one if (Default) is selected
		FileExit,        // Closes the app
		ModeLocomotion,  // The Locomotion tool of the toolbar
		ModeFace,        // The Character Customization tool of the toolbar
		FaceUndo,        // Takes back the last stroke, reset or load of her face
		FaceReset,       // Her face back to the doll file's
		MakeoverNext,    // Selects the next makeover in content/save/makeovers/, after (Default), and puts it on her face
		MakeoverPrevious,
		MakeoverSaveNew, // Saves her face as a new makeover, face-NNN.doll.s, and selects it
		ModeWeapons,     // The Weapons tool of the toolbar
		WeaponNext,      // The next weapon of the weapons file, and its first guard
		WeaponPrevious,
		GuardNext,       // The next guard the weapon has
		GuardPrevious,
		SwingNext,       // The next swing the weapon has
		SwingPrevious,
		SwingPlay,       // Makes the swing from the guard she is in
		ToggleWeaponVolumes, // Shows her body capsules, the weapon's and the contacts of the solver
		WeaponViewReset, // The Weapons camera back to the arena's
		ToggleWeaponAI,  // The AI mode of the Weapons mode: boxer's footwork, bobs and weaves, and the physics of her arms
		ToggleDummyMotion, // The attack dummy bobs up and down and turns, or stands still
		DummyModeNone,     // The three way Dummy toggle: she fights nothing,
		DummyModeDummy,    // the attack dummy,
		DummyModeOpponent, // or an opponent, a second doll
		OpponentWeaponNext,     // The Opponent mode: the opponent's next weapon, apart from hers
		OpponentWeaponPrevious,
		ToggleKill,        // Kills her, a ragdoll that drops its weapon, or brings her back to life in her guard
		WeaponCameraFollow, // The Camera choice of the Weapons mode: the combat camera that frames the fighters,
		WeaponCameraFree,   // or the free camera, moved with W A S D and Up and Down and looked about by dragging
		CombatViewFreeLook, CombatViewFPMain, CombatViewFPOpponent, // The combat view combo box: free look, first person from the main fighter, or from the opponent
		ModeCloth,          // The Cloth tool of the toolbar
		ClothReset,         // Hangs the cloth still from the beam again
		ClothViewReset,     // The Cloth camera back to where it starts
		ToggleClothWind,    // The wind of the Cloth mode on or off, so the cloth can be seen to settle
		ToggleClothDoll,    // The doll of the Cloth mode shown or hidden
		ToggleClothShirt,   // Her tailored shirt on or off
		ToggleClothWireframe, // The cloths drawn as wireframes
		ToggleClothShirtWind, // The wind on the tailored shirt, on or off
		ToggleStageShirt,     // Skinned tailored shirt on the runner (Locomotion mode)
		CycleStageSkinLinks,  // The skin link debug draw of the runner's shirt: Off, All links, Seams and suspect links, and round again (key L)
		ToggleWeaponShirt,    // Skinned tailored shirt on the fencer (Weapons mode)
		ResetStageShirt,      // Resets the runner's shirt fit and sleeve colour to default
		ShirtSleeveMatch,     // Sleeve colour presets for the runner's shirt
		ShirtSleeveWhite,
		ShirtSleeveBlack,
		ShirtSleeveRed,
		ShirtSleeveBlue,
		ShirtSleeveGreen,
		ShirtSleeveNavy,
		ShirtSleeveGold,
		ShirtPresetTee,       // Shirt style presets: the default T-shirt,
		ShirtPresetCrop,      // a cropped top with short sleeves,
		ShirtPresetLongSleeve, // a long sleeved shirt,
		ShirtPresetFitted,    // a fitted bodice with tapered sleeves,
		ShirtPresetLoose,     // and a loose bodice with wide sleeves
		ToggleShirtDiag,      // Seam, pin and penetration/inverted-triangle debug overlay on the shirt (key G)
		DumpShirtSnapshot,    // Writes animatrix.cloth.dump.sexml + body/shirt OBJs for offline diagnosis (key F9)
		ShirtCuffMatch,       // Cuff colour presets for the shirt, as the sleeve colours: Match matches the sleeve
		ShirtCuffWhite,
		ShirtCuffBlack,
		ShirtCuffRed,
		ShirtCuffBlue,
		ShirtCuffGreen,
		ShirtCuffNavy,
		ShirtCuffGold,
		ShirtBodyDefault,     // Bodice colour presets for the shirt: Default is wool grey
		ShirtBodyWhite,
		ShirtBodyBlack,
		ShirtBodyRed,
		ShirtBodyBlue,
		ShirtBodyGreen,
		ShirtBodyNavy,
		ShirtBodyGold,
		ShirtWeavePlain,      // Procedural weave pixel shaders for the shirt
		ShirtWeaveTwill,
		ShirtWeaveHerringbone,
		ShirtWeaveBasket,
		ShirtCollarNone,      // Optional shirt neckline collar / lapel
		ShirtCollarCollar,
		ShirtCollarLapel,
		ShirtFrontClosed,     // Shirt front closure: Closed continuous front or Open two-panel front
		ShirtFrontOpen,
		ShirtMesh10k,         // Fabric mesh density targets: 10,000 * 2^n for n = 0..6
		ShirtMesh20k,
		ShirtMesh40k,
		ShirtMesh80k,
		ShirtMesh160k,
		ShirtMesh320k,
		ShirtMesh640k,
		ToggleStageTrousers,  // Skinned tailored trousers on the runner
		TrouserLengthShorts,  // Trouser length presets
		TrouserLengthKnee,
		TrouserLengthCapri,
		TrouserLengthFull,
		TrouserFitLoose,      // Trouser fit presets: loose, regular, fitted
		TrouserFitRegular,
		TrouserFitFitted,
		TrouserColourNavy,    // Trouser colours
		TrouserColourBlack,
		TrouserColourGrey,
		TrouserColourKhaki,
		TrouserWeavePlain,    // Procedural weave pixel shaders for the trousers
		TrouserWeaveTwill,
		TrouserWeaveHerringbone,
		TrouserWeaveBasket,
		TrouserBoningSeams,   // Toggle boning along trouser panel and waistband seams
		TrouserBoningPockets, // Toggle boning simulating forward and rear trouser pockets (combinable with seams)
		CycleTrouserSkinLinks, // The skin link debug draw of the trousers: Off, All links, Seams and suspect links, and round again
		ShirtTuckUntucked,    // The shirt hangs over the trousers
		ShirtTuckTucked,      // The shirt is tucked into the trousers, hidden below the trouser waist
		ToggleStageSoles,     // Shoe soles fitted to the doll's feet, which raise the doll by the height of the soles
		ShoeUpperNone,        // Upper styles over the soles
		ShoeUpperShoe,
		ShoeUpperOpenToe,
		ShoeUpperSandal,
		ShoeUpperBoot,
		ShoeUpperHeeledShoe,
		ShoeUpperWellington,
		FootwearNone,         // Clothing tab footwear selector: None disables footwear, each style enables footwear with that upper
		FootwearSolesOnly,
		FootwearShoe,
		FootwearOpenToe,
		FootwearSandal,
		FootwearBoot,
		FootwearHeeledShoe,
		FootwearWellington,
		ShoeToeCapQuartic,    // Toe-cap geometry algorithms for closed shoes and boots
		ShoeToeCapConcentric,
		ShoeMatchFootTop,     // Shape the toe cap of a closed shoe or boot from the top of the foot mesh over the toes
		ShoeWellingtonToeCap, // Toggle the extruded front toe cap with boned seams on the Wellington
		ModeShoeDesign,
		ShoeViewReset,
		ShoeLegOpaque,
		ShoeLegTranslucent,
		ShoeLegTranslucentWire,
		ShoeLegWireframe,
		ShoeLegHidden,
		ToggleShoeBones,
		ToggleShoeNormals,
		ToggleShoeWinding,
		ToggleShoeWireOverlay,
		ShoeLayersAllOpaque,
		ShoeLayersAllTranslucent,
		ShoeLayersAllWireframe,
		ShoeLayerCycleSole,
		ShoeLayerCycleUpperOuter,
		ShoeLayerCycleUpperInner,
		ShoeLayerCycleRimCaps,
		ShoeLayerCycleCollarRim,
		ShoeLayerCycleQuarterWalls,
		ModeShirtDesign,
		ModeTrousersDesign,
		ModeOutfitDesign,
		GarmentViewReset,
		GarmentBodyOpaque,
		GarmentBodyTranslucent,
		GarmentBodyTranslucentWire,
		GarmentBodyWireframe,
		GarmentBodyHidden,
		ToggleGarmentBones,
		ToggleGarmentNormals,
		ToggleGarmentWinding,
		ToggleGarmentWireOverlay,
		ToggleGarmentSeams,
		GarmentLayersAllOpaque,
		GarmentLayersAllTranslucent,
		GarmentLayersAllWireframe,
		GarmentLayerCycleBodice,
		GarmentLayerCycleSleeves,
		GarmentLayerCycleCuffs,
		GarmentLayerCycleCollar,
		GarmentLayerCycleTrousers,
		ShirtBoningNone,
		ShirtBoningSeams,
		ShirtBoningPrincess,
		ShirtBoningHorizontal,
		ShirtBoningChevron,
		ShirtBoningDiamond,
		PainterModeSelect,
		PainterModePaint,
		PainterClearAll,
		PainterFillTriangle,
		PainterFillQuad,
		PainterFillRing,
		PainterFillColumn,
		ModeTightsDesign,
		ToggleStageTights,
		GarmentLayerCycleTightsWaistband,
		GarmentLayerCycleTightsBrief,
		GarmentLayerCycleTightsLegs,
		TightsColourBlack,
		TightsColourNavy,
		TightsColourRed,
		TightsColourWhite,
		TightsColourGreen,
		TightsColourBlue,
		TightsColourGold,
		ModeBodywearDesign,
		ToggleStageBodywear,
		GarmentLayerCycleBodywearFabric,
		BodywearStyleVCutBriefs,
		BodywearStyleVCutSwimsuit,
		BodywearStyleLeotard,
		BodywearMeshTopNone,
		BodywearMeshTopSleeveless,
		BodywearMeshTopSleeved,
		BodywearMeshTopUnderbust,
		ModelMorphWaistNip0,               // Model morph waist nip: 0% (unchanged)
		ModelMorphWaistNip4,               // Model morph waist nip: 4%
		ModelMorphWaistNip7,               // Model morph waist nip: 7%
		ModelMorphWaistNip10,              // Model morph waist nip: 10%
		BodywearLeotardSleeveSleeveless,
		BodywearLeotardSleeveCap,
		BodywearLeotardSleeveShort,
		BodywearLeotardSleeveLong,
		BodywearMeshBodysuitOff,
		BodywearMeshBodysuitOn,
		BodywearMeshBodysuitMatchSkin, // Re-apply the neck-sampled skin colour to the mesh bodysuit
		BodywearLeotardNecklineScoop,
		BodywearLeotardNecklineCrew,
		BodywearLeotardNecklineVNeck,
		BodywearLeotardNecklineSquare,
		BodywearLeotardNecklineSweetheart,
		BodywearLeotardNecklineHalter,
		BodywearLeotardNecklineTurtleneck,
		BodywearColourBlack,
		BodywearColourNavy,
		BodywearColourRed,
		BodywearColourWhite,
		BodywearColourGreen,
		BodywearColourBlue,
		BodywearColourGold,
		HeadwearNone,
		HeadwearBowler,
		HeadwearTopHat,
		HeadwearArmet,
		HeadwearBascinet,
		HeadwearPokeBonnet,
		HeadwearSpoonBonnet,
		HeadwearCapoteBonnet,
		ToggleArmourCuirass,
		ToggleArmourShoulderStraps,
		ToggleArmourCuisse,
		ToggleArmourPoleyn,
		ToggleArmourGreave,
		ToggleArmourRerebrace,
		ToggleArmourCouter,
		ToggleArmourVambrace,
		ToggleArmourGauntlets,
		ToggleArmourSabatons,
		ShieldNone,
		ShieldBuckler,
		ShieldHeater,
		ShieldKite,
		ShieldRound,
		MailNone,
		MailChainmail,
		MailScale,
		ModeKeyFramePose,
		ModeHairEditor,
		PoseGroupFullBody,
		PoseGroupHeadNeck,
		PoseGroupLeftArm,
		PoseGroupRightArm,
		PoseGroupLeftHand,
		PoseGroupRightHand,
		PoseGroupLeftLeg,
		PoseGroupRightLeg,
		PoseGroupLeftToes,
		PoseGroupRightToes,
		PoseBonePrev,
		PoseBoneNext,
		PoseResetBone,
		PoseHandGripCylinder,
		PoseHandFlatPalm,
		PoseResetGroup,
		PoseResetAll,
		PoseToggleRestrictToGroup,
		PoseToggleBones,
		PoseToggleSeeThrough,
		PoseFocusGroup,
		PoseViewReset,
		PoseSavedPrev,
		PoseSavedNext,
		PoseNew,
		PoseSave,
		PoseDelete,
		CapturePoseToKeyFrames,
		ToggleWeaponKeyframes,
		WeaponKeyframePrev,
		WeaponKeyframeNext,
		PoseVariationOff,
		PoseVariationOn,
		CombatModeSport,
		CombatModeCombat,
		HairToggleShow,
		HairApplyCards,
		HairViewFront,
		HairViewBack,
		HairViewLeft,
		HairViewRight,
		HairViewFrontLeft,
		HairViewFrontRight,
		HairViewBackThreeQuarter,
		HairViewTop,
		HairPreviewColour,
		HairPreviewNormal,
		HairPreviewGloss,
		HairPreviewAO,
		HairPreviewTangent,
		HairCardAdd,
		HairCardRemove,
		HairPartingNew,
		HairPartingDelete,
		HairPartingMoveUp,
		HairPartingMoveDown,
		HairPartingMirror,
		HairPartingShow,
		HairPartingGenerateLeft,
		HairPartingGenerateRight,
		HairPartingClearLeft,
		HairPartingClearRight,
		HairPartingFlowLeft,
		HairPartingFlowRight,
		HairPartingClearFlowLeft,
		HairPartingClearFlowRight,
		HairTabPartings,
		HairTabBuns,
		HairTabStyles,
		HairBunNew,
		HairBunMove,
		HairBunDelete,
		HairBunGenerate,
		HairBunSpecSave,
		HairBunSpecLoad,
		HairStyleSaveSEXML,
		HairStyleSaveModel,
		HairStyleLoad,
		HairStyleRefresh,
		HairStyleClearBaked,
		MorphSave,               // Saves the Model morph settings under the name in the morph name box, as content/animatrix/morphs/<name>.morph.sexml
		MorphLoad,               // Loads the morph named in the morph name box into the Model morph settings
		ModeAnalysis,
		CombatRecordToggle,
		CombatSnapshot,
		CombatRecordExpandToggle,
		AnalysisRefreshLogs,
		AnalysisPlayPause,
		AnalysisStepBack,
		AnalysisStepForward,
		AnalysisToggleLoop,
		AnalysisSaveLoop,
		AnalysisResetView,
		HairBunShapeRing,                     // Selected bun or ponytail is a ring bun
		HairBunShapePonytail,                // Selected bun or ponytail is a braided ponytail
		HairBraidChannelRGB,                 // Braid Textures panel channel filter
		HairBraidChannelR,
		HairBraidChannelG,
		HairBraidChannelB,
		HairBraidChannelA,
		HairBraidZoomAll,                    // Braid Textures panel view: 2x2 grid or single enlarged map
		HairBraidZoomColour,
		HairBraidZoomNormal,
		HairBraidZoomSRMF,
		HairBraidZoomTangent,
		FxEnabledOff,                        // Combat effects off
		FxEnabledOn,                         // Combat effects on
		ModeBraidEditor,                     // Switch to the Braid Editor mode
		BraidPatternPlain,                   // Braid Editor: plain 3-strand over-under pattern
		BraidPatternRound4,                  // Braid Editor: 4-strand counter-rotating round pattern
		BraidPatternFishtail,                // Braid Editor: two-half fishtail chevron pattern
		BraidPatternRope,                    // Braid Editor: helical rope twist pattern
		BraidApplyTexture,                   // Braid Editor: View combo, Fibres
		BraidClearTexture,                   // Braid Editor: View combo, Tubes
		BraidViewReset,                      // Braid Editor: reset the orbit camera to frame the tubes
		BodywearMeshBodysuitSleeveless,     // Mesh bodysuit cut at the armholes; BodywearMeshBodysuitOn is the sleeved mesh
		ButtonsSleeveOff,
		ButtonsSleeveOn,
		ButtonsShirtOff,
		ButtonsShirtOn,
		ButtonsCollarOff,
		ButtonsCollarOn,
		ButtonsHalterOff,
		ButtonsHalterOn,
		ButtonsHalterAuto,
		BodywearClosureAuto,
		BodywearClosureButtons,
		BodywearClosureZip,
		BodywearClosureNone,
		ZipperMetalBrass,
		ZipperMetalNickel,
		ZipperMetalGunmetal
	};

	// The values the panel's sliders set
	enum class EAnimatrixSetting : int32
	{
		TimeScale = 0,       // 0.05 to 2
		Speed = 1,           // The target speed, 0 to 6 metres a second
		BodyTransparency = 2, // 0 to 1
		SwingSpeed = 3,  // 0.1 to 2, the Weapons mode
		DummyDistance = 4, // Metres from the middle of the floor to the attack dummy, the Weapons mode
		Aggression = 5,    // 0 cautious to 1 aggressive, the Weapons mode AI
		WindSpeed = 6,     // 0 to 15 metres a second, the Cloth mode
		WindYaw = 7,       // -180 to 180 degrees, the way the wind blows, the Cloth mode
		Gustiness = 8,     // 0 steady to 1 squally, the Cloth mode
		ClothStiffness = 9, // 0 limp to 1 stiff, the bend links of the cloth
		ClothDamping = 10, // 0 to 2 per second, the damping of the cloth's motion
		ShirtNarrowness = 11,    // -1 wide/loose to +1 narrow/fitted bodice
		ShirtLength = 12,        // -0.12 cropped to +1.00 long, metres below waist
		ShirtSleeveLength = 13,  // 0.20 short cap to 1.95 full wrist
		ShirtUpperArmTaper = 14, // -1 flared to +1 tapered at upper arm
		ShirtWristTaper = 15,    // -1 flared to +1 tapered at cuff/wrist
		ShirtCuffHeight = 16,    // 0 no cuffs to 0.12 m
		SoleHeight = 17,         // 0.005 to 0.05 m, the thickness of the shoe soles
		SoleToeRise = 18,        // 0 to 0.03 m, the toe spring of the shoe soles
		SoleHeelElevation = 19,  // 0 to 0.03 m, how far the heel is raised above the forefoot
		ShoeCollarHeight = 20,   // 0.02 to 0.12 m, the height of the shoe collar entrance above the sole top
		ShirtGloss = 21,         // 0 to 1, the gloss of the shirt material
		TrouserGloss = 22,       // 0 to 1, the gloss of the trouser material
		SoleGloss = 23,          // 0 to 1, the gloss of the sole
		UpperGloss = 24,         // 0 to 1, the gloss of the top of the shoe upper
		ClothGloss = 25,         // 0 to 1, the gloss of the hanging cloth of the Cloth mode
		BootHeight = 26,         // 0.08 to 0.42 m, the height of the top of the boot shaft above the sole top
		ShoeToeCapArch = 27,     // -0.02 to 0.06 m, the extra lift of the toe cap of a closed shoe or boot, as a Dutch clog
		ShoeHeelSlope = 28,      // 5 to 45 degrees, the foot slope of a Heeled-Shoe from heel down to ball
		ShoeFootBend = 29,       // -50 to 30 degrees, the Shoe Design stage: the bend of the feet relative to the legs at the ankles, positive toes up
		ShoeWellingtonToeCapThickness = 30, // 0.001 to 0.003 m (1 to 3 mm), extrusion depth of the Wellington front toe cap
		TightsSheerness = 31,               // 0 to 1, how sheer the tights are facing the camera
		TightsGloss = 32,                   // 0 to 1, nylon/microfiber gloss of the tights
		TightsBandHeightMm = 33,            // 10 to 60 mm, height of the elastic waistband
		TightsBandThicknessMm = 34,         // 0.5 to 5.0 mm, outward extrusion of the elastic waistband
		BodywearSheerness = 35,             // 0 to 1, how sheer the bodywear is facing the camera
		BodywearGloss = 36,                 // 0 to 1, fabric gloss of the bodywear
		BodywearVCutAngle = 37,             // 30 to 60 degrees, upward angle of the front V-cut leg opening
		BodywearBriefHeight = 38,           // 0.45 to 1.15, top edge height from crotch (0) to waist (1) and just above waist
		BodywearBackCurve = 39,             // 0 to 1, V-cut swimsuit back U-curve scoop depth toward the waist
		BodywearCupRadius = 40,             // 0.1 to 0.35 m, V-cut swimsuit upper cup arc radius per breast
		BodywearMeshTopSheerness = 41,      // 0 to 1, how sheer the swimsuit turtle-neck mesh top is facing the camera
		BodywearExtrusionMm = 42,           // 0 to 3 mm, outward extrusion with inward rim for leotard and V-cut briefs
		BodywearMeshCollarSheerness = 43,   // 0 to 1, how sheer the swimsuit turtleneck collar is facing the camera
		BodywearMeshCollarHeightMm = 44,    // 10 to 30 mm, vertical height of the upright swimsuit turtleneck collar
		ModelMorphWaistAbove = 45,          // 0.02 to 0.30 m, distance above the waist line where the waist nip blend begins
		ModelMorphWaistBelow = 46,          // 0.02 to 0.30 m, distance below the waist line where the waist nip blend begins
		ModelMorphUpperLeg = 47,            // 0 to 0.5, fractional lengthening of the upper legs (hip to knee)
		ModelMorphLowerLeg = 48,            // 0 to 0.5, fractional lengthening of the lower legs (knee to ankle)
		ModelMorphBulk = 49,                // 0.75 to 2.0, body girth factor in X and Y, not the head
		ModelMorphTorsoLength = 50,         // 0.75 to 1.25, torso and arm length factor, not the legs or the head
		ModelMorphArmSize = 51,             // 0.75 to 3.0, arm cross-section width factor (not length) and lower-to-upper shoulder vertical scale
		HeadwearScale = 52,
		HeadwearClearance = 53,
		HeadwearVerticalOffset = 54,
		HeadwearTilt = 55,
		HeadwearThickness = 56,
		HeadwearCrownHeight = 57,
		HeadwearBrimWidth = 58,
		HeadwearBrimCurl = 59,
		HeadwearCrownFlare = 60,
		HeadwearRingCount = 61,
		HeadwearEyeSlotHeight = 62,
		HeadwearEyeSlotAngle = 63,
		HeadwearVisorProjection = 64,
		HeadwearCrownPoint = 65,
		HeadwearNasalLength = 66,
		HeadwearNasalWidth = 67,
		HeadwearNasalProjection = 68,
		HeadwearBonnetBrimDepth = 69,
		HeadwearBonnetBrimFlare = 70,
		HeadwearBonnetCrownHeight = 71,
		HeadwearBonnetRibbonLength = 72,
		HeadwearGloss = 73,
		ArmourCuirassClearance = 74,
		ArmourCuirassThickness = 75,
		ArmourCuirassLowerTrim = 76,
		ArmourCuirassUpperTrim = 77,
		ArmourStrapWidth = 78,
		ArmourStrapThickness = 79,
		ArmourLegRingCount = 80,
		ArmourLegClearance = 81,
		ArmourLegThickness = 82,
		ArmourPoleynRadius = 83,
		ArmourArmRingCount = 84,
		ArmourArmClearance = 85,
		ArmourArmThickness = 86,
		ArmourCouterRadius = 87,
		ArmourGauntletClearance = 88,
		ArmourGauntletThickness = 89,
		ArmourFingerStrapWidth = 90,
		ArmourFingerStrapThickness = 91,
		ArmourMetalGloss = 92,
		ArmourSabatonLameCount = 93,
		ArmourSabatonLameThickness = 94,
		ArmourSabatonCuffHeight = 95,
		ArmourSabatonToePoint = 96,
		ArmourShieldScale = 97,
		ArmourShieldThickness = 98,
		ArmourShieldCurvature = 99,
		ArmourShieldBossRadius = 100,
		ArmourShieldFaceGloss = 101,
		ArmourMailSize = 102,
		ArmourMailDensity = 103,
		CombatTimeScale = 104,
		CombatIntentionInterval = 105,
		OpponentIntentionInterval = 106,
		PoseBonePitch = 107,
		PoseBoneYaw = 108,
		PoseBoneRoll = 109,
		PoseVariationRange = 110,  // 1 to 4 degrees, the Combat mode pose variation
		PoseVariationPeriod = 111, // 100 to 400 ms, how long each random orientation lasts in guard
		CombatHitRagdoll = 112,    // 0 to 2000 ms, Combat mode hit ragdoll duration before returning to guard
		CombatGuardReflex = 113,   // 0 to 250 ms, human reflex reaction time from guard before reactive parry/evade
		HairStrandCount = 114,     // 20 to 256, number of 1-pixel hair strands in the 256x2048 hair card strip
		HairLength = 115,          // 0.1 to 1.0 bias of the strand tips in the second half of the strip; 1.0 spreads them evenly
		HairTangleChance = 116,    // 0 to 1, likelihood that a hair strand varies in path as it descends
		HairTangleAmount = 117,    // 0 to 1, lateral amplitude of tangled strand path variation
		HairSeed = 118,            // 1 to 999, random seed for the procedural hair strands
		HairCardLength = 119,      // 0.0127 to 0.45 m, placed hair card length from 0.5 inch to shoulder length
		HairCardTipWidth = 120,    // 0.01 to 0.18 m, placed hair card width at the bottom tip
		HairPartingCardsPerLayer = 121, // 1 to 24 cards per layer along the left side of the selected parting
		HairPartingLayers = 122,        // 1 to 6 layers stepping outward from the parting
		HairPartingLayerSpacing = 123,  // 0.002 to 0.030 m between parting layers
		HairPartingFanAngle = 124,      // 0 to 90 degrees fan spread along the parting
		HairPartingLength = 125,        // 0.0127 to 0.45 m card length for the left side of the selected parting
		HairPartingTipWidth = 126,      // 0.01 to 0.18 m card tip width for the left side of the selected parting
		HairPartingLateral = 127,       // 1 to 9 lateral wave level for the left side of the selected parting
		HairPartingCurl = 128,          // 1 to 9 end curl level for the left side of the selected parting
		HairPartingRightCardsPerLayer = 129, // 1 to 24 cards per layer along the right side
		HairPartingRightLayers = 130,        // 1 to 6 layers stepping outward from the parting on the right
		HairPartingRightLayerSpacing = 131,  // 0.002 to 0.030 m between layers on the right
		HairPartingRightFanAngle = 132,      // 0 to 90 degrees fan spread on the right
		HairPartingRightLength = 133,        // 0.0127 to 0.45 m card length on the right
		HairPartingRightTipWidth = 134,      // 0.01 to 0.18 m card tip width on the right
		HairPartingRightLateral = 135,       // 1 to 9 lateral wave level on the right
		HairPartingRightCurl = 136,          // 1 to 9 end curl level on the right
		HairPartingGather = 137,             // 0 to 1 flow gather on the left side (0 parallel, 1 converge to guide end)
		HairPartingRightGather = 138,        // 0 to 1 flow gather on the right side (0 parallel, 1 converge to guide end)
		HairBunRings = 139,                  // 1 to 8 rings in the selected hair bun
		HairBunTubeRadius = 140,             // 0.004 to 0.050 m tube radius of each ring
		HairBunBraidPitch = 141,             // 0.008 to 0.080 m length of one braid repeat along the bundle
		HairBunRadius = 142,                 // 0.010 to 0.120 m radius of the bottom ring
		HairBunHeight = 143,                 // 0.010 to 0.150 m dome height
		HairBunTwist = 144,                  // -180 to 180 deg rotation about surface normal
		// 145 is reserved (formerly the bun strand setting), so the values of the settings after it do not change
		CombatRecordBufferMB = 146,          // 16 to 1024 MB rolling combat log buffer size
		AnalysisScrubFrame = 147,            // 0 to frameCount-1 frame index in Analysis playback
		AnalysisSpeed = 148,                 // 0.05 to 2.0 slow-motion playback speed in Analysis mode
		AnalysisLoopStart = 149,             // 0 to frameCount-1 loop start frame in Analysis mode
		AnalysisLoopEnd = 150,               // 0 to frameCount-1 loop end frame in Analysis mode
		ModelMorphHeadSize = 151,            // 0 to 20, percent increase of the head and neck size (headSize 1.0 to 1.2)
		ModelMorphLegSize = 152,             // -20 to 50, percent change of the leg bulk (legSize 0.8 to 1.5)
		HairBunTilt = 153,                   // -60 to 60 deg lean of the selected bun axis
		HairBunDepth = 154,                  // 0 to 2 relief of the braid texture on the selected bun
		HairTailLength = 155,                // 0.05 to 0.80 m length of a braided ponytail
		HairTailRootRadius = 156,            // 0.005 to 0.050 m radius of the ponytail at the scalp
		HairTailTipRadius = 157,             // 0.002 to 0.040 m radius of the ponytail at the tip
		HairTailCurve = 158,                 // 0 to 1 how sharply the ponytail turns down
		FxMaxParticles = 159,                // 1024 to 65536 points of sparks, blood and cut lines live at once
		FxSparkLifetime = 160,               // 0.2 to 0.6 seconds
		FxSparkCount = 161,                  // 1 to 64 sparks at a steel on steel contact
		FxSparkSize = 162,                   // Metres, the radius of a spark sprite
		FxSparkBrightness = 163,             // 0 to 2, multiplies the spark colour
		FxSparkSpeed = 164,                  // m/s, the fastest a spark leaves the contact
		FxBloodLifetime = 165,               // 0.05 to 5 seconds
		FxBloodCount = 166,                  // 1 to 64 drops where a weapon hits flesh
		FxBloodSize = 167,                   // Metres, the radius of a blood drop sprite
		FxBloodBrightness = 168,             // 0 to 2, multiplies the blood colour and opacity
		FxCutLifetime = 169,                 // Seconds a cut point stays on her
		FxCutSize = 170,                     // Metres, the radius of a cut point sprite
		FxCutSpacing = 171,                  // Metres between the points of a cut line
		FxDripInterval = 172,                // Mean seconds between drips from one cut point, 0 for none
		ModelMorphTShape = 173,              // 0 to 25, percent extra sideways width at the shoulders (tShape 0.0 to 0.25)
		BraidStrandCount = 174,              // 2 to 8 interwoven tubes in the Braid Editor
		BraidCrossingPitch = 175,            // 0.02 to 0.25 m vertical distance per crossing cycle
		BraidLateralSpread = 176,            // 0.005 to 0.08 m horizontal half-amplitude of the weave
		BraidTubeRadius = 177,               // 0.003 to 0.035 m base radius of each tube
		BraidTaper = 178,                    // 0 to 0.95 fraction of tube radius lost toward the tip
		BraidTightness = 179,                // 0 to 1 flattens weave depth and tube cross-section
		BraidTotalLength = 180,              // 0.10 to 1.20 m vertical height of the braid
		BraidLengthSegments = 181,           // 16 to 240 vertical samples along each tube
		BraidRadialSegments = 182,           // 6 to 24 sides around each tube circumference
		ShirtBoningStiffness = 183,          // 0 to 1, solver stiffness of the ~1 cm boning band along active shirt seams
		ShirtSeamDepth = 184,                // 0 to 0.006 m (0 to 6 mm), valley-and-puff relief along active shirt boning seams
		BraidFibreCount = 185,               // 50 to 5000 fibres per braid bundle
		BraidStrays = 186,                   // 0 to 1 stray drift and flyaway lift
		BraidClumps = 187,                   // 10 to 20 clumps per braid bundle
		BraidClumpTightness = 188,           // 0 to 1 pull of each fibre toward its clump centre
		BraidFlatness = 189,                 // 0 to 1 plait flatness: front-to-back swing and bundle thickness against the sideways swing
		BodywearMeshBodysuitSheerness = 190, // 0 to 1, how sheer the leotard mesh bodysuit is facing the camera
		BodywearMeshBodysuitGloss = 191,     // 0 to 1, fabric gloss of the leotard mesh bodysuit
		BodywearMeshBodysuitThickness = 192, // 0 to 5 mm outward thickness of the mesh bodysuit; 0 replaces the body exactly
		ButtonSize = 193,                    // 4 to 30 mm, diameter of a garment button
		ButtonSpacing = 194,                 // 6 to 80 mm, centre spacing of neighbouring garment buttons
		ButtonShadow = 195,                  // 0 to 1, contact shadow of the garment buttons
		ZipperLength = 196,                  // 60 to 450 mm, length of the concealed leotard back zipper
		ZipperPullPosition = 197,            // 0 to 1, position of the zipper pull along the closure (0 top, 1 bottom)
		ZipperToothSize = 198,               // 2 to 8 mm, pitch of the interlocking metal zipper teeth
		Count = 199
	};

	// The name and the hint of a slider of a setting, as the panel and its floating hint box show them. Throws if the setting is out of range
	[[nodiscard]] cstr GetSettingLabel(EAnimatrixSetting setting);
	[[nodiscard]] cstr GetSettingHint(EAnimatrixSetting setting);

	// The floating hint box beside the panel, which describes the slider the cursor is over, or that the left button is dragging: the very slider whose tuning lights her bones
	struct HintBoxInfo
	{
		cstr title;             // The slider's name. Valid until the panel is next updated
		cstr text;              // What the slider does, unwrapped, as GetWalkTuning(...).hint or GetSettingHint give it
		int32 lineCount;        // Lines the text wraps into
		bool isTruncated;       // True if the screen was too short for all the lines
		GuiRect rect;           // Where the box is placed on the screen, pixels
		GuiRect laidOutRect;    // Where GR last laid it out, which is rect a frame after it moved
		GuiRect sliderRect;     // The row of the slider it describes, name and value, which the box never overlaps
	};

	ROCOCO_INTERFACE IAnimatrixActions
	{
		virtual void Execute(EAnimatrixAction action) = 0;

		// Which fighter the next apparel action, setting or colour of the left panel edits: 0 the shared doll and the main combatant, 1 the opposition
		virtual void SetApparelEditFighter(int32 fighter) = 0;
		virtual void SetSetting(EAnimatrixSetting setting, float value) = 0;

		// Sets the walk parameter of the tuning live, as its slider does, clamped to the slider's range
		virtual void SetWalkTuning(EWalkTuning tuning, float value) = 0;

		// A colour chosen with the colour picker of the clothing panel: part 0 shirt body, 1 shirt sleeves, 2 shirt cuffs, 3 trousers. Choosing a sleeve or cuff colour stops it matching
		virtual void SetClothingColour(int32 part, RGBAb colour) = 0;

		// Selects a hair parting by index in the Hair Editor's partings combo box
		virtual void SelectHairParting(int32 index) = 0;
		virtual void SelectHairBun(int32 index) = 0;
		virtual void SelectHairBunSpec(int32 index) = 0;
		virtual void SelectHairStyleItem(int32 index) = 0;
		virtual void SelectCombatHairstyle(int32 fighterIndex, int32 index) = 0;
		// A morph combo: index -1 is (Current), which changes nothing, -2 is (None), the unmorphed body, and 0 up is a saved morph
		virtual void SelectMorphPreset(int32 fighterIndex, int32 index) = 0;
		virtual void SelectAnalysisLog(int32 index) = 0;
	};

	ROCOCO_INTERFACE IHairPreviewRenderer
	{
		virtual void RenderHairPreview(Graphics::IGuiRenderContext& g) = 0;
		virtual void RenderHairBraidPreview(Graphics::IGuiRenderContext& g) = 0;
	};

	ROCOCO_INTERFACE IAnimatrixGui
	{
		// Builds the GR frame and its panel, once
		virtual void Build() = 0;

		// Docks the panel to the right hand side of the screen, as tall as the screen. Call before GR renders, with the span of the screen
		virtual void Layout(Vec2i screenSpan) = 0;

		// True while a channel box of a colour picker of the clothing panel has the keyboard focus, so the keys typed there are not taken as shortcuts
		virtual bool IsEditingColour() const = 0;
		virtual bool IsEditingText() const = 0;
		virtual void GetPoseNameText(OUT char* buffer, int32 capacity) const = 0;
		virtual void GetHairStyleNameText(OUT char* buffer, int32 capacity) const = 0;
		virtual void GetHairBunSpecNameText(OUT char* buffer, int32 capacity) const = 0;
		virtual void SetSavedHairStyleNames(const cstr* names, int32 count, cstr mainSelected, cstr oppSelected) = 0;
		virtual void SetSavedBunSpecNames(const cstr* names, int32 count) = 0;
		virtual void GetMorphNameText(int32 fighterIndex, OUT char* buffer, int32 capacity) const = 0;
		// The saved morphs, by name, for the morph combos of the locomotion and combat modes. chosen[0] and chosen[1] are the morphs chosen for the main fighter and the opponent, or empty
		virtual void SetSavedMorphNames(const cstr* names, int32 count, cstr chosenMain, cstr chosenOpponent) = 0;

		// Refreshes the property rows, the sliders and toggles from the telemetry and the walk settings the doll has, and the status line. A slider the user moved since the last update sets its value through the actions
		virtual void Update(const StageTelemetry& telemetry, const Dolls::IK::WalkSettings& walk, cstr presetName, cstr status) = 0;

		// Shows the page of the tab
		virtual void SelectTab(EPanelTab tab) = 0;
		[[nodiscard]] virtual EPanelTab SelectedTab() const = 0;

		// Every mouse event, before GR has it, so the panel knows which tuning slider the cursor is over, and which one the left button is dragging, which stays active while it is held, wherever the cursor goes
		virtual void OnMouse(const MouseEvent& me) = 0;

		// True if the mouse event lands on, or continues a left press on, a row of the clothing panel that the design screen on show locks, so GR must not be given it
		virtual bool BlocksClothingMouse(const MouseEvent& me) = 0;

		// If a channel box of a colour picker that the design screen on show locks has the keyboard focus, takes the focus away and returns true
		virtual bool DropLockedColourFocus() = 0;

		// Dims the rows of the clothing panel that the design screen on show locks. Call after GR has rendered
		virtual void DrawLockedClothing(Graphics::IGuiRenderContext& g) = 0;

		// The tuning whose slider is being dragged, else the one whose row the cursor is over, on the tab on show, or None. None while the panel is hidden. Of the sliders of the top bar, which have no tuning, None
		[[nodiscard]] virtual EWalkTuning ActiveTuning() const = 0;

		// The text the Speed slider of the top bar shows, in metres a second and miles an hour, such as "1.4 m/s (3.1 mph)". False if there is no such slider
		[[nodiscard]] virtual bool TryGetSpeedSliderText(char* text, size_t capacity) const = 0;

		// The floating hint box, which shows for the slider that is active, top bar sliders included, to the left of the panel. False, and the info untouched, while it is hidden: the cursor is over no slider, or the panel is hidden. It is not a target of the mouse
		[[nodiscard]] virtual bool TryGetHintBox(HintBoxInfo& info) const = 0;

		virtual void SetPanelCollapsed(bool isCollapsed) = 0;
		[[nodiscard]] virtual bool IsPanelCollapsed() const = 0;

		// The centre on the screen of the button that does the action, as GR last laid it out, for a click. False if there is no such button or it has no area
		[[nodiscard]] virtual bool TryGetButtonCentre(EAnimatrixAction action, Vec2i& centre) const = 0;

		// The point on the screen that is the fraction 0 to 1 along the slot of the slider of the setting, for a click. False if there is no such slider or it has no area
		[[nodiscard]] virtual bool TryGetSliderPoint(EAnimatrixSetting setting, float fraction, Vec2i& point) const = 0;

		// As above, for the slider of a tuning. False if its tab is not on show
		[[nodiscard]] virtual bool TryGetTuningSliderPoint(EWalkTuning tuning, float fraction, Vec2i& point) const = 0;

		// True if the screen point is on the panel, when it shows, so a drag there is the panel's, not the camera's
		[[nodiscard]] virtual bool IsOverPanel(Vec2i screenPoint) const = 0;

		// 0 if the cursor is over the Left Generate button, 1 if it is over the Right Generate button, otherwise -1
		[[nodiscard]] virtual int32 HoveredPartingGenerateSide(Vec2i screenPoint) const = 0;

		// The screen span given to Layout, and the panel's rectangle as GR last laid it out
		virtual void GetLayout(Vec2i& screenSpan, GuiRect& panelRect) const = 0;

		// The toolbar at the top left of the screen: the File menu and the tools of the modes, Locomotion and Character Customization. Face shows the Face page and hides the tabs, Locomotion the reverse
		virtual void SetMode(EAnimatrixMode mode) = 0;
		[[nodiscard]] virtual EAnimatrixMode Mode() const = 0;
		virtual void SetFileMenuOpen(bool isOpen) = 0;
		[[nodiscard]] virtual bool IsFileMenuOpen() const = 0;
		virtual void SetKeyFramesMenuOpen(bool isOpen) = 0;
		[[nodiscard]] virtual bool IsKeyFramesMenuOpen() const = 0;
		// The ping path of the icon of a tool of the toolbar, or nullptr if the action has no icon
		[[nodiscard]] virtual cstr ToolIconPath(EAnimatrixAction action) const = 0;
		// Refreshes the Face page, and the face row of the Stage tab
		virtual void UpdateFacePage(const FacePageInfo& info) = 0;
		// Refreshes the Weapons page
		virtual void UpdateWeaponsPage(const WeaponTelemetry& info) = 0;

		// The clothing and armour of each combat fighter, 0 the main combatant and 1 the opposition, which the left panel's fighter groups show
		virtual void SetCombatApparel(int32 fighter, const StageTelemetry& apparel) = 0;
		// Refreshes the Profiling section of the left apparel panel from the clothing profiler
		virtual void UpdateApparelProfile() = 0;

		// Refreshes the Cloth page
		virtual void UpdateClothPage(const ClothTelemetry& info) = 0;
		virtual void UpdateShoeDesignPage(const ShoeDesignTelemetry& info) = 0;
		virtual void UpdateGarmentDesignPage(Apparel::EGarmentStudioKind kind, const GarmentDesignTelemetry& info) = 0;
		virtual void UpdatePosePage(const PoseStageTelemetry& info) = 0;
		virtual void UpdateHairPage(const HairCardTelemetry& info) = 0;
		virtual void SetSavedCombatLogNames(const cstr* names, int32 count, int32 selectedIndex) = 0;
		virtual void UpdateAnalysisPage(const AnalysisTelemetry& info) = 0;
		virtual void UpdateBraidPage(const BraidEditorTelemetry& info) = 0;
		[[nodiscard]] virtual GuiRect HairStripPreviewRect() const = 0;
		[[nodiscard]] virtual GuiRect HairBraidPreviewRect() const = 0;
		[[nodiscard]] virtual GuiRect HairViewRect(Vec2i span) const = 0;

		// Draws the hair strip preview within the Hair Card panel, under the popups and menus drawn after that panel.
		// Pass nullptr to stop drawing it. The renderer must remain valid until it is unregistered
		virtual void SetHairPreviewRenderer(IHairPreviewRenderer* renderer) = 0;

		virtual void Free() = 0;
	};

	[[nodiscard]] IAnimatrixGui* CreateAnimatrixGui(Platform& platform, IAnimatrixActions& actions);

	// What the command line gave, see animatrix.main.win32.cpp
	struct AnimatrixOptions
	{
		HString assets;          // -assets:<dir> the cooked assets, which stand in for the doll's AssetFolder, else blank
		HString config;          // -config:<file> a ping path, such as !animatrix/sprint.sexml, or the name of a file in content/animatrix/, else blank for default.sexml
		HString doll;            // -doll:<file> the doll SEXML to use instead of the preset's: a ping path, such as !animatrix/dolls/marysue.doll.sexml, or a name, such as marysue, for content/animatrix/dolls/<name>.doll.sexml. Blank for the preset's own
		float speed = -1.0f;     // -speed:<m/s> overrides the preset's Playback Speed when 0 or more
		float timeScale = -1.0f; // -timescale:<x> overrides the preset's Playback TimeScale when more than 0
		bool isSelfTest = false; // -selftest runs the self-tests on the third frame and reports them to the self-test log
		bool isNullRenderer = false; // -null-renderer, mplat's headless renderer: the face goes to the S-expression null face renderer
	};

	// ---- animatrix.selftest.cpp ----

	// What a person at the keyboard does to the app and sees of it, and nothing of how it is made. The self-tests drive the app through this and judge it by what it shows, so the app can be refactored without them being rewritten
	ROCOCO_INTERFACE IAnimatrixTestHost : IAnimatrixActions
	{
		// The keyboard and the mouse. The key is a Windows virtual key code, and is released if isUp
		virtual void PressKey(uint16 vkey, bool isUp) = 0;
		virtual void SendMouse(const MouseEvent& me) = 0;

		// Runs the app for that many frames, each of 1/60 s of real time: held keys act, the stage advances, and the panel is refreshed
		virtual void AdvanceFrames(int32 frames) = 0;

		// Asks the OS for the files that changed, as every frame does, which hot reloads the active preset if it is one
		virtual void PumpFileChanges() = 0;

		// Sets the doll file as -doll: does: a ping path, or the name of a file in content/animatrix/dolls/ such as marysue, or blank for the doll file each preset names. It applies to presets loaded after, and to hot reloads
		virtual void SetDollOverride(cstr pingPathOrName) = 0;

		// Loads the preset at the ping path and shows it. False, with the reason in Status, if it cannot be loaded
		virtual bool LoadPreset(cstr pingPath) = 0;

		// Shows a config as if it had been loaded from a file
		virtual void ShowConfig(const AnimatrixConfig& config) = 0;

		// Saves what is on show, the live speed, time scale, camera and walk included, beside the active preset. False if it could not be written
		[[nodiscard]] virtual bool TrySaveShown(HString& savedPingPath) = 0;

		// What is on show
		[[nodiscard]] virtual const AnimatrixConfig& Config() const = 0;
		[[nodiscard]] virtual cstr PresetPingPath() const = 0;
		[[nodiscard]] virtual int32 PresetCount() const = 0;
		[[nodiscard]] virtual int32 HotReloadCount() const = 0;
		[[nodiscard]] virtual cstr Status() const = 0;         // The status line of the panel
		[[nodiscard]] virtual cstr DollError() const = 0;      // Why the doll or the sky is missing, or blank
		virtual void GetTelemetry(StageTelemetry& telemetry) const = 0;
		[[nodiscard]] virtual bool TryGetLiveWalkSettings(Dolls::IK::WalkSettings& walk) const = 0;
		virtual void GetCameraPose(Vec3& eye, Vec3& target) const = 0;

		// The position of the light that casts the shadow, as the renderer is given it. False if the scene has no lights
		[[nodiscard]] virtual bool TryGetKeyLight(Vec3& position) const = 0;

		// The camera as the renderer is given it: worldToCamera takes a world point to camera space, x right, y up, looking down -z
		virtual void GetWorldToCamera(Matrix4x4& worldToCamera) const = 0;

		// The world to screen matrix as the renderer is given it, and her model matrix while the face view is on (false if it is off)
		virtual void GetWorldToScreen(Matrix4x4& worldToScreen) const = 0;
		[[nodiscard]] virtual bool TryGetFaceViewModelMatrix(Matrix4x4& model) const = 0;

		// The world to screen matrix and her face model matrix captured when the skinned objects of the last frame were drawn. False if none was drawn yet
		[[nodiscard]] virtual bool TryGetDrawnFaceFrame(Matrix4x4& worldToScreen, Matrix4x4& model) const = 0;

		// The panel
		[[nodiscard]] virtual bool TryGetButtonCentre(EAnimatrixAction action, Vec2i& centre) const = 0;
		[[nodiscard]] virtual bool IsOverPanel(Vec2i screenPoint) const = 0;
		[[nodiscard]] virtual bool IsPanelCollapsed() const = 0;
		[[nodiscard]] virtual bool TryGetSliderPoint(EAnimatrixSetting setting, float fraction, Vec2i& point) const = 0;
		[[nodiscard]] virtual bool TryGetTuningSliderPoint(EWalkTuning tuning, float fraction, Vec2i& point) const = 0;
		virtual void GetPanelLayout(Vec2i& screenSpan, GuiRect& panelRect) const = 0;
		[[nodiscard]] virtual EPanelTab SelectedTab() const = 0;

		// The text the Speed slider of the top bar shows, in metres a second and miles an hour, such as "1.4 m/s (3.1 mph)". False if there is no such slider
		[[nodiscard]] virtual bool TryGetSpeedSliderText(char* text, size_t capacity) const = 0;

		// The floating hint box, see IAnimatrixGui. False while it is hidden
		[[nodiscard]] virtual bool TryGetHintBox(HintBoxInfo& info) const = 0;

		// Reads back the bone mesh as the renderer was given it: the number of triangles, the corners of one and what it is part of. False if the index is out of range or the mesh has none
		[[nodiscard]] virtual int32 BoneMeshTriangleCount() const = 0;
		[[nodiscard]] virtual bool TryGetBoneMeshTriangle(int32 index, Vec3& a, Vec3& b, Vec3& c) const = 0;
		[[nodiscard]] virtual EBoneMeshPart BoneMeshTrianglePart(int32 index) const = 0;
		// The toolbar, its File menu and the modes
		[[nodiscard]] virtual EAnimatrixMode Mode() const = 0;
		[[nodiscard]] virtual bool IsFileMenuOpen() const = 0;
		[[nodiscard]] virtual cstr ToolIconPath(EAnimatrixAction action) const = 0;
		// File > Exit under -selftest is recorded rather than closing the app
		[[nodiscard]] virtual bool WasExitRequested() const = 0;
		// Her face: the sculpt, the makeovers and the renderer that draws it
		[[nodiscard]] virtual IFaceStudio& FaceStudio() = 0;
		// Where a point of the model space of her face is on the screen while the face view is on, as the mouse would click it. False if the face view is off or the point is behind the camera
		[[nodiscard]] virtual bool TryProjectModelPoint(cr_vec3 modelPoint, Vec2i& screen) const = 0;
		// Where the handle of a node is drawn on the screen, its centre in pixels unrounded and its radius in pixels, as the mouse picks it. False if it is not drawn: off the view, facing away from the camera, or hidden behind her face
		[[nodiscard]] virtual bool TryGetFaceNodeHandle(int32 node, Vec2& centre, float& radius) const = 0;
		// What the Weapons mode shows
		virtual void GetWeaponTelemetry(WeaponTelemetry& telemetry) const = 0;
		// What the Cloth mode shows
		virtual void GetClothTelemetry(ClothTelemetry& telemetry) const = 0;
		virtual void GetShoeDesignTelemetry(ShoeDesignTelemetry& telemetry) const = 0;
		virtual void GetGarmentDesignTelemetry(Apparel::EGarmentStudioKind kind, GarmentDesignTelemetry& telemetry) const = 0;
	};

	// Runs the self-tests on the app, reporting to the self-test log. The options are those the app was started with. Returns the number of checks that failed
	[[nodiscard]] int32 RunAnimatrixSelfTests(Platform& platform, IAnimatrixTestHost& host, const AnimatrixOptions& options);

	// ---- animatrix.app.cpp ----

	[[nodiscard]] IApp* CreateAnimatrixApp(Platform& platform, const AnimatrixOptions& options);

	// ---- animatrix.selftest.log.win32.cpp ----

	// Appends text to the self-test log, <solution folder>log.YYYY-MM-DD.txt, where the solution folder is the one with rococo.all.sln (build\ of the repo), else the exe's folder, and to the debugger's output (OutputDebugString).
	// Each write is handed to the OS before it returns. A headless run that cannot open the file reports to the debugger's output alone
	void SelfTestWrite(cstr text);
	void SelfTestPrintf(_Printf_format_string_ cstr format, ...);

	// The full path of the log, UTF-8, once it is open, else blank
	[[nodiscard]] cstr SelfTestLogPath();
}
