// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Rococo apparel: tights and bodywear. Their settings, styles and layers, and the geometries that reuse the body mesh

#include <rococo.apparel.h>
#include <rococo.apparel.common.h>
#include <vector>

namespace Rococo::Apparel
{
	// Style of the form-fitting tights/body system. Leotard extends the same reused-body mesh and sheer shader up the torso
	enum class ETightsStyle : int32
	{
		Tights = 0,
		Leotard = 1
	};

	// Structural surface groups of generated tights
	enum class ETightsLayer : int32
	{
		Waistband = 0, // Extruded opaque elastic band at the waist (with boned riser seams), with a top band cut level above the jagged top edge
		Brief = 1,     // Unused: dance tights have no brief or gusset, so the pelvis and hips are Legs, the same fabric as the legs
		Legs = 2,      // Legs, feet, pelvis and hips reusing the character's skinned body mesh, opaque for dance tights
		Count = 3
	};

	[[nodiscard]] ROCOCO_APPAREL_API cstr TightsLayerName(ETightsLayer layer);

	struct TightsSettings
	{
		ETightsStyle style = ETightsStyle::Tights;
		EGarmentColour colour = EGarmentColour::Black;
		RGBAb customColour{ 26, 26, 30, 255 };
		bool useCustomColour = false;          // True if the colour was chosen with the colour picker, in customColour
		float sheerness = 0.0f;                // 0 opaque (dance tights) to 1 sheerest facing camera (tights colour still dominates at grazing angles)
		float gloss = 0.16f;                   // Nylon/microfiber gloss, 0 matte to 1 mirror
		float waistBandHeightMm = 32.0f;       // Height of the elastic waistband, 10 to 60 mm
		float waistBandThicknessMm = 2.0f;     // Outward extrusion of the waistband, 0.5 to 5.0 mm
	};

	// Style of tight-fitting bodywear that reuses and overlays the body mesh
	enum class EBodywearStyle : int32
	{
		VCutBriefs = 0,   // Classic leotard bottom: high-cut leg openings rising from groin to just under the hip
		VCutSwimsuit = 1, // Overbust V-cut one-piece swimsuit: same V-cut leg openings, top follows upper bustline and curves down at the back
		Leotard = 2,      // Fitted dance leotard: V-cut brief leg openings with selectable sleeve length and neckline
		Count = 3
	};

	[[nodiscard]] ROCOCO_APPAREL_API cstr BodywearStyleName(EBodywearStyle style);

	// Sheer turtle-neck leotard-like mesh top option for the V-cut swimsuit
	enum class ESwimsuitMeshTop : int32
	{
		None = 0,                // Standard overbust V-cut swimsuit without mesh top
		Sleeveless = 1,          // Sheer turtle-neck mesh top over chest, shoulders and lower neck, stopping at the armholes
		Sleeved = 2,             // Sheer turtle-neck mesh top continuing down both arms to the wrists
		UnderbustTurtleneck = 3, // Long-sleeve sheer mesh from wrists to neck and under the bust, with separate turtleneck collar colour and sheerness
		Count = 4
	};

	[[nodiscard]] ROCOCO_APPAREL_API cstr SwimsuitMeshTopName(ESwimsuitMeshTop meshTop);

	// Sleeve length options for EBodywearStyle::Leotard
	enum class ELeotardSleeve : int32
	{
		Sleeveless = 0,
		Cap = 1,
		Short = 2,
		Long = 3,
		Count = 4
	};

	enum class EMeshBodysuitSleeves : int32
	{
		Sleeveless = 0,
		Sleeved = 1
	};

	[[nodiscard]] ROCOCO_APPAREL_API cstr LeotardSleeveName(ELeotardSleeve sleeve);

	// Neckline cut options for EBodywearStyle::Leotard
	enum class ELeotardNeckline : int32
	{
		Scoop = 0,
		Crew = 1,
		VNeck = 2,
		Square = 3,
		Sweetheart = 4,
		Halter = 5,
		Turtleneck = 6,
		Count = 7
	};

