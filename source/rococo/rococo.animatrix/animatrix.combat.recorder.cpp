// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Rolling zero-allocation combat recorder, SEXML snapshot & loop clip serialization, and SEXML log parser.

#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.maths.h>
#include <rococo.mplat.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.sexml.h>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <math.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>
#include <utility>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Sex::SEXML;

namespace Rococo::Animatrix
{
	namespace
	{
		constexpr cstr COMBAT_LOG_DIR_PING = "!animatrix/combat-logs";
		constexpr cstr COMBAT_LOG_EXT = ".combat.sexml";
		constexpr int32 BONE_CHUNK_SIZE = 32;
		constexpr cstr ROOT_SHIFT_ATTRIBUTES[ROOT_SHIFT_COUNT] =
		{
			"RootShiftCharge",
			"RootShiftChargeBraking",
			"RootShiftTravelClamp",
			"RootShiftApproachStep",
			"RootShiftSeparation",
			"RootShiftFootworkAdvance",
			"RootShiftFootworkRetreat",
			"RootShiftFootworkWeave",
			"RootShiftFootworkVertical",
			"RootShiftStrikeLunge",
			"RootShiftUnarmedDrive",
			"RootShiftRecoveryReturn",
			"RootShiftBalance",
			"RootShiftPosture",
			"RootShiftKickBlend",
			"RootShiftStrafe",
			"RootShiftLocomotion",
			"RootShiftHandoff",
			"RootShiftRagdoll",
			"RootShiftGetUp",
			"RootShiftWeaponRepose",
			"RootShiftResetTeleport"
		};
		constexpr cstr PELVIS_SHIFT_ATTRIBUTES[PELVIS_SHIFT_COUNT] =
		{
			"PelvisShiftPose",
			"PelvisShiftRagdoll",
			"PelvisShiftGetUp",
			"PelvisShiftRecoveryBlend",
			"PelvisShiftStrafe",
			"PelvisShiftLocomotion"
		};

		float SanitizeFloat(float v)
		{
			if (!isfinite(v)) return 0.0f;
			return v == 0.0f ? 0.0f : v;
		}

		void CopyFixedStr(OUT char* dst, size_t cap, cstr src)
		{
			if (!dst || cap == 0) return;
			if (!src)
			{
				dst[0] = 0;
				return;
			}
			size_t i = 0;
			while (src[i] && i + 1 < cap)
			{
				dst[i] = src[i];
				++i;
			}
			dst[i] = 0;
		}

		void EnsureDir(Platform& platform, cstr pingDir)
		{
			WideFilePath sysDir;
			platform.os.installation.ConvertPingPathToSysPath(pingDir, OUT sysDir);
			if (!IO::IsDirectory(sysDir))
			{
				IO::CreateDirectoryFolder(sysDir);
			}
		}

		void AppendFloatAttr(ISEXMLBuilder& b, cstr name, float v)
		{
			char buf[32] = {};
			SafeFormat(buf, "%.5f", (double)SanitizeFloat(v));
			b.AddAtomicAttribute(name, buf);
		}

		void AppendUInt64Attr(ISEXMLBuilder& b, cstr name, uint64 v)
		{
			char buf[32] = {};
			SafeFormat(buf, "%llu", (unsigned long long)v);
			b.AddAtomicAttribute(name, buf);
		}

		cstr CombatPosePathName(int32 path)
		{
			switch ((ECombatPosePath)path)
			{
			case ECombatPosePath::None: return "None";
			case ECombatPosePath::Dead: return "Dead";
			case ECombatPosePath::HitRagdoll: return "HitRagdoll";
			case ECombatPosePath::RagdollWalk: return "RagdollWalk";
			case ECombatPosePath::RagdollRise: return "RagdollRise";
			case ECombatPosePath::Strafe: return "Strafe";
			case ECombatPosePath::StrafeThenGuard: return "StrafeThenGuard";
			case ECombatPosePath::Guard: return "Guard";
			case ECombatPosePath::StrikeRepose: return "StrikeRepose";
			default: return "Unknown";
			}
		}

		void FormatVec3Attr(ISEXMLBuilder& b, cstr name, cr_vec3 v)
		{
			char buf[96] = {};
			SafeFormat(buf, sizeof(buf), "%.5f %.5f %.5f", (double)SanitizeFloat(v.x), (double)SanitizeFloat(v.y), (double)SanitizeFloat(v.z));
			b.AddStringLiteral(name, buf);
		}

		void FormatMatrix(const Matrix4x4& m, OUT char* buf, size_t cap)
		{
			SafeFormat(buf, cap,
				"%.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f %.5f",
				(double)SanitizeFloat(m.row0.x), (double)SanitizeFloat(m.row0.y), (double)SanitizeFloat(m.row0.z), (double)SanitizeFloat(m.row0.w),
				(double)SanitizeFloat(m.row1.x), (double)SanitizeFloat(m.row1.y), (double)SanitizeFloat(m.row1.z), (double)SanitizeFloat(m.row1.w),
				(double)SanitizeFloat(m.row2.x), (double)SanitizeFloat(m.row2.y), (double)SanitizeFloat(m.row2.z), (double)SanitizeFloat(m.row2.w),
				(double)SanitizeFloat(m.row3.x), (double)SanitizeFloat(m.row3.y), (double)SanitizeFloat(m.row3.z), (double)SanitizeFloat(m.row3.w));
		}

		Matrix4x4 ParseMatrixStr(cstr s)
		{
			Matrix4x4 m = Matrix4x4::Identity();
			if (!s || !*s) return m;
			float v[16] = {};
			const char* p = s;
			int32 count = 0;
			while (count < 16 && *p)
			{
				char* endPtr = nullptr;
				float f = strtof(p, &endPtr);
				if (endPtr == p) break;
				v[count++] = SanitizeFloat(f);
				p = endPtr;
			}
			if (count == 16)
			{
				m.row0 = Vec4{ v[0], v[1], v[2], v[3] };
				m.row1 = Vec4{ v[4], v[5], v[6], v[7] };
				m.row2 = Vec4{ v[8], v[9], v[10], v[11] };
				m.row3 = Vec4{ v[12], v[13], v[14], v[15] };
			}
			return m;
		}

		float ParseFloatAttr(const ISEXMLDirective& d, cstr name, float fallback)
		{
			const auto* a = d.FindAttributeByName(name);
			if (!a) return fallback;
			cstr s = AsString(a->Value()).c_str();
			if (!s || !*s) return fallback;
			float val = (float)atof(s);
			return SanitizeFloat(val);
		}

		int32 ParseIntAttr(const ISEXMLDirective& d, cstr name, int32 fallback)
		{
			const auto* a = d.FindAttributeByName(name);
			if (!a) return fallback;
			cstr s = AsString(a->Value()).c_str();
			return (s && *s) ? atoi(s) : fallback;
		}

		uint64 ParseUInt64Attr(const ISEXMLDirective& d, cstr name, uint64 fallback)
		{
			const auto* a = d.FindAttributeByName(name);
			if (!a) return fallback;
			cstr s = AsString(a->Value()).c_str();
			if (!s || !*s) return fallback;
			return (uint64)strtoull(s, nullptr, 10);
		}

		bool ParseBoolAttr(const ISEXMLDirective& d, cstr name, bool fallback)
		{
			const auto* a = d.FindAttributeByName(name);
			if (!a) return fallback;
			cstr s = AsString(a->Value()).c_str();
			if (!s || !*s) return fallback;
			return EqI(s, "true") || EqI(s, "1");
		}

		void ParseStrAttr(const ISEXMLDirective& d, cstr name, OUT char* dst, size_t cap, cstr fallback = "")
		{
			const auto* a = d.FindAttributeByName(name);
			if (!a)
			{
				CopyFixedStr(dst, cap, fallback);
				return;
			}
			CopyFixedStr(dst, cap, AsString(a->Value()).c_str());
		}

		Vec3 ParseVec3Attr(const ISEXMLDirective& d, cstr name)
		{
			Vec3 v{ 0.0f, 0.0f, 0.0f };
			char buf[96] = {};
			ParseStrAttr(d, name, buf, sizeof(buf));
			cstr p = buf;
			float* out[3] = { &v.x, &v.y, &v.z };
			for (int32 i = 0; i < 3; ++i)
			{
				while (*p == ' ' || *p == '\t') ++p;
				char* endPtr = nullptr;
				float fv = strtof(p, &endPtr);
				if (endPtr == p) break;
				*out[i] = SanitizeFloat(fv);
				p = endPtr;
			}
			return v;
		}

		cstr RulesModeName(ECombatRulesMode m)
		{
			return m == ECombatRulesMode::Combat ? "Combat" : "Sport";
		}

		ECombatRulesMode ParseRulesMode(cstr s)
		{
			return (s && EqI(s, "Combat")) ? ECombatRulesMode::Combat : ECombatRulesMode::Sport;
		}

		cstr CombatDummyModeName(ESparringMode m)
		{
			switch (m)
			{
			case ESparringMode::Dummy: return "Dummy";
			case ESparringMode::Opponent: return "Opponent";
			default: return "None";
			}
		}

		ESparringMode ParseDummyMode(cstr s)
		{
			if (!s) return ESparringMode::None;
			if (EqI(s, "Opponent")) return ESparringMode::Opponent;
			if (EqI(s, "Dummy")) return ESparringMode::Dummy;
			return ESparringMode::None;
		}

		void WriteEquipmentDirective(ISEXMLBuilder& b, int32 fighterIdx, const CombatFighterEquipment& eq)
		{
			b.AddDirective("Fighter");
			b.AddAtomicAttribute("Index", fighterIdx);
			b.AddStringLiteral("Doll", eq.dollName);
			b.AddStringLiteral("Weapon", eq.weaponName);
			b.AddStringLiteral("Hairstyle", eq.hairstyle);
			b.AddAtomicAttribute("ShowShirt", eq.showShirt);
			b.AddAtomicAttribute("ShowTrousers", eq.showTrousers);
			b.AddAtomicAttribute("ShowSoles", eq.showSoles);
			b.AddAtomicAttribute("ShowTights", eq.showTights);
			b.AddAtomicAttribute("ShowBodywear", eq.showBodywear);
			b.AddAtomicAttribute("HasMorph", eq.hasMorph);
			if (eq.morphName[0]) b.AddStringLiteral("MorphName", eq.morphName);
			// The reach measured from her body and weapon: arm shoulder to hand, leg hip to ankle, the furthest standing strike, and her step and lunge
			AppendFloatAttr(b, "ArmLength", eq.reachArmLength);
			AppendFloatAttr(b, "LegLength", eq.reachLegLength);
			AppendFloatAttr(b, "StandingReach", eq.reachStanding);
			AppendFloatAttr(b, "StepDistance", eq.reachStep);
			AppendFloatAttr(b, "LungeDistance", eq.reachLunge);
			b.AddAtomicAttribute("ReachMeasured", eq.reachMeasured);

			b.AddAtomicAttribute("ShieldType", (int32)eq.armourSettings.shieldType);
			AppendFloatAttr(b, "ShieldScale", eq.armourSettings.shieldScale);
			b.AddAtomicAttribute("HeadwearType", (int32)eq.armourSettings.headwear.type);
			b.AddAtomicAttribute("ShowCuirass", eq.armourSettings.showCuirass);
			b.AddAtomicAttribute("ShowCuisse", eq.armourSettings.showCuisse);
			b.AddAtomicAttribute("ShowGreave", eq.armourSettings.showGreave);
			b.AddAtomicAttribute("ShowGauntlets", eq.armourSettings.showGauntlets);
			b.AddAtomicAttribute("ShowSabatons", eq.armourSettings.showSabatons);
			b.AddAtomicAttribute("MailType", (int32)eq.armourSettings.mailType);
			b.AddAtomicAttribute("ButtonsSleeveEnds", eq.armourSettings.buttons.sleeveEnds);
			b.AddAtomicAttribute("ButtonsShirtFront", eq.armourSettings.buttons.shirtFront);
			b.AddAtomicAttribute("ButtonsCollar", eq.armourSettings.buttons.collar);
			b.AddAtomicAttribute("ButtonsHalterTop", !eq.armourSettings.buttons.halterAuto && eq.armourSettings.buttons.halterTop);
			b.AddAtomicAttribute("ButtonsHalterAuto", eq.armourSettings.buttons.halterAuto);
			b.AddAtomicAttribute("BodywearClosure", (int32)eq.armourSettings.buttons.bodywearClosure);
			b.AddAtomicAttribute("ZipperMetal", (int32)eq.armourSettings.buttons.zipperMetal);
			AppendFloatAttr(b, "ZipperLengthMm", eq.armourSettings.buttons.zipperLengthMm);
			AppendFloatAttr(b, "ZipperPullPosition", eq.armourSettings.buttons.zipperPullPosition);
			AppendFloatAttr(b, "ZipperToothSizeMm", eq.armourSettings.buttons.zipperToothSizeMm);
			AppendFloatAttr(b, "ButtonSizeMm", eq.armourSettings.buttons.sizeMm);
			AppendFloatAttr(b, "ButtonSpacingMm", eq.armourSettings.buttons.spacingMm);
			b.AddAtomicAttribute("ButtonRed", (int32)eq.armourSettings.buttons.colour.red);
			b.AddAtomicAttribute("ButtonGreen", (int32)eq.armourSettings.buttons.colour.green);
			b.AddAtomicAttribute("ButtonBlue", (int32)eq.armourSettings.buttons.colour.blue);

			b.AddAtomicAttribute("ShirtColour", (int32)eq.shirtSettings.bodyColour);
			AppendFloatAttr(b, "ShirtLength", eq.shirtSettings.lengthBelowWaist);
			AppendFloatAttr(b, "ShirtSleeve", eq.shirtSettings.sleeveLength);

			// The tights and the bodywear as chosen, so a replay dresses each fighter as she was, random outfits included
			const TightsSettings& tg = eq.tightsSettings;
			b.AddAtomicAttribute("TightsStyle", (int32)tg.style);
			b.AddAtomicAttribute("TightsColour", (int32)tg.colour);
			b.AddAtomicAttribute("TightsCustom", tg.useCustomColour);
			b.AddAtomicAttribute("TightsRed", (int32)tg.customColour.red);
			b.AddAtomicAttribute("TightsGreen", (int32)tg.customColour.green);
			b.AddAtomicAttribute("TightsBlue", (int32)tg.customColour.blue);
			AppendFloatAttr(b, "TightsSheerness", tg.sheerness);
			AppendFloatAttr(b, "TightsGloss", tg.gloss);
			AppendFloatAttr(b, "TightsBandHeightMm", tg.waistBandHeightMm);
			AppendFloatAttr(b, "TightsBandThicknessMm", tg.waistBandThicknessMm);
			const BodywearSettings& bw = eq.bodywearSettings;
			b.AddAtomicAttribute("BodywearStyle", (int32)bw.style);
			b.AddAtomicAttribute("BodywearColour", (int32)bw.colour);
			b.AddAtomicAttribute("BodywearCustom", bw.useCustomColour);
			b.AddAtomicAttribute("BodywearRed", (int32)bw.customColour.red);
			b.AddAtomicAttribute("BodywearGreen", (int32)bw.customColour.green);
			b.AddAtomicAttribute("BodywearBlue", (int32)bw.customColour.blue);
			AppendFloatAttr(b, "BodywearSheerness", bw.sheerness);
			AppendFloatAttr(b, "BodywearGloss", bw.gloss);
			AppendFloatAttr(b, "BodywearVCutAngle", bw.vCutAngleDegrees);
			AppendFloatAttr(b, "BodywearBriefHeight", bw.briefHeight);
			AppendFloatAttr(b, "BodywearBackCurve", bw.backCurve);
			AppendFloatAttr(b, "BodywearCupRadius", bw.cupRadius);
			b.AddAtomicAttribute("BodywearMeshTop", (int32)bw.swimsuitMeshTop);
			AppendFloatAttr(b, "BodywearMeshSheerness", bw.meshTopSheerness);
			b.AddAtomicAttribute("LeotardSleeve", (int32)bw.leotardSleeve);
			b.AddAtomicAttribute("LeotardMeshBodysuit", bw.leotardMeshBodysuit ? 1 : 0);
			b.AddAtomicAttribute("LeotardMeshBodysuitSleeves", bw.meshBodysuitSleeves == Apparel::EMeshBodysuitSleeves::Sleeveless ? "Sleeveless" : "Sleeved");
			b.AddAtomicAttribute("MeshBodysuitRed", (int32)bw.meshBodysuitColour.red);
			b.AddAtomicAttribute("MeshBodysuitGreen", (int32)bw.meshBodysuitColour.green);
			b.AddAtomicAttribute("MeshBodysuitBlue", (int32)bw.meshBodysuitColour.blue);
			AppendFloatAttr(b, "MeshBodysuitSheerness", bw.meshBodysuitSheerness);
			AppendFloatAttr(b, "MeshBodysuitGloss", bw.meshBodysuitGloss);
			AppendFloatAttr(b, "MeshBodysuitThickness", bw.meshBodysuitThicknessMm);
			b.AddAtomicAttribute("LeotardNeckline", (int32)bw.leotardNeckline);
			AppendFloatAttr(b, "BodywearExtrusionMm", bw.extrusionMm);

			b.AddAtomicAttribute("TrousersColour", (int32)eq.trousersSettings.colour);
			b.AddAtomicAttribute("TrousersLength", (int32)eq.trousersSettings.length);

			b.AddAtomicAttribute("ShoeStyle", (int32)eq.solesSettings.upperStyle);
			AppendFloatAttr(b, "BootHeight", eq.solesSettings.bootHeight);
			AppendFloatAttr(b, "HeelElevation", eq.solesSettings.heelElevation);
			AppendFloatAttr(b, "HeelSlope", eq.solesSettings.heelSlope);

			if (eq.hasMorph)
			{
				b.AddDirective("Morph");
				b.AddAtomicAttribute("WaistNipPct", eq.morphSettings.waistNipPercent);
				AppendFloatAttr(b, "WaistNipAbove", eq.morphSettings.waistNipAbove);
				AppendFloatAttr(b, "WaistNipBelow", eq.morphSettings.waistNipBelow);
				AppendFloatAttr(b, "UpperLegLen", eq.morphSettings.upperLegLengthen);
				AppendFloatAttr(b, "LowerLegLen", eq.morphSettings.lowerLegLengthen);
				AppendFloatAttr(b, "Bulk", eq.morphSettings.bulk);
				AppendFloatAttr(b, "TorsoLen", eq.morphSettings.torsoLength);
				AppendFloatAttr(b, "ArmSize", eq.morphSettings.armSize);
				AppendFloatAttr(b, "HeadSize", eq.morphSettings.headSize);
				AppendFloatAttr(b, "LegSize", eq.morphSettings.legSize);
				AppendFloatAttr(b, "TShape", eq.morphSettings.tShape);
				b.CloseDirective();
			}

			b.CloseDirective();
		}

