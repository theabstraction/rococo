// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Rococo apparel (rococo.apparel.dll): shoes, boots, sandals, skinned shirts and skinned trousers fitted to a doll, apart from any scene, ECS or renderer.
// The doll is given as its bind-pose sub models (Dolls::Geometry::ISubModel) and its skeleton pose (Dolls::Skinning::ISkeletonPose), with the leg chain names, the forward direction
// and the body capsules of its doll file. Each generator drafts, fits, settles and skins its garment in the doll's bind model space, and poses it each frame from the doll's live pose.
// It gives back plain mesh data, one entry per triangle corner, in the order a renderer mesh takes it: positions, normals, UVs, a material kind per corner, gloss and ambient occlusion.
// The caller builds the renderer mesh from that data, with its own materials, and owns the entities. Shoes are cut with MPlat's rim tesselator and garments with its cloth tesselator,
// both compiled into this library

#include <rococo.types.h>
#include <rococo.time.h>
#include <rococo.maths.h>
#include <rococo.strings.h>
#include <rococo.tailor.h>
#include <vector>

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
	using Rococo::Strings::HString;

	struct GarmentMaterial;
	ROCOCO_INTERFACE IApparelDrawSink;

	// ---- Style settings, shared with the animatrix, which names them as it always did ----

	enum class EGarmentColour : int32
	{
		MatchBodice = 0,
		White,
		Black,
		Red,
		Blue,
		Green,
		Navy,
		Gold,
		Count
	};

	// Procedural fabric weave shader for the tailored shirt
	enum class EShirtWeave : int32
	{
		Plain = 0,       // 1x1 plain weave (cotton broadcloth / linen)
		Twill = 1,       // 2/2 diagonal twill (denim / chino)
		Herringbone = 2, // Reversing 2/2 chevron twill (wool / tweed suiting)
		Basket = 3       // 2x2 paired-yarn basket weave (oxford / mat)
	};

	// Optional neckline trim for the tailored shirt
	using Tailor::EShirtCollar;

	// Corset-style boning seam patterns mapped onto existing edges of the shirt mesh.
	// Triangles sharing a boning seam do not interpolate normals across the seam, while vertices outside the seams stay smooth
	enum class EShirtBoning : int32
	{
		None = 0,       // Standard smooth shading across all shirt edges
		Seams = 1,      // Existing garment seams (side, shoulder, armhole)
		Vertical = 2,   // Side seams plus symmetric vertical corset channels (centre and princess lines)
		Horizontal = 3, // Side seams plus horizontal hooped boning lines along mesh rows
		Chevron = 4,    // Side seams plus symmetric V-shaped diagonal boning along +/-60 deg mesh lines
		Diamond = 5,    // Side seams plus full +/-60 deg diamond lattice boning
		Count = 6
	};

	[[nodiscard]] ROCOCO_APPAREL_API cstr ShirtBoningName(EShirtBoning boning);

	// Per-triangle colour override applied by the triangle painter
	struct TriangleColourOverride
	{
		int32 triangleIndex = -1;
		RGBAb colour{ 255, 255, 255, 255 };
	};

	enum class EGarmentPaintTarget : int32
	{
		Shirt = 0,
		Trousers = 1,
		Shoes = 2,
		Tights = 3,
		Bodywear = 4,
		Count = 5
	};

	// Fill mode for the Shoe Design mesh painter
	enum class EShoePaintFillMode : int32
	{
		Triangle = 0,
		Quad = 1,
		Ring = 2,
		Column = 3,
		Count = 4
	};

	struct ShirtSettings
	{
		EGarmentColour bodyColour = EGarmentColour::MatchBodice;   // MatchBodice = default wool grey
		EGarmentColour sleeveColour = EGarmentColour::MatchBodice; // MatchBodice = matches body colour
		float fit = 0.0f;        // -1 loose/wide to +1 narrow/fitted
		float lengthBelowWaist = 0.04f; // -0.12 cropped to +1.00 long, metres
		float sleeveLength = 0.6f;      // 0.20 short cap to 1.95 full wrist
		float upperArmTaper = 0.0f;     // -1 flared/wide to +1 tapered/snug at bicep/elbow
		float wristTaper = 0.0f;        // -1 flared/wide to +1 tapered/snug at cuff/wrist
		float cuffHeight = 0.025f;      // 0 no cuffs to 0.12 m: the turned cuff band at the end of each sleeve
		EGarmentColour cuffColour = EGarmentColour::MatchBodice; // Of the cuffs: MatchBodice matches the sleeve
		EShirtWeave weave = EShirtWeave::Plain;
		EShirtCollar collar = EShirtCollar::None;
		int32 meshDensityExp = 0;       // 0..6: targets ~10,000 * 2^n subdivided fabric mesh points (10k..640k)
		// Colours chosen with the colour picker. Each is used while its flag is set, otherwise the preset colour above is used
		bool useCustomBodyColour = false;
		RGBAb customBodyColour{ 128, 125, 121, 255 };
		bool useCustomSleeveColour = false;
		RGBAb customSleeveColour{ 244, 244, 246, 255 };
		bool useCustomCuffColour = false;
		RGBAb customCuffColour{ 244, 244, 246, 255 };
		bool tucked = false;            // Tucked: the shirt is hidden below the trouser waist. Untucked: its bottom is let out over the trousers
		float gloss = 0.05f;            // The gloss of the shirt material, body, sleeves, cuffs and collar, 0 matte to 1 mirror
		EShirtBoning boning = EShirtBoning::None; // Corset-style boning seam pattern mapped onto shirt mesh lines
	};

	// The length of the tailored trousers
	using Tailor::ETrousersLength;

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

	struct TrousersSettings
	{
		ETrousersLength length = ETrousersLength::Full;
		float fit = 0.0f;   // -1 loose to +1 close fitting
		EGarmentColour colour = EGarmentColour::Navy;
		EShirtWeave weave = EShirtWeave::Twill;
		bool useCustomColour = false;                    // True if the colour was chosen with the colour picker, in customColour
		RGBAb customColour{ 34, 52, 108, 255 };
		float gloss = 0.05f;            // The gloss of the trouser material, 0 matte to 1 mirror
		bool boningSeams = true;        // Split normals, subtle ridge and edge shade along panel and waistband seams
		bool boningPockets = false;     // Split normals, subtle ridge and edge shade simulating forward and rear pockets (combinable with boningSeams)
	};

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
		ELeotardNeckline leotardNeckline = ELeotardNeckline::Scoop; // Neckline cut for EBodywearStyle::Leotard
		float extrusionMm = 0.0f;              // 0 to 3 mm outward extrusion with inward boundary rim (leotard and V-cut briefs)
		RGBAb meshTopColour{ 26, 26, 30, 255 };    // Mesh fabric colour for ESwimsuitMeshTop::UnderbustTurtleneck
		RGBAb meshCollarColour{ 26, 26, 30, 255 }; // Turtleneck collar colour for all active swimsuit mesh top options
		float meshCollarSheerness = 0.0f;      // 0 opaque to 1 sheerest facing camera for the swimsuit turtleneck collar
		float meshCollarHeightMm = 20.0f;      // 10 to 30 mm vertical height of the upright swimsuit turtleneck collar
	};


	// The doll the apparel is fitted to, in the bind model space of its body
	struct DollApparelSource
	{
		const Dolls::Geometry::ISubModel* body = nullptr;          // The body sub model, whose bones are the skeleton the garments are skinned to
		Dolls::Skinning::ISkeletonPose* pose = nullptr;            // The body's pose, for the bind positions of the capsule bones and for skinning. Shoes need it only to pose
		const Dolls::Geometry::ISubModel* const* appendages = nullptr; // Skin appendages whose surfaces join the body's, such as a face. Null entries are skipped. Leave out hair
		int32 appendageCount = 0;
		cstr leftLeg = "";                 // The leg chains of the doll file, root first, hip to ankle: the last bone is the foot
		cstr rightLeg = "";
		Vec3 modelForward{ 1, 0, 0 };      // The direction the doll faces in its bind model space
		const Dolls::Weapons::BodyCapsuleSettings* capsules = nullptr; // (BodyCapsule ...) of the doll file: the capsules the shirts and trousers are drafted and settled on
		int32 capsuleCount = 0;
		const cstr* appendageFoldHelpers = nullptr;       // Optional fold helpers of each appendage, parallel to appendages
		const uint64* appendageSkippedSections = nullptr; // Optional bits of hidden or alpha-clipped appendage sections, parallel to appendages
	};

	// What the skin link debug draw of a skinned garment shows
	enum class ESkinLinkDebug : int32
	{
		Off = 0,
		All,               // A rod from every cloth particle to the body point it took its skin weights from
		SeamsAndSuspects   // Only the seam particles (such as the armholes) and the suspect links: mismatched, fallback, unmatched or longer than 3 cm
	};

	// The body points a skinned garment took its skin weights from, for the skin link debug draw, as posed at the last UpdateSkinLinks
	struct SkinLinks
	{
		const Tailor::SkinTransferDebugLink* links = nullptr;
		int32 linkCount = 0;
		const Vec3* clothPositions = nullptr;  // The garment particles, skinned
		int32 clothCount = 0;
		const Vec3* bodyPositions = nullptr;   // The body and appendage vertices, skinned by UpdateSkinLinks
		int32 bodyCount = 0;
		const Maths::Triangulation::IndexTriangle* bodyTriangles = nullptr;
		int32 bodyTriangleCount = 0;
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

	// Static per-vertex Phong tessellation coordinates (matches Rococo::Graphics::PhongSampleVertex, 24 bytes)
	struct ShirtPhongSample
	{
		uint32 i0;
		uint32 i1;
		uint32 i2;
		float u;
		float v;
		float faceSign;
	};

	// Per-frame Phong control point (matches Rococo::Graphics::PhongControlPoint, 48 bytes)
	struct ShirtPhongControlPoint
	{
		Vec3 position;
		float pad0;
		Vec3 smoothNormal;
		float pad1;
		Vec3 shadingNormal;
		float pad2;
	};

	// The settled cloth of a skinned shirt, in the doll's bind model space unless a field says otherwise: its particles, triangles, pins, panels and seams,
	// and the body capsules and frame it was drafted on. Read by callers that inspect the shirt, such as the animatrix's shirt diagnostic
	struct ShirtCloth
	{
		const Vec3* particles = nullptr;          // The cloth particles, skinned by the last Pose
		int32 particleCount = 0;
		const Maths::Physics::ParticleTriangle* triangles = nullptr;
		int32 triangleCount = 0;
		const uint8* pinnedFlags = nullptr;       // Per particle, 1 if pinned. Null while the shirt is not built
		const int32* trianglePanels = nullptr;    // Per triangle, the cloth panel it came from. Null if not known
		const Tailor::ShirtSeamEdge* seamEdges = nullptr;
		int32 seamEdgeCount = 0;
		const Tailor::TailorCapsule* capsules = nullptr; // The body capsules the shirt was drafted and settled on
		int32 capsuleCount = 0;
		Vec3 bodyForward{ 1, 0, 0 };
		Vec3 bodyUp{ 0, 0, 1 };
	};

	// A tailored shirt drafted and settled in the doll's bind model space, skinned from the body and its skin appendages, and deformed each frame from the doll's live pose
	ROCOCO_INTERFACE ISkinnedShirtGeometry
	{
		[[nodiscard]] virtual bool IsBuilt() const = 0;
		// Drafts and settles the shirt for the doll and skins it from the body and its appendages. Clears any earlier shirt.
		// Throws, saying what to fix, if the doll has no body or pose, or the doll file does not give the body what the shirt needs
		// Afterwards the draw mesh is in the bind pose and its layout counts as built: the caller builds its renderer mesh from it, then calls Pose each frame
		virtual void Build(const DollApparelSource& doll, const ShirtSettings& settings) = 0;
		// The body triangles, LOD 0 in the order the renderer mesh bakes them, that the settled shirt covers. Empty while the shirt is not built
		[[nodiscard]] virtual const uint8* CoveredBodyTriangles(OUT int32& count) const = 0;
		// Layers the shirt with the trousers: tucked hides the shirt below the trouser waist, untucked lets its bottom out over the trouser surface. Null trousers means no trousers
		virtual void LayerWithTrousers(const Vec3* trouserBindPositions, int32 trouserCount, float waistHeight, cr_vec3 up, bool tucked) = 0;
		// Changes the fabric subdivision density exponent (0..6 -> ~10k * 2^n mesh points)
		virtual void SetMeshDensityExp(int32 densityExp) = 0;
		// Changes the boning seam pattern and recomputes split normals across boning seams without re-settling the cloth
		virtual void SetBoningPattern(EShirtBoning boning) = 0;
		// Active boning seam edges as pairs of particle indices (2 * edgeCount ints), for debug overlays
		[[nodiscard]] virtual const int32* BoningSeamEdges(OUT int32& edgeCount) const = 0;
		// Per-triangle colour overrides (front-face draw triangle indices). Null or count <= 0 clears overrides
		virtual void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) = 0;
		// Returns true and writes outColour when the given front-face draw triangle index has a painted colour override
		[[nodiscard]] virtual bool TryGetPaintedTriangle(int32 triangleIndex, OUT RGBAb& outColour) const = 0;
		// Skins the shirt from the doll's pose, and writes the draw mesh posed.
		// When tucking or untucking has changed the draw layout (the spare triangles), it instead writes the draw mesh for the new layout in the bind pose, leaves the shirt unposed,
		// and NeedsMeshRebuild becomes true. The caller then makes its renderer mesh again from that bind-pose draw mesh, calls MeshRebuilt, and calls Pose again to pose the shirt
		virtual void Pose(Dolls::Skinning::ISkeletonPose& pose) = 0;
		// True when the draw mesh changed its layout since the renderer mesh was last built, as when tucking or untucking adds or removes the spare triangles, so the renderer mesh must be made again
		[[nodiscard]] virtual bool NeedsMeshRebuild() const = 0;
		// Tells the shirt that the renderer mesh was made again from the current draw layout, so NeedsMeshRebuild becomes false
		virtual void MeshRebuilt() = 0;
		// True when the draw mesh was written since the renderer last uploaded it, so the upload can be skipped when the pose left it as it was
		[[nodiscard]] virtual bool DrawMeshNeedsUpload() const = 0;
		// Tells the shirt that the renderer has uploaded the current draw mesh
		virtual void DrawMeshUploaded() = 0;
		// Optional GPU compute solver (e.g. from IRenderer::GPUClothSolver()) used for the drape settle during Build. Pass null for CPU fallback
		virtual void SetGPUSolver(Graphics::IGPUClothSolver* solver) = 0;
		// Selects GPU Phong tessellation (default true) or CPU fallback tessellation (false)
		virtual void SetGpuPhongEnabled(bool enabled) = 0;
		[[nodiscard]] virtual bool IsGpuPhongEnabled() const = 0;
		// Static per-vertex Phong samples (stream 1), one per draw vertex, uploaded once when the mesh is built
		virtual void GetPhongSamples(OUT const ShirtPhongSample*& samples, OUT int32& count) const = 0;
		// Per-frame Phong control points (positions, smooth normals, shading normals), uploaded each animated frame
		virtual void GetPhongControlPoints(OUT const ShirtPhongControlPoint*& controlPoints, OUT int32& count) const = 0;
		// The draw mesh: both sides of every drawn triangle, front then back, then the spare triangles of the tucked clip. positions and normals: count corners,
		// in the bind pose after Build or after a layout change, otherwise as posed by the last Pose
		virtual void GetDrawMesh(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT int32& count) const = 0;
		// UVs and material kind of each draw corner, in draw order, for the mesh build. kind: 0 bodice, 1 sleeve, 2 cuff band, 3 cuff turned-in lip, 4 collar/lapel outer, 5 collar/lapel stand crease
		virtual void GetDrawAttributes(std::vector<Vec2>& uvs, std::vector<uint8>& kinds) const = 0;
		// The finished solid draw corners, with the material of each corner's part, for the caller to copy into its renderer mesh. See IApparelDrawSink
		virtual void WriteDrawCorners(const GarmentMaterial& baseMaterial, const ShirtSettings& colours, IApparelDrawSink& sink) const = 0;
		// The skin link debug data. UpdateSkinLinks skins the body vertices from the pose
		virtual void UpdateSkinLinks(Dolls::Skinning::ISkeletonPose& pose) = 0;
		[[nodiscard]] virtual SkinLinks GetSkinLinkData() const = 0;
		// The settled cloth of the shirt. False, with data cleared, while the shirt is not built or has no skinned particles or triangles
		virtual bool GetClothData(OUT ShirtCloth& data) const = 0;
		virtual void Clear() = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_API ISkinnedShirtGeometry* CreateSkinnedShirtGeometry();

	// Tailored trousers drafted and settled in the doll's bind model space, skinned from the body, and deformed each frame from the doll's pose
	ROCOCO_INTERFACE ISkinnedTrousersGeometry
	{
		[[nodiscard]] virtual bool IsBuilt() const = 0;
		// Drafts and settles the trousers for the doll and skins them from the body. Clears any earlier trousers.
		// Throws, saying what to fix, if the doll has no body or pose, or the doll file does not give the body what the trousers need
		// Afterwards the draw mesh is in the bind pose: the caller builds its renderer mesh from it, then calls Pose each frame
		virtual void Build(const DollApparelSource& doll, const TrousersSettings& settings) = 0;
		// The body triangles, LOD 0 in the order the renderer mesh bakes them, that the settled trousers cover, within the pelvis and the legs only
		[[nodiscard]] virtual const uint8* CoveredBodyTriangles(OUT int32& count) const = 0;
		// Skins the trousers from the doll's pose
		virtual void Pose(Dolls::Skinning::ISkeletonPose& pose) = 0;
		// Puts the draw mesh back in the bind pose, for a renderer mesh made again, as when the colour or weave changes. The next Pose poses it again
		virtual void ResetDrawMeshToBindPose() = 0;
		// The draw mesh: both sides of every triangle, front then back. positions and normals: count corners,
		// in the bind pose after Build or ResetDrawMeshToBindPose, otherwise as posed by the last Pose
		virtual void GetDrawMesh(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT int32& count) const = 0;
		// UVs of each draw corner, in draw order
		[[nodiscard]] virtual const Vec2* DrawUVs(OUT int32& count) const = 0;
		// The finished draw corners, each with the trousers' material, for the caller to copy into its renderer mesh. See IApparelDrawSink
		virtual void WriteDrawCorners(const TrousersSettings& settings, IApparelDrawSink& sink) const = 0;
		virtual void UpdateSkinLinks(Dolls::Skinning::ISkeletonPose& pose) = 0;
		[[nodiscard]] virtual SkinLinks GetSkinLinkData() const = 0;
		// The height of the trouser waist, along the body up axis, while the trousers are built. 0 otherwise
		[[nodiscard]] virtual float WaistHeight() const = 0;
		// Flares the top 3 cm of the waistband out radially by up to flareMetres at the waist, so a tucked shirt stays hidden behind it. 0 restores the settled waistband
		virtual void SetWaistbandFlare(float flareMetres) = 0;
		// The settled bind-pose trouser particles, valid while the trousers are built
		[[nodiscard]] virtual const Vec3* BindPositions(OUT int32& count) const = 0;
		// Per-triangle colour overrides (front-face draw triangle indices). Null or count <= 0 clears overrides
		virtual void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) = 0;
		// Optional GPU compute solver (e.g. from IRenderer::GPUClothSolver()) used for the drape settle during Build. Pass null for CPU fallback
		virtual void SetGPUSolver(Graphics::IGPUClothSolver* solver) = 0;
		// Updates the trouser seam and pocket boning options live without rebuilding the cloth settle
		virtual void SetBoningOptions(bool seams, bool pockets) = 0;
		virtual void Clear() = 0;
		virtual void Free() = 0;
		// Steps live trouser cloth physics for dt seconds against the doll's posed leg and pelvis colliders (or poses statically when dt <= 0).
		// Optional dollModel preserves world-space cloth inertia when the doll moves or turns in the world
		virtual void Advance(Dolls::Skinning::ISkeletonPose& pose, float dt, const Matrix4x4* dollModel = nullptr) = 0;
		// Sets wind for the live trouser cloth physics (in doll model space)
		virtual void SetWind(const Maths::Physics::GustingWind& wind, bool isOn) = 0;
		// Resets live trouser cloth velocities and positions back to the current skinned pose on the next Advance
		virtual void ResetSimulation() = 0;
		// Presses the trouser cloth just above each active boot opening smoothly inward into the boot rim and stops rendering triangles below the rim.
		// Returns true if the boot openings changed and the caller should rebuild its renderer mesh for the updated draw triangle count
		virtual bool SetBootOpenings(const BootOpening& leftBoot, const BootOpening& rightBoot) = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_API ISkinnedTrousersGeometry* CreateSkinnedTrousersGeometry();

	// Layers a shirt with the trousers, in one space: tucked draws it in inside the trousers, untucked lets it out over them. The tucked clip is the drawer's
	ROCOCO_APPAREL_API void LayerShirtWithTrousers(const Vec3* shirt, int32 shirtCount, const Vec3* trousers, int32 trouserCount, float waistHeight, cr_vec3 up, bool tucked, std::vector<Vec3>& layered);

	// Uniform k x k Phong subdivision of the shirt
	namespace ShirtWeave
	{
		ROCOCO_APPAREL_API int32 ChooseSubdivisionFactor(int32 baseVertices, int32 baseEdges, int32 baseTriangles, int32 densityExp, OUT int32& outActualPoints);
		ROCOCO_APPAREL_API Vec3 EvalPhongPosition(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& n0, const Vec3& n1, const Vec3& n2, float u, float v, float w);
	}

	// The live-physics shirt of the Cloth mode: a tailored shirt drafted to the doll and simulated live by IClothPhysics in the world where the doll stands,
	// not in her bind model space, so wind turbulence sampled at the particles' positions drapes the shirt as it always has. The caller places the doll with her model matrix,
	// steps the physics when it chooses, and builds and draws its renderer meshes from the draw arrays. Failures throw, and the caller may keep the message to show
	ROCOCO_INTERFACE IClothShirtGeometry
	{
		// Takes the doll as she stands in her bind pose: her body capsules in the world, through model, from the bones the doll file names, her frame,
		// and the body mesh she keeps the shirt off, from her body and her skin appendages (null entries skipped; leave out hair). Clears any earlier doll.
		// Throws, as the Cloth stage did, if a (BodyCapsule ...) names a bone her skeleton does not have
		virtual void SetDoll(const DollApparelSource& doll, const Matrix4x4& model) = 0;
		// Forgets the doll's body mesh, as destroying the doll did
		virtual void ClearDoll() = 0;
		[[nodiscard]] virtual bool HasDoll() const = 0;
		// True if her body could be measured, that is her doll file has a Torso capsule. A shirt can be built only then
		[[nodiscard]] virtual bool HasMeasurements() const = 0;
		[[nodiscard]] virtual int32 BodyCapsuleCount() const = 0;
		// Her body capsules in the world, BodyCapsuleCount of them. Null if there are none
		[[nodiscard]] virtual const Tailor::TailorCapsule* BodyCapsules() const = 0;
		virtual void GetBodyFrame(Vec3& outForward, Vec3& outUp) const = 0;
		// The LOD of her body taken for the body mesh. -1 if she has none
		[[nodiscard]] virtual int32 BodyColliderLod() const = 0;
		[[nodiscard]] virtual const Vec3* BodyColliderVertices(OUT int32& count) const = 0;
		[[nodiscard]] virtual const Maths::Triangulation::IndexTriangle* BodyColliderTriangles(OUT int32& count) const = 0;
		// The body region of each body mesh triangle, for the skin link debug draw
		[[nodiscard]] virtual const uint32* BodyTriangleRegions(OUT int32& count) const = 0;

		// Drafts the shirt to her measurements, cuts and sews it on MPlat's cloth tesselator and takes it into the physics, placed round her in the world. Clears any earlier shirt.
		// Throws if there is no doll or she could not be measured, or if drafting or the physics fails
		virtual void Build(const ShirtSettings& settings) = 0;
		virtual void Clear() = 0;
		[[nodiscard]] virtual bool IsBuilt() const = 0;

		// The live physics, in the world
		// Optional GPU compute solver (e.g. from IRenderer::GPUClothSolver()). Pass null for CPU fallback
		virtual void SetGPUSolver(Graphics::IGPUClothSolver* solver) = 0;
		virtual void SetPhysicsSettings(const Tailor::ClothPhysicsSettings& settings) = 0;
		virtual void SetWind(const Maths::Physics::GustingWind& wind, bool isOn) = 0;
		// Runs the fixed steps that dt, seconds, brings due. Returns the substeps run
		virtual int32 Advance(float dt) = 0;
		virtual void UpdateNormals() = 0;
		virtual void Reset() = 0;
		virtual void GetStats(OUT Tailor::ClothPhysicsStats& stats) const = 0;
		[[nodiscard]] virtual int32 ParticleCount() const = 0;
		[[nodiscard]] virtual const Maths::Physics::PhysicsParticle* Particles() const = 0;
		[[nodiscard]] virtual int32 TriangleCount() const = 0;
		[[nodiscard]] virtual const Maths::Physics::ParticleTriangle* Triangles() const = 0;

		// The Apparel::EShirtMaterialKind of each shirt triangle, in the physics' triangle order: 0 bodice, 1 sleeve, 2 cuff band, 3 cuff turned-in lip, 4 collar, 5 collar crease
		[[nodiscard]] virtual const uint8* TriangleMaterialKinds(OUT int32& count) const = 0;
		[[nodiscard]] virtual const uint32* ShirtParticleRegions(OUT int32& count) const = 0;
		[[nodiscard]] virtual const uint8* PinnedFlags(OUT int32& count) const = 0;
		[[nodiscard]] virtual const int32* TrianglePanels(OUT int32& count) const = 0;
		[[nodiscard]] virtual const Tailor::ShirtSeamEdge* SeamEdges(OUT int32& count) const = 0;

		// Layers the shirt with the trousers, given in the world, as the skinned shirt is layered: the offsets are drawn, so the physics is left as it is.
		// Tucked: the drawn shirt is clipped 1.5 cm below the trouser waist, by the heights the particles have now
		virtual void LayerWithTrousers(const Vec3* trouserWorld, int32 trouserCount, float waistAlongUp, cr_vec3 bodyUpWorld, bool tucked) = 0;
		virtual void ClearTrousersLayer() = 0;

		// Works out the solid and wire draw arrays from the shirt as it is now, and when tucked lays out the spare triangles and clips their UVs
		virtual void UpdateDrawArrays() = 0;
		// Rewrites only the draw arrays of the mesh that shows
		virtual void UpdateDrawnArrays(bool isWireframe) = 0;
		// The solid draw corners: both sides of every triangle, front then back, then the spare triangles when tucked. positions and normals: count corners
		virtual void GetSolidDraw(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT int32& count) const = 0;
		// The UV of each solid draw corner, in draw order
		[[nodiscard]] virtual const Vec2* SolidUVs() const = 0;
		// The shirt's physics triangles, which the solid draw corners repeat front, back and, when tucked, as spares
		[[nodiscard]] virtual int32 DrawTriangleCount() const = 0;
		// The wireframe draw corners: a ribbon along each edge, both faces
		virtual void GetWireDraw(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT int32& count) const = 0;
		[[nodiscard]] virtual int32 DrawnTriangles(bool isWireframe) const = 0;
		// The finished solid draw corners of the draw arrays as UpdateDrawArrays or UpdateDrawnArrays left them, each with the material of its shirt part, for the caller to copy into its renderer mesh.
		// See IApparelDrawSink
		virtual void WriteSolidDrawCorners(const GarmentMaterial& baseMaterial, const ShirtSettings& settings, IApparelDrawSink& sink) const = 0;
		// Per-triangle colour overrides (front-face draw triangle indices). Null or count <= 0 clears overrides
		virtual void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_API IClothShirtGeometry* CreateClothShirtGeometry();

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

	// ---- Shirt diagnostics: the debug meaning of the skin links, the diagnostic overlay and the snapshot, apart from the renderer (rococo.apparel.diagnostics.cpp) ----

	// True when a skin link is suspect: unmatched, a fallback, longer than 3 cm in the bind pose, or with cloth and body regions that do not meet.
	// The SeamsAndSuspects skin link debug draw shows only the seam particles and the suspect links
	[[nodiscard]] ROCOCO_APPAREL_API bool IsSuspectSkinLink(const Tailor::SkinTransferDebugLink& link);
	// The colour of the shaft of a link: red when suspect, yellow for a seam, blue for the left arm, magenta for the right arm, green for the torso and pelvis, light grey otherwise
	[[nodiscard]] ROCOCO_APPAREL_API RGBAb SkinLinkColour(const Tailor::SkinTransferDebugLink& link);
	// The colour of the ball at the body end of a link. For a suspect link it shows the cause, in this priority: black = unmatched, orange = fallback, cyan = region mismatch, white = longer than 3 cm.
	// Otherwise it is the shaft colour
	[[nodiscard]] ROCOCO_APPAREL_API RGBAb SkinLinkHeadColour(const Tailor::SkinTransferDebugLink& link);
	// The light grey of a link with no region, used for the token triangle of a link draw with nothing to show
	[[nodiscard]] ROCOCO_APPAREL_API RGBAb SkinLinkOtherColour();
	// The black of the ball that marks an unmatched cloth particle
	[[nodiscard]] ROCOCO_APPAREL_API RGBAb SkinLinkUnmatchedHeadColour();

	// Draws the shirt diagnostic overlay. The caller implements it on its rod tesselator and mesh builder
	ROCOCO_INTERFACE IShirtOverlaySink
	{
		// A rod from a to b, of the given radius and colour
		virtual void AddRod(cr_vec3 a, cr_vec3 b, float radius, RGBAb colour) = 0;
		// A triangle drawn on both sides, moved offset along its normal in each direction, in the given colour
		virtual void AddOffsetTriangle(cr_vec3 a, cr_vec3 b, cr_vec3 c, float offset, RGBAb colour) = 0;
	};

	// The bright white of the pinned vertex crosses, used for the token triangle of an overlay with nothing to draw
	[[nodiscard]] ROCOCO_APPAREL_API RGBAb ShirtOverlayPinColour();

	// Gives the sink the overlay of a shirt: colour-coded seam edges (neckline cyan, shoulder yellow, armhole magenta, side green, underarm orange),
	// white crosses on the pinned particles, and bright red triangles that penetrate the body or are inverted. Gives back how many of these it drew, 0 when there is nothing to draw
	ROCOCO_APPAREL_API int32 DrawShirtOverlay(
		IShirtOverlaySink& sink,
		const Vec3* clothPositions,
		int32 particleCount,
		const Maths::Physics::ParticleTriangle* clothTriangles,
		int32 triangleCount,
		const uint8* pinnedFlags,
		const int32* trianglePanels,
		const Tailor::ShirtSeamEdge* seamEdges,
		int32 seamEdgeCount,
		const Vec3* bodyVertices,
		int32 bodyVertexCount,
		const Maths::Triangulation::IndexTriangle* bodyTriangles,
		int32 bodyTriangleCount);

	// Writes the SEXML of a shirt snapshot. The caller implements it on its SEXML builder
	ROCOCO_INTERFACE IShirtSnapshotWriter
	{
		virtual void AddDirective(cstr name) = 0;
		virtual void CloseDirective() = 0;
		virtual void AddAtomicAttribute(cstr name, int32 value) = 0;
		virtual void AddAtomicAttribute(cstr name, bool value) = 0;
		virtual void AddAtomicAttribute(cstr name, float value) = 0;
		virtual void AddStringLiteral(cstr name, cstr value) = 0;
		virtual void AddVec3(cstr name, double x, double y, double z) = 0;
	};

	// What a shirt snapshot describes: the shirt and its settings, the body capsules and frame, and the body collider mesh
	struct ShirtSnapshotParams
	{
		cstr modeName = "cloth";
		cstr dollName = "";
		ShirtSettings shirtSettings;
		float clothStiffness = 0;
		float clothDamping = 0;
		bool isWindOn = false;
		bool isShirtWindOn = false;
		int32 skinLinkDebug = 0;
		Vec3 bodyForward{ 1, 0, 0 };
		Vec3 bodyUp{ 0, 0, 1 };
		const Tailor::TailorCapsule* capsules = nullptr;
		int32 capsuleCount = 0;
		const Vec3* clothPositions = nullptr;
		const Vec3* prevClothPositions = nullptr;
		int32 particleCount = 0;
		const Maths::Physics::ParticleTriangle* clothTriangles = nullptr;
		int32 triangleCount = 0;
		const uint8* pinnedFlags = nullptr;
		const int32* trianglePanels = nullptr;
		const Tailor::ShirtSeamEdge* seamEdges = nullptr;
		int32 seamEdgeCount = 0;
		const Vec3* bodyVertices = nullptr;
		int32 bodyVertexCount = 0;
		const Maths::Triangulation::IndexTriangle* bodyTriangles = nullptr;
		int32 bodyTriangleCount = 0;
	};

	// The headline figures of a shirt snapshot, for the text that names the written file
	struct ShirtSnapshotResult
	{
		int32 insideParticleCount = 0;
		int32 invertedTriangleCount = 0;
		float maxPenetrationDepth = 0;
	};

	// Evaluates the shirt diagnostics and writes the snapshot through the writer: the settings, the summary, the body frame and capsules, the pinned particles,
	// the seam edges, the penetrating particles, the inverted triangles, the body mesh (when given) and the shirt mesh grouped by panel.
	// The caller makes sure there is a shirt mesh to describe
	ROCOCO_APPAREL_API void WriteShirtSnapshot(const ShirtSnapshotParams& params, IShirtSnapshotWriter& writer, OUT ShirtSnapshotResult& result);

	// ---- Covered body skin: the body's skin with the triangles under clothing collapsed, and the union of the garments' coverage (rococo.apparel.covered.body.cpp) ----

	// The skinning data of one covered body corner: up to four bone influences, laid out as the renderer's BoneWeights (four uint16 bone indices, then four uint16 unorm16 weights)
	struct CoveredBodyBoneWeights
	{
		enum { MAX_BONES_PER_VERTEX = 4 };
		uint16 index[MAX_BONES_PER_VERTEX] = { 0, 0, 0, 0 };
		uint16 weight[MAX_BONES_PER_VERTEX] = { 0, 0, 0, 0 };
	};

	// One corner of a covered body triangle, in the body's bind model space. The colour is the flat placeholder colour of its section, with alpha 0
	struct CoveredBodyCorner
	{
		Vec3 position;
		Vec3 normal;
		Vec2 uv;
		RGBAb colour;
		float gloss = 0.0f;
		CoveredBodyBoneWeights boneWeights;
		bool bareMetal = false;   // Sabaton plate: the caller marks the vertex colour slice -2, so g.object.ps writes metalness 1
	};

	// Fills corners, three a triangle, with the LOD 0 skin of a body, as the doll house bakes its skinned mesh: section by section, each section in its flat placeholder colour.
	// The bone weights fold the helper bones named by foldHelpers (a list of bone name patterns, blank or null for none) into their ancestors.
	// Each body triangle, numbered in that order, whose covered flag is set (covered[i] for i < coveredCount) is collapsed to its first corner and given that corner's bone weights,
	// so skinning keeps it degenerate. Null covered collapses nothing.
	// bodyName names the body in errors, and bonePaletteCapacity is the most bones the renderer's palette holds.
	// Returns the number of corners written. Throws, saying what to fix, if the body has no LOD, its skin or skin folds cannot be built, or corners is null or capacity is too small
	ROCOCO_APPAREL_API int32 BuildCoveredBodySkin(const Dolls::Geometry::ISubModel& subModel, cstr foldHelpers, cstr bodyName, uint32 bonePaletteCapacity, const uint8* covered, int32 coveredCount, OUT CoveredBodyCorner* corners, int32 capacity);

	// Writes into merged the union of two sets of body coverage flags, such as those of the shirt and the trousers, or of the garments so far and the shoes,
	// padded with 0 to the longer. A set that is null or has a count of 0 or less covers nothing. Returns the number of flags written, 0 if neither covers anything.
	// Throws if something is covered and merged is null or capacity is less than the number of flags needed
	ROCOCO_APPAREL_API int32 MergeCoveredBodyTriangles(const uint8* first, int32 firstCount, const uint8* second, int32 secondCount, OUT uint8* merged, int32 capacity);

	// Marks every LOD 0 body triangle above the knee (not belonging to the selected lower leg(s) beneath the knee) as 1 in outHidden, for close-up foot and lower-leg inspection.
	// sideFilter: -1 both legs, 0 left leg only, 1 right leg only. Returns the number of flags written (the LOD 0 triangle count)
	ROCOCO_APPAREL_API int32 ComputeBodyTrianglesAboveKnee(const Dolls::Geometry::ISubModel& subModel, Dolls::Skinning::ISkeletonPose& pose, cstr leftLeg, cstr rightLeg, int32 sideFilter, OUT uint8* outHidden, int32 capacity);

	// Writes thin double-sided wireframe ribbons for the non-hidden LOD 0 triangles of subModel, posed by pose
	ROCOCO_APPAREL_API void WriteSubModelWireframe(const Dolls::Geometry::ISubModel& subModel, Dolls::Skinning::ISkeletonPose& pose, const uint8* hiddenTriangles, int32 hiddenCount, float ribbonHalfWidth, RGBAb colour, IApparelDrawSink& sink);

	// Gathers (child, parent) bone index pairs for the lower leg(s) beneath the knee, for bone visualization. Returns the number of pairs written
	ROCOCO_APPAREL_API int32 GatherLowerLegBonePairs(const Dolls::Geometry::ISubModel& subModel, cstr leftLeg, cstr rightLeg, int32 sideFilter, OUT int32* outChildBones, OUT int32* outParentBones, int32 capacity);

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
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_API IBodywearGeometry* CreateBodywearGeometry();

	// ---- Clothing profiler (rococo.apparel.internal.cpp) ----
	// Cheap CPU timers around clothing generation and the per-frame clothing updates, shown in the Profiling section of the Animatrix apparel panel.
	// Slots are a fixed array: adding to one is two clock reads and an add, with no allocation and no strings

	enum class EApparelProfileSlot : int32
	{
		Dresser,                 // The whole doll dresser update of a frame
		DresserMakeGarments,     // MakeChangedGarments: making again the garments whose settings changed
		DresserLayer,            // Layering the shirt with the trousers
		DresserSoles,            // UpdateSoles: heel pose, sole lift and the soles update
		DresserBodyCover,        // Hiding the body triangles the garments cover

		Shirt,                   // Skinned shirt, per frame
		ShirtPose,               // Skinning its control points, and CPU Phong tessellation when that fallback is on
		ShirtUpload,             // GPU Phong control points, or the CPU draw arrays
		ShirtPlacement,          // Following the doll's model matrix
		ShirtGenerate,           // Last build: Create or a mesh rebuild
		ShirtBuildShape,         // geometry->Build
		ShirtBuildMesh,          // RebuildMesh: draw corners into the renderer mesh, and the Phong samples

		LiveShirt,               // Live-physics shirt, per frame
		LiveShirtSimulate,       // Cloth physics
		LiveShirtMesh,           // Normals and the vertex upload
		LiveShirtGenerate,
		LiveShirtBuildShape,
		LiveShirtBuildMesh,

		Trousers,
		TrousersAdvance,         // Advance: skinning, and the wind simulation when the wind is on
		TrousersUpload,
		TrousersPlacement,
		TrousersGenerate,
		TrousersBuildShape,
		TrousersBuildMesh,

		Footwear,                // Soles, shoes, boots and Wellingtons
		FootwearPose,            // CPU skinning of every shoe corner, both sides
		FootwearUpload,          // UpdateDynamicPositionsAndNormals
		FootwearPlacement,
		FootwearGenerate,
		FootwearBuildShape,
		FootwearBuildMesh,

		Tights,                  // Skinned on the GPU: only the placement each frame
		TightsGenerate,
		TightsBuildShape,
		TightsBuildMesh,

		Bodywear,                // Skinned on the GPU: only the placement each frame
		BodywearGenerate,
		BodywearBuildShape,

		Mail,                    // Chainmail and scale mail, per frame
		MailPlacement,           // Binding the sprite textures and following the doll's model matrix
		MailBones,               // CPU skinning: reading the skin matrices of the bones the mail uses. GPU skinning: sharing the body palette
		MailSkin,                // CPU skinning of the sprite vertices and normals. Zero when the mail is skinned on the GPU
		MailCorners,             // Expanding the skinned vertices into triangle corners. Zero when the mail is skinned on the GPU
		MailUpload,              // UpdateDynamicPositionsAndNormals. Zero when the mail is skinned on the GPU

		// ---- Generation, last run: kept until the next run, wherever in the frame or between frames the build happens ----
		GenStudio,               // Garment design studios (shirt, trousers, outfit, tights, bodywear): the whole RebuildIfDirty
		GenStudioDoll,           // Building the studio's doll
		GenStudioGeometry,       // Building the garment geometry of the studio
		GenStudioLayerPose,      // Outfit layering and posing the built garments
		GenStudioMeshes,         // Renderer meshes of the studio's garment layers
		GenStudioBody,           // The body display mesh, with the covered triangles hidden
		GenStudioBones,
		GenStudioHighlight,
		GenShoeStudio,           // Shoe design studio: the whole RebuildIfDirty
		GenShoeStudioDoll,
		GenShoeStudioGeometry,
		GenShoeStudioFootPose,   // Heel, bend and toe seating, posing the shoes and baking the posed body
		GenShoeStudioMeshes,
		GenShoeStudioLeg,
		GenShoeStudioBones,

		GenTrousers,             // ISkinnedTrousersGeometry::Build, end to end
		GenTrousersCollider,     // Body and appendage collider, regions, frame, crotch height
		GenTrousersLegRings,     // Slicing the legs and fitting the leg rings
		GenTrousersPelvisRings,  // Slicing the pelvis and fitting the pelvis rings and waistband
		GenTrousersParticles,    // Particle indices, panels, transition smoothing, pockets
		GenTrousersTriangulate,  // Emitting the panel quads
		GenTrousersOrient,       // Orienting each panel outward
		GenTrousersDrapeSetup,   // Links, physics, colliders and 3D SDF build
		GenTrousersDrapeWeldGrid,// Collider mesh weld, corner normals and spatial hash grid
		GenTrousersDrapeSdfGpu,  // Narrow-band 3D SDF rasterization on GPU compute
		GenTrousersDrapeSdfCpu,  // Narrow-band 3D SDF rasterization on CPU fallback
		GenTrousersDrapeSdfUpload,// Uploading CPU-built 3D SDF texture to GPU
		GenTrousersDrapeLinksLoad,  // Building links, loading physics, capsules and partition plane
		GenTrousersDrapeProjectGpu, // One-shot particle and chord project-out on GPU compute
		GenTrousersDrapeProjectCpu, // One-shot particle and chord project-out on CPU fallback
		GenTrousersSettleGpu,    // The settle frames on GPU compute
		GenTrousersSettleCpu,    // The settle frames on CPU fallback
		GenTrousersSettleReadback, // Reading settled particles back from GPU (or copying on CPU)
		GenTrousersFairing,      // Taubin fairing and mirror symmetry
		GenTrousersUVs,          // Pattern UVs from the settled cloth
		GenTrousersDrawCorners,  // Draw corners, normals, boning and waistband flare
		GenTrousersSkinWeights,  // Transferring skin weights from the body
		GenTrousersCoverage,     // Body triangles the trousers cover
		GenTrousersDrawArrays,   // Smooth and split normals and the draw arrays

		GenShirt,                // Skinned shirt geometry Build, end to end
		GenShirtCollider,
		GenShirtDraft,           // Drafting the shirt pattern and UVs
		GenShirtDrapeSetup,      // Loading physics, colliders, 3D SDF build, pin snap and armhole conform
		GenShirtDrapeWeldGrid,   // Collider mesh weld, corner normals and spatial hash grid
		GenShirtDrapeSdfGpu,     // Narrow-band 3D SDF rasterization on GPU compute
		GenShirtDrapeSdfCpu,     // Narrow-band 3D SDF rasterization on CPU fallback
		GenShirtDrapeSdfUpload,  // Uploading CPU-built 3D SDF texture to GPU
		GenShirtDrapeLoad,       // Loading physics and backstop capsules
		GenShirtDrapePinSnap,    // Snapping pinned neckline/shoulder loop to collider mesh
		GenShirtDrapeArmholes,   // Conforming armhole band to collider mesh
		GenShirtDrapeProjectGpu, // One-shot particle and chord project-out on GPU compute
		GenShirtDrapeProjectCpu, // One-shot particle and chord project-out on CPU fallback
		GenShirtSettleGpu,       // The settle frames and normals on GPU compute
		GenShirtSettleCpu,       // The settle frames and normals on CPU fallback
		GenShirtSettleReadback,  // Reading settled particles and normals back from GPU (or copying on CPU)
		GenShirtSkinWeights,
		GenShirtFinish,          // Collar, palette, corner tables, edges, leg colliders
		GenShirtDrawArrays,      // Subdivision plan, Phong samples and draw arrays

		GenLiveShirt,
		GenLiveShirtDraft,
		GenLiveShirtFinish,

		GenFootwear,             // Shoe geometry Build, end to end
		GenFootwearFitFeet,
		GenFootwearSoles,
		GenFootwearUppers,       // Uppers, boot shafts and Wellingtons
		GenFootwearFinish,       // Lining, normals, gloss, winding
		GenFootwearSkinning,     // Corner skin weights
		GenFootwearHiddenFeet,   // Foot triangles the shoes hide

		GenTights,
		GenTightsMeasureSkin,    // Measuring, folded skin weights, gathering the body
		GenTightsExtract,        // Covered triangles and waistband edges
		GenTightsBands,          // Top band and boned risers

		GenBodywear,
		GenBodywearMeasureSkin,
		GenBodywearShape,        // Pelvis midline and the V-cut signed distance
		GenBodywearClip,         // Clipping body triangles against the cut
		GenBodywearOverlay,      // Nude overlay, trims and appendages

		BodywearBuildMesh,

		GenMail,                 // Chainmail or scale mail build, end to end, with the armour triangles under which it is hidden
		GenMailPrepare,          // Body skin weights, footwear clip and bone regions
		GenMailOccluders,        // Gathering worn armour triangles and building their spatial hash
		GenMailPlace,            // Sampling the body surface, spacing, armour hiding and writing sprite quads
		GenMailTextures,         // Making the sprite texture array once, or reusing the cached one
		GenMailMesh,             // Renderer mesh and its entity
		GenMailBuffers,          // GPU skinning: mapping doll bones to the body palette. CPU skinning: compact bone palette and posed corner buffers
		GenMailFirstPose,        // The first pose at the end of the build: sharing the body palette, or the first CPU skin and upload

		Count,

		GenFirst = GenStudio     // Slots from GenStudio up to Count are generation slots: their last run is kept. Declared after Count, which would otherwise follow on from GenStudio
	};

	// One row per slot. Per-frame slots give the smoothed milliseconds of a frame; generation slots give the last build
	struct ApparelProfileSnapshot
	{
		float solveMs = 0;       // Smoothed CPU time of the scene update, as the solve figure of the overlay
		float slotMs[(int32)EApparelProfileSlot::Count] = {};     // Smoothed milliseconds a frame, summed over every doll dresser
		float lastMs[(int32)EApparelProfileSlot::Count] = {};     // The last run of a generation slot, or the last frame in which a per-frame slot ran
		int32 lastCalls[(int32)EApparelProfileSlot::Count] = {};  // Times the slot ran in that run or frame
		int32 lastCount[(int32)EApparelProfileSlot::Count] = {};  // Work count recorded for the slot in that run or frame, such as settle frames or collider triangles
	};

	// Starts a frame: clears the frame sums. Call it before the scene update
	ROCOCO_APPAREL_API void BeginApparelProfileFrame();

	// Ends a frame: smooths the slots and records the solve time. Call it after the scene update
	ROCOCO_APPAREL_API void EndApparelProfileFrame(Time::ticks solveTicks);

	ROCOCO_APPAREL_API void GetApparelProfile(OUT ApparelProfileSnapshot& snapshot);

	// Adds the time since construction to a slot. Used through ApparelProfileScope
	ROCOCO_APPAREL_API void AddApparelProfileTime(EApparelProfileSlot slot, Time::ticks elapsed);

	// Adds a work count to a slot, shown beside its time
	ROCOCO_APPAREL_API void AddApparelProfileCount(EApparelProfileSlot slot, int32 count);

	// Starts and ends a generation run: the generation slots of one run are summed, and become the last run when the outermost run ends.
	// A generation slot timed outside any run becomes the last run as soon as it ends
	// Called when a scope starts: outside a run, a generation slot starts its own run, keeping any count added before it
	ROCOCO_APPAREL_API void BeginApparelProfileScope(EApparelProfileSlot slot);
	ROCOCO_APPAREL_API void EndApparelProfileScope(EApparelProfileSlot slot);

	ROCOCO_APPAREL_API void BeginApparelGenerationRun();
	ROCOCO_APPAREL_API void EndApparelGenerationRun();

	// Scopes of the clothing profiler. Each adds its lifetime to its slot, also when the code inside throws
	struct ApparelProfileScope
	{
		EApparelProfileSlot slot;
		Time::ticks start;
		ApparelProfileScope(EApparelProfileSlot _slot) : slot(_slot), start(Time::TickCount()) { BeginApparelProfileScope(slot); }
		~ApparelProfileScope() { AddApparelProfileTime(slot, Time::TickCount() - start); EndApparelProfileScope(slot); }
		ApparelProfileScope(const ApparelProfileScope&) = delete;
		ApparelProfileScope& operator=(const ApparelProfileScope&) = delete;
	};

	// Times consecutive steps of one function: each step runs from the previous mark to this one.
	// Steps that never run cost nothing, and a step left out simply joins the next
	struct ApparelProfilePhase
	{
		Time::ticks mark;
		ApparelProfilePhase() : mark(Time::TickCount()) {}
		void Next(EApparelProfileSlot slot)
		{
			Time::ticks now = Time::TickCount();
			AddApparelProfileTime(slot, now - mark);
			mark = now;
		}
		ApparelProfilePhase(const ApparelProfilePhase&) = delete;
		ApparelProfilePhase& operator=(const ApparelProfilePhase&) = delete;
	};

	// Marks one generation run, such as a studio rebuild or the dresser's making of changed garments
	struct ApparelGenerationRunScope
	{
		ApparelGenerationRunScope() { BeginApparelGenerationRun(); }
		~ApparelGenerationRunScope() { EndApparelGenerationRun(); }
		ApparelGenerationRunScope(const ApparelGenerationRunScope&) = delete;
		ApparelGenerationRunScope& operator=(const ApparelGenerationRunScope&) = delete;
	};
}
