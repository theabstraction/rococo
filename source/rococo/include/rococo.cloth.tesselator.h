#pragma once
// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The cloth tesselator of MPlat: the pattern pieces of a garment, cut from cloth and sewn together. A panel (a pattern piece, such as the front of a shirt) is a closed outline in the plane of the
// cloth, metres, made of edges, each a polyline split into an exact number of segments, so two edges to be sewn have as many vertices. Build triangulates each panel, keeping every boundary vertex,
// with a lattice of points inside it (Maths::Triangulation::TriangulatePolygon), welds the vertices of each seam one to one, so the pieces share particles along their seams with no gaps and no
// T junctions, places each panel in 3D, flat, wrapped round a cylinder or by the caller's IClothPanelWrap, and gives the particles, the rendering vertices with their pattern coordinates and the
// structural and bend links of a cloth simulation (Maths::Physics), across the seams too. Rest lengths are those of the flat pattern, not of the placement, so a garment placed loosely settles
// to the shape its pattern cuts. Pure C++: no script binding
#include <rococo.types.h>

namespace Rococo::Graphics
{
	// A panel of a cloth tesselator, in the order of BeginPanel from 0
	ROCOCO_ID(ID_CLOTH_PANEL, int32, -1);

	enum class EClothWrap : int32
	{
		Flat = 0,     // origin + xAxis p.x + yAxis p.y
		Cylinder = 1, // Round the axis through origin along yAxis: origin + yAxis p.y + radiusX sin(t) xAxis + radiusZ cos(t) zAxis, zAxis = Cross(xAxis, yAxis) and t = p.x / ((radiusX + radiusZ) / 2)
		Custom = 2    // By the IClothPanelWrap of SetCustomWrap
	};

	// Where a panel goes in 3D. With the outline anticlockwise seen from the outside of the garment (x to the right, y up), the triangles' normals, Cross(b - a, c - a), point out: for a cylinder
	// x = 0 faces along zAxis and x increases towards xAxis
	struct ClothPanelPlacement
	{
		EClothWrap wrap = EClothWrap::Flat;
		Vec3 origin{ 0, 0, 0 };
		Vec3 xAxis{ 1, 0, 0 };   // Unit
		Vec3 yAxis{ 0, 0, 1 };   // Unit, perpendicular to xAxis
		float radiusX = 0.1f;    // Cylinder: its radius along xAxis
		float radiusZ = 0.1f;    // And along zAxis, an ellipse if they differ
	};

	// The caller's placement of the points of panels whose wrap is Custom, such as a garment shaped over the shoulders of a body
	ROCOCO_INTERFACE IClothPanelWrap
	{
		[[nodiscard]] virtual Vec3 PlacePatternPoint(ID_CLOTH_PANEL panel, Vec2 patternPoint) const = 0;
	};

	// A particle of the cloth: a vertex of the pattern, or the vertices of the panels a seam welds into one
	struct ClothParticle
	{
		Vec3 position{ 0, 0, 0 };   // As placed, the mean of the placements of its vertices
		float area = 0;             // m^2 of cloth it carries, a third of each triangle it is a corner of: its mass is this times the areal density of the cloth
		bool isPinned = false;      // A vertex of an edge given to PinEdge
		bool isCuffPin = false;     // A pinned vertex of a cuff panel (a panel named "... Cuff") or of a collar or lapel panel (named "...Collar"): held where it was placed, not snapped as the neckline is
		bool isOnSeam = false;
	};

	// A vertex of a panel, for rendering: each panel has its own, so its pattern coordinates (the basis of its UVs) are its own, but those of a seam share a particle
	struct ClothVertex
	{
		Vec2 pattern{ 0, 0 };       // In the plane of its panel, metres
		int32 particle = -1;
		ID_CLOTH_PANEL panel;
	};

	// Three indices, of vertices or of particles, anticlockwise in the pattern
	struct ClothTriangle
	{
		int32 a = -1;
		int32 b = -1;
		int32 c = -1;
	};

