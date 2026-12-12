// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// rococo.animatrix: a locomotion workbench. An MPLAT app, built as HV is, that shows a doll walking and running on a track under the procedural walk of the doll house (IDollWalker, rococo.dolls.walk.h),
// in slow motion or at any speed, with a GR overlay to drive it. Everything is set up in C++: there are no scripts. The doll, its bones, the stage and every parameter of the walk come from a SEXML file, such as
// content/animatrix/default.sexml, which is hot reloaded when it is saved. No C++ here knows a bone name or a doll path

#include <rococo.types.h>
#include <rococo.maths.h>
#include <rococo.dolls.walk.h>
#include <rococo.strings.h>

namespace Rococo
{
	struct Platform;
	struct IApp;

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
		MAX_STAGE_STEPS = 8       // Steps across the track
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

	// The doll and the names of its parts. Nothing here has a default: the SEXML file names every bone
	struct DollSettings
	{
		HString path;                        // Ping path of the doll, such as !models/<name>.doll.s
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
		bool armSwing = true;                // False: the arms are not given to the walk
		SectionSettings sections[MAX_DOLL_SECTIONS];
		int32 sectionCount = 0;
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
	};

	struct PlaybackSettings
	{
		float speed = 1.4f;                  // The speed asked of the walk at the start, metres a second
		float timeScale = 1.0f;              // 1 real time, 0.25 a quarter speed, and so on
		float fixedStepSeconds = 1.0f / 60.0f; // The simulation always advances in steps of this, the number per frame set by the time scale, so slow motion is the same motion slowed
	};

	// Everything an animatrix SEXML file holds
	struct AnimatrixConfig
	{
		HString name;                // A title for the GUI
		DollSettings doll;
		StageSettings stage;
		PlaybackSettings playback;
		Dolls::IK::WalkSettings walk; // Every parameter of the walk and the run. Those a file leaves out keep the defaults of WalkSettings
	};

	// ---- animatrix.config.cpp ----

	// Parses the text of a SEXML file into the config, which is first reset to its defaults. Throws with the file name and the position of the error: an unknown directive or attribute, a value of the wrong kind,
	// or a doll without the bones the walk needs
	void ParseConfig(cstr name, cstr sexmlText, AnimatrixConfig& config);

	// Loads and parses the file at the ping path, as ParseConfig does
	void LoadConfig(IO::IInstallation& installation, cstr pingPath, AnimatrixConfig& config);

	// Writes the config as SEXML, every field, so that ParseConfig gives back exactly the same config
	void FormatConfig(const AnimatrixConfig& config, Strings::StringBuilder& sb);

	// Saves the config as SEXML at the system path
	void SaveConfig(crwstr sysPath, const AnimatrixConfig& config);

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
		int32 walkState;        // EWalkState
		int32 wraps;            // Times the doll was taken back to the start of the track
		ECameraMode camera;
		bool stepsEnabled;
		int32 texturedSections; // Doll sections given their colour texture
		int32 untexturedSections; // Doll sections whose colour texture was not found, such as without -assets
	};

	ROCOCO_INTERFACE IStage
	{
		// Builds the track, its markers and steps, the lights, and loads, binds and starts the doll of the config. A doll that cannot be loaded is reported by DollError, and the stage runs without it
		virtual void Build(const AnimatrixConfig& config) = 0;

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

		// Free orbit: drag by pixels and zoom by wheel clicks
		virtual void OrbitBy(int32 dx, int32 dy) = 0;
		virtual void ZoomBy(int32 clicks) = 0;

		virtual void GetTelemetry(StageTelemetry& telemetry) const = 0;

		// The last error loading or setting up the doll, or blank
		[[nodiscard]] virtual cstr DollError() const = 0;

		// The walk settings the doll house holds for the doll now (IDollHouse.GetWalkSettings). Returns false if there is no doll
		[[nodiscard]] virtual bool TryGetLiveWalkSettings(Dolls::IK::WalkSettings& walk) const = 0;

		// The camera's position and the point it looks at, world space
		virtual void GetCameraPose(Vec3& eye, Vec3& target) const = 0;

		virtual void Free() = 0;
	};

	[[nodiscard]] IStage* CreateStage(Platform& platform);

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
		TogglePanel
	};

	ROCOCO_INTERFACE IAnimatrixActions
	{
		virtual void Execute(EAnimatrixAction action) = 0;
	};

	ROCOCO_INTERFACE IAnimatrixGui
	{
		// Builds the GR frame and its panel, once
		virtual void Build() = 0;

		// Refreshes the telemetry and status lines
		virtual void Update(const StageTelemetry& telemetry, cstr presetName, cstr status) = 0;

		virtual void SetPanelCollapsed(bool isCollapsed) = 0;
		[[nodiscard]] virtual bool IsPanelCollapsed() const = 0;

		// Routes a GR button click to the actions. Returns false if the button is not one of the panel's
		virtual bool OnButtonClick(int64 metaData) = 0;

		// The number of buttons of the panel and the meta data of each, for the self-test
		[[nodiscard]] virtual int32 ButtonCount() const = 0;
		[[nodiscard]] virtual int64 ButtonMeta(int32 index) const = 0;

		// The centre of a button on the screen, as GR last laid it out, for the self-test to click. False if there is no such button or it has no area
		[[nodiscard]] virtual bool TryGetButtonCentre(int64 metaData, Vec2i& centre) const = 0;

		// True if the screen point is on the panel, when it shows, so a drag there is the panel's, not the camera's
		[[nodiscard]] virtual bool IsOverPanel(Vec2i screenPoint) const = 0;

		// The text of the telemetry block as it was last set
		[[nodiscard]] virtual cstr TelemetryText() const = 0;

		virtual void Free() = 0;
	};

	[[nodiscard]] IAnimatrixGui* CreateAnimatrixGui(Platform& platform, IAnimatrixActions& actions);

	// ---- animatrix.app.cpp ----

	// What the command line gave, see animatrix.main.win32.cpp
	struct AnimatrixOptions
	{
		HString assets;          // -assets:<dir> the cooked assets, for the doll's textures (!textures/dolls/), else blank
		HString config;          // -config:<file> a ping path, such as !animatrix/sprint.sexml, or the name of a file in content/animatrix/, else blank for default.sexml
		float speed = -1.0f;     // -speed:<m/s> overrides the preset's Playback Speed when 0 or more
		float timeScale = -1.0f; // -timescale:<x> overrides the preset's Playback TimeScale when more than 0
		bool isSelfTest = false; // -selftest runs the self-tests on the third frame and reports them to the self-test log
	};

	[[nodiscard]] IApp* CreateAnimatrixApp(Platform& platform, const AnimatrixOptions& options);

	// ---- animatrix.selftest.log.win32.cpp ----

	// Appends text to the self-test log, <solution folder>log.YYYY-MM-DD.txt, where the solution folder is the one with rococo.all.sln (build\ of the repo), else the exe's folder, and to the debugger's output (OutputDebugString).
	// Each write is handed to the OS before it returns. A headless run that cannot open the file reports to the debugger's output alone
	void SelfTestWrite(cstr text);
	void SelfTestPrintf(_Printf_format_string_ cstr format, ...);

	// The full path of the log, UTF-8, once it is open, else blank
	[[nodiscard]] cstr SelfTestLogPath();
}
