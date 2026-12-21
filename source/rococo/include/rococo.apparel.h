// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Rococo apparel (rococo.apparel.dll): shoes, boots, sandals, skinned shirts and skinned trousers fitted to a doll, apart from any scene, ECS or renderer.
// The doll is given as its bind-pose sub models (Dolls::Geometry::ISubModel) and its skeleton pose (Dolls::Skinning::ISkeletonPose), with the leg chain names, the forward direction
// and the body capsules of its doll file. Each generator drafts, fits, settles and skins its garment in the doll's bind model space, and poses it each frame from the doll's live pose.
// It gives back plain mesh data, one entry per triangle corner, in the order a renderer mesh takes it: positions, normals, UVs, a material kind per corner, gloss and ambient occlusion.
// The caller builds the renderer mesh from that data, with its own materials, and owns the entities. Shoes are cut with MPlat's rim tesselator and garments with its cloth tesselator,
// both compiled into this library

#include <rococo.types.h>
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

namespace Rococo::Apparel
{
	using Rococo::Strings::HString;

	// ---- Style settings, shared with the animatrix, which names them as it always did ----

	enum class EShirtSleeveColour : int32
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
	enum class EShirtCollar : int32
	{
		None = 0,
		Collar = 1, // Turned-down shirt collar
		Lapel = 2   // Notched collar and lapels framing a V-front
	};

	struct ShirtSettings
	{
		EShirtSleeveColour bodyColour = EShirtSleeveColour::MatchBodice;   // MatchBodice = default wool grey
		EShirtSleeveColour sleeveColour = EShirtSleeveColour::MatchBodice; // MatchBodice = matches body colour
		float narrowness = 0.0f;        // -1 loose/wide to +1 narrow/fitted
		float lengthBelowWaist = 0.04f; // -0.12 cropped to +0.35 long, metres
		float sleeveLength = 0.6f;      // 0.20 short cap to 1.95 full wrist
		float upperArmTaper = 0.0f;     // -1 flared/wide to +1 tapered/snug at bicep/elbow
		float wristTaper = 0.0f;        // -1 flared/wide to +1 tapered/snug at cuff/wrist
		float cuffHeight = 0.025f;      // 0 no cuffs to 0.12 m: the turned cuff band at the end of each sleeve
		EShirtSleeveColour cuffColour = EShirtSleeveColour::MatchBodice; // Of the cuffs: MatchBodice matches the sleeve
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
	};

	// The length of the tailored trousers
	enum class ETrouserLength : int32
	{
		Shorts = 0,
		Knee = 1,
		Capri = 2,
		Full = 3
	};

	// The style of the shoe upper over the soles
	enum class EShoeUpperStyle : int32
	{
		None = 0,    // Soles only
		Shoe,        // A closed shoe: closed heel cup and toe cap, with a collar opening
		OpenToe,     // A closed heel and vamp, with the toe cap open
		Sandal,      // One front strap over the forefoot, leaving the toes and the ankle visible
		Boot         // The closed shoe with a shaft rising from the ankle collar up the lower leg, topped by the folded AO rim
	};

	// The shoe soles, each fitted to the doll's own foot
	struct SolesSettings
	{
		float soleHeight = 0.018f;     // The thickness of the sole under the foot, 0.005 to 0.05 m. Wearing soles raises the doll by this
		float toeRise = 0.009f;        // The toe spring: how far the front of the sole curves up towards the toe, 0 to 0.03 m
		float heelElevation = 0.0f;    // How far the heel is raised above the forefoot, 0 to 0.03 m
		RGBAb colour{ 42, 36, 32, 255 };
		EShoeUpperStyle upperStyle = EShoeUpperStyle::Shoe;
		float collarHeight = 0.055f;   // How far the collar entrance of the shoe rises above the sole top, 0.02 to 0.12 m
		float bootHeight = 0.22f;      // How far the top of the boot shaft rises above the sole top, 0.08 m at the ankle to 0.42 m half way up the leg
		RGBAb upperColour{ 96, 58, 36, 255 };
		float soleGloss = 0.06f;       // The gloss of the sole and its sides, 0 matte to 1 mirror
		float upperGloss = 0.58f;      // The gloss of the top of the upper, 0 matte to 1 mirror. Its sides stay proportionally more matte
	};