	[[nodiscard]] ROCOCO_APPAREL_API cstr LeotardNecklineName(ELeotardNeckline neckline);

	// Structural surface groups of generated bodywear
	enum class EBodywearLayer : int32
	{
		Fabric = 0, // Bodywear fabric overlay reusing the character's skinned body mesh
		Count = 1
	};

	[[nodiscard]] ROCOCO_APPAREL_API cstr BodywearLayerName(EBodywearLayer layer);

	struct BodywearSettings
	{
		EBodywearStyle style = EBodywearStyle::VCutBriefs;
		EGarmentColour colour = EGarmentColour::Black;
		RGBAb customColour{ 26, 26, 30, 255 };
		bool useCustomColour = false;          // True if the colour was chosen with the colour picker, in customColour
		float sheerness = 0.0f;                // 0 opaque to 1 sheerest facing camera (bodywear colour still dominates at grazing angles)
		float gloss = 0.16f;                   // Fabric gloss, 0 matte to 1 mirror
		float vCutAngleDegrees = 30.0f;        // Upward angle of the front V-cut leg opening, 30 to 60 degrees
		float briefHeight = 0.62f;             // Top edge height from crotch (0) to waist (1) and just above waist (up to 1.15)
		float backCurve = 0.25f;               // V-cut swimsuit back U-curve depth: 0 level across back to 1 deep low-back scoop toward waist
		float cupRadius = 0.35f;               // V-cut swimsuit upper cup arc radius in metres (0.1 tight curve to 0.35 gentler curve)
		ESwimsuitMeshTop swimsuitMeshTop = ESwimsuitMeshTop::None; // Sheer turtle-neck mesh top added to VCutSwimsuit
		float meshTopSheerness = 0.65f;        // 0 opaque to 1 sheerest facing camera for the swimsuit mesh top
		ELeotardSleeve leotardSleeve = ELeotardSleeve::Sleeveless; // Sleeve length for EBodywearStyle::Leotard
		bool leotardMeshBodysuit = false; // Skin-tight mesh bodysuit layer under the leotard, from the feet up to the base of the neck and down the arms to the wrists, independent of sleeve choice
		EMeshBodysuitSleeves meshBodysuitSleeves = EMeshBodysuitSleeves::Sleeved; // Arms of the mesh bodysuit, independent of the leotard's sleeves; Sleeved keeps the original full-arm look
		ELeotardNeckline leotardNeckline = ELeotardNeckline::Scoop; // Neckline cut for EBodywearStyle::Leotard
		float extrusionMm = 0.0f;              // 0 to 3 mm outward extrusion with inward boundary rim (leotard and V-cut briefs)
		RGBAb meshTopColour{ 26, 26, 30, 255 };    // Mesh fabric colour for ESwimsuitMeshTop::UnderbustTurtleneck
		RGBAb meshCollarColour{ 26, 26, 30, 255 }; // Turtleneck collar colour for all active swimsuit mesh top options
		float meshCollarSheerness = 0.0f;      // 0 opaque to 1 sheerest facing camera for the swimsuit turtleneck collar
		float meshCollarHeightMm = 20.0f;      // 10 to 30 mm vertical height of the upright swimsuit turtleneck collar
		RGBAb meshBodysuitColour{ 26, 26, 30, 255 }; // Fabric colour of the mesh bodysuit layer under the leotard. The leotard keeps its own colour
		float meshBodysuitSheerness = 0.0f;    // 0 opaque to 1 sheerest facing camera for the mesh bodysuit, as meshTopSheerness for the swimsuit mesh
		float meshBodysuitGloss = 0.16f;       // Fabric gloss of the mesh bodysuit, 0 matte to 1 mirror
		float meshBodysuitThicknessMm = 0.0f;  // 0 to 5 mm outward from the body; 0 replaces the body triangles exactly
	};

