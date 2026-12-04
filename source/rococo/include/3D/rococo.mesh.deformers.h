// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

#include <rococo.types.h>

// Mesh deformers: pure functions that modify arrays of object vertices in place, taking the normals with the positions.
// They are what IMeshBuilder's BendVertices, TaperVertices, TwistVertices and TransformVertices apply to the mesh being built, and they are unit tested in rococo.util.test.
//
// Each of bend, taper and twist works along the z axis of the mesh. To deform along another axis, transform the mesh so that axis is z, deform it, then transform it back.
// Positions and normals are moved by the exact map: a normal is transformed by the inverse transpose of the map's Jacobian at the vertex, then normalized.
// Vertex arrays are in triangles (three vertices to a triangle) only where a function says so.

namespace Rococo::Graphics
{
	struct ObjectVertex;
}

namespace Rococo::Graphics::Deformers
{
	// The bend: a mesh made straight along z is bent round a circular arc in the x-z plane. s = z - z0 is the distance along the axis.
	// Where s <= bendStart nothing moves. From bendStart to bendEnd the axis follows an arc of the given curvature (1 / radius, positive bends towards +x).
	// Beyond bendEnd the axis runs on straight along the arc's final tangent. y is unchanged, and lengths along the axis are kept: (x, y, z) maps to C(s) + x N(s) + y Y,
	// where C is the bent axis and N its normal in the x-z plane. A curvature with a magnitude below 1.0e-6 is no bend. This is the BendRange modifier of HV's mesh.sweep.sxy.
	struct BendSpec
	{
		float z0;
		float bendStart;
		float bendEnd;
		float curvature;
	};

	// Where the bend sends the point (x, z), with the cosine and sine of the angle through which the axis frame has turned there
	void BendPoint(const BendSpec& spec, float x, float z, float& xOut, float& zOut, float& cosTheta, float& sinTheta);

	// Bends nVertices vertices. Throws if bendEnd < bendStart or a value is not finite
	void Bend(ObjectVertex* vertices, size_t nVertices, const BendSpec& spec);

	// Scales x and y by a factor that runs linearly from scaleAtZ0 at z0 to scaleAtZ1 at z1, held constant outside that range. Throws if z1 <= z0 or a value is not finite
	void Taper(ObjectVertex* vertices, size_t nVertices, float z0, float z1, float scaleAtZ0, float scaleAtZ1);

	// Turns x and y about the z axis by an angle that runs linearly from radiansAtZ0 at z0 to radiansAtZ1 at z1, held constant outside that range. Throws if z1 <= z0 or a value is not finite
	void Twist(ObjectVertex* vertices, size_t nVertices, float z0, float z1, float radiansAtZ0, float radiansAtZ1);

	// Applies an affine transform to triangles (nVertices must be a multiple of 3). Normals go by the inverse transpose of the 3x3 part.
	// A transform with a negative determinant mirrors the mesh, so the second and third vertices of each triangle are swapped to keep the winding. Throws if the 3x3 part is singular
	void TransformTriangles(ObjectVertex* vertices, size_t nVertices, cr_m4x4 transform);
}