		void ParseEquipmentDirective(const ISEXMLDirective& d, OUT int32& outFighterIdx, OUT CombatFighterEquipment& eq)
		{
			eq = CombatFighterEquipment{};
			outFighterIdx = clamp(ParseIntAttr(d, "Index", 0), 0, COMBAT_LOG_MAX_FIGHTERS - 1);
			ParseStrAttr(d, "Doll", eq.dollName, sizeof(eq.dollName));
			ParseStrAttr(d, "Weapon", eq.weaponName, sizeof(eq.weaponName));
			ParseStrAttr(d, "Hairstyle", eq.hairstyle, sizeof(eq.hairstyle));
			eq.showShirt = ParseBoolAttr(d, "ShowShirt", false);
			eq.showTrousers = ParseBoolAttr(d, "ShowTrousers", false);
			eq.showSoles = ParseBoolAttr(d, "ShowSoles", false);
			eq.showTights = ParseBoolAttr(d, "ShowTights", false);
			eq.showBodywear = ParseBoolAttr(d, "ShowBodywear", false);
			eq.hasMorph = ParseBoolAttr(d, "HasMorph", false);
			// Kept so that a loop clip saved from a loaded log still carries the morph name and the reach of each fighter
			ParseStrAttr(d, "MorphName", eq.morphName, sizeof(eq.morphName));
			eq.reachArmLength = max(0.0f, ParseFloatAttr(d, "ArmLength", 0.0f));
			eq.reachLegLength = max(0.0f, ParseFloatAttr(d, "LegLength", 0.0f));
			eq.reachStanding = max(0.0f, ParseFloatAttr(d, "StandingReach", 0.0f));
			eq.reachStep = max(0.0f, ParseFloatAttr(d, "StepDistance", 0.0f));
			eq.reachLunge = max(0.0f, ParseFloatAttr(d, "LungeDistance", 0.0f));
			eq.reachMeasured = ParseBoolAttr(d, "ReachMeasured", false);

			eq.armourSettings.shieldType = (ArmourSettings::EShieldType)ParseIntAttr(d, "ShieldType", 0);
			eq.armourSettings.shieldScale = clamp(ParseFloatAttr(d, "ShieldScale", 1.0f), 0.5f, 2.0f);
			eq.armourSettings.headwear.type = (EHeadwearType)ParseIntAttr(d, "HeadwearType", 0);
			eq.armourSettings.showCuirass = ParseBoolAttr(d, "ShowCuirass", false);
			eq.armourSettings.showCuisse = ParseBoolAttr(d, "ShowCuisse", false);
			eq.armourSettings.showGreave = ParseBoolAttr(d, "ShowGreave", false);
			eq.armourSettings.showGauntlets = ParseBoolAttr(d, "ShowGauntlets", false);
			eq.armourSettings.showSabatons = ParseBoolAttr(d, "ShowSabatons", false);
			eq.armourSettings.mailType = (ArmourSettings::EMailType)ParseIntAttr(d, "MailType", 0);
		eq.armourSettings.buttons.sleeveEnds = ParseBoolAttr(d, "ButtonsSleeveEnds", false);
		eq.armourSettings.buttons.shirtFront = ParseBoolAttr(d, "ButtonsShirtFront", false);
		eq.armourSettings.buttons.collar = ParseBoolAttr(d, "ButtonsCollar", false);
		eq.armourSettings.buttons.halterTop = ParseBoolAttr(d, "ButtonsHalterTop", false);
		// Recordings made before Auto existed saved false by default; those load as Auto
		eq.armourSettings.buttons.halterAuto = ParseBoolAttr(d, "ButtonsHalterAuto", !eq.armourSettings.buttons.halterTop);
		int32 legacyClosure = eq.armourSettings.buttons.halterAuto ? (int32)ArmourSettings::EBodywearClosure::Auto
			: (eq.armourSettings.buttons.halterTop ? (int32)ArmourSettings::EBodywearClosure::Buttons : (int32)ArmourSettings::EBodywearClosure::None);
		eq.armourSettings.buttons.bodywearClosure = (ArmourSettings::EBodywearClosure)clamp(ParseIntAttr(d, "BodywearClosure", legacyClosure), 0, 3);
		eq.armourSettings.buttons.zipperMetal = (ArmourSettings::EZipperMetal)clamp(ParseIntAttr(d, "ZipperMetal", (int32)eq.armourSettings.buttons.zipperMetal), 0, 2);
		eq.armourSettings.buttons.zipperLengthMm = clamp(ParseFloatAttr(d, "ZipperLengthMm", eq.armourSettings.buttons.zipperLengthMm), 60.0f, 450.0f);
		eq.armourSettings.buttons.zipperPullPosition = clamp(ParseFloatAttr(d, "ZipperPullPosition", eq.armourSettings.buttons.zipperPullPosition), 0.0f, 1.0f);
		eq.armourSettings.buttons.zipperToothSizeMm = clamp(ParseFloatAttr(d, "ZipperToothSizeMm", eq.armourSettings.buttons.zipperToothSizeMm), 2.0f, 8.0f);
		eq.armourSettings.buttons.sizeMm = clamp(ParseFloatAttr(d, "ButtonSizeMm", eq.armourSettings.buttons.sizeMm), 4.0f, 30.0f);
		eq.armourSettings.buttons.spacingMm = clamp(ParseFloatAttr(d, "ButtonSpacingMm", eq.armourSettings.buttons.spacingMm), 6.0f, 80.0f);
		eq.armourSettings.buttons.colour.red = (uint8)clamp(ParseIntAttr(d, "ButtonRed", eq.armourSettings.buttons.colour.red), 0, 255);
		eq.armourSettings.buttons.colour.green = (uint8)clamp(ParseIntAttr(d, "ButtonGreen", eq.armourSettings.buttons.colour.green), 0, 255);
		eq.armourSettings.buttons.colour.blue = (uint8)clamp(ParseIntAttr(d, "ButtonBlue", eq.armourSettings.buttons.colour.blue), 0, 255);

			eq.shirtSettings.bodyColour = (EGarmentColour)ParseIntAttr(d, "ShirtColour", (int32)eq.shirtSettings.bodyColour);
			eq.shirtSettings.lengthBelowWaist = ParseFloatAttr(d, "ShirtLength", eq.shirtSettings.lengthBelowWaist);
			eq.shirtSettings.sleeveLength = ParseFloatAttr(d, "ShirtSleeve", eq.shirtSettings.sleeveLength);

			// Logs saved before the outfits were written have none of these, and keep the default tights and bodywear
			TightsSettings& tg = eq.tightsSettings;
			tg.style = (ETightsStyle)clamp(ParseIntAttr(d, "TightsStyle", (int32)tg.style), 0, 1);
			tg.colour = (EGarmentColour)ParseIntAttr(d, "TightsColour", (int32)tg.colour);
			tg.useCustomColour = ParseBoolAttr(d, "TightsCustom", tg.useCustomColour);
			tg.customColour = RGBAb{ (uint8)clamp(ParseIntAttr(d, "TightsRed", tg.customColour.red), 0, 255), (uint8)clamp(ParseIntAttr(d, "TightsGreen", tg.customColour.green), 0, 255), (uint8)clamp(ParseIntAttr(d, "TightsBlue", tg.customColour.blue), 0, 255), 255 };
			tg.sheerness = clamp(ParseFloatAttr(d, "TightsSheerness", tg.sheerness), 0.0f, 1.0f);
			tg.gloss = clamp(ParseFloatAttr(d, "TightsGloss", tg.gloss), 0.0f, 1.0f);
			tg.waistBandHeightMm = clamp(ParseFloatAttr(d, "TightsBandHeightMm", tg.waistBandHeightMm), 10.0f, 60.0f);
			tg.waistBandThicknessMm = clamp(ParseFloatAttr(d, "TightsBandThicknessMm", tg.waistBandThicknessMm), 0.5f, 5.0f);
			BodywearSettings& bw = eq.bodywearSettings;
			bw.style = (EBodywearStyle)clamp(ParseIntAttr(d, "BodywearStyle", (int32)bw.style), 0, (int32)EBodywearStyle::Count - 1);
			bw.colour = (EGarmentColour)ParseIntAttr(d, "BodywearColour", (int32)bw.colour);
			bw.useCustomColour = ParseBoolAttr(d, "BodywearCustom", bw.useCustomColour);
			bw.customColour = RGBAb{ (uint8)clamp(ParseIntAttr(d, "BodywearRed", bw.customColour.red), 0, 255), (uint8)clamp(ParseIntAttr(d, "BodywearGreen", bw.customColour.green), 0, 255), (uint8)clamp(ParseIntAttr(d, "BodywearBlue", bw.customColour.blue), 0, 255), 255 };
			bw.sheerness = clamp(ParseFloatAttr(d, "BodywearSheerness", bw.sheerness), 0.0f, 1.0f);
			bw.gloss = clamp(ParseFloatAttr(d, "BodywearGloss", bw.gloss), 0.0f, 1.0f);
			bw.vCutAngleDegrees = clamp(ParseFloatAttr(d, "BodywearVCutAngle", bw.vCutAngleDegrees), 30.0f, 60.0f);
			bw.briefHeight = clamp(ParseFloatAttr(d, "BodywearBriefHeight", bw.briefHeight), 0.45f, 1.15f);
			bw.backCurve = clamp(ParseFloatAttr(d, "BodywearBackCurve", bw.backCurve), 0.0f, 1.0f);
			bw.cupRadius = clamp(ParseFloatAttr(d, "BodywearCupRadius", bw.cupRadius), 0.1f, 0.35f);
			bw.swimsuitMeshTop = (ESwimsuitMeshTop)clamp(ParseIntAttr(d, "BodywearMeshTop", (int32)bw.swimsuitMeshTop), 0, (int32)ESwimsuitMeshTop::Count - 1);
			bw.meshTopSheerness = clamp(ParseFloatAttr(d, "BodywearMeshSheerness", bw.meshTopSheerness), 0.0f, 1.0f);
			int32 rawSleeve = ParseIntAttr(d, "LeotardSleeve", (int32)bw.leotardSleeve);
			if (rawSleeve == 4)
			{
				bw.leotardSleeve = ELeotardSleeve::Long;
				bw.leotardMeshBodysuit = true;
			}
			else
			{
				bw.leotardSleeve = (ELeotardSleeve)clamp(rawSleeve, 0, (int32)ELeotardSleeve::Count - 1);
			}
			bw.leotardMeshBodysuit = ParseIntAttr(d, "LeotardMeshBodysuit", bw.leotardMeshBodysuit ? 1 : 0) != 0;
			bw.meshBodysuitSleeves = Apparel::EMeshBodysuitSleeves::Sleeved; // Older recordings covered the whole arms
			const auto* meshSleeves = d.FindAttributeByName("LeotardMeshBodysuitSleeves");
			if (meshSleeves)
			{
				cstr meshSleeveName = AsString(meshSleeves->Value()).c_str();
				if (meshSleeveName && strcmp(meshSleeveName, "Sleeveless") == 0) bw.meshBodysuitSleeves = Apparel::EMeshBodysuitSleeves::Sleeveless;
			}
			eq.hasMeshBodysuitColour = d.FindAttributeByName("MeshBodysuitRed") != nullptr;
			bw.meshBodysuitColour = RGBAb{ (uint8)clamp(ParseIntAttr(d, "MeshBodysuitRed", bw.meshBodysuitColour.red), 0, 255), (uint8)clamp(ParseIntAttr(d, "MeshBodysuitGreen", bw.meshBodysuitColour.green), 0, 255), (uint8)clamp(ParseIntAttr(d, "MeshBodysuitBlue", bw.meshBodysuitColour.blue), 0, 255), 255 };
			bw.meshBodysuitSheerness = clamp(ParseFloatAttr(d, "MeshBodysuitSheerness", bw.meshBodysuitSheerness), 0.0f, 1.0f);
			bw.meshBodysuitGloss = clamp(ParseFloatAttr(d, "MeshBodysuitGloss", bw.meshBodysuitGloss), 0.0f, 1.0f);
			bw.meshBodysuitThicknessMm = clamp(ParseFloatAttr(d, "MeshBodysuitThickness", 0.0f), 0.0f, 5.0f);
			bw.leotardNeckline = (ELeotardNeckline)clamp(ParseIntAttr(d, "LeotardNeckline", (int32)bw.leotardNeckline), 0, (int32)ELeotardNeckline::Count - 1);
			bw.extrusionMm = clamp(ParseFloatAttr(d, "BodywearExtrusionMm", bw.extrusionMm), 0.0f, 3.0f);

			eq.trousersSettings.colour = (EGarmentColour)ParseIntAttr(d, "TrousersColour", (int32)eq.trousersSettings.colour);
			eq.trousersSettings.length = (ETrousersLength)ParseIntAttr(d, "TrousersLength", (int32)eq.trousersSettings.length);

			eq.solesSettings.upperStyle = (EShoeUpperStyle)ParseIntAttr(d, "ShoeStyle", (int32)eq.solesSettings.upperStyle);
			eq.solesSettings.bootHeight = ParseFloatAttr(d, "BootHeight", eq.solesSettings.bootHeight);
			eq.solesSettings.heelElevation = ParseFloatAttr(d, "HeelElevation", eq.solesSettings.heelElevation);
			// Older logs have no HeelSlope. Leaving the default keeps the gait those logs already replayed with
			eq.solesSettings.heelSlope = clamp(ParseFloatAttr(d, "HeelSlope", eq.solesSettings.heelSlope), 5.0f, 45.0f);

			for (size_t i = 0; i < d.NumberOfChildren(); ++i)
			{
				auto& ch = d.GetChild(i);
				if (EqI(ch.FQName(), "Morph"))
				{
					eq.hasMorph = true;
					eq.morphSettings.waistNipPercent = clamp(ParseIntAttr(ch, "WaistNipPct", 0), 0, 10); // Old logs above 10% become 10%
					eq.morphSettings.waistNipAbove = ParseFloatAttr(ch, "WaistNipAbove", 0.14f);
					eq.morphSettings.waistNipBelow = ParseFloatAttr(ch, "WaistNipBelow", 0.12f);
					eq.morphSettings.upperLegLengthen = ParseFloatAttr(ch, "UpperLegLen", 0.0f);
					eq.morphSettings.lowerLegLengthen = ParseFloatAttr(ch, "LowerLegLen", 0.0f);
					eq.morphSettings.bulk = ParseFloatAttr(ch, "Bulk", 1.0f);
					eq.morphSettings.torsoLength = ParseFloatAttr(ch, "TorsoLen", 1.0f);
					eq.morphSettings.armSize = ParseFloatAttr(ch, "ArmSize", 1.0f);
					eq.morphSettings.headSize = ParseFloatAttr(ch, "HeadSize", 1.0f);
					eq.morphSettings.legSize = ParseFloatAttr(ch, "LegSize", 1.0f);
					eq.morphSettings.tShape = ParseFloatAttr(ch, "TShape", 0.0f);
				}
			}
		}

