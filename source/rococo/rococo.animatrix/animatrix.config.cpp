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
		{ "Walk speed",      "Speed",                EPanelTab::Walk, 0.3f,   2.5f,   0.05f,   "%.2f m/s",     LEGS,                     EWalkGuide::StrideArc,       EWalkGait::Walk },
		{ "Step time",       "StepSeconds",          EPanelTab::Walk, 0.25f,  1.0f,   0.01f,   "%.2f s",       LEGS,                     EWalkGuide::StrideArc,       EWalkGait::Walk },
		{ "Double support",  "DoubleSupportSeconds", EPanelTab::Walk, 0.0f,   0.3f,   0.01f,   "%.2f s",       FEET,                     EWalkGuide::StrideArc,       EWalkGait::Walk },
		{ "Longest stride",  "MaxStepMetres",        EPanelTab::Walk, 0.3f,   1.2f,   0.01f,   "%.2f m",       LEGS,                     EWalkGuide::StrideArc,       EWalkGait::Walk },
		{ "Step lift",       "LiftMetres",           EPanelTab::Walk, 0.0f,   0.3f,   0.005f,  "%.3f m",       SHINS | FEET,             EWalkGuide::StrideArc,       EWalkGait::Walk },
		{ "Crouch",          "CrouchMetres",         EPanelTab::Walk, 0.0f,   0.15f,  0.005f,  "%.3f m",       PELVIS | THIGHS | SHINS,  EWalkGuide::PelvisRiseBar,   EWalkGait::Walk },
		{ "Hip bob",         "BobMetres",            EPanelTab::Walk, 0.0f,   0.08f,  0.001f,  "%.3f m",       PELVIS,                   EWalkGuide::PelvisRiseBar,   EWalkGait::Walk },
		{ "Hip sway",        "ShiftMetres",          EPanelTab::Walk, 0.0f,   0.12f,  0.002f,  "%.3f m",       PELVIS,                   EWalkGuide::PelvisSwayBar,   EWalkGait::Walk },
		{ "Pelvis forward",  "PelvisForwardMetres",  EPanelTab::Walk, -0.15f, 0.2f,   0.005f,  "%+.3f m",      PELVIS | THIGHS | SPINE,  EWalkGuide::PelvisForwardBar, EWalkGait::Walk },
		{ "Walk lean",       "WalkLean",             EPanelTab::Walk, -10.0f, 25.0f,  0.5f,    "%.1f deg",     SPINE,                    EWalkGuide::TorsoPitchArc,   EWalkGait::Walk },
		{ "Leg stretch",     "LegStretch",           EPanelTab::Walk, 0.8f,   1.0f,   0.005f,  "%.3f",         THIGHS | SHINS,           EWalkGuide::None,            EWalkGait::Walk },
		{ "Knee pole",       "KneePoleMetres",       EPanelTab::Walk, 0.1f,   2.0f,   0.05f,   "%.2f m",       THIGHS | SHINS,           EWalkGuide::KneePole,        EWalkGait::Walk },
		{ "Toe off",         "ToeOffPitch",          EPanelTab::Walk, 0.0f,   60.0f,  1.0f,    "%.0f deg",     FEET,                     EWalkGuide::FootPitchArc,    EWalkGait::Walk },
		{ "Heel strike",     "HeelStrikePitch",      EPanelTab::Walk, 0.0f,   45.0f,  1.0f,    "%.0f deg",     FEET,                     EWalkGuide::FootPitchArc,    EWalkGait::Walk },

		{ "Run above",       "RunThresholdSpeed",    EPanelTab::Run,  0.8f,   4.0f,   0.05f,   "%.2f m/s",     LEGS,                     EWalkGuide::None,            EWalkGait::Run },
		{ "Top run speed",   "RunSpeed",             EPanelTab::Run,  2.0f,   9.0f,   0.1f,    "%.1f m/s",     LEGS,                     EWalkGuide::StrideArc,       EWalkGait::Run },
		{ "Run step time",   "RunStepSeconds",       EPanelTab::Run,  0.2f,   0.8f,   0.01f,   "%.2f s",       LEGS,                     EWalkGuide::StrideArc,       EWalkGait::Run },
		{ "Flight time",     "RunFlightSeconds",     EPanelTab::Run,  0.0f,   0.3f,   0.005f,  "%.3f s",       FEET,                     EWalkGuide::StrideArc,       EWalkGait::Run },
		{ "Run stride",      "RunMaxStepMetres",     EPanelTab::Run,  0.6f,   2.4f,   0.02f,   "%.2f m",       LEGS,                     EWalkGuide::StrideArc,       EWalkGait::Run },
		{ "Run lift",        "RunLiftMetres",        EPanelTab::Run,  0.05f,  0.5f,   0.005f,  "%.3f m",       SHINS | FEET,             EWalkGuide::StrideArc,       EWalkGait::Run },
		{ "Run crouch",      "RunCrouchMetres",      EPanelTab::Run,  0.0f,   0.2f,   0.005f,  "%.3f m",       PELVIS | THIGHS | SHINS,  EWalkGuide::PelvisRiseBar,   EWalkGait::Run },
		{ "Run bounce",      "RunBounceMetres",      EPanelTab::Run,  0.0f,   0.15f,  0.002f,  "%.3f m",       PELVIS,                   EWalkGuide::PelvisRiseBar,   EWalkGait::Run },
		{ "Run accel",       "RunAcceleration",      EPanelTab::Run,  0.5f,   12.0f,  0.1f,    "%.1f m/s2",    LEGS | SPINE,             EWalkGuide::TorsoPitchArc,   EWalkGait::Run },
		{ "Gait blend",      "RunBlendRate",         EPanelTab::Run,  0.5f,   12.0f,  0.1f,    "%.1f /s",      LEGS,                     EWalkGuide::None,            EWalkGait::Run },
		{ "Run lean",        "RunLean",              EPanelTab::Run,  0.0f,   30.0f,  0.5f,    "%.1f deg",     PELVIS | SPINE,           EWalkGuide::TorsoPitchArc,   EWalkGait::Run },
		{ "Landing impact",  "RunLandingImpact",     EPanelTab::Run,  0.0f,   3.0f,   0.05f,   "%.2f m/s",     PELVIS | THIGHS | SHINS,  EWalkGuide::PelvisDipBar,    EWalkGait::Run },

		{ "Arm swing",       "ArmSwingMetres",       EPanelTab::Body, 0.0f,   0.4f,   0.005f,  "%.3f m",       ARMS,                     EWalkGuide::ArmSwingArc,     EWalkGait::Walk },
		{ "Arm hang",        "ArmHangFraction",      EPanelTab::Body, 0.4f,   1.0f,   0.01f,   "%.2f",         UPPER_ARMS | FOREARMS,    EWalkGuide::ArmSwingArc,     EWalkGait::Walk },
		{ "Arms out",        "ArmOutwardsMetres",    EPanelTab::Body, -0.05f, 0.3f,   0.005f,  "%.3f m",       UPPER_ARMS | HANDS,       EWalkGuide::ArmSwingArc,     EWalkGait::Walk },
		{ "Run arm swing",   "RunArmSwingMetres",    EPanelTab::Body, 0.0f,   0.6f,   0.005f,  "%.3f m",       ARMS,                     EWalkGuide::ArmSwingArc,     EWalkGait::Run },
		{ "Run arm hang",    "RunArmHangFraction",   EPanelTab::Body, 0.3f,   1.0f,   0.01f,   "%.2f",         UPPER_ARMS | FOREARMS,    EWalkGuide::ArmSwingArc,     EWalkGait::Run },
		{ "Lean per accel",  "LeanPerAcceleration",  EPanelTab::Body, 0.0f,   10.0f,  0.1f,    "%.1f deg",     PELVIS | SPINE,           EWalkGuide::TorsoPitchArc,   EWalkGait::Walk },
		{ "Most lean",       "MaxLeanPitch",         EPanelTab::Body, 0.0f,   30.0f,  0.5f,    "%.1f deg",     PELVIS | SPINE,           EWalkGuide::TorsoPitchArc,   EWalkGait::Run },
		{ "Bank per accel",  "BankPerAcceleration",  EPanelTab::Body, 0.0f,   10.0f,  0.1f,    "%.1f deg",     PELVIS | SPINE,           EWalkGuide::TorsoRollArc,    EWalkGait::Walk },
		{ "Most bank",       "MaxLeanRoll",          EPanelTab::Body, 0.0f,   30.0f,  0.5f,    "%.1f deg",     PELVIS | SPINE,           EWalkGuide::TorsoRollArc,    EWalkGait::Walk },
		{ "Lean rate",       "LeanRate",             EPanelTab::Body, 0.5f,   20.0f,  0.5f,    "%.1f /s",      SPINE,                    EWalkGuide::None,            EWalkGait::Walk },
		{ "Landing dip",     "LandingDipMetres",     EPanelTab::Body, 0.0f,   0.15f,  0.002f,  "%.3f m",       PELVIS | THIGHS | SHINS,  EWalkGuide::PelvisDipBar,    EWalkGait::Run },
		{ "Deepest dip",     "MaxLandingDipMetres",  EPanelTab::Body, 0.0f,   0.4f,   0.005f,  "%.3f m",       PELVIS | THIGHS | SHINS,  EWalkGuide::PelvisDipBar,    EWalkGait::Run },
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
			else if (Eq(name, "Followers"))
			{
				auto& list = AsStringList(a.Value());
				size_t n = list.NumberOfElements();
				if (n > Animatrix::MAX_DOLL_FOLLOWERS)
				{
					ThrowSex(a.S(), "At most %d followers", (int32) Animatrix::MAX_DOLL_FOLLOWERS);
				}

				doll.followerCount = (int32)n;
				for (size_t j = 0; j < n; j++)
				{
					doll.followers[j] = list[j].buffer;
				}
			}
			else if (Eq(name, "LeftLeg")) doll.leftLeg = GetString(a);
			else if (Eq(name, "RightLeg")) doll.rightLeg = GetString(a);
			else if (Eq(name, "LeftArm")) doll.leftArm = GetString(a);
			else if (Eq(name, "RightArm")) doll.rightArm = GetString(a);
			else if (Eq(name, "Spine")) doll.spine = GetString(a);
			else if (Eq(name, "Pelvis")) doll.pelvis = GetString(a);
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
					else if (Eq(fqName, "Stage")) ParseStage(d, config.stage);
					else if (Eq(fqName, "Step")) ParseStep(d, config.stage);
					else if (Eq(fqName, "Playback")) ParsePlayback(d, config.playback);
					else if (Eq(fqName, "Display")) ParseDisplay(d, config.display);
					else if (Eq(fqName, "Lighting")) ParseLighting(d, config.lighting);
					else if (Eq(fqName, "Walk")) ParseWalk(d, config.walk);
					else ThrowSex(d.S(), "Unknown directive (%s ...). Known: Animatrix, Doll, Section, SkinFold, Stage, Step, Playback, Display, Lighting, Walk", fqName);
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
					else ThrowSex(d.S(), "Unknown directive (%s ...) in a doll file. Known: Doll, Section, SkinFold", fqName);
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
	}

	// The (Doll ...) and (Section ...) directives, as they stand in a doll file or inline in a preset
	void BuildDoll(const DollSettings& doll, ISEXMLBuilder& b)
	{
		b.AddDirective("Doll");
		b.AddStringLiteral("Path", doll.path.c_str());
		b.AddStringLiteral("AssetFolder", doll.assetFolder.c_str());
		b.AddStringLiteral("Body", doll.body.c_str());
		b.OpenListAttribute("Followers");
		for (int32 i = 0; i < doll.followerCount; i++)
		{
			b.AddEscapedStringToList(doll.followers[i].c_str());
		}
		b.CloseListAttribute();
		b.AddStringLiteral("LeftLeg", doll.leftLeg.c_str());
		b.AddStringLiteral("RightLeg", doll.rightLeg.c_str());
		b.AddStringLiteral("LeftArm", doll.leftArm.c_str());
		b.AddStringLiteral("RightArm", doll.rightArm.c_str());
		b.AddStringLiteral("Spine", doll.spine.c_str());
		b.AddStringLiteral("Pelvis", doll.pelvis.c_str());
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
