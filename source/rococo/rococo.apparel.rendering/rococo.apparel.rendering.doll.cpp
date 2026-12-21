// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The doll SEXML of a dressed doll: the doll, the textures of its sections, its skin folds and its body capsules, read as the animatrix reads them (animatrix.config.cpp)

#include "rococo.apparel.rendering.internal.h"
#include <rococo.io.h>
#include <rococo.sexml.h>
#include <rococo.functional.h>
#include <rococo.strings.h>
#include <sexy.types.h>
#include <Sexy.S-Parser.h>
#include <string.h>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Sex;
using namespace Rococo::Sex::SEXML;
using namespace Rococo::Apparel;

namespace
{
	constexpr cstr DOLL_FOLDER = "!animatrix/dolls/";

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

	Vec3 GetVec3(const ISEXMLAttribute& a)
	{
		auto& v = AsSmallVector(a.Value());
		if (v.NumberOfDimensions() != 3)
		{
			ThrowSex(a.S(), "Expecting (#Vec3 %s x y z)", a.Name());
		}
		return Vec3{ (float)v.X()[0], (float)v.X()[1], (float)v.X()[2] };
	}

	void ThrowUnknown(const ISEXMLDirective& d, const ISEXMLAttribute& a)
	{
		ThrowSex(a.S(), "Unknown attribute %s in (%s ...). Remove it or correct its name", a.Name(), d.FQName());
	}

	const cstr bodyPartNames[] = { "Pelvis", "Torso", "Head", "UpperArm", "Forearm", "Thigh", "Shin" };

	Dolls::Weapons::EBodyPart ParseBodyPart(const ISEXMLAttribute& a)
	{
		cstr text = GetString(a);
		for (size_t i = 0; i < sizeof bodyPartNames / sizeof bodyPartNames[0]; i++)
		{
			if (Eq(text, bodyPartNames[i])) return (Dolls::Weapons::EBodyPart)i;
		}

		char known[256] = { 0 };
		StackStringBuilder sb(known, sizeof known, StringBuilder::BUILD_EXISTING);
		for (size_t i = 0; i < sizeof bodyPartNames / sizeof bodyPartNames[0]; i++)
		{
			sb.AppendFormat("%s%s", i > 0 ? ", " : "", bodyPartNames[i]);
		}
		ThrowSex(a.S(), "Unknown body part %s. Known: %s", text, known);
		return Dolls::Weapons::EBodyPart::Torso;
	}