		size_t EstimateSEXMLBytes(int32 frameCount, int32 fighterCount, int32 boneCount)
		{
			size_t perFighter = 1100u + (size_t)boneCount * 62u;
			size_t perFrame = 180u + (size_t)fighterCount * perFighter;
			return 16384u + (size_t)frameCount * perFrame;
		}

		// The date and time in a saved SEXML file name: DD_MM_YY-HH-MM-SS, local time, two digits each
		void FormatDateStamp(const struct tm& t, OUT char* outStamp, size_t cap)
		{
			SafeFormat(outStamp, cap, "%02d_%02d_%02d-%02d-%02d-%02d",
				t.tm_mday, t.tm_mon + 1, (t.tm_year + 1900) % 100,
				t.tm_hour, t.tm_min, t.tm_sec);
		}

		bool IsDigits(cstr s, size_t n)
		{
			for (size_t i = 0; i < n; i++)
			{
				if (s[i] < '0' || s[i] > '9') return false;
			}
			return true;
		}

		// Rewrites an old date, YYYYMMDD_HHMMSS, at the start of the part of a log name after "combat_", in the new form DD_MM_YY-HH-MM-SS.
		// A name already in the new form, or with no date, is left as it is
		void RewriteOldDateInStem(IN OUT char* stem, size_t cap)
		{
			cstr prefix = "combat_";
			size_t prefixLen = strlen(prefix);
			if (strncmp(stem, prefix, prefixLen) != 0) return;
			cstr d = stem + prefixLen;
			if (strlen(d) < 15 || !IsDigits(d, 8) || d[8] != '_' || !IsDigits(d + 9, 6)) return;
			char stamp[32] = {};
			SafeFormat(stamp, "%c%c_%c%c_%c%c-%c%c-%c%c-%c%c", d[6], d[7], d[4], d[5], d[2], d[3], d[9], d[10], d[11], d[12], d[13], d[14]);
			char rest[128] = {};
			SafeFormat(rest, "%s", d + 15);
			SafeFormat(stem, cap, "%s%s%s", prefix, stamp, rest);
		}

		void FormatTimestampFileName(Platform& platform, OUT char* outFileName, size_t cap)
		{
			auto now = std::chrono::system_clock::now();
			time_t tt = std::chrono::system_clock::to_time_t(now);
			struct tm tmNow = {};
#ifdef _WIN32
			localtime_s(&tmNow, &tt);
#else
			localtime_r(&tt, &tmNow);
#endif
			char stamp[32] = {};
			FormatDateStamp(tmNow, OUT stamp, sizeof(stamp));
			char stem[64] = {};
			SafeFormat(stem, "combat_%s", stamp);

			for (int32 suffix = 0; suffix < 100; ++suffix)
			{
				if (suffix == 0)
					SafeFormat(outFileName, cap, "%s%s", stem, COMBAT_LOG_EXT);
				else
					SafeFormat(outFileName, cap, "%s_%02d%s", stem, suffix, COMBAT_LOG_EXT);

				char pingPath[256] = {};
				SafeFormat(pingPath, "%s/%s", COMBAT_LOG_DIR_PING, outFileName);
				WideFilePath sysPath;
				platform.os.installation.ConvertPingPathToSysPath(pingPath, OUT sysPath);
				if (!IO::IsFileExistant(sysPath)) return;
			}
		}

		void ExtractLogStem(cstr fileName, OUT char* outStem, size_t cap)
		{
			if (!outStem || cap == 0) return;
			CopyFixedStr(outStem, cap, fileName ? fileName : "combat");
			size_t len = strlen(outStem);
			size_t extLen = strlen(COMBAT_LOG_EXT);
			if (len > extLen && EqI(outStem + len - extLen, COMBAT_LOG_EXT))
			{
				outStem[len - extLen] = 0;
			}
			else
			{
				for (size_t i = len; i > 0; --i)
				{
					if (outStem[i - 1] == '.')
					{
						outStem[i - 1] = 0;
						break;
					}
				}
			}
			if (!outStem[0]) CopyFixedStr(outStem, cap, "combat");
		}

		void FormatLoopClipFileName(Platform& platform, cstr sourceFileName, uint64 startFrameIdx, uint64 endFrameIdx, OUT char* outFileName, size_t cap)
		{
			char stem[128] = {};
			ExtractLogStem(sourceFileName, OUT stem, sizeof(stem));
			RewriteOldDateInStem(stem, sizeof(stem));

			for (int32 suffix = 0; suffix < 100; ++suffix)
			{
				if (suffix == 0)
					SafeFormat(outFileName, cap, "%s_f%llu-%llu%s", stem, (unsigned long long)startFrameIdx, (unsigned long long)endFrameIdx, COMBAT_LOG_EXT);
				else
					SafeFormat(outFileName, cap, "%s_f%llu-%llu_%02d%s", stem, (unsigned long long)startFrameIdx, (unsigned long long)endFrameIdx, suffix, COMBAT_LOG_EXT);

				if (sourceFileName && EqI(outFileName, sourceFileName)) continue;

				char pingPath[256] = {};
				SafeFormat(pingPath, "%s/%s", COMBAT_LOG_DIR_PING, outFileName);
				WideFilePath sysPath;
				platform.os.installation.ConvertPingPathToSysPath(pingPath, OUT sysPath);
				if (!IO::IsFileExistant(sysPath)) return;
			}
		}

		bool WriteTextToCombatLogFile(Platform& platform, cstr fileName, const std::vector<char>& text, OUT char* outStatus, size_t outStatusCapacity)
		{
			try
			{
				EnsureDir(platform, COMBAT_LOG_DIR_PING);
				char pingPath[256] = {};
				SafeFormat(pingPath, "%s/%s", COMBAT_LOG_DIR_PING, fileName);
				WideFilePath sysPath;
				platform.os.installation.ConvertPingPathToSysPath(pingPath, OUT sysPath);
				size_t len = text.empty() ? 0 : text.size();
				if (len > 0 && text[len - 1] == 0) --len;
				IO::SaveBinaryFile(sysPath, reinterpret_cast<const uint8*>(text.data()), len);
				return true;
			}
			catch (IException& ex)
			{
				if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Failed to save combat log: %s", ex.Message());
				return false;
			}
		}

		size_t AlignUp16(size_t n)
		{
			return (n + 15u) & ~size_t(15u);
		}

		class CombatRecorder final : public ICombatRecorder
		{
			bool isRecording = false;
			int32 bufferMB = 16;
			uint8* buffer = nullptr;
			size_t capacityBytes = 0;

			CombatSessionHeader sessionHeader;
			CombatFighterEquipment lastEquip[COMBAT_LOG_MAX_FIGHTERS];

			CombatEquipChangeEvent* equipEvents = nullptr;
			int32 equipEventCount = 0;

			uint8* frameRegion = nullptr;
			std::vector<CombatEffectEvent> effectEvents; // Combat effect events of the frames held, in frame order
			size_t slotStride = 0;
			int32 maxFrames = 0;
			int32 frameCount = 0;
			uint64 totalFramesCaptured = 0;
			double simTime = 0.0;
			double heldSeconds = 0.0;

			uint8* SlotPtr(int32 slotIdx) const
			{
				return frameRegion + (size_t)slotIdx * slotStride;
			}

			CombatFrameHeader* SlotHeader(int32 slotIdx) const
			{
				return reinterpret_cast<CombatFrameHeader*>(SlotPtr(slotIdx));
			}

			CombatFighterFrame* SlotFighters(int32 slotIdx) const
			{
				return reinterpret_cast<CombatFighterFrame*>(SlotPtr(slotIdx) + AlignUp16(sizeof(CombatFrameHeader)));
			}

			CombatBonePose* SlotBones(int32 slotIdx) const
			{
				return reinterpret_cast<CombatBonePose*>(
					SlotPtr(slotIdx) + AlignUp16(sizeof(CombatFrameHeader)) + AlignUp16(sizeof(CombatFighterFrame) * COMBAT_LOG_MAX_FIGHTERS));
			}

		public:
			~CombatRecorder()
			{
				Stop();
			}

			bool Start(int32 capacityMB, const CombatSessionHeader& header, OUT char* outStatus, size_t outStatusCapacity) override
			{
				Stop();

				int32 mb = clamp(capacityMB, 1, 1024);
				size_t bytes = (size_t)mb * 1024u * 1024u;

				int32 boneCount = clamp(header.boneCount, 0, COMBAT_LOG_MAX_BONES);
				size_t equipBytes = AlignUp16(sizeof(CombatEquipChangeEvent) * COMBAT_LOG_MAX_EQUIP_EVENTS);
				size_t hdrBytes = AlignUp16(sizeof(CombatFrameHeader));
				size_t fighterBytes = AlignUp16(sizeof(CombatFighterFrame) * COMBAT_LOG_MAX_FIGHTERS);
				size_t boneBytes = AlignUp16(sizeof(CombatBonePose) * (size_t)COMBAT_LOG_MAX_FIGHTERS * (size_t)max(1, boneCount));
				size_t stride = AlignUp16(hdrBytes + fighterBytes + boneBytes);

				if (bytes <= equipBytes + stride * 2u)
				{
					if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Buffer size (%d MB) is too small for combat frames.", mb);
					return false;
				}

				uint8* mem = new (std::nothrow) uint8[bytes];
				if (!mem)
				{
					if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Failed to allocate %d MB for combat recorder.", mb);
					return false;
				}

				buffer = mem;
				capacityBytes = bytes;
				bufferMB = mb;
				sessionHeader = header;
				sessionHeader.boneCount = boneCount;
				for (int32 f = 0; f < COMBAT_LOG_MAX_FIGHTERS; ++f)
				{
					lastEquip[f] = header.fighters[f];
				}

				equipEvents = reinterpret_cast<CombatEquipChangeEvent*>(buffer);
				equipEventCount = 0;
				effectEvents.clear();
				frameRegion = buffer + equipBytes;
				slotStride = stride;
				maxFrames = (int32)((bytes - equipBytes) / stride);
				frameCount = 0;
				totalFramesCaptured = 0;
				simTime = 0.0;
				heldSeconds = 0.0;
				isRecording = true;

				if (outStatus && outStatusCapacity > 0)
				{
					SafeFormat(outStatus, outStatusCapacity, "Recording (%d MB, max %d frames, ~%.1f s at 60 fps)", mb, maxFrames, (double)maxFrames / 60.0);
				}
				return true;
			}

			void Stop() override
			{
				delete[] buffer;
				buffer = nullptr;
				equipEvents = nullptr;
				frameRegion = nullptr;
				capacityBytes = 0;
				slotStride = 0;
				maxFrames = 0;
				frameCount = 0;
				equipEventCount = 0;
				totalFramesCaptured = 0;
				simTime = 0.0;
				heldSeconds = 0.0;
				isRecording = false;
			}

			bool IsRecording() const override
			{
				return isRecording;
			}

			void RecordFrame(
				float dt,
				int32 fighterCount,
				const CombatFighterFrame fighters[COMBAT_LOG_MAX_FIGHTERS],
				const CombatBonePose* fighterBones[COMBAT_LOG_MAX_FIGHTERS],
				const CombatFighterEquipment currentEquip[COMBAT_LOG_MAX_FIGHTERS]) override
			{
				if (!isRecording || !buffer || maxFrames <= 0) return;

				float safeDt = SanitizeFloat(dt);
				if (safeDt < 0.0f) safeDt = 0.0f;

				uint64 frameIndex = totalFramesCaptured;
				int32 slotIdx = (int32)(frameIndex % (uint64)maxFrames);

				// Subtract overwritten slot's dt from heldSeconds when ring wraps
				if (frameCount >= maxFrames)
				{
					heldSeconds -= (double)SlotHeader(slotIdx)->dt;
					if (heldSeconds < 0.0) heldSeconds = 0.0;
				}

				// Record equipment changes into pre-allocated region (zero heap allocation)
				int32 clampedFighters = clamp(fighterCount, 1, COMBAT_LOG_MAX_FIGHTERS);
				for (int32 f = 0; f < clampedFighters; ++f)
				{
					if (memcmp(&lastEquip[f], &currentEquip[f], sizeof(CombatFighterEquipment)) != 0)
					{
						if (equipEventCount < COMBAT_LOG_MAX_EQUIP_EVENTS)
						{
							equipEvents[equipEventCount].frameIndex = frameIndex;
							equipEvents[equipEventCount].fighterIndex = f;
							equipEvents[equipEventCount].equip = currentEquip[f];
							++equipEventCount;
						}
						memcpy(&lastEquip[f], &currentEquip[f], sizeof(CombatFighterEquipment));
					}
				}

				CombatFrameHeader* hdr = SlotHeader(slotIdx);
				hdr->frameIndex = frameIndex;
				hdr->dt = safeDt;
				hdr->simTime = (float)simTime;
				hdr->fighterCount = clampedFighters;

				CombatFighterFrame* dstFighters = SlotFighters(slotIdx);
				for (int32 f = 0; f < COMBAT_LOG_MAX_FIGHTERS; ++f)
				{
					dstFighters[f] = fighters[f];
				}

				CombatBonePose* dstBones = SlotBones(slotIdx);
				int32 nBones = sessionHeader.boneCount;
				for (int32 f = 0; f < COMBAT_LOG_MAX_FIGHTERS; ++f)
				{
					CombatBonePose* fighterDst = dstBones + (size_t)f * (size_t)nBones;
					if (fighterBones[f] && nBones > 0)
					{
						memcpy(fighterDst, fighterBones[f], sizeof(CombatBonePose) * (size_t)nBones);
					}
					else if (nBones > 0)
					{
						for (int32 b = 0; b < nBones; ++b)
						{
							fighterDst[b] = CombatBonePose{};
						}
					}
				}

				totalFramesCaptured++;
				if (frameCount < maxFrames) frameCount++;
				simTime += (double)safeDt;
				heldSeconds += (double)safeDt;
			}

