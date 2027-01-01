// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Rococo apparel: footwear. The shoe settings and styles, shoe layers and their diagnostics, boot openings, and the shoe geometry

#include <rococo.apparel.h>
#include <rococo.apparel.common.h>

namespace Rococo::Apparel
{
	// The style of the shoe upper over the soles
	enum class EShoeUpperStyle : int32
	{
		None = 0,    // Soles only
		Shoe,        // A closed shoe: closed heel cup and toe cap, with a collar opening
		OpenToe,     // A closed heel and vamp, with the toe cap open
		Sandal,      // One front strap over the forefoot, leaving the toes and the ankle visible
		Boot,        // The closed shoe with a shaft rising from the ankle collar up the lower leg, topped by the folded AO rim
		HeeledShoe,  // Sandal strap over a pitched sole with a tapered flat-bottomed heel block
		Wellington,  // One continuous boot mesh from the sole outline over the foot and up the leg, with separate sole and top rim
		Sabaton      // Knight's armoured shoe based on the Wellington: overlapping articulated metal lames over the foot, forged toe cap and low ankle cuff
	};

	// The toe-cap geometry algorithm for closed shoes and boots
	enum class EShoeToeCapMode : int32
	{
		Quartic = 0,    // 2D distance-to-outline 4th-order polynomial shoe last with toe-clustered density
		Concentric = 1  // Concentric offset rings inset from the U-shaped sole outline with quartic dome
	};

	// The shoe soles, each fitted to the doll's own foot
	struct ShoeSettings
	{
		float soleHeight = 0.018f;     // The thickness of the sole under the foot, 0.005 to 0.05 m. Wearing soles raises the doll by this
		float toeRise = 0.009f;        // The toe spring: how far the front of the sole curves up towards the toe, 0 to 0.03 m
		float heelElevation = 0.0f;    // How far the heel is raised above the forefoot, 0 to 0.03 m
		RGBAb colour{ 42, 36, 32, 255 };
		EShoeUpperStyle upperStyle = EShoeUpperStyle::Shoe;
		EShoeToeCapMode toeCapMode = EShoeToeCapMode::Quartic;
		float collarHeight = 0.055f;   // How far the collar entrance of the shoe rises above the sole top, 0.02 to 0.12 m
		float bootHeight = 0.22f;      // How far the top of the boot shaft rises above the sole top, 0.08 m at the ankle to 0.42 m half way up the leg
		RGBAb upperColour{ 96, 58, 36, 255 };
		float soleGloss = 0.06f;       // The gloss of the sole and its sides, 0 matte to 1 mirror
		float upperGloss = 0.58f;      // The gloss of the top of the upper, 0 matte to 1 mirror. Its sides stay proportionally more matte
		float toeCapArch = 0.0f;       // Dutch clog toe cap: extra vertical lift of the toe cap, -0.02 to 0.06 m. Positive raises a rounded toe, negative lowers it
		bool matchFootTop = false;     // Dutch clog toe cap: shape the toe cap from the top of the foot mesh over the toes, plus the upper clearance. toeCapArch is added on top
		float heelSlope = 15.0f;       // Heeled-Shoe: foot slope angle from the heel down to the ball, 5 to 45 degrees
		bool wellingtonToeCap = false;           // Wellington: extrude a front toe cap with boned seams
		float wellingtonToeCapThickness = 0.002f; // Wellington toe cap extrusion thickness, 0.001 to 0.003 m (1 to 3 mm)
		int32 sabatonLameCount = 6;              // Sabaton: number of overlapping articulated metal lames along the foot, 3 to 10
		float sabatonLameThickness = 0.004f;     // Sabaton: outward step thickness of each overlapping lame plate, 0.002 to 0.008 m
		float sabatonToePoint = 0.018f;          // Sabaton: forward forged toe-cap extension, 0.0 to 0.045 m
	};