	enum class EClothLink : int32
	{
		Structural = 0, // Each edge of a triangle, once: the cloth's stretch
		Bend = 1,       // Between the far corners of each pair of triangles sharing an edge, its length when the pair lies flat: the cloth's stiffness to folding, across seams too
		Count = 2
	};

	// Two particles and their rest length, metres
	struct ClothLink
	{
		int32 a = -1;
		int32 b = -1;
		float length = 0;
	};

	ROCOCO_INTERFACE IClothTesselator
	{
		// Forgets the panels, seams, pins and results. The interior spacing and the custom wrap are kept
		virtual void Clear() = 0;

		// The spacing of the lattice of points inside each panel, metres, about the length of the edges of the triangles. Make the segments of the edges about this long too. Default 0.03
		virtual void SetInteriorSpacing(float metres) = 0;

		// The wrap of panels whose placement is Custom. It must outlive Build. Null for none
		virtual void SetCustomWrap(IClothPanelWrap* wrap) = 0;

		// Starts the outline of a new panel and returns its id. The name, copied, is for errors. Throws if a panel is open
		virtual ID_CLOTH_PANEL BeginPanel(cstr name) = 0;

		// Adds the next edge of the open panel: a polyline from points[0], its start corner, through the rest, to the start of the next edge, or of the first for the last edge. It is split into
		// exactly segments pieces of equal length along it. Returns its index in the panel, from 0. Throws if no panel is open, count < 1 or segments < 1
		virtual int32 AddEdge(const Vec2* points, int32 count, int32 segments) = 0;

		// Closes the outline of the open panel. Throws if it has fewer than three boundary vertices
		virtual void EndPanel() = 0;

		// Where the panel goes in 3D. Default Flat at the origin
		virtual void SetPlacement(ID_CLOTH_PANEL panel, const ClothPanelPlacement& placement) = 0;

		// Sews edgeA of panelA to edgeB of panelB: vertex k of edge A, from its start corner, to vertex k of edge B, or to vertex segments - k if isReversed. Two pieces sewn face to face, as most
		// seams are, run opposite ways round their outlines, so isReversed is the usual case. Both corners of each edge are sewn. Throws if either edge is unknown or their segments differ
		virtual void AddSeam(ID_CLOTH_PANEL panelA, int32 edgeA, ID_CLOTH_PANEL panelB, int32 edgeB, bool isReversed) = 0;

		// The particles of the edge are pinned, as a hem held to a rail
		virtual void PinEdge(ID_CLOTH_PANEL panel, int32 edge) = 0;

		// Triangulates the panels, welds the seams, places the particles and makes the links. Throws if a panel is open or an outline is not a simple polygon
		virtual void Build() = 0;

		// ---- The results of the last Build, valid until Clear, Build or the next BeginPanel ----

		[[nodiscard]] virtual int32 PanelCount() const = 0;
		[[nodiscard]] virtual cstr PanelName(ID_CLOTH_PANEL panel) const = 0;

		[[nodiscard]] virtual int32 ParticleCount() const = 0;
		[[nodiscard]] virtual const ClothParticle* Particles() const = 0;

		[[nodiscard]] virtual int32 VertexCount() const = 0;
		[[nodiscard]] virtual const ClothVertex* Vertices() const = 0;

		// Triangles of vertices, and the same triangles of particles, in the same order
		[[nodiscard]] virtual int32 TriangleCount() const = 0;
		[[nodiscard]] virtual const ClothTriangle* VertexTriangles() const = 0;
		[[nodiscard]] virtual const ClothTriangle* ParticleTriangles() const = 0;

		[[nodiscard]] virtual int32 LinkCount(EClothLink kind) const = 0;
		[[nodiscard]] virtual const ClothLink* Links(EClothLink kind) const = 0;

		// The particle of vertex k, from the start corner, of the edge of the panel. -1 if any is out of range
		[[nodiscard]] virtual int32 GetEdgeParticle(ID_CLOTH_PANEL panel, int32 edge, int32 k) const = 0;
	};
}