			void RecordEffectEvents(const CombatEffectEvent* events, int32 count) override
			{
				if (!isRecording || totalFramesCaptured == 0 || !events) return;
				constexpr size_t MAX_RECORDED_EFFECT_EVENTS = 65536; // Older events are dropped past this, far more than a fight makes
				uint64 frameIndex = totalFramesCaptured - 1;
				for (int32 i = 0; i < count; i++)
				{
					CombatEffectEvent e = events[i];
					e.frameIndex = frameIndex;
					effectEvents.push_back(e);
				}
				if (effectEvents.size() > MAX_RECORDED_EFFECT_EVENTS)
				{
					effectEvents.erase(effectEvents.begin(), effectEvents.begin() + (effectEvents.size() - MAX_RECORDED_EFFECT_EVENTS));
				}
				// Drop events of frames the ring has overwritten
				if (frameCount > 0)
				{
					int32 startSlot = (totalFramesCaptured > (uint64)maxFrames) ? (int32)(totalFramesCaptured % (uint64)maxFrames) : 0;
					uint64 oldest = SlotHeader(startSlot)->frameIndex;
					size_t drop = 0;
					while (drop < effectEvents.size() && effectEvents[drop].frameIndex < oldest) drop++;
					if (drop > 0) effectEvents.erase(effectEvents.begin(), effectEvents.begin() + drop);
				}
			}

			bool SnapshotToSEXML(Platform& platform, OUT char* outSavedFileName, size_t outFileNameCapacity, OUT char* outStatus, size_t outStatusCapacity) override
			{
				if (!isRecording || !buffer)
				{
					if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Not recording.");
					return false;
				}
				if (frameCount <= 0)
				{
					if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "No combat frames recorded yet.");
					return false;
				}

				size_t estBytes = EstimateSEXMLBytes(frameCount, COMBAT_LOG_MAX_FIGHTERS, sessionHeader.boneCount);
				if (estBytes > COMBAT_LOG_MAX_SEXML_BYTES)
				{
					if (outStatus && outStatusCapacity > 0)
					{
						SafeFormat(outStatus, outStatusCapacity,
							"Recording has %d frames (~%.0f MB SEXML), exceeding the 256 MB SEXML limit. Recording kept; lower buffer size for SEXML export.",
							frameCount, (double)estBytes / (1024.0 * 1024.0));
					}
					return false;
				}

				int32 startSlot = (totalFramesCaptured > (uint64)maxFrames) ? (int32)(totalFramesCaptured % (uint64)maxFrames) : 0;
				uint64 oldestFrameIdx = SlotHeader(startSlot)->frameIndex;

				// Resolve equipment state at oldestFrameIdx (in case ring wrapped past early change events)
				CombatSessionHeader exportHeader = sessionHeader;
				std::vector<CombatEquipChangeEvent> exportChanges;
				for (int32 i = 0; i < equipEventCount; ++i)
				{
					const auto& ev = equipEvents[i];
					if (ev.frameIndex <= oldestFrameIdx)
					{
						if (ev.fighterIndex >= 0 && ev.fighterIndex < COMBAT_LOG_MAX_FIGHTERS)
						{
							exportHeader.fighters[ev.fighterIndex] = ev.equip;
						}
					}
					else
					{
						exportChanges.push_back(ev);
					}
				}

				std::vector<CombatFrameHeader> orderedFrames;
				std::vector<CombatFighterFrame> orderedFighters;
				std::vector<CombatBonePose> orderedBones;
				try
				{
					orderedFrames.resize((size_t)frameCount);
					orderedFighters.resize((size_t)frameCount * COMBAT_LOG_MAX_FIGHTERS);
					orderedBones.resize((size_t)frameCount * COMBAT_LOG_MAX_FIGHTERS * (size_t)max(1, sessionHeader.boneCount));
				}
				catch (...)
				{
					if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Out of memory while preparing SEXML snapshot. Recording kept.");
					return false;
				}

				int32 nBones = sessionHeader.boneCount;
				for (int32 i = 0; i < frameCount; ++i)
				{
					int32 slot = (startSlot + i) % maxFrames;
					orderedFrames[(size_t)i] = *SlotHeader(slot);
					const CombatFighterFrame* sf = SlotFighters(slot);
					for (int32 f = 0; f < COMBAT_LOG_MAX_FIGHTERS; ++f)
					{
						orderedFighters[(size_t)i * COMBAT_LOG_MAX_FIGHTERS + (size_t)f] = sf[f];
					}
					if (nBones > 0)
					{
						const CombatBonePose* sb = SlotBones(slot);
						CombatBonePose* db = orderedBones.data() + (size_t)i * COMBAT_LOG_MAX_FIGHTERS * (size_t)nBones;
						memcpy(db, sb, sizeof(CombatBonePose) * COMBAT_LOG_MAX_FIGHTERS * (size_t)nBones);
					}
				}

				std::vector<char> sexmlText;
				if (!SerializeCombatLogToSEXML(
					exportHeader,
					exportChanges.empty() ? nullptr : exportChanges.data(),
					(int32)exportChanges.size(),
					orderedFrames.data(),
					orderedFighters.data(),
					nBones > 0 ? orderedBones.data() : nullptr,
					frameCount,
					OUT sexmlText,
					outStatus,
					outStatusCapacity,
					effectEvents.empty() ? nullptr : effectEvents.data(),
					(int32)effectEvents.size()))
				{
					return false;
				}

				char fileName[160] = {};
				FormatTimestampFileName(platform, OUT fileName, sizeof(fileName));
				if (!WriteTextToCombatLogFile(platform, fileName, sexmlText, outStatus, outStatusCapacity))
				{
					return false;
				}

				int32 savedFrames = frameCount;
				double savedMB = (double)sexmlText.size() / (1024.0 * 1024.0);
				if (outSavedFileName && outFileNameCapacity > 0) CopyFixedStr(outSavedFileName, outFileNameCapacity, fileName);
				if (outStatus && outStatusCapacity > 0)
				{
					SafeFormat(outStatus, outStatusCapacity, "Saved %s (%d frames, %.2f MB)", fileName, savedFrames, savedMB);
				}

				// Free buffer only after a successful save
				Stop();
				return true;
			}

