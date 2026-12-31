// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Rococo apparel: the outfit, a shirt and trousers worn together, and their layering

#include <rococo.apparel.h>

namespace Rococo::Apparel
{
	// ---- The outfit: a shirt and trousers worn together ----

	// What the caller shows of the outfit, from its GUI state and whether each garment is made
	struct OutfitVisibility
	{
		bool isShirtShown = false;      // The shirt is shown, and made
		bool isTrousersShown = false;   // The trousers are shown, and made
		bool tucked = false;            // The shirt is tucked into the trousers
	};

	// The shirt and the trousers of a doll as one outfit: it applies the tuck, the layering of the shirt with the trousers, and the waistband flare of the trousers,
	// given only what is shown and whether the shirt is tucked. The geometries are the caller's and may be null, which means that garment is not there.
	// The caller updates the trousers after the flare is applied and the shirt after it is layered, as it always did
	ROCOCO_INTERFACE IOutfitLayering
	{
		// The skinned outfit, in the doll's bind model space. Flares the trousers' waistband out by 0.005 m when the shirt is shown and tucked, else restores it,
		// when the trousers are shown. The caller then updates the trousers, and calls LayerWithTrousers
		virtual void ApplySkinnedTrousersFlare(ISkinnedTrousersGeometry* trousers, const OutfitVisibility& shown) = 0;
		// Layers the skinned shirt with the trousers as they are now, tucked or untucked, or with no trousers when they are not shown. The caller then updates the shirt
		virtual void LayerWithTrousers(ISkinnedShirtGeometry* shirt, const ISkinnedTrousersGeometry* trousers, const OutfitVisibility& shown) = 0;

		// The outfit of the Cloth mode, whose shirt is simulated in the world where the doll stands, placed by dollModel.
		// Clears the cloth shirt's trouser layer, then flares the trousers' waistband as the skinned outfit does, when the shirt is built and the trousers are shown;
		// restores it when the trousers are shown and the shirt is not built. isShirtOn is whether the shirt is turned on, which decides the flare with the tucked setting.
		// The caller then updates the trousers, and calls LayerWithTrousers
		virtual void BeginClothShirtLayer(IClothShirtGeometry* clothShirt, ISkinnedTrousersGeometry* trousers, bool isShirtBuilt, bool isShirtOn, const OutfitVisibility& shown) = 0;
		// Layers the cloth shirt, if it is built, with the trousers as they are now, taken into the world through dollModel, tucked or untucked. The caller then makes the shirt meshes again
		virtual void LayerWithTrousers(IClothShirtGeometry* clothShirt, const ISkinnedTrousersGeometry* trousers, bool isShirtBuilt, const OutfitVisibility& shown, const Matrix4x4& dollModel) = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_API IOutfitLayering* CreateOutfitLayering();
}
