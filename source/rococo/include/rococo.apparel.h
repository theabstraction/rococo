// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Rococo apparel (rococo.apparel.dll): shoes, boots, sandals, skinned shirts and skinned trousers fitted to a doll, apart from any scene, ECS or renderer.
// The doll is given as its bind-pose sub models (Dolls::Geometry::ISubModel) and its skeleton pose (Dolls::Skinning::ISkeletonPose), with the leg chain names, the forward direction
// and the body capsules of its doll file. Each generator drafts, fits, settles and skins its garment in the doll's bind model space, and poses it each frame from the doll's live pose.
// It gives back plain mesh data, one entry per triangle corner, in the order a renderer mesh takes it: positions, normals, UVs, a material kind per corner, gloss and ambient occlusion.
// The caller builds the renderer mesh from that data, with its own materials, and owns the entities. Shoes are cut with MPlat's rim tesselator and garments with its cloth tesselator,
// both compiled into this library
//
// This header only forward-declares the apparel types, so a file that uses them only through pointers and references includes just this.
// The definitions are in the specialized headers beside it:
//   rococo.apparel.common.h       shared style enums, paint overrides, the doll source and the skin link debug data
//   rococo.apparel.shirt.h        the shirt settings, the skinned shirt, the live-physics shirt and the shirt subdivision
//   rococo.apparel.trousers.h     the trousers settings and the skinned trousers
//   rococo.apparel.footwear.h     the shoe settings, shoe layers and diagnostics, boot openings and the shoe geometry
//   rococo.apparel.bodywear.h     tights and bodywear settings, layers and geometries
//   rococo.apparel.materials.h    garment materials, material rules and the finished draw corners
//   rococo.apparel.outfit.h       the shirt and trousers worn together
//   rococo.apparel.diagnostics.h  shirt skin link colours, the diagnostic overlay and the snapshot
//   rococo.apparel.covered.h      the covered body skin and the lower-leg inspection helpers
//   rococo.apparel.profile.h      the clothing profiler

#include <rococo.types.h>

#ifndef ROCOCO_APPAREL_API
# define ROCOCO_APPAREL_API ROCOCO_API_IMPORT
#endif

namespace Rococo::Dolls
{
	namespace Geometry
	{
		struct ISubModel;
	}

	namespace Skinning
	{
		struct ISkeletonPose;
	}

	namespace Weapons
	{
		struct BodyCapsuleSettings;
	}
}

namespace Rococo::Graphics
{
	struct IGPUClothSolver;
}

namespace Rococo::Apparel
{
	// Structs
	struct TriangleColourOverride;
	struct ShirtSettings;
	struct ShoeSettings;
	struct TrousersSettings;
	struct TightsSettings;
	struct BodywearSettings;
	struct DollApparelSource;
	struct SkinLinks;
	struct ShoeLayerStats;
	struct ShoeMeshDiagnostics;
	struct ShoeTrianglePick;
	struct BootOpening;
	struct CoveredBodyCorner;
	struct ShirtPhongSample;
	struct ShirtPhongControlPoint;
	struct ShirtCloth;
	struct GarmentMaterial;
	struct GarmentDrawCorner;
	struct OutfitVisibility;
	struct ShirtSnapshotParams;
	struct ShirtSnapshotResult;
	struct CoveredBodyBoneWeights;
	struct ApparelProfileSnapshot;
	struct ApparelProfileScope;
	struct ApparelProfilePhase;
	struct ApparelGenerationRunScope;

	// Interfaces
	ROCOCO_INTERFACE IApparelDrawSink;
	ROCOCO_INTERFACE IShoeGeometry;
	ROCOCO_INTERFACE ISkinnedShirtGeometry;
	ROCOCO_INTERFACE ISkinnedTrousersGeometry;
	ROCOCO_INTERFACE IClothShirtGeometry;
	ROCOCO_INTERFACE IOutfitLayering;
	ROCOCO_INTERFACE IShirtOverlaySink;
	ROCOCO_INTERFACE IShirtSnapshotWriter;
	ROCOCO_INTERFACE ITightsGeometry;
	ROCOCO_INTERFACE IBodywearGeometry;

	// Enums, each declared with the fixed underlying type of its definition
	enum class EGarmentColour : int32;
	enum class EShirtWeave : int32;
	enum class EShirtBoning : int32;
	enum class EGarmentPaintTarget : int32;
	enum class EShoePaintFillMode : int32;
	enum class EShoeUpperStyle : int32;
	enum class EShoeToeCapMode : int32;
	enum class ETightsStyle : int32;
	enum class ETightsLayer : int32;
	enum class EBodywearStyle : int32;
	enum class ESwimsuitMeshTop : int32;
	enum class ELeotardSleeve : int32;
	enum class ELeotardNeckline : int32;
	enum class EBodywearLayer : int32;
	enum class ESkinLinkDebug : int32;
	enum class EShoeLayer : int32;
	enum class EShoeLayerRenderMode : int32;
	enum class EShirtMaterialKind : int32;
	enum class EApparelProfileSlot : int32;
}