			int32 FrameCount() const override { return frameCount; }
			uint64 TotalFramesCaptured() const override { return totalFramesCaptured; }
			float SecondsHeld() const override { return (float)heldSeconds; }
			uint64 BytesUsed() const override
			{
				if (!isRecording) return 0;
				size_t equipBytes = AlignUp16(sizeof(CombatEquipChangeEvent) * COMBAT_LOG_MAX_EQUIP_EVENTS);
				return (uint64)equipBytes + (uint64)frameCount * (uint64)slotStride;
			}
			uint64 BytesCapacity() const override { return (uint64)capacityBytes; }
			int32 BufferMB() const override { return bufferMB; }
			void Free() override { delete this; }
		};
	}

	ICombatRecorder* CreateCombatRecorder()
	{
		return new CombatRecorder();
	}

	bool SerializeCombatLogToSEXML(
		const CombatSessionHeader& header,
		const CombatEquipChangeEvent* equipChanges,
		int32 equipChangeCount,
		const CombatFrameHeader* frames,
		const CombatFighterFrame* fighterFrames,
		const CombatBonePose* bonePoses,
		int32 frameCount,
		OUT std::vector<char>& outText,
		OUT char* outStatus,
		size_t outStatusCapacity,
		const CombatEffectEvent* effectEvents,
		int32 effectEventCount)
	{
		outText.clear();
		if (frameCount <= 0 || !frames || !fighterFrames)
		{
			if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "No frames to serialize.");
			return false;
		}

		int32 nBones = clamp(header.boneCount, 0, COMBAT_LOG_MAX_BONES);
		size_t estBytes = EstimateSEXMLBytes(frameCount, COMBAT_LOG_MAX_FIGHTERS, nBones);
		if (estBytes > COMBAT_LOG_MAX_SEXML_BYTES)
		{
			if (outStatus && outStatusCapacity > 0)
			{
				SafeFormat(outStatus, outStatusCapacity, "Combat log (~%.0f MB SEXML) exceeds the 256 MB SEXML limit.", (double)estBytes / (1024.0 * 1024.0));
			}
			return false;
		}

		try
		{
			AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(min(estBytes + 65536u, COMBAT_LOG_MAX_SEXML_BYTES));
			AutoFree<ISEXMLBuilder> builder = CreateSEXMLBuilder(dsb->Builder(), false);
			auto& b = *builder;

			b.AddDirective("CombatLog");
			b.AddAtomicAttribute("Version", 1);
			b.AddStringLiteral("Units", "metres, seconds, radians, right-handed Z-up");
			b.AddStringLiteral("MatrixConvention", "row-major 16 floats r0c0..r3c3; translation in col 3 (r0c3,r1c3,r2c3); v_world = M * v_local");
			b.AddStringLiteral("QuatConvention", "x y z w scalar-last; rotates column vectors v' = R * v");
			b.AddStringLiteral("PoseChunkFormat", "up to 32 bones per chunk separated by ';'; each bone: px py pz qx qy qz qw");
			b.AddStringLiteral("Rules", RulesModeName(header.combatRules));
			b.AddStringLiteral("DummyMode", CombatDummyModeName(header.dummyMode));
			b.AddAtomicAttribute("BoneCount", nBones);
			b.AddAtomicAttribute("FrameCount", frameCount);
			AppendUInt64Attr(b, "FirstFrameIndex", frames[0].frameIndex);
			AppendUInt64Attr(b, "LastFrameIndex", frames[frameCount - 1].frameIndex);

			// Bone names listed once, chunked to stay well under MAX_STRING_SIZE
			b.AddDirective("Bones");
			char nameChunk[4096] = {};
			for (int32 start = 0; start < nBones; start += BONE_CHUNK_SIZE)
			{
				int32 end = min(nBones, start + BONE_CHUNK_SIZE);
				size_t w = 0;
				nameChunk[0] = 0;
				for (int32 i = start; i < end; ++i)
				{
					cstr bn = header.boneNames[i][0] ? header.boneNames[i] : "bone";
					int32 written = snprintf(nameChunk + w, sizeof(nameChunk) - w, "%s%s", (i > start ? " " : ""), bn);
					if (written > 0 && w + (size_t)written < sizeof(nameChunk)) w += (size_t)written;
				}
				b.AddDirective("Chunk");
				b.AddAtomicAttribute("Start", start);
				b.AddStringLiteral("Names", nameChunk);
				b.CloseDirective();
			}
			b.CloseDirective(); // Bones

			// Initial session equipment/clothing header
			b.AddDirective("Session");
			b.AddAtomicAttribute("FighterCount", clamp(header.initialFighterCount, 1, COMBAT_LOG_MAX_FIGHTERS));
			for (int32 f = 0; f < COMBAT_LOG_MAX_FIGHTERS; ++f)
			{
				WriteEquipmentDirective(b, f, header.fighters[f]);
			}
			b.CloseDirective(); // Session

			// Mid-recording equipment/clothing change events
			if (equipChanges && equipChangeCount > 0)
			{
				b.AddDirective("EquipChanges");
				for (int32 i = 0; i < equipChangeCount; ++i)
				{
					b.AddDirective("Change");
					AppendUInt64Attr(b, "Frame", equipChanges[i].frameIndex);
					WriteEquipmentDirective(b, equipChanges[i].fighterIndex, equipChanges[i].equip);
					b.CloseDirective();
				}
				b.CloseDirective();
			}

			// Combat effects, only when there are any, so a log without them is as before
			if (effectEvents && effectEventCount > 0)
			{
				b.AddDirective("Effects");
				for (int32 i = 0; i < effectEventCount; ++i)
				{
					const auto& e = effectEvents[i];
					b.AddDirective("E");
					AppendUInt64Attr(b, "F", e.frameIndex);
					b.AddAtomicAttribute("K", e.type);
					if (e.fighter != 0) b.AddAtomicAttribute("Who", e.fighter);
					if (e.bone >= 0) b.AddAtomicAttribute("Bone", e.bone);
					AppendUInt64Attr(b, "Seed", e.seed);
					AppendFloatAttr(b, "S", e.strength);
					FormatVec3Attr(b, "P", e.position);
					FormatVec3Attr(b, "D", e.direction);
					b.CloseDirective();
				}
				b.CloseDirective();
			}

			// Frames
			b.AddDirective("Frames");
			char matBuf[256] = {};
			char poseBuf[8192] = {};
			for (int32 i = 0; i < frameCount; ++i)
			{
				const auto& fh = frames[i];
				b.AddDirective("F");
				AppendUInt64Attr(b, "I", fh.frameIndex);
				AppendFloatAttr(b, "Dt", fh.dt);
				AppendFloatAttr(b, "T", fh.simTime);
				b.AddAtomicAttribute("N", fh.fighterCount);

				for (int32 f = 0; f < COMBAT_LOG_MAX_FIGHTERS; ++f)
				{
					const auto& ff = fighterFrames[(size_t)i * COMBAT_LOG_MAX_FIGHTERS + (size_t)f];
					if (!ff.isPresent) continue;

					b.AddDirective("P");
					b.AddAtomicAttribute("Idx", f);
					b.AddAtomicAttribute("HasWeapon", ff.hasWeapon != 0);
					b.AddAtomicAttribute("HasShield", ff.hasShield != 0);
					b.AddAtomicAttribute("Dead", ff.isDead != 0);
					b.AddAtomicAttribute("HitRagdoll", ff.isHitRagdoll != 0);
					b.AddAtomicAttribute("AI", ff.isAI != 0);
					b.AddAtomicAttribute("Physics", ff.isPhysics != 0);
					b.AddAtomicAttribute("Attacking", ff.isAttacking != 0);
					b.AddAtomicAttribute("AttackLaunched", ff.isAttackLaunched != 0);
					b.AddAtomicAttribute("Swinging", ff.isSwinging != 0);
					b.AddAtomicAttribute("GuardActive", ff.isGuardActive != 0);
					b.AddAtomicAttribute("Withdrawing", ff.isWithdrawing != 0);
					b.AddAtomicAttribute("Charging", ff.isCharging != 0);
					b.AddAtomicAttribute("Braking", ff.isBraking != 0);
					b.AddAtomicAttribute("FootworkBusy", ff.isFootworkBusy != 0);
					b.AddAtomicAttribute("MayStartAttack", ff.mayStartAttack != 0);
					b.AddAtomicAttribute("ExchangeAttack", ff.isExchangeAttackUnderWay != 0);
					b.AddAtomicAttribute("HasExchange", ff.hasExchange != 0);

					b.AddStringLiteral("Weapon", ff.weaponName);
					b.AddStringLiteral("Guard", ff.guardName);
					b.AddStringLiteral("Swing", ff.swingName);
					b.AddAtomicAttribute("WeaponIdx", ff.weaponIndex);
					b.AddAtomicAttribute("GuardIdx", ff.guardChoice);
					b.AddAtomicAttribute("SwingIdx", ff.swingChoice);
					b.AddAtomicAttribute("SwingPhase", ff.swingPhase);
					AppendFloatAttr(b, "SwingSec", ff.swingSeconds);
					AppendFloatAttr(b, "SwingSpeed", ff.swingSpeed);
					AppendFloatAttr(b, "Slide", ff.slide);
					AppendFloatAttr(b, "GripSlide", ff.gripSlide);
					b.AddAtomicAttribute("OnGripLeft", ff.onGrip[0]);
					b.AddAtomicAttribute("OnGripRight", ff.onGrip[1]);
					b.AddAtomicAttribute("CaptureOnGripLeft", ff.captureWasOnGrip[0]);
					b.AddAtomicAttribute("CaptureOnGripRight", ff.captureWasOnGrip[1]);
					AppendFloatAttr(b, "Lunge", ff.lunge);

					b.AddAtomicAttribute("Entry", ff.attackEntry);
					b.AddAtomicAttribute("Approach", ff.approachPhase);
					b.AddAtomicAttribute("Exchange", ff.exchangePhase);
					b.AddAtomicAttribute("Defence", ff.defencePhase);
					b.AddAtomicAttribute("Footwork", ff.footworkMode);
					b.AddAtomicAttribute("Move", ff.lastMove);
					b.AddAtomicAttribute("Seq", ff.attacksInSequence);
					b.AddAtomicAttribute("SeqLen", ff.sequenceLength);
					b.AddAtomicAttribute("ScoreHits", ff.scoreHits);
					b.AddAtomicAttribute("ScoreParries", ff.scoreParries);
					b.AddAtomicAttribute("ScoreTaken", ff.scoreHitsTaken);

					AppendFloatAttr(b, "Travel", ff.travel);
					AppendFloatAttr(b, "TargetDist", ff.targetDistance);
					AppendFloatAttr(b, "ChargeSpeed", ff.chargeSpeed);
					AppendFloatAttr(b, "WaitRem", ff.waitRemaining);
					AppendFloatAttr(b, "Aggression", ff.aggression);
					AppendFloatAttr(b, "WeaponLag", ff.weaponLag);
					AppendFloatAttr(b, "BalShift", ff.balanceShift);

					b.AddStringLiteral("AttackSpot", ff.attackSpot);
					b.AddStringLiteral("GazeSpot", ff.gazeSpot);
					b.AddStringLiteral("AttackResult", ff.attackResult);
					b.AddStringLiteral("LastEvent", ff.lastEvent);
					b.AddStringLiteral("Intention", ff.intention);

					AppendFloatAttr(b, "SenseTravel", ff.sense.travel);
					AppendFloatAttr(b, "SenseMaxTravel", ff.sense.maxTravel);
					b.AddAtomicAttribute("SenseFootBusy", ff.sense.isFootworkBusy);
					b.AddAtomicAttribute("SenseSwinging", ff.sense.isSwinging);
					b.AddAtomicAttribute("DecMove", (int32)ff.decision.move);
					b.AddAtomicAttribute("DecChoice", ff.decision.choice);

					// Pose diagnostics. Readers of older builds ignore attributes they do not know
					b.AddStringLiteral("PosePath", CombatPosePathName(ff.posePath));
					b.AddAtomicAttribute("PosePathId", ff.posePath);
					b.AddAtomicAttribute("PoseSolves", ff.poseSolveCount);
					b.AddAtomicAttribute("IKClears", ff.ikClearCount);
					b.AddAtomicAttribute("BlendApplied", ff.blendApplyCount);
					b.AddAtomicAttribute("BlendSkipped", ff.blendSkipCount);
					b.AddAtomicAttribute("StrikeRepose", ff.strikeRepose != 0);
					b.AddAtomicAttribute("HasRootCorr", ff.hasRootCorrection != 0);
					b.AddAtomicAttribute("HasPelvisCorr", ff.hasPelvisCorrection != 0);
					b.AddAtomicAttribute("StrafeActive", ff.strafeActive != 0);
					b.AddAtomicAttribute("StrafeEvade", ff.strafeEvade != 0);
					b.AddAtomicAttribute("StrafeEvadeBack", ff.strafeEvadeBack != 0);
					b.AddAtomicAttribute("StrafeFacingCorr", ff.strafeFacingCorrection != 0);
					b.AddAtomicAttribute("StrafeFirstStep", ff.strafeFirstStep != 0);
					b.AddAtomicAttribute("StrafeFinished", ff.strafeFinishedThisFrame != 0);
					b.AddAtomicAttribute("StrafeDir", ff.strafeDirSign);
					AppendFloatAttr(b, "StrafeElapsed", ff.strafeElapsed);
					AppendFloatAttr(b, "StrafeDuration", ff.strafeDuration);
					b.AddAtomicAttribute("GuardHandoff", ff.guardHandoff != 0);
					b.AddAtomicAttribute("GuardHandoffFresh", ff.guardHandoffFresh != 0);
					b.AddAtomicAttribute("RecoverStarted", ff.recoverHasStart != 0);
					AppendFloatAttr(b, "RecoverWeight", ff.recoverWeight);
					AppendFloatAttr(b, "RecoverDuration", ff.recoverDuration);
					b.AddAtomicAttribute("GuardTransition", ff.guardTransition != 0);
					AppendFloatAttr(b, "GuardTransSec", ff.guardTransitionSeconds);
					AppendFloatAttr(b, "GuardTransDur", ff.guardTransitionDuration);
					b.AddAtomicAttribute("StanceLeadHand", ff.stanceLeadHand);
					AppendFloatAttr(b, "StanceCrouch", ff.stanceCrouch);
					b.AddAtomicAttribute("ReactPhase", ff.reactiveDefencePhase);
					b.AddAtomicAttribute("ReactOption", ff.reactiveDefenceOption);
					b.AddAtomicAttribute("WalkerFeetValid", ff.walkerFeetValid != 0);
					b.AddAtomicAttribute("WalkerPlantL", ff.walkerPlanted[0] != 0);
					b.AddAtomicAttribute("WalkerPlantR", ff.walkerPlanted[1] != 0);

					FormatMatrix(ff.bodyToWorld, OUT matBuf, sizeof(matBuf));
					b.AddStringLiteral("BodyMat", matBuf);
					FormatMatrix(ff.weaponWorld, OUT matBuf, sizeof(matBuf));
					b.AddStringLiteral("WeaponMat", matBuf);
					FormatMatrix(ff.shieldWorld, OUT matBuf, sizeof(matBuf));
					b.AddStringLiteral("ShieldMat", matBuf);

					FormatMatrix(ff.bodyAfterStep, OUT matBuf, sizeof(matBuf));
					b.AddStringLiteral("BodyAfterStep", matBuf);
					FormatMatrix(ff.placementToWorld, OUT matBuf, sizeof(matBuf));
					b.AddStringLiteral("PlacementMat", matBuf);
					FormatMatrix(ff.lastModelToPlacement, OUT matBuf, sizeof(matBuf));
					b.AddStringLiteral("LastModelMat", matBuf);
					FormatMatrix(ff.rootCorrection, OUT matBuf, sizeof(matBuf));
					b.AddStringLiteral("RootCorr", matBuf);
					FormatMatrix(ff.pelvisCorrection, OUT matBuf, sizeof(matBuf));
					b.AddStringLiteral("PelvisCorr", matBuf);
					FormatMatrix(ff.rootLocalUncorrected, OUT matBuf, sizeof(matBuf));
					b.AddStringLiteral("RootLocal", matBuf);
					FormatMatrix(ff.pelvisLocalUncorrected, OUT matBuf, sizeof(matBuf));
					b.AddStringLiteral("PelvisLocal", matBuf);
					FormatMatrix(ff.recoverStartBody, OUT matBuf, sizeof(matBuf));
					b.AddStringLiteral("RecoverStartBody", matBuf);
					FormatVec3Attr(b, "StanceLead", ff.stanceLeadFoot);
					FormatVec3Attr(b, "StanceRear", ff.stanceRearFoot);
					FormatVec3Attr(b, "PoseBodyAnkleL", ff.poseBodyAnkles[0]);
					FormatVec3Attr(b, "PoseBodyAnkleR", ff.poseBodyAnkles[1]);
					FormatVec3Attr(b, "WalkerFootL", ff.walkerAnkles[0]);
					FormatVec3Attr(b, "WalkerFootR", ff.walkerAnkles[1]);

					// Unarmed arm diagnostics. Readers of older builds ignore attributes they do not know, and older logs load with the defaults
					b.AddAtomicAttribute("UGLogged", ff.unarmedMotionLogged != 0);
					b.AddStringLiteral("UGTarget", ff.unarmedTargetGuard);
					AppendFloatAttr(b, "UGProgress", ff.unarmedBlendProgress);
					AppendFloatAttr(b, "UGSwitchShare", ff.unarmedSwitchShare);
					AppendFloatAttr(b, "UGBlendStart", ff.unarmedBlendStart);
					AppendFloatAttr(b, "UGBlendElapsed", ff.unarmedBlendElapsed);
					b.AddAtomicAttribute("UGRelaxed", ff.unarmedRelaxed != 0);
					AppendFloatAttr(b, "UGRelaxWeight", ff.unarmedRelaxWeight);
					AppendFloatAttr(b, "UGDist", ff.unarmedDistance);
					AppendFloatAttr(b, "UGRelaxOut", ff.unarmedRelaxOut);
					AppendFloatAttr(b, "UGRelaxIn", ff.unarmedRelaxIn);
					b.AddStringLiteral("DefChoice", ff.defenceChoiceName);
					b.AddAtomicAttribute("DefChoiceId", ff.defenceChoice);
					AppendFloatAttr(b, "DefWeight", ff.defenceWeight);
					AppendFloatAttr(b, "NeutralPush", ff.neutralisedPush);
					b.AddStringLiteral("StrikePhase", ff.strikePhaseName);
					b.AddAtomicAttribute("StrikePhaseId", ff.strikePhase);
					AppendFloatAttr(b, "StrikeWeight", ff.strikeWeight);
					b.AddAtomicAttribute("SpreadActive", ff.spreadActive != 0);
					AppendFloatAttr(b, "SpreadPull", ff.spreadPull);
					b.AddAtomicAttribute("GripClamp", ff.gripClampActive != 0);
					b.AddAtomicAttribute("HandTargetLValid", ff.handTargetValid[0] != 0);
					b.AddAtomicAttribute("HandTargetRValid", ff.handTargetValid[1] != 0);
					FormatVec3Attr(b, "HandTargetL", ff.handTarget[0]);
					FormatVec3Attr(b, "HandSolvedL", ff.handSolved[0]);
					FormatVec3Attr(b, "HandTargetR", ff.handTarget[1]);
					FormatVec3Attr(b, "HandSolvedR", ff.handSolved[1]);
					FormatVec3Attr(b, "IKHandL", ff.handTargetValid[0] ? ff.handTarget[0] : Vec3{ 0.0f, 0.0f, 0.0f });
					FormatVec3Attr(b, "IKHandR", ff.handTargetValid[1] ? ff.handTarget[1] : Vec3{ 0.0f, 0.0f, 0.0f });
					FormatVec3Attr(b, "ElbowPoleL", ff.elbowPole[0]);
					FormatVec3Attr(b, "ElbowPoleR", ff.elbowPole[1]);
					AppendFloatAttr(b, "BustPenUpperL", ff.bustPenUpper[0]);
					AppendFloatAttr(b, "BustPenUpperR", ff.bustPenUpper[1]);
					AppendFloatAttr(b, "BustPenForeL", ff.bustPenFore[0]);
					AppendFloatAttr(b, "BustPenForeR", ff.bustPenFore[1]);
					AppendFloatAttr(b, "BustElbowFlareL", ff.bustFlare[0] * 57.29578f);
					AppendFloatAttr(b, "BustElbowFlareR", ff.bustFlare[1] * 57.29578f);
					AppendFloatAttr(b, "BustPenUpperAfterL", ff.bustPenUpperAfter[0]);
					AppendFloatAttr(b, "BustPenUpperAfterR", ff.bustPenUpperAfter[1]);
					if (ff.handStagesLogged || ff.unarmedMotionLogged)
					{
						FormatVec3Attr(b, "HTRawGuardL", ff.handRawGuard[0]);
						FormatVec3Attr(b, "HTRawGuardR", ff.handRawGuard[1]);
						FormatVec3Attr(b, "HTAfterTwitchL", ff.handAfterTwitch[0]);
						FormatVec3Attr(b, "HTAfterTwitchR", ff.handAfterTwitch[1]);
						FormatVec3Attr(b, "HTAfterBlockL", ff.handAfterBlock[0]);
						FormatVec3Attr(b, "HTAfterBlockR", ff.handAfterBlock[1]);
						FormatVec3Attr(b, "HTAfterRecoilL", ff.handAfterRecoil[0]);
						FormatVec3Attr(b, "HTAfterRecoilR", ff.handAfterRecoil[1]);
						FormatVec3Attr(b, "HTAfterTrunkL", ff.handAfterTrunk[0]);
						FormatVec3Attr(b, "HTAfterTrunkR", ff.handAfterTrunk[1]);
						FormatVec3Attr(b, "HTSpringInL", ff.handSpringIn[0]);
						FormatVec3Attr(b, "HTSpringInR", ff.handSpringIn[1]);
						FormatVec3Attr(b, "SpringPosL", ff.handSpringPos[0]);
						FormatVec3Attr(b, "SpringPosR", ff.handSpringPos[1]);
						FormatVec3Attr(b, "SpringVelL", ff.handSpringVel[0]);
						FormatVec3Attr(b, "SpringVelR", ff.handSpringVel[1]);
						FormatVec3Attr(b, "DrawnSkelL", ff.drawnSkeleton[0]);
						FormatVec3Attr(b, "DrawnSkelR", ff.drawnSkeleton[1]);
						FormatVec3Attr(b, "DrawnFacingL", ff.drawnFacing[0]);
						FormatVec3Attr(b, "DrawnFacingR", ff.drawnFacing[1]);
						AppendFloatAttr(b, "LastModelYaw", ff.lastModelYawDeg);
					}
					if (ff.unarmedMotionLogged)
					{
						// Per-arm guard motion: the guard each arm moves to, its wait, its arc phase, its spring frequency and its target
						b.AddAtomicAttribute("UAChaseL", ff.armChase[0]);
						b.AddAtomicAttribute("UAChaseR", ff.armChase[1]);
						AppendFloatAttr(b, "UADelayL", ff.armDelay[0]);
						AppendFloatAttr(b, "UADelayR", ff.armDelay[1]);
						AppendFloatAttr(b, "UAPhaseL", ff.armPhase[0]);
						AppendFloatAttr(b, "UAPhaseR", ff.armPhase[1]);
						AppendFloatAttr(b, "UAHzL", ff.armHz[0]);
						AppendFloatAttr(b, "UAHzR", ff.armHz[1]);
						FormatVec3Attr(b, "UATargetL", ff.armTarget[0]);
						FormatVec3Attr(b, "UATargetR", ff.armTarget[1]);
						AppendFloatAttr(b, "UARelaxDelay", ff.relaxDelay);
						AppendFloatAttr(b, "UARelaxPending", ff.relaxPendingFor);
					}
					b.AddStringLiteral("TauntKind", ff.tauntKind);
					AppendFloatAttr(b, "TauntWeight", ff.tauntWeight);
					AppendFloatAttr(b, "TauntSince", ff.tauntSince);
					b.AddStringLiteral("ComboStep", ff.comboStepName);
					b.AddAtomicAttribute("ComboStepId", ff.comboStep);
					b.AddStringLiteral("ComboConfirm", ff.comboConfirm);
					b.AddStringLiteral("ComboOpening", ff.comboOpening);
					FormatVec3Attr(b, "ComboJabAim", ff.comboJabAim);
					FormatVec3Attr(b, "ComboCrossAim", ff.comboCrossAim);

					{
						const CombatRootShift& rs = ff.rootShift;
						b.AddAtomicAttribute("RootShiftValid", rs.valid);
						b.AddAtomicAttribute("RootWrites", rs.writes);
						FormatVec3Attr(b, "RootWorld", rs.root);
						FormatVec3Attr(b, "RootDelta", rs.total);
						FormatVec3Attr(b, "RootAttributed", rs.attributed);
						FormatVec3Attr(b, "RootUnattributed", rs.unattributed);
						for (int32 k = 0; k < ROOT_SHIFT_COUNT; k++) FormatVec3Attr(b, ROOT_SHIFT_ATTRIBUTES[k], rs.source[k]);
						FormatVec3Attr(b, "PelvisWorld", rs.pelvis);
						FormatVec3Attr(b, "PelvisDelta", rs.pelvisTotal);
						FormatVec3Attr(b, "PelvisShiftTurn", rs.pelvisTurn);
						for (int32 k = 0; k < PELVIS_SHIFT_COUNT; k++) FormatVec3Attr(b, PELVIS_SHIFT_ATTRIBUTES[k], rs.pelvisSource[k]);
						FormatVec3Attr(b, "PelvisAttributed", rs.pelvisAttributed);
						FormatVec3Attr(b, "PelvisUnattributed", rs.pelvisUnattributed);
						for (int32 k = 0; k < 2; k++)
						{
							static constexpr cstr FOOT_ATTRIBUTES[2][6] =
							{
								{ "RootFootWorldL", "RootFootPlantedL", "RootFootSwingL", "RootFootSlideL", "RootFootStepPhaseL", "RootFootStrideL" },
								{ "RootFootWorldR", "RootFootPlantedR", "RootFootSwingR", "RootFootSlideR", "RootFootStepPhaseR", "RootFootStrideR" },
							};
							FormatVec3Attr(b, FOOT_ATTRIBUTES[k][0], rs.foot[k]);
							b.AddAtomicAttribute(FOOT_ATTRIBUTES[k][1], rs.footPlanted[k]);
							b.AddAtomicAttribute(FOOT_ATTRIBUTES[k][2], rs.footSwing[k]);
							AppendFloatAttr(b, FOOT_ATTRIBUTES[k][3], rs.footSlide[k]);
							AppendFloatAttr(b, FOOT_ATTRIBUTES[k][4], rs.footPhase[k]);
							AppendFloatAttr(b, FOOT_ATTRIBUTES[k][5], rs.footStride[k]);
						}
						AppendFloatAttr(b, "RootFeetGap", rs.feetGap);
							b.AddAtomicAttribute("SweepTest", rs.sweepTest);
							AppendFloatAttr(b, "SweepFraction", rs.sweepFraction);
							b.AddAtomicAttribute("SweepMissedInstant", rs.sweepMissedInstant);
							AppendFloatAttr(b, "AimTargetZ", rs.aimTargetZ);
							AppendFloatAttr(b, "AimCarryComp", rs.aimCarryComp);
							AppendFloatAttr(b, "AimWeight", rs.aimWeight);
							AppendFloatAttr(b, "AimTipGap", rs.aimTipGap);
							AppendFloatAttr(b, "AimStrikeZ", rs.aimStrikeZ);
							AppendFloatAttr(b, "AimLimit", rs.aimLimit);
							FormatVec3Attr(b, "AimIntentPos", rs.aimIntentPos);
							FormatVec3Attr(b, "AimIntentBlade", rs.aimIntentBlade);
							FormatVec3Attr(b, "AimSwingPos", rs.aimSwingPos);
							FormatVec3Attr(b, "AimSwingBlade", rs.aimSwingBlade);
							AppendFloatAttr(b, "AimAppliedY", rs.aimAppliedY);
							AppendFloatAttr(b, "AimAppliedZ", rs.aimAppliedZ);
							AppendFloatAttr(b, "AimTargetY", rs.aimTargetY);
							b.AddAtomicAttribute("SwingMirrored", rs.swingMirrored);
							AppendFloatAttr(b, "AimPredCrossTime", rs.aimPredCrossTime);
							FormatVec3Attr(b, "AimPredCrossPos", rs.aimPredCrossPos);
							AppendFloatAttr(b, "AimArmDelay", rs.aimArmDelay);
							b.AddAtomicAttribute("AimOffsetFrozen", rs.aimOffsetFrozen);
							AppendFloatAttr(b, "AimMirrorBlend", rs.aimMirrorBlend);
					}

					if (bonePoses && nBones > 0)
					{
						const CombatBonePose* fb = bonePoses + ((size_t)i * COMBAT_LOG_MAX_FIGHTERS + (size_t)f) * (size_t)nBones;
						for (int32 start = 0; start < nBones; start += BONE_CHUNK_SIZE)
						{
							int32 end = min(nBones, start + BONE_CHUNK_SIZE);
							size_t w = 0;
							poseBuf[0] = 0;
							for (int32 bi = start; bi < end; ++bi)
							{
								const auto& bp = fb[bi];
								int32 written = snprintf(poseBuf + w, sizeof(poseBuf) - w,
									"%s%.5f %.5f %.5f %.5f %.5f %.5f %.5f",
									(bi > start ? ";" : ""),
									(double)SanitizeFloat(bp.localPos.x),
									(double)SanitizeFloat(bp.localPos.y),
									(double)SanitizeFloat(bp.localPos.z),
									(double)SanitizeFloat(bp.localRot.v.x),
									(double)SanitizeFloat(bp.localRot.v.y),
									(double)SanitizeFloat(bp.localRot.v.z),
									(double)SanitizeFloat(bp.localRot.s));
								if (written > 0 && w + (size_t)written < sizeof(poseBuf)) w += (size_t)written;
							}
							b.AddDirective("B");
							b.AddAtomicAttribute("Start", start);
							b.AddStringLiteral("Data", poseBuf);
							b.CloseDirective();
						}
					}

					b.CloseDirective(); // P
				}

				b.CloseDirective(); // F
			}
			b.CloseDirective(); // Frames
			b.CloseDirective(); // CombatLog

			fstring built = *dsb->Builder();
			if ((size_t)built.length > COMBAT_LOG_MAX_SEXML_BYTES)
			{
				if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Serialized SEXML exceeded 256 MB limit.");
				return false;
			}
			outText.resize((size_t)built.length + 1u);
			if (built.length > 0) memcpy(outText.data(), built.buffer, (size_t)built.length);
			outText[(size_t)built.length] = 0;
			return true;
		}
		catch (IException& ex)
		{
			if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "SEXML write error: %s", ex.Message());
			return false;
		}
		catch (...)
		{
			if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Out of memory during SEXML serialization.");
			return false;
		}
	}

	bool ParseCombatLogFromSEXML(cstr text, size_t textLength, cstr sourceLabel, OUT CombatLogData& outLog, OUT char* outStatus, size_t outStatusCapacity)
	{
		outLog = CombatLogData{};
		if (!text || textLength == 0)
		{
			if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Combat log is empty.");
			return false;
		}
		if (textLength > COMBAT_LOG_MAX_SEXML_BYTES)
		{
			if (outStatus && outStatusCapacity > 0)
			{
				SafeFormat(outStatus, outStatusCapacity, "Combat log is %.1f MB, exceeding the 256 MB SEXML load limit.", (double)textLength / (1024.0 * 1024.0));
			}
			return false;
		}

		try
		{
			bool foundRoot = false;
			OS::ParseSXMLFromString(sourceLabel ? sourceLabel : "combat.sexml", text, [&outLog, &foundRoot](const ISEXMLDirectiveList& top)
			{
				for (size_t ri = 0; ri < top.NumberOfDirectives(); ++ri)
				{
					auto& root = top[ri];
					if (!EqI(root.FQName(), "CombatLog")) continue;
					foundRoot = true;

					char tmpStr[64] = {};
					ParseStrAttr(root, "Rules", tmpStr, sizeof(tmpStr), "Sport");
					outLog.header.combatRules = ParseRulesMode(tmpStr);
					ParseStrAttr(root, "DummyMode", tmpStr, sizeof(tmpStr), "None");
					outLog.header.dummyMode = ParseDummyMode(tmpStr);
					outLog.header.boneCount = clamp(ParseIntAttr(root, "BoneCount", 0), 0, COMBAT_LOG_MAX_BONES);
					int32 hintFrames = max(0, ParseIntAttr(root, "FrameCount", 0));
					if (hintFrames > 0)
					{
						outLog.frames.reserve((size_t)hintFrames);
						outLog.fighterFrames.reserve((size_t)hintFrames * COMBAT_LOG_MAX_FIGHTERS);
						if (outLog.header.boneCount > 0)
						{
							outLog.bonePoses.reserve((size_t)hintFrames * COMBAT_LOG_MAX_FIGHTERS * (size_t)outLog.header.boneCount);
						}
					}

					for (size_t ci = 0; ci < root.NumberOfChildren(); ++ci)
					{
						auto& sec = root.GetChild(ci);
						cstr fq = sec.FQName();
						if (EqI(fq, "Bones"))
						{
							for (size_t k = 0; k < sec.NumberOfChildren(); ++k)
							{
								auto& ch = sec.GetChild(k);
								if (!EqI(ch.FQName(), "Chunk")) continue;
								int32 start = clamp(ParseIntAttr(ch, "Start", 0), 0, COMBAT_LOG_MAX_BONES - 1);
								const auto* na = ch.FindAttributeByName("Names");
								if (!na) continue;
								cstr namesStr = AsString(na->Value()).c_str();
								int32 idx = start;
								const char* p = namesStr;
								while (p && *p && idx < outLog.header.boneCount)
								{
									while (*p == ' ' || *p == '	') ++p;
									if (!*p) break;
									size_t w = 0;
									while (*p && *p != ' ' && *p != '	')
									{
										if (w + 1 < sizeof(outLog.header.boneNames[idx])) outLog.header.boneNames[idx][w++] = *p;
										++p;
									}
									outLog.header.boneNames[idx][w] = 0;
									++idx;
								}
							}
						}
						else if (EqI(fq, "Session"))
						{
							outLog.header.initialFighterCount = clamp(ParseIntAttr(sec, "FighterCount", 1), 1, COMBAT_LOG_MAX_FIGHTERS);
							for (size_t k = 0; k < sec.NumberOfChildren(); ++k)
							{
								auto& ch = sec.GetChild(k);
								if (!EqI(ch.FQName(), "Fighter")) continue;
								int32 fIdx = 0;
								CombatFighterEquipment eq;
								ParseEquipmentDirective(ch, OUT fIdx, OUT eq);
								outLog.header.fighters[fIdx] = eq;
							}
						}
						else if (EqI(fq, "EquipChanges"))
						{
							for (size_t k = 0; k < sec.NumberOfChildren(); ++k)
							{
								auto& ch = sec.GetChild(k);
								if (!EqI(ch.FQName(), "Change")) continue;
								CombatEquipChangeEvent ev;
								ev.frameIndex = ParseUInt64Attr(ch, "Frame", 0);
								for (size_t m = 0; m < ch.NumberOfChildren(); ++m)
								{
									auto& fdir = ch.GetChild(m);
									if (EqI(fdir.FQName(), "Fighter"))
									{
										ParseEquipmentDirective(fdir, OUT ev.fighterIndex, OUT ev.equip);
										outLog.equipChanges.push_back(ev);
									}
								}
							}
						}
						else if (EqI(fq, "Effects"))
						{
							for (size_t ei = 0; ei < sec.NumberOfChildren(); ++ei)
							{
								auto& edir = sec.GetChild(ei);
								if (!EqI(edir.FQName(), "E")) continue;
								CombatEffectEvent ev;
								ev.frameIndex = ParseUInt64Attr(edir, "F", 0);
								ev.type = ParseIntAttr(edir, "K", 0);
								ev.fighter = clamp(ParseIntAttr(edir, "Who", 0), 0, COMBAT_LOG_MAX_FIGHTERS - 1);
								ev.bone = ParseIntAttr(edir, "Bone", -1);
								ev.seed = (uint32)ParseUInt64Attr(edir, "Seed", 0);
								ev.strength = ParseFloatAttr(edir, "S", 0.0f);
								ev.position = ParseVec3Attr(edir, "P");
								ev.direction = ParseVec3Attr(edir, "D");
								outLog.effectEvents.push_back(ev);
							}
						}
						else if (EqI(fq, "Frames"))
						{
							int32 nBones = outLog.header.boneCount;
							for (size_t fi = 0; fi < sec.NumberOfChildren(); ++fi)
							{
								auto& fdir = sec.GetChild(fi);
								if (!EqI(fdir.FQName(), "F")) continue;

								CombatFrameHeader fh;
								fh.frameIndex = ParseUInt64Attr(fdir, "I", (uint64)outLog.frames.size());
								fh.dt = ParseFloatAttr(fdir, "Dt", 1.0f / 60.0f);
								fh.simTime = ParseFloatAttr(fdir, "T", 0.0f);
								fh.fighterCount = clamp(ParseIntAttr(fdir, "N", 1), 1, COMBAT_LOG_MAX_FIGHTERS);

								size_t framePos = outLog.frames.size();
								outLog.frames.push_back(fh);
								outLog.fighterFrames.resize((framePos + 1u) * COMBAT_LOG_MAX_FIGHTERS);
								if (nBones > 0)
								{
									outLog.bonePoses.resize((framePos + 1u) * COMBAT_LOG_MAX_FIGHTERS * (size_t)nBones);
								}

								for (size_t pi = 0; pi < fdir.NumberOfChildren(); ++pi)
								{
									auto& pdir = fdir.GetChild(pi);
									if (!EqI(pdir.FQName(), "P")) continue;
									int32 fIdx = clamp(ParseIntAttr(pdir, "Idx", 0), 0, COMBAT_LOG_MAX_FIGHTERS - 1);
									auto& ff = outLog.fighterFrames[framePos * COMBAT_LOG_MAX_FIGHTERS + (size_t)fIdx];
									ff = CombatFighterFrame{};
									ff.isPresent = 1;
									ff.hasWeapon = ParseBoolAttr(pdir, "HasWeapon", false) ? 1 : 0;
									ff.hasShield = ParseBoolAttr(pdir, "HasShield", false) ? 1 : 0;
									ff.isDead = ParseBoolAttr(pdir, "Dead", false) ? 1 : 0;
									ff.isHitRagdoll = ParseBoolAttr(pdir, "HitRagdoll", false) ? 1 : 0;
									ff.isAI = ParseBoolAttr(pdir, "AI", false) ? 1 : 0;
									ff.isPhysics = ParseBoolAttr(pdir, "Physics", false) ? 1 : 0;
									ff.isAttacking = ParseBoolAttr(pdir, "Attacking", false) ? 1 : 0;
									ff.isAttackLaunched = ParseBoolAttr(pdir, "AttackLaunched", false) ? 1 : 0;
									ff.isSwinging = ParseBoolAttr(pdir, "Swinging", false) ? 1 : 0;
									ff.isGuardActive = ParseBoolAttr(pdir, "GuardActive", false) ? 1 : 0;
									ff.isWithdrawing = ParseBoolAttr(pdir, "Withdrawing", false) ? 1 : 0;
									ff.isCharging = ParseBoolAttr(pdir, "Charging", false) ? 1 : 0;
									ff.isBraking = ParseBoolAttr(pdir, "Braking", false) ? 1 : 0;
									ff.isFootworkBusy = ParseBoolAttr(pdir, "FootworkBusy", false) ? 1 : 0;
									ff.mayStartAttack = ParseBoolAttr(pdir, "MayStartAttack", false) ? 1 : 0;
									ff.isExchangeAttackUnderWay = ParseBoolAttr(pdir, "ExchangeAttack", false) ? 1 : 0;
									ff.hasExchange = ParseBoolAttr(pdir, "HasExchange", false) ? 1 : 0;

									ParseStrAttr(pdir, "Weapon", ff.weaponName, sizeof(ff.weaponName));
									ParseStrAttr(pdir, "Guard", ff.guardName, sizeof(ff.guardName));
									ParseStrAttr(pdir, "Swing", ff.swingName, sizeof(ff.swingName));
									ff.weaponIndex = ParseIntAttr(pdir, "WeaponIdx", -1);
									ff.guardChoice = ParseIntAttr(pdir, "GuardIdx", -1);
									ff.swingChoice = ParseIntAttr(pdir, "SwingIdx", -1);
									ff.swingPhase = ParseIntAttr(pdir, "SwingPhase", 0);
									ff.swingSeconds = ParseFloatAttr(pdir, "SwingSec", 0.0f);
									ff.swingSpeed = ParseFloatAttr(pdir, "SwingSpeed", 1.0f);
									ff.slide = ParseFloatAttr(pdir, "Slide", 0.0f);
									ff.gripSlide = ParseFloatAttr(pdir, "GripSlide", 0.0f);
									ff.onGrip[0] = ParseIntAttr(pdir, "OnGripLeft", -1);
									ff.onGrip[1] = ParseIntAttr(pdir, "OnGripRight", -1);
									ff.captureWasOnGrip[0] = ParseIntAttr(pdir, "CaptureOnGripLeft", -1);
									ff.captureWasOnGrip[1] = ParseIntAttr(pdir, "CaptureOnGripRight", -1);
									ff.lunge = ParseFloatAttr(pdir, "Lunge", 0.0f);

									ff.attackEntry = ParseIntAttr(pdir, "Entry", 0);
									ff.approachPhase = ParseIntAttr(pdir, "Approach", 0);
									ff.exchangePhase = ParseIntAttr(pdir, "Exchange", 0);
									ff.defencePhase = ParseIntAttr(pdir, "Defence", 0);
									ff.footworkMode = ParseIntAttr(pdir, "Footwork", 0);
									ff.lastMove = ParseIntAttr(pdir, "Move", 0);
									ff.attacksInSequence = ParseIntAttr(pdir, "Seq", 0);
									ff.sequenceLength = ParseIntAttr(pdir, "SeqLen", 0);
									ff.scoreHits = ParseIntAttr(pdir, "ScoreHits", 0);
									ff.scoreParries = ParseIntAttr(pdir, "ScoreParries", 0);
									ff.scoreHitsTaken = ParseIntAttr(pdir, "ScoreTaken", 0);

									ff.travel = ParseFloatAttr(pdir, "Travel", 0.0f);
									ff.targetDistance = ParseFloatAttr(pdir, "TargetDist", 0.0f);
									ff.chargeSpeed = ParseFloatAttr(pdir, "ChargeSpeed", 0.0f);
									ff.waitRemaining = ParseFloatAttr(pdir, "WaitRem", 0.0f);
									ff.aggression = ParseFloatAttr(pdir, "Aggression", 0.5f);
									ff.weaponLag = ParseFloatAttr(pdir, "WeaponLag", 0.0f);
									ff.balanceShift = ParseFloatAttr(pdir, "BalShift", 0.0f);

									ParseStrAttr(pdir, "AttackSpot", ff.attackSpot, sizeof(ff.attackSpot));
									ParseStrAttr(pdir, "GazeSpot", ff.gazeSpot, sizeof(ff.gazeSpot));
									ParseStrAttr(pdir, "AttackResult", ff.attackResult, sizeof(ff.attackResult));
									ParseStrAttr(pdir, "LastEvent", ff.lastEvent, sizeof(ff.lastEvent));
									ParseStrAttr(pdir, "Intention", ff.intention, sizeof(ff.intention));

									ff.sense.travel = ParseFloatAttr(pdir, "SenseTravel", 0.0f);
									ff.sense.maxTravel = ParseFloatAttr(pdir, "SenseMaxTravel", 1.0f);
									ff.sense.isFootworkBusy = ParseBoolAttr(pdir, "SenseFootBusy", false);
									ff.sense.isSwinging = ParseBoolAttr(pdir, "SenseSwinging", false);
									ff.decision.move = (EFighterMove)ParseIntAttr(pdir, "DecMove", 0);
									ff.decision.choice = ParseIntAttr(pdir, "DecChoice", -1);

									char matStr[256] = {};
									ParseStrAttr(pdir, "BodyMat", matStr, sizeof(matStr));
									ff.bodyToWorld = ParseMatrixStr(matStr);
									ParseStrAttr(pdir, "WeaponMat", matStr, sizeof(matStr));
									ff.weaponWorld = ParseMatrixStr(matStr);
									ParseStrAttr(pdir, "ShieldMat", matStr, sizeof(matStr));
									ff.shieldWorld = ParseMatrixStr(matStr);

									// Pose diagnostics, absent from logs saved before they were added
									ff.posePath = ParseIntAttr(pdir, "PosePathId", 0);
									ff.poseSolveCount = ParseIntAttr(pdir, "PoseSolves", 0);
									ff.ikClearCount = ParseIntAttr(pdir, "IKClears", 0);
									ff.blendApplyCount = ParseIntAttr(pdir, "BlendApplied", 0);
									ff.blendSkipCount = ParseIntAttr(pdir, "BlendSkipped", 0);
									ff.strikeRepose = ParseBoolAttr(pdir, "StrikeRepose", false) ? 1 : 0;
									ff.hasRootCorrection = ParseBoolAttr(pdir, "HasRootCorr", false) ? 1 : 0;
									ff.hasPelvisCorrection = ParseBoolAttr(pdir, "HasPelvisCorr", false) ? 1 : 0;
									ff.strafeActive = ParseBoolAttr(pdir, "StrafeActive", false) ? 1 : 0;
									ff.strafeEvade = ParseBoolAttr(pdir, "StrafeEvade", false) ? 1 : 0;
									ff.strafeEvadeBack = ParseBoolAttr(pdir, "StrafeEvadeBack", false) ? 1 : 0;
									ff.strafeFacingCorrection = ParseBoolAttr(pdir, "StrafeFacingCorr", false) ? 1 : 0;
									ff.strafeFirstStep = ParseBoolAttr(pdir, "StrafeFirstStep", false) ? 1 : 0;
									ff.strafeFinishedThisFrame = ParseBoolAttr(pdir, "StrafeFinished", false) ? 1 : 0;
									ff.strafeDirSign = ParseIntAttr(pdir, "StrafeDir", 0);
									ff.strafeElapsed = ParseFloatAttr(pdir, "StrafeElapsed", 0.0f);
									ff.strafeDuration = ParseFloatAttr(pdir, "StrafeDuration", 0.0f);
									ff.guardHandoff = ParseBoolAttr(pdir, "GuardHandoff", false) ? 1 : 0;
									ff.guardHandoffFresh = ParseBoolAttr(pdir, "GuardHandoffFresh", false) ? 1 : 0;
									ff.recoverHasStart = ParseBoolAttr(pdir, "RecoverStarted", false) ? 1 : 0;
									ff.recoverWeight = ParseFloatAttr(pdir, "RecoverWeight", 0.0f);
									ff.recoverDuration = ParseFloatAttr(pdir, "RecoverDuration", 0.0f);
									ff.guardTransition = ParseBoolAttr(pdir, "GuardTransition", false) ? 1 : 0;
									ff.guardTransitionSeconds = ParseFloatAttr(pdir, "GuardTransSec", 0.0f);
									ff.guardTransitionDuration = ParseFloatAttr(pdir, "GuardTransDur", 0.0f);
									ff.stanceLeadHand = ParseIntAttr(pdir, "StanceLeadHand", 0);
									ff.stanceCrouch = ParseFloatAttr(pdir, "StanceCrouch", 0.0f);
									ff.reactiveDefencePhase = ParseIntAttr(pdir, "ReactPhase", 0);
									ff.reactiveDefenceOption = ParseIntAttr(pdir, "ReactOption", 0);
									ff.walkerFeetValid = ParseBoolAttr(pdir, "WalkerFeetValid", false) ? 1 : 0;
									ff.walkerPlanted[0] = ParseBoolAttr(pdir, "WalkerPlantL", false) ? 1 : 0;
									ff.walkerPlanted[1] = ParseBoolAttr(pdir, "WalkerPlantR", false) ? 1 : 0;

									matStr[0] = 0;
									ParseStrAttr(pdir, "BodyAfterStep", matStr, sizeof(matStr));
									if (matStr[0]) ff.bodyAfterStep = ParseMatrixStr(matStr);
									matStr[0] = 0;
									ParseStrAttr(pdir, "PlacementMat", matStr, sizeof(matStr));
									if (matStr[0]) ff.placementToWorld = ParseMatrixStr(matStr);
									matStr[0] = 0;
									ParseStrAttr(pdir, "LastModelMat", matStr, sizeof(matStr));
									if (matStr[0]) ff.lastModelToPlacement = ParseMatrixStr(matStr);
									matStr[0] = 0;
									ParseStrAttr(pdir, "RootCorr", matStr, sizeof(matStr));
									if (matStr[0]) ff.rootCorrection = ParseMatrixStr(matStr);
									matStr[0] = 0;
									ParseStrAttr(pdir, "PelvisCorr", matStr, sizeof(matStr));
									if (matStr[0]) ff.pelvisCorrection = ParseMatrixStr(matStr);
									matStr[0] = 0;
									ParseStrAttr(pdir, "RootLocal", matStr, sizeof(matStr));
									if (matStr[0]) ff.rootLocalUncorrected = ParseMatrixStr(matStr);
									matStr[0] = 0;
									ParseStrAttr(pdir, "PelvisLocal", matStr, sizeof(matStr));
									if (matStr[0]) ff.pelvisLocalUncorrected = ParseMatrixStr(matStr);
									matStr[0] = 0;
									ParseStrAttr(pdir, "RecoverStartBody", matStr, sizeof(matStr));
									if (matStr[0]) ff.recoverStartBody = ParseMatrixStr(matStr);

									ff.stanceLeadFoot = ParseVec3Attr(pdir, "StanceLead");
									ff.stanceRearFoot = ParseVec3Attr(pdir, "StanceRear");
									ff.poseBodyAnkles[0] = ParseVec3Attr(pdir, "PoseBodyAnkleL");
									ff.poseBodyAnkles[1] = ParseVec3Attr(pdir, "PoseBodyAnkleR");
									ff.walkerAnkles[0] = ParseVec3Attr(pdir, "WalkerFootL");
									ff.walkerAnkles[1] = ParseVec3Attr(pdir, "WalkerFootR");

									ff.unarmedMotionLogged = ParseBoolAttr(pdir, "UGLogged", false) ? 1 : 0;
									ParseStrAttr(pdir, "UGTarget", ff.unarmedTargetGuard, sizeof(ff.unarmedTargetGuard));
									ff.unarmedBlendProgress = ParseFloatAttr(pdir, "UGProgress", 0.0f);
									ff.unarmedSwitchShare = ParseFloatAttr(pdir, "UGSwitchShare", 0.0f);
									ff.unarmedBlendStart = ParseFloatAttr(pdir, "UGBlendStart", 0.0f);
									ff.unarmedBlendElapsed = ParseFloatAttr(pdir, "UGBlendElapsed", 0.0f);
									ff.unarmedRelaxed = ParseBoolAttr(pdir, "UGRelaxed", false) ? 1 : 0;
									ff.unarmedRelaxWeight = ParseFloatAttr(pdir, "UGRelaxWeight", 0.0f);
									ff.unarmedDistance = ParseFloatAttr(pdir, "UGDist", 0.0f);
									ff.unarmedRelaxOut = ParseFloatAttr(pdir, "UGRelaxOut", 0.0f);
									ff.unarmedRelaxIn = ParseFloatAttr(pdir, "UGRelaxIn", 0.0f);
									ParseStrAttr(pdir, "DefChoice", ff.defenceChoiceName, sizeof(ff.defenceChoiceName));
									ff.defenceChoice = ParseIntAttr(pdir, "DefChoiceId", 0);
									ff.defenceWeight = ParseFloatAttr(pdir, "DefWeight", 0.0f);
									ff.neutralisedPush = ParseFloatAttr(pdir, "NeutralPush", 0.0f);
									ParseStrAttr(pdir, "StrikePhase", ff.strikePhaseName, sizeof(ff.strikePhaseName));
									ff.strikePhase = ParseIntAttr(pdir, "StrikePhaseId", 0);
									ff.strikeWeight = ParseFloatAttr(pdir, "StrikeWeight", 0.0f);
									ff.spreadActive = ParseBoolAttr(pdir, "SpreadActive", false) ? 1 : 0;
									ff.spreadPull = ParseFloatAttr(pdir, "SpreadPull", 0.0f);
									ff.gripClampActive = ParseBoolAttr(pdir, "GripClamp", false) ? 1 : 0;
									ff.handTargetValid[0] = ParseBoolAttr(pdir, "HandTargetLValid", false) ? 1 : 0;
									ff.handTargetValid[1] = ParseBoolAttr(pdir, "HandTargetRValid", false) ? 1 : 0;
									ff.handTarget[0] = ParseVec3Attr(pdir, "HandTargetL");
									ff.handSolved[0] = ParseVec3Attr(pdir, "HandSolvedL");
									ff.handTarget[1] = ParseVec3Attr(pdir, "HandTargetR");
									ff.handSolved[1] = ParseVec3Attr(pdir, "HandSolvedR");
									ff.elbowPole[0] = ParseVec3Attr(pdir, "ElbowPoleL");
									ff.elbowPole[1] = ParseVec3Attr(pdir, "ElbowPoleR");
									ff.bustPenUpper[0] = ParseFloatAttr(pdir, "BustPenUpperL", 0.0f);
									ff.bustPenUpper[1] = ParseFloatAttr(pdir, "BustPenUpperR", 0.0f);
									ff.bustPenFore[0] = ParseFloatAttr(pdir, "BustPenForeL", 0.0f);
									ff.bustPenFore[1] = ParseFloatAttr(pdir, "BustPenForeR", 0.0f);
									ff.bustFlare[0] = ParseFloatAttr(pdir, "BustElbowFlareL", 0.0f) * 0.017453293f;
									ff.bustFlare[1] = ParseFloatAttr(pdir, "BustElbowFlareR", 0.0f) * 0.017453293f;
									ff.bustPenUpperAfter[0] = ParseFloatAttr(pdir, "BustPenUpperAfterL", 0.0f);
									ff.bustPenUpperAfter[1] = ParseFloatAttr(pdir, "BustPenUpperAfterR", 0.0f);
									ff.handRawGuard[0] = ParseVec3Attr(pdir, "HTRawGuardL");
									ff.handRawGuard[1] = ParseVec3Attr(pdir, "HTRawGuardR");
									ff.handAfterTwitch[0] = ParseVec3Attr(pdir, "HTAfterTwitchL");
									ff.handAfterTwitch[1] = ParseVec3Attr(pdir, "HTAfterTwitchR");
									ff.handAfterBlock[0] = ParseVec3Attr(pdir, "HTAfterBlockL");
									ff.handAfterBlock[1] = ParseVec3Attr(pdir, "HTAfterBlockR");
									ff.handAfterRecoil[0] = ParseVec3Attr(pdir, "HTAfterRecoilL");
									ff.handAfterRecoil[1] = ParseVec3Attr(pdir, "HTAfterRecoilR");
									ff.handAfterTrunk[0] = ParseVec3Attr(pdir, "HTAfterTrunkL");
									ff.handAfterTrunk[1] = ParseVec3Attr(pdir, "HTAfterTrunkR");
									ff.handSpringIn[0] = ParseVec3Attr(pdir, "HTSpringInL");
									ff.handSpringIn[1] = ParseVec3Attr(pdir, "HTSpringInR");
									ff.handSpringPos[0] = ParseVec3Attr(pdir, "SpringPosL");
									ff.handSpringPos[1] = ParseVec3Attr(pdir, "SpringPosR");
									ff.handSpringVel[0] = ParseVec3Attr(pdir, "SpringVelL");
									ff.handSpringVel[1] = ParseVec3Attr(pdir, "SpringVelR");
									ff.drawnSkeleton[0] = ParseVec3Attr(pdir, "DrawnSkelL");
									ff.drawnSkeleton[1] = ParseVec3Attr(pdir, "DrawnSkelR");
									ff.drawnFacing[0] = ParseVec3Attr(pdir, "DrawnFacingL");
									ff.drawnFacing[1] = ParseVec3Attr(pdir, "DrawnFacingR");
									ff.lastModelYawDeg = ParseFloatAttr(pdir, "LastModelYaw", 0.0f);
									ff.armChase[0] = ParseIntAttr(pdir, "UAChaseL", 0);
									ff.armChase[1] = ParseIntAttr(pdir, "UAChaseR", 0);
									ff.armDelay[0] = ParseFloatAttr(pdir, "UADelayL", 0.0f);
									ff.armDelay[1] = ParseFloatAttr(pdir, "UADelayR", 0.0f);
									ff.armPhase[0] = ParseFloatAttr(pdir, "UAPhaseL", 0.0f);
									ff.armPhase[1] = ParseFloatAttr(pdir, "UAPhaseR", 0.0f);
									ff.armHz[0] = ParseFloatAttr(pdir, "UAHzL", 0.0f);
									ff.armHz[1] = ParseFloatAttr(pdir, "UAHzR", 0.0f);
									ff.armTarget[0] = ParseVec3Attr(pdir, "UATargetL");
									ff.armTarget[1] = ParseVec3Attr(pdir, "UATargetR");
									ff.relaxDelay = ParseFloatAttr(pdir, "UARelaxDelay", 0.0f);
									ff.relaxPendingFor = ParseFloatAttr(pdir, "UARelaxPending", -1.0f);
									ParseStrAttr(pdir, "TauntKind", ff.tauntKind, sizeof(ff.tauntKind));
									ff.tauntWeight = ParseFloatAttr(pdir, "TauntWeight", 0.0f);
									ff.tauntSince = ParseFloatAttr(pdir, "TauntSince", 0.0f);
									ParseStrAttr(pdir, "ComboStep", ff.comboStepName, sizeof(ff.comboStepName));
									ff.comboStep = ParseIntAttr(pdir, "ComboStepId", 0);
									ParseStrAttr(pdir, "ComboConfirm", ff.comboConfirm, sizeof(ff.comboConfirm));
									ParseStrAttr(pdir, "ComboOpening", ff.comboOpening, sizeof(ff.comboOpening));
									ff.comboJabAim = ParseVec3Attr(pdir, "ComboJabAim");
									ff.comboCrossAim = ParseVec3Attr(pdir, "ComboCrossAim");

									{
										CombatRootShift& rs = ff.rootShift;
										rs.valid = ParseIntAttr(pdir, "RootShiftValid", 0);
										rs.writes = ParseIntAttr(pdir, "RootWrites", 0);
										rs.root = ParseVec3Attr(pdir, "RootWorld");
										rs.total = ParseVec3Attr(pdir, "RootDelta");
										rs.attributed = ParseVec3Attr(pdir, "RootAttributed");
										rs.unattributed = ParseVec3Attr(pdir, "RootUnattributed");
										for (int32 k = 0; k < ROOT_SHIFT_COUNT; k++) rs.source[k] = ParseVec3Attr(pdir, ROOT_SHIFT_ATTRIBUTES[k]);
										rs.pelvis = ParseVec3Attr(pdir, "PelvisWorld");
										rs.pelvisTotal = ParseVec3Attr(pdir, "PelvisDelta");
										rs.pelvisTurn = ParseVec3Attr(pdir, "PelvisShiftTurn");
										for (int32 k = 0; k < PELVIS_SHIFT_COUNT; k++) rs.pelvisSource[k] = ParseVec3Attr(pdir, PELVIS_SHIFT_ATTRIBUTES[k]);
										rs.pelvisAttributed = ParseVec3Attr(pdir, "PelvisAttributed");
										rs.pelvisUnattributed = ParseVec3Attr(pdir, "PelvisUnattributed");
										for (int32 k = 0; k < 2; k++)
										{
											static constexpr cstr FOOT_ATTRIBUTES[2][6] =
											{
												{ "RootFootWorldL", "RootFootPlantedL", "RootFootSwingL", "RootFootSlideL", "RootFootStepPhaseL", "RootFootStrideL" },
												{ "RootFootWorldR", "RootFootPlantedR", "RootFootSwingR", "RootFootSlideR", "RootFootStepPhaseR", "RootFootStrideR" },
											};
											rs.foot[k] = ParseVec3Attr(pdir, FOOT_ATTRIBUTES[k][0]);
											rs.footPlanted[k] = ParseIntAttr(pdir, FOOT_ATTRIBUTES[k][1], 0);
											rs.footSwing[k] = ParseIntAttr(pdir, FOOT_ATTRIBUTES[k][2], 0);
											rs.footSlide[k] = ParseFloatAttr(pdir, FOOT_ATTRIBUTES[k][3], 0.0f);
											rs.footPhase[k] = ParseFloatAttr(pdir, FOOT_ATTRIBUTES[k][4], 0.0f);
											rs.footStride[k] = ParseFloatAttr(pdir, FOOT_ATTRIBUTES[k][5], 0.0f);
										}
										rs.feetGap = ParseFloatAttr(pdir, "RootFeetGap", 0.0f);
											rs.sweepTest = ParseIntAttr(pdir, "SweepTest", 0);
											rs.sweepFraction = ParseFloatAttr(pdir, "SweepFraction", 1.0f);
											rs.sweepMissedInstant = ParseIntAttr(pdir, "SweepMissedInstant", 0);
											rs.aimTargetZ = ParseFloatAttr(pdir, "AimTargetZ", 0.0f);
											rs.aimCarryComp = ParseFloatAttr(pdir, "AimCarryComp", 0.0f);
											rs.aimWeight = ParseFloatAttr(pdir, "AimWeight", 0.0f);
											rs.aimTipGap = ParseFloatAttr(pdir, "AimTipGap", -1.0f);
											rs.aimStrikeZ = ParseFloatAttr(pdir, "AimStrikeZ", 0.0f);
											rs.aimLimit = ParseFloatAttr(pdir, "AimLimit", 0.0f);
											rs.aimIntentPos = ParseVec3Attr(pdir, "AimIntentPos");
											rs.aimIntentBlade = ParseVec3Attr(pdir, "AimIntentBlade");
											rs.aimSwingPos = ParseVec3Attr(pdir, "AimSwingPos");
											rs.aimSwingBlade = ParseVec3Attr(pdir, "AimSwingBlade");
											rs.aimAppliedY = ParseFloatAttr(pdir, "AimAppliedY", 0.0f);
											rs.aimAppliedZ = ParseFloatAttr(pdir, "AimAppliedZ", 0.0f);
											rs.aimTargetY = ParseFloatAttr(pdir, "AimTargetY", 0.0f);
											rs.swingMirrored = ParseIntAttr(pdir, "SwingMirrored", 0);
											rs.aimPredCrossTime = ParseFloatAttr(pdir, "AimPredCrossTime", -1.0f);
											rs.aimPredCrossPos = ParseVec3Attr(pdir, "AimPredCrossPos");
											rs.aimArmDelay = ParseFloatAttr(pdir, "AimArmDelay", 0.0f);
											rs.aimOffsetFrozen = ParseIntAttr(pdir, "AimOffsetFrozen", 0);
											rs.aimMirrorBlend = ParseFloatAttr(pdir, "AimMirrorBlend", 0.0f);
									}

									if (nBones > 0)
									{
										CombatBonePose* fb = outLog.bonePoses.data() + (framePos * COMBAT_LOG_MAX_FIGHTERS + (size_t)fIdx) * (size_t)nBones;
										for (size_t bi = 0; bi < pdir.NumberOfChildren(); ++bi)
										{
											auto& bdir = pdir.GetChild(bi);
											if (!EqI(bdir.FQName(), "B")) continue;
											int32 start = clamp(ParseIntAttr(bdir, "Start", 0), 0, nBones - 1);
											const auto* da = bdir.FindAttributeByName("Data");
											if (!da) continue;
											const char* p = AsString(da->Value()).c_str();
											int32 idx = start;
											while (p && *p && idx < nBones)
											{
												float vals[7] = { 0, 0, 0, 0, 0, 0, 1 };
												int32 vc = 0;
												while (vc < 7 && *p && *p != ';')
												{
													char* endPtr = nullptr;
													float fv = strtof(p, &endPtr);
													if (endPtr == p) break;
													vals[vc++] = SanitizeFloat(fv);
													p = endPtr;
													while (*p == ' ' || *p == '	') ++p;
												}
												if (vc == 7)
												{
													fb[idx].localPos = Vec3{ vals[0], vals[1], vals[2] };
													fb[idx].localRot = Quat{ { vals[3], vals[4], vals[5] }, vals[6] };
												}
												while (*p && *p != ';') ++p;
												if (*p == ';') ++p;
												++idx;
											}
										}
									}
								}
							}
						}
					}
				}
			});

			if (!foundRoot || outLog.frames.empty())
			{
				if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Invalid or empty combat log SEXML.");
				return false;
			}
			if (outStatus && outStatusCapacity > 0)
			{
				SafeFormat(outStatus, outStatusCapacity, "Loaded %d frames (indices %llu..%llu)",
					(int32)outLog.frames.size(),
					(unsigned long long)outLog.frames.front().frameIndex,
					(unsigned long long)outLog.frames.back().frameIndex);
			}
			return true;
		}
		catch (IException& ex)
		{
			if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "SEXML parse error: %s", ex.Message());
			return false;
		}
		catch (...)
		{
			if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Out of memory parsing combat log SEXML.");
			return false;
		}
	}

	void ListSavedCombatLogs(Platform& platform, OUT std::vector<HString>& outFileNames)
	{
		outFileNames.clear();
		try
		{
			EnsureDir(platform, COMBAT_LOG_DIR_PING);
			HairResourceListing listing(platform, COMBAT_LOG_DIR_PING);
			platform.plumbing.utilities.EnumerateFiles(listing, COMBAT_LOG_DIR_PING);
			size_t extLen = strlen(COMBAT_LOG_EXT);
			for (const auto& name : listing.names)
			{
				size_t len = (size_t)name.length();
				if (len > extLen && EqI(name.c_str() + len - extLen, COMBAT_LOG_EXT))
				{
					outFileNames.push_back(name);
				}
			}
			// Newest first by the file's last write time: the DD_MM_YY date in the name does not sort by time
			std::vector<std::pair<uint64, HString>> timed;
			for (const auto& name : outFileNames)
			{
				char pingPath[256] = {};
				SafeFormat(pingPath, "%s/%s", COMBAT_LOG_DIR_PING, name.c_str());
				WideFilePath sysPath;
				platform.os.installation.ConvertPingPathToSysPath(pingPath, OUT sysPath);
				IO::FileStamp stamp{};
				uint64 t = IO::TryGetFileStamp(sysPath, stamp) ? stamp.writeTime : 0;
				timed.push_back(std::make_pair(t, name));
			}
			std::sort(timed.begin(), timed.end(), [](const std::pair<uint64, HString>& a, const std::pair<uint64, HString>& b)
			{
				if (a.first != b.first) return a.first > b.first;
				return strcmp(a.second.c_str(), b.second.c_str()) > 0;
			});
			outFileNames.clear();
			for (const auto& t : timed) outFileNames.push_back(t.second);
		}
		catch (IException&)
		{
		}
	}

	bool LoadCombatLogSEXML(Platform& platform, cstr fileName, OUT CombatLogData& outLog, OUT char* outStatus, size_t outStatusCapacity)
	{
		outLog = CombatLogData{};
		if (!fileName || !*fileName)
		{
			if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "No combat log selected.");
			return false;
		}

		char pingPath[256] = {};
		SafeFormat(pingPath, "%s/%s", COMBAT_LOG_DIR_PING, fileName);

		try
		{
			WideFilePath sysPath;
			platform.os.installation.ConvertPingPathToSysPath(pingPath, OUT sysPath);
			if (!IO::IsFileExistant(sysPath))
			{
				if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Combat log not found: %s", fileName);
				return false;
			}

			HairSEXMLResource resource;
			if (!resource.TryLoad(platform, pingPath))
			{
				if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Failed to load combat log: %s", fileName);
				return false;
			}
			if (resource.buffer->Length() > COMBAT_LOG_MAX_SEXML_BYTES)
			{
				if (outStatus && outStatusCapacity > 0)
				{
					SafeFormat(outStatus, outStatusCapacity, "Combat log %s is %.1f MB, exceeding the 256 MB SEXML load limit.",
						fileName, (double)resource.buffer->Length() / (1024.0 * 1024.0));
				}
				return false;
			}
			std::vector<char> text = resource.Text();
			return ParseCombatLogFromSEXML(text.data(), resource.buffer->Length(), pingPath, OUT outLog, outStatus, outStatusCapacity);
		}
		catch (IException& ex)
		{
			if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "Load error: %s", ex.Message());
			return false;
		}
	}

	bool SaveCombatLogClipSEXML(
		Platform& platform,
		const CombatLogData& log,
		int32 startPos,
		int32 endPos,
		cstr sourceFileName,
		OUT char* outSavedFileName,
		size_t outFileNameCapacity,
		OUT char* outStatus,
		size_t outStatusCapacity)
	{
		if (log.frames.empty())
		{
			if (outStatus && outStatusCapacity > 0) SafeFormat(outStatus, outStatusCapacity, "No combat log loaded.");
			return false;
		}

		int32 nTotal = (int32)log.frames.size();
		int32 s = clamp(startPos, 0, nTotal - 1);
		int32 e = clamp(endPos, s, nTotal - 1);
		int32 clipCount = e - s + 1;

		uint64 startFrameIdx = log.frames[(size_t)s].frameIndex;
		uint64 endFrameIdx = log.frames[(size_t)e].frameIndex;

		// Resolve equipment state in force at startFrameIdx, and keep only changes strictly inside (startFrameIdx, endFrameIdx]
		CombatSessionHeader clipHeader = log.header;
		std::vector<CombatEquipChangeEvent> clipChanges;
		for (const auto& ev : log.equipChanges)
		{
			if (ev.frameIndex <= startFrameIdx)
			{
				if (ev.fighterIndex >= 0 && ev.fighterIndex < COMBAT_LOG_MAX_FIGHTERS)
				{
					clipHeader.fighters[ev.fighterIndex] = ev.equip;
				}
			}
			else if (ev.frameIndex <= endFrameIdx)
			{
				clipChanges.push_back(ev);
			}
		}

		// Effect events inside the clip, and those before it back to the last clear, so cuts already on her at the clip start are still shown
		std::vector<CombatEffectEvent> clipEffects;
		{
			size_t first = 0;
			for (size_t i = 0; i < log.effectEvents.size(); ++i)
			{
				if (log.effectEvents[i].frameIndex > startFrameIdx) break;
				if (log.effectEvents[i].type == (int32)ECombatEffectEvent::Clear) first = i;
			}
			for (size_t i = first; i < log.effectEvents.size(); ++i)
			{
				if (log.effectEvents[i].frameIndex > endFrameIdx) break;
				// Sparks and drops from before the clip have died, and would otherwise all burst out on its first frame
				const int32 type = log.effectEvents[i].type;
				const bool isFlying = type == (int32)ECombatEffectEvent::Sparks || type == (int32)ECombatEffectEvent::Blood;
				if (isFlying && log.effectEvents[i].frameIndex < startFrameIdx) continue;
				clipEffects.push_back(log.effectEvents[i]);
			}
		}

		int32 nBones = clamp(log.header.boneCount, 0, COMBAT_LOG_MAX_BONES);
		const CombatBonePose* boneSlice = (nBones > 0 && !log.bonePoses.empty())
			? log.bonePoses.data() + (size_t)s * COMBAT_LOG_MAX_FIGHTERS * (size_t)nBones
			: nullptr;

		std::vector<char> sexmlText;
		if (!SerializeCombatLogToSEXML(
			clipHeader,
			clipChanges.empty() ? nullptr : clipChanges.data(),
			(int32)clipChanges.size(),
			log.frames.data() + s,
			log.fighterFrames.data() + (size_t)s * COMBAT_LOG_MAX_FIGHTERS,
			boneSlice,
			clipCount,
			OUT sexmlText,
			outStatus,
			outStatusCapacity,
			clipEffects.empty() ? nullptr : clipEffects.data(),
			(int32)clipEffects.size()))
		{
			return false;
		}

		char fileName[192] = {};
		FormatLoopClipFileName(platform, sourceFileName, startFrameIdx, endFrameIdx, OUT fileName, sizeof(fileName));
		if (!WriteTextToCombatLogFile(platform, fileName, sexmlText, outStatus, outStatusCapacity))
		{
			return false;
		}

		if (outSavedFileName && outFileNameCapacity > 0) CopyFixedStr(outSavedFileName, outFileNameCapacity, fileName);
		if (outStatus && outStatusCapacity > 0)
		{
			SafeFormat(outStatus, outStatusCapacity, "Saved loop %s (%d frames, %llu..%llu)",
				fileName, clipCount, (unsigned long long)startFrameIdx, (unsigned long long)endFrameIdx);
		}
		return true;
	}
}