	void ParseDoll(const ISEXMLDirective& d, DollDescription& doll)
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
				if (n > MAX_DOLL_APPENDAGES)
				{
					ThrowSex(a.S(), "At most %d appendages. Remove the extra appendages from (#List Appendages ...)", (int32)MAX_DOLL_APPENDAGES);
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
			else if (Eq(name, "ModelForward")) doll.modelForward = GetVec3(a);
			else ThrowUnknown(d, a);
		}
	}

	void ParseSection(const ISEXMLDirective& d, DollDescription& doll)
	{
		if (doll.sectionCount >= MAX_DOLL_SECTIONS)
		{
			ThrowSex(d.S(), "At most %d (Section ...) directives. Remove the extra (Section ...) directives", (int32)MAX_DOLL_SECTIONS);
		}

		auto& s = doll.sections[doll.sectionCount++];
		s = DollSectionDescription();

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

	void ParseSkinFold(const ISEXMLDirective& d, DollDescription& doll)
	{
		if (doll.skinFoldCount >= MAX_DOLL_SKIN_FOLDS)
		{
			ThrowSex(d.S(), "At most %d (SkinFold ...) directives. Remove the extra (SkinFold ...) directives", (int32)MAX_DOLL_SKIN_FOLDS);
		}

		auto& f = doll.skinFolds[doll.skinFoldCount++];
		f = DollSkinFoldDescription();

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

	// (BodyCapsule (Name ...) (Part Torso) (From <bone>) (To <bone>) (Radius ...)) of a doll file
	void ParseBodyCapsule(const ISEXMLDirective& d, DollDescription& doll)
	{
		if (doll.capsuleCount >= MAX_DOLL_BODY_CAPSULES)
		{
			ThrowSex(d.S(), "At most %d (BodyCapsule ...) directives. Remove the extra (BodyCapsule ...) directives", (int32)MAX_DOLL_BODY_CAPSULES);
		}

		Dolls::Weapons::BodyCapsuleSettings c;
		for (size_t i = 0; i < d.NumberOfAttributes(); i++)
		{
			auto& a = d.GetAttributeByIndex(i);
			cstr name = a.Name();
			if (Eq(name, "Name")) c.name = GetString(a);
			else if (Eq(name, "Part")) c.part = ParseBodyPart(a);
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
		doll.capsules[doll.capsuleCount++] = c;
	}

	void ParseDollDirectives(const ISEXMLDirectiveList& items, DollDescription& doll)
	{
		bool hasDoll = false;
		for (size_t i = 0; i < items.NumberOfDirectives(); i++)
		{
			auto& d = items[i];
			cstr fqName = d.FQName();
			if (Eq(fqName, "Doll"))
			{
				if (hasDoll)
				{
					ThrowSex(d.S(), "The doll file has more than one (Doll ...) directive. Keep one (Doll ...)");
				}
				ParseDoll(d, doll);
				hasDoll = true;
			}
			else if (Eq(fqName, "Section")) ParseSection(d, doll);
			else if (Eq(fqName, "SkinFold")) ParseSkinFold(d, doll);
			else if (Eq(fqName, "BodyCapsule")) ParseBodyCapsule(d, doll);
			// For the animatrix and the Weapons mode, not for the apparel
			else if (Eq(fqName, "FaceNode")) continue;
			else if (Eq(fqName, "WeaponHand")) continue;
			else if (Eq(fqName, "Gaze")) continue;
			else if (Eq(fqName, "TargetSpot")) continue;
			else ThrowSex(d.S(), "Unknown directive (%s ...) in a doll file. Known: Doll, Section, SkinFold, BodyCapsule, and FaceNode, WeaponHand, Gaze and TargetSpot, which are skipped. Remove it or correct its name", fqName);
		}

		if (!hasDoll)
		{
			ThrowSex(items.S(), "The doll file has no (Doll ...) directive. Add a (Doll ...) directive that gives at least (Path ...), (Body ...), (LeftLeg ...) and (RightLeg ...)");
		}
	}
}

namespace Rococo::Apparel
{
	void RequireDollDescription(cstr name, const DollDescription& doll)
	{
		if (doll.path.length() == 0) Throw(0, "%s: (Doll ...) needs a (Path <ping-path>), the ping path of the doll", name);
		if (doll.body.length() == 0) Throw(0, "%s: (Doll ...) needs a (Body <sub-model>), the sub model that walks", name);
		if (doll.leftLeg.length() == 0 || doll.rightLeg.length() == 0) Throw(0, "%s: (Doll ...) needs (LeftLeg \"...\") and (RightLeg \"...\"): the bone chains of the legs, hip to ankle", name);
	}

	void ParseDollSexml(cstr name, cstr sexmlText, DollDescription& doll)
	{
		doll = DollDescription();

		try
		{
			OS::ParseSXMLFromString(name, sexmlText, [&doll](const ISEXMLDirectiveList& items)
				{
					ParseDollDirectives(items, doll);
				});
		}
		catch (ParseException& ex)
		{
			// The parse exception gives the line and column, so the message says where to correct the file
			Throw(0, "%s(%d,%d): %s", name, ex.Start().y, ex.Start().x, ex.Message());
		}

		RequireDollDescription(name, doll);
	}

	void ToDollPing(cstr name, char* ping, size_t capacity)
	{
		if (name == nullptr || *name == 0)
		{
			*ping = 0;
		}
		else if (*name == '!' || *name == '#')
		{
			SafeFormat(ping, capacity, "%s", name);
		}
		else
		{
			SafeFormat(ping, capacity, "%s%s%s", DOLL_FOLDER, name, EndsWith(name, ".sexml") ? "" : ".doll.sexml");
		}
	}

	void LoadDollDescription(IO::IInstallation& installation, cstr pingPath, DollDescription& doll)
	{
		AutoFree<IExpandingBuffer> buffer = CreateExpandingBuffer(64_kilobytes);

		try
		{
			installation.LoadResource(pingPath, *buffer, 4_megabytes);
		}
		catch (IException& ex)
		{
			Throw(ex.ErrorCode(), "The doll file %s could not be loaded: %s. Check that the file is in content, or give its ping path starting with ! or #, or the name of a doll file in !animatrix/dolls/", pingPath, ex.Message());
		}

		// The buffer is not null terminated
		size_t len = buffer->Length();
		char* copy = new char[len + 1];
		memcpy(copy, buffer->GetData(), len);
		copy[len] = 0;
		HString text = copy;
		delete[] copy;

		ParseDollSexml(pingPath, text.c_str(), doll);
	}
}
