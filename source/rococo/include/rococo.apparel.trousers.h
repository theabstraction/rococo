// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Rococo apparel: the tailored trousers. Their settings and length, and the skinned trousers with their live cloth physics

#include <rococo.apparel.h>
#include <rococo.apparel.common.h>
#include <rococo.tailor.h>

namespace Rococo::Apparel
{
	// The length of the tailored trousers
	using Tailor::ETrousersLength;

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
}