	struct TrousersSettings
	{
		ETrouserLength length = ETrouserLength::Full;
		float fit = 0.0f;   // -1 loose to +1 close fitting
		EShirtSleeveColour colour = EShirtSleeveColour::Navy;
		EShirtWeave weave = EShirtWeave::Twill;
		bool useCustomColour = false;                    // True if the colour was chosen with the colour picker, in customColour
		RGBAb customColour{ 34, 52, 108, 255 };
		float gloss = 0.05f;            // The gloss of the trouser material, 0 matte to 1 mirror
	};

	// The doll the apparel is fitted to, in the bind model space of its body
	struct DollApparelInput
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
	};

	// What the skin link debug draw of a skinned garment shows
	enum class ESkinLinkDebug : int32
	{
		Off = 0,
		All,               // A rod from every cloth particle to the body point it took its skin weights from
		SeamsAndSuspects   // Only the seam particles (such as the armholes) and the suspect links: mismatched, fallback, unmatched or longer than 3 cm
	};

	// The body points a skinned garment took its skin weights from, for the skin link debug draw, as posed at the last UpdateSkinLinks
	struct SkinLinkData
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

	// Shoe soles, shoes, sandals and boots fitted to the doll's own feet, built from the bind-pose foot geometry with the rim tesselator, and attached to the foot bones
	ROCOCO_INTERFACE IShoeGeometry
	{
		[[nodiscard]] virtual bool IsBuilt() const = 0;
		// How far wearing the shoes raises the doll, so the bottom of the soles rests on the floor. 0 while they are not built
		[[nodiscard]] virtual float LiftHeight() const = 0;
		// Builds the shoes for the doll from its feet and those of its appendages. Clears any earlier shoes.
		// Throws, saying what to fix, if the doll has no body, a foot bone is not found, a foot cannot be fitted, or no shoe triangles are built
		virtual void Build(const DollApparelInput& doll, const SolesSettings& settings) = 0;
		// Takes the colours and gloss of the settings, without rebuilding
		virtual void SetAppearance(const SolesSettings& settings) = 0;
		// Poses the shoes from the doll's pose: each sole and the lower and front of its upper follow the foot bone, the back of the upper takes the heel and ankle skin blend
		virtual void Pose(Dolls::Skinning::ISkeletonPose& pose) = 0;
		// The mesh as posed last, or in the bind pose when it has not been posed since it was built or its appearance changed.
		// Both sides of every triangle, front then back. positions and normals: count corners. uvs, isUpper (1 upper, 0 sole), gloss and ao: count corners
		virtual void GetDrawMesh(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT int32& count) const = 0;
		[[nodiscard]] virtual const Vec2* CornerUVs() const = 0;
		[[nodiscard]] virtual const uint8* CornerIsUpper() const = 0;
		[[nodiscard]] virtual const float* CornerGloss() const = 0;
		[[nodiscard]] virtual const float* CornerAO() const = 0;
		// The body triangles, LOD 0 in the order the renderer mesh bakes them, of the feet hidden below the entrance of a closed shoe or open-toe shoe. All 0 for soles only and sandals
		[[nodiscard]] virtual const uint8* HiddenFootTriangles(OUT int32& count) const = 0;
		virtual void Clear() = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_API IShoeGeometry* CreateShoeGeometry();

	// The settled cloth of a skinned shirt, in the doll's bind model space unless a field says otherwise: its particles, triangles, pins, panels and seams,
	// and the body capsules and frame it was drafted on. Read by callers that inspect the shirt, such as the animatrix's shirt diagnostic
	struct ShirtClothData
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
		virtual void Build(const DollApparelInput& doll, const ShirtSettings& settings) = 0;
		// The body triangles, LOD 0 in the order the renderer mesh bakes them, that the settled shirt covers. Empty while the shirt is not built
		[[nodiscard]] virtual const uint8* CoveredBodyTriangles(OUT int32& count) const = 0;
		// Layers the shirt with the trousers: tucked hides the shirt below the trouser waist, untucked lets its bottom out over the trouser surface. Null trousers means no trousers
		virtual void SetTrouserLayer(const Vec3* trouserBindPositions, int32 trouserCount, float waistHeight, cr_vec3 up, bool tucked) = 0;
		// Changes the fabric subdivision density exponent (0..6 -> ~10k * 2^n mesh points)
		virtual void SetMeshDensityExp(int32 densityExp) = 0;
		// Skins the shirt from the doll's pose, and writes the draw mesh posed.
		// When tucking or untucking has changed the draw layout (the spare triangles), it instead writes the draw mesh for the new layout in the bind pose, leaves the shirt unposed,
		// and NeedsMeshRebuild becomes true. The caller then makes its renderer mesh again from that bind-pose draw mesh, calls MeshRebuilt, and calls Pose again to pose the shirt
		virtual void Pose(Dolls::Skinning::ISkeletonPose& pose) = 0;
		// True when the draw mesh changed its layout since the renderer mesh was last built, as when tucking or untucking adds or removes the spare triangles, so the renderer mesh must be made again
		[[nodiscard]] virtual bool NeedsMeshRebuild() const = 0;
		// Tells the shirt that the renderer mesh was made again from the current draw layout, so NeedsMeshRebuild becomes false
		virtual void MeshRebuilt() = 0;
		// The draw mesh: both sides of every drawn triangle, front then back, then the spare triangles of the tucked clip. positions and normals: count corners,
		// in the bind pose after Build or after a layout change, otherwise as posed by the last Pose
		virtual void GetDrawMesh(OUT const Vec3*& positions, OUT const Vec3*& normals, OUT int32& count) const = 0;
		// UVs and material kind of each draw corner, in draw order, for the mesh build. kind: 0 bodice, 1 sleeve, 2 cuff band, 3 cuff turned-in lip, 4 collar/lapel outer, 5 collar/lapel stand crease
		virtual void GetDrawAttributes(std::vector<Vec2>& uvs, std::vector<uint8>& kinds) const = 0;
		// The skin link debug data. UpdateSkinLinks skins the body vertices from the pose
		virtual void UpdateSkinLinks(Dolls::Skinning::ISkeletonPose& pose) = 0;
		[[nodiscard]] virtual SkinLinkData GetSkinLinkData() const = 0;
		// The settled cloth of the shirt. False, with data cleared, while the shirt is not built or has no skinned particles or triangles
		virtual bool GetClothData(OUT ShirtClothData& data) const = 0;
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
		virtual void Build(const DollApparelInput& doll, const TrousersSettings& settings) = 0;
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
		virtual void UpdateSkinLinks(Dolls::Skinning::ISkeletonPose& pose) = 0;
		[[nodiscard]] virtual SkinLinkData GetSkinLinkData() const = 0;
		// The height of the trouser waist, along the body up axis, while the trousers are built. 0 otherwise
		[[nodiscard]] virtual float WaistHeight() const = 0;
		// Flares the top 3 cm of the waistband out radially by up to flareMetres at the waist, so a tucked shirt stays hidden behind it. 0 restores the settled waistband
		virtual void SetWaistbandFlare(float flareMetres) = 0;
		// The settled bind-pose trouser particles, valid while the trousers are built
		[[nodiscard]] virtual const Vec3* BindPositions(OUT int32& count) const = 0;
		virtual void Clear() = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_API ISkinnedTrousersGeometry* CreateSkinnedTrousersGeometry();

	// Layers a shirt with the trousers, in one space: tucked draws it in inside the trousers, untucked lets it out over them. The tucked clip is the drawer's
	ROCOCO_APPAREL_API void LayerShirtOverTrousers(const Vec3* shirt, int32 shirtCount, const Vec3* trousers, int32 trouserCount, float waistHeight, cr_vec3 up, bool tucked, std::vector<Vec3>& layered);

	// Uniform k x k Phong subdivision of the shirt
	namespace ShirtWeave
	{
		ROCOCO_APPAREL_API int32 ChooseSubdivisionFactor(int32 baseVertices, int32 baseEdges, int32 baseTriangles, int32 densityExp, OUT int32& outActualPoints);
		ROCOCO_APPAREL_API Vec3 EvalPhongPosition(const Vec3& p0, const Vec3& p1, const Vec3& p2, const Vec3& n0, const Vec3& n1, const Vec3& n2, float u, float v, float w);
	}
}
