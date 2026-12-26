// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include "animatrix.impl.h"
#include <algorithm>

// Helpers that turn the animatrix's own doll and garment settings into what the doll dresser of rococo.apparel.rendering takes, shared by the locomotion, Weapons and Cloth stages

namespace Rococo::Animatrix
{
	// Copies the doll the animatrix config gives, whether it was read from a doll file or defined inline, into the description rococo.apparel.rendering takes
	void ToDollDescription(const DollSettings& src, OUT Apparel::DollDescription& dst)
	{
		dst = Apparel::DollDescription();
		dst.path = src.path;
		dst.assetFolder = src.assetFolder;
		dst.body = src.body;
		dst.appendageCount = min(src.appendageCount, (int32)Apparel::MAX_DOLL_APPENDAGES);
		for (int32 i = 0; i < dst.appendageCount; i++) dst.appendages[i] = src.appendages[i];
		dst.leftLeg = src.leftLeg;
		dst.rightLeg = src.rightLeg;
		dst.leftArm = src.leftArm;
		dst.rightArm = src.rightArm;
		dst.spine = src.spine;
		dst.pelvis = src.pelvis;
		dst.modelForward = src.modelForward;
		dst.face = src.face;
		dst.armSwing = src.armSwing;
		dst.sectionCount = min(src.sectionCount, (int32)Apparel::MAX_DOLL_SECTIONS);
		for (int32 i = 0; i < dst.sectionCount; i++)
		{
			auto& a = src.sections[i];
			auto& b = dst.sections[i];
			b.subModel = a.subModel;
			b.index = a.index;
			b.colour = a.colour;
			b.normal = a.normal;
			b.srmf = a.srmf;
			b.hairTangent = a.hairTangent;
			b.alphaClip = a.alphaClip;
			b.hidden = a.hidden;
			b.twoSided = a.twoSided;
		}
		dst.skinFoldCount = min(src.skinFoldCount, (int32)Apparel::MAX_DOLL_SKIN_FOLDS);
		for (int32 i = 0; i < dst.skinFoldCount; i++)
		{
			dst.skinFolds[i].subModel = src.skinFolds[i].subModel;
			dst.skinFolds[i].helperBones = src.skinFolds[i].helperBones;
		}
		dst.capsuleCount = min(src.weaponRig.capsuleCount, (int32)Apparel::MAX_DOLL_BODY_CAPSULES);
		for (int32 i = 0; i < dst.capsuleCount; i++) dst.capsules[i] = src.weaponRig.capsules[i];
	}

	// Builds the outfit the doll dresser is given from a stage's garment settings, which garments are shown, and which kind of shirt the stage uses
	Apparel::Outfit MakeDressedOutfit(const ShirtSettings& shirt, const TrousersSettings& trousers, const ShoeSettings& soles, const TightsSettings& tights, const BodywearSettings& bodywear, bool isShirtShown, bool isTrousersShown, bool isSolesShown, bool isTightsShown, bool isBodywearShown, Apparel::EShirtKind shirtKind)
	{
		Apparel::Outfit o;
		o.shirt = shirt;
		o.trousers = trousers;
		o.soles = soles;
		o.tights = tights;
		o.bodywear = bodywear;
		o.isShirtShown = isShirtShown;
		o.isTrousersShown = isTrousersShown;
		o.isSolesShown = isSolesShown;
		o.isTightsShown = isTightsShown;
		o.isBodywearShown = isBodywearShown;
		o.shirtKind = shirtKind;
		return o;
	}
}