	// Structural layers / surface groups of a generated shoe mesh, matching the surface groups built by IShoeGeometry
	enum class EShoeLayer : int32
	{
		Sole = 0,
		UpperOuter = 1,
		UpperInner = 2,
		RimCaps = 3,
		CollarRim = 4,
		QuarterWalls = 5,
		Count = 6
	};

	[[nodiscard]] ROCOCO_APPAREL_API cstr ShoeLayerName(EShoeLayer layer);

	// How one shoe layer is rendered in the Shoe Design inspector
	enum class EShoeLayerRenderMode : int32
	{
		Opaque = 0,
		Translucent = 1,
		Wireframe = 2,
		Hidden = 3
	};

	[[nodiscard]] ROCOCO_APPAREL_API cstr ShoeLayerRenderModeName(EShoeLayerRenderMode mode);

	struct ShoeLayerStats
	{
		int32 triangleCount = 0;
		int32 vertexCount = 0;
		int32 outwardWoundCount = 0;
		int32 inwardWoundCount = 0;
		int32 degenerateCount = 0;
	};

	struct ShoeMeshDiagnostics
	{
		int32 totalTriangles = 0;
		int32 totalVertices = 0;
		int32 outwardWoundCount = 0;
		int32 inwardWoundCount = 0;
		int32 degenerateCount = 0;
		ShoeLayerStats layers[(int32)EShoeLayer::Count];
		Vec3 leftFootCentre{ 0, 0, 0 };
		Vec3 rightFootCentre{ 0, 0, 0 };
		float leftFootLength = 0;
		float rightFootLength = 0;
		float toeCapTopZ[2] = { 0, 0 };   // Bind model space: the highest point of the outer upper over the toes, ahead of 35% of the way from the forefoot join to the toe tip, left and right foot. 0 without an upper
		float toeCapJoinLip[2] = { 0, 0 }; // Bind model space: the largest rise of the outer upper just ahead of the forefoot join above the upper just behind it, left and right foot
		int32 forefootConcaveCount[2] = { 0, 0 }; // The concave turns along the forefoot and toe arc of the sole outline, left and right foot. 0 when the sole spreads evenly round the toe
		float maxLiningPokeThrough[2] = { 0, 0 }; // Bind model space: the worst height of the upper lining above the outer upper over it, over the lining vertices, edge midpoints and centroids, left and right foot. 0 or less when the lining stays inside
		float toeTipMaxTurnDeg[2] = { 0, 0 }; // The largest turning angle, in degrees, between consecutive edges of the sole outline along the front toe arc, ahead of 85% of its length, left and right foot. Small for a rounded shoe-last nose
		int32 footAboveLiningCount[2] = { 0, 0 }; // Foot vertices under this style's upper that stand above the upper lining (or, where the lining does not cover them, above the outer upper), left and right foot. 0 when no toe pokes through
		float maxSideNeedleSpan[2] = { 0, 0 }; // Bind model space: the largest vertical span of a steep, narrow outer upper triangle along the lower sides of the foot between 40% and 85% of its length, left and right foot. Small when the side falls smoothly from the quarter to the vamp
	};

