// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The SEXML configuration of the animatrix: the doll, the stage, the playback and every parameter of the walk. See content/animatrix/default.sexml for the layout and the meaning of each field
#include "animatrix.h"
#include <rococo.mplat.h>
#include <rococo.sexml.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <sexy.types.h>
#include <Sexy.S-Parser.h>
#include <stddef.h>
#include <string.h>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Sex;
using namespace Rococo::Sex::SEXML;
using namespace Rococo::Dolls;
using namespace Rococo::Dolls::IK;

namespace
{
	enum class EWalkKind
	{
		Float,
		Angle,   // Degrees
		Flag     // bool in WalkSettings, boolean32 in WalkConfig
	};

	struct WalkParameter
	{
		cstr name;
		EWalkKind kind;
		size_t settingsOffset;
		size_t configOffset;
	};

#define WALK_F(field, name) { name, EWalkKind::Float, offsetof(WalkSettings, field), offsetof(WalkConfig, field) }
#define WALK_A(field, name) { name, EWalkKind::Angle, offsetof(WalkSettings, field), offsetof(WalkConfig, field) }
#define WALK_B(field, name) { name, EWalkKind::Flag, offsetof(WalkSettings, field), offsetof(WalkConfig, field) }

	// Every field of IK::WalkSettings, in its order, by the name it has in the SEXML files: the field name with a capital first letter
	const WalkParameter walkParameters[] =
	{
		// Pace
		WALK_F(speed, "Speed"),
		WALK_F(stepSeconds, "StepSeconds"),
		WALK_F(doubleSupportSeconds, "DoubleSupportSeconds"),
		WALK_F(maxStepMetres, "MaxStepMetres"),
		WALK_F(acceleration, "Acceleration"),
		WALK_A(turnRate, "TurnRate"),
		WALK_A(turnSlowdown, "TurnSlowdown"),

		// When a foot steps
		WALK_F(triggerMetres, "TriggerMetres"),
		WALK_F(turnTriggerMetres, "TurnTriggerMetres"),
		WALK_A(maxFootTwist, "MaxFootTwist"),
		WALK_F(settleMetres, "SettleMetres"),
		WALK_F(forcedStepReach, "ForcedStepReach"),
		WALK_F(leashStartReach, "LeashStartReach"),
		WALK_F(leashEndReach, "LeashEndReach"),
		WALK_F(leashStartDropMetres, "LeashStartDropMetres"),
		WALK_F(leashEndDropMetres, "LeashEndDropMetres"),

		// Body
		WALK_F(liftMetres, "LiftMetres"),
		WALK_F(crouchMetres, "CrouchMetres"),
		WALK_F(bobMetres, "BobMetres"),
		WALK_F(shiftMetres, "ShiftMetres"),
		WALK_F(pelvisForwardMetres, "PelvisForwardMetres"),
		WALK_F(legStretch, "LegStretch"),
		WALK_F(riseRate, "RiseRate"),
		WALK_F(maxPelvisDropMetres, "MaxPelvisDropMetres"),
		WALK_F(kneePoleMetres, "KneePoleMetres"),
		WALK_F(maxStepUpMetres, "MaxStepUpMetres"),
		WALK_F(maxStepDownMetres, "MaxStepDownMetres"),

		// Feet
		WALK_B(orientFeet, "OrientFeet"),
		WALK_B(alignToFloor, "AlignToFloor"),
		WALK_A(maxAnklePitch, "MaxAnklePitch"),
		WALK_A(maxAnkleRoll, "MaxAnkleRoll"),
		WALK_A(toeOffPitch, "ToeOffPitch"),
		WALK_A(heelStrikePitch, "HeelStrikePitch"),
		WALK_F(footSettleRate, "FootSettleRate"),
		WALK_F(tightrope, "Tightrope"),

		// Arms
		WALK_F(armSwingMetres, "ArmSwingMetres"),
		WALK_F(armHangFraction, "ArmHangFraction"),
		WALK_F(armOutwardsMetres, "ArmOutwardsMetres"),

		// Any direction
		WALK_F(strafeSpeedFraction, "StrafeSpeedFraction"),
		WALK_F(backpedalSpeedFraction, "BackpedalSpeedFraction"),
		WALK_F(footClearanceMetres, "FootClearanceMetres"),
		WALK_F(strafeSwingOutMetres, "StrafeSwingOutMetres"),
		WALK_A(ballStrikePitch, "BallStrikePitch"),
		WALK_A(pivotTurnRate, "PivotTurnRate"),

		// Running
		WALK_F(runThresholdSpeed, "RunThresholdSpeed"),
		WALK_F(runSpeed, "RunSpeed"),
		WALK_F(runStepSeconds, "RunStepSeconds"),
		WALK_F(runFlightSeconds, "RunFlightSeconds"),
		WALK_F(runMaxStepMetres, "RunMaxStepMetres"),
		WALK_F(runLiftMetres, "RunLiftMetres"),
		WALK_F(runCrouchMetres, "RunCrouchMetres"),
		WALK_F(runBounceMetres, "RunBounceMetres"),
		WALK_F(runAcceleration, "RunAcceleration"),
		WALK_F(runBlendRate, "RunBlendRate"),
		WALK_F(runArmSwingMetres, "RunArmSwingMetres"),
		WALK_F(runArmHangFraction, "RunArmHangFraction"),
		WALK_F(runLandingImpact, "RunLandingImpact"),

		// Landing
		WALK_F(landingDipMetres, "LandingDipMetres"),
		WALK_F(maxLandingDipMetres, "MaxLandingDipMetres"),
		WALK_F(landingStiffness, "LandingStiffness"),
		WALK_F(landingDamping, "LandingDamping"),
		WALK_F(autoLandingDropMetres, "AutoLandingDropMetres"),

		// Torso lean
		WALK_A(leanPerAcceleration, "LeanPerAcceleration"),
		WALK_A(runLean, "RunLean"),
		WALK_A(walkLean, "WalkLean"),
		WALK_A(bankPerAcceleration, "BankPerAcceleration"),
		WALK_A(maxLeanPitch, "MaxLeanPitch"),
		WALK_A(maxLeanRoll, "MaxLeanRoll"),
		WALK_F(leanRate, "LeanRate"),

		// Stairs
		WALK_F(stairMinRiseMetres, "StairMinRiseMetres"),
		WALK_F(stairStrideFraction, "StairStrideFraction"),
		WALK_F(stairLiftExtraMetres, "StairLiftExtraMetres"),
		WALK_A(stairLeanUp, "StairLeanUp"),
		WALK_A(stairLeanDown, "StairLeanDown"),
		WALK_F(stairBlendRate, "StairBlendRate"),

		// Looking round with a facing
		WALK_A(facingDeadZone, "FacingDeadZone"),
		WALK_A(maxTorsoTwist, "MaxTorsoTwist"),
		WALK_F(torsoTwistRate, "TorsoTwistRate")
	};

	constexpr int32 WALK_PARAMETER_COUNT = (int32)(sizeof(walkParameters) / sizeof(walkParameters[0]));

	// WalkConfig, the interop copy of WalkSettings, has one 4 byte member for each field of WalkSettings, so the table covers every field only if it has as many entries as WalkConfig has members
	static_assert(sizeof(WalkConfig) == 4 * WALK_PARAMETER_COUNT, "The walk parameter table of the animatrix has not got every field of WalkSettings (WalkConfig)");

	float ReadSettings(const WalkSettings& walk, const WalkParameter& p)
	{
		const uint8* base = reinterpret_cast<const uint8*>(&walk) + p.settingsOffset;
		switch (p.kind)
		{
		case EWalkKind::Angle:
			return reinterpret_cast<const Degrees*>(base)->degrees;
		case EWalkKind::Flag:
			return *reinterpret_cast<const bool*>(base) ? 1.0f : 0.0f;
		default:
			return *reinterpret_cast<const float*>(base);
		}
	}

	void WriteSettings(WalkSettings& walk, const WalkParameter& p, float value)
	{
		uint8* base = reinterpret_cast<uint8*>(&walk) + p.settingsOffset;
		switch (p.kind)
		{
		case EWalkKind::Angle:
			reinterpret_cast<Degrees*>(base)->degrees = value;
			break;
		case EWalkKind::Flag:
			*reinterpret_cast<bool*>(base) = value != 0;
			break;
		default:
			*reinterpret_cast<float*>(base) = value;
			break;
		}
	}

	const WalkParameter* FindWalkParameter(cstr name)
	{
		for (auto& p : walkParameters)
		{
			if (Eq(p.name, name))
			{
				return &p;
			}
		}
		return nullptr;
	}

	// The groups of bones, as flags
	constexpr uint32 PELVIS = (uint32)Animatrix::EBoneGroup::Pelvis;
	constexpr uint32 THIGHS = (uint32)Animatrix::EBoneGroup::Thighs;
	constexpr uint32 SHINS = (uint32)Animatrix::EBoneGroup::Shins;
	constexpr uint32 FEET = (uint32)Animatrix::EBoneGroup::Feet;
	constexpr uint32 SPINE = (uint32)Animatrix::EBoneGroup::Spine;
	constexpr uint32 UPPER_ARMS = (uint32)Animatrix::EBoneGroup::UpperArms;
	constexpr uint32 FOREARMS = (uint32)Animatrix::EBoneGroup::Forearms;
	constexpr uint32 HANDS = (uint32)Animatrix::EBoneGroup::Hands;
	constexpr uint32 LEGS = THIGHS | SHINS | FEET;
	constexpr uint32 ARMS = UPPER_ARMS | FOREARMS | HANDS;

	using Animatrix::EPanelTab;
	using Animatrix::EWalkGuide;
	using Animatrix::EWalkGait;

	// The sliders of the tunings, in the order of EWalkTuning. The ranges are what a human gait can plausibly use, inside the limits of IDollWalker.SetSettings, and wide enough for the presets' values
	const Animatrix::WalkTuningSpec walkTunings[] =
	{
		// label             parameter               tab              min     max     quantum  format          bones                     guide                        gait
		{ "Walk speed",      "Speed",                EPanelTab::Walk, 0.3f,   2.5f,   0.05f,   "%.2f m/s",     LEGS,                     EWalkGuide::StrideArc,       EWalkGait::Walk, "The fastest she will walk. Raise it for a brisker walk; the longest stride and the step time can still hold it lower." },
		{ "Step time",       "StepSeconds",          EPanelTab::Walk, 0.25f,  1.0f,   0.01f,   "%.2f s",       LEGS,                     EWalkGuide::StrideArc,       EWalkGait::Walk, "How long each foot spends swinging through the air. Lower it for quick, short steps; raise it for slow, long ones." },
		{ "Double support",  "DoubleSupportSeconds", EPanelTab::Walk, 0.0f,   0.3f,   0.01f,   "%.2f s",       FEET,                     EWalkGuide::StrideArc,       EWalkGait::Walk, "How long both feet stay on the floor between steps. Raise it for a careful, plodding walk; at 0 one foot lifts as the other lands." },
		{ "Longest stride",  "MaxStepMetres",        EPanelTab::Walk, 0.3f,   1.2f,   0.01f,   "%.2f m",       LEGS,                     EWalkGuide::StrideArc,       EWalkGait::Walk, "The longest step her feet will take. Raise it to let her stride out further at speed; lower it for shorter steps, which cap how fast she can walk." },
		{ "Step lift",       "LiftMetres",           EPanelTab::Walk, 0.0f,   0.3f,   0.005f,  "%.3f m",       SHINS | FEET,             EWalkGuide::StrideArc,       EWalkGait::Walk, "How high a swinging foot rises at mid step on flat ground. Raise it for a high march; lower it for a shuffle." },
		{ "Crouch",          "CrouchMetres",         EPanelTab::Walk, 0.0f,   0.15f,  0.005f,  "%.3f m",       PELVIS | THIGHS | SHINS,  EWalkGuide::PelvisRiseBar,   EWalkGait::Walk, "How far her hips sit below full standing height while she walks. Raise it for bent knees and a lower body; at 0 she walks tall." },
		{ "Hip bob",         "BobMetres",            EPanelTab::Walk, 0.0f,   0.08f,  0.001f,  "%.3f m",       PELVIS,                   EWalkGuide::PelvisRiseBar,   EWalkGait::Walk, "How far her hips rise at the middle of each step. Raise it for a bouncier walk; at 0 her hips stay level." },
		{ "Hip sway",        "ShiftMetres",          EPanelTab::Walk, 0.0f,   0.12f,  0.002f,  "%.3f m",       PELVIS,                   EWalkGuide::PelvisSwayBar,   EWalkGait::Walk, "How far her hips shift sideways over the foot she is standing on. Raise it for a swaggering walk; at 0 they stay centred." },
		{ "Pelvis forward",  "PelvisForwardMetres",  EPanelTab::Walk, -0.15f, 0.2f,   0.005f,  "%+.3f m",      PELVIS | THIGHS | SPINE,  EWalkGuide::PelvisForwardBar, EWalkGait::Walk, "How far her hips and body sit ahead of her feet while she moves, so her weight leads her legs. Raise it to tip her weight forwards, go negative to sit it back. It fades away when she stands still." },
		{ "Walk lean",       "WalkLean",             EPanelTab::Walk, -10.0f, 25.0f,  0.5f,    "%.1f deg",     SPINE,                    EWalkGuide::TorsoPitchArc,   EWalkGait::Walk, "How far her torso tips forward while she walks. Raise it to lean her into each step; go negative to lean her back. It fades away when she stands still." },
		{ "Leg stretch",     "LegStretch",           EPanelTab::Walk, 0.8f,   1.0f,   0.005f,  "%.3f",         THIGHS | SHINS,           EWalkGuide::None,            EWalkGait::Walk, "How far her legs may reach, as a fraction of their full length. Raise it for straighter, longer-reaching legs; lower it to keep the knees bent." },
		{ "Knee pole",       "KneePoleMetres",       EPanelTab::Walk, 0.1f,   2.0f,   0.05f,   "%.2f m",       THIGHS | SHINS,           EWalkGuide::KneePole,        EWalkGait::Walk, "How far ahead of each leg the point her knee bends towards sits. Raise it to keep her knees pointing steadily forwards; lower it and the knees are turned aside more easily." },
		{ "Toe off",         "ToeOffPitch",          EPanelTab::Walk, 0.0f,   60.0f,  1.0f,    "%.0f deg",     FEET,                     EWalkGuide::FootPitchArc,    EWalkGait::Walk, "How far her toes point down as a foot pushes off the floor. Raise it for a stronger roll through the toes; at 0 the foot lifts flat." },
		{ "Heel strike",     "HeelStrikePitch",      EPanelTab::Walk, 0.0f,   45.0f,  1.0f,    "%.0f deg",     FEET,                     EWalkGuide::FootPitchArc,    EWalkGait::Walk, "How far her toes point up as a heel lands at the end of a step. Raise it for a more pronounced heel first landing; at 0 the foot lands flat." },
		{ "Tightrope",        "Tightrope",            EPanelTab::Walk, 0.0f,   1.0f,   0.01f,   "%.2f",         LEGS,                     EWalkGuide::None,            EWalkGait::Walk, "How far her feet come in to the centre line as she walks forwards or back. At 1 one foot lands directly in front of the other, as on a tightrope; at 0 each leg keeps its own line. Standing and strafing keep her feet apart." },

		{ "Run above",       "RunThresholdSpeed",    EPanelTab::Run,  0.8f,   4.0f,   0.05f,   "%.2f m/s",     LEGS,                     EWalkGuide::None,            EWalkGait::Run, "The speed above which she breaks into a run. Raise it to keep her walking up to a higher speed; lower it to make her run sooner." },
		{ "Top run speed",   "RunSpeed",             EPanelTab::Run,  2.0f,   9.0f,   0.1f,    "%.1f m/s",     LEGS,                     EWalkGuide::StrideArc,       EWalkGait::Run, "The fastest she will run, in metres a second. Raise it for a faster sprint; the run stride and run step time can still hold it lower." },
		{ "Run step time",   "RunStepSeconds",       EPanelTab::Run,  0.2f,   0.8f,   0.01f,   "%.2f s",       LEGS,                     EWalkGuide::StrideArc,       EWalkGait::Run, "How long each foot spends swinging while she runs. Lower it for a quicker beat with more steps a second; raise it for slower steps." },
		{ "Flight time",     "RunFlightSeconds",     EPanelTab::Run,  0.0f,   0.3f,   0.005f,  "%.3f s",       FEET,                     EWalkGuide::StrideArc,       EWalkGait::Run, "How long both feet are off the ground between running steps. Raise it for a more airborne, bounding run; at 0 she always has a foot down." },
		{ "Run stride",      "RunMaxStepMetres",     EPanelTab::Run,  0.6f,   2.4f,   0.02f,   "%.2f m",       LEGS,                     EWalkGuide::StrideArc,       EWalkGait::Run, "The longest step her feet take while running. Raise it for longer bounds at speed; lower it for shorter steps, which cap her top running speed." },
		{ "Run lift",        "RunLiftMetres",        EPanelTab::Run,  0.05f,  0.5f,   0.005f,  "%.3f m",       SHINS | FEET,             EWalkGuide::StrideArc,       EWalkGait::Run, "How high a swinging foot kicks up while she runs. Raise it for high knees and heels; lower it for a low, shuffling run." },
		{ "Run crouch",      "RunCrouchMetres",      EPanelTab::Run,  0.0f,   0.2f,   0.005f,  "%.3f m",       PELVIS | THIGHS | SHINS,  EWalkGuide::PelvisRiseBar,   EWalkGait::Run, "How far her hips sit below standing height while she runs. Raise it for a lower, bent-kneed run; at 0 she runs tall." },
		{ "Run bounce",      "RunBounceMetres",      EPanelTab::Run,  0.0f,   0.15f,  0.002f,  "%.3f m",       PELVIS,                   EWalkGuide::PelvisRiseBar,   EWalkGait::Run, "How much her hips rise and fall with each running stride. Raise it for a springier run; at 0 her hips stay level." },
		{ "Run accel",       "RunAcceleration",      EPanelTab::Run,  0.5f,   12.0f,  0.1f,    "%.1f m/s2",    LEGS | SPINE,             EWalkGuide::TorsoPitchArc,   EWalkGait::Run, "How quickly she speeds up and slows down while running. Raise it for snappy changes of pace; lower it for a gradual build up." },
		{ "Gait blend",      "RunBlendRate",         EPanelTab::Run,  0.5f,   12.0f,  0.1f,    "%.1f /s",      LEGS,                     EWalkGuide::None,            EWalkGait::Run, "How fast she changes between walking and running. Raise it for a quick switch; lower it for a slow, gradual change of gait." },
		{ "Run lean",        "RunLean",              EPanelTab::Run,  0.0f,   30.0f,  0.5f,    "%.1f deg",     PELVIS | SPINE,           EWalkGuide::TorsoPitchArc,   EWalkGait::Run, "How far her torso tips forward when she is running flat out. Raise it for a stronger forward lean; at 0 she runs upright." },
		{ "Landing impact",  "RunLandingImpact",     EPanelTab::Run,  0.0f,   3.0f,   0.05f,   "%.2f m/s",     PELVIS | THIGHS | SHINS,  EWalkGuide::PelvisDipBar,    EWalkGait::Run, "How hard each running step lands, as an impact speed. Raise it to make her hips sink deeper on every landing; at 0 she lands softly." },

		{ "Arm swing",       "ArmSwingMetres",       EPanelTab::Body, 0.0f,   0.4f,   0.005f,  "%.3f m",       ARMS,                     EWalkGuide::ArmSwingArc,     EWalkGait::Walk, "How far her hands swing forwards and back against her legs while she walks. Raise it for a bigger swing; at 0 her arms hang still." },
		{ "Arm hang",        "ArmHangFraction",      EPanelTab::Body, 0.4f,   1.0f,   0.01f,   "%.2f",         UPPER_ARMS | FOREARMS,    EWalkGuide::ArmSwingArc,     EWalkGait::Walk, "How low her hands hang below the shoulder while she walks, as a fraction of the arm's length. Raise it for straighter, lower arms; lower it for higher hands and bent elbows." },
		{ "Arms out",        "ArmOutwardsMetres",    EPanelTab::Body, -0.05f, 0.3f,   0.005f,  "%.3f m",       UPPER_ARMS | HANDS,       EWalkGuide::ArmSwingArc,     EWalkGait::Walk, "How far her hands hang out to her sides. Raise it to hold her arms away from her body; at 0 they hang against her sides." },
		{ "Run arm swing",   "RunArmSwingMetres",    EPanelTab::Body, 0.0f,   0.6f,   0.005f,  "%.3f m",       ARMS,                     EWalkGuide::ArmSwingArc,     EWalkGait::Run, "As Arm swing, but while she runs. Raise it for harder pumping arms; lower it for a calmer run." },
		{ "Run arm hang",    "RunArmHangFraction",   EPanelTab::Body, 0.3f,   1.0f,   0.01f,   "%.2f",         UPPER_ARMS | FOREARMS,    EWalkGuide::ArmSwingArc,     EWalkGait::Run, "As Arm hang, but while she runs. Lower it to lift her hands higher with bent elbows; raise it for straighter, lower arms." },
		{ "Lean per accel",  "LeanPerAcceleration",  EPanelTab::Body, 0.0f,   10.0f,  0.1f,    "%.1f deg",     PELVIS | SPINE,           EWalkGuide::TorsoPitchArc,   EWalkGait::Walk, "How far her torso tips forward as she speeds up, and back as she brakes. Raise it for a stronger lean into every change of pace; at 0 she does not lean when she accelerates." },
		{ "Most lean",       "MaxLeanPitch",         EPanelTab::Body, 0.0f,   30.0f,  0.5f,    "%.1f deg",     PELVIS | SPINE,           EWalkGuide::TorsoPitchArc,   EWalkGait::Run, "The most her torso may tip forwards or back, whatever else asks for. Raise it to allow deeper leans; lower it to keep her more upright." },
		{ "Bank per accel",  "BankPerAcceleration",  EPanelTab::Body, 0.0f,   10.0f,  0.1f,    "%.1f deg",     PELVIS | SPINE,           EWalkGuide::TorsoRollArc,    EWalkGait::Walk, "How far her torso rolls into a turn. Raise it for a stronger bank, like a cyclist; at 0 she stays upright through turns." },
		{ "Most bank",       "MaxLeanRoll",          EPanelTab::Body, 0.0f,   30.0f,  0.5f,    "%.1f deg",     PELVIS | SPINE,           EWalkGuide::TorsoRollArc,    EWalkGait::Walk, "The most her torso may roll sideways. Raise it to allow deeper banking into turns; lower it to keep her more upright." },
		{ "Lean rate",       "LeanRate",             EPanelTab::Body, 0.5f,   20.0f,  0.5f,    "%.1f /s",      SPINE,                    EWalkGuide::None,            EWalkGait::Walk, "How quickly her torso follows the lean it is asked for. Raise it for a snappy response; lower it for a slow, lazy lean." },
		{ "Landing dip",     "LandingDipMetres",     EPanelTab::Body, 0.0f,   0.15f,  0.002f,  "%.3f m",       PELVIS | THIGHS | SHINS,  EWalkGuide::PelvisDipBar,    EWalkGait::Run, "How far her hips dip for each metre a second of landing impact. Raise it for deeper, springier landings; at 0 she does not dip." },
		{ "Deepest dip",     "MaxLandingDipMetres",  EPanelTab::Body, 0.0f,   0.4f,   0.005f,  "%.3f m",       PELVIS | THIGHS | SHINS,  EWalkGuide::PelvisDipBar,    EWalkGait::Run, "The deepest her hips may sink on any landing. Raise it to allow big drops; lower it to keep landings shallow." },
	};

	static_assert(sizeof(walkTunings) / sizeof(walkTunings[0]) == (size_t)Animatrix::EWalkTuning::Count, "Every EWalkTuning needs a slider in walkTunings, in the order of the enum");

	int32 FindWalkParameterIndex(cstr name)
	{
		for (int32 i = 0; i < WALK_PARAMETER_COUNT; i++)
		{
			if (Eq(walkParameters[i].name, name))
			{
				return i;
			}
		}
		return -1;
	}

	cstr cameraModeNames[] = { "Side", "ThreeQuarterRear", "Front", "Orbit" };

	Animatrix::ECameraMode ParseCameraMode(const ISEXMLAttribute& a)
	{
		cstr text = AsAtomic(a.Value()).c_str();
		for (int32 i = 0; i < 4; i++)
		{
			if (Eq(text, cameraModeNames[i]))
			{
				return (Animatrix::ECameraMode)i;
			}
		}

		ThrowSex(a.S(), "Unknown camera mode %s. Known: Side, ThreeQuarterRear, Front, Orbit", text);
		return Animatrix::ECameraMode::Side;
	}

	// Atomic or string literal
	cstr GetString(const ISEXMLAttribute& a)
	{
		auto& v = a.Value();
		if (v.Type() == SEXMLValueType::Atomic || v.Type() == SEXMLValueType::StringLiteral)
		{
			return static_cast<const ISEXMLAttributeStringValue&>(v).c_str();
		}

		ThrowSex(a.S(), "Expecting an atomic or a string literal for %s", a.Name());
		return "";
	}

	float GetFloat(const ISEXMLAttribute& a)
	{
		double value = AsAtomicDouble(a.Value());
		if (!isfinite(value))
		{
			ThrowSex(a.S(), "%s is not a finite number", a.Name());
		}
		return (float)value;
	}

	int32 GetInt(const ISEXMLAttribute& a)
	{
		return AsAtomicInt32(a.Value());
	}

	bool GetBool(const ISEXMLAttribute& a)
	{
		return AsBool(a.Value());
	}

	void ThrowUnknown(const ISEXMLDirective& d, const ISEXMLAttribute& a)
	{
		ThrowSex(a.S(), "Unknown attribute %s in (%s ...)", a.Name(), d.FQName());
	}

