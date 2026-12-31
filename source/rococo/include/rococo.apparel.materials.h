// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Rococo apparel: garment materials without the renderer texture ids, the colour and material rules, and the finished draw corners

#include <rococo.apparel.h>

namespace Rococo::Apparel
{
	// ---- Colour and material rules, apart from the renderer (rococo.apparel.materials.cpp) ----

	// A garment material without the renderer's texture ids. A material that keeps its textures takes the colour and normal texture ids of the fabric it is based on,
	// which the caller fills in. A material that keeps none is drawn flat, with colour alpha 0, as the renderer's MaterialVertexData::Untextured stores it
	struct GarmentMaterial
	{
		RGBAb colour{ 255, 255, 255, 0 };
		float gloss = 0.0f;
		bool keepsTextures = false;
	};

	// The material kind of a shirt draw corner, as GetDrawAttributes and the Cloth mode shirt give it
	enum class EShirtMaterialKind : int32
	{
		Bodice = 0,
		Sleeve = 1,
		CuffBand = 2,
		CuffLip = 3,      // The cuff's turned-in lip, darkened
		Collar = 4,       // Collar or lapel outer
		CollarCrease = 5  // Collar or lapel stand crease, darkened
	};
	enum { SHIRT_MATERIAL_KIND_COUNT = 6 };

	// The weave to draw with: the requested weave if its shader is available, else Plain if the plain weave shader is available. outHasWeave is false,
	// and Plain returned, if neither shader is available. The caller checks whether the renderer has each shader
	[[nodiscard]] ROCOCO_APPAREL_API EShirtWeave ChooseAvailableWeave(EShirtWeave requested, bool isRequestedAvailable, bool isPlainAvailable, OUT bool& outHasWeave);

	// The base material of the shirt: the wool's average colour, flat, if a weave shader dyes it; else the fabric.wool texture, kept, if it is loaded;
	// else a flat fallback colour. Gloss 0.05
	[[nodiscard]] ROCOCO_APPAREL_API GarmentMaterial ShirtBaseMaterial(bool hasWeave, bool isFabricLoaded);

	// The base material dyed with a preset colour. MatchBodice, or a colour that is not a preset, leaves it as it is
	[[nodiscard]] ROCOCO_APPAREL_API GarmentMaterial DyeShirtMaterial(const GarmentMaterial& baseMaterial, EGarmentColour colour);
	// The base material dyed with a colour chosen with the colour picker
	[[nodiscard]] ROCOCO_APPAREL_API GarmentMaterial TintShirtMaterial(const GarmentMaterial& baseMaterial, RGBAb tint);

	// The materials of the shirt's parts, indexed by EShirtMaterialKind, from its base material and the colours of the settings
	ROCOCO_APPAREL_API void GetShirtPartMaterials(const GarmentMaterial& baseMaterial, const ShirtSettings& settings, OUT GarmentMaterial parts[SHIRT_MATERIAL_KIND_COUNT]);

	// The flat material of the trousers, from their colour or the colour chosen with the colour picker, and their gloss clamped to 0..1
	[[nodiscard]] ROCOCO_APPAREL_API GarmentMaterial TrousersMaterial(const TrousersSettings& settings);

	// The base tights material (colour and gloss, alpha 0) from preset or custom colour
	[[nodiscard]] ROCOCO_APPAREL_API GarmentMaterial TightsMaterial(const TightsSettings& settings);
	[[nodiscard]] ROCOCO_APPAREL_API GarmentMaterial BodywearMaterial(const BodywearSettings& settings);

	// The colour of a shoe draw corner: the sole colour or the upper colour, darkened by ao where ao is below 0.999 (the folded collar rim). Alpha 0, as a flat material
	[[nodiscard]] ROCOCO_APPAREL_API RGBAb ShoeCornerColour(const ShoeSettings& settings, bool isUpper, float ao);
	// ---- Finished draw corners ----

	// One corner of a garment's draw mesh, ready for the renderer mesh, in draw order. The material is the garment's own, without the renderer's texture ids:
	// the caller fills those in from the fabric it loaded when the material keeps its textures
	struct GarmentDrawCorner
	{
		Vec3 position;
		Vec3 normal;
		Vec2 uv;
		GarmentMaterial material;
	};

	// Takes the finished draw corners of a garment, triangle by triangle, three corners each, in draw order
	ROCOCO_INTERFACE IApparelDrawSink
	{
		virtual void AddTriangle(const GarmentDrawCorner& a, const GarmentDrawCorner& b, const GarmentDrawCorner& c) = 0;
	};
}