	// The shoe triangle under a ray, from IShoeGeometry::PickTriangle
	struct ShoeTrianglePick
	{
		bool hit = false;
		int32 triangleIndex = -1;        // Index of the triangle in the shoe mesh, counting both feet
		int32 layerTriangleIndex = -1;   // Index of the triangle within its layer, counting both feet
		EShoeLayer layer = EShoeLayer::Sole;
		int32 footSide = 0;              // 0 left, 1 right
		bool isOutwardWound = true;
		bool isDegenerate = false;
		Vec3 hitPoint{ 0, 0, 0 };
		Vec3 vertices[3] = { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } };
		Vec3 faceNormal{ 0, 0, 0 };       // Unit direction the front face looks along, -Cross(b - a, c - a)
		Vec3 storedNormal{ 0, 0, 0 };     // Average of the three stored shading normals
		float distance = 0.0f;           // From the ray origin along the unit ray direction
	};

	// Bind-pose top opening of a single boot shaft, used to tuck trousers cleanly inside the boot rim
	struct BootOpening
	{
		static constexpr int32 SAMPLE_COUNT = 32;
		bool active = false;                     // True when a boot shaft (Boot or Wellington) is built for this leg
		Vec3 centre{ 0, 0, 0 };                  // Bind-pose centre of the boot top rim (XY centroid at rimZ)
		float rimZ = 0.0f;                       // Bind-pose Z height of the boot shaft top ring (before the AO shoulder)
		float shoulderTopZ = 0.0f;               // Bind-pose Z height of the top crest of the rounded AO rim
		float innerLipZ = 0.0f;                  // Bind-pose Z height of the folded AO rim's inner lip
		float outerRadius[SAMPLE_COUNT] = { 0 }; // Bind-pose outer shaft radius at rimZ at angle k * 2*pi / SAMPLE_COUNT around +X/+Y
	};

	struct CoveredBodyCorner;

	// Shoe soles, shoes, sandals and boots fitted to the doll's own feet, built from the bind-pose foot geometry with the rim tesselator, and attached to the foot bones
	ROCOCO_INTERFACE IShoeGeometry
	{
		[[nodiscard]] virtual bool IsBuilt() const = 0;
		// How far wearing the shoes raises the doll, so the bottom of the soles rests on the floor. 0 while they are not built
		[[nodiscard]] virtual float SoleLift() const = 0;
		// Builds the shoes for the doll from its feet and those of its appendages. Clears any earlier shoes.
		// Throws, saying what to fix, if the doll has no body, a foot bone is not found, a foot cannot be fitted, or no shoe triangles are built
		virtual void Build(const DollApparelSource& doll, const ShoeSettings& settings) = 0;
		// Takes the colours and gloss of the settings, without rebuilding
		virtual void SetAppearance(const ShoeSettings& settings) = 0;
		// Poses the shoes from the doll's pose: each sole and the lower and front of its upper follow the foot bone, the back of the upper takes the heel and ankle skin blend
		virtual void Pose(Dolls::Skinning::ISkeletonPose& pose) = 0;
		// Pitches the foot and ball bones of a bind-pose skeleton to match a heeled shoe when no walker drives the feet, returning the extra vertical lift (metres) needed because the ankle rotated in place. 0 for flat styles
		[[nodiscard]] virtual float PoseBindFeetForHeel(Dolls::Skinning::ISkeletonPose& pose) const = 0;
		// Bends each foot relative to its leg at the ankle, for the Shoe Design stage: turns each foot bone, and so its toes, about its ankle joint (the foot bone's origin)
		// by bend about the foot's lateral axis, positive lifting the toes (dorsiflexion) and negative pointing them down (plantarflexion). 0 does nothing.
		// Adds to any IK correction already on the foot bone, such as the heel pitch. The caller marks the palette stale and poses the shoes again afterwards
		virtual void BendFeetAtAnkle(Dolls::Skinning::ISkeletonPose& pose, Degrees bend) = 0;
		// Moves the ball bones of feet pitched for a heeled shoe back along the foot, by how far pitching the foot about the ball on the floor carried the ball joint forward,
		// so the toes stay over the front of the sole instead of moving past it and sinking into it. Call it after the feet were pitched, by PoseBindFeetForHeel or by the walker. Does nothing for flat styles
		virtual void SeatHeeledToes(Dolls::Skinning::ISkeletonPose& pose) const = 0;
		// For the Shoe Design stage, after PoseBindFeetForHeel: moves each whole leg, from the first bone of its chain in the doll file, by the displacement of its ankle,
		// leaving the foot and its toes where they are posed, so the leg and the foot meet at the ankle. Does nothing for flat styles
		virtual void MoveLegsToHeeledFeet(Dolls::Skinning::ISkeletonPose& pose) const = 0;
		// The mesh as posed last, or in the bind pose when it has not been posed since it was built or its appearance changed.
		// Both sides of every triangle, front then back. positions and normals: count corners. uvs, isUpper (1 upper, 0 sole), gloss and ao: count corners
		virtual void GetDrawMesh(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT int32& count) const = 0;
		[[nodiscard]] virtual const Vec2* CornerUVs() const = 0;
		[[nodiscard]] virtual const uint8* CornerIsUpper() const = 0;
		[[nodiscard]] virtual const float* CornerGloss() const = 0;
		[[nodiscard]] virtual const float* CornerAO() const = 0;
		// The finished draw corners, each with the colour of its sole or upper, darkened by its AO, and its gloss, for the caller to copy into its renderer mesh. See IApparelDrawSink
		virtual void WriteDrawCorners(const ShoeSettings& settings, IApparelDrawSink& sink) const = 0;
		// Maps the built shoe's 4-bone skin influences into the body sub-model's folded GPU bone palette (built with foldHelpers and bonePaletteCapacity)
		virtual void BuildGpuSkinWeights(const Dolls::Geometry::ISubModel& bodySubModel, cstr foldHelpers, uint32 bonePaletteCapacity) = 0;
		// Total two-sided draw corners (0 while not built)
		[[nodiscard]] virtual int32 DrawCornerCount() const = 0;
		// Writes bind-pose GPU-skinned draw corners (both sides, front then back, matching WriteDrawCorners). Requires BuildGpuSkinWeights first
		virtual int32 WriteSkinnedDrawCorners(const ShoeSettings& settings, OUT CoveredBodyCorner* corners, int32 capacity) const = 0;
		// The body triangles, LOD 0 in the order the renderer mesh bakes them, of the feet hidden below the entrance of a closed shoe or open-toe shoe. All 0 for soles only and sandals
		[[nodiscard]] virtual const uint8* CoveredFootTriangles(OUT int32& count) const = 0;
		// Per-layer and total triangle, vertex and winding diagnostics, plus foot centres and lengths in bind model space
		virtual void GetDiagnostics(OUT ShoeMeshDiagnostics& outDiag) const = 0;
		// Writes the draw corners of one shoe layer (front then back faces). When windingColourMode is true, colours front faces by winding (green outward, red inward, yellow degenerate) and back faces blue
		virtual void WriteLayerDrawCorners(EShoeLayer layer, const ShoeSettings& settings, bool windingColourMode, IApparelDrawSink& sink) const = 0;
		// Writes thin double-sided wireframe edge ribbons for one shoe layer
		virtual void WriteLayerWireframe(EShoeLayer layer, float ribbonHalfWidth, RGBAb colour, IApparelDrawSink& sink) const = 0;
		// Writes normal-vector line ribbons for every layer whose entry in layerMask is non-zero
		virtual void WriteNormalsOverlay(const uint8 layerMask[(int32)EShoeLayer::Count], float normalLength, float ribbonHalfWidth, IApparelDrawSink& sink) const = 0;
		// The nearest shoe triangle hit by the ray in the space of the posed shoe mesh (doll bind model space when it has not been posed).
		// layerModes, if given, skips layers drawn as Hidden. pick.hit is false when nothing is hit
		virtual void PickTriangle(cr_vec3 rayOrigin, cr_vec3 rayDir, const EShoeLayerRenderMode* layerModes, OUT ShoeTrianglePick& pick) const = 0;
		// Per-triangle colour overrides (single-sided triangle indices matching PickTriangle::triangleIndex). Null or count <= 0 clears overrides
		virtual void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) = 0;
		// Expands a picked shoe triangle into the set of triangle indices for the given paint fill mode (Triangle, Quad, Ring, or Column)
		[[nodiscard]] virtual int32 CollectPaintFillTriangles(int32 seedTriangle, EShoePaintFillMode fillMode, OUT int32* outTriangles, int32 maxOut) const = 0;
		// Bind-pose top openings of the left (0) and right (1) boot shafts. Inactive when no boot shaft is built (shoes, sandals, soles)
		virtual void GetBootOpenings(OUT BootOpening& leftBoot, OUT BootOpening& rightBoot) const = 0;
		virtual void Clear() = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_API IShoeGeometry* CreateShoeGeometry();
}
