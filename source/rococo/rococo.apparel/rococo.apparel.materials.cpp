// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The colour, material and weave fallback rules of the apparel, apart from the renderer: which weave shader to fall back to, the shirt's base material,
// how the shirt's body, sleeves, cuffs, cuff lips, collar and collar crease are dyed, the trousers' colour, and the shoes' sole and upper colours with the AO rim.
// The caller checks whether the renderer has a weave shader, loads the fabric texture, and fills the texture ids of a material that keeps them
#include <rococo.apparel.materials.h>
#include <rococo.apparel.shirt.h>
#include <rococo.apparel.trousers.h>
#include <rococo.apparel.footwear.h>
#include <rococo.apparel.bodywear.h>
#include <rococo.maths.h>

namespace Rococo::Apparel
{
	namespace
	{
		const RGBAb SHIRT_WOOL_COLOUR(128, 125, 121, 255); // The average colour of the fabric.wool colour map, used when the weave shader dyes the cloth with the vertex colour
		const RGBAb SHIRT_FLAT_COLOUR(70, 96, 150, 255);   // The shirt without a weave shader and without the fabric.wool material

		// A flat coloured material with no textures, as the renderer's MaterialVertexData::Untextured stores it: colour alpha 0
		GarmentMaterial FlatMaterial(RGBAb colour, float gloss)
		{
			GarmentMaterial m;
			m.colour = RGBAb(colour.red, colour.green, colour.blue, 0);
			m.gloss = gloss;
			m.keepsTextures = false;
			return m;
		}

		// The preset colour of a shirt part, with alpha 0. False for MatchBodice and for a colour that is not a preset
		bool PresetTint(EGarmentColour colour, OUT RGBAb& tint)
		{
			switch (colour)
			{
			case EGarmentColour::White: tint = RGBAb(244, 244, 246, 0); return true;
			case EGarmentColour::Black: tint = RGBAb(34, 34, 40, 0); return true;
			case EGarmentColour::Red:   tint = RGBAb(196, 44, 44, 0); return true;
			case EGarmentColour::Blue:  tint = RGBAb(52, 112, 212, 0); return true;
			case EGarmentColour::Green: tint = RGBAb(46, 148, 76, 0); return true;
			case EGarmentColour::Navy:  tint = RGBAb(34, 52, 108, 0); return true;
			case EGarmentColour::Gold:  tint = RGBAb(218, 174, 48, 0); return true;
			default: return false;
			}
		}

		GarmentMaterial Darken(GarmentMaterial m, float factor)
		{
			m.colour = RGBAb((uint8)(m.colour.red * factor), (uint8)(m.colour.green * factor), (uint8)(m.colour.blue * factor), m.colour.alpha);
			return m;
		}
	}

	EShirtWeave ChooseAvailableWeave(EShirtWeave requested, bool isRequestedAvailable, bool isPlainAvailable, OUT bool& outHasWeave)
	{
		if (isRequestedAvailable)
		{
			outHasWeave = true;
			return requested;
		}
		if (requested != EShirtWeave::Plain && isPlainAvailable)
		{
			outHasWeave = true;
			return EShirtWeave::Plain;
		}
		outHasWeave = false;
		return EShirtWeave::Plain;
	}

	GarmentMaterial ShirtBaseMaterial(bool hasWeave, bool isFabricLoaded)
	{
		if (hasWeave)
		{
			// The weave shader dyes the cloth with the vertex colour, so the bodice is the wool's average colour and no fabric texture is used
			return FlatMaterial(SHIRT_WOOL_COLOUR, 0.05f);
		}
		if (isFabricLoaded)
		{
			GarmentMaterial m;
			m.colour = RGBAb(255, 255, 255, 255);
			m.gloss = 0.05f;
			m.keepsTextures = true;
			return m;
		}
		return FlatMaterial(SHIRT_FLAT_COLOUR, 0.05f);
	}

	GarmentMaterial DyeShirtMaterial(const GarmentMaterial& baseMaterial, EGarmentColour colour)
	{
		if (colour == EGarmentColour::MatchBodice) return baseMaterial;

		RGBAb tint;
		if (!PresetTint(colour, tint)) return baseMaterial;

		if (baseMaterial.keepsTextures)
		{
			GarmentMaterial m = baseMaterial;
			// Alpha blends the fabric colour texture over the vertex colour (~19% weave, ~81% crisp colour) while keeping the wool normal map
			m.colour = RGBAb(tint.red, tint.green, tint.blue, 48);
			return m;
		}
		return FlatMaterial(tint, baseMaterial.gloss);
	}

	GarmentMaterial TintShirtMaterial(const GarmentMaterial& baseMaterial, RGBAb tint)
	{
		if (baseMaterial.keepsTextures)
		{
			GarmentMaterial m = baseMaterial;
			m.colour = RGBAb(tint.red, tint.green, tint.blue, 48);
			return m;
		}
		return FlatMaterial(RGBAb(tint.red, tint.green, tint.blue, 255), baseMaterial.gloss);
	}

	void GetShirtPartMaterials(const GarmentMaterial& baseMaterial, const ShirtSettings& settings, OUT GarmentMaterial parts[SHIRT_MATERIAL_KIND_COUNT])
	{
		GarmentMaterial body = settings.useCustomBodyColour ? TintShirtMaterial(baseMaterial, settings.customBodyColour) : DyeShirtMaterial(baseMaterial, settings.bodyColour);
		GarmentMaterial sleeve = settings.useCustomSleeveColour ? TintShirtMaterial(body, settings.customSleeveColour) : DyeShirtMaterial(body, settings.sleeveColour);
		GarmentMaterial cuff = settings.useCustomCuffColour ? TintShirtMaterial(body, settings.customCuffColour) : settings.cuffColour == EGarmentColour::MatchBodice ? sleeve : DyeShirtMaterial(body, settings.cuffColour);
		parts[(int32)EShirtMaterialKind::Bodice] = body;
		parts[(int32)EShirtMaterialKind::Sleeve] = sleeve;
		parts[(int32)EShirtMaterialKind::CuffBand] = cuff;
		parts[(int32)EShirtMaterialKind::CuffLip] = Darken(cuff, 0.45f);
		parts[(int32)EShirtMaterialKind::Collar] = body;
		parts[(int32)EShirtMaterialKind::CollarCrease] = Darken(body, 0.65f);
	}

