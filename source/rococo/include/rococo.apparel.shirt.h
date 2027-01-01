// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Rococo apparel: the tailored shirt. Its settings, collar and boning, the skinned shirt, the live-physics shirt of the Cloth mode, and the shirt subdivision

#include <rococo.apparel.h>
#include <rococo.apparel.common.h>
#include <rococo.maths.h>
#include <rococo.tailor.h>
#include <vector>

namespace Rococo::Apparel
{
	// Optional neckline trim and front closure style for the tailored shirt
	using Tailor::EShirtCollar;
	using Tailor::EShirtFront;

	// Corset-style boning seam patterns mapped onto edges of the shirt mesh.
	// Triangles sharing a boning seam do not interpolate normals across the seam, while vertices outside the seams stay smooth.
	// Princess drafts the bodice as princess-line panels so the boning follows true smooth mesh edges rather than zig-zagging across triangles
	enum class EShirtBoning : int32
	{
		None = 0,       // Standard smooth shading across all shirt edges
		Seams = 1,      // Existing garment seams (side, shoulder, armhole)
		Princess = 2,   // Side seams plus true princess-line panel seams from mid-armhole over bust/back to hem
		Horizontal = 3, // Side seams plus horizontal hooped boning lines along mesh rows
		Chevron = 4,    // Side seams plus symmetric V-shaped diagonal boning along +/-60 deg mesh lines
		Diamond = 5,    // Side seams plus full +/-60 deg diamond lattice boning
		Count = 6
	};

	[[nodiscard]] ROCOCO_APPAREL_API cstr ShirtBoningName(EShirtBoning boning);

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
		EShirtFront front = EShirtFront::Closed;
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
		float boningStiffness = 0.75f;  // 0 none to 1 stiff boning band along active boning seams
		float seamDepth = 0.001f;       // 0 flat to 0.003 m valley-and-puff relief along active boning seams
	};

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
		virtual void SetBoningSeamDepth(float depthMetres) = 0;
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
		[[nodiscard]] virtual bool GetAttachmentSurface(OUT ShirtAttachment& surface) const = 0;
		[[nodiscard]] virtual uint64 AttachmentRevision() const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_API ISkinnedShirtGeometry* CreateSkinnedShirtGeometry();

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
		// The live cloth in world space, and one point of its drawn outer face
		virtual void GetAttachmentSurface(std::vector<AttachmentTriangle>& triangles) const = 0;
		[[nodiscard]] virtual bool EvalAttachment(int32 triangle, Vec3 bary, OUT Vec3& position, OUT Vec3& normal) const = 0;
		[[nodiscard]] virtual uint64 AttachmentRevision() const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_APPAREL_API IClothShirtGeometry* CreateClothShirtGeometry();
}
