// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Rococo apparel: shirt diagnostics. The debug meaning of the skin links, the diagnostic overlay and the shirt snapshot

#include <rococo.apparel.h>
#include <rococo.apparel.shirt.h>

namespace Rococo::Apparel
{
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
}