	void ParseAnimatrix(const ISEXMLDirective& d, Animatrix::AnimatrixConfig& config)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			if (Eq(a.Name(), "Version"))
			{
				int32 version = GetInt(a);
				if (version != 1)
				{
					ThrowSex(a.S(), "Only version 1 of the animatrix SEXML is known");
				}
			}
			else if (Eq(a.Name(), "Name")) config.name = GetString(a);
			else if (Eq(a.Name(), "DollFile")) config.dollFile = GetString(a);
			else if (Eq(a.Name(), "WeaponsFile")) config.weaponsFile = GetString(a);
			else ThrowUnknown(d, a);
		}
	}

	void ParseDoll(const ISEXMLDirective& d, Animatrix::DollSettings& doll)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Path")) doll.path = GetString(a);
			else if (Eq(name, "AssetFolder")) doll.assetFolder = GetString(a);
			else if (Eq(name, "Body")) doll.body = GetString(a);
			else if (Eq(name, "Appendages"))
			{
				auto& list = AsStringList(a.Value());
				size_t n = list.NumberOfElements();
				if (n > Animatrix::MAX_DOLL_APPENDAGES)
				{
					ThrowSex(a.S(), "At most %d appendages", (int32) Animatrix::MAX_DOLL_APPENDAGES);
				}

				doll.appendageCount = (int32)n;
				for (size_t j = 0; j < n; j++)
				{
					doll.appendages[j] = list[j].buffer;
				}
			}
			else if (Eq(name, "LeftLeg")) doll.leftLeg = GetString(a);
			else if (Eq(name, "RightLeg")) doll.rightLeg = GetString(a);
			else if (Eq(name, "LeftArm")) doll.leftArm = GetString(a);
			else if (Eq(name, "RightArm")) doll.rightArm = GetString(a);
			else if (Eq(name, "Spine")) doll.spine = GetString(a);
			else if (Eq(name, "Pelvis")) doll.pelvis = GetString(a);
			else if (Eq(name, "Face")) doll.face = GetString(a);
			else if (Eq(name, "ArmSwing")) doll.armSwing = GetBool(a);
			else if (Eq(name, "ModelForward"))
			{
				auto& v = AsSmallVector(a.Value());
				if (v.NumberOfDimensions() != 3)
				{
					ThrowSex(a.S(), "Expecting (#Vec3 ModelForward x y z)");
				}
				doll.modelForward = Vec3{ (float)v.X()[0], (float)v.X()[1], (float)v.X()[2] };
			}
			else ThrowUnknown(d, a);
		}
	}

	void ParseSection(const ISEXMLDirective& d, Animatrix::DollSettings& doll)
	{
		if (doll.sectionCount >= Animatrix::MAX_DOLL_SECTIONS)
		{
			ThrowSex(d.S(), "At most %d (Section ...) directives", (int32) Animatrix::MAX_DOLL_SECTIONS);
		}

		auto& s = doll.sections[doll.sectionCount++];
		s = Animatrix::SectionSettings();

		bool hasSubModel = false;
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "SubModel")) { s.subModel = GetString(a); hasSubModel = true; }
			else if (Eq(name, "Index")) s.index = GetInt(a);
			else if (Eq(name, "Colour")) s.colour = GetString(a);
			else if (Eq(name, "Normal")) s.normal = GetString(a);
			else if (Eq(name, "SRMF")) s.srmf = GetString(a);
			else if (Eq(name, "HairTangent")) s.hairTangent = GetString(a);
			else if (Eq(name, "AlphaClip")) s.alphaClip = GetBool(a);
			else if (Eq(name, "Hidden")) s.hidden = GetBool(a);
			else if (Eq(name, "TwoSided")) s.twoSided = GetBool(a);
			else if (Eq(name, "Eye")) s.eye = GetBool(a);
			else ThrowUnknown(d, a);
		}

		if (!hasSubModel)
		{
			ThrowSex(d.S(), "(Section ...) needs a (SubModel <name>)");
		}
	}

	void ParseSkinFold(const ISEXMLDirective& d, Animatrix::DollSettings& doll)
	{
		if (doll.skinFoldCount >= Animatrix::MAX_DOLL_SKIN_FOLDS)
		{
			ThrowSex(d.S(), "At most %d (SkinFold ...) directives", (int32) Animatrix::MAX_DOLL_SKIN_FOLDS);
		}

		auto& f = doll.skinFolds[doll.skinFoldCount++];
		f = Animatrix::SkinFoldSettings();

		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "SubModel")) f.subModel = GetString(a);
			else if (Eq(name, "Bones")) f.helperBones = GetString(a);
			else ThrowUnknown(d, a);
		}

		if (f.subModel.length() == 0 || f.helperBones.length() == 0)
		{
			ThrowSex(d.S(), "(SkinFold ...) needs a (SubModel <name>) and (Bones <helper bone patterns>)");
		}
	}

	// (FaceNode (Name "NoseTip") (Bone "facial_c_nosetip") (#Vec3 Axis 0 0 1) (Min -0.005) (Max 0.005) (PickRadius 0.004)): a landmark of the Face that Character Customization drags along the axis, model space, by Min to Max metres
	void ParseFaceNode(const ISEXMLDirective& d, Animatrix::DollSettings& doll)
	{
		if (doll.faceNodeCount >= Animatrix::MAX_FACE_NODES)
		{
			ThrowSex(d.S(), "At most %d (FaceNode ...) directives", (int32)Animatrix::MAX_FACE_NODES);
		}

		Animatrix::FaceNodeSettings n;
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Name")) n.name = GetString(a);
			else if (Eq(name, "Bone")) n.bone = GetString(a);
			else if (Eq(name, "Axis"))
			{
				auto& v = AsSmallVector(a.Value());
				if (v.NumberOfDimensions() != 3)
				{
					ThrowSex(a.S(), "Expecting (#Vec3 Axis x y z)");
				}
				n.axis = Vec3{ (float)v.X()[0], (float)v.X()[1], (float)v.X()[2] };
			}
			else if (Eq(name, "Min")) n.minOffset = GetFloat(a);
			else if (Eq(name, "Max")) n.maxOffset = GetFloat(a);
			else if (Eq(name, "PickRadius")) n.pickRadius = GetFloat(a);
			else if (Eq(name, "Facing"))
			{
				auto& v = AsSmallVector(a.Value());
				if (v.NumberOfDimensions() != 3)
				{
					ThrowSex(a.S(), "Expecting (#Vec3 Facing x y z)");
				}
				n.facing = Vec3{ (float)v.X()[0], (float)v.X()[1], (float)v.X()[2] };
				n.hasFacing = true;
			}
			else ThrowUnknown(d, a);
		}

		if (n.name.length() == 0 || n.bone.length() == 0)
		{
			ThrowSex(d.S(), "(FaceNode ...) needs a (Name <node>) and a (Bone <bone of the Face>)");
		}

		if (LengthSq(n.axis) <= 0 || n.minOffset > 0 || n.maxOffset < 0 || n.pickRadius <= 0)
		{
			ThrowSex(d.S(), "(FaceNode ...) needs a non zero Axis, Min <= 0 <= Max, and a PickRadius above 0");
		}

		if (n.hasFacing && !(LengthSq(n.facing) > 0))
		{
			ThrowSex(d.S(), "(FaceNode ...) Facing must be non zero");
		}

		doll.faceNodes[doll.faceNodeCount++] = n;
	}

	void ParseStage(const ISEXMLDirective& d, Animatrix::StageSettings& stage)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "TrackLength")) stage.trackLength = GetFloat(a);
			else if (Eq(name, "TrackWidth")) stage.trackWidth = GetFloat(a);
			else if (Eq(name, "FloorHeight")) stage.floorHeight = GetFloat(a);
			else if (Eq(name, "MarkerSpacing")) stage.markerSpacing = GetFloat(a);
			else if (Eq(name, "StepsEnabled")) stage.stepsEnabled = GetBool(a);
			else if (Eq(name, "Camera")) stage.camera = ParseCameraMode(a);
			else if (Eq(name, "CameraDistance")) stage.cameraDistance = GetFloat(a);
			else if (Eq(name, "CameraHeight")) stage.cameraHeight = GetFloat(a);
			else if (Eq(name, "CameraFov")) stage.cameraFov = Degrees{ GetFloat(a) };
			else if (Eq(name, "Yaw")) stage.viewYaw = Degrees{ GetFloat(a) };
			else ThrowUnknown(d, a);
		}

		if (stage.trackLength < 4.0f || stage.trackLength > 1000.0f) ThrowSex(d.S(), "TrackLength must be 4 to 1000 metres");
		if (stage.trackWidth < 0.5f || stage.trackWidth > 100.0f) ThrowSex(d.S(), "TrackWidth must be 0.5 to 100 metres");
		if (stage.markerSpacing < 0.1f) ThrowSex(d.S(), "MarkerSpacing must be at least 0.1 metres");
		if (stage.cameraDistance < 0.5f) ThrowSex(d.S(), "CameraDistance must be at least 0.5 metres");
		if (stage.cameraFov.degrees < 10.0f || stage.cameraFov.degrees > 120.0f) ThrowSex(d.S(), "CameraFov must be 10 to 120 degrees");
		if (stage.viewYaw.degrees < -360.0f || stage.viewYaw.degrees > 360.0f) ThrowSex(d.S(), "Yaw must be -360 to 360 degrees");
	}

	void ParseStep(const ISEXMLDirective& d, Animatrix::StageSettings& stage)
	{
		if (stage.stepCount >= Animatrix::MAX_STAGE_STEPS)
		{
			ThrowSex(d.S(), "At most %d (Step ...) directives", (int32) Animatrix::MAX_STAGE_STEPS);
		}

		auto& s = stage.steps[stage.stepCount++];
		s = Animatrix::StepSettings();

		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "StartX")) s.startX = GetFloat(a);
			else if (Eq(name, "Length")) s.length = GetFloat(a);
			else if (Eq(name, "Height")) s.height = GetFloat(a);
			else ThrowUnknown(d, a);
		}

		if (s.length <= 0.05f) ThrowSex(d.S(), "A step's Length must be more than 0.05 metres");
		if (s.height < -1.0f || s.height > 1.0f) ThrowSex(d.S(), "A step's Height must be -1 to 1 metres");
	}

	void ParsePlayback(const ISEXMLDirective& d, Animatrix::PlaybackSettings& playback)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Speed")) playback.speed = GetFloat(a);
			else if (Eq(name, "TimeScale")) playback.timeScale = GetFloat(a);
			else if (Eq(name, "FixedStepSeconds")) playback.fixedStepSeconds = GetFloat(a);
			else ThrowUnknown(d, a);
		}

		if (playback.speed < 0 || playback.speed > 6.0f) ThrowSex(d.S(), "Playback Speed must be 0 to 6 metres a second");
		if (playback.timeScale < 0.05f || playback.timeScale > 2.0f) ThrowSex(d.S(), "TimeScale must be 0.05 to 2");
		if (playback.fixedStepSeconds < 0.001f || playback.fixedStepSeconds > 0.1f) ThrowSex(d.S(), "FixedStepSeconds must be 0.001 to 0.1");
	}

	void ParseDisplay(const ISEXMLDirective& d, Animatrix::DisplaySettings& display)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "BodyTransparency")) display.bodyTransparency = GetFloat(a);
			else if (Eq(name, "ShowBones")) display.showBones = GetBool(a);
			else ThrowUnknown(d, a);
		}

		if (!(display.bodyTransparency >= 0.0f && display.bodyTransparency <= 1.0f)) ThrowSex(d.S(), "BodyTransparency must be 0 (opaque) to 1 (only the bones show)");
	}

	void ParseLighting(const ISEXMLDirective& d, Animatrix::StageLighting& lighting)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "SkyBox")) lighting.skyBox = GetString(a);
			else if (Eq(name, "SkyBoxExtension")) lighting.skyBoxExtension = GetString(a);
			else if (Eq(name, "SkyBrightness")) lighting.skyBrightness = GetFloat(a);
			else if (Eq(name, "Ambient")) lighting.ambient = GetFloat(a);
			else if (Eq(name, "Reflection")) lighting.reflection = GetFloat(a);
			else if (Eq(name, "Exposure")) lighting.exposure = GetFloat(a);
			else if (Eq(name, "KeyIntensity")) lighting.keyIntensity = GetFloat(a);
			else if (Eq(name, "KeyAzimuth")) lighting.keyAzimuth = Degrees{ GetFloat(a) };
			else if (Eq(name, "KeyElevation")) lighting.keyElevation = Degrees{ GetFloat(a) };
			else if (Eq(name, "FillIntensity")) lighting.fillIntensity = GetFloat(a);
			else if (Eq(name, "RimIntensity")) lighting.rimIntensity = GetFloat(a);
			else if (Eq(name, "ShadowMapSize")) lighting.shadowMapSize = GetInt(a);
			else if (Eq(name, "ShadowFilterRadius")) lighting.shadowFilterRadius = GetInt(a);
			else if (Eq(name, "ShadowNormalOffset")) lighting.shadowNormalOffset = GetFloat(a);
			else if (Eq(name, "ShadowDepthBias")) lighting.shadowDepthBias = GetInt(a);
			else if (Eq(name, "ShadowSlopeBias")) lighting.shadowSlopeBias = GetFloat(a);
			else if (Eq(name, "ShadowBiasClamp")) lighting.shadowBiasClamp = GetFloat(a);
			else ThrowUnknown(d, a);
		}

		if (lighting.skyBrightness < 0 || lighting.skyBrightness > 16.0f) ThrowSex(d.S(), "SkyBrightness must be 0 to 16");
		if (lighting.ambient < 0 || lighting.ambient > 16.0f) ThrowSex(d.S(), "Ambient must be 0 to 16");
		if (lighting.reflection < 0 || lighting.reflection > 16.0f) ThrowSex(d.S(), "Reflection must be 0 to 16");
		if (lighting.exposure < 1.0f / 64.0f || lighting.exposure > 64.0f) ThrowSex(d.S(), "Exposure must be 1/64 to 64");
		if (lighting.keyIntensity < 0 || lighting.keyIntensity > 16.0f) ThrowSex(d.S(), "KeyIntensity must be 0 to 16");
		if (lighting.fillIntensity < 0 || lighting.fillIntensity > 16.0f) ThrowSex(d.S(), "FillIntensity must be 0 to 16");
		if (lighting.rimIntensity < 0 || lighting.rimIntensity > 16.0f) ThrowSex(d.S(), "RimIntensity must be 0 to 16");
		if (lighting.keyElevation.degrees < 5.0f || lighting.keyElevation.degrees > 85.0f) ThrowSex(d.S(), "KeyElevation must be 5 to 85 degrees");
		if (lighting.shadowMapSize < 256 || lighting.shadowMapSize > 8192) ThrowSex(d.S(), "ShadowMapSize must be 256 to 8192");
		if (lighting.shadowFilterRadius < 0 || lighting.shadowFilterRadius > 3) ThrowSex(d.S(), "ShadowFilterRadius must be 0 to 3");
		if (lighting.shadowNormalOffset < 0 || lighting.shadowNormalOffset > 8.0f) ThrowSex(d.S(), "ShadowNormalOffset must be 0 to 8 texels");
		if (lighting.shadowDepthBias < 0 || lighting.shadowDepthBias > 100000) ThrowSex(d.S(), "ShadowDepthBias must be 0 to 100000");
		if (lighting.shadowSlopeBias < 0 || lighting.shadowSlopeBias > 16.0f) ThrowSex(d.S(), "ShadowSlopeBias must be 0 to 16");
		if (lighting.shadowBiasClamp < 0 || lighting.shadowBiasClamp > 0.1f) ThrowSex(d.S(), "ShadowBiasClamp must be 0 to 0.1");
	}

	// Attribute names read by ParseClothing. A set of attributes that share one handler maps to one key.
	enum class EClothingKey
	{
		ShirtGloss,
		TrouserGloss,
		SoleGloss,
		UpperGloss,
		ClothGloss,
		Upper,
		BootHeight,
		HeelSlope,
		WellingtonToeCap,
		WellingtonToeCapThickness,
		TightsSheerness,
		TightsGloss,
		TightsBandHeightMm,
		TightsBandThicknessMm,
		BodywearSheerness,
		BodywearGloss,
		BodywearVCutAngleDegrees,
		BodywearStyle,
		BodywearBriefHeight,
		BodywearBackCurve,
		BodywearCupRadius,
		BodywearMeshTop,
		BodywearMeshTopSheerness,
		BodywearMeshColours,
		BodywearMeshCollarSheerness,
		BodywearMeshCollarHeightMm,
		ModelMorphWaistNipPercent,
		ModelMorphWaistAbove,
		ModelMorphWaistBelow,
		ModelMorphUpperLeg,
		ModelMorphLowerLeg,
		ModelMorphBulk,
		ModelMorphTorsoLength,
		ModelMorphArmSize,
		ModelMorphHeadSize,
		ModelMorphLegSize,
		ModelMorphTShape,
		HeadwearType,
		HeadwearScale,
		HeadwearClearance,
		HeadwearVerticalOffset,
		HeadwearTilt,
		HeadwearThickness,
		HeadwearCrownHeight,
		HeadwearBrimWidth,
		HeadwearBrimCurl,
		HeadwearCrownFlare,
		HeadwearRingCount,
		HeadwearEyeSlotHeight,
		HeadwearEyeSlotAngle,
		HeadwearVisorProjection,
		HeadwearCrownPoint,
		HeadwearNasalLength,
		HeadwearNasalWidth,
		HeadwearNasalProjection,
		HeadwearBonnetBrimDepth,
		HeadwearBonnetBrimFlare,
		HeadwearBonnetCrownHeight,
		HeadwearBonnetRibbonLength,
		HeadwearGloss,
		ArmourCuirass,
		ArmourShoulderStraps,
		ArmourCuirassClearance,
		ArmourCuirassThickness,
		ArmourCuirassLowerTrim,
		ArmourCuirassUpperTrim,
		ArmourStrapWidth,
		ArmourStrapThickness,
		ArmourCuisse,
		ArmourPoleyn,
		ArmourGreave,
		ArmourLegRingCount,
		ArmourLegClearance,
		ArmourLegThickness,
		ArmourPoleynRadius,
		ArmourRerebrace,
		ArmourCouter,
		ArmourVambrace,
		ArmourArmRingCount,
		ArmourArmClearance,
		ArmourArmThickness,
		ArmourCouterRadius,
		ArmourGauntlets,
		ArmourGauntletClearance,
		ArmourGauntletThickness,
		ArmourFingerStrapWidth,
		ArmourFingerStrapThickness,
		ArmourMetalGloss,
		ArmourSabatons,
		ArmourSabatonLameCount,
		ArmourSabatonLameThickness,
		ArmourSabatonCuffHeight,
		ArmourSabatonToePoint,
		ArmourShieldType,
		ArmourShieldScale,
		ArmourShieldThickness,
		ArmourShieldCurvature,
		ArmourShieldBossRadius,
		ArmourShieldFaceGloss,
		ArmourMailSize,
		ArmourMailDensity,
		ArmourMailType,
		HeadwearAndArmourColours,
		ButtonsSleeveEnds,
		ButtonsShirtFront,
		ButtonsCollar,
		ButtonsHalterTop,
		ButtonsHalterAuto,
		BodywearClosure,
		ZipperMetal,
		ZipperLengthMm,
		ZipperPullPosition,
		ZipperToothSizeMm,
		ButtonShadow,
		ButtonSizeMm,
		ButtonSpacingMm,
		ButtonColour,
		BodywearLeotardSleeve,
		BodywearMeshBodysuit,
		BodywearMeshBodysuitSleeves,
		BodywearMeshBodysuitSheerness,
		BodywearMeshBodysuitGloss,
		BodywearMeshBodysuitThickness,
		BodywearLeotardNeckline,
		BodywearExtrusionMm,
		ShirtFront,
		ShirtBoning,
		ShirtBoningStiffness,
		ShirtSeamDepth,
		TrouserBoningSeams,
		TrouserBoningPockets,
		Unknown
	};

	struct ClothingKeyName
	{
		cstr name;
		EClothingKey key;
	};

	// Sorted by name in byte order, as strcmp orders them, for the binary search in LookupClothingKey
	static const ClothingKeyName clothingKeys[] =
	{
		{ "ArmourArmClearance", EClothingKey::ArmourArmClearance },
		{ "ArmourArmRingCount", EClothingKey::ArmourArmRingCount },
		{ "ArmourArmThickness", EClothingKey::ArmourArmThickness },
		{ "ArmourCouter", EClothingKey::ArmourCouter },
		{ "ArmourCouterRadius", EClothingKey::ArmourCouterRadius },
		{ "ArmourCuirass", EClothingKey::ArmourCuirass },
		{ "ArmourCuirassClearance", EClothingKey::ArmourCuirassClearance },
		{ "ArmourCuirassLowerTrim", EClothingKey::ArmourCuirassLowerTrim },
		{ "ArmourCuirassThickness", EClothingKey::ArmourCuirassThickness },
		{ "ArmourCuirassUpperTrim", EClothingKey::ArmourCuirassUpperTrim },
		{ "ArmourCuisse", EClothingKey::ArmourCuisse },
		{ "ArmourFingerStrapThickness", EClothingKey::ArmourFingerStrapThickness },
		{ "ArmourFingerStrapWidth", EClothingKey::ArmourFingerStrapWidth },
		{ "ArmourGauntletClearance", EClothingKey::ArmourGauntletClearance },
		{ "ArmourGauntletThickness", EClothingKey::ArmourGauntletThickness },
		{ "ArmourGauntlets", EClothingKey::ArmourGauntlets },
		{ "ArmourGreave", EClothingKey::ArmourGreave },
		{ "ArmourLegClearance", EClothingKey::ArmourLegClearance },
		{ "ArmourLegRingCount", EClothingKey::ArmourLegRingCount },
		{ "ArmourLegThickness", EClothingKey::ArmourLegThickness },
		{ "ArmourMailColour", EClothingKey::HeadwearAndArmourColours },
		{ "ArmourMailDensity", EClothingKey::ArmourMailDensity },
		{ "ArmourMailSize", EClothingKey::ArmourMailSize },
		{ "ArmourMailType", EClothingKey::ArmourMailType },
		{ "ArmourMetalColour", EClothingKey::HeadwearAndArmourColours },
		{ "ArmourMetalGloss", EClothingKey::ArmourMetalGloss },
		{ "ArmourPoleyn", EClothingKey::ArmourPoleyn },
		{ "ArmourPoleynRadius", EClothingKey::ArmourPoleynRadius },
		{ "ArmourRerebrace", EClothingKey::ArmourRerebrace },
		{ "ArmourSabatonCuffHeight", EClothingKey::ArmourSabatonCuffHeight },
		{ "ArmourSabatonLameCount", EClothingKey::ArmourSabatonLameCount },
		{ "ArmourSabatonLameThickness", EClothingKey::ArmourSabatonLameThickness },
		{ "ArmourSabatonToePoint", EClothingKey::ArmourSabatonToePoint },
		{ "ArmourSabatons", EClothingKey::ArmourSabatons },
		{ "ArmourShieldBossRadius", EClothingKey::ArmourShieldBossRadius },
		{ "ArmourShieldCurvature", EClothingKey::ArmourShieldCurvature },
		{ "ArmourShieldFaceColour", EClothingKey::HeadwearAndArmourColours },
		{ "ArmourShieldFaceGloss", EClothingKey::ArmourShieldFaceGloss },
		{ "ArmourShieldScale", EClothingKey::ArmourShieldScale },
		{ "ArmourShieldThickness", EClothingKey::ArmourShieldThickness },
		{ "ArmourShieldType", EClothingKey::ArmourShieldType },
		{ "ArmourShoulderStraps", EClothingKey::ArmourShoulderStraps },
		{ "ArmourStrapColour", EClothingKey::HeadwearAndArmourColours },
		{ "ArmourStrapThickness", EClothingKey::ArmourStrapThickness },
		{ "ArmourStrapWidth", EClothingKey::ArmourStrapWidth },
		{ "ArmourVambrace", EClothingKey::ArmourVambrace },
		{ "BodywearBackCurve", EClothingKey::BodywearBackCurve },
		{ "BodywearBriefHeight", EClothingKey::BodywearBriefHeight },
		{ "BodywearClosure", EClothingKey::BodywearClosure },
		{ "BodywearCupRadius", EClothingKey::BodywearCupRadius },
		{ "BodywearExtrusionMm", EClothingKey::BodywearExtrusionMm },
		{ "BodywearGloss", EClothingKey::BodywearGloss },
		{ "BodywearLeotardNeckline", EClothingKey::BodywearLeotardNeckline },
		{ "BodywearLeotardSleeve", EClothingKey::BodywearLeotardSleeve },
		{ "BodywearMeshBodysuit", EClothingKey::BodywearMeshBodysuit },
		{ "BodywearMeshBodysuitColour", EClothingKey::BodywearMeshColours },
		{ "BodywearMeshBodysuitGloss", EClothingKey::BodywearMeshBodysuitGloss },
		{ "BodywearMeshBodysuitSheerness", EClothingKey::BodywearMeshBodysuitSheerness },
		{ "BodywearMeshBodysuitSleeves", EClothingKey::BodywearMeshBodysuitSleeves },
		{ "BodywearMeshBodysuitThickness", EClothingKey::BodywearMeshBodysuitThickness },
		{ "BodywearMeshCollarColour", EClothingKey::BodywearMeshColours },
		{ "BodywearMeshCollarHeightMm", EClothingKey::BodywearMeshCollarHeightMm },
		{ "BodywearMeshCollarSheerness", EClothingKey::BodywearMeshCollarSheerness },
		{ "BodywearMeshTop", EClothingKey::BodywearMeshTop },
		{ "BodywearMeshTopColour", EClothingKey::BodywearMeshColours },
		{ "BodywearMeshTopSheerness", EClothingKey::BodywearMeshTopSheerness },
		{ "BodywearSheerness", EClothingKey::BodywearSheerness },
		{ "BodywearStyle", EClothingKey::BodywearStyle },
		{ "BodywearVCutAngleDegrees", EClothingKey::BodywearVCutAngleDegrees },
		{ "BootHeight", EClothingKey::BootHeight },
		{ "ButtonColour", EClothingKey::ButtonColour },
		{ "ButtonShadow", EClothingKey::ButtonShadow },
		{ "ButtonSizeMm", EClothingKey::ButtonSizeMm },
		{ "ButtonSpacingMm", EClothingKey::ButtonSpacingMm },
		{ "ButtonsCollar", EClothingKey::ButtonsCollar },
		{ "ButtonsHalterAuto", EClothingKey::ButtonsHalterAuto },
		{ "ButtonsHalterTop", EClothingKey::ButtonsHalterTop },
		{ "ButtonsShirtFront", EClothingKey::ButtonsShirtFront },
		{ "ButtonsSleeveEnds", EClothingKey::ButtonsSleeveEnds },
		{ "ClothGloss", EClothingKey::ClothGloss },
		{ "HeadwearBonnetBrimDepth", EClothingKey::HeadwearBonnetBrimDepth },
		{ "HeadwearBonnetBrimFlare", EClothingKey::HeadwearBonnetBrimFlare },
		{ "HeadwearBonnetCrownHeight", EClothingKey::HeadwearBonnetCrownHeight },
		{ "HeadwearBonnetRibbonLength", EClothingKey::HeadwearBonnetRibbonLength },
		{ "HeadwearBrimCurl", EClothingKey::HeadwearBrimCurl },
		{ "HeadwearBrimWidth", EClothingKey::HeadwearBrimWidth },
		{ "HeadwearClearance", EClothingKey::HeadwearClearance },
		{ "HeadwearColour", EClothingKey::HeadwearAndArmourColours },
		{ "HeadwearCrownFlare", EClothingKey::HeadwearCrownFlare },
		{ "HeadwearCrownHeight", EClothingKey::HeadwearCrownHeight },
		{ "HeadwearCrownPoint", EClothingKey::HeadwearCrownPoint },
		{ "HeadwearEyeSlotAngle", EClothingKey::HeadwearEyeSlotAngle },
		{ "HeadwearEyeSlotHeight", EClothingKey::HeadwearEyeSlotHeight },
		{ "HeadwearGloss", EClothingKey::HeadwearGloss },
		{ "HeadwearNasalLength", EClothingKey::HeadwearNasalLength },
		{ "HeadwearNasalProjection", EClothingKey::HeadwearNasalProjection },
		{ "HeadwearNasalWidth", EClothingKey::HeadwearNasalWidth },
		{ "HeadwearRingCount", EClothingKey::HeadwearRingCount },
		{ "HeadwearScale", EClothingKey::HeadwearScale },
		{ "HeadwearThickness", EClothingKey::HeadwearThickness },
		{ "HeadwearTilt", EClothingKey::HeadwearTilt },
		{ "HeadwearTrimColour", EClothingKey::HeadwearAndArmourColours },
		{ "HeadwearType", EClothingKey::HeadwearType },
		{ "HeadwearVerticalOffset", EClothingKey::HeadwearVerticalOffset },
		{ "HeadwearVisorProjection", EClothingKey::HeadwearVisorProjection },
		{ "HeelSlope", EClothingKey::HeelSlope },
		{ "ModelMorphArmSize", EClothingKey::ModelMorphArmSize },
		{ "ModelMorphBulk", EClothingKey::ModelMorphBulk },
		{ "ModelMorphHeadSize", EClothingKey::ModelMorphHeadSize },
		{ "ModelMorphLegSize", EClothingKey::ModelMorphLegSize },
		{ "ModelMorphLowerLeg", EClothingKey::ModelMorphLowerLeg },
		{ "ModelMorphTShape", EClothingKey::ModelMorphTShape },
		{ "ModelMorphTorsoLength", EClothingKey::ModelMorphTorsoLength },
		{ "ModelMorphUpperLeg", EClothingKey::ModelMorphUpperLeg },
		{ "ModelMorphWaistAbove", EClothingKey::ModelMorphWaistAbove },
		{ "ModelMorphWaistBelow", EClothingKey::ModelMorphWaistBelow },
		{ "ModelMorphWaistNipPercent", EClothingKey::ModelMorphWaistNipPercent },
		{ "ShirtBoning", EClothingKey::ShirtBoning },
		{ "ShirtBoningStiffness", EClothingKey::ShirtBoningStiffness },
		{ "ShirtFront", EClothingKey::ShirtFront },
		{ "ShirtGloss", EClothingKey::ShirtGloss },
		{ "ShirtSeamDepth", EClothingKey::ShirtSeamDepth },
		{ "SoleGloss", EClothingKey::SoleGloss },
		{ "TightsBandHeightMm", EClothingKey::TightsBandHeightMm },
		{ "TightsBandThicknessMm", EClothingKey::TightsBandThicknessMm },
		{ "TightsGloss", EClothingKey::TightsGloss },
		{ "TightsSheerness", EClothingKey::TightsSheerness },
		{ "TrouserBoningPockets", EClothingKey::TrouserBoningPockets },
		{ "TrouserBoningSeams", EClothingKey::TrouserBoningSeams },
		{ "TrouserGloss", EClothingKey::TrouserGloss },
		{ "Upper", EClothingKey::Upper },
		{ "UpperGloss", EClothingKey::UpperGloss },
		{ "WellingtonToeCap", EClothingKey::WellingtonToeCap },
		{ "WellingtonToeCapThickness", EClothingKey::WellingtonToeCapThickness },
		{ "ZipperLengthMm", EClothingKey::ZipperLengthMm },
		{ "ZipperMetal", EClothingKey::ZipperMetal },
		{ "ZipperPullPosition", EClothingKey::ZipperPullPosition },
		{ "ZipperToothSizeMm", EClothingKey::ZipperToothSizeMm },
	};

	EClothingKey LookupClothingKey(cstr name)
	{
		int32 lo = 0;
		int32 hi = (int32)(sizeof(clothingKeys) / sizeof(clothingKeys[0])) - 1;
		while (lo <= hi)
		{
			int32 mid = lo + (hi - lo) / 2;
			int32 order = strcmp(name, clothingKeys[mid].name);
			if (order == 0) return clothingKeys[mid].key;
			if (order < 0) hi = mid - 1;
			else lo = mid + 1;
		}

		return EClothingKey::Unknown;
	}

	void ParseClothing(const ISEXMLDirective& d, Animatrix::ClothingGlossSettings& clothing)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			EClothingKey clothingKey = LookupClothingKey(a.Name());
			if (clothingKey == EClothingKey::ButtonShadow)
			{
				clothing.armour.buttons.shadowStrength = clamp(GetFloat(a), 0.0f, 1.0f);
				clothing.hasArmour = true;
				continue;
			}
			if (clothingKey == EClothingKey::BodywearClosure)
			{
				cstr value = GetString(a);
				auto& btn = clothing.armour.buttons;
				if (Eq(value, "Auto")) { btn.bodywearClosure = Animatrix::ArmourSettings::EBodywearClosure::Auto; btn.halterAuto = true; btn.halterTop = false; }
				else if (Eq(value, "Buttons")) { btn.bodywearClosure = Animatrix::ArmourSettings::EBodywearClosure::Buttons; btn.halterAuto = false; btn.halterTop = true; }
				else if (Eq(value, "Zip")) { btn.bodywearClosure = Animatrix::ArmourSettings::EBodywearClosure::Zip; btn.halterAuto = false; btn.halterTop = false; }
				else if (Eq(value, "None")) { btn.bodywearClosure = Animatrix::ArmourSettings::EBodywearClosure::None; btn.halterAuto = false; btn.halterTop = false; }
				else ThrowSex(d.S(), "BodywearClosure must be Auto, Buttons, Zip or None");
				clothing.hasArmour = true;
				continue;
			}
			if (clothingKey == EClothingKey::ZipperMetal)
			{
				cstr value = GetString(a);
				auto& btn = clothing.armour.buttons;
				if (Eq(value, "Brass")) btn.zipperMetal = Animatrix::ArmourSettings::EZipperMetal::Brass;
				else if (Eq(value, "Nickel")) btn.zipperMetal = Animatrix::ArmourSettings::EZipperMetal::Nickel;
				else if (Eq(value, "Gunmetal")) btn.zipperMetal = Animatrix::ArmourSettings::EZipperMetal::Gunmetal;
				else ThrowSex(d.S(), "ZipperMetal must be Brass, Nickel or Gunmetal");
				clothing.hasArmour = true;
				continue;
			}
			if (clothingKey == EClothingKey::ZipperLengthMm)
			{
				clothing.armour.buttons.zipperLengthMm = clamp(GetFloat(a), 60.0f, 450.0f);
				clothing.hasArmour = true;
				continue;
			}
			if (clothingKey == EClothingKey::ZipperPullPosition)
			{
				clothing.armour.buttons.zipperPullPosition = clamp(GetFloat(a), 0.0f, 1.0f);
				clothing.hasArmour = true;
				continue;
			}
			if (clothingKey == EClothingKey::ZipperToothSizeMm)
			{
				clothing.armour.buttons.zipperToothSizeMm = clamp(GetFloat(a), 2.0f, 8.0f);
				clothing.hasArmour = true;
				continue;
			}
			if (clothingKey == EClothingKey::ButtonsHalterAuto)
			{
				cstr value = GetString(a);
				if (!Eq(value, "true") && !Eq(value, "false")) Throw(0, "ButtonsHalterAuto must be true or false, not %s", value);
				clothing.armour.buttons.halterAuto = Eq(value, "true");
				clothing.hasArmour = true;
				continue;
			}
			switch (clothingKey)
			{
				case EClothingKey::ShirtGloss: clothing.shirt = clamp(GetFloat(a), 0.0f, 1.0f); break;
				case EClothingKey::TrouserGloss: clothing.trousers = clamp(GetFloat(a), 0.0f, 1.0f); break;
				case EClothingKey::SoleGloss: clothing.sole = clamp(GetFloat(a), 0.0f, 1.0f); break;
				case EClothingKey::UpperGloss: clothing.upper = clamp(GetFloat(a), 0.0f, 1.0f); break;
				case EClothingKey::ClothGloss: clothing.cloth = clamp(GetFloat(a), 0.0f, 1.0f); break;
				case EClothingKey::Upper:
				{
					cstr style = GetString(a);
					if (Eq(style, "None")) clothing.upperStyle = Animatrix::EShoeUpperStyle::None;
					else if (Eq(style, "Shoe")) clothing.upperStyle = Animatrix::EShoeUpperStyle::Shoe;
					else if (Eq(style, "OpenToe") || Eq(style, "Open-Toe")) clothing.upperStyle = Animatrix::EShoeUpperStyle::OpenToe;
					else if (Eq(style, "Sandal")) clothing.upperStyle = Animatrix::EShoeUpperStyle::Sandal;
					else if (Eq(style, "Boot")) clothing.upperStyle = Animatrix::EShoeUpperStyle::Boot;
					else if (Eq(style, "HeeledShoe") || Eq(style, "Heeled-Shoe")) clothing.upperStyle = Animatrix::EShoeUpperStyle::HeeledShoe;
					else if (Eq(style, "Wellington")) clothing.upperStyle = Animatrix::EShoeUpperStyle::Wellington;
					else ThrowSex(d.S(), "Upper must be None, Shoe, OpenToe, Sandal, Boot, HeeledShoe or Wellington");
					clothing.hasUpperStyle = true;
				}
				break;
				case EClothingKey::BootHeight:
				{
					clothing.bootHeight = clamp(GetFloat(a), 0.08f, 0.42f);
					clothing.hasBootHeight = true;
				}
				break;
				case EClothingKey::HeelSlope:
				{
					clothing.heelSlope = clamp(GetFloat(a), 5.0f, 45.0f);
					clothing.hasHeelSlope = true;
				}
				break;
				case EClothingKey::WellingtonToeCap:
				{
					clothing.wellingtonToeCap = GetBool(a);
					clothing.hasWellingtonToeCap = true;
				}
				break;
				case EClothingKey::WellingtonToeCapThickness:
				{
					clothing.wellingtonToeCapThickness = clamp(GetFloat(a), 0.001f, 0.003f);
					clothing.hasWellingtonToeCapThickness = true;
				}
				break;
				case EClothingKey::TightsSheerness:
				{
					clothing.tightsSheerness = clamp(GetFloat(a), 0.0f, 1.0f);
					clothing.hasTightsSheerness = true;
				}
				break;
				case EClothingKey::TightsGloss:
				{
					clothing.tightsGloss = clamp(GetFloat(a), 0.0f, 1.0f);
					clothing.hasTightsGloss = true;
				}
				break;
				case EClothingKey::TightsBandHeightMm:
				{
					clothing.tightsBandHeightMm = clamp(GetFloat(a), 10.0f, 60.0f);
					clothing.hasTightsBandHeightMm = true;
				}
				break;
				case EClothingKey::TightsBandThicknessMm:
				{
					clothing.tightsBandThicknessMm = clamp(GetFloat(a), 0.5f, 5.0f);
					clothing.hasTightsBandThicknessMm = true;
				}
				break;
				case EClothingKey::BodywearSheerness:
				{
					clothing.bodywearSheerness = clamp(GetFloat(a), 0.0f, 1.0f);
					clothing.hasBodywearSheerness = true;
				}
				break;
				case EClothingKey::BodywearGloss:
				{
					clothing.bodywearGloss = clamp(GetFloat(a), 0.0f, 1.0f);
					clothing.hasBodywearGloss = true;
				}
				break;
				case EClothingKey::BodywearVCutAngleDegrees:
				{
					clothing.bodywearVCutAngleDegrees = clamp(GetFloat(a), 30.0f, 60.0f);
					clothing.hasBodywearVCutAngle = true;
				}
				break;
				case EClothingKey::BodywearStyle:
				{
					cstr style = GetString(a);
					if (Eq(style, "VCutBriefs") || Eq(style, "V cut briefs")) clothing.bodywearStyle = Animatrix::EBodywearStyle::VCutBriefs;
					else if (Eq(style, "VCutSwimsuit") || Eq(style, "V cut swimsuit")) clothing.bodywearStyle = Animatrix::EBodywearStyle::VCutSwimsuit;
					else if (Eq(style, "Leotard")) clothing.bodywearStyle = Animatrix::EBodywearStyle::Leotard;
					else ThrowSex(d.S(), "BodywearStyle must be VCutBriefs, VCutSwimsuit or Leotard");
					clothing.hasBodywearStyle = true;
				}
				break;
				case EClothingKey::BodywearBriefHeight:
				{
					clothing.bodywearBriefHeight = clamp(GetFloat(a), 0.45f, 1.15f);
					clothing.hasBodywearBriefHeight = true;
				}
				break;
				case EClothingKey::BodywearBackCurve:
				{
					clothing.bodywearBackCurve = clamp(GetFloat(a), 0.0f, 1.0f);
					clothing.hasBodywearBackCurve = true;
				}
				break;
				case EClothingKey::BodywearCupRadius:
				{
					clothing.bodywearCupRadius = clamp(GetFloat(a), 0.1f, 0.35f);
					clothing.hasBodywearCupRadius = true;
				}
				break;
				case EClothingKey::BodywearMeshTop:
				{
					cstr mt = GetString(a);
					if (Eq(mt, "None") || Eq(mt, "Off")) clothing.bodywearMeshTop = Animatrix::ESwimsuitMeshTop::None;
					else if (Eq(mt, "Sleeveless")) clothing.bodywearMeshTop = Animatrix::ESwimsuitMeshTop::Sleeveless;
					else if (Eq(mt, "Sleeved")) clothing.bodywearMeshTop = Animatrix::ESwimsuitMeshTop::Sleeved;
					else if (Eq(mt, "Underbust") || Eq(mt, "UnderbustTurtleneck")) clothing.bodywearMeshTop = Animatrix::ESwimsuitMeshTop::UnderbustTurtleneck;
					else ThrowSex(d.S(), "BodywearMeshTop must be None, Sleeveless, Sleeved or Underbust");
					clothing.hasBodywearMeshTop = true;
				}
				break;
				case EClothingKey::BodywearMeshTopSheerness:
				{
					clothing.bodywearMeshTopSheerness = clamp(GetFloat(a), 0.0f, 1.0f);
					clothing.hasBodywearMeshTopSheerness = true;
				}
				break;
				case EClothingKey::BodywearMeshColours:
				{
					cstr hex = GetString(a);
					if (hex[0] == '#') hex++;
					auto hexNib = [](char ch) -> int32
					{
						if (ch >= '0' && ch <= '9') return ch - '0';
						if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
						if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
						return -1;
					};
					int32 nibs[6] = { -1, -1, -1, -1, -1, -1 };
					bool valid = true;
					for (int ni = 0; ni < 6; ni++)
					{
						if (hex[ni] == 0) { valid = false; break; }
						nibs[ni] = hexNib(hex[ni]);
						if (nibs[ni] < 0) { valid = false; break; }
					}
					if (!valid || hex[6] != 0) ThrowSex(d.S(), "%s must be a #RRGGBB hex colour", a.Name());
					RGBAb col((uint8)((nibs[0] << 4) | nibs[1]), (uint8)((nibs[2] << 4) | nibs[3]), (uint8)((nibs[4] << 4) | nibs[5]), 255);
					if (Eq(a.Name(), "BodywearMeshTopColour"))
					{
						clothing.bodywearMeshTopColour = col;
						clothing.hasBodywearMeshTopColour = true;
					}
					else if (Eq(a.Name(), "BodywearMeshBodysuitColour"))
					{
						clothing.bodywearMeshBodysuitColour = col;
						clothing.hasBodywearMeshBodysuitColour = true;
					}
					else
					{
						clothing.bodywearMeshCollarColour = col;
						clothing.hasBodywearMeshCollarColour = true;
					}
				}
				break;
				case EClothingKey::BodywearMeshCollarSheerness:
				{
					clothing.bodywearMeshCollarSheerness = clamp(GetFloat(a), 0.0f, 1.0f);
					clothing.hasBodywearMeshCollarSheerness = true;
				}
				break;
				case EClothingKey::BodywearMeshCollarHeightMm:
				{
					clothing.bodywearMeshCollarHeightMm = clamp(GetFloat(a), 10.0f, 30.0f);
					clothing.hasBodywearMeshCollarHeightMm = true;
				}
				break;
				case EClothingKey::ModelMorphWaistNipPercent:
				{
					clothing.modelMorphWaistNipPercent = clamp(GetFloat(a), 0.0f, 10.0f);
					clothing.hasModelMorphWaistNipPercent = true;
				}
				break;
				case EClothingKey::ModelMorphWaistAbove:
				{
					clothing.modelMorphWaistAbove = clamp(GetFloat(a), 0.02f, 0.30f);
					clothing.hasModelMorphWaistAbove = true;
				}
				break;
				case EClothingKey::ModelMorphWaistBelow:
				{
					clothing.modelMorphWaistBelow = clamp(GetFloat(a), 0.02f, 0.30f);
					clothing.hasModelMorphWaistBelow = true;
				}
				break;
				case EClothingKey::ModelMorphUpperLeg:
				{
					clothing.modelMorphUpperLeg = clamp(GetFloat(a), 0.0f, 0.5f);
					clothing.hasModelMorphUpperLeg = true;
				}
				break;
				case EClothingKey::ModelMorphLowerLeg:
				{
					clothing.modelMorphLowerLeg = clamp(GetFloat(a), 0.0f, 0.5f);
					clothing.hasModelMorphLowerLeg = true;
				}
				break;
				case EClothingKey::ModelMorphBulk:
				{
					clothing.modelMorphBulk = clamp(GetFloat(a), 0.75f, 2.0f);
					clothing.hasModelMorphBulk = true;
				}
				break;
				case EClothingKey::ModelMorphTorsoLength:
				{
					clothing.modelMorphTorsoLength = clamp(GetFloat(a), 0.75f, 1.25f);
					clothing.hasModelMorphTorsoLength = true;
				}
				break;
				case EClothingKey::ModelMorphArmSize:
				{
					clothing.modelMorphArmSize = clamp(GetFloat(a), 0.75f, 3.0f);
					clothing.hasModelMorphArmSize = true;
				}
				break;
				case EClothingKey::ModelMorphHeadSize:
				{
					clothing.modelMorphHeadSize = clamp(GetFloat(a), 1.0f, 1.2f);
					clothing.hasModelMorphHeadSize = true;
				}
				break;
				case EClothingKey::ModelMorphLegSize:
				{
					clothing.modelMorphLegSize = clamp(GetFloat(a), 0.8f, 1.5f);
					clothing.hasModelMorphLegSize = true;
				}
				break;
				case EClothingKey::ModelMorphTShape:
				{
					clothing.modelMorphTShape = clamp(GetFloat(a), 0.0f, 0.25f);
					clothing.hasModelMorphTShape = true;
				}
				break;
				case EClothingKey::HeadwearType:
				{
					cstr hw = GetString(a);
					if (Eq(hw, "None")) clothing.armour.headwear.type = Animatrix::EHeadwearType::None;
					else if (Eq(hw, "Bowler")) clothing.armour.headwear.type = Animatrix::EHeadwearType::Bowler;
					else if (Eq(hw, "TopHat")) clothing.armour.headwear.type = Animatrix::EHeadwearType::TopHat;
					else if (Eq(hw, "Armet")) clothing.armour.headwear.type = Animatrix::EHeadwearType::Armet;
					else if (Eq(hw, "Bascinet")) clothing.armour.headwear.type = Animatrix::EHeadwearType::Bascinet;
					else if (Eq(hw, "PokeBonnet")) clothing.armour.headwear.type = Animatrix::EHeadwearType::PokeBonnet;
					else if (Eq(hw, "SpoonBonnet")) clothing.armour.headwear.type = Animatrix::EHeadwearType::SpoonBonnet;
					else if (Eq(hw, "CapoteBonnet")) clothing.armour.headwear.type = Animatrix::EHeadwearType::CapoteBonnet;
					else ThrowSex(d.S(), "Unknown HeadwearType %s", hw);
					clothing.hasArmour = true;
				}
				break;
				case EClothingKey::HeadwearScale:
				{ clothing.armour.headwear.scale = clamp(GetFloat(a), 0.70f, 1.40f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearClearance:
				{ clothing.armour.headwear.clearance = clamp(GetFloat(a), 0.0f, 0.030f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearVerticalOffset:
				{ clothing.armour.headwear.verticalOffset = clamp(GetFloat(a), -0.06f, 0.06f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearTilt:
				{ clothing.armour.headwear.tiltDegrees = clamp(GetFloat(a), -25.0f, 25.0f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearThickness:
				{ clothing.armour.headwear.thickness = clamp(GetFloat(a), 0.001f, 0.015f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearCrownHeight:
				{ clothing.armour.headwear.crownHeight = clamp(GetFloat(a), 0.06f, 0.30f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearBrimWidth:
				{ clothing.armour.headwear.brimWidth = clamp(GetFloat(a), 0.01f, 0.12f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearBrimCurl:
				{ clothing.armour.headwear.brimCurl = clamp(GetFloat(a), 0.0f, 1.0f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearCrownFlare:
				{ clothing.armour.headwear.crownFlare = clamp(GetFloat(a), -0.15f, 0.25f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearRingCount:
				{ clothing.armour.headwear.ringCount = clamp((int32)(GetFloat(a) + 0.5f), 6, 20); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearEyeSlotHeight:
				{ clothing.armour.headwear.eyeSlotHeight = clamp(GetFloat(a), 0.006f, 0.035f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearEyeSlotAngle:
				{ clothing.armour.headwear.eyeSlotAngleDeg = clamp(GetFloat(a), 25.0f, 90.0f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearVisorProjection:
				{ clothing.armour.headwear.visorProjection = clamp(GetFloat(a), 0.0f, 0.08f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearCrownPoint:
				{ clothing.armour.headwear.crownPoint = clamp(GetFloat(a), 0.0f, 0.12f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearNasalLength:
				{ clothing.armour.headwear.nasalLength = clamp(GetFloat(a), 0.03f, 0.14f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearNasalWidth:
				{ clothing.armour.headwear.nasalWidth = clamp(GetFloat(a), 0.006f, 0.035f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearNasalProjection:
				{ clothing.armour.headwear.nasalProjection = clamp(GetFloat(a), 0.004f, 0.045f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearBonnetBrimDepth:
				{ clothing.armour.headwear.bonnetBrimDepth = clamp(GetFloat(a), 0.03f, 0.20f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearBonnetBrimFlare:
				{ clothing.armour.headwear.bonnetBrimFlare = clamp(GetFloat(a), -0.20f, 0.80f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearBonnetCrownHeight:
				{ clothing.armour.headwear.bonnetCrownHeight = clamp(GetFloat(a), 0.0f, 0.12f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearBonnetRibbonLength:
				{ clothing.armour.headwear.bonnetRibbonLength = clamp(GetFloat(a), 0.0f, 0.35f); clothing.hasArmour = true; }
				break;
				case EClothingKey::HeadwearGloss:
				{ clothing.armour.headwear.gloss = clamp(GetFloat(a), 0.0f, 1.0f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourCuirass:
				{ clothing.armour.showCuirass = GetBool(a); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourShoulderStraps:
				{ clothing.armour.showShoulderStraps = GetBool(a); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourCuirassClearance:
				{ clothing.armour.cuirassClearance = clamp(GetFloat(a), 0.002f, 0.030f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourCuirassThickness:
				{ clothing.armour.cuirassThickness = clamp(GetFloat(a), 0.001f, 0.015f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourCuirassLowerTrim:
				{ clothing.armour.cuirassLowerTrim = clamp(GetFloat(a), 0.0f, 0.55f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourCuirassUpperTrim:
				{ clothing.armour.cuirassUpperTrim = clamp(GetFloat(a), 0.55f, 1.0f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourStrapWidth:
				{ clothing.armour.strapWidth = clamp(GetFloat(a), 0.010f, 0.070f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourStrapThickness:
				{ clothing.armour.strapThickness = clamp(GetFloat(a), 0.001f, 0.012f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourCuisse:
				{ clothing.armour.showCuisse = GetBool(a); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourPoleyn:
				{ clothing.armour.showPoleyn = GetBool(a); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourGreave:
				{ clothing.armour.showGreave = GetBool(a); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourLegRingCount:
				{ clothing.armour.legRingCount = clamp((int32)(GetFloat(a) + 0.5f), 3, 14); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourLegClearance:
				{ clothing.armour.legClearance = clamp(GetFloat(a), 0.002f, 0.025f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourLegThickness:
				{ clothing.armour.legThickness = clamp(GetFloat(a), 0.001f, 0.012f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourPoleynRadius:
				{ clothing.armour.poleynRadius = clamp(GetFloat(a), 0.004f, 0.045f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourRerebrace:
				{ clothing.armour.showRerebrace = GetBool(a); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourCouter:
				{ clothing.armour.showCouter = GetBool(a); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourVambrace:
				{ clothing.armour.showVambrace = GetBool(a); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourArmRingCount:
				{ clothing.armour.armRingCount = clamp((int32)(GetFloat(a) + 0.5f), 3, 12); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourArmClearance:
				{ clothing.armour.armClearance = clamp(GetFloat(a), 0.002f, 0.025f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourArmThickness:
				{ clothing.armour.armThickness = clamp(GetFloat(a), 0.001f, 0.012f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourCouterRadius:
				{ clothing.armour.couterRadius = clamp(GetFloat(a), 0.004f, 0.035f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourGauntlets:
				{ clothing.armour.showGauntlets = GetBool(a); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourGauntletClearance:
				{ clothing.armour.gauntletClearance = clamp(GetFloat(a), 0.001f, 0.012f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourGauntletThickness:
				{ clothing.armour.gauntletThickness = clamp(GetFloat(a), 0.001f, 0.008f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourFingerStrapWidth:
				{ clothing.armour.fingerStrapWidth = clamp(GetFloat(a), 0.003f, 0.016f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourFingerStrapThickness:
				{ clothing.armour.fingerStrapThickness = clamp(GetFloat(a), 0.001f, 0.006f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourMetalGloss:
				{ clothing.armour.metalGloss = clamp(GetFloat(a), 0.0f, 1.0f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourSabatons:
				{ clothing.armour.showSabatons = GetBool(a); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourSabatonLameCount:
				{ clothing.armour.sabatonLameCount = clamp((int32)GetFloat(a), 3, 10); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourSabatonLameThickness:
				{ clothing.armour.sabatonLameThickness = clamp(GetFloat(a), 0.002f, 0.008f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourSabatonCuffHeight:
				{ clothing.armour.sabatonCuffHeight = clamp(GetFloat(a), 0.08f, 0.24f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourSabatonToePoint:
				{ clothing.armour.sabatonToePoint = clamp(GetFloat(a), 0.0f, 0.045f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourShieldType:
				{
					cstr st = GetString(a);
					if (Eq(st, "None")) clothing.armour.shieldType = Animatrix::ArmourSettings::EShieldType::None;
					else if (Eq(st, "Buckler")) clothing.armour.shieldType = Animatrix::ArmourSettings::EShieldType::Buckler;
					else if (Eq(st, "Heater")) clothing.armour.shieldType = Animatrix::ArmourSettings::EShieldType::Heater;
					else if (Eq(st, "Kite")) clothing.armour.shieldType = Animatrix::ArmourSettings::EShieldType::Kite;
					else if (Eq(st, "Round")) clothing.armour.shieldType = Animatrix::ArmourSettings::EShieldType::Round;
					clothing.hasArmour = true;
				}
				break;
				case EClothingKey::ArmourShieldScale:
				{ clothing.armour.shieldScale = clamp(GetFloat(a), 0.6f, 1.6f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourShieldThickness:
				{ clothing.armour.shieldThickness = clamp(GetFloat(a), 0.005f, 0.030f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourShieldCurvature:
				{ clothing.armour.shieldCurvature = clamp(GetFloat(a), 0.0f, 1.0f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourShieldBossRadius:
				{ clothing.armour.shieldBossRadius = clamp(GetFloat(a), 0.025f, 0.140f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourShieldFaceGloss:
				{ clothing.armour.shieldFaceGloss = clamp(GetFloat(a), 0.0f, 1.0f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourMailSize:
				{ clothing.armour.mailSize = clamp(GetFloat(a), 0.006f, 0.040f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourMailDensity:
				{ clothing.armour.mailDensity = clamp(GetFloat(a), 0.4f, 2.5f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ArmourMailType:
				{
					cstr mt = GetString(a);
					if (Eq(mt, "Chainmail")) clothing.armour.mailType = Animatrix::ArmourSettings::EMailType::Chainmail;
					else if (Eq(mt, "Scale") || Eq(mt, "ScaleMail")) clothing.armour.mailType = Animatrix::ArmourSettings::EMailType::Scale;
					else clothing.armour.mailType = Animatrix::ArmourSettings::EMailType::None;
					clothing.hasArmour = true;
				}
				break;
				case EClothingKey::HeadwearAndArmourColours:
				{
					cstr hex = GetString(a);
					if (hex[0] == '#') hex++;
					auto hexNib = [](char ch) -> int32 { if (ch >= '0' && ch <= '9') return ch - '0'; if (ch >= 'a' && ch <= 'f') return 10 + ch - 'a'; if (ch >= 'A' && ch <= 'F') return 10 + ch - 'A'; return -1; };
					int32 nibs[6] = { 0 };
					bool valid = true;
					for (int32 ni = 0; ni < 6; ni++) { nibs[ni] = hexNib(hex[ni]); if (nibs[ni] < 0) { valid = false; break; } }
					if (!valid || hex[6] != 0) ThrowSex(d.S(), "%s must be a #RRGGBB hex colour", a.Name());
					RGBAb col((uint8)((nibs[0] << 4) | nibs[1]), (uint8)((nibs[2] << 4) | nibs[3]), (uint8)((nibs[4] << 4) | nibs[5]), 255);
					if (Eq(a.Name(), "HeadwearColour")) clothing.armour.headwear.colour = col;
					else if (Eq(a.Name(), "HeadwearTrimColour")) clothing.armour.headwear.trimColour = col;
					else if (Eq(a.Name(), "ArmourMetalColour")) clothing.armour.metalColour = col;
					else if (Eq(a.Name(), "ArmourStrapColour")) clothing.armour.strapColour = col;
					else if (Eq(a.Name(), "ArmourShieldFaceColour")) clothing.armour.shieldFaceColour = col;
					else clothing.armour.mailColour = col;
					clothing.hasArmour = true;
				}
				break;
				case EClothingKey::ButtonsSleeveEnds:
				{ clothing.armour.buttons.sleeveEnds = Eq(GetString(a), "true"); clothing.hasArmour = true; }
				break;
				case EClothingKey::ButtonsShirtFront:
				{ clothing.armour.buttons.shirtFront = Eq(GetString(a), "true"); clothing.hasArmour = true; }
				break;
				case EClothingKey::ButtonsCollar:
				{ clothing.armour.buttons.collar = Eq(GetString(a), "true"); clothing.hasArmour = true; }
				break;
				case EClothingKey::ButtonsHalterTop:
				{
					auto& buttons = clothing.armour.buttons;
					cstr value = GetString(a);
					buttons.halterTop = Eq(value, "true");
					// Old presets saved false as the default, so a legacy false becomes Auto. New presets save ButtonsHalterAuto beside this key
					buttons.halterAuto = !buttons.halterTop;
					const auto* autoAttribute = d.FindAttributeByName("ButtonsHalterAuto");
					if (autoAttribute)
					{
						buttons.halterAuto = Eq(GetString(*autoAttribute), "true");
					}
					if (Eq(value, "auto")) buttons.halterAuto = true;
					if (!d.FindAttributeByName("BodywearClosure"))
					{
						buttons.bodywearClosure = buttons.halterAuto ? Animatrix::ArmourSettings::EBodywearClosure::Auto
							: (buttons.halterTop ? Animatrix::ArmourSettings::EBodywearClosure::Buttons : Animatrix::ArmourSettings::EBodywearClosure::None);
					}
					clothing.hasArmour = true;
				}
				break;
				case EClothingKey::ButtonSizeMm:
				{ clothing.armour.buttons.sizeMm = clamp(GetFloat(a), 4.0f, 30.0f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ButtonSpacingMm:
				{ clothing.armour.buttons.spacingMm = clamp(GetFloat(a), 6.0f, 80.0f); clothing.hasArmour = true; }
				break;
				case EClothingKey::ButtonColour:
				{
				cstr hex = GetString(a);
				if (hex[0] == '#') hex++;
				auto hexNib = [](char ch) -> int32 { if (ch >= '0' && ch <= '9') return ch - '0'; if (ch >= 'a' && ch <= 'f') return 10 + ch - 'a'; if (ch >= 'A' && ch <= 'F') return 10 + ch - 'A'; return -1; };
				int32 nibs[6] = { 0 };
				bool valid = true;
				for (int32 ni = 0; ni < 6; ni++) { nibs[ni] = hexNib(hex[ni]); if (nibs[ni] < 0) { valid = false; break; } }
				if (!valid || hex[6] != 0) ThrowSex(d.S(), "%s must be a #RRGGBB hex colour", a.Name());
				clothing.armour.buttons.colour = RGBAb((uint8)((nibs[0] << 4) | nibs[1]), (uint8)((nibs[2] << 4) | nibs[3]), (uint8)((nibs[4] << 4) | nibs[5]), 255);
				clothing.hasArmour = true;
			}
				break;
				case EClothingKey::BodywearLeotardSleeve:
				{
					cstr sl = GetString(a);
					if (Eq(sl, "Sleeveless")) clothing.bodywearLeotardSleeve = Animatrix::ELeotardSleeve::Sleeveless;
					else if (Eq(sl, "Cap")) clothing.bodywearLeotardSleeve = Animatrix::ELeotardSleeve::Cap;
					else if (Eq(sl, "Short")) clothing.bodywearLeotardSleeve = Animatrix::ELeotardSleeve::Short;
					else if (Eq(sl, "Long")) clothing.bodywearLeotardSleeve = Animatrix::ELeotardSleeve::Long;
					else if (Eq(sl, "MeshBodysuit"))
					{
						clothing.bodywearLeotardSleeve = Animatrix::ELeotardSleeve::Long;
						clothing.bodywearMeshBodysuit = true;
						clothing.hasBodywearMeshBodysuit = true;
					}
					else ThrowSex(d.S(), "BodywearLeotardSleeve must be Sleeveless, Cap, Short, Long or MeshBodysuit");
					clothing.hasBodywearLeotardSleeve = true;
				}
				break;
				case EClothingKey::BodywearMeshBodysuit:
				{
					clothing.bodywearMeshBodysuit = GetBool(a);
					clothing.hasBodywearMeshBodysuit = true;
				}
				break;
				case EClothingKey::BodywearMeshBodysuitSleeves:
				{
					cstr sl = GetString(a);
					if (Eq(sl, "Sleeveless")) clothing.bodywearMeshBodysuitSleeves = Apparel::EMeshBodysuitSleeves::Sleeveless;
					else if (Eq(sl, "Sleeved")) clothing.bodywearMeshBodysuitSleeves = Apparel::EMeshBodysuitSleeves::Sleeved;
					else ThrowSex(d.S(), "BodywearMeshBodysuitSleeves must be Sleeveless or Sleeved");
					clothing.hasBodywearMeshBodysuitSleeves = true;
				}
				break;
				case EClothingKey::BodywearMeshBodysuitSheerness:
				{
					clothing.bodywearMeshBodysuitSheerness = clamp(GetFloat(a), 0.0f, 1.0f);
					clothing.hasBodywearMeshBodysuitSheerness = true;
				}
				break;
				case EClothingKey::BodywearMeshBodysuitGloss:
				{
					clothing.bodywearMeshBodysuitGloss = clamp(GetFloat(a), 0.0f, 1.0f);
					clothing.hasBodywearMeshBodysuitGloss = true;
				}
				break;
				case EClothingKey::BodywearMeshBodysuitThickness:
				{
					clothing.bodywearMeshBodysuitThicknessMm = clamp(GetFloat(a), 0.0f, 5.0f);
				}
				break;
				case EClothingKey::BodywearLeotardNeckline:
				{
					cstr nl = GetString(a);
					if (Eq(nl, "Scoop")) clothing.bodywearLeotardNeckline = Animatrix::ELeotardNeckline::Scoop;
					else if (Eq(nl, "Crew")) clothing.bodywearLeotardNeckline = Animatrix::ELeotardNeckline::Crew;
					else if (Eq(nl, "VNeck") || Eq(nl, "V-neck")) clothing.bodywearLeotardNeckline = Animatrix::ELeotardNeckline::VNeck;
					else if (Eq(nl, "Square")) clothing.bodywearLeotardNeckline = Animatrix::ELeotardNeckline::Square;
					else if (Eq(nl, "Sweetheart")) clothing.bodywearLeotardNeckline = Animatrix::ELeotardNeckline::Sweetheart;
					else if (Eq(nl, "Halter")) clothing.bodywearLeotardNeckline = Animatrix::ELeotardNeckline::Halter;
					else if (Eq(nl, "Turtleneck")) clothing.bodywearLeotardNeckline = Animatrix::ELeotardNeckline::Turtleneck;
					else ThrowSex(d.S(), "BodywearLeotardNeckline must be Scoop, Crew, VNeck, Square, Sweetheart, Halter or Turtleneck");
					clothing.hasBodywearLeotardNeckline = true;
				}
				break;
				case EClothingKey::BodywearExtrusionMm:
				{
					clothing.bodywearExtrusionMm = clamp(GetFloat(a), 0.0f, 3.0f);
					clothing.hasBodywearExtrusionMm = true;
				}
				break;
				case EClothingKey::ShirtFront:
				{
					cstr frontName = GetString(a);
					if (Eq(frontName, "Closed")) clothing.shirtFront = Animatrix::EShirtFront::Closed;
					else if (Eq(frontName, "Open")) clothing.shirtFront = Animatrix::EShirtFront::Open;
					else ThrowSex(d.S(), "ShirtFront must be Closed or Open");
					clothing.hasShirtFront = true;
				}
				break;
				case EClothingKey::ShirtBoning:
				{
					cstr boningName = GetString(a);
					if (Eq(boningName, "None")) clothing.shirtBoning = Animatrix::EShirtBoning::None;
					else if (Eq(boningName, "Seams")) clothing.shirtBoning = Animatrix::EShirtBoning::Seams;
					else if (Eq(boningName, "Princess") || Eq(boningName, "Vertical")) clothing.shirtBoning = Animatrix::EShirtBoning::Princess;
					else if (Eq(boningName, "Horizontal")) clothing.shirtBoning = Animatrix::EShirtBoning::Horizontal;
					else if (Eq(boningName, "Chevron")) clothing.shirtBoning = Animatrix::EShirtBoning::Chevron;
					else if (Eq(boningName, "Diamond")) clothing.shirtBoning = Animatrix::EShirtBoning::Diamond;
					else ThrowSex(d.S(), "ShirtBoning must be None, Seams, Princess, Horizontal, Chevron or Diamond");
					clothing.hasShirtBoning = true;
				}
				break;
				case EClothingKey::ShirtBoningStiffness:
				{
					clothing.shirtBoningStiffness = clamp(GetFloat(a), 0.0f, 1.0f);
					clothing.hasShirtBoningStiffness = true;
				}
				break;
				case EClothingKey::ShirtSeamDepth:
				{
					clothing.shirtSeamDepth = clamp(GetFloat(a), 0.0f, 0.006f);
					clothing.hasShirtSeamDepth = true;
				}
				break;
				case EClothingKey::TrouserBoningSeams:
				{
					clothing.trouserBoningSeams = GetBool(a);
					clothing.hasTrouserBoningSeams = true;
				}
				break;
				case EClothingKey::TrouserBoningPockets:
				{
					clothing.trouserBoningPockets = GetBool(a);
					clothing.hasTrouserBoningPockets = true;
				}
				break;
				default: ThrowUnknown(d, a); break;
			}
		}
	}

	void ParseWalk(const ISEXMLDirective& d, WalkSettings& walk)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			const WalkParameter* p = FindWalkParameter(a.Name());
			if (!p)
			{
				ThrowSex(a.S(), "Unknown walk parameter %s. The parameters are the fields of Rococo::Dolls::IK::WalkSettings with a capital first letter", a.Name());
				return;
			}

			float value = p->kind == EWalkKind::Flag ? (GetBool(a) ? 1.0f : 0.0f) : GetFloat(a);
			WriteSettings(walk, *p, value);
		}
	}

	void RequireDoll(const ISEXMLDirectiveList& items, const Animatrix::DollSettings& doll)
	{
		if (doll.path.length() == 0) ThrowSex(items.S(), "(Doll ...) needs a (Path <ping-path>)");
		if (doll.body.length() == 0) ThrowSex(items.S(), "(Doll ...) needs a (Body <sub-model>)");
		if (doll.leftLeg.length() == 0 || doll.rightLeg.length() == 0) ThrowSex(items.S(), "(Doll ...) needs (LeftLeg \"...\") and (RightLeg \"...\"): the bone chains of the legs, hip to ankle");
	}

	void AppendNumber(ISEXMLBuilder& b, cstr name, float value)
	{
		char text[32];
		SafeFormat(text, "%.9g", value);
		b.AddAtomicAttribute(name, text);
	}

	// ---- The Weapons mode ----

	Vec3 GetVec3(const ISEXMLAttribute& a)
	{
		auto& v = AsSmallVector(a.Value());
		if (v.NumberOfDimensions() != 3)
		{
			ThrowSex(a.S(), "Expecting (#Vec3 %s x y z)", a.Name());
		}
		return Vec3{ (float)v.X()[0], (float)v.X()[1], (float)v.X()[2] };
	}

	Degrees GetDegrees(const ISEXMLAttribute& a)
	{
		return Degrees{ GetFloat(a) };
	}

	// A list of names, (#List Weapons A B) or a string "A B", kept as one string separated by spaces
	HString GetNameList(const ISEXMLAttribute& a)
	{
		auto valueType = a.Value().Type();
		if (valueType == SEXMLValueType::AtomicList || valueType == SEXMLValueType::StringLiteralList || valueType == SEXMLValueType::MixedStringList)
		{
			auto& list = AsStringList(a.Value());
			char joined[1024] = { 0 };
			StackStringBuilder sb(joined, sizeof joined, StringBuilder::BUILD_EXISTING);
			for (size_t j = 0; j < list.NumberOfElements(); j++)
			{
				sb.AppendFormat("%s%s", j > 0 ? " " : "", list[j].buffer);
			}
			return HString(joined);
		}
		return GetString(a);
	}

	template<size_t N> int32 ParseNamed(const ISEXMLAttribute& a, const cstr (&names)[N], cstr what)
	{
		cstr text = GetString(a);
		for (size_t i = 0; i < N; i++)
		{
			if (Eq(text, names[i])) return (int32)i;
		}

		char known[256] = { 0 };
		StackStringBuilder sb(known, sizeof known, StringBuilder::BUILD_EXISTING);
		for (size_t i = 0; i < N; i++)
		{
			sb.AppendFormat("%s%s", i > 0 ? ", " : "", names[i]);
		}
		ThrowSex(a.S(), "Unknown %s %s. Known: %s", what, text, known);
		return 0;
	}

	const cstr handNames[] = { "Left", "Right" };
	const cstr bodyPartNames[] = { "Pelvis", "Torso", "Head", "UpperArm", "Forearm", "Thigh", "Shin" };
	const cstr dummyModeNames[] = { "None", "Dummy", "Opponent" };
	const cstr materialNames[] = { "Steel", "Wood" };
	const cstr thumbNames[] = { "Point", "Butt" };
	const cstr phaseNames[] = { "None", "Approach", "WindUp", "Strike", "FollowThrough", "Recovery" };
	static_assert(sizeof(bodyPartNames) / sizeof(bodyPartNames[0]) == (size_t)Animatrix::EBodyPart::Count, "A name for each EBodyPart");
	static_assert(sizeof(dummyModeNames) / sizeof(dummyModeNames[0]) == (size_t)Animatrix::ESparringMode::Count, "A name for each ESparringMode");

	Animatrix::EWeaponHand GetHand(const ISEXMLAttribute& a) { return (Animatrix::EWeaponHand)ParseNamed(a, handNames, "hand"); }

	// The flexion limits of the three joints of a finger, degrees, from a #Vec3
	void SetFlexLimits(cr_vec3 v, Degrees (&limits)[3])
	{
		limits[0] = Degrees{ clamp(v.x, 0.0f, 150.0f) };
		limits[1] = Degrees{ clamp(v.y, 0.0f, 150.0f) };
		limits[2] = Degrees{ clamp(v.z, 0.0f, 150.0f) };
	}

	// (WeaponHand (Side Left|Right) ...) of a doll file
	void ParseWeaponHand(const ISEXMLDirective& d, Animatrix::DollSettings& doll)
	{
		Animatrix::WeaponHandSettings h;
		h.isDefined = true;
		int32 side = -1;
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Side")) side = (int32)GetHand(a);
			else if (Eq(name, "Clavicle")) h.clavicle = GetString(a);
			else if (Eq(name, "Fingers")) h.fingers = GetString(a);
			else if (Eq(name, "Thumb")) h.thumb = GetString(a);
			else if (Eq(name, "PalmCentre")) h.palmCentre = GetVec3(a);
			else if (Eq(name, "PalmNormal")) h.palmNormal = GetVec3(a);
			else if (Eq(name, "PalmDepth")) h.palmDepth = GetFloat(a);
			else if (Eq(name, "GripDiagonal")) h.gripDiagonal = Degrees{ clamp(GetFloat(a), 0.0f, 60.0f) };
			else if (Eq(name, "GripInset")) h.gripInset = clamp(GetFloat(a), -0.05f, 0.05f);
			else if (Eq(name, "FingerRadius")) h.fingerRadius = clamp(GetFloat(a), 0.001f, 0.03f);
			else if (Eq(name, "TipLength")) h.tipLength = clamp(GetFloat(a), 0.1f, 2.0f);
			else if (Eq(name, "FingerFlex")) SetFlexLimits(GetVec3(a), h.fingerFlex);
			else if (Eq(name, "ThumbFlex")) SetFlexLimits(GetVec3(a), h.thumbFlex);
			else if (Eq(name, "ThumbOpposition")) h.thumbOpposition = Degrees{ clamp(GetFloat(a), 0.0f, 120.0f) };
			else if (Eq(name, "Rest")) h.rest = GetVec3(a);
			else ThrowUnknown(d, a);
		}

		if (side < 0)
		{
			ThrowSex(d.S(), "(WeaponHand ...) needs a (Side Left) or (Side Right)");
		}

		if (!(LengthSq(h.palmNormal) > 0))
		{
			ThrowSex(d.S(), "(WeaponHand ...) PalmNormal must be non zero");
		}

		doll.weaponRig.hands[side] = h;
	}

	// (Gaze (EyesOf Face) (Eyes "...") (HeadChain "...") ...) of a doll file: her eyes and head in the Weapons mode
	void ParseDollGaze(const ISEXMLDirective& d, Animatrix::DollSettings& doll)
	{
		auto& g = doll.gaze;
		g = Animatrix::DollGazeSettings();
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "EyesOf")) g.eyesOf = GetString(a);
			else if (Eq(name, "Eyes")) g.eyes = GetString(a);
			else if (Eq(name, "HeadChain")) g.headChain = GetString(a);
			else if (Eq(name, "MaxEyeYaw")) g.maxEyeYaw = Degrees{ clamp(GetFloat(a), 0.0f, 89.0f) };
			else if (Eq(name, "MaxEyePitch")) g.maxEyePitch = Degrees{ clamp(GetFloat(a), 0.0f, 89.0f) };
			else if (Eq(name, "SaccadeRate")) g.saccadeRate = clamp(GetFloat(a), 0.0f, 1000.0f);
			else if (Eq(name, "HeadThreshold")) g.headThreshold = Degrees{ clamp(GetFloat(a), 0.0f, 89.0f) };
			else if (Eq(name, "HeadShare")) g.headShare = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "HeadYawLimit")) g.headYawLimit = Degrees{ clamp(GetFloat(a), 0.0f, 89.0f) };
			else if (Eq(name, "HeadPitchUpLimit")) g.headPitchUpLimit = Degrees{ clamp(GetFloat(a), 0.0f, 89.0f) };
			else if (Eq(name, "HeadPitchDownLimit")) g.headPitchDownLimit = Degrees{ clamp(GetFloat(a), 0.0f, 89.0f) };
			else if (Eq(name, "HeadTurnRate")) g.headTurnRate = clamp(GetFloat(a), 0.0f, 1000.0f);
			else ThrowUnknown(d, a);
		}
		if (g.eyes.length() == 0 && g.headChain.length() == 0)
		{
			ThrowSex(d.S(), "(Gaze ...) needs (Eyes \"<bones>\"), (HeadChain \"<bones>\") or both");
		}
		g.isDefined = true;
	}

	// (BodyCapsule (Name ...) (Part Torso) (From <bone>) (To <bone>) (Radius ...)) of a doll file
	void ParseBodyCapsule(const ISEXMLDirective& d, Animatrix::DollSettings& doll)
	{
		auto& rig = doll.weaponRig;
		if (rig.capsuleCount >= Animatrix::MAX_BODY_CAPSULES)
		{
			ThrowSex(d.S(), "At most %d (BodyCapsule ...) directives", (int32)Animatrix::MAX_BODY_CAPSULES);
		}

		Animatrix::BodyCapsuleSettings c;
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Name")) c.name = GetString(a);
			else if (Eq(name, "Part")) c.part = (Animatrix::EBodyPart)ParseNamed(a, bodyPartNames, "body part");
			else if (Eq(name, "From")) c.from = GetString(a);
			else if (Eq(name, "To")) c.to = GetString(a);
			else if (Eq(name, "FromOffset")) c.fromOffset = GetVec3(a);
			else if (Eq(name, "ToOffset")) c.toOffset = GetVec3(a);
			else if (Eq(name, "Radius")) c.radius = GetFloat(a);
			else ThrowUnknown(d, a);
		}

		if (c.from.length() == 0 || !(c.radius > 0))
		{
			ThrowSex(d.S(), "(BodyCapsule ...) needs a (From <bone>) and a Radius above 0. (To <bone>) is optional, for a sphere");
		}

		if (c.to.length() == 0) c.to = c.from;
		rig.capsules[rig.capsuleCount++] = c;
	}

	// (TargetSpot (Spot Head) (Bone "head") (To "...") (Along 0.5) (#Vec3 Offset ...) (Radius ...) (Weight ...)) of a doll file
	void ParseTargetSpot(const ISEXMLDirective& d, Animatrix::DollSettings& doll)
	{
		if (doll.targetSpotCount >= Animatrix::MAX_TARGET_SPOTS)
		{
			ThrowSex(d.S(), "At most %d (TargetSpot ...) directives", (int32)Animatrix::MAX_TARGET_SPOTS);
		}

		Animatrix::TargetSpotSettings s;
		bool hasSpot = false;
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Spot"))
			{
				cstr spotName = GetString(a);
				if (!Combat::TryParseVulnerableSpot(spotName, OUT s.spot))
				{
					ThrowSex(a.S(), "Unknown vulnerable spot %s. Known: Head Throat Chest LeftShoulder RightShoulder Abdomen Groin LeftLeg RightLeg", spotName);
				}
				hasSpot = true;
			}
			else if (Eq(name, "Bone")) s.bone = GetString(a);
			else if (Eq(name, "To")) s.to = GetString(a);
			else if (Eq(name, "Along")) s.along = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "Offset")) s.offset = GetVec3(a);
			else if (Eq(name, "Radius")) s.radius = max(0.005f, GetFloat(a));
			else if (Eq(name, "Weight")) s.weight = max(0.0f, GetFloat(a));
			else ThrowUnknown(d, a);
		}
		if (!hasSpot || s.bone.length() == 0)
		{
			ThrowSex(d.S(), "(TargetSpot ...) needs a (Spot <Head|Throat|Chest|LeftShoulder|RightShoulder|Abdomen|Groin|LeftLeg|RightLeg>) and a (Bone <bone>). (To <bone>), Along, Offset, Radius and Weight are optional");
		}

		doll.targetSpots[doll.targetSpotCount++] = s;
	}


	void ParseWeapon(const ISEXMLDirective& d, Animatrix::WeaponsSettings& ws)
	{
		if (ws.weaponCount >= Animatrix::MAX_WEAPONS)
		{
			ThrowSex(d.S(), "At most %d (Weapon ...) directives", (int32)Animatrix::MAX_WEAPONS);
		}

		Animatrix::WeaponSettings w;
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Name")) w.name = GetString(a);
			else if (Eq(name, "Material")) w.material = (Animatrix::EWeaponMaterial)ParseNamed(a, materialNames, "material");
			else if (Eq(name, "Length")) w.length = GetFloat(a);
			else if (Eq(name, "Radius")) w.radius = GetFloat(a);
			else if (Eq(name, "TipRadius")) w.tipRadius = GetFloat(a);
			else if (Eq(name, "CrossAlong")) w.crossAlong = GetFloat(a);
			else if (Eq(name, "CrossLength")) w.crossLength = GetFloat(a);
			else if (Eq(name, "CrossRadius")) w.crossRadius = GetFloat(a);
			else if (Eq(name, "PommelRadius")) w.pommelRadius = GetFloat(a);
			else if (Eq(name, "HandleLength")) w.handleLength = GetFloat(a);
			else if (Eq(name, "GripRadius")) w.gripRadius = max(0.0f, GetFloat(a));
			else if (Eq(name, "Mass")) w.mass = max(0.0f, GetFloat(a));
			else if (Eq(name, "BalanceAlong")) w.balanceAlong = GetFloat(a);
			else if (Eq(name, "Unarmed")) w.isUnarmed = GetBool(a);
			else if (Eq(name, "LeftThumb")) w.thumbs[(int32)Animatrix::EWeaponHand::Left] = (Animatrix::EGripThumb)ParseNamed(a, thumbNames, "thumb");
			else if (Eq(name, "RightThumb")) w.thumbs[(int32)Animatrix::EWeaponHand::Right] = (Animatrix::EGripThumb)ParseNamed(a, thumbNames, "thumb");
			else if (Eq(name, "LeftGrip") || Eq(name, "RightGrip"))
			{
				if (w.gripCount >= 2)
				{
					ThrowSex(a.S(), "A weapon has at most two grips");
				}
				auto& g = w.grips[w.gripCount++];
				g.hand = Eq(name, "LeftGrip") ? Animatrix::EWeaponHand::Left : Animatrix::EWeaponHand::Right;
				g.along = GetFloat(a);
			}
			else ThrowUnknown(d, a);
		}

		if (w.isUnarmed)
		{
			if (w.name.length() == 0)
			{
				ThrowSex(d.S(), "An unarmed (Weapon ...) needs a Name");
			}
			if (w.gripCount > 0)
			{
				ThrowSex(d.S(), "(Weapon %s ...) is Unarmed and cannot have grips", w.name.c_str());
			}
			w.length = 0;
			w.radius = 0;
		}
		else if (w.name.length() == 0 || !(w.length > 0) || !(w.radius > 0) || w.gripCount == 0)
		{
			ThrowSex(d.S(), "(Weapon ...) needs a Name, a Length and a Radius above 0, and a (LeftGrip <metres>) or (RightGrip <metres>) or both");
		}

		if (w.gripCount == 2 && w.grips[0].hand == w.grips[1].hand)
		{
			ThrowSex(d.S(), "(Weapon %s ...) has two grips for the same hand", w.name.c_str());
		}

		for (int32 i = 0; i < w.gripCount; i++)
		{
			if (w.grips[i].along < 0 || w.grips[i].along > w.length)
			{
				ThrowSex(d.S(), "(Weapon %s ...) has a grip off its length", w.name.c_str());
			}
		}

		if (Animatrix::FindWeapon(ws, w.name) >= 0)
		{
			ThrowSex(d.S(), "Duplicate (Weapon %s ...)", w.name.c_str());
		}

		ws.weapons[ws.weaponCount++] = w;
	}

	void ParseStance(const ISEXMLDirective& d, Animatrix::WeaponStance& st)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "LeadFoot")) st.leadFoot = GetVec3(a);
			else if (Eq(name, "RearFoot")) st.rearFoot = GetVec3(a);
			else if (Eq(name, "LeadFootYaw")) st.leadFootYaw = GetDegrees(a);
			else if (Eq(name, "RearFootYaw")) st.rearFootYaw = GetDegrees(a);
			else if (Eq(name, "Lead")) st.lead = GetHand(a);
			else if (Eq(name, "Crouch")) st.crouch = GetFloat(a);
			else if (Eq(name, "HipYaw")) st.hipYaw = GetDegrees(a);
			else if (Eq(name, "Twist")) st.twist = GetDegrees(a);
			else if (Eq(name, "Lean")) st.lean = GetDegrees(a);
			else if (Eq(name, "KneePole")) st.kneePole = GetFloat(a);
			else ThrowUnknown(d, a);
		}
	}

	void ParseArena(const ISEXMLDirective& d, Animatrix::WeaponArenaSettings& arena)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "CameraDistance")) arena.cameraDistance = GetFloat(a);
			else if (Eq(name, "CameraHeight")) arena.cameraHeight = GetFloat(a);
			else if (Eq(name, "CameraYaw")) arena.cameraYaw = GetDegrees(a);
			else if (Eq(name, "CameraPitch")) arena.cameraPitch = GetDegrees(a);
			else if (Eq(name, "FloorSize")) arena.floorSize = GetFloat(a);
			else if (Eq(name, "Clearance")) arena.clearance = GetFloat(a);
			else if (Eq(name, "SolverIterations")) arena.solverIterations = GetInt(a);
			else if (Eq(name, "HandClearance")) arena.handClearance = GetFloat(a);
			else if (Eq(name, "CameraFollowHz")) arena.cameraFollowHz = max(0.0f, GetFloat(a));
			else ThrowUnknown(d, a);
		}
	}

	const cstr footworkSetNames[] = { "Planted", "Arched" };
	const cstr fighterMoveWeightNames[] = { "HoldWeight", "AdvanceWeight", "RetreatWeight", "BobWeight", "WeaveLeftWeight", "WeaveRightWeight", "SwitchFootworkWeight", "SwingWeight", "ChangeGuardWeight" };
	static_assert(sizeof(fighterMoveWeightNames) / sizeof(fighterMoveWeightNames[0]) == (size_t)Animatrix::EFighterMove::Count, "A weight for each EFighterMove");

	void ParseFootwork(const ISEXMLDirective& d, Animatrix::FootworkSettings& f)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "PlantedWidth")) f.plantedWidth = GetFloat(a);
			else if (Eq(name, "PlantedCrouch")) f.plantedCrouch = GetFloat(a);
			else if (Eq(name, "ArchedWidth")) f.archedWidth = GetFloat(a);
			else if (Eq(name, "ArchedCrouch")) f.archedCrouch = GetFloat(a);
			else if (Eq(name, "HeelLift")) f.heelLift = max(0.0f, GetFloat(a));
			else if (Eq(name, "AnkleToBall")) f.ankleToBall = max(0.02f, GetFloat(a));
			else if (Eq(name, "BounceHeight")) f.bounceHeight = max(0.0f, GetFloat(a));
			else if (Eq(name, "BounceRate")) f.bounceRate = max(0.0f, GetFloat(a));
			else if (Eq(name, "PlantedStep")) f.plantedStep = max(0.0f, GetFloat(a));
			else if (Eq(name, "ArchedStep")) f.archedStep = max(0.0f, GetFloat(a));
			else if (Eq(name, "PlantedStepSeconds")) f.plantedStepSeconds = max(0.05f, GetFloat(a));
			else if (Eq(name, "ArchedStepSeconds")) f.archedStepSeconds = max(0.05f, GetFloat(a));
			else if (Eq(name, "StepLift")) f.stepLift = max(0.0f, GetFloat(a));
			else if (Eq(name, "SetBlendSeconds")) f.setBlendSeconds = max(0.0f, GetFloat(a));
			else if (Eq(name, "BobDepth")) f.bobDepth = max(0.0f, GetFloat(a));
			else if (Eq(name, "BobSeconds")) f.bobSeconds = max(0.05f, GetFloat(a));
			else if (Eq(name, "BobLean")) f.bobLean = GetDegrees(a);
			else if (Eq(name, "WeaveWidth")) f.weaveWidth = max(0.0f, GetFloat(a));
			else if (Eq(name, "WeaveDepth")) f.weaveDepth = max(0.0f, GetFloat(a));
			else if (Eq(name, "WeaveSeconds")) f.weaveSeconds = max(0.05f, GetFloat(a));
			else if (Eq(name, "WeaveRoll")) f.weaveRoll = GetDegrees(a);
			else if (Eq(name, "MaxTravel")) f.maxTravel = max(0.0f, GetFloat(a));
			else ThrowUnknown(d, a);
		}
	}

	void ParseFighterAI(const ISEXMLDirective& d, Animatrix::FighterAISettings& f)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Seed")) f.seed = (uint32)max(0, GetInt(a));
			else if (Eq(name, "MinThink")) f.minThink = max(0.05f, GetFloat(a));
			else if (Eq(name, "MaxThink")) f.maxThink = max(0.05f, GetFloat(a));
			else if (Eq(name, "StartFootwork")) f.startFootwork = (Animatrix::EFootworkSet)ParseNamed(a, footworkSetNames, "footwork");
			else if (Eq(name, "UnarmedGuardSwitchMin")) f.unarmedGuardSwitchMin = clamp(GetFloat(a), 0.2f, 30.0f);
			else if (Eq(name, "UnarmedGuardSwitchMax")) f.unarmedGuardSwitchMax = clamp(GetFloat(a), 0.2f, 30.0f);
			else if (Eq(name, "UnarmedGuardBlendSeconds")) f.unarmedGuardBlendSeconds = clamp(GetFloat(a), 0.05f, 2.0f);
			else if (Eq(name, "UnarmedGuardSwitchMinShare")) f.unarmedGuardSwitchMinShare = clamp(GetFloat(a), 0.10f, 0.99f);
			else if (Eq(name, "UnarmedGuardSwitchMaxShare")) f.unarmedGuardSwitchMaxShare = clamp(GetFloat(a), 0.10f, 0.99f);
			else if (Eq(name, "UnarmedGuardMinSwitchSeconds")) f.unarmedGuardMinSwitchSeconds = clamp(GetFloat(a), 0.0f, 2.0f);
			else if (Eq(name, "UnarmedGuardSpringHz")) f.unarmedGuardSpringHz = clamp(GetFloat(a), 0.4f, 6.0f);
			else if (Eq(name, "UnarmedOneTwoChance")) f.unarmedOneTwoChance = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "UnarmedOneTwoJabSpeed")) f.unarmedOneTwoJabSpeed = clamp(GetFloat(a), 0.5f, 3.0f);
			else if (Eq(name, "UnarmedOneTwoJabForce")) f.unarmedOneTwoJabForce = clamp(GetFloat(a), 0.05f, 1.0f);
			else if (Eq(name, "UnarmedOneTwoCrossForce")) f.unarmedOneTwoCrossForce = clamp(GetFloat(a), 0.2f, 3.0f);
			else if (Eq(name, "UnarmedOneTwoCrossShare")) f.unarmedOneTwoCrossShare = clamp(GetFloat(a), 0.05f, 0.95f);
			else if (Eq(name, "UnarmedOneTwoCrossSeconds")) f.unarmedOneTwoCrossSeconds = clamp(GetFloat(a), 0.06f, 0.60f);
			else if (Eq(name, "UnarmedOneTwoCrossRecovery")) f.unarmedOneTwoCrossRecovery = clamp(GetFloat(a), 0.06f, 0.80f);
			else if (Eq(name, "UnarmedOneTwoOpeningMetres")) f.unarmedOneTwoOpeningMetres = clamp(GetFloat(a), 0.0f, 0.30f);
			else if (Eq(name, "UnarmedJabRetractSeconds")) f.unarmedJabRetractSeconds = clamp(GetFloat(a), 0.04f, 0.40f);
			else if (Eq(name, "UnarmedRelaxMargin")) f.unarmedRelaxMargin = clamp(GetFloat(a), 0.0f, 3.0f);
			else if (Eq(name, "UnarmedRelaxSeconds")) f.unarmedRelaxSeconds = clamp(GetFloat(a), 0.05f, 3.0f);
			else if (Eq(name, "UnarmedArmLagMinSeconds")) f.unarmedArmLagMinSeconds = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "UnarmedArmLagMaxSeconds")) f.unarmedArmLagMaxSeconds = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "UnarmedArmSpringSpread")) f.unarmedArmSpringSpread = clamp(GetFloat(a), 0.0f, 0.6f);
			else if (Eq(name, "UnarmedArmArcForward")) f.unarmedArmArcForward = clamp(GetFloat(a), 0.0f, 0.30f);
			else if (Eq(name, "UnarmedArmArcInward")) f.unarmedArmArcInward = clamp(GetFloat(a), 0.0f, 0.30f);
			else if (Eq(name, "UnarmedArmArcSeconds")) f.unarmedArmArcSeconds = clamp(GetFloat(a), 0.05f, 2.0f);
			else if (Eq(name, "UnarmedFighterRelaxDelayMax")) f.unarmedFighterRelaxDelayMax = clamp(GetFloat(a), 0.0f, 2.0f);
			else if (Eq(name, "UnarmedFighterRelaxSpread")) f.unarmedFighterRelaxSpread = clamp(GetFloat(a), 0.0f, 0.5f);
			else if (Eq(name, "UnarmedRelaxKickMargin")) f.unarmedRelaxKickMargin = clamp(GetFloat(a), 0.0f, 3.0f);
			else if (Eq(name, "UnarmedTauntMinSeconds")) f.unarmedTauntMinSeconds = clamp(GetFloat(a), 0.0f, 600.0f);
			else if (Eq(name, "UnarmedPunchBlockShare")) f.unarmedPunchBlockShare = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "UnarmedPunchSlipShare")) f.unarmedPunchSlipShare = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "UnarmedUppercutBlockShare")) f.unarmedUppercutBlockShare = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "UnarmedKickBlockShare")) f.unarmedKickBlockShare = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "UnarmedKickWeaveShare")) f.unarmedKickWeaveShare = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "UnarmedKickCounterChance")) f.unarmedKickCounterChance = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "UnarmedSlipDegrees")) f.unarmedSlipDegrees = clamp(GetFloat(a), 0.0f, 45.0f);
			else if (Eq(name, "UnarmedSlipLeanDegrees")) f.unarmedSlipLeanDegrees = clamp(GetFloat(a), 0.0f, 30.0f);
			else if (Eq(name, "UnarmedWeaveTurnDegrees")) f.unarmedWeaveTurnDegrees = clamp(GetFloat(a), 0.0f, 45.0f);
			else if (Eq(name, "UnarmedWeaveLeanDegrees")) f.unarmedWeaveLeanDegrees = clamp(GetFloat(a), 0.0f, 40.0f);
			else if (Eq(name, "UnarmedWeaveDrop")) f.unarmedWeaveDrop = clamp(GetFloat(a), 0.0f, 0.30f);
			else if (Eq(name, "UnarmedTauntCooldownMin")) f.unarmedTauntCooldownMin = clamp(GetFloat(a), 0.0f, 120.0f);
			else if (Eq(name, "UnarmedTauntCooldownMax")) f.unarmedTauntCooldownMax = clamp(GetFloat(a), 0.0f, 120.0f);
			else if (Eq(name, "UnarmedTauntChance")) f.unarmedTauntChance = clamp(GetFloat(a), 0.0f, 1.0f);
			else
			{
				bool isWeight = false;
				for (int32 j = 0; j < (int32)Animatrix::EFighterMove::Count; j++)
				{
					if (Eq(name, fighterMoveWeightNames[j]))
					{
						f.weights[j] = max(0.0f, GetFloat(a));
						isWeight = true;
					}
				}
				if (!isWeight) ThrowUnknown(d, a);
			}
		}
	}

	void ParseArmPhysics(const ISEXMLDirective& d, Animatrix::ArmPhysicsSettings& p)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "SubstepHz")) p.substepHz = clamp(GetInt(a), 240, 1000);
			else if (Eq(name, "FrequencyHz")) p.frequencyHz = max(0.0f, GetFloat(a));
			else if (Eq(name, "DampingRatio")) p.dampingRatio = max(0.0f, GetFloat(a));
			else if (Eq(name, "MaxForce")) p.maxForce = max(0.0f, GetFloat(a));
			else if (Eq(name, "MaxTorque")) p.maxTorque = max(0.0f, GetFloat(a));
			else if (Eq(name, "GravityFeedForward")) p.gravityFeedForward = GetFloat(a);
			else if (Eq(name, "VelocityFeedForward")) p.velocityFeedForward = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "HandMass")) p.handMass = max(0.0f, GetFloat(a));
			else if (Eq(name, "InManualMode")) p.inManualMode = GetBool(a);
			else ThrowUnknown(d, a);
		}
	}

	void ParseBalance(const ISEXMLDirective& d, Animatrix::BalanceSettings& b)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "BodyMass")) b.bodyMass = max(1.0f, GetFloat(a));
			else if (Eq(name, "PelvisHeight")) b.pelvisHeight = GetFloat(a);
			else if (Eq(name, "TrunkInertia")) b.trunkInertia = max(0.0f, GetFloat(a));
			else if (Eq(name, "CounterFrequencyHz")) b.counterFrequencyHz = max(0.0f, GetFloat(a));
			else if (Eq(name, "CounterDampingRatio")) b.counterDampingRatio = max(0.0f, GetFloat(a));
			else if (Eq(name, "MaxCounterTurn")) b.maxCounterTurn = GetDegrees(a);
			else if (Eq(name, "PelvisShiftSeconds")) b.pelvisShiftSeconds = max(0.0f, GetFloat(a));
			else if (Eq(name, "MaxPelvisShift")) b.maxPelvisShift = max(0.0f, GetFloat(a));
			else if (Eq(name, "FootLength")) b.footLength = max(0.05f, GetFloat(a));
			else if (Eq(name, "FootWidth")) b.footWidth = max(0.02f, GetFloat(a));
			else if (Eq(name, "HeelToAnkle")) b.heelToAnkle = max(0.0f, GetFloat(a));
			else ThrowUnknown(d, a);
		}
	}

	void CheckWeaponNames(const ISEXMLDirective& d, const Animatrix::WeaponsSettings& ws, cstr list)
	{
		// Each name of the list must be a weapon defined above
		cstr p = list;
		while (*p)
		{
			while (*p == ' ' || *p == ',') p++;
			cstr start = p;
			while (*p && *p != ' ' && *p != ',') p++;
			size_t n = (size_t)(p - start);
			if (n == 0) continue;
			char name[128];
			if (n >= sizeof name) ThrowSex(d.S(), "A weapon name is too long");
			memcpy(name, start, n);
			name[n] = 0;
			if (Animatrix::FindWeapon(ws, name) < 0)
			{
				ThrowSex(d.S(), "Unknown weapon %s. Define it with (Weapon (Name %s) ...) above", name, name);
			}
		}
	}

	void ParseGuard(const ISEXMLDirective& d, Animatrix::WeaponsSettings& ws)
	{
		if (ws.guardCount >= Animatrix::MAX_GUARDS)
		{
			ThrowSex(d.S(), "At most %d (Guard ...) directives", (int32)Animatrix::MAX_GUARDS);
		}

		Animatrix::GuardSettings g;
		bool hasHold = false;
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Name")) g.name = GetString(a);
			else if (Eq(name, "Weapons")) g.weapons = GetNameList(a);
			else if (Eq(name, "Hold")) { g.hold = GetVec3(a); hasHold = true; }
			else if (Eq(name, "Point")) g.point = GetVec3(a);
			else if (Eq(name, "Edge")) g.edge = GetVec3(a);
			else if (Eq(name, "Lead")) { g.lead = GetHand(a); g.hasLead = true; }
			else if (Eq(name, "Crouch")) { g.crouch = GetFloat(a); g.hasCrouch = true; }
			else if (Eq(name, "Twist")) { g.twist = GetDegrees(a); g.hasTwist = true; }
			else if (Eq(name, "Lean")) { g.lean = GetDegrees(a); g.hasLean = true; }
			else ThrowUnknown(d, a);
		}

		if (g.name.length() == 0 || !hasHold || g.weapons.length() == 0)
		{
			ThrowSex(d.S(), "(Guard ...) needs a Name, (#List Weapons ...) and (#Vec3 Hold x y z)");
		}

		Animatrix::WeaponPose pose;
		if (!Animatrix::TryMakeWeaponPose(g.hold, g.point, g.edge, pose))
		{
			ThrowSex(d.S(), "(Guard %s ...) needs a non zero Point", g.name.c_str());
		}

		CheckWeaponNames(d, ws, g.weapons.c_str());

		if (Animatrix::FindGuard(ws, g.name) >= 0)
		{
			ThrowSex(d.S(), "Duplicate (Guard %s ...)", g.name.c_str());
		}

		ws.guards[ws.guardCount++] = g;
	}

	void ParseSwingKey(const ISEXMLDirective& d, Animatrix::SwingSettings& swing)
	{
		if (!Eq(d.FQName(), "Key"))
		{
			ThrowSex(d.S(), "Unknown directive (%s ...) in a (Swing ...). Known: Key", d.FQName());
		}

		if (swing.keyCount >= Animatrix::MAX_SWING_KEYS)
		{
			ThrowSex(d.S(), "At most %d (Key ...) in a (Swing ...)", (int32)Animatrix::MAX_SWING_KEYS);
		}

		Animatrix::SwingKey k;
		bool hasHold = false;
		bool hasTime = false;
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Time")) { k.time = GetFloat(a); hasTime = true; }
			else if (Eq(name, "Phase")) k.phase = (Animatrix::ESwingPhase)ParseNamed(a, phaseNames, "phase");
			else if (Eq(name, "Hold")) { k.hold = GetVec3(a); hasHold = true; }
			else if (Eq(name, "Point")) k.point = GetVec3(a);
			else if (Eq(name, "Edge")) k.edge = GetVec3(a);
			else ThrowUnknown(d, a);
		}

		Animatrix::WeaponPose pose;
		if (!hasTime || !hasHold || !Animatrix::TryMakeWeaponPose(k.hold, k.point, k.edge, pose))
		{
			ThrowSex(d.S(), "(Key ...) needs a Time, (#Vec3 Hold x y z) and a non zero Point");
		}

		if (swing.keyCount > 0 && k.time <= swing.keys[swing.keyCount - 1].time)
		{
			ThrowSex(d.S(), "The keys of (Swing %s ...) must be in order of their times", swing.name.c_str());
		}

		swing.keys[swing.keyCount++] = k;
	}

	const cstr attackKindNames[] = { "Cut", "Thrust" };

	// (Targets "Head Throat") or (#List Targets Head Throat): vulnerable spots, by the names of Dolls::Combat::EVulnerableSpot
	Combat::VulnerableSpotSet GetSpotSet(const ISEXMLAttribute& a)
	{
		HString list = GetNameList(a);
		Combat::VulnerableSpotSet set;
		cstr p = list.c_str();
		char name[64];
		while (*p)
		{
			while (*p == ' ' || *p == ',') p++;
			if (!*p) break;
			int32 n = 0;
			while (*p && *p != ' ' && *p != ',')
			{
				if (n < (int32)sizeof(name) - 1) name[n++] = *p;
				p++;
			}
			name[n] = 0;
			Combat::EVulnerableSpot spot = Combat::EVulnerableSpot::Chest;
			if (!Combat::TryParseVulnerableSpot(name, OUT spot))
			{
				ThrowSex(a.S(), "Unknown vulnerable spot %s. Known: Head Throat Chest LeftShoulder RightShoulder Abdomen Groin LeftLeg RightLeg", name);
			}
			set = Combat::WithSpot(set, spot);
		}
		return set;
	}

	// (Dummy ...) of a weapons file
	void ParseDummy(const ISEXMLDirective& d, Animatrix::DummySettings& m)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Shown")) m.mode = GetBool(a) ? (m.mode == Animatrix::ESparringMode::None ? Animatrix::ESparringMode::Dummy : m.mode) : Animatrix::ESparringMode::None;
			else if (Eq(name, "Mode")) m.mode = (Animatrix::ESparringMode)ParseNamed(a, dummyModeNames, "dummy mode");
			else if (Eq(name, "Distance")) m.distance = GetFloat(a);
			else if (Eq(name, "MinDistance")) m.minDistance = max(0.3f, GetFloat(a));
			else if (Eq(name, "MaxDistance")) m.maxDistance = GetFloat(a);
			else if (Eq(name, "BaseRadius")) m.baseRadius = max(0.01f, GetFloat(a));
			else if (Eq(name, "BaseHeight")) m.baseHeight = max(0.005f, GetFloat(a));
			else if (Eq(name, "HipHeight")) m.hipHeight = max(0.2f, GetFloat(a));
			else if (Eq(name, "LegSpread")) m.legSpread = max(0.0f, GetFloat(a));
			else if (Eq(name, "LegRadius")) m.legRadius = max(0.005f, GetFloat(a));
			else if (Eq(name, "WaistRadius")) m.waistRadius = max(0.02f, GetFloat(a));
			else if (Eq(name, "ChestRadius")) m.chestRadius = max(0.02f, GetFloat(a));
			else if (Eq(name, "ShoulderHeight")) m.shoulderHeight = max(0.3f, GetFloat(a));
			else if (Eq(name, "ShoulderWidth")) m.shoulderWidth = max(0.05f, GetFloat(a));
			else if (Eq(name, "ArmLength")) m.armLength = max(0.0f, GetFloat(a));
			else if (Eq(name, "ArmRadius")) m.armRadius = max(0.005f, GetFloat(a));
			else if (Eq(name, "NeckLength")) m.neckLength = max(0.0f, GetFloat(a));
			else if (Eq(name, "NeckRadius")) m.neckRadius = max(0.005f, GetFloat(a));
			else if (Eq(name, "HeadRadius")) m.headRadius = max(0.02f, GetFloat(a));
			else if (Eq(name, "Moving")) m.isMoving = GetBool(a);
			else if (Eq(name, "BobHeight")) m.bobHeight = max(0.0f, GetFloat(a));
			else if (Eq(name, "BobRate")) m.bobRate = max(0.0f, GetFloat(a));
			else if (Eq(name, "TurnAmplitude")) m.turnAmplitude = GetDegrees(a);
			else if (Eq(name, "TurnRate")) m.turnRate = max(0.0f, GetFloat(a));
			else ThrowUnknown(d, a);
		}
		m.maxDistance = max(m.minDistance, m.maxDistance);
		m.distance = clamp(m.distance, m.minDistance, m.maxDistance);
	}

	// (Attack ...) of a weapons file
	void ParseAttack(const ISEXMLDirective& d, Animatrix::AttackSettings& k)
	{
		auto& b = k.balance;
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "StepDistance")) b.stepDistance = max(0.0f, GetFloat(a));
			else if (Eq(name, "LungeDistance")) b.lungeDistance = max(0.0f, GetFloat(a));
			else if (Eq(name, "RangeTolerance")) b.rangeTolerance = max(0.0f, GetFloat(a));
			else if (Eq(name, "MaxChargeSpeed")) b.maxChargeSpeed = max(0.0f, GetFloat(a));
			else if (Eq(name, "ChargeAcceleration")) b.chargeAcceleration = max(0.0f, GetFloat(a));
			else if (Eq(name, "BrakeDeceleration")) b.brakeDeceleration = max(0.1f, GetFloat(a));
			else if (Eq(name, "StoppingMargin")) b.stoppingMargin = max(0.0f, GetFloat(a));
			else if (Eq(name, "LungeSlack")) b.lungeSlack = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "PlantSeconds")) b.plantSeconds = max(0.0f, GetFloat(a));
			else if (Eq(name, "SettleSpeed")) b.settleSpeed = max(0.0f, GetFloat(a));
			else if (Eq(name, "LungeCrouch")) k.lungeCrouch = max(0.0f, GetFloat(a));
			else if (Eq(name, "LungeLean")) k.lungeLean = GetDegrees(a);
			else if (Eq(name, "LungeBodyShare")) k.lungeBodyShare = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "LungePlantHoldSeconds")) k.lungePlantHoldSeconds = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "StepBodyShare")) k.stepBodyShare = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "ChargeStepSeconds")) k.chargeStepSeconds = max(0.08f, GetFloat(a));
			else if (Eq(name, "ChargeStepLift")) k.chargeStepLift = max(0.0f, GetFloat(a));
			else if (Eq(name, "ChargeLean")) k.chargeLean = GetDegrees(a);
			else if (Eq(name, "BrakeCrouch")) k.brakeCrouch = max(0.0f, GetFloat(a));
			else if (Eq(name, "BrakeLean")) k.brakeLean = GetDegrees(a);
			else if (Eq(name, "BrakeWidth")) k.brakeWidth = max(0.0f, GetFloat(a));
			else if (Eq(name, "MinStandOff")) k.minStandOff = max(0.3f, GetFloat(a));
			else if (Eq(name, "MaxAimShift")) k.maxAimShift = max(0.0f, GetFloat(a));
			else if (Eq(name, "ThrustMaxAimShift")) k.thrustMaxAimShift = max(0.0f, GetFloat(a));
			else if (Eq(name, "AimAngleDegrees")) k.aimAngle = GetDegrees(a);
			else if (Eq(name, "CentreOfMassHeight")) k.centreOfMassHeight = max(0.1f, GetFloat(a));
			else if (Eq(name, "SupportAhead")) k.supportAhead = max(0.01f, GetFloat(a));
			else ThrowUnknown(d, a);
		}
	}

	// (Exchange ...) of a weapons file: the AI's sequences of attacks, withdrawal and the wait by aggression
	void ParseExchange(const ISEXMLDirective& d, Combat::ExchangeSettings& x)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "MinAttacks")) x.minAttacks = clamp(GetInt(a), 1, 8);
			else if (Eq(name, "MaxAttacks")) x.maxAttacks = clamp(GetInt(a), 1, 8);
			else if (Eq(name, "Aggression")) x.aggression = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "CautiousWaitMin")) x.cautiousWaitMin = max(0.0f, GetFloat(a));
			else if (Eq(name, "CautiousWaitMax")) x.cautiousWaitMax = max(0.0f, GetFloat(a));
			else if (Eq(name, "BalancedWaitMin")) x.balancedWaitMin = max(0.0f, GetFloat(a));
			else if (Eq(name, "BalancedWaitMax")) x.balancedWaitMax = max(0.0f, GetFloat(a));
			else if (Eq(name, "AggressiveWaitMin")) x.aggressiveWaitMin = max(0.0f, GetFloat(a));
			else if (Eq(name, "AggressiveWaitMax")) x.aggressiveWaitMax = max(0.0f, GetFloat(a));
			else if (Eq(name, "WaitJitter")) x.waitJitter = clamp(GetFloat(a), 0.0f, 0.9f);
			else if (Eq(name, "TwoAttackChanceCalm")) x.twoAttackChanceCalm = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "TwoAttackChanceAggressive")) x.twoAttackChanceAggressive = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "WithdrawDistance")) x.withdrawDistance = max(0.0f, GetFloat(a));
			else if (Eq(name, "StandOffDistance")) x.standOffDistance = max(0.0f, GetFloat(a));
			else if (Eq(name, "GuardPacesMin")) x.guardPacesMin = clamp(GetFloat(a), 0.0f, 6.0f);
			else if (Eq(name, "GuardPacesMax")) x.guardPacesMax = clamp(GetFloat(a), 0.0f, 6.0f);
			else if (Eq(name, "OneHandedGuardMargin")) x.oneHandedGuardMargin = clamp(GetFloat(a), 0.0f, 2.0f);
			else if (Eq(name, "TwoHandedGuardMargin")) x.twoHandedGuardMargin = clamp(GetFloat(a), 0.0f, 2.0f);
			else if (Eq(name, "StaffGuardMargin")) x.staffGuardMargin = clamp(GetFloat(a), 0.0f, 2.0f);
			else if (Eq(name, "RagdollSportSeconds")) x.ragdollSportSeconds = clamp(GetFloat(a), 0.0f, 10.0f);
			else if (Eq(name, "SportWalkSpeed")) x.sportWalkSpeed = clamp(GetFloat(a), 0.2f, 3.0f);
			else if (Eq(name, "SportGestureSeconds")) x.sportGestureSeconds = clamp(GetFloat(a), 0.2f, 5.0f);
			else if (Eq(name, "WithdrawSpeed")) x.withdrawSpeed = max(0.05f, GetFloat(a));
			else if (Eq(name, "RelentlessAggression")) x.relentlessAggression = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "HeightTolerance")) x.heightTolerance = max(0.0f, GetFloat(a));
			else if (Eq(name, "Seed")) x.seed = (uint32)max(0, GetInt(a));
			else ThrowUnknown(d, a);
		}
	}

	// (Parry ...) of a weapons file: parries from an active guard, the forced guard of a parried attacker, and hits
	void ParseParry(const ISEXMLDirective& d, Combat::ParrySettings& p)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "TriggerRange")) p.triggerRange = max(0.0f, GetFloat(a));
			else if (Eq(name, "ContactRadius")) p.contactRadius = max(0.0f, GetFloat(a));
			else if (Eq(name, "ParrySeconds")) p.parrySeconds = max(0.01f, GetFloat(a));
			else if (Eq(name, "MissSeconds")) p.missSeconds = max(0.01f, GetFloat(a));
			else if (Eq(name, "BindSeconds")) p.bindSeconds = max(0.0f, GetFloat(a));
			else if (Eq(name, "ReturnSeconds")) p.returnSeconds = max(0.01f, GetFloat(a));
			else if (Eq(name, "MaxReach")) p.maxReach = max(0.0f, GetFloat(a));
			else if (Eq(name, "MeetAlong")) p.meetAlong = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "ParriedRecoverySeconds")) p.parriedRecoverySeconds = max(0.0f, GetFloat(a));
			else if (Eq(name, "GuardSettleDistance")) p.guardSettleDistance = max(0.001f, GetFloat(a));
			else ThrowUnknown(d, a);
		}
	}

	// (Gaze ...) of a weapons file: how often her eyes pick a spot of the dummy
	void ParseGazeSchedule(const ISEXMLDirective& d, Combat::GazeScheduleSettings& g)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Interval")) g.intervalSeconds = max(0.05f, GetFloat(a));
			else if (Eq(name, "Jitter")) g.jitterSeconds = max(0.0f, GetFloat(a));
			else if (Eq(name, "AttackBias")) g.attackBias = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "Seed")) g.seed = (uint32)max(0, GetInt(a));
			else ThrowUnknown(d, a);
		}
	}

	const cstr unarmedMoveNames[] = { "None", "StraightJab", "Uppercut", "LowKick", "RoundhouseKick", "HighKick" };

	void ParseSwing(const ISEXMLDirective& d, Animatrix::WeaponsSettings& ws)
	{
		if (ws.swingCount >= Animatrix::MAX_SWINGS)
		{
			ThrowSex(d.S(), "At most %d (Swing ...) directives", (int32)Animatrix::MAX_SWINGS);
		}

		Animatrix::SwingSettings sw;
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Name")) sw.name = GetString(a);
			else if (Eq(name, "Weapons")) sw.weapons = GetNameList(a);
			else if (Eq(name, "From")) sw.from = GetString(a);
			else if (Eq(name, "To")) sw.to = GetString(a);
			else if (Eq(name, "Approach")) sw.approach = GetFloat(a);
			else if (Eq(name, "Duration")) sw.duration = GetFloat(a);
			else if (Eq(name, "Recovery")) sw.recovery = GetFloat(a);
			else if (Eq(name, "Lunge")) sw.lunge = GetFloat(a);
			else if (Eq(name, "Slide")) sw.slide = GetFloat(a);
			else if (Eq(name, "Kind")) sw.kind = (Combat::EAttackKind)ParseNamed(a, attackKindNames, "attack kind");
			else if (Eq(name, "Targets")) sw.targets = GetSpotSet(a);
			else if (Eq(name, "Reach")) sw.reach = max(0.0f, GetFloat(a));
			else if (Eq(name, "UnarmedMove")) sw.unarmedMove = (Animatrix::EUnarmedMove)ParseNamed(a, unarmedMoveNames, "unarmed move");
			else if (Eq(name, "Frequency")) sw.frequency = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "ButtStrike")) sw.buttStrike = GetBool(a);
			else if (Eq(name, "MaxRange")) sw.maxRange = max(0.0f, GetFloat(a));
			else ThrowUnknown(d, a);
		}

		if (sw.name.length() == 0 || sw.weapons.length() == 0 || !(sw.duration > 0) || sw.approach < 0 || sw.recovery < 0)
		{
			ThrowSex(d.S(), "(Swing ...) needs a Name, (#List Weapons ...), a Duration above 0 and an Approach and Recovery not below 0");
		}

		CheckWeaponNames(d, ws, sw.weapons.c_str());

		if (sw.from.length() > 0 && Animatrix::FindGuard(ws, sw.from) < 0)
		{
			ThrowSex(d.S(), "(Swing %s ...) is From the unknown guard %s. Guards must come before the swings that use them", sw.name.c_str(), sw.from.c_str());
		}

		if (sw.to.length() > 0 && Animatrix::FindGuard(ws, sw.to) < 0)
		{
			ThrowSex(d.S(), "(Swing %s ...) is To the unknown guard %s. Guards must come before the swings that use them", sw.name.c_str(), sw.to.c_str());
		}

		for (size_t i = 0; i < d.NumberOfChildren(); i++)
		{
			ParseSwingKey(d.GetChild(i), sw);
		}

		if (sw.keyCount > 0 && sw.keys[sw.keyCount - 1].time > sw.duration)
		{
			ThrowSex(d.S(), "(Swing %s ...) has a key after its Duration", sw.name.c_str());
		}

		ws.swings[ws.swingCount++] = sw;
	}

	void BuildDollGaze(const Animatrix::DollSettings& doll, ISEXMLBuilder& b)
	{
		auto& g = doll.gaze;
		if (!g.isDefined) return;
		b.AddDirective("Gaze");
		if (g.eyesOf.length() > 0) b.AddStringLiteral("EyesOf", g.eyesOf.c_str());
		if (g.eyes.length() > 0) b.AddStringLiteral("Eyes", g.eyes.c_str());
		if (g.headChain.length() > 0) b.AddStringLiteral("HeadChain", g.headChain.c_str());
		AppendNumber(b, "MaxEyeYaw", g.maxEyeYaw.degrees);
		AppendNumber(b, "MaxEyePitch", g.maxEyePitch.degrees);
		AppendNumber(b, "SaccadeRate", g.saccadeRate);
		AppendNumber(b, "HeadThreshold", g.headThreshold.degrees);
		AppendNumber(b, "HeadShare", g.headShare);
		AppendNumber(b, "HeadYawLimit", g.headYawLimit.degrees);
		AppendNumber(b, "HeadPitchUpLimit", g.headPitchUpLimit.degrees);
		AppendNumber(b, "HeadPitchDownLimit", g.headPitchDownLimit.degrees);
		AppendNumber(b, "HeadTurnRate", g.headTurnRate);
		b.CloseDirective();
	}

	void BuildWeaponRig(const Animatrix::DollSettings& doll, ISEXMLBuilder& b)
	{
		auto& rig = doll.weaponRig;
		for (int32 i = 0; i < 2; i++)
		{
			auto& h = rig.hands[i];
			if (!h.isDefined) continue;
			b.AddDirective("WeaponHand");
			b.AddAtomicAttribute("Side", handNames[i]);
			if (h.clavicle.length() > 0) b.AddStringLiteral("Clavicle", h.clavicle.c_str());
			if (h.fingers.length() > 0) b.AddStringLiteral("Fingers", h.fingers.c_str());
			if (h.thumb.length() > 0) b.AddStringLiteral("Thumb", h.thumb.c_str());
			b.AddVec3("PalmCentre", h.palmCentre.x, h.palmCentre.y, h.palmCentre.z);
			b.AddVec3("PalmNormal", h.palmNormal.x, h.palmNormal.y, h.palmNormal.z);
			AppendNumber(b, "PalmDepth", h.palmDepth);
			AppendNumber(b, "GripDiagonal", h.gripDiagonal.degrees);
			AppendNumber(b, "GripInset", h.gripInset);
			AppendNumber(b, "FingerRadius", h.fingerRadius);
			AppendNumber(b, "TipLength", h.tipLength);
			b.AddVec3("FingerFlex", h.fingerFlex[0].degrees, h.fingerFlex[1].degrees, h.fingerFlex[2].degrees);
			b.AddVec3("ThumbFlex", h.thumbFlex[0].degrees, h.thumbFlex[1].degrees, h.thumbFlex[2].degrees);
			AppendNumber(b, "ThumbOpposition", h.thumbOpposition.degrees);
			b.AddVec3("Rest", h.rest.x, h.rest.y, h.rest.z);
			b.CloseDirective();
		}

		for (int32 i = 0; i < rig.capsuleCount; i++)
		{
			auto& c = rig.capsules[i];
			b.AddDirective("BodyCapsule");
			b.AddStringLiteral("Name", c.name.c_str());
			b.AddAtomicAttribute("Part", bodyPartNames[(int32)c.part]);
			b.AddStringLiteral("From", c.from.c_str());
			b.AddStringLiteral("To", c.to.c_str());
			b.AddVec3("FromOffset", c.fromOffset.x, c.fromOffset.y, c.fromOffset.z);
			b.AddVec3("ToOffset", c.toOffset.x, c.toOffset.y, c.toOffset.z);
			AppendNumber(b, "Radius", c.radius);
			b.CloseDirective();
		}
	}

}

namespace Rococo::Animatrix
{
	cstr CameraModeName(ECameraMode mode)
	{
		int32 i = (int32)mode;
		return (i >= 0 && i < 4) ? cameraModeNames[i] : "Side";
	}

	int32 WalkParameterCount()
	{
		return WALK_PARAMETER_COUNT;
	}

	cstr WalkParameterName(int32 index)
	{
		if (index < 0 || index >= WALK_PARAMETER_COUNT) Throw(0, "%s: index %d out of range", __FUNCTION__, index);
		return walkParameters[index].name;
	}

	bool IsWalkParameterFlag(int32 index)
	{
		if (index < 0 || index >= WALK_PARAMETER_COUNT) Throw(0, "%s: index %d out of range", __FUNCTION__, index);
		return walkParameters[index].kind == EWalkKind::Flag;
	}

	float GetWalkParameter(const WalkSettings& walk, int32 index)
	{
		if (index < 0 || index >= WALK_PARAMETER_COUNT) Throw(0, "%s: index %d out of range", __FUNCTION__, index);
		return ReadSettings(walk, walkParameters[index]);
	}

	void SetWalkParameter(WalkSettings& walk, int32 index, float value)
	{
		if (index < 0 || index >= WALK_PARAMETER_COUNT) Throw(0, "%s: index %d out of range", __FUNCTION__, index);
		WriteSettings(walk, walkParameters[index], value);
	}

	const WalkTuningSpec& GetWalkTuning(EWalkTuning tuning)
	{
		int32 i = (int32)tuning;
		if (i < 0 || i >= (int32)EWalkTuning::Count) Throw(0, "%s: tuning %d out of range", __FUNCTION__, i);
		return walkTunings[i];
	}

	struct SettingText
	{
		cstr label;
		cstr hint;
	};

	// The sliders above the tabs, in the order of EAnimatrixSetting
	const SettingText settingTexts[] =
	{
		{ "Time scale", "How fast the simulation plays. Lower it for slow motion, to study a single step; raise it above 1 to play faster than real time." },
		{ "Speed", "How fast she is asked to travel along the track, in metres a second. Raise it to take her from a stroll to a run; at 0 she stops and settles her feet." },
		{ "Transparency", "How see through her body is. Raise it to fade her skin away and show the bones inside; at 0 she is solid." },
		{ "Swing speed", "How fast her swings play in the Weapons mode. Lower it to study a cut in slow motion; 1 is the timing of the weapons file." },
		{ "Dummy distance", "How far the attack dummy stands from where she starts, in metres, or in the Opponent mode how far apart the two fighters start. Close, she strikes where she stands or steps in; far, she lunges or charges and brakes first." },
		{ "Aggression", "How aggressive the AI is in the Weapons mode, 0 to 1. Cautious, she waits several seconds between attack sequences; aggressive, she presses again almost at once, and more often follows up with a second attack." },
		{ "Wind speed", "How hard the wind blows on the cloth in the Cloth mode, in metres a second. A breeze lifts it from the beam; a gale streams it out and makes it flutter." },
		{ "Wind direction", "The way the wind blows in the Cloth mode, in degrees anticlockwise from +x seen from above. Turn it to 180 to blow the cloth back over the beam and wrap it round." },
		{ "Gustiness", "How squally the wind is in the Cloth mode, 0 to 1. At 0 it blows steadily; towards 1 it rises, falls and veers over seconds, with turbulence that ripples the cloth." },
		{ "Stiffness", "How stiffly the cloth folds, 0 to 1. Low, it hangs in soft folds like silk; high, it bends in broad curves like canvas. It never stretches either way." },
		{ "Damping", "How quickly the cloth loses its motion, per second, besides the drag of the air. Raise it to calm a cloth that flaps too much; 0 leaves only the air." },
		{ "Narrowness", "How fitted or loose the bodice is around the torso, waist and hips. Positive narrows the fit; negative loosens it." },
		{ "Shirt length", "How far the hem extends below the waist, in metres. Negative crops the shirt above the waist; positive lengthens it over the hips." },
		{ "Sleeve length", "How far the sleeves reach down the arm: 0.20 is a short cap sleeve, 0.60 a T-shirt, 1.00 the elbow, and up to 1.95 a full wrist-length sleeve." },
		{ "Upper arm", "Taper of the sleeve around the bicep and elbow. Positive tightens the upper sleeve; negative widens it." },
		{ "Wrist taper", "Taper of the sleeve cuff at the wrist or sleeve end. Positive cinches the cuff snug; negative flares it wider." },
		{ "Cuff height", "Height of the turned cuff band at the end of each sleeve, in metres. 0 for no cuffs. The cuff hem turns in onto the arm." },
	{ "Sole height", "The thickness of the shoe soles, in metres. Wearing soles raises her by this, so the bottoms of the soles rest on the floor." },
	{ "Toe rise", "The toe spring: how far the front of the soles curves up towards the toe, as flat soled shoes do, in metres." },
	{ "Heel elevation", "How far the heel of each sole is raised above the forefoot, in metres. The soles stay rigid." },
	{ "Collar height", "How far the collar entrance of the shoe rises above the sole top, in metres. The foot is hidden below the entrance of a shoe or an open-toe shoe." },
	{ "Shirt gloss", "The gloss of the shirt material, 0 matte to 1 mirror." },
	{ "Trouser gloss", "The gloss of the trouser material, 0 matte to 1 mirror." },
	{ "Sole gloss", "The gloss of the sole and its sides, 0 matte to 1 mirror." },
	{ "Upper gloss", "The gloss of the top of the shoe upper, 0 matte to 1 mirror. Its sides stay more matte, in proportion." },
	{ "Cloth gloss", "The gloss of the hanging cloth of the Cloth mode, 0 matte to 1 mirror." },
	{ "Boot height", "How far the top of the boot shaft rises above the sole top, in metres, from the ankle up to half way up the leg. Used by the Boot upper." },
	{ "Toe cap arch", "The extra lift of the toe cap of a closed shoe or boot, in metres, as on a Dutch clog. Positive raises a rounded toe, negative lowers and flattens it." },
	{ "Heel slope", "Foot slope angle of a Heeled-Shoe from the heel down to the ball of the foot, 5 to 45 degrees." },
	{ "Foot bend", "Bends both feet relative to the lower legs at the ankles, in degrees. Positive lifts the toes (dorsiflexion), negative points them down (plantarflexion), 0 is unbent." },
	{ "Toe cap depth", "Outward extrusion thickness of the Wellington front toe cap, from 1.0 to 3.0 mm, bordered by boned seams." },
	{ "Sheerness", "How much skin colour shows through the tights facing the camera (0% opaque to 100% sheer). At grazing angles the tights colour dominates." },
	{ "Tights gloss", "Nylon/microfiber surface gloss of the tights, 0 matte to 1 mirror." },
	{ "Band height", "Height of the opaque elastic waistband at the top of the tights, in millimetres (10 to 60 mm)." },
	{ "Band depth", "Outward extrusion thickness of the elastic waistband, in millimetres (0.5 to 5.0 mm), bordered by boned seams." },
	{ "Sheerness", "How much skin colour shows through the bodywear facing the camera (0% opaque to 100% sheer). At grazing angles the bodywear colour dominates." },
	{ "Bodywear gloss", "Surface gloss of the bodywear fabric, 0 matte to 1 mirror." },
	{ "V cut angle", "Upward angle of the front V-cut leg opening from the groin toward the hip (30 to 60 degrees)." },
	{ "Brief height", "Top edge height of the briefs as a percentage of the crotch-to-waist span (45% low hip, 62% under hip, 100% waist, 115% just above waist)." },
	{ "Back curve", "Downward U-curve depth at the back of the V cut swimsuit (0% level across back, 25% gentle dip, 100% deep low-back scoop)." },
	{ "Cup radius", "Arc radius of each upper cup edge on the V cut swimsuit in metres (0.10 m tight sweetheart curve to 0.35 m gentler curve)." },
	{ "Mesh sheer", "Sheerness of the swimsuit turtle-neck mesh top facing the camera (0% opaque to 100% sheer; fabric colour dominates at grazing angles)." },
	{ "Extrusion", "Outward offset of the leotard and V cut briefs, from 0 to 3 mm, with an inward rim along the cut edges." },
	{ "Collar sheer", "Sheerness of the swimsuit turtleneck collar facing the camera (0% opaque to 100% sheer; collar colour dominates at grazing angles)." },
	{ "Collar height", "Vertical height of the upright swimsuit turtleneck collar band on the neck, from 10 to 30 mm." },
	{ "Nip above", "Distance above the waist line where the smooth waist nip blend begins, in metres (0.02 to 0.30 m)." },
	{ "Nip below", "Distance below the waist line where the smooth waist nip blend begins, in metres (0.02 to 0.30 m)." },
	{ "Upper leg", "Lengthens both upper legs along hip-to-knee by 0% to 50%, lifting the pelvis so feet stay on the floor." },
	{ "Lower leg", "Lengthens both lower legs along knee-to-ankle by 0% to 50%, lifting the pelvis so feet stay on the floor." },
	{ "Bulk", "Multiplies body girth in width and depth by 0.75 to 2.0, blending across the neck so the head keeps its size." },
	{ "Torso length", "Lengthens the torso above the pelvis, and the arms along their bones, by 0.75 to 1.25. The legs and the head keep their length, and the feet stay planted." },
	{ "Arm size", "Scales arm width perpendicular to the arm bones (not length) by 0.75 to 3.0, and scales the lower-to-upper shoulder band vertically upward by the same ratio." },
	{ "Scale", "Uniform scale of the headwear about the head centre." },
	{ "Clearance", "Radial clearance between the head and the inner surface of the headwear." },
	{ "Height", "Vertical offset of the headwear on the head." },
	{ "Tilt", "Forward or backward pitch of the headwear on the head, in degrees." },
	{ "Plate depth", "Wall thickness of the headwear shell or helm plate." },
	{ "Crown height", "Height of the bowler or top hat crown above the brim." },
	{ "Brim width", "Width of the bowler or top hat brim around the crown." },
	{ "Brim curl", "Upward curl of the hat brim edges." },
	{ "Crown flare", "Outward flare of the top hat crown from base to top." },
	{ "Rings", "Number of stacked elliptical steel rings forming the helm." },
	{ "Eye slot", "Vertical height of the armet eye slot." },
	{ "Slot arc", "Half-angle width of the armet eye slot across the front of the visor." },
	{ "Visor beak", "Forward projection of the armet visor keel." },
	{ "Crown point", "Ogival peak height of the bascinet skull." },
	{ "Nasal length", "Length of the bascinet metal nose-guard strip." },
	{ "Nasal width", "Width of the bascinet metal nose-guard strip." },
	{ "Nasal depth", "Forward projection of the bascinet nasal strip in front of the nose." },
	{ "Brim depth", "Forward depth of the Victorian bonnet brim." },
	{ "Brim flare", "Outward flare or spoon crest height of the Victorian bonnet brim." },
	{ "Crown height", "Depth and height of the Victorian bonnet crown." },
	{ "Ribbon tie", "Length of the hanging Victorian bonnet chin ribbons." },
	{ "Gloss", "Surface gloss of the hat or bonnet." },
	{ "Clearance", "Outward clearance of the cuirass breastplate and backplate from the torso." },
	{ "Plate depth", "Thickness of the cuirass steel plate." },
	{ "Waist hem", "Lower edge of the cuirass from pelvis to shoulder." },
	{ "Neckline", "Upper neckline edge of the cuirass from pelvis to shoulder." },
	{ "Strap width", "Width of the cuirass shoulder straps." },
	{ "Strap depth", "Thickness of the cuirass shoulder straps." },
	{ "Rings", "Number of stacked elliptical steel rings per leg armour piece." },
	{ "Clearance", "Radial clearance of the leg armour rings around the thigh and shin." },
	{ "Plate depth", "Wall thickness of the leg armour plates and poleyn." },
	{ "Poleyn dome", "Extra radial dome size of the spherical-hull kneecaps." },
	{ "Rings", "Number of stacked elliptical steel rings per arm armour piece." },
	{ "Clearance", "Radial clearance of the arm armour rings around the upper arm and forearm." },
	{ "Plate depth", "Wall thickness of the arm armour plates and couter." },
	{ "Couter dome", "Extra radial dome size of the spherical-hull elbow cops." },
	{ "Clearance", "Outward clearance of the dorsal gauntlet plate from the back of the hand." },
	{ "Plate depth", "Thickness of the dorsal gauntlet plate." },
	{ "Strap width", "Width of the underside finger straps." },
	{ "Strap depth", "Thickness of the underside finger straps." },
	{ "Metal gloss", "Specular gloss of the steel armour plates and helms." },
	{ "Lame count", "Number of overlapping articulated steel lames along the sabaton foot." },
	{ "Lame depth", "Step-out thickness of each overlapping sabaton lame plate." },
	{ "Cuff height", "Height of the sabaton ankle cuff rising to meet the greaves." },
	{ "Toe point", "Forward extension of the forged knight's sabaton toe cap." },
	{ "Shield scale", "Overall size scale of the held shield." },
	{ "Shield depth", "Plate thickness of the shield body." },
	{ "Curvature", "Convex dome curvature across the shield face." },
	{ "Boss size", "Radius of the raised central metal umbo boss." },
	{ "Face gloss", "Specular gloss of the heraldic shield face." },
	{ "Mail size", "Outer diameter of a chainmail ring, or width of a scale, of the mail suit." },
	{ "Mail density", "Ring or scale packing density. Higher values pack centres closer without changing ring size." },
	{ "Time scale", "Slows combat time on the Weapons stage from 0.00 (paused) to 1.00 (normal speed) in 0.01 steps. Below 0.20, speech bubbles appear above each fighter when their AI intention changes." },
	{ "Fighter 1 AI dt", "Minimum simulation time between AI intention changes for Fighter 1 (30 to 300 ms). Scales with combat time scale so slow motion does not make the AI react faster." },
	{ "Fighter 2 AI dt", "Minimum simulation time between AI intention changes for Fighter 2 (30 to 300 ms). Scales with combat time scale so slow motion does not make the AI react faster." },
	{ "Pitch", "Flexion / extension rotation of the selected bone in degrees, clamped to the bone's anatomical constraints." },
	{ "Yaw", "Twist / turn rotation of the selected bone in degrees, clamped to the bone's anatomical constraints." },
	{ "Roll", "Sideways tilt / abduction rotation of the selected bone in degrees, clamped to the bone's anatomical constraints." },
	{ "Variation range", "Pose variation in Combat mode: the largest random turn, 1 to 4 degrees, given to each limb segment of the arms, legs, spine and head, never the pelvis." },
	{ "Variation period", "Pose variation in Combat mode: the time, 100 to 400 ms, taken to blend smoothly from the current random orientation to the next one. In guard the next one is chosen when the blend ends." },
	{ "Hit ragdoll", "Combat mode: how long the struck fighter enters ragdoll after a hit before returning to guard (0 to 2000 ms)." },
	{ "Guard reflex", "Reaction time from an active guard before the AI plans a physics-based parry or evade (0 to 250 ms, default 33 ms)." },
	{ "Strands", "Number of 1-pixel-wide hair strands drawn across the 256 x 2048 hair card strip (20 to 256)." },
	{ "Length", "Every strand ends in the second half of the strip. Lower values put more tips near the middle; at 1.00 the tips are spread evenly over the second half (0.10 to 1.00)." },
	{ "Tangle chance", "Likelihood that a hair strand wanders laterally as it descends from root to tip (0 to 1)." },
	{ "Tangle amount", "Amplitude of lateral path variation for tangled hair strands (0 straight to 1 wide waves)." },
	{ "Seed", "Random seed controlling strand positions, lengths and tangles (1 to 999)." },
	{ "Card length", "Length of the active hair card from 0.5 inch (1.27 cm) to shoulder length (45 cm). Also adjusted with Up and Down arrow keys." },
	{ "Tip width", "Width at the bottom tip of the active hair card (1 to 18 cm). Also adjusted with Left and Right arrow keys." },
	{ "Cards / layer", "Number of hair cards distributed along the selected side of the parting in each layer (1 to 24)." },
	{ "Layers", "Number of stacked layers of hair cards stepping away from the parting on the selected side (1 to 6)." },
	{ "Layer space", "Distance along the scalp between successive layers of cards on the left side of the selected parting (0.2 to 3.0 cm)." },
	{ "Fan angle", "Angular spread of card departure directions from one end of the parting to the other (0 to 90 degrees)." },
	{ "Part length", "Length of hair cards generated on the selected side of the parting (1.3 to 45 cm)." },
	{ "Part width", "Tip width of hair cards generated on the selected side of the parting (1 to 18 cm)." },
	{ "Part wave", "Lateral waviness level (1 straight to 9 widest wave) for cards on the left side of the selected parting." },
	{ "Part curl", "End curl level (1 straight to 9 strongest curl) for cards on the left side of the selected parting." },
	{ "Cards / layer", "Number of hair cards distributed along the right side of the parting in each layer (1 to 24)." },
	{ "Layers", "Number of stacked layers of hair cards stepping away from the parting on the right side (1 to 6)." },
	{ "Layer space", "Distance along the scalp between successive layers of cards on the right side of the parting (0.2 to 3.0 cm)." },
	{ "Fan angle", "Angular spread of card departure directions from one end of the parting to the other on the right side (0 to 90 degrees)." },
	{ "Part length", "Length of hair cards generated on the right side of the parting (1.3 to 45 cm)." },
	{ "Part width", "Tip width of hair cards generated on the right side of the parting (1 to 18 cm)." },
	{ "Part wave", "Lateral waviness level (1 straight to 9 widest wave) for cards on the right side of the selected parting." },
	{ "Part curl", "End curl level (1 straight to 9 strongest curl) for cards on the right side of the selected parting." },
	{ "Gather", "With a flow spline on the left side, 0% keeps cards parallel to the guide and 100% gathers them onto the guide end point." },
	{ "Gather", "With a flow spline on the right side, 0% keeps cards parallel to the guide and 100% gathers them onto the guide end point." },
	{ "Rings", "Number of rings stacked from the scalp to the top of the selected bun, each a tube bent round a circle (1 to 8)." },
	{ "Tube radius", "Radius of the tube of each ring of the selected bun (0.4 to 5.0 cm)." },
	{ "Braid pitch", "Length along the braided bundle of one braid period on the selected bun (0.8 to 8.0 cm). Shorter is a tighter braid." },
	{ "Ring radius", "Radius of the bottom ring of the selected bun, to the centre of its tube (1.0 to 12.0 cm). Upper rings narrow towards the top." },
	{ "Height", "Height of the selected bun from the scalp to its top (1.0 to 15.0 cm)." },
	{ "Twist", "Rotation of the selected bun and its braid pattern around the scalp normal, and the direction of its lean (-180 to 180 degrees)." },
	{ "Reserved", "Reserved setting slot, not shown." },
	{ "Log buffer", "Size of the rolling combat log ring buffer in megabytes (16 MB default, up to 1024 MB). Locked while recording." },
	{ "Frame", "Scrub directly to a recorded combat frame in Analysis mode." },
	{ "Speed", "Slow-motion playback speed in Analysis mode (0.05x to 2.00x). Interpolates between recorded frames while playing." },
	{ "Loop start", "First frame of the Analysis playback loop and Save loop export range (inclusive)." },
	{ "Loop end", "Last frame of the Analysis playback loop and Save loop export range (inclusive)." },
	{ "Head size", "Scales the head and neck uniformly about the base of the neck by 0% to +20%, blended from the neck/torso join. The face, eyes, hair and headgear follow, and the model grows taller." },
	{ "Leg size", "Scales the bulk of the thighs and calves about each leg bone by -20% to +50%, without changing leg length. It blends into the pelvis and tapers to the ankle, so the feet keep their size." },
	{ "Tilt", "Lean of the selected bun axis away from the scalp normal, towards the twist direction (-60 to 60 degrees)." },
	{ "Depth", "Relief of the braid on the selected bun: normals, crevice darkening and the outline of the rings (0 is a smooth tube, up to 2, default 1)." },
	{ "Length", "Length of the braided ponytail along its centre line (5 to 80 cm, default 35 cm). Used when Shape is Braided ponytail." },
	{ "Root radius", "Radius of the braided ponytail at the scalp (0.5 to 5 cm, default 2.0 cm). Used when Shape is Braided ponytail." },
	{ "Tip radius", "Radius of the braided ponytail at the tip (0.2 to 4 cm, default 0.8 cm). Used when Shape is Braided ponytail." },
	{ "Curve", "How sharply the ponytail turns from the scalp normal to hanging down (0 to 1, default 0.6). Used when Shape is Braided ponytail." },
	{ "Max particles", "The most sparks, blood drops and cut points live at once, 1024 to 65536. The newest replace the oldest. Not saved: the weapons file gives it again when it reloads." },
	{ "Spark life", "The longest a spark lives, 0.2 to 0.6 seconds." },
	{ "Spark count", "Sparks at a steel on steel contact of SparkFullImpulse or more, 1 to 64." },
	{ "Spark size", "The radius of a spark sprite, in metres." },
	{ "Spark bright", "Multiplies the spark colour, 0 to 2. 1 is the colour in the weapons file." },
	{ "Spark speed", "The fastest a spark leaves the contact, in metres a second." },
	{ "Blood life", "The longest a blood drop flies before it dies, in seconds." },
	{ "Blood count", "Drops where an edged weapon hits flesh, 1 to 64." },
	{ "Blood size", "The radius of a blood drop sprite, in metres." },
	{ "Blood bright", "Multiplies the blood colour, and the opacity of blood and cut points, 0 to 2. 1 is as given." },
	{ "Cut life", "How long the points of a cut stay on her, in seconds." },
	{ "Cut size", "The radius of a cut point sprite, in metres." },
	{ "Cut spacing", "Metres between the points of a cut line." },
	{ "Drip interval", "Mean seconds between drips from one cut point. 0 stops drips." },
	{ "T shape", "Broadens the shoulders, upper chest, back and sides by 0% to +25% sideways, for a T or V shaped body. The widening is none at the waist and grows smoothly up to the shoulders, then fades out to the base of the neck. The waist and everything below it, and the neck and head, stay as they are, and the arms move out with the shoulders without getting thicker." },
	{ "Strands", "Number of interwoven vertical tubes in the Braid Editor (2 to 8, default 3)." },
	{ "Crossing pitch", "Vertical distance for one full interweave crossing cycle (2 to 25 cm, default 8 cm). Smaller values weave more tightly along the length." },
	{ "Lateral spread", "Horizontal half-width of the interweave around the vertical axis (0.5 to 8 cm, default 1.0 cm)." },
	{ "Tube radius", "Wide half-axis of each plait strand at the bottom, or the radius of a rope strand (0.3 to 3.5 cm, default 0.55 cm)." },
	{ "Taper", "How much each tube narrows from base to tip (0 is constant thickness, 0.95 tapers to a fine point, default 0.35)." },
	{ "Tightness", "For plait patterns, sets the strand cross-section ratio from 1:1 (round) to 1.6:1 (default 0.35 gives 1.21:1). For Rope twist, flattens the helix and the tube cross-section (0 to 1, default 0.35)." },
	{ "Total length", "Total vertical height of the interwoven tubes rising from the base (10 to 120 cm, default 50 cm)." },
	{ "Length segs", "Number of vertical segments sampled along each tube centreline (16 to 240, default 96)." },
	{ "Radial segs", "Number of sides around each tube circumference (6 to 24, default 12)." },
	{ "Boning stiff", "Stiffness of the 1 cm boning band and along-seam bone chords during cloth settle (0 off to 1 stiff)." },
	{ "Seam depth", "Depth of the valley-and-puff seam relief along active shirt boning seams (0 flat to 6 mm)." },
	{ "Fibres", "Fibres per braid bundle in the Braid Editor fibre view (50 to 5000, default 1000)." },
	{ "Strays", "How strongly a few braid fibres drift or lift away from the bundle (0 none to 1 full, default 0.35)." },
	{ "Clumps", "Clumps per braid bundle in the fibre view (10 to 20, default 14)." },
	{ "Clump tightness", "How strongly braid fibres are pulled toward their clump centre (0 none to 1 full, default 0.6)." },
	{ "Flatness", "How flat a plait is from front to back, for the plait patterns (0 keeps the earlier depth swing of half the sideways swing, 1 is nearly flat, default 0.65)." },
	{ "Bodysuit sheer", "How sheer the leotard mesh bodysuit is (0 opaque to 100% sheer). Sheer fabric shows plain skin, never the underwear painted on the body texture." },
	{ "Bodysuit gloss", "Gloss of the leotard mesh bodysuit fabric (0 matte to 1 glossy, default 0.16)." },
	{ "Bodysuit thickness", "Outward thickness of the mesh bodysuit (0 to 5 mm, default 0). At 0 the bodysuit matches and replaces the body triangles exactly." },
	{ "Button size", "Diameter of the garment buttons (4 to 30 mm, default 11)." },
	{ "Button spacing", "Centre spacing of neighbouring garment buttons (6 to 80 mm, default 28)." },
	{ "Button shadow", "Soft contact shadow on the fabric around each button (0% off to 100%, default 35%). Direct light is darkened much less than ambient light." },
	{ "Zip length", "Target length of the concealed centre-back leotard zipper from the top of the collar downwards (60 to 450 mm, default 260)." },
	{ "Pull position", "Position of the zipper pull along the centre-back closure (0% at the top to 100% at the bottom, default 0%)." },
	{ "Zip tooth size", "Pitch of the interlocking metal zipper teeth shown in the narrow concealed slit (2.0 to 8.0 mm, default 4.0)." },
	};

	static_assert(sizeof(settingTexts) / sizeof(settingTexts[0]) == (size_t)EAnimatrixSetting::Count, "Every EAnimatrixSetting needs a label and a hint in settingTexts, in the order of the enum");

	cstr GetSettingLabel(EAnimatrixSetting setting)
	{
		int32 i = (int32)setting;
		if (i < 0 || i >= (int32)EAnimatrixSetting::Count) Throw(0, "%s: setting %d out of range", __FUNCTION__, i);
		return settingTexts[i].label;
	}

	cstr DummyModeName(ESparringMode mode)
	{
		int32 i = (int32)mode;
		return i >= 0 && i < (int32)ESparringMode::Count ? dummyModeNames[i] : "?";
	}

	cstr GetSettingHint(EAnimatrixSetting setting)
	{
		int32 i = (int32)setting;
		if (i < 0 || i >= (int32)EAnimatrixSetting::Count) Throw(0, "%s: setting %d out of range", __FUNCTION__, i);
		return settingTexts[i].hint;
	}

	int32 WalkTuningParameterIndex(EWalkTuning tuning)
	{
		auto& spec = GetWalkTuning(tuning);
		int32 index = FindWalkParameterIndex(spec.parameter);
		if (index < 0) Throw(0, "%s: the slider %s names %s, which is not a walk parameter", __FUNCTION__, spec.label, spec.parameter);
		return index;
	}

	float GetWalkTuningValue(const WalkSettings& walk, EWalkTuning tuning)
	{
		return GetWalkParameter(walk, WalkTuningParameterIndex(tuning));
	}

	void SetWalkTuningValue(WalkSettings& walk, EWalkTuning tuning, float value)
	{
		auto& spec = GetWalkTuning(tuning);
		float clamped = (value == value) ? clamp(value, spec.minValue, spec.maxValue) : spec.minValue;
		SetWalkParameter(walk, WalkTuningParameterIndex(tuning), clamped);

		// IDollWalker.SetSettings: 2 runFlightSeconds < runStepSeconds - 0.05, so a foot is on the ground between flights. The flight gives way, whichever of the two moved
		float mostFlight = 0.5f * (walk.runStepSeconds - 0.05f) - 0.001f;
		if (walk.runFlightSeconds > mostFlight)
		{
			walk.runFlightSeconds = max(0.0f, mostFlight);
		}
	}

	bool HasBoneGroup(uint32 boneGroups, EBoneGroup group)
	{
		return (boneGroups & (uint32)group) != 0;
	}

	cstr FindWalkDifference(const WalkSettings& a, const WalkSettings& b)
	{
		for (auto& p : walkParameters)
		{
			if (ReadSettings(a, p) != ReadSettings(b, p))
			{
				return p.name;
			}
		}
		return nullptr;
	}

	void ToWalkConfig(const WalkSettings& walk, WalkConfig& config)
	{
		uint8* base = reinterpret_cast<uint8*>(&config);
		for (auto& p : walkParameters)
		{
			float value = ReadSettings(walk, p);
			switch (p.kind)
			{
			case EWalkKind::Angle:
				reinterpret_cast<Degrees*>(base + p.configOffset)->degrees = value;
				break;
			case EWalkKind::Flag:
				*reinterpret_cast<boolean32*>(base + p.configOffset) = value != 0 ? 1 : 0;
				break;
			default:
				*reinterpret_cast<float*>(base + p.configOffset) = value;
				break;
			}
		}
	}

	void FromWalkConfig(const WalkConfig& config, WalkSettings& walk)
	{
		const uint8* base = reinterpret_cast<const uint8*>(&config);
		for (auto& p : walkParameters)
		{
			float value;
			switch (p.kind)
			{
			case EWalkKind::Angle:
				value = reinterpret_cast<const Degrees*>(base + p.configOffset)->degrees;
				break;
			case EWalkKind::Flag:
				value = *reinterpret_cast<const boolean32*>(base + p.configOffset) != 0 ? 1.0f : 0.0f;
				break;
			default:
				value = *reinterpret_cast<const float*>(base + p.configOffset);
				break;
			}
			WriteSettings(walk, p, value);
		}
	}

	void ParseConfig(cstr name, cstr sexmlText, AnimatrixConfig& config)
	{
		config = AnimatrixConfig();

		OS::ParseSXMLFromString(name, sexmlText, [&config](const ISEXMLDirectiveList& items)
			{
				bool hasDoll = false;
				for (size_t i = 0; i < items.NumberOfDirectives(); i++)
				{
					auto& d = items[i];
					cstr fqName = d.FQName();
					if (Eq(fqName, "Animatrix")) ParseAnimatrix(d, config);
					else if (Eq(fqName, "Doll")) { ParseDoll(d, config.doll); hasDoll = true; }
					else if (Eq(fqName, "Section")) ParseSection(d, config.doll);
					else if (Eq(fqName, "SkinFold")) ParseSkinFold(d, config.doll);
					else if (Eq(fqName, "FaceNode")) ParseFaceNode(d, config.doll);
					else if (Eq(fqName, "WeaponHand")) ParseWeaponHand(d, config.doll);
					else if (Eq(fqName, "BodyCapsule")) ParseBodyCapsule(d, config.doll);
					else if (Eq(fqName, "Gaze")) ParseDollGaze(d, config.doll);
					else if (Eq(fqName, "TargetSpot")) ParseTargetSpot(d, config.doll);
					else if (Eq(fqName, "Stage")) ParseStage(d, config.stage);
					else if (Eq(fqName, "Step")) ParseStep(d, config.stage);
					else if (Eq(fqName, "Playback")) ParsePlayback(d, config.playback);
					else if (Eq(fqName, "Display")) ParseDisplay(d, config.display);
					else if (Eq(fqName, "Lighting")) ParseLighting(d, config.lighting);
					else if (Eq(fqName, "Walk")) ParseWalk(d, config.walk);
					else if (Eq(fqName, "Clothing")) ParseClothing(d, config.clothing);
					else if (Eq(fqName, "CombatHairstyles"))
					{
						for (size_t k = 0; k < d.NumberOfAttributes(); k++)
						{
							auto& a = d.GetAttributeByIndex(k);
							if (Eq(a.Name(), "Main")) config.mainHairstyle = GetString(a);
							else if (Eq(a.Name(), "Opponent")) config.opponentHairstyle = GetString(a);
							else ThrowUnknown(d, a);
						}
					}
					else ThrowSex(d.S(), "Unknown directive (%s ...). Known: Animatrix, Doll, Section, SkinFold, FaceNode, WeaponHand, BodyCapsule, Gaze, TargetSpot, Stage, Step, Playback, Display, Lighting, Walk, Clothing, CombatHairstyles", fqName);
				}

				bool isDollFile = config.dollFile.length() > 0;
				if (!hasDoll && !isDollFile)
				{
					ThrowSex(items.S(), "The file has no (Doll ...) directive and no (Animatrix (DollFile \"<ping path>\"))");
				}

				if (isDollFile && (hasDoll || config.doll.sectionCount > 0 || config.doll.skinFoldCount > 0))
				{
					ThrowSex(items.S(), "The doll is given by both (DollFile \"%s\") and inline (Doll ...), (Section ...) or (SkinFold ...) directives. Use one or the other", config.dollFile.c_str());
				}

				if (!isDollFile)
				{
					RequireDoll(items, config.doll);
				}
			});
	}

	void ParseDollFile(cstr name, cstr sexmlText, DollSettings& doll)
	{
		doll = DollSettings();

		OS::ParseSXMLFromString(name, sexmlText, [&doll](const ISEXMLDirectiveList& items)
			{
				bool hasDoll = false;
				for (size_t i = 0; i < items.NumberOfDirectives(); i++)
				{
					auto& d = items[i];
					cstr fqName = d.FQName();
					if (Eq(fqName, "Doll")) { ParseDoll(d, doll); hasDoll = true; }
					else if (Eq(fqName, "Section")) ParseSection(d, doll);
					else if (Eq(fqName, "SkinFold")) ParseSkinFold(d, doll);
					else if (Eq(fqName, "FaceNode")) ParseFaceNode(d, doll);
					else if (Eq(fqName, "WeaponHand")) ParseWeaponHand(d, doll);
					else if (Eq(fqName, "BodyCapsule")) ParseBodyCapsule(d, doll);
					else if (Eq(fqName, "Gaze")) ParseDollGaze(d, doll);
					else if (Eq(fqName, "TargetSpot")) ParseTargetSpot(d, doll);
					else ThrowSex(d.S(), "Unknown directive (%s ...) in a doll file. Known: Doll, Section, SkinFold, FaceNode, WeaponHand, BodyCapsule, Gaze, TargetSpot", fqName);
				}

				if (!hasDoll)
				{
					ThrowSex(items.S(), "The doll file has no (Doll ...) directive");
				}

				RequireDoll(items, doll);
			});
	}

	namespace
	{
		// The text of the file at the ping path, null terminated
		HString LoadText(IO::IInstallation& installation, cstr pingPath)
		{
			AutoFree<IExpandingBuffer> buffer = CreateExpandingBuffer(64_kilobytes);
			installation.LoadResource(pingPath, *buffer, 4_megabytes);

			// The buffer is not null terminated
			size_t len = buffer->Length();
			char* copy = new char[len + 1];
			memcpy(copy, buffer->GetData(), len);
			copy[len] = 0;
			HString text = copy;
			delete[] copy;
			return text;
		}
	}

	void ResolveDollFile(IO::IInstallation& installation, AnimatrixConfig& config, cstr pingOverride)
	{
		if (pingOverride != nullptr && *pingOverride != 0)
		{
			config.dollFile = pingOverride;
			config.doll = DollSettings();
		}

		if (config.dollFile.length() == 0)
		{
			return;
		}

		HString text = LoadText(installation, config.dollFile.c_str());
		ParseDollFile(config.dollFile.c_str(), text.c_str(), config.doll);
	}

	void LoadConfig(IO::IInstallation& installation, cstr pingPath, AnimatrixConfig& config, cstr dollPingOverride)
	{
		HString text = LoadText(installation, pingPath);
		ParseConfig(pingPath, text.c_str(), config);
		ResolveDollFile(installation, config, dollPingOverride);
		ResolveWeaponsFile(installation, config);
	}

	// (Effects ...) of a weapons file: sparks where steel weapons meet, blood where a weapon hits flesh, and bleeding cut lines. Missing attributes keep their defaults
	void ParseEffects(const ISEXMLDirective& d, CombatEffectsSettings& e)
	{
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Enabled")) e.enabled = GetBool(a);
			else if (Eq(name, "SparkCount")) e.sparkCount = clamp(GetInt(a), 0, 64);
			else if (Eq(name, "SparkFullImpulse")) e.sparkFullImpulse = max(0.1f, GetFloat(a));
			else if (Eq(name, "SparkSpeed")) e.sparkSpeed = max(0.0f, GetFloat(a));
			else if (Eq(name, "SparkLifetime")) e.sparkLifetime = clamp(GetFloat(a), 0.2f, 0.6f);
			else if (Eq(name, "SparkSize")) e.sparkSize = clamp(GetFloat(a), 0.0005f, 0.1f);
			else if (Eq(name, "BloodCount")) e.bloodCount = clamp(GetInt(a), 0, 64);
			else if (Eq(name, "BloodBluntShare")) e.bloodBluntShare = clamp(GetFloat(a), 0.0f, 1.0f);
			else if (Eq(name, "BloodSpeed")) e.bloodSpeed = max(0.0f, GetFloat(a));
			else if (Eq(name, "BloodLifetime")) e.bloodLifetime = clamp(GetFloat(a), 0.02f, 5.0f);
			else if (Eq(name, "BloodSize")) e.bloodSize = clamp(GetFloat(a), 0.0005f, 0.1f);
			else if (Eq(name, "CutSpacing")) e.cutSpacing = clamp(GetFloat(a), 0.003f, 0.1f);
			else if (Eq(name, "CutLifetime")) e.cutLifetime = clamp(GetFloat(a), 0.1f, 600.0f);
			else if (Eq(name, "CutSize")) e.cutSize = clamp(GetFloat(a), 0.0005f, 0.1f);
			else if (Eq(name, "CutJitter")) e.cutJitter = clamp(GetFloat(a), 0.0f, 0.05f);
			else if (Eq(name, "DripInterval")) e.dripInterval = max(0.0f, GetFloat(a));
			else if (Eq(name, "DripLifetime")) e.dripLifetime = clamp(GetFloat(a), 0.02f, 5.0f);
			else if (Eq(name, "BloodColour")) e.bloodColour = GetVec3(a);
			else if (Eq(name, "SparkColour")) e.sparkColour = GetVec3(a);
			else if (Eq(name, "SparkBrightness")) e.sparkBrightness = clamp(GetFloat(a), 0.0f, 2.0f);
			else if (Eq(name, "BloodBrightness")) e.bloodBrightness = clamp(GetFloat(a), 0.0f, 2.0f);
			else if (Eq(name, "MaxParticles")) e.maxParticles = clamp(GetInt(a), 1024, 65536);
			else ThrowUnknown(d, a);
		}
	}

	void ParseWeaponsFile(cstr name, cstr sexmlText, WeaponsSettings& weapons, CombatEffectsSettings* effects)
	{
		weapons = WeaponsSettings();

		OS::ParseSXMLFromString(name, sexmlText, [&weapons, effects](const ISEXMLDirectiveList& items)
			{
				for (size_t i = 0; i < items.NumberOfDirectives(); i++)
				{
					auto& d = items[i];
					cstr fqName = d.FQName();
					if (Eq(fqName, "Weapon")) ParseWeapon(d, weapons);
					else if (Eq(fqName, "Stance")) ParseStance(d, weapons.stance);
					else if (Eq(fqName, "Guard")) ParseGuard(d, weapons);
					else if (Eq(fqName, "Swing")) ParseSwing(d, weapons);
					else if (Eq(fqName, "Arena")) ParseArena(d, weapons.arena);
					else if (Eq(fqName, "Footwork")) ParseFootwork(d, weapons.footwork);
					else if (Eq(fqName, "FighterAI")) ParseFighterAI(d, weapons.fighter);
					else if (Eq(fqName, "ArmPhysics")) ParseArmPhysics(d, weapons.armPhysics);
					else if (Eq(fqName, "Balance")) ParseBalance(d, weapons.balance);
					else if (Eq(fqName, "Dummy")) ParseDummy(d, weapons.dummy);
					else if (Eq(fqName, "Attack")) ParseAttack(d, weapons.attack);
					else if (Eq(fqName, "Gaze")) ParseGazeSchedule(d, weapons.gaze);
					else if (Eq(fqName, "Exchange")) ParseExchange(d, weapons.exchange);
					else if (Eq(fqName, "Parry")) ParseParry(d, weapons.parry);
					else if (Eq(fqName, "Effects")) { if (effects) ParseEffects(d, *effects); }
					else ThrowSex(d.S(), "Unknown directive (%s ...) in a weapons file. Known: Weapon, Stance, Guard, Swing, Arena, Footwork, FighterAI, ArmPhysics, Balance, Dummy, Attack, Gaze, Exchange, Parry, Effects", fqName);

					if (!Eq(fqName, "Swing") && d.NumberOfChildren() > 0)
					{
						ThrowSex(d.S(), "(%s ...) takes no child directives", fqName);
					}
				}
			});
	}

	void ResolveWeaponsFile(IO::IInstallation& installation, AnimatrixConfig& config)
	{
		config.weapons = WeaponsSettings();
		config.effects = CombatEffectsSettings();
		if (config.weaponsFile.length() == 0)
		{
			return;
		}

		HString text = LoadText(installation, config.weaponsFile.c_str());
		ParseWeaponsFile(config.weaponsFile.c_str(), text.c_str(), config.weapons, &config.effects);
	}

	// The (Doll ...) and (Section ...) directives, as they stand in a doll file or inline in a preset
	void BuildDoll(const DollSettings& doll, ISEXMLBuilder& b)
	{
		b.AddDirective("Doll");
		b.AddStringLiteral("Path", doll.path.c_str());
		b.AddStringLiteral("AssetFolder", doll.assetFolder.c_str());
		b.AddStringLiteral("Body", doll.body.c_str());
		b.OpenListAttribute("Appendages");
		for (int32 i = 0; i < doll.appendageCount; i++)
		{
			b.AddEscapedStringToList(doll.appendages[i].c_str());
		}
		b.CloseListAttribute();
		b.AddStringLiteral("LeftLeg", doll.leftLeg.c_str());
		b.AddStringLiteral("RightLeg", doll.rightLeg.c_str());
		b.AddStringLiteral("LeftArm", doll.leftArm.c_str());
		b.AddStringLiteral("RightArm", doll.rightArm.c_str());
		b.AddStringLiteral("Spine", doll.spine.c_str());
		b.AddStringLiteral("Pelvis", doll.pelvis.c_str());
		if (doll.face.length() > 0) b.AddStringLiteral("Face", doll.face.c_str());
		b.AddAtomicAttribute("ArmSwing", doll.armSwing);
		b.AddVec3("ModelForward", doll.modelForward.x, doll.modelForward.y, doll.modelForward.z);
		b.CloseDirective();

		for (int32 i = 0; i < doll.sectionCount; i++)
		{
			auto& s = doll.sections[i];
			b.AddDirective("Section");
			b.AddStringLiteral("SubModel", s.subModel.c_str());
			b.AddAtomicAttribute("Index", s.index);
			b.AddStringLiteral("Colour", s.colour.c_str());
			b.AddStringLiteral("Normal", s.normal.c_str());
			b.AddStringLiteral("SRMF", s.srmf.c_str());
			b.AddStringLiteral("HairTangent", s.hairTangent.c_str());
			b.AddAtomicAttribute("AlphaClip", s.alphaClip);
			b.AddAtomicAttribute("Hidden", s.hidden);
			b.AddAtomicAttribute("TwoSided", s.twoSided);
			if (s.eye) b.AddAtomicAttribute("Eye", s.eye);
			b.CloseDirective();
		}

		for (int32 i = 0; i < doll.skinFoldCount; i++)
		{
			auto& f = doll.skinFolds[i];
			b.AddDirective("SkinFold");
			b.AddStringLiteral("SubModel", f.subModel.c_str());
			b.AddStringLiteral("Bones", f.helperBones.c_str());
			b.CloseDirective();
		}

		for (int32 i = 0; i < doll.faceNodeCount; i++)
		{
			auto& n = doll.faceNodes[i];
			b.AddDirective("FaceNode");
			b.AddStringLiteral("Name", n.name.c_str());
			b.AddStringLiteral("Bone", n.bone.c_str());
			b.AddVec3("Axis", n.axis.x, n.axis.y, n.axis.z);
			AppendNumber(b, "Min", n.minOffset);
			AppendNumber(b, "Max", n.maxOffset);
			AppendNumber(b, "PickRadius", n.pickRadius);
			b.CloseDirective();
		}

		BuildWeaponRig(doll, b);
		BuildDollGaze(doll, b);
	}

	void BuildConfig(const AnimatrixConfig& config, ISEXMLBuilder& b)
	{
		b.AddDirective("Animatrix");
		b.AddAtomicAttribute("Version", (int32)1);
		b.AddStringLiteral("Name", config.name.c_str());
		if (config.dollFile.length() > 0)
		{
			b.AddStringLiteral("DollFile", config.dollFile.c_str());
		}
		if (config.weaponsFile.length() > 0)
		{
			b.AddStringLiteral("WeaponsFile", config.weaponsFile.c_str());
		}
		b.CloseDirective();

		// A doll from a doll file is not written out: the file keeps it
		if (config.dollFile.length() == 0)
		{
			BuildDoll(config.doll, b);
		}

		auto& stage = config.stage;
		b.AddDirective("Stage");
		AppendNumber(b, "TrackLength", stage.trackLength);
		AppendNumber(b, "TrackWidth", stage.trackWidth);
		AppendNumber(b, "FloorHeight", stage.floorHeight);
		AppendNumber(b, "MarkerSpacing", stage.markerSpacing);
		b.AddAtomicAttribute("StepsEnabled", stage.stepsEnabled);
		b.AddAtomicAttribute("Camera", CameraModeName(stage.camera));
		AppendNumber(b, "CameraDistance", stage.cameraDistance);
		AppendNumber(b, "CameraHeight", stage.cameraHeight);
		AppendNumber(b, "CameraFov", stage.cameraFov.degrees);
		AppendNumber(b, "Yaw", stage.viewYaw.degrees);
		b.CloseDirective();

		for (int32 i = 0; i < stage.stepCount; i++)
		{
			b.AddDirective("Step");
			AppendNumber(b, "StartX", stage.steps[i].startX);
			AppendNumber(b, "Length", stage.steps[i].length);
			AppendNumber(b, "Height", stage.steps[i].height);
			b.CloseDirective();
		}

		b.AddDirective("Playback");
		AppendNumber(b, "Speed", config.playback.speed);
		AppendNumber(b, "TimeScale", config.playback.timeScale);
		AppendNumber(b, "FixedStepSeconds", config.playback.fixedStepSeconds);
		b.CloseDirective();

		b.AddDirective("Display");
		AppendNumber(b, "BodyTransparency", config.display.bodyTransparency);
		b.AddAtomicAttribute("ShowBones", config.display.showBones);
		b.CloseDirective();

		auto& lighting = config.lighting;
		b.AddDirective("Lighting");
		b.AddStringLiteral("SkyBox", lighting.skyBox.c_str());
		b.AddStringLiteral("SkyBoxExtension", lighting.skyBoxExtension.c_str());
		AppendNumber(b, "SkyBrightness", lighting.skyBrightness);
		AppendNumber(b, "Ambient", lighting.ambient);
		AppendNumber(b, "Reflection", lighting.reflection);
		AppendNumber(b, "Exposure", lighting.exposure);
		AppendNumber(b, "KeyIntensity", lighting.keyIntensity);
		AppendNumber(b, "KeyAzimuth", lighting.keyAzimuth.degrees);
		AppendNumber(b, "KeyElevation", lighting.keyElevation.degrees);
		AppendNumber(b, "FillIntensity", lighting.fillIntensity);
		AppendNumber(b, "RimIntensity", lighting.rimIntensity);
		b.AddAtomicAttribute("ShadowMapSize", lighting.shadowMapSize);
		b.AddAtomicAttribute("ShadowFilterRadius", lighting.shadowFilterRadius);
		AppendNumber(b, "ShadowNormalOffset", lighting.shadowNormalOffset);
		b.AddAtomicAttribute("ShadowDepthBias", lighting.shadowDepthBias);
		AppendNumber(b, "ShadowSlopeBias", lighting.shadowSlopeBias);
		AppendNumber(b, "ShadowBiasClamp", lighting.shadowBiasClamp);
		b.CloseDirective();

		b.AddDirective("Walk");
		for (auto& p : walkParameters)
		{
			if (p.kind == EWalkKind::Flag)
			{
				b.AddAtomicAttribute(p.name, ReadSettings(config.walk, p) != 0);
			}
			else
			{
				AppendNumber(b, p.name, ReadSettings(config.walk, p));
			}
		}
		b.CloseDirective();

		// The gloss of the clothing materials, 0 matte to 1 mirror
		b.AddDirective("Clothing");
		AppendNumber(b, "ShirtGloss", config.clothing.shirt);
		AppendNumber(b, "TrouserGloss", config.clothing.trousers);
		AppendNumber(b, "SoleGloss", config.clothing.sole);
		AppendNumber(b, "UpperGloss", config.clothing.upper);
		AppendNumber(b, "ClothGloss", config.clothing.cloth);
		static const char* const upperStyleNames[] = { "None", "Shoe", "OpenToe", "Sandal", "Boot", "HeeledShoe", "Wellington" };
		int32 styleIndex = clamp((int32)config.clothing.upperStyle, 0, 6);
		b.AddAtomicAttribute("Upper", upperStyleNames[styleIndex]);
		AppendNumber(b, "BootHeight", config.clothing.bootHeight);
		AppendNumber(b, "HeelSlope", config.clothing.heelSlope);
		b.AddAtomicAttribute("WellingtonToeCap", config.clothing.wellingtonToeCap ? "true" : "false");
		AppendNumber(b, "WellingtonToeCapThickness", config.clothing.wellingtonToeCapThickness);
		AppendNumber(b, "TightsSheerness", config.clothing.tightsSheerness);
		AppendNumber(b, "TightsGloss", config.clothing.tightsGloss);
		AppendNumber(b, "TightsBandHeightMm", config.clothing.tightsBandHeightMm);
		AppendNumber(b, "TightsBandThicknessMm", config.clothing.tightsBandThicknessMm);
		AppendNumber(b, "BodywearSheerness", config.clothing.bodywearSheerness);
		AppendNumber(b, "BodywearGloss", config.clothing.bodywearGloss);
		b.AddAtomicAttribute("BodywearStyle", config.clothing.bodywearStyle == EBodywearStyle::VCutSwimsuit ? "VCutSwimsuit" : config.clothing.bodywearStyle == EBodywearStyle::Leotard ? "Leotard" : "VCutBriefs");
		AppendNumber(b, "BodywearVCutAngleDegrees", config.clothing.bodywearVCutAngleDegrees);
		AppendNumber(b, "BodywearBriefHeight", config.clothing.bodywearBriefHeight);
		AppendNumber(b, "BodywearBackCurve", config.clothing.bodywearBackCurve);
		AppendNumber(b, "BodywearCupRadius", clamp(config.clothing.bodywearCupRadius, 0.1f, 0.35f));
		{
			cstr mtName = "None";
			switch (config.clothing.bodywearMeshTop)
			{
			case ESwimsuitMeshTop::Sleeveless:          mtName = "Sleeveless"; break;
			case ESwimsuitMeshTop::Sleeved:             mtName = "Sleeved"; break;
			case ESwimsuitMeshTop::UnderbustTurtleneck: mtName = "Underbust"; break;
			default:                                    mtName = "None"; break;
			}
			b.AddAtomicAttribute("BodywearMeshTop", mtName);
		}
		AppendNumber(b, "BodywearMeshTopSheerness", clamp(config.clothing.bodywearMeshTopSheerness, 0.0f, 1.0f));
		{
			char hexBuf[16];
			SafeFormat(hexBuf, "#%02X%02X%02X", config.clothing.bodywearMeshTopColour.red, config.clothing.bodywearMeshTopColour.green, config.clothing.bodywearMeshTopColour.blue);
			b.AddStringLiteral("BodywearMeshTopColour", hexBuf);
			SafeFormat(hexBuf, "#%02X%02X%02X", config.clothing.bodywearMeshCollarColour.red, config.clothing.bodywearMeshCollarColour.green, config.clothing.bodywearMeshCollarColour.blue);
			b.AddStringLiteral("BodywearMeshCollarColour", hexBuf);
		}
		AppendNumber(b, "BodywearMeshCollarSheerness", clamp(config.clothing.bodywearMeshCollarSheerness, 0.0f, 1.0f));
		AppendNumber(b, "BodywearMeshCollarHeightMm", clamp(config.clothing.bodywearMeshCollarHeightMm, 10.0f, 30.0f));
		AppendNumber(b, "ModelMorphWaistNipPercent", clamp(config.clothing.modelMorphWaistNipPercent, 0.0f, 10.0f));
		AppendNumber(b, "ModelMorphWaistAbove", clamp(config.clothing.modelMorphWaistAbove, 0.02f, 0.30f));
		AppendNumber(b, "ModelMorphWaistBelow", clamp(config.clothing.modelMorphWaistBelow, 0.02f, 0.30f));
		AppendNumber(b, "ModelMorphUpperLeg", clamp(config.clothing.modelMorphUpperLeg, 0.0f, 0.5f));
		AppendNumber(b, "ModelMorphLowerLeg", clamp(config.clothing.modelMorphLowerLeg, 0.0f, 0.5f));
		AppendNumber(b, "ModelMorphBulk", clamp(config.clothing.modelMorphBulk, 0.75f, 2.0f));
		AppendNumber(b, "ModelMorphTorsoLength", clamp(config.clothing.modelMorphTorsoLength, 0.75f, 1.25f));
		AppendNumber(b, "ModelMorphArmSize", clamp(config.clothing.modelMorphArmSize, 0.75f, 3.0f));
		AppendNumber(b, "ModelMorphHeadSize", clamp(config.clothing.modelMorphHeadSize, 1.0f, 1.2f));
		AppendNumber(b, "ModelMorphLegSize", clamp(config.clothing.modelMorphLegSize, 0.8f, 1.5f));
		AppendNumber(b, "ModelMorphTShape", clamp(config.clothing.modelMorphTShape, 0.0f, 0.25f));
		{
			const ArmourSettings& ar = config.clothing.armour;
			cstr hwName = "None";
			switch (ar.headwear.type)
			{
			case EHeadwearType::Bowler:       hwName = "Bowler"; break;
			case EHeadwearType::TopHat:       hwName = "TopHat"; break;
			case EHeadwearType::Armet:        hwName = "Armet"; break;
			case EHeadwearType::Bascinet:     hwName = "Bascinet"; break;
			case EHeadwearType::PokeBonnet:   hwName = "PokeBonnet"; break;
			case EHeadwearType::SpoonBonnet:  hwName = "SpoonBonnet"; break;
			case EHeadwearType::CapoteBonnet: hwName = "CapoteBonnet"; break;
			default:                          hwName = "None"; break;
			}
			b.AddAtomicAttribute("HeadwearType", hwName);
			AppendNumber(b, "HeadwearScale", ar.headwear.scale);
			AppendNumber(b, "HeadwearClearance", ar.headwear.clearance);
			AppendNumber(b, "HeadwearVerticalOffset", ar.headwear.verticalOffset);
			AppendNumber(b, "HeadwearTilt", ar.headwear.tiltDegrees);
			AppendNumber(b, "HeadwearThickness", ar.headwear.thickness);
			AppendNumber(b, "HeadwearCrownHeight", ar.headwear.crownHeight);
			AppendNumber(b, "HeadwearBrimWidth", ar.headwear.brimWidth);
			AppendNumber(b, "HeadwearBrimCurl", ar.headwear.brimCurl);
			AppendNumber(b, "HeadwearCrownFlare", ar.headwear.crownFlare);
			AppendNumber(b, "HeadwearRingCount", (float)ar.headwear.ringCount);
			AppendNumber(b, "HeadwearEyeSlotHeight", ar.headwear.eyeSlotHeight);
			AppendNumber(b, "HeadwearEyeSlotAngle", ar.headwear.eyeSlotAngleDeg);
			AppendNumber(b, "HeadwearVisorProjection", ar.headwear.visorProjection);
			AppendNumber(b, "HeadwearCrownPoint", ar.headwear.crownPoint);
			AppendNumber(b, "HeadwearNasalLength", ar.headwear.nasalLength);
			AppendNumber(b, "HeadwearNasalWidth", ar.headwear.nasalWidth);
			AppendNumber(b, "HeadwearNasalProjection", ar.headwear.nasalProjection);
			AppendNumber(b, "HeadwearBonnetBrimDepth", ar.headwear.bonnetBrimDepth);
			AppendNumber(b, "HeadwearBonnetBrimFlare", ar.headwear.bonnetBrimFlare);
			AppendNumber(b, "HeadwearBonnetCrownHeight", ar.headwear.bonnetCrownHeight);
			AppendNumber(b, "HeadwearBonnetRibbonLength", ar.headwear.bonnetRibbonLength);
			AppendNumber(b, "HeadwearGloss", ar.headwear.gloss);
			b.AddAtomicAttribute("ArmourCuirass", ar.showCuirass);
			b.AddAtomicAttribute("ArmourShoulderStraps", ar.showShoulderStraps);
			AppendNumber(b, "ArmourCuirassClearance", ar.cuirassClearance);
			AppendNumber(b, "ArmourCuirassThickness", ar.cuirassThickness);
			AppendNumber(b, "ArmourCuirassLowerTrim", ar.cuirassLowerTrim);
			AppendNumber(b, "ArmourCuirassUpperTrim", ar.cuirassUpperTrim);
			AppendNumber(b, "ArmourStrapWidth", ar.strapWidth);
			AppendNumber(b, "ArmourStrapThickness", ar.strapThickness);
			b.AddAtomicAttribute("ArmourCuisse", ar.showCuisse);
			b.AddAtomicAttribute("ArmourPoleyn", ar.showPoleyn);
			b.AddAtomicAttribute("ArmourGreave", ar.showGreave);
			AppendNumber(b, "ArmourLegRingCount", (float)ar.legRingCount);
			AppendNumber(b, "ArmourLegClearance", ar.legClearance);
			AppendNumber(b, "ArmourLegThickness", ar.legThickness);
			AppendNumber(b, "ArmourPoleynRadius", ar.poleynRadius);
			b.AddAtomicAttribute("ArmourRerebrace", ar.showRerebrace);
			b.AddAtomicAttribute("ArmourCouter", ar.showCouter);
			b.AddAtomicAttribute("ArmourVambrace", ar.showVambrace);
			AppendNumber(b, "ArmourArmRingCount", (float)ar.armRingCount);
			AppendNumber(b, "ArmourArmClearance", ar.armClearance);
			AppendNumber(b, "ArmourArmThickness", ar.armThickness);
			AppendNumber(b, "ArmourCouterRadius", ar.couterRadius);
			b.AddAtomicAttribute("ArmourGauntlets", ar.showGauntlets);
			AppendNumber(b, "ArmourGauntletClearance", ar.gauntletClearance);
			AppendNumber(b, "ArmourGauntletThickness", ar.gauntletThickness);
			AppendNumber(b, "ArmourFingerStrapWidth", ar.fingerStrapWidth);
			AppendNumber(b, "ArmourFingerStrapThickness", ar.fingerStrapThickness);
			AppendNumber(b, "ArmourMetalGloss", ar.metalGloss);
			b.AddAtomicAttribute("ArmourSabatons", ar.showSabatons);
			AppendNumber(b, "ArmourSabatonLameCount", (float)ar.sabatonLameCount);
			AppendNumber(b, "ArmourSabatonLameThickness", ar.sabatonLameThickness);
			AppendNumber(b, "ArmourSabatonCuffHeight", ar.sabatonCuffHeight);
			AppendNumber(b, "ArmourSabatonToePoint", ar.sabatonToePoint);
			char arHex[16] = { 0 };
			SafeFormat(arHex, "#%02X%02X%02X", ar.headwear.colour.red, ar.headwear.colour.green, ar.headwear.colour.blue);
			b.AddStringLiteral("HeadwearColour", arHex);
			SafeFormat(arHex, "#%02X%02X%02X", ar.headwear.trimColour.red, ar.headwear.trimColour.green, ar.headwear.trimColour.blue);
			b.AddStringLiteral("HeadwearTrimColour", arHex);
			SafeFormat(arHex, "#%02X%02X%02X", ar.metalColour.red, ar.metalColour.green, ar.metalColour.blue);
			b.AddStringLiteral("ArmourMetalColour", arHex);
			SafeFormat(arHex, "#%02X%02X%02X", ar.strapColour.red, ar.strapColour.green, ar.strapColour.blue);
			b.AddStringLiteral("ArmourStrapColour", arHex);
			cstr shName = "None";
			switch (ar.shieldType)
			{
			case Animatrix::ArmourSettings::EShieldType::Buckler: shName = "Buckler"; break;
			case Animatrix::ArmourSettings::EShieldType::Heater: shName = "Heater"; break;
			case Animatrix::ArmourSettings::EShieldType::Kite: shName = "Kite"; break;
			case Animatrix::ArmourSettings::EShieldType::Round: shName = "Round"; break;
			default: break;
			}
			b.AddAtomicAttribute("ArmourShieldType", shName);
			AppendNumber(b, "ArmourShieldScale", ar.shieldScale);
			AppendNumber(b, "ArmourShieldThickness", ar.shieldThickness);
			AppendNumber(b, "ArmourShieldCurvature", ar.shieldCurvature);
			AppendNumber(b, "ArmourShieldBossRadius", ar.shieldBossRadius);
			AppendNumber(b, "ArmourShieldFaceGloss", ar.shieldFaceGloss);
			SafeFormat(arHex, "#%02X%02X%02X", ar.shieldFaceColour.red, ar.shieldFaceColour.green, ar.shieldFaceColour.blue);
			b.AddStringLiteral("ArmourShieldFaceColour", arHex);
			cstr mailName = "None";
			switch (ar.mailType)
			{
			case Animatrix::ArmourSettings::EMailType::Chainmail: mailName = "Chainmail"; break;
			case Animatrix::ArmourSettings::EMailType::Scale: mailName = "Scale"; break;
			default: break;
			}
			b.AddAtomicAttribute("ArmourMailType", mailName);
			AppendNumber(b, "ArmourMailSize", ar.mailSize);
			AppendNumber(b, "ArmourMailDensity", ar.mailDensity);
			SafeFormat(arHex, "#%02X%02X%02X", ar.mailColour.red, ar.mailColour.green, ar.mailColour.blue);
			b.AddStringLiteral("ArmourMailColour", arHex);
		}
		{
			const auto& btn = config.clothing.armour.buttons;
		b.AddAtomicAttribute("ButtonsSleeveEnds", btn.sleeveEnds ? "true" : "false");
		b.AddAtomicAttribute("ButtonsShirtFront", btn.shirtFront ? "true" : "false");
		b.AddAtomicAttribute("ButtonsCollar", btn.collar ? "true" : "false");
		b.AddAtomicAttribute("ButtonsHalterTop", !btn.halterAuto && btn.halterTop ? "true" : "false");
		b.AddAtomicAttribute("ButtonsHalterAuto", btn.halterAuto ? "true" : "false");
		AppendNumber(b, "ButtonSizeMm", btn.sizeMm);
		AppendNumber(b, "ButtonSpacingMm", btn.spacingMm);
		AppendNumber(b, "ButtonShadow", btn.shadowStrength);
		{
			cstr closureName = "Auto";
			switch (btn.bodywearClosure)
			{
			case Animatrix::ArmourSettings::EBodywearClosure::Buttons: closureName = "Buttons"; break;
			case Animatrix::ArmourSettings::EBodywearClosure::Zip:     closureName = "Zip"; break;
			case Animatrix::ArmourSettings::EBodywearClosure::None:    closureName = "None"; break;
			default:                                                   closureName = "Auto"; break;
			}
			b.AddAtomicAttribute("BodywearClosure", closureName);
			cstr metalName = "Brass";
			switch (btn.zipperMetal)
			{
			case Animatrix::ArmourSettings::EZipperMetal::Nickel:   metalName = "Nickel"; break;
			case Animatrix::ArmourSettings::EZipperMetal::Gunmetal: metalName = "Gunmetal"; break;
			default:                                                metalName = "Brass"; break;
			}
			b.AddAtomicAttribute("ZipperMetal", metalName);
			AppendNumber(b, "ZipperLengthMm", btn.zipperLengthMm);
			AppendNumber(b, "ZipperPullPosition", btn.zipperPullPosition);
			AppendNumber(b, "ZipperToothSizeMm", btn.zipperToothSizeMm);
		}
		char btnHex[16];
		SafeFormat(btnHex, "#%02X%02X%02X", btn.colour.red, btn.colour.green, btn.colour.blue);
		b.AddStringLiteral("ButtonColour", btnHex);
	}
		b.AddAtomicAttribute("BodywearLeotardSleeve", Apparel::LeotardSleeveName(config.clothing.bodywearLeotardSleeve));
		b.AddAtomicAttribute("BodywearMeshBodysuit", config.clothing.bodywearMeshBodysuit ? "true" : "false");
		b.AddAtomicAttribute("BodywearMeshBodysuitSleeves", config.clothing.bodywearMeshBodysuitSleeves == Apparel::EMeshBodysuitSleeves::Sleeveless ? "Sleeveless" : "Sleeved");
		{
			char bodysuitHex[16];
			SafeFormat(bodysuitHex, "#%02X%02X%02X", config.clothing.bodywearMeshBodysuitColour.red, config.clothing.bodywearMeshBodysuitColour.green, config.clothing.bodywearMeshBodysuitColour.blue);
			b.AddStringLiteral("BodywearMeshBodysuitColour", bodysuitHex);
		}
		AppendNumber(b, "BodywearMeshBodysuitSheerness", clamp(config.clothing.bodywearMeshBodysuitSheerness, 0.0f, 1.0f));
		AppendNumber(b, "BodywearMeshBodysuitGloss", clamp(config.clothing.bodywearMeshBodysuitGloss, 0.0f, 1.0f));
		AppendNumber(b, "BodywearMeshBodysuitThickness", clamp(config.clothing.bodywearMeshBodysuitThicknessMm, 0.0f, 5.0f));
		{
			cstr nlName = "Scoop";
			switch (config.clothing.bodywearLeotardNeckline)
			{
			case ELeotardNeckline::Crew:       nlName = "Crew"; break;
			case ELeotardNeckline::VNeck:      nlName = "VNeck"; break;
			case ELeotardNeckline::Square:     nlName = "Square"; break;
			case ELeotardNeckline::Sweetheart: nlName = "Sweetheart"; break;
			case ELeotardNeckline::Halter:     nlName = "Halter"; break;
			case ELeotardNeckline::Turtleneck: nlName = "Turtleneck"; break;
			default:                           nlName = "Scoop"; break;
			}
			b.AddAtomicAttribute("BodywearLeotardNeckline", nlName);
		}
		AppendNumber(b, "BodywearExtrusionMm", clamp(config.clothing.bodywearExtrusionMm, 0.0f, 3.0f));
		b.AddAtomicAttribute("ShirtFront", config.clothing.shirtFront == Animatrix::EShirtFront::Open ? "Open" : "Closed");
		b.AddAtomicAttribute("ShirtBoning", Apparel::ShirtBoningName(config.clothing.shirtBoning));
		AppendNumber(b, "ShirtBoningStiffness", clamp(config.clothing.shirtBoningStiffness, 0.0f, 1.0f));
		AppendNumber(b, "ShirtSeamDepth", clamp(config.clothing.shirtSeamDepth, 0.0f, 0.006f));
		b.AddAtomicAttribute("TrouserBoningSeams", config.clothing.trouserBoningSeams ? "true" : "false");
		b.AddAtomicAttribute("TrouserBoningPockets", config.clothing.trouserBoningPockets ? "true" : "false");
		b.CloseDirective();
		if (config.mainHairstyle.length() > 0 || config.opponentHairstyle.length() > 0)
		{
			b.AddDirective("CombatHairstyles");
			if (config.mainHairstyle.length() > 0) b.AddStringLiteral("Main", config.mainHairstyle.c_str());
			if (config.opponentHairstyle.length() > 0) b.AddStringLiteral("Opponent", config.opponentHairstyle.c_str());
			b.CloseDirective();
		}
		b.ValidateClosed();
	}

	void FormatConfig(const AnimatrixConfig& config, StringBuilder& sb)
	{
		AutoFree<ISEXMLBuilder> b = CreateSEXMLBuilder(sb, false);
		BuildConfig(config, *b);
	}

	void SaveDollFile(crwstr sysPath, const DollSettings& doll)
	{
		OS::SaveSXMLBySysPath(sysPath, false, [&doll](ISEXMLBuilder& b)
			{
				BuildDoll(doll, b);
				b.ValidateClosed();
			});
	}

	void SaveConfig(crwstr sysPath, const AnimatrixConfig& config)
	{
		OS::SaveSXMLBySysPath(sysPath, false, [&config](ISEXMLBuilder& b)
			{
				BuildConfig(config, b);
			});
	}
}
