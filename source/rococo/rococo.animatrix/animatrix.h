// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// rococo.animatrix: a locomotion workbench. An MPLAT app, built as HV is, that shows a doll walking and running on a track under the procedural walk of the doll house (IDollWalker, rococo.dolls.walk.h),
// in slow motion or at any speed, with a GR overlay to drive it. Everything is set up in C++: there are no scripts. The doll, its bones, the stage and every parameter of the walk come from a SEXML file, such as
// content/animatrix/default.sexml, which is hot reloaded when it is saved. No C++ here knows a bone name or a doll path

#include <rococo.types.h>
#include <rococo.maths.h>
#include <rococo.dolls.walk.h>
#include <rococo.dolls.combat.h>
#include <rococo.strings.h>
#include <rococo.face.h>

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
		MAX_DOLL_FOLLOWERS = 4,   // Sub models that follow the IK of the body, such as a Face and Hair
		MAX_DOLL_SECTIONS = 32,   // Section textures and visibility
		MAX_DOLL_SKIN_FOLDS = 4,  // Sub models whose helper bones are folded into their ancestors
		MAX_FACE_NODES = 128,     // (FaceNode ...) directives: the landmarks of the face that Character Customization drags
		MAX_STAGE_STEPS = 8,      // Steps across the track
		MAX_WEAPONS = 8,          // (Weapon ...) directives of a weapons file
		MAX_GUARDS = 32,          // (Guard ...) directives
		MAX_SWINGS = 32,          // (Swing ...) directives
		MAX_SWING_KEYS = 8,       // (Key ...) children of a (Swing ...)
		MAX_BODY_CAPSULES = 24,   // (BodyCapsule ...) directives of a doll file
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

	enum class EWeaponHand : int32
	{
		Left = 0,
		Right = 1
	};

	// What a body capsule of the doll stands for. The weapon is kept out of every capsule but those of the forearms, which hold it, and its hilt out of none of the arms
	enum class EBodyPart : int32
	{
		Pelvis = 0,
		Torso,
		Head,
		UpperArm,
		Forearm,
		Thigh,
		Shin,
		Count
	};

	// A hand that holds a weapon: (WeaponHand (Side Left|Right) ...) in the doll file. The arm is the LeftArm or RightArm chain of the (Doll ...)
	struct WeaponHandSettings
	{
		bool isDefined = false;
		HString clavicle;            // The bone that follows a far reach (IDollRig::SetLimbReachBones), or blank
		HString fingers;             // The finger chains that close round the grip, separated by semicolons, each 2 to 4 bones root first, listed from the index finger to the little finger, or blank
		HString thumb;               // The thumb chain, 2 to 4 bones root first, or blank
		Vec3 palmCentre{ 0, 0, 0 };  // The centre of the palm, in the space of the hand bone, metres. Used only by a hand without finger chains, whose grip point is PalmDepth plus the radius of the grip along PalmNormal from it
		Vec3 palmNormal{ 0, 0, 1 };  // Roughly the way the palm faces, in the space of the hand bone. The palm frame is built from the finger bones; this only picks which of its two faces is the palm
		float palmDepth = 0.015f;    // Metres from the finger bases to the skin of the palm: the axis of the grip is this plus the grip's radius off the palm
		// The grasp: the hand is turned so that the grip runs diagonally across the palm, from the base of the index finger towards the heel of the hand, and each finger joint closes until its phalanx touches the grip
		Degrees gripDiagonal{ 25.0f };   // The angle of the grip's axis from the knuckle line (index base to little finger base), turned towards the wrist on the little finger side
		float gripInset = 0.012f;        // How far towards the wrist from the base of the index finger the grip's axis crosses, metres
		float fingerRadius = 0.009f;     // The radius of the capsule of each phalanx, metres
		float tipLength = 0.8f;          // The length of the last phalanx of a chain, which has no child bone to end it, as a fraction of the phalanx before it
		Degrees fingerFlex[3] = { Degrees{ 90.0f }, Degrees{ 100.0f }, Degrees{ 80.0f } }; // The most each joint of a finger closes, root first. A fourth joint takes the third's limit
		Degrees thumbFlex[3] = { Degrees{ 40.0f }, Degrees{ 60.0f }, Degrees{ 80.0f } };   // The same for the thumb, which closes towards the grip
		Degrees thumbOpposition{ 50.0f };  // The most the base of the thumb swings across the palm, so the thumb wraps round the grip rather than lying along it
		Vec3 rest{ 0.05f, 0.2f, 0.95f }; // Where the hand goes when the weapon does not need it, such as on the hip, in her facing space (x ahead, y to her left, z up from the floor), metres
	};

	// A capsule of her body, from the origin of one bone to the origin of another, the same bone for a sphere, plus offsets in her model space, which do not turn with the bone
	struct BodyCapsuleSettings
	{
		HString name;
		EBodyPart part = EBodyPart::Torso;
		HString from;
		HString to;
		Vec3 fromOffset{ 0, 0, 0 };
		Vec3 toOffset{ 0, 0, 0 };
		float radius = 0.1f;
	};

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

	struct WeaponRigSettings
	{
		WeaponHandSettings hands[2];   // Indexed by EWeaponHand
		BodyCapsuleSettings capsules[MAX_BODY_CAPSULES];
		int32 capsuleCount = 0;
	};

	// (Gaze ...) of the doll file: her eyes, and the head that turns slightly after them, in the Weapons mode. The bone names are the doll's: the C++ knows none
	struct DollGazeSettings
	{
		bool isDefined = false;
		HString eyesOf;                       // The follower whose skeleton has the eye bones, such as Face, or blank for the Body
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
		HString followers[MAX_DOLL_FOLLOWERS]; // Sub models that follow the body's IK (IDollHouse.FollowIK)
		int32 followerCount = 0;
		HString leftLeg;                     // Two bone chains root first, hip to ankle
		HString rightLeg;
		HString leftArm;                     // Two bone chains root first, shoulder to hand. Blank for an arm that does not swing
		HString rightArm;
		HString spine;                       // The spine the walk leans, root first, or blank
		HString pelvis;                      // A bone whose height the telemetry shows, such as the pelvis, or blank
		Vec3 modelForward{ 1, 0, 0 };        // The direction the doll faces in the model space of its bind pose
		HString face;                        // The follower whose vertices the Character Customization page sculpts and the makeovers change, such as Face. Blank for a doll without one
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
	// Positions are in her facing space: x ahead of her, towards her opponent, y to her left, z up from the floor, metres, with her standing, before her stance lowers her

	enum class EWeaponMaterial : int32
	{
		Steel = 0,
		Wood = 1
	};

	// What a swing is doing, as the keys of the swing name it
	enum class ESwingPhase : int32
	{
		None = 0,       // Not swinging: in guard
		Approach,       // From the guard she was in to the guard the swing starts from
		WindUp,
		Strike,
		FollowThrough,
		Recovery        // Back to the guard she was in
	};

	// Where a hand holds a weapon, metres along it from its butt, the end opposite the point
	// Which way the thumb of a gripping hand points along the weapon
	enum class EGripThumb : int32
	{
		Point = 0,  // Towards the point, as a sword or a spear is held
		Butt = 1    // Towards the butt, as an icepick grip
	};

	struct WeaponGrip
	{
		EWeaponHand hand = EWeaponHand::Right;
		float along = 0;
	};

	// A weapon: a rod along its length, from the butt (0) to the point, with an optional crosspiece across it and a pommel sphere at the butt. The grips say which hands hold it and where
	struct WeaponSettings
	{
		HString name;
		EWeaponMaterial material = EWeaponMaterial::Steel;
		float length = 1.0f;
		float radius = 0.015f;
		float tipRadius = 0;      // The radius at the point, which the rod tapers to. 0 is the radius, no taper
		float crossAlong = 0;     // Where the crosspiece is, metres from the butt. Its length is 0 for none
		float crossLength = 0;
		float crossRadius = 0.01f;
		float pommelRadius = 0;   // 0 for none
		float handleLength = 0;   // The length from the butt that is wrapped, drawn darker. 0 for none
		float gripRadius = 0;     // The radius the hands close round. 0 is the radius of the rod as drawn where it is held (WeaponGripRadius)
		float mass = 0;           // Kilograms, for the physics of the AI mode. 0 is 1.2
		float balanceAlong = -1;  // Its centre of mass, metres from the butt. Below 0 is a third of its length
		EGripThumb thumbs[2] = { EGripThumb::Point, EGripThumb::Point }; // Indexed by EWeaponHand
		WeaponGrip grips[2];
		int32 gripCount = 0;
	};

	// How she stands in guard, for a guard that leads with her left foot. A guard that leads with the right foot is the mirror image, left for right
	struct WeaponStance
	{
		Vec3 leadFoot{ 0.22f, 0.15f, 0 };   // Her ankles on the floor, facing space. The z is ignored: the ankle stays as high as it is in the bind pose
		Vec3 rearFoot{ -0.24f, -0.17f, 0 };
		Degrees leadFootYaw{ 10.0f };     // The turn of each foot from straight ahead, anticlockwise seen from above
		Degrees rearFootYaw{ -35.0f };
		EWeaponHand lead = EWeaponHand::Left; // The leading foot
		float crouch = 0.06f;             // How far her pelvis sinks, metres, which bends her knees
		Degrees hipYaw{ -20.0f };         // Her hips turned from facing ahead, anticlockwise seen from above: a left lead blades her right side back
		Degrees twist{ 10.0f };           // The turn of her spine above the hips (IDollRig::SetBodyTwist)
		Degrees lean{ 0.0f };             // Her spine pitched forward (IDollRig::SetBodyLean)
		float kneePole = 0.5f;            // How far ahead of the leg the knees bend towards, metres
	};

	// A guard: where the weapon is held and how it points, and how she stands. Unset stance attributes take those of the (Stance ...)
	struct GuardSettings
	{
		HString name;
		HString weapons;          // The names of the weapons that use it, separated by spaces
		Vec3 hold{ 0.3f, -0.1f, 1.0f };   // The hold of the weapon, the middle of its grips, facing space
		Vec3 point{ 1, 0, 0 };    // The way its point goes
		Vec3 edge{ 0, 0, -1 };    // The way its edge faces, made perpendicular to the point
		EWeaponHand lead = EWeaponHand::Left;
		float crouch = 0;
		Degrees twist{ 0 };
		Degrees lean{ 0 };
		bool hasLead = false;
		bool hasCrouch = false;
		bool hasTwist = false;
		bool hasLean = false;
	};

	// A key of a swing: the weapon at a time, seconds from the start of the swing proper (after the approach to the From guard), and the phase the swing is in up to it
	struct SwingKey
	{
		float time = 0;
		ESwingPhase phase = ESwingPhase::Strike;
		Vec3 hold{ 0.3f, -0.1f, 1.0f };
		Vec3 point{ 1, 0, 0 };
		Vec3 edge{ 0, 0, -1 };
	};

	// A swing: from the guard she is in to the From guard, through the keys to the To guard at Duration, and back to her guard over Recovery
	struct SwingSettings
	{
		HString name;
		HString weapons;          // The names of the weapons that can make it, separated by spaces
		HString from;             // The guard it starts from, or blank for the guard she is in
		HString to;               // The guard it ends in, or blank for the guard she is in
		float approach = 0.3f;    // Seconds from her guard to the From guard, if they differ
		float duration = 0.6f;    // Seconds from the From guard to the To guard
		float recovery = 0.5f;    // Seconds back to her guard
		float lunge = 0;          // How far she steps forward at full extension, metres, eased in over the approach and the swing and out over the recovery
		float slide = 0;          // How far the weapon slides forward through her hands at full extension, metres: its grips move back along it by this, towards the butt
		Dolls::Combat::EAttackKind kind = Dolls::Combat::EAttackKind::Cut; // (Kind Cut|Thrust): how it strikes, for the AI's choice of attack
		Dolls::Combat::VulnerableSpotSet targets; // (Targets "Head Throat ..."): the spots of a target it is meant for. None is any
		float reach = 0;          // (Reach ...): how far ahead of her its striking point gets, standing, metres. 0 measures it from the Strike keys
		SwingKey keys[MAX_SWING_KEYS];
		int32 keyCount = 0;
	};

	// The scene of the Weapons mode, its own and not the track's
	struct WeaponArenaSettings
	{
		float cameraDistance = 3.0f;
		float cameraHeight = 1.1f;      // Metres above the floor the camera looks at
		Degrees cameraYaw{ 50.0f };     // From ahead of her, anticlockwise seen from above
		Degrees cameraPitch{ 8.0f };
		float floorSize = 8.0f;
		float clearance = 0.02f;        // The gap the solver keeps between the weapon and the floor or her body, metres
		int32 solverIterations = 8;
		float handClearance = 0.1f;     // The length of the weapon beyond the top grip that may touch her arms and hands, metres
		float cameraFollowHz = 0.8f;    // How quickly the camera follows the fighters, the natural frequency of a critically damped spring, Hz. 0 follows at once
	};

	// ---- The AI mode of the Weapons mode: boxer's footwork, a fighter that picks moves, physics of the arms and weapon, and the balance of her lower body. Set by the weapons file ----

	// The two sets of footwork
	enum class EFootworkSet : int32
	{
		Planted = 0, // Both feet flat, a wide braced base, the knees flexed to take momentum
		Arched = 1   // Up on the balls of the feet, bouncing lightly, for quick advances and retreats
	};

	// The moves the fighter can make
	enum class EFighterMove : int32
	{
		Hold = 0,        // Keep doing what she is doing
		Advance,         // A step-drag forward: the lead foot, then the rear
		Retreat,         // A step-drag back: the rear foot, then the lead
		Bob,             // A dip from the knees and hips
		WeaveLeft,       // A U shaped slip under and out to her left
		WeaveRight,
		SwitchFootwork,  // Planted to arched or arched to planted
		Swing,           // One of the weapon's swings
		ChangeGuard,     // One of the weapon's guards
		Count
	};

	// (Footwork ...): the boxer's footwork of the AI mode. Metres, seconds and degrees
	struct FootworkSettings
	{
		float plantedWidth = 0.06f;       // How much further out to its side each foot goes from the guard's stance, planted
		float plantedCrouch = 0.06f;      // How much further her pelvis sinks, planted
		float archedWidth = 0.0f;
		float archedCrouch = 0.02f;
		float heelLift = 0.045f;          // How high the heels rise, arched, at the ankle, the foot pivoting about its ball
		float ankleToBall = 0.14f;        // From the ankle to the ball of the foot along the floor
		float bounceHeight = 0.02f;       // The dip of the bounce, arched
		float bounceRate = 2.2f;          // Bounces a second
		float plantedStep = 0.12f;        // The length of a step-drag, planted
		float archedStep = 0.24f;
		float plantedStepSeconds = 0.5f;  // The time of a whole step-drag, both feet
		float archedStepSeconds = 0.26f;
		float stepLift = 0.035f;          // How high a stepping foot clears the floor
		float setBlendSeconds = 0.25f;    // The time constant of the change from one set to the other
		float bobDepth = 0.12f;
		float bobSeconds = 0.45f;
		Degrees bobLean{ 10.0f };         // Her spine pitches forward in a bob, at the bottom
		float weaveWidth = 0.14f;         // How far her body slips to the side in a weave
		float weaveDepth = 0.08f;         // And how far it dips under
		float weaveSeconds = 0.6f;
		Degrees weaveRoll{ 9.0f };        // Her spine rolls into the slip
		float maxTravel = 1.2f;           // How far she may go ahead of or behind the middle of the floor
	};

	// (FighterAI ...): the fighter that picks the moves of the AI mode. The weights are relative chances of each move when she decides
	struct FighterAISettings
	{
		uint32 seed = 1789;               // The seed of its random choices, so a run can be seen again. 0 takes a seed from the clock
		float minThink = 0.35f;           // Seconds from one decision to the next, at random between these
		float maxThink = 1.1f;
		EFootworkSet startFootwork = EFootworkSet::Arched;
		float weights[(int32)EFighterMove::Count] = { 2, 3, 3, 2, 1.5f, 1.5f, 1, 2, 1 }; // Indexed by EFighterMove
	};

	// (ArmPhysics ...): the physics of her arms and the weapon. The guard or the swing and the solvers give the intention; the weapon and the masses of her hands and forearms, lumped
	// at the grips, are a rigid body driven towards it by stable PD muscles, so they lag, overshoot a little and keep correcting
	struct ArmPhysicsSettings
	{
		int32 substepHz = 360;            // Substeps a second, 240 to 1000
		float frequencyHz = 5.0f;         // The natural frequency of the muscles' response
		float dampingRatio = 0.55f;       // Below 1 overshoots a little
		float maxForce = 260.0f;          // Newtons
		float maxTorque = 70.0f;          // Newton metres
		float gravityFeedForward = 1.0f;  // The fraction of the weight the muscles carry before the PD
		float velocityFeedForward = 0.4f; // The fraction of the intention's own velocity the muscles chase: 0 lags most, 1 least
		float handMass = 1.2f;            // Kilograms of each gripping hand and forearm, at its grip
		bool inManualMode = false;        // Also run the physics when the AI is off
	};

	// (Balance ...): her lower body against the swing: the hips and lower torso turn against the angular momentum of the arms and weapon about the vertical,
	// and the pelvis shifts to keep her centre of mass over her feet
	struct BalanceSettings
	{
		float bodyMass = 58.0f;           // Kilograms of her body without the gripping hands and forearms
		float pelvisHeight = 0.95f;       // The height of her centre of mass standing, metres
		float trunkInertia = 1.6f;        // Kilogram square metres of her hips and lower torso about the vertical
		float counterFrequencyHz = 2.0f;  // The spring that brings the counter turn back
		float counterDampingRatio = 0.9f;
		Degrees maxCounterTurn{ 25.0f };
		float pelvisShiftSeconds = 0.12f; // The time constant of the shift of the pelvis
		float maxPelvisShift = 0.08f;     // Metres
		float footLength = 0.24f;         // Heel to toe, metres
		float footWidth = 0.09f;
		float heelToAnkle = 0.06f;        // From the back of the heel forward to the ankle
	};

	// (Dummy ...): the attack dummy of the Weapons mode, a wooden pell with a head, shoulders, arms and legs, in front of her along +x, facing her. Metres, degrees and hertz
	// What she fights in the Weapons mode: nothing, the attack dummy, or an opponent, a second doll that fights her as she fights it
	enum class EDummyMode : int32
	{
		None = 0,
		Dummy,
		Opponent,
		Count
	};

	struct DummySettings
	{
		EDummyMode mode = EDummyMode::Dummy; // At the start. (Mode None|Dummy|Opponent); (Shown false) is None. The panel's three way Dummy toggle sets it
		float distance = 2.6f;         // From the middle of the floor, where she starts, to its post
		float minDistance = 0.8f;      // The range of the panel's Dummy distance
		float maxDistance = 4.5f;
		float baseRadius = 0.28f;      // Its round foot
		float baseHeight = 0.06f;
		float hipHeight = 0.92f;       // The top of its legs
		float legSpread = 0.11f;       // Each leg's distance from the middle
		float legRadius = 0.05f;
		float waistRadius = 0.13f;
		float chestRadius = 0.17f;
		float shoulderHeight = 1.42f;
		float shoulderWidth = 0.42f;   // Shoulder to shoulder
		float armLength = 0.48f;
		float armRadius = 0.04f;
		float neckLength = 0.1f;
		float neckRadius = 0.05f;
		float headRadius = 0.11f;
		bool isMoving = false;         // It bobs and turns at the start. The panel's Moving toggles it
		float bobHeight = 0.05f;       // Up and down, either way
		float bobRate = 0.45f;         // Bobs a second
		Degrees turnAmplitude{ 25.0f }; // It turns this far either way about its post
		float turnRate = 0.18f;        // Turns a second
	};

	// (Attack ...): how the AI mode goes into an attack on the dummy: the entries and the charge (Dolls::Combat::CombatBalanceSettings), and how her legs and body carry each
	struct AttackSettings
	{
		Dolls::Combat::CombatBalanceSettings balance;
		float lungeCrouch = 0.12f;       // How much further her pelvis sinks at the full extension of a lunge
		Degrees lungeLean{ 12.0f };      // Her spine pitches forward this much into a lunge
		float lungeBodyShare = 0.6f;     // Her body goes this fraction of the lead foot's lunge, the rear foot anchored
		float stepBodyShare = 1.0f;      // And of an attacking step, the rear foot following
		float chargeStepSeconds = 0.2f;  // Each foot's quick step as she charges, arched
		float chargeStepLift = 0.06f;
		Degrees chargeLean{ 8.0f };      // Her spine pitches forward at full charge speed
		float brakeCrouch = 0.08f;       // Her pelvis sinks this much as she brakes at full deceleration, to absorb her momentum
		Degrees brakeLean{ 6.0f };       // And her spine pitches back this much
		float brakeWidth = 0.05f;        // Her feet go this much wider to brace
		float minStandOff = 1.0f;        // The closest she goes to the dummy's post, metres
		float maxAimShift = 0.18f;       // The most the strike is raised, lowered or moved aside to meet its spot, metres
		float centreOfMassHeight = 0.95f; // For the limit of her braking (Maths::Physics::GetMaxBalancedAcceleration)
		float supportAhead = 0.32f;      // From her centre of mass to the toes of her lead foot as she brakes
	};

	struct WeaponsSettings
	{
		WeaponSettings weapons[MAX_WEAPONS];
		int32 weaponCount = 0;
		WeaponStance stance;
		GuardSettings guards[MAX_GUARDS];
		int32 guardCount = 0;
		SwingSettings swings[MAX_SWINGS];
		int32 swingCount = 0;
		WeaponArenaSettings arena;
		FootworkSettings footwork;
		FighterAISettings fighter;
		ArmPhysicsSettings armPhysics;
		BalanceSettings balance;
		DummySettings dummy;                         // (Dummy ...)
		AttackSettings attack;                       // (Attack ...)
		Dolls::Combat::GazeScheduleSettings gaze;    // (Gaze ...): how often her eyes pick a spot of the dummy
		Dolls::Combat::ExchangeSettings exchange;    // (Exchange ...): sequences of attacks on the spot she looks at, withdrawal, and the wait by aggression
		Dolls::Combat::ParrySettings parry;          // (Parry ...): parries from an active guard, the forced guard of a parried attacker, and hits
	};

	enum class EPanelTab : int32
	{
		Stage = 0,
		Walk = 1,
		Run = 2,   // Run and sprint: a sprint is the run gait at the top of its speed, as the walker has no sprint parameters of its own
		Body = 3,  // The torso and the arms
		Face = 4,  // Character Customization: the landmark nodes and the makeovers. Shown by the Face tool of the toolbar, not by a tab
		Weapons = 5, // The Weapons mode: weapon, guard and swing. Shown by the Weapons tool of the toolbar, not by a tab
		Cloth = 6    // The Cloth mode: the wind and the cloth. Shown by the Cloth tool of the toolbar, not by a tab
	};

	// The page the toolbar puts on show
	enum class EAnimatrixMode : int32
	{
		Locomotion = 0,   // The walk on the track, with the Stage, Walk, Run/Sprint and Torso/Arms tabs
		Face = 1,         // Character Customization: the walk stops, she stands at the start in her bind pose, and the camera looks at her face, which the left button sculpts
		Weapons = 2,      // Weapons: a scene of its own, not the track's, in which she stands in a fighting stance, holds a weapon in a guard and swings it. Locomotion is frozen as it was while this shows
		Cloth = 3         // Cloth: a scene of its own, a square cloth anchored on the beam of a gallows, blown by a gusting wind. The other scenes are frozen as they were while this shows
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
		WeaponsSettings weapons;     // From the weapons file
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
	void ParseWeaponsFile(cstr name, cstr sexmlText, WeaponsSettings& weapons);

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

	// ---- animatrix.weapons.cpp: the geometry, the guards, the swings and the collision solver of the Weapons mode, apart from any scene ----

	// A weapon in a space: its hold, the middle of its grips, and its turn. The weapon's own axes are its edge (x), its flat (y) and its point (z)
	struct WeaponPose
	{
		Vec3 hold{ 0, 0, 0 };
		Quat rotation;
	};

	// The middle of the grips, metres from the butt, or half the length for a weapon with no grips
	[[nodiscard]] float WeaponHoldAlong(const WeaponSettings& weapon);

	// The pose with the hold at hold, the point along point and the edge as near edge as it can be, perpendicular to the point. False if point is zero or edge is parallel to it and no other way serves
	[[nodiscard]] bool TryMakeWeaponPose(cr_vec3 hold, cr_vec3 point, cr_vec3 edge, WeaponPose& pose);

	// The weapon's space to the pose's space: the weapon's axes, and its origin at the hold, so that a point of the weapon is (x, y, metres along from the butt minus WeaponHoldAlong)
	[[nodiscard]] Matrix4x4 WeaponPoseMatrix(const WeaponPose& pose);

	// The point of the weapon at metres along from its butt, on its axis, in the space of the frame
	[[nodiscard]] Vec3 WeaponPointAt(const WeaponSettings& weapon, cr_m4x4 frame, float along);

	// The radius the hands close round: (GripRadius ...) of the weapon, else the radius of its handle as drawn, else its radius
	[[nodiscard]] float WeaponGripRadius(const WeaponSettings& weapon);

	// True if the name is one of the names of the list, separated by spaces or commas
	[[nodiscard]] bool IsNamedIn(cstr nameList, cstr name);

	// The index of the weapon or guard of the name, or -1
	[[nodiscard]] int32 FindWeapon(const WeaponsSettings& weapons, cstr name);
	[[nodiscard]] int32 FindGuard(const WeaponsSettings& weapons, cstr name);

	// The stance of the guard: that of (Stance ...), mirrored for a right lead, with what the guard sets of its own
	void ResolveGuardStance(const WeaponsSettings& weapons, const GuardSettings& guard, WeaponStance& stance);

	// The pose of the weapon in the guard, facing space, lowered by the crouch of her stance
	[[nodiscard]] bool TryGetGuardPose(const GuardSettings& guard, float crouch, WeaponPose& pose);

	struct SwingSample
	{
		WeaponPose pose;
		ESwingPhase phase = ESwingPhase::None;
		bool isFinished = false;   // The time is past the recovery: the pose is her guard
	};

	// The pose of the weapon at seconds into the swing, facing space: positions on a Catmull-Rom spline through the keys, turns slerped between them. guard is the pose she swings from, and recovers to unless the swing has a To guard,
	// from and to are the poses of its From and To guards, or nullptr for her guard. The holds of the keys are lowered by the crouch, as the guards' are
	void SampleSwing(const SwingSettings& swing, const WeaponPose& guard, const WeaponPose* from, const WeaponPose* to, float crouch, float seconds, SwingSample& sample);

	// The seconds of the whole swing, from her guard back to it
	[[nodiscard]] float SwingTotalSeconds(const SwingSettings& swing, bool hasApproach);

	enum class EWeaponPart : int32
	{
		Rod = 0,
		Cross = 1,
		Pommel = 2
	};

	// A part of the weapon as a capsule, a to b, of the radius. A pommel is a sphere, a equal to b. alongA and alongB are the metres from the butt of the ends of a Rod
	struct WeaponSegment
	{
		Vec3 a{ 0, 0, 0 };
		Vec3 b{ 0, 0, 0 };
		float radius = 0;
		EWeaponPart part = EWeaponPart::Rod;
		float alongA = 0;
		float alongB = 0;
	};

	// The parts of the weapon in the frame (WeaponPoseMatrix of its pose): the rod, then the crosspiece and the pommel if it has them. Returns how many, at most 3
	int32 GetWeaponSegments(const WeaponSettings& weapon, cr_m4x4 frame, WeaponSegment* segments, int32 capacity);

	// A capsule of her body, world space
	struct BodyCapsule
	{
		Vec3 a{ 0, 0, 0 };
		Vec3 b{ 0, 0, 0 };
		float radius = 0;
		EBodyPart part = EBodyPart::Torso;
	};

	// Where the solver pushed the weapon out: the point of the weapon, the way it was pushed and how deep it was. capsule is the index of the body capsule, or -1 for the floor
	struct WeaponContact
	{
		Vec3 point{ 0, 0, 0 };
		Vec3 normal{ 0, 0, 1 };
		float depth = 0;
		int32 capsule = -1;
	};

	struct WeaponSolveResult
	{
		int32 iterations = 0;
		int32 contactCount = 0;    // Contacts written, at most the capacity
		float firstDepth = 0;      // The deepest penetration of the pose as it was given, metres, 0 if none
		float residualDepth = 0;   // The deepest left when the solver stopped, 0 if none
	};

	// Pushes the weapon out of the floor (z = floorZ) and the capsules, keeping clearance: each iteration takes the deepest penetration and turns the weapon about its hold, so the hands keep their grips,
	// to lift that point out, or, for a point near the hold or after half the iterations, moves it bodily. The rod is tested against the capsules only beyond handClearance past its top grip, and from the butt to there against the trunk (pelvis, torso, head) only, and no part against forearms;
	// the crosspiece and pommel are not tested against the arms. Reaching the pose matters less than not penetrating: the frame is changed in place
	WeaponSolveResult ResolveWeaponCollisions(const WeaponSettings& weapon, Matrix4x4& frame, const BodyCapsule* capsules, int32 capsuleCount, float floorZ, const WeaponArenaSettings& arena, WeaponContact* contacts, int32 contactCapacity);

	// Keeps both grips of a two handed weapon in front of her trunk, before the arm IK: a grip inside a trunk capsule (pelvis, torso, head), or behind the middle of the trunk within its width and not above her shoulders,
	// is brought forward by turning the weapon about the upright through the other grip, to its own side, or by moving the weapon forward bodily if both grips fail or turning cannot. Returns how many times it moved the weapon
	int32 KeepWeaponGripsInFront(const WeaponSettings& weapon, Matrix4x4& frame, const BodyCapsule* capsules, int32 capsuleCount, float clearance);

	// The lowest point of the weapon's surface, world z
	[[nodiscard]] float WeaponLowestPoint(const WeaponSettings& weapon, cr_m4x4 frame);

	[[nodiscard]] cstr SwingPhaseName(ESwingPhase phase);
	[[nodiscard]] cstr BodyPartName(EBodyPart part);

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
		bool areBonesDrawn;     // The bones are in the scene: Show Bones is on, her body is see through and she has a skeleton
		int32 skeletonBones;    // Bones of the pose of her body
		int32 boneSegments;     // Bones drawn, each from its parent's joint to its own: the bones with a parent that is not a root, that are not helper bones folded by (SkinFold ...), and that are not too short to see
		int64 boneMeshBuilds;   // Times the bone mesh was built from the pose, once a frame while the bones are drawn
		EWalkTuning tuning;     // The tuning whose slider is active, whose bones are highlighted and whose guide is drawn, or None
		int32 highlightedSegments; // Bones drawn highlighted, of the boneSegments
		int32 guideTriangles;   // Triangles of the guide of the tuning. The guide is drawn while its slider is active, whether or not the bones are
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

	ROCOCO_INTERFACE IStage
	{
		// Builds the track, its markers and steps, the lights, and loads, binds and starts the doll of the config. A doll that cannot be loaded is reported by DollError, and the stage runs without it
		virtual void Build(const AnimatrixConfig& config) = 0;

		// Puts the stage's own scene back: its lists of what is drawn, its lights and its camera, as another mode's scene replaced them. Its walk, pose and view are as they were left
		virtual void ActivateScene() = 0;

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
		// The name of the skinned renderer mesh of a sub model of the doll, the body or a follower, as the doll house names it. False if the doll has no such sub model
		[[nodiscard]] virtual bool TryGetSubModelMeshName(cstr subModel, HString& meshName) const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IStage* CreateStage(Platform& platform);

	// ---- animatrix.weapons.stage.cpp ----

	// What the Weapons mode shows, for the panel and the self-tests. The names are valid until the stage is built again
	struct WeaponTelemetry
	{
		bool hasDoll;
		cstr error;            // Why the mode cannot show, or blank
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
		EDummyMode dummyMode;  // What she fights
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
		virtual void SetSwingSpeed(float speed) = 0;
		virtual void SetShowVolumes(bool isShown) = 0;
		virtual void SetShowShirt(bool isShown) = 0;
		// The AI mode: she moves her feet like a boxer, bobs and weaves, and picks guards and swings herself, her arms and weapon driven by physics
		virtual void SetAIMode(bool isOn) = 0;
		// The attack dummy: its distance from the middle of the floor, metres, clamped to its settings, and whether it bobs and turns
		virtual void SetDummyDistance(float metres) = 0;
		virtual void SetDummyMoving(bool isMoving) = 0;
		// What she fights: nothing, the dummy, or an opponent, a second doll at the dummy's distance that fights her as she fights it. Opponent turns her AI on, so they fight at once
		virtual void SetDummyMode(EDummyMode mode) = 0;
		// The aggression of the AI's exchanges, 0 cautious to 1 aggressive, clamped
		virtual void SetAggression(float value) = 0;

		virtual void DragView(int32 dx, int32 dy) = 0;
		virtual void ZoomBy(int32 clicks) = 0;
		virtual void RotateViewBy(Degrees turn) = 0;
		virtual void ResetView() = 0;

		// The free camera. On: it starts exactly where the combat camera is and looking the same way, then stays where it is put: W A S D move it forward, left, back and right along
		// its view levelled to the floor, Up and Down arrows raise and lower it, and the drag and the turn keys look about it. The combat camera goes on following the fighters unseen,
		// so Off returns to it. R puts the free camera back where the combat camera is, looking the same way
		virtual void SetFreeCamera(bool isFree) = 0;
		[[nodiscard]] virtual bool IsFreeCamera() const = 0;
		// Moves the free camera by its own axes: forward along its levelled view, right along its right and up along the world's up, each -1 to 1, at the given speed in metres a second, for real seconds
		virtual void MoveFreeCamera(float forward, float right, float up, float metresPerSecond, float realSeconds) = 0;

		virtual void GetTelemetry(WeaponTelemetry& telemetry) const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IWeaponStage* CreateWeaponStage(Platform& platform);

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
		float maxStretch = 0;          // Of its most stretched structural link, a fraction over its rest length
		float kineticEnergy = 0;       // Joules
		float simulationMs = 0;        // The CPU time of the physics this frame
		float meshMs = 0;              // The CPU time of the normals and the vertex update this frame
		bool isWindOn = true;
		bool isDollShown = false;     // The doll of the config stands beside the gallows
		bool isShirtOn = false;       // She wears the shirt tailored to her
		bool isWireframe = false;     // The cloths are drawn as their edges only
		bool isShirtWindOn = false;   // The shirt is blown by the wind too: off, it only drapes, and its wind costs nothing
		bool hasShirt = false;        // The shirt is drafted, simulated and shown
		cstr doll = "";               // The doll, or why there is none
		cstr shirt = "";              // The shirt, or why there is none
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
		// The wind on the shirt, only while the wind is on: off by default, so the shirt drapes and costs nothing for the wind
		virtual void SetShirtWindOn(bool isOn) = 0;

		// The orbit camera about the cloth
		virtual void DragView(int32 dx, int32 dy) = 0;
		virtual void ZoomBy(int32 clicks) = 0;
		virtual void RotateViewBy(Degrees turn) = 0;
		virtual void ResetView() = 0;
		// Moves the orbit camera and its target together: forward towards the target and right, level, and up vertical, at metresPerSecond for realSeconds
		virtual void MoveView(float forward, float right, float up, float metresPerSecond, float realSeconds) = 0;

		virtual void GetTelemetry(ClothTelemetry& telemetry) const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IClothStage* CreateClothStage(Platform& platform);

	// ---- animatrix.weapons.footwork.cpp ----

	// What the footwork does to her this frame, added to the guard's stance. Facing space, metres
	struct FootworkPose
	{
		Vec3 leadFootShift{ 0, 0, 0 };   // Added to the lead ankle: the travel, the step and, in z, the lift of a stepping foot
		Vec3 rearFootShift{ 0, 0, 0 };
		float spread = 0;                // Each foot moves this much further out to its own side
		float heelLift = 0;              // How high both heels are raised at the ankle, pivoting about the balls of the feet
		Vec3 bodyShift{ 0, 0, 0 };       // Added to her model and carried by the weapon's intention: the travel, the bob, the weave, the bounce and the extra crouch (negative z)
		Degrees leanForward{ 0 };        // Added to the stance's lean
		Degrees rollLeft{ 0 };           // The roll of her spine to her left
		float arched = 0;                // 0 planted, 1 arched, between while it changes
		EFootworkSet set = EFootworkSet::Planted;
		EFighterMove move = EFighterMove::Hold; // The footwork move under way, or Hold
		Dolls::Combat::EAttackEntry entry = Dolls::Combat::EAttackEntry::StandStill; // The legwork of an attack under way, StandStill for none
		bool isAttacking = false;        // An attacking step or lunge is under way
		bool isCharging = false;         // She runs in
		bool isBraking = false;          // She brakes a charge into a planted base
		float speed = 0;                 // Of her body forward, metres a second
	};

	// The boxer's footwork of the AI mode, a system of its own: the two sets, the step-drags, the bounce, the bobs and the weaves. One move at a time
	ROCOCO_INTERFACE IBoxerFootwork
	{
		// Back to the middle of the floor, standing still in the set
		virtual void Reset(EFootworkSet set) = 0;
		virtual void SetFootwork(EFootworkSet set) = 0;
		[[nodiscard]] virtual EFootworkSet Footwork() const = 0;
		// Starts Advance, Retreat, Bob, WeaveLeft or WeaveRight. False if a move is under way or the move is not one of the footwork's
		[[nodiscard]] virtual bool TryStart(EFighterMove move) = 0;
		[[nodiscard]] virtual bool IsBusy() const = 0;
		// How far she has travelled forward from the middle of the floor, metres
		[[nodiscard]] virtual float Travel() const = 0;
		// Her body's speed forward, metres a second
		[[nodiscard]] virtual float Speed() const = 0;
		// How far behind (negative) and ahead of the middle of the floor she may travel, as the dummy allows
		virtual void SetTravelLimits(float behind, float ahead) = 0;
		// The legwork of an attack, timed to its strike: Step, a step-drag forward by metres whose lead foot lands as the strike does, at strikeSeconds, and the rear foot follows over the recovery;
		// Lunge, the lead foot driving forward by metres, the knees deep and her trunk leaning, the rear foot anchored, landing at strikeSeconds, then back to guard over recoverySeconds. StandStill starts nothing and is true.
		// False if a move is under way or she is charging
		[[nodiscard]] virtual bool TryStartAttackEntry(Dolls::Combat::EAttackEntry entry, float metres, float strikeSeconds, float recoverySeconds) = 0;
		// The charge: her body runs forward at speed, metres a second, the feet in quick alternating steps under it. Braking, she plants a wide base, sinks and leans back by the deceleration,
		// and her feet stop where she will. Speed 0 and not braking ends the charge, her feet closing under her
		virtual void SetCharge(float speed, float deceleration, bool isBraking) = 0;
		virtual void Update(float dt, OUT FootworkPose& pose) = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IBoxerFootwork* CreateBoxerFootwork(const FootworkSettings& settings, const AttackSettings& attack);

	// ---- animatrix.weapons.dummy.cpp ----

	// The attack dummy of the Weapons mode: where it stands, how it bobs and turns, and its vulnerable spots, live in world space, for her eyes and the AI's attacks (Dolls::Combat::ITargetBody).
	// Its dummy space has its post on the floor at the origin, +x the way it faces, towards her, +y its own left, z up. The mesh is the stage's
	ROCOCO_INTERFACE IAttackDummy : public Dolls::Combat::ITargetBody
	{
		virtual void Free() = 0;
		// Its clocks back to the start: standing straight at its height
		virtual void Reset() = 0;
		// Clamped to the settings' MinDistance and MaxDistance
		virtual void SetDistance(float metres) = 0;
		[[nodiscard]] virtual float Distance() const = 0;
		virtual void SetMoving(bool isMoving) = 0;
		[[nodiscard]] virtual bool IsMoving() const = 0;
		virtual void Advance(float dt) = 0;
		// Dummy space to world, this frame
		[[nodiscard]] virtual Matrix4x4 Frame() const = 0;
		// A spot in dummy space, for the marks of the mesh. False if the index is not of a spot
		[[nodiscard]] virtual bool TryGetLocalSpot(Dolls::Combat::TargetSpotIndex index, OUT Dolls::Combat::VulnerableSpot& spot) const = 0;
	};

	[[nodiscard]] IAttackDummy* CreateAttackDummy(const DummySettings& settings);

	// What the fighter knows when it decides
	struct FighterSense
	{
		float travel = 0;           // From the middle of the floor, metres
		float maxTravel = 1.0f;
		bool isFootworkBusy = false;
		bool isSwinging = false;
		int32 swingChoices = 0;
		int32 guardChoices = 0;
	};

	// A decision: the move, and for Swing or ChangeGuard the index of the swing or guard among the weapon's
	struct FighterDecision
	{
		EFighterMove move = EFighterMove::Hold;
		int32 choice = -1;
	};

	// The fighter of the AI mode: a random scheduler of moves, seeded so that a run repeats
	ROCOCO_INTERFACE IFighterAI
	{
		virtual void Reset() = 0;
		// Advances its clock, and when a decision is due and the move can start, decides. Otherwise Hold
		[[nodiscard]] virtual FighterDecision Think(float dt, const FighterSense& sense) = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IFighterAI* CreateFighterAI(const FighterAISettings& settings);

	[[nodiscard]] cstr FootworkSetName(EFootworkSet set);
	[[nodiscard]] cstr DummyModeName(EDummyMode mode);
	[[nodiscard]] cstr FighterMoveName(EFighterMove move);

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
		ResetWalk,       // The walk settings back to those of the preset as it was loaded, live
		FileMenu,        // Opens or closes the File menu of the toolbar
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
		ModeCloth,          // The Cloth tool of the toolbar
		ClothReset,         // Hangs the cloth still from the beam again
		ClothViewReset,     // The Cloth camera back to where it starts
		ToggleClothWind,    // The wind of the Cloth mode on or off, so the cloth can be seen to settle
		ToggleClothDoll,    // The doll of the Cloth mode shown or hidden
		ToggleClothShirt,   // Her tailored shirt on or off
		ToggleClothWireframe, // The cloths drawn as wireframes
		ToggleClothShirtWind, // The wind on the tailored shirt, on or off
		ToggleStageShirt,     // Skinned tailored shirt on the runner (Locomotion mode)
		ToggleWeaponShirt     // Skinned tailored shirt on the fencer (Weapons mode)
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
		Count = 11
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
		virtual void SetSetting(EAnimatrixSetting setting, float value) = 0;

		// Sets the walk parameter of the tuning live, as its slider does, clamped to the slider's range
		virtual void SetWalkTuning(EWalkTuning tuning, float value) = 0;
	};

	ROCOCO_INTERFACE IAnimatrixGui
	{
		// Builds the GR frame and its panel, once
		virtual void Build() = 0;

		// Docks the panel to the right hand side of the screen, as tall as the screen. Call before GR renders, with the span of the screen
		virtual void Layout(Vec2i screenSpan) = 0;

		// Refreshes the property rows, the sliders and toggles from the telemetry and the walk settings the doll has, and the status line. A slider the user moved since the last update sets its value through the actions
		virtual void Update(const StageTelemetry& telemetry, const Dolls::IK::WalkSettings& walk, cstr presetName, cstr status) = 0;

		// Shows the page of the tab
		virtual void SelectTab(EPanelTab tab) = 0;
		[[nodiscard]] virtual EPanelTab SelectedTab() const = 0;

		// Every mouse event, before GR has it, so the panel knows which tuning slider the cursor is over, and which one the left button is dragging, which stays active while it is held, wherever the cursor goes
		virtual void OnMouse(const MouseEvent& me) = 0;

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

		// The screen span given to Layout, and the panel's rectangle as GR last laid it out
		virtual void GetLayout(Vec2i& screenSpan, GuiRect& panelRect) const = 0;

		// The toolbar at the top left of the screen: the File menu and the tools of the modes, Locomotion and Character Customization. Face shows the Face page and hides the tabs, Locomotion the reverse
		virtual void SetMode(EAnimatrixMode mode) = 0;
		[[nodiscard]] virtual EAnimatrixMode Mode() const = 0;
		virtual void SetFileMenuOpen(bool isOpen) = 0;
		[[nodiscard]] virtual bool IsFileMenuOpen() const = 0;
		// The ping path of the icon of a tool of the toolbar, or nullptr if the action has no icon
		[[nodiscard]] virtual cstr ToolIconPath(EAnimatrixAction action) const = 0;
		// Refreshes the Face page, and the face row of the Stage tab
		virtual void UpdateFacePage(const FacePageInfo& info) = 0;
		// Refreshes the Weapons page
		virtual void UpdateWeaponsPage(const WeaponTelemetry& info) = 0;
		// Refreshes the Cloth page
		virtual void UpdateClothPage(const ClothTelemetry& info) = 0;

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
