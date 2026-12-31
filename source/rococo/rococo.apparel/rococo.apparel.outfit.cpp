// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The outfit of a doll, a shirt and trousers worn together: the tuck, the layering of the shirt with the trousers, and the waistband flare of the trousers that keeps a tucked shirt hidden.
// The caller says only what is shown and whether the shirt is tucked, updates the trousers after the flare and the shirt after the layering, and builds its renderer meshes
#include <rococo.apparel.outfit.h>
#include <rococo.apparel.shirt.h>
#include <rococo.apparel.trousers.h>
#include <vector>

namespace Rococo::Apparel
{
	namespace
	{
		constexpr float TUCKED_WAISTBAND_FLARE = 0.005f; // Metres the waistband is flared out, so a tucked shirt stays hidden behind it

		class ApparelOutfit final : public IOutfitLayering
		{
		public:
			void ApplySkinnedTrousersFlare(ISkinnedTrousersGeometry* trousers, const OutfitVisibility& shown) override
			{
				if (!trousers || !shown.isTrousersShown) return;
				// Tucked with the shirt shown: the waistband is flared out a little, so the tucked shirt stays behind it
				trousers->SetWaistbandFlare(shown.isShirtShown && shown.tucked ? TUCKED_WAISTBAND_FLARE : 0.0f);
			}

			void LayerWithTrousers(ISkinnedShirtGeometry* shirt, const ISkinnedTrousersGeometry* trousers, const OutfitVisibility& shown) override
			{
				if (!shirt) return;
				int32 n = 0;
				const Vec3* bp = nullptr;
				float waist = 0;
				if (trousers && shown.isTrousersShown)
				{
					bp = trousers->BindPositions(n);
					waist = trousers->WaistHeight();
				}
				shirt->LayerWithTrousers(bp, n, waist, Vec3{ 0, 0, 1 }, shown.tucked);
			}

			void BeginClothShirtLayer(IClothShirtGeometry* clothShirt, ISkinnedTrousersGeometry* trousers, bool isShirtBuilt, bool isShirtOn, const OutfitVisibility& shown) override
			{
				if (clothShirt) clothShirt->ClearTrousersLayer();
				if (!trousers || !shown.isTrousersShown) return;
				if (isShirtBuilt)
				{
					// Tucked: the waistband is flared out a little, so the tucked shirt stays behind it
					trousers->SetWaistbandFlare(isShirtOn && shown.tucked ? TUCKED_WAISTBAND_FLARE : 0.0f);
				}
				else
				{
					trousers->SetWaistbandFlare(0.0f);
				}
			}

			void LayerWithTrousers(IClothShirtGeometry* clothShirt, const ISkinnedTrousersGeometry* trousers, bool isShirtBuilt, const OutfitVisibility& shown, const Matrix4x4& dollModel) override
			{
				if (!clothShirt || !trousers || !isShirtBuilt || !shown.isTrousersShown) return;
				// The shirt's particles are where the physics has them now and the trousers are taken into the world through the doll's model matrix;
				// the offsets are drawn, so the physics is left as it is
				int32 trouserCount = 0;
				const Vec3* trouserBind = trousers->BindPositions(trouserCount);
				std::vector<Vec3> trouserWorld((size_t)max(trouserCount, 0));
				for (int32 i = 0; i < trouserCount; i++) trouserWorld[(size_t)i] = TransformPosition(dollModel, trouserBind[i]);
				Vec3 bodyUpWorld = NormalizeOr(TransformDirection(dollModel, Vec3{ 0, 0, 1 }), Vec3{ 0, 0, 1 });
				float waistZ = Dot(TransformPosition(dollModel, Vec3{ 0, 0, trousers->WaistHeight() }), bodyUpWorld);
				clothShirt->LayerWithTrousers(trouserWorld.data(), trouserCount, waistZ, bodyUpWorld, shown.tucked);
			}

			void Free() override { delete this; }
		};
	}

	IOutfitLayering* CreateOutfitLayering()
	{
		return new ApparelOutfit();
	}
}