	// Form-fitting tights (and future bodies/leotards) reusing the character's LOD 0 skinned leg and lower-torso mesh with an extruded banded waist.
	// Skinned with the body's own 4-bone weights so they follow every animation identically, while hiding the covered lower body and underwear
	ROCOCO_INTERFACE ITightsGeometry
	{
		[[nodiscard]] virtual bool IsBuilt() const = 0;
		virtual void Build(const DollApparelSource& doll, cstr foldHelpers, uint32 bonePaletteCapacity, const TightsSettings& settings, const uint8* excludedBodyTriangles = nullptr, int32 excludedCount = 0, const uint8* hiddenFootTriangles = nullptr, int32 hiddenFootCount = 0) = 0;
		[[nodiscard]] virtual const uint8* CoveredBodyTriangles(OUT int32& count) const = 0;
		virtual void Pose(Dolls::Skinning::ISkeletonPose& pose) = 0;
		[[nodiscard]] virtual int32 TriangleCount() const = 0;
		[[nodiscard]] virtual int32 CornerCount() const = 0;
		// Writes bind-pose GPU-skinned corners (3 per triangle). When sheerShader is true, colour.alpha encodes sheerness (0 opaque, 255 sheerest); otherwise leg colours are pre-blended with a neutral skin tone
		virtual void WriteSkinnedCorners(const TightsSettings& settings, bool sheerShader, OUT CoveredBodyCorner* corners, int32 capacity) const = 0;
		// Writes CPU-posed draw corners for inspection/overlays. When sheerShader is false, pre-blends leg colours with a neutral skin tone on the CPU
		virtual void WritePosedDrawCorners(const TightsSettings& settings, bool sheerShader, IApparelDrawSink& sink) const = 0;
		virtual void GetPosedDrawMesh(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT const Vec2*& uvs, OUT const uint8*& triLayers, OUT int32& cornerCount) const = 0;
		virtual void SetBodysuitThickness(float metres) = 0;
		[[nodiscard]] virtual float WaistHeight() const = 0;
		virtual void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) = 0;
		[[nodiscard]] virtual int32 CollectPaintFillTriangles(int32 seedTriangle, EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const = 0;
		virtual void Clear() = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_API ITightsGeometry* CreateTightsGeometry();

	// Tight-fitting bodywear reusing and overlaying the body's LOD 0 skinned mesh (rococo.apparel.bodywear.cpp).
	// Any overlaid body triangle (fully inside or straddling the cut boundary) is reported in CoveredBodyTriangles so the body mesh does not render it.
	// Straddling triangles are cleanly split along the cut curve into Fabric (inside) and SkinTrim (outside) corners so there is no sawtooth or gap.
	ROCOCO_INTERFACE IBodywearGeometry
	{
		[[nodiscard]] virtual bool IsBuilt() const = 0;
		virtual void Build(const DollApparelSource& doll, cstr foldHelpers, uint32 bonePaletteCapacity, const BodywearSettings& settings) = 0;
		// Every body triangle overlaid by the bodywear (fully inside or straddling the cut boundary): collapsed on the body mesh
		[[nodiscard]] virtual const uint8* CoveredBodyTriangles(OUT int32& count) const = 0;
		// Only body triangles completely inside the bodywear (not straddling): excluded from tights when both are worn
		[[nodiscard]] virtual const uint8* FullyCoveredBodyTriangles(OUT int32& count) const = 0;
		virtual void Pose(Dolls::Skinning::ISkeletonPose& pose) = 0;
		[[nodiscard]] virtual int32 TriangleCount() const = 0;
		[[nodiscard]] virtual int32 CornerCount() const = 0;
		[[nodiscard]] virtual int32 SkinnedCornerCount(const BodywearSettings& settings) const = 0;
		[[nodiscard]] virtual int32 AppendageSkinnedFabricCornerCount(int32 appendageIndex, const BodywearSettings& settings) const = 0;
		[[nodiscard]] virtual int32 SkinTrimCornerCount() const = 0;
		// Writes bind-pose GPU-skinned fabric corners (3 per triangle). When overTights is true, lifts slightly proud of tights clearance so the cut edge does not z-fight
		virtual void WriteSkinnedCorners(const BodywearSettings& settings, bool sheerShader, bool overTights, OUT CoveredBodyCorner* corners, int32 capacity) const = 0;
		// Writes bind-pose GPU-skinned skin-trim corners (outside portion of straddling body triangles), flush with the body surface
		virtual void WriteSkinTrimSkinnedCorners(OUT CoveredBodyCorner* corners, int32 capacity) const = 0;
		// Writes CPU-posed fabric draw corners for Garment Studio inspection/overlays
		virtual void WritePosedDrawCorners(const BodywearSettings& settings, bool sheerShader, IApparelDrawSink& sink) const = 0;
		virtual void GetPosedDrawMesh(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT const Vec2*& uvs, OUT const uint8*& triLayers, OUT int32& cornerCount) const = 0;
		// Writes CPU-posed skin-trim draw corners for Garment Studio when body is Opaque
		virtual void WritePosedSkinTrimCorners(IApparelDrawSink& sink) const = 0;
		// Non-brief bodywear: SkinTrim holds the nude bodysuit up to the neck. Neck trim restores the original skin above the neck cut.
		[[nodiscard]] virtual bool HasNudeBodysuit() const = 0;
		// Excludes body triangles already covered by another opaque layer (such as tights) from the nude bodysuit surface without altering CoveredBodyTriangles.
		virtual void SetExcludedNudeTriangles(const uint8* excluded, int32 count) = 0;
		[[nodiscard]] virtual int32 NeckTrimCornerCount() const = 0;
		virtual void WriteNeckTrimSkinnedCorners(OUT CoveredBodyCorner* corners, int32 capacity) const = 0;
		virtual void WritePosedNeckTrimCorners(IApparelDrawSink& sink) const = 0;
		// Skin appendages, such as a face that extends down over the neck and shoulders, below the same neck cut.
		// Corners use the appendage's own bone palette.
		[[nodiscard]] virtual int32 AppendageFabricCornerCount(int32 appendageIndex) const = 0;
		virtual void WriteAppendageFabricSkinnedCorners(int32 appendageIndex, const BodywearSettings& settings, bool sheerShader, bool overTights, OUT CoveredBodyCorner* corners, int32 capacity) const = 0;
		[[nodiscard]] virtual int32 AppendageBodysuitCornerCount(int32 appendageIndex) const = 0;
		virtual void WriteAppendageBodysuitSkinnedCorners(int32 appendageIndex, OUT CoveredBodyCorner* corners, int32 capacity) const = 0;
		[[nodiscard]] virtual const uint8* CoveredAppendageTriangles(int32 appendageIndex, OUT int32& count) const = 0;
		[[nodiscard]] virtual int32 AppendageNeckTrimCornerCount(int32 appendageIndex) const = 0;
		virtual void WriteAppendageNeckTrimSkinnedCorners(int32 appendageIndex, OUT CoveredBodyCorner* corners, int32 capacity) const = 0;
		[[nodiscard]] virtual float TopHeight() const = 0;
		virtual void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) = 0;
		[[nodiscard]] virtual int32 CollectPaintFillTriangles(int32 seedTriangle, EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const = 0;
		virtual void Clear() = 0;
		// The outer fabric as drawn, cut to the garment's edges and moved out by the extrusion, the clearance and any mesh bodysuit thickness
		virtual void GetAttachmentSurface(const BodywearSettings& settings, bool overTights, std::vector<AttachmentTriangle>& triangles) const = 0;
		virtual void GetHalterClosure(OUT Vec3& collarAxis, OUT float& collarTop, OUT float& keyholeTop, OUT float& neckBase) const = 0;
		[[nodiscard]] virtual uint64 AttachmentRevision() const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_API IBodywearGeometry* CreateBodywearGeometry();
}