	GarmentMaterial TrousersMaterial(const TrousersSettings& settings)
	{
		RGBAb fallback(58, 64, 84, 255);
		RGBAb tint = fallback;
		if (settings.useCustomColour)
		{
			tint = RGBAb(settings.customColour.red, settings.customColour.green, settings.customColour.blue, 255);
		}
		else
		{
			RGBAb preset;
			if (PresetTint(settings.colour, preset)) tint = RGBAb(preset.red, preset.green, preset.blue, 255);
		}
		return FlatMaterial(tint, clamp(settings.gloss, 0.0f, 1.0f));
	}

	RGBAb ShoeCornerColour(const ShoeSettings& settings, bool isUpper, float ao)
	{
		RGBAb tint = isUpper ? RGBAb(settings.upperColour.red, settings.upperColour.green, settings.upperColour.blue, 255) : RGBAb(settings.colour.red, settings.colour.green, settings.colour.blue, 255);
		RGBAb col = FlatMaterial(tint, 0.0f).colour;
		if (ao < 0.999f)
		{
			// The folded collar rim, darkened in proportion to the upper colour, so a new upper colour keeps the AO rim
			col.red = (uint8)clamp((int32)(col.red * ao + 0.5f), 0, 255);
			col.green = (uint8)clamp((int32)(col.green * ao + 0.5f), 0, 255);
			col.blue = (uint8)clamp((int32)(col.blue * ao + 0.5f), 0, 255);
		}
		return col;
	}

	cstr TightsLayerName(ETightsLayer layer)
	{
		switch (layer)
		{
		case ETightsLayer::Waistband: return "Waistband";
		case ETightsLayer::Brief:     return "Brief / Pelvis";
		case ETightsLayer::Legs:      return "Legs";
		default:                      return "Unknown";
		}
	}

	GarmentMaterial TightsMaterial(const TightsSettings& settings)
	{
		RGBAb fallback(26, 26, 30, 255);
		RGBAb tint = fallback;
		if (settings.useCustomColour)
		{
			tint = RGBAb(settings.customColour.red, settings.customColour.green, settings.customColour.blue, 255);
		}
		else
		{
			RGBAb preset;
			if (PresetTint(settings.colour, preset)) tint = RGBAb(preset.red, preset.green, preset.blue, 255);
		}
		return FlatMaterial(tint, clamp(settings.gloss, 0.0f, 1.0f));
	}

	cstr BodywearStyleName(EBodywearStyle style)
	{
		switch (style)
		{
		case EBodywearStyle::VCutBriefs:   return "V cut briefs";
		case EBodywearStyle::VCutSwimsuit: return "V cut swimsuit";
		case EBodywearStyle::Leotard:      return "Leotard";
		default:                           return "V cut briefs";
		}
	}

	cstr SwimsuitMeshTopName(ESwimsuitMeshTop meshTop)
	{
		switch (meshTop)
		{
		case ESwimsuitMeshTop::None:       return "Off";
		case ESwimsuitMeshTop::Sleeveless: return "Sleeveless";
		case ESwimsuitMeshTop::Sleeved:             return "Sleeved";
		case ESwimsuitMeshTop::UnderbustTurtleneck: return "Underbust";
		default:                                    return "Off";
		}
	}

	cstr LeotardSleeveName(ELeotardSleeve sleeve)
	{
		switch (sleeve)
		{
		case ELeotardSleeve::Sleeveless: return "Sleeveless";
		case ELeotardSleeve::Cap:        return "Cap";
		case ELeotardSleeve::Short:      return "Short";
		case ELeotardSleeve::Long:       return "Long";
		default:                         return "Sleeveless";
		}
	}

	cstr LeotardNecklineName(ELeotardNeckline neckline)
	{
		switch (neckline)
		{
		case ELeotardNeckline::Scoop:      return "Scoop";
		case ELeotardNeckline::Crew:       return "Crew";
		case ELeotardNeckline::VNeck:      return "V-neck";
		case ELeotardNeckline::Square:     return "Square";
		case ELeotardNeckline::Sweetheart: return "Sweetheart";
		case ELeotardNeckline::Halter:     return "Halter";
		case ELeotardNeckline::Turtleneck: return "Turtleneck";
		default:                           return "Scoop";
		}
	}

	cstr BodywearLayerName(EBodywearLayer layer)
	{
		switch (layer)
		{
		case EBodywearLayer::Fabric: return "Bodywear";
		default:                     return "Unknown";
		}
	}

	GarmentMaterial BodywearMaterial(const BodywearSettings& settings)
	{
		RGBAb fallback(26, 26, 30, 255);
		RGBAb tint = fallback;
		if (settings.useCustomColour)
		{
			tint = RGBAb(settings.customColour.red, settings.customColour.green, settings.customColour.blue, 255);
		}
		else
		{
			RGBAb preset;
			if (PresetTint(settings.colour, preset)) tint = RGBAb(preset.red, preset.green, preset.blue, 255);
		}
		return FlatMaterial(tint, clamp(settings.gloss, 0.0f, 1.0f));
	}
}
