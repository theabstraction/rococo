// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The Cloth mode of the animatrix: a scene of its own, apart from the track and the Weapons mode. A gallows without a rope, a pole stood on a cross of timbers and a beam from near its top,
// with a square of cloth anchored along the top of the beam, blown by a gusting wind; beside it, at a toggle, the doll of the config in her bind pose, and at another a T-shirt tailored to her.
// The physics of both cloths is IClothPhysics of rococo.tailor, over the stateless cloth functions of Maths::Physics: Verlet particles held by links, the air on each triangle, and capsules
// that the cloth wraps round and rests on; the shirt also keeps off her body mesh, a LOD of it in the world, through IClothPhysics::SetColliderMesh. The shirt is drafted by ITailor from her body capsules, the (BodyCapsule ...) of the doll file, seen through IDollTailoring, and cut and sewn by
// MPlat's IClothTesselator. Each cloth's mesh is made once, front and back faces, and its positions and normals rewritten each frame through IMeshes::UpdateDynamicPositionsAndNormals.
// The wireframe toggle draws the cloths only as a thin ribbon along each edge of their triangles, both faces, in place of their solid meshes; everything else stays solid
#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <3D/rococo.material-builder.h>
#include <rococo.strings.h>
#include <rococo.time.h>
#include <rococo.tailor.h>
#include <rococo.dolls.skinning.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <unordered_set>
#include <unordered_map>
#include <math.h>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Graphics;
using namespace Rococo::Components;
using namespace Rococo::Animatrix;
using namespace Rococo::Maths::Physics;
using namespace Rococo::Tailor;
using namespace Rococo::Dolls;

namespace
{
	cstr const FLOOR_MESH = "animatrix.cloth.floor";
	cstr const GALLOWS_MESH = "animatrix.cloth.gallows";
	cstr const CLOTH_MESH = "animatrix.cloth.cloth";
	cstr const CLOTH_WIRE_MESH = "animatrix.cloth.cloth.wire";
	cstr const SHIRT_MESH = "animatrix.cloth.shirt";
	cstr const SHIRT_WIRE_MESH = "animatrix.cloth.shirt.wire";
	cstr const SHIRT_LINK_MESH = "animatrix.cloth.shirt.skinlinks";
	cstr const CLOTH_MATERIAL_FILE = "!textures/hv/materials/hi-rez/fabric.sexml"; // In assets-cooked, which -assets: stands in for
	cstr const CLOTH_MATERIAL_NAME = "fabric.wool";
	cstr const WEAVE_PIXEL_SHADER = "!shaders/compiled/g.weave.ps"; // gbuffer/g.weave.ps.hlsl: the procedural plain weave, no fabric texture
	const RGBAb SHIRT_WOOL_COLOUR(128, 125, 121, 255);                        // The average colour of the fabric.wool colour map

	// True if the weave shader is compiled and can be loaded. If it is not, the shirt keeps the fabric.wool material
	bool IsWeaveShaderAvailable(Platform& platform)
	{
		try
		{
			platform.graphics.renderer.Shaders().CreatePixelShader(WEAVE_PIXEL_SHADER);
			return true;
		}
		catch (IException&)
		{
			return false;
		}
	}

	// The gallows, world space, z up. The beam runs along y, the cloth hangs from it across x
	constexpr float POLE_Y = -0.95f;
	constexpr float POLE_RADIUS = 0.055f;
	constexpr float POLE_HEIGHT = 2.6f;
	constexpr float BEAM_Z = 2.45f;
	constexpr float BEAM_RADIUS = 0.04f;
	constexpr float BEAM_END_Y = 0.95f;
	constexpr float BRACE_RADIUS = 0.03f;
	constexpr float FOOT_RADIUS = 0.045f;
	constexpr float FOOT_LENGTH = 0.55f;
	constexpr float FLOOR_SIZE = 6.0f;

	// The cloth: a square of COLUMNS x ROWS particles, CLOTH_SIZE on a side, its first row anchored along the top of the beam, a little over to -x, so it lies over the beam and hangs down its +x side
	constexpr int32 COLUMNS = 25;
	constexpr int32 ROWS = 25;
	constexpr int32 PARTICLES = COLUMNS * ROWS;
	constexpr float CLOTH_SIZE = 1.2f;
	constexpr float CLOTH_Y0 = -0.4f;          // The end of the anchored edge nearer the pole, clear of the brace
	constexpr float PARTICLE_RADIUS = 0.012f;  // The thickness the beam and the floor keep the cloth off by
	constexpr float ANCHOR_DEGREES = 100.0f;   // Where round the beam the anchored row is, from +x towards +z
	constexpr float FACE_OFFSET = 0.0008f;     // Metres each face is lifted along its own normal, so front and back never fight for the same depth

	// The doll stands beside the gallows, past the end of the beam, facing +x, the way the camera starts
	const Vec3 DOLL_POSITION{ 0.15f, 1.85f, 0.0f };
	constexpr float SHIRT_PARTICLE_RADIUS = 0.008f;
	constexpr float SHIRT_UV_METRES = 0.5f;    // The pattern's metres a repeat of the texture covers
	constexpr int32 MAX_GARMENT_COLLIDERS = 32;
	constexpr int32 MAX_COLLIDER_TRIANGLES = 20000; // The body mesh the shirt keeps off is the most detailed LOD of her body with no more triangles than this
	constexpr float SHIRT_MESH_CLEARANCE = 0.007f;   // Metres the shirt's particles are kept off the body mesh
	constexpr float MESH_CAPSULE_BACKSTOP = 0.55f;   // The share of their radius the garment capsules keep when the body mesh is there: well inside her, so they only backstop the mesh and never hold a fitted waist or sleeve out

	// The wireframe: a ribbon of this width along each edge, lifted off the cloth so it is seen from both sides
	constexpr float WIRE_HALF_WIDTH = 0.0016f;
	constexpr float WIRE_OFFSET = 0.0015f;
	const RGBAb WIRE_COLOUR(255, 214, 120, 255);
	const RGBAb SHIRT_FLAT_COLOUR(70, 96, 150, 255);

	const Vec3 CAMERA_TARGET{ 0.0f, 0.0f, 1.65f };
	const Vec3 CAMERA_TARGET_WITH_DOLL{ 0.1f, 0.85f, 1.45f };
	constexpr float CAMERA_DISTANCE = 4.2f;
	constexpr float CAMERA_DISTANCE_WITH_DOLL = 4.6f;
	constexpr float FREE_LOOK_DEGREES_PER_PIXEL = 0.12f;
	constexpr float FREE_CAMERA_WHEEL_METRES = 0.5f;        // The wheel moves the camera this far along its view for each click
	constexpr float FREE_CAMERA_PITCH_LIMIT_DEGREES = 89.0f; // The camera looks up or down to within a degree of straight up or down

	const RGBAb FLOOR_LIGHT(150, 145, 135, 255);
	const RGBAb FLOOR_DARK(105, 100, 95, 255);
	const RGBAb WOOD_COLOUR(110, 74, 42, 255);
	const RGBAb DARK_WOOD_COLOUR(80, 52, 30, 255);
	const RGBAb CANVAS_COLOUR(196, 172, 128, 255);

	void AddFloorQuad(IMeshBuilder& mb, float x0, float y0, float x1, float y1, RGBAb colour)
	{
		auto vertex = [colour](float x, float y, float u, float v)
		{
			ObjectVertex ov;
			ov.position = Vec3{ x, y, 0 };
			ov.normal = Vec3{ 0, 0, 1 };
			ov.uv = Vec2{ u, v };
			ov.material = MaterialVertexData::Untextured(colour, 0.1f);
			return ov;
		};

		auto a = vertex(x0, y0, 0, 0);
		auto b = vertex(x1, y0, 1, 0);
		auto c = vertex(x1, y1, 1, 1);
		auto d = vertex(x0, y1, 0, 1);

		// Rococo winds triangles so that Cross(b - a, c - a) points against the normal
		mb.AddTriangle(a, c, b);
		mb.AddTriangle(a, d, c);
	}

	int32 FindBone(ArrayInternal<Geometry::Bone> bones, cstr name)
	{
		if (!name || !*name) return -1;
		for (size_t i = 0; i < bones.nElements; i++)
		{
			cstr boneName = bones.data[i].boneName;
			if (boneName && EqI(boneName, name)) return (int32)i;
		}
		return -1;
	}

	ETailorBodyPart ToTailorPart(EBodyPart part)
	{
		switch (part)
		{
		case EBodyPart::Pelvis: return ETailorBodyPart::Pelvis;
		case EBodyPart::Torso: return ETailorBodyPart::Torso;
		case EBodyPart::Head: return ETailorBodyPart::Head;
		case EBodyPart::UpperArm: return ETailorBodyPart::UpperArm;
		case EBodyPart::Forearm: return ETailorBodyPart::Forearm;
		case EBodyPart::Thigh: return ETailorBodyPart::Thigh;
		case EBodyPart::Shin: return ETailorBodyPart::Shin;
		default: return ETailorBodyPart::Other;
		}
	}

	// The doll as tailoring sees her: the world capsules of her body, from the bones the doll file names, and her frame. The adapter between the animatrix's doll and rococo.tailor
	class DollTailoring final : public IDollTailoring
	{
	public:
		std::vector<TailorCapsule> capsules;
		Vec3 forward{ 1, 0, 0 };
		Vec3 up{ 0, 0, 1 };

		int32 BodyCapsuleCount() const override
		{
			return (int32)capsules.size();
		}

		TailorCapsule GetBodyCapsule(int32 index) const override
		{
			return index >= 0 && index < (int32)capsules.size() ? capsules[index] : TailorCapsule();
		}

		void GetBodyFrame(Vec3& outForward, Vec3& outUp) const override
		{
			outForward = forward;
			outUp = up;
		}
	};

	// A cloth drawn from its IClothPhysics: a mesh of front and back faces with UVs of its own at each corner, and its wireframe, a ribbon along each edge, both faces
	// The sleeves' material for a sleeve colour: the bodice's own for Match, else the colour with a little of the fabric's weave blended over it, keeping the fabric's normal map
	MaterialVertexData MakeSleeveMaterial(const MaterialVertexData& bodiceMaterial, EShirtSleeveColour colour)
	{
		if (colour == EShirtSleeveColour::MatchBodice) return bodiceMaterial;

		RGBAb tint(244, 244, 246, 0);
		switch (colour)
		{
		case EShirtSleeveColour::White: tint = RGBAb(244, 244, 246, 0); break;
		case EShirtSleeveColour::Black: tint = RGBAb(34, 34, 40, 0); break;
		case EShirtSleeveColour::Red:   tint = RGBAb(196, 44, 44, 0); break;
		case EShirtSleeveColour::Blue:  tint = RGBAb(52, 112, 212, 0); break;
		case EShirtSleeveColour::Green: tint = RGBAb(46, 148, 76, 0); break;
		case EShirtSleeveColour::Navy:  tint = RGBAb(34, 52, 108, 0); break;
		case EShirtSleeveColour::Gold:  tint = RGBAb(218, 174, 48, 0); break;
		default: return bodiceMaterial;
		}

		if (bodiceMaterial.txColourId != TextureSliceId(-1))
		{
			MaterialVertexData mat = bodiceMaterial;
			mat.colour = RGBAb(tint.red, tint.green, tint.blue, 48);
			return mat;
		}
		return MaterialVertexData::Untextured(tint, bodiceMaterial.gloss);
	}

	// The material of a part dyed with a colour chosen with the colour picker, as MakeSleeveMaterial dyes it with a preset
	MaterialVertexData MakeTintedMaterial(const MaterialVertexData& bodiceMaterial, RGBAb tint)
	{
		if (bodiceMaterial.txColourId != TextureSliceId(-1))
		{
			MaterialVertexData mat = bodiceMaterial;
			mat.colour = RGBAb(tint.red, tint.green, tint.blue, 48);
			return mat;
		}
		return MaterialVertexData::Untextured(RGBAb(tint.red, tint.green, tint.blue, 255), bodiceMaterial.gloss);
	}

	MaterialVertexData ShirtBodyMaterial(const MaterialVertexData& baseMaterial, const ShirtSettings& settings)
	{
		return settings.useCustomBodyColour ? MakeTintedMaterial(baseMaterial, settings.customBodyColour) : MakeSleeveMaterial(baseMaterial, settings.bodyColour);
	}

	// The cuffs' material: the sleeves' for Match, else the preset colour, as the sleeves take theirs
		MaterialVertexData ShirtSleeveMaterial(const MaterialVertexData& bodyMaterial, const ShirtSettings& settings)
	{
		return settings.useCustomSleeveColour ? MakeTintedMaterial(bodyMaterial, settings.customSleeveColour) : MakeSleeveMaterial(bodyMaterial, settings.sleeveColour);
	}

MaterialVertexData ShirtCuffMaterial(const MaterialVertexData& bodyMaterial, const ShirtSettings& settings)
	{
		MaterialVertexData sleeveMaterial = settings.useCustomSleeveColour ? MakeTintedMaterial(bodyMaterial, settings.customSleeveColour) : MakeSleeveMaterial(bodyMaterial, settings.sleeveColour);
		if (settings.useCustomCuffColour) return MakeTintedMaterial(bodyMaterial, settings.customCuffColour);
		return settings.cuffColour == EShirtSleeveColour::MatchBodice ? sleeveMaterial : MakeSleeveMaterial(bodyMaterial, settings.cuffColour);
	}

	cstr ActiveClothWeaveShader(Platform& platform, EShirtWeave weave)
	{
		if (ShirtWeave::IsShaderAvailable(platform, weave)) return ShirtWeave::PixelShaderPath(weave);
		return ShirtWeave::PixelShaderPath(EShirtWeave::Plain);
	}

	struct ClothDrawing
	{
		cstr meshName = "";
		cstr wireName = "";
		std::vector<int32> corners;      // Particles, three a triangle, the front faces' corners then the back faces'
		std::vector<Vec2> uvs;           // Of the corners
		std::vector<Vec3> positions;     // Of the corners, as drawn
		std::vector<Vec3> normals;
		std::vector<int32> edges;        // Pairs of particles, each edge of the triangles once
		std::vector<Vec3> wirePositions; // Twelve a edge: the front ribbon's two triangles, then the back's
		std::vector<Vec3> wireNormals;
		ID_SYS_MESH meshId;
		ID_SYS_MESH wireId;
		bool hasMesh = false;
		bool hasWire = false;
		ROID solidId;
		ROID wireBodyId;

		// Layering with the trousers, as offsets of the particles from where the physics puts them, so the physics itself is unchanged
		std::vector<Vec3> layerOffsets;
		std::vector<uint8> hiddenEdges;     // Tucked: 1 for each edge below the cutoff
		bool clipTucked = false;            // Tucked with the trousers on: the drawn shirt is clipped below the cutoff, and the mesh carries spare triangles
		bool builtClipTucked = false;
		float tuckCutoff = 0;
		std::vector<float> clipHeights;     // Of the particles, along the body up, when the layering was worked out

		Vec3 LayeredPosition(const Maths::Physics::PhysicsParticle* p, int32 c) const
		{
			Vec3 q = p[c].position;
			return (size_t)c < layerOffsets.size() ? q + layerOffsets[(size_t)c] : q;
		}

		// The front of a triangle (a, b, c) of the physics, whose normal is Cross(b - a, c - a), is (a, c, b) in Rococo's winding, its back (a, b, c). uvOf gives the UV of each of its corners
		template<class UV_OF> void Prepare(const IClothPhysics& physics, UV_OF uvOf)
		{
			int32 nTriangles = physics.TriangleCount();
			auto* triangles = physics.Triangles();
			corners.resize(6 * (size_t)nTriangles);
			uvs.resize(6 * (size_t)nTriangles);
			std::unordered_set<uint64> seen;
			edges.clear();
			for (int32 t = 0; t < nTriangles; t++)
			{
				auto& tri = triangles[t];
				const int32 front[3] = { tri.a, tri.c, tri.b };
				const int32 frontCorner[3] = { 0, 2, 1 };
				const int32 back[3] = { tri.a, tri.b, tri.c };
				for (int32 k = 0; k < 3; k++)
				{
					corners[3 * t + k] = front[k];
					uvs[3 * t + k] = uvOf(t, frontCorner[k]);
					corners[3 * (nTriangles + t) + k] = back[k];
					uvs[3 * (nTriangles + t) + k] = uvOf(t, k);
				}

				for (int32 k = 0; k < 3; k++)
				{
					int32 u = back[k];
					int32 v = back[(k + 1) % 3];
					uint64 key = u < v ? (((uint64)(uint32)u << 32) | (uint32)v) : (((uint64)(uint32)v << 32) | (uint32)u);
					if (seen.insert(key).second)
					{
						edges.push_back(u);
						edges.push_back(v);
					}
				}
			}
			positions.resize(corners.size());
			normals.resize(corners.size());
			size_t nEdges = edges.size() / 2;
			wirePositions.resize(12 * nEdges);
			wireNormals.resize(12 * nEdges);
		}

		// Tucked: the shirt is clipped at the cutoff, by the heights the particles had when the layering was worked out, so the cut is a fixed line.
		// tri is the physics triangle, face 0 front, 1 back. Writes the clipped triangles into the triangle's slot and its spare
		void WriteClippedTriangle(const IClothPhysics& physics, size_t t, int32 face, size_t nTriangles)
		{
			size_t base = (face == 0 ? 0 : 3 * nTriangles) + 3 * t;
			size_t spare = 6 * nTriangles + (face == 0 ? 0 : 3 * nTriangles) + 3 * t;
			int32 c[3] = { corners[base], corners[base + 1], corners[base + 2] };
			Vec3 p[3];
			Vec3 nn[3];
			float h[3] = { 0, 0, 0 };
			for (int32 k = 0; k < 3; k++)
			{
				nn[k] = normals[base + k];
				p[k] = LayeredPosition(physics.Particles(), c[k]) + nn[k] * FACE_OFFSET;
				h[k] = (size_t)c[k] < clipHeights.size() ? clipHeights[(size_t)c[k]] : tuckCutoff;
			}
			Vec3 outP[6];
			Vec3 outN[6];
			int32 made = 0;
			int32 above = 0;
			for (int32 k = 0; k < 3; k++) if (h[k] >= tuckCutoff) above++;
			if (above == 3)
			{
				for (int32 k = 0; k < 3; k++) { outP[k] = p[k]; outN[k] = nn[k]; }
				made = 1;
			}
			else if (above > 0)
			{
				Vec3 polyP[4];
				Vec3 polyN[4];
				int32 nPoly = 0;
				for (int32 i = 0; i < 3; i++)
				{
					int32 j = (i + 1) % 3;
					bool inI = h[i] >= tuckCutoff;
					bool inJ = h[j] >= tuckCutoff;
					if (inI) { polyP[nPoly] = p[i]; polyN[nPoly] = nn[i]; nPoly++; }
					if (inI != inJ)
					{
						float f = (tuckCutoff - h[i]) / (h[j] - h[i]);
						polyP[nPoly] = p[i] + (p[j] - p[i]) * f;
						polyN[nPoly] = nn[i] + (nn[j] - nn[i]) * f;
						nPoly++;
					}
				}
				if (nPoly >= 3)
				{
					for (int32 k = 0; k < 3; k++) { outP[k] = polyP[k]; outN[k] = polyN[k]; }
					made = 1;
					if (nPoly == 4)
					{
						outP[3] = polyP[0]; outP[4] = polyP[2]; outP[5] = polyP[3];
						outN[3] = polyN[0]; outN[4] = polyN[2]; outN[5] = polyN[3];
						made = 2;
					}
				}
			}
			for (int32 part = 0; part < 2; part++)
			{
				size_t at = part == 0 ? base : spare;
				for (int32 k = 0; k < 3; k++)
				{
					bool has = part < made;
					positions[at + k] = has ? outP[3 * part + k] : Vec3{ 0, 0, 0 };
					normals[at + k] = has ? outN[3 * part + k] : nn[k];
				}
			}
		}

		// Tucked: the UVs of each triangle and its spare, clipped at the cutoff as WriteClippedTriangle clips their positions
		void ClipUVs(size_t nTriangles)
		{
			for (int32 face = 0; face < 2; face++)
			{
				for (size_t t = 0; t < nTriangles; t++)
				{
					size_t base = (face == 0 ? 0 : 3 * nTriangles) + 3 * t;
					size_t spare = 6 * nTriangles + base;
					Vec2 uv[3] = { uvs[base], uvs[base + 1], uvs[base + 2] };
					float h[3] = { 0, 0, 0 };
					for (int32 k = 0; k < 3; k++)
					{
						int32 c = corners[base + k];
						h[k] = (size_t)c < clipHeights.size() ? clipHeights[(size_t)c] : tuckCutoff;
					}
					Vec2 poly[4] = { uv[0], uv[1], uv[2], uv[2] };
					int32 nPoly = 0;
					int32 above = 0;
					for (int32 k = 0; k < 3; k++) if (h[k] >= tuckCutoff) above++;
					if (above == 1 || above == 2)
					{
						for (int32 i = 0; i < 3; i++)
						{
							int32 j = (i + 1) % 3;
							bool inI = h[i] >= tuckCutoff;
							bool inJ = h[j] >= tuckCutoff;
							if (inI) poly[nPoly++] = uv[i];
							if (inI != inJ)
							{
								float f = (tuckCutoff - h[i]) / (h[j] - h[i]);
								poly[nPoly++] = uv[i] + (uv[j] - uv[i]) * f;
							}
						}
					}
					else
					{
						nPoly = 3;
					}
					for (int32 k = 0; k < 3; k++) uvs[base + k] = poly[k];
					uvs[spare + 0] = poly[0];
					uvs[spare + 1] = nPoly == 4 ? poly[2] : poly[1];
					uvs[spare + 2] = nPoly == 4 ? poly[3] : poly[2];
				}
			}
		}

		void WriteSolid(const IClothPhysics& physics)
		{
			auto* p = physics.Particles();
			auto* n = physics.Normals();
			size_t half = corners.size() / 2;
			size_t nTriangles = half / 3;
			if (clipTucked && positions.size() == 2 * corners.size())
			{
				for (size_t t = 0; t < nTriangles; t++)
				{
					WriteClippedTriangle(physics, t, 0, nTriangles);
					WriteClippedTriangle(physics, t, 1, nTriangles);
				}
				return;
			}
			for (size_t i = 0; i < corners.size(); i++)
			{
				int32 c = corners[i];
				bool isFront = i < half;
				Vec3 normal = isFront ? n[c] : -n[c];
				positions[i] = LayeredPosition(p, c) + normal * FACE_OFFSET;
				normals[i] = normal;
			}
		}

		// A ribbon along each edge, in the plane of the cloth there, its front lifted along the mean normal and its back below. Rococo winds a triangle so Cross(b - a, c - a) is against its normal
		void WriteWire(const IClothPhysics& physics)
		{
			auto* p = physics.Particles();
			auto* n = physics.Normals();
			size_t nEdges = edges.size() / 2;
			for (size_t e = 0; e < nEdges; e++)
			{
				int32 u = edges[2 * e];
				int32 v = edges[2 * e + 1];
				Vec3 pu = LayeredPosition(p, u);
				Vec3 pv = LayeredPosition(p, v);
				if (e < hiddenEdges.size() && hiddenEdges[e]) pu = pv = Vec3{ 0, 0, 0 };
				else if (clipTucked && (size_t)u < clipHeights.size() && (size_t)v < clipHeights.size())
				{
					// Tucked: an edge crossing the cutoff ends on it
					float hu = clipHeights[(size_t)u], hv = clipHeights[(size_t)v];
					if (hu < tuckCutoff && hv > hu) pu = pu + (pv - pu) * ((tuckCutoff - hu) / (hv - hu));
					else if (hv < tuckCutoff && hu > hv) pv = pv + (pu - pv) * ((tuckCutoff - hv) / (hu - hv));
				}
				Vec3 normal = NormalizeOr(n[u] + n[v], Vec3{ 0, 0, 1 });
				Vec3 side = NormalizeOr(Cross(pv - pu, normal), Vec3{ 0, 0, 1 }) * WIRE_HALF_WIDTH;

				Vec3* out = &wirePositions[12 * e];
				Vec3* outNormals = &wireNormals[12 * e];
				for (int32 face = 0; face < 2; face++)
				{
					Vec3 lift = normal * (face == 0 ? WIRE_OFFSET : -WIRE_OFFSET);
					Vec3 a = pu - side + lift;
					Vec3 b = pu + side + lift;
					Vec3 c = pv + side + lift;
					Vec3 d = pv - side + lift;
					Vec3 facing = face == 0 ? normal : -normal;
					const Vec3 front[6] = { a, c, b, a, d, c };
					const Vec3 back[6] = { a, b, c, a, c, d };
					for (int32 k = 0; k < 6; k++)
					{
						out[6 * face + k] = face == 0 ? front[k] : back[k];
						outNormals[6 * face + k] = facing;
					}
				}
			}
		}

		// Tucked: an edge with both ends below the cutoff is not drawn in the wireframe
		void ComputeHiddenEdges()
		{
			hiddenEdges.clear();
			if (!clipTucked) return;
			hiddenEdges.assign(edges.size() / 2, 0);
			for (size_t e = 0; e < hiddenEdges.size(); e++)
			{
				size_t u = (size_t)edges[2 * e], v = (size_t)edges[2 * e + 1];
				bool belowU = u < clipHeights.size() && clipHeights[u] < tuckCutoff;
				bool belowV = v < clipHeights.size() && clipHeights[v] < tuckCutoff;
				hiddenEdges[e] = belowU && belowV ? 1 : 0;
			}
		}

		// sleeveTriangles, if given, marks the triangles of the sleeves (one a physics triangle), which are drawn with sleeveMaterial
		// sleeveTriangles, if given, marks each physics triangle: 1 a sleeve, 2 a cuff band, 3 a cuff's turned-in lip (darkened), drawn with sleeveMaterial or cuffMaterial
		void Build(Platform& platform, const IClothPhysics& physics, const MaterialVertexData& material, const std::vector<uint8>* sleeveTriangles = nullptr, const MaterialVertexData& sleeveMaterial = MaterialVertexData(), const MaterialVertexData& cuffMaterial = MaterialVertexData())
		{
			WriteSolid(physics);
			WriteWire(physics);
			auto& mb = platform.graphics.meshes;
			size_t nTriangles = corners.size() / 6;
			builtClipTucked = clipTucked;
			if (clipTucked)
			{
				positions.resize(2 * corners.size());
				normals.resize(2 * corners.size());
				// The spares take the UVs of the triangles they belong to
				uvs.resize(2 * corners.size());
				ClipUVs(nTriangles);
				WriteSolid(physics);
			}

			mb.Begin(to_fstring(meshName));
			for (size_t i = 0; i + 2 < positions.size(); i += 3)
			{
				size_t t = nTriangles > 0 ? (i / 3) % nTriangles : 0;
				int32 mark = sleeveTriangles && t < sleeveTriangles->size() ? (*sleeveTriangles)[t] : 0;
				MaterialVertexData lipMaterial = cuffMaterial;
				lipMaterial.colour = RGBAb((uint8)(cuffMaterial.colour.red * 0.45f), (uint8)(cuffMaterial.colour.green * 0.45f), (uint8)(cuffMaterial.colour.blue * 0.45f), cuffMaterial.colour.alpha);
				MaterialVertexData collarCreaseMaterial = material;
				collarCreaseMaterial.colour = RGBAb((uint8)(material.colour.red * 0.65f), (uint8)(material.colour.green * 0.65f), (uint8)(material.colour.blue * 0.65f), material.colour.alpha);
				ObjectVertex v[3];
				for (int32 k = 0; k < 3; k++)
				{
					v[k].position = positions[i + k];
					v[k].normal = normals[i + k];
					v[k].uv = uvs[i + k];
					v[k].material = mark == 5 ? collarCreaseMaterial : mark == 3 ? lipMaterial : mark == 2 ? cuffMaterial : mark == 1 ? sleeveMaterial : material;
				}
				mb.AddTriangle(v[0], v[1], v[2]);
			}
			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(meshName), true);
			AABB bounds;
			hasMesh = mb.TryGetByName(meshName, meshId, bounds);

			auto wireMaterial = MaterialVertexData::Untextured(WIRE_COLOUR, 0.0f);
			mb.Begin(to_fstring(wireName));
			for (size_t i = 0; i + 2 < wirePositions.size(); i += 3)
			{
				ObjectVertex v[3];
				for (int32 k = 0; k < 3; k++)
				{
					v[k].position = wirePositions[i + k];
					v[k].normal = wireNormals[i + k];
					v[k].uv = Vec2{ 0, 0 };
					v[k].material = wireMaterial;
				}
				mb.AddTriangle(v[0], v[1], v[2]);
			}
			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(wireName), false);
			hasWire = mb.TryGetByName(wireName, wireId, bounds);
		}

		// Only the mesh that shows is rewritten
		void Update(Platform& platform, const IClothPhysics& physics, bool isWireframe)
		{
			auto& meshes = platform.graphics.renderer.Meshes();
			if (isWireframe)
			{
				if (!hasWire) return;
				WriteWire(physics);
				meshes.UpdateDynamicPositionsAndNormals(wireId, wirePositions.data(), wireNormals.data(), (uint32)wirePositions.size());
			}
			else
			{
				if (!hasMesh) return;
				WriteSolid(physics);
				meshes.UpdateDynamicPositionsAndNormals(meshId, positions.data(), normals.data(), (uint32)positions.size());
			}
		}

		int32 DrawnTriangles(bool isWireframe) const
		{
			return isWireframe ? (int32)(wirePositions.size() / 3) : (int32)(corners.size() / 3);
		}
	};

	class ClothStage final : public IClothStage
	{
		Platform& platform;
		StageLighting lighting;
		DollSettings doll;
		Degrees fov{ 45.0f };
		bool isActive = false;

		ROID floorId;
		ROID gallowsId;

		// The material of the cloths, loaded into the material array once
		bool isMaterialTried = false;
		bool isTextured = false;
		MaterialVertexData clothMaterial = MaterialVertexData::Untextured(CANVAS_COLOUR, 0.05f);
		float clothGloss = 0.05f;   // The gloss of the hanging cloth, chosen in the Clothing panel or by (Clothing (ClothGloss ...))
		MaterialVertexData shirtMaterial = MaterialVertexData::Untextured(SHIRT_FLAT_COLOUR, 0.05f);
		bool isShirtWoven = false;                  // The shirt is drawn with the weave shader, dyed with its vertex colours
		ShirtSettings shirtSettings;             // The tailored shirt's fit and sleeve colour
		bool showTrousers = false;
		AutoFree<ISkinnedTrousers> trousers = CreateSkinnedTrousers();
		bool showSoles = false;
		AutoFree<IShoeSoles> soles = CreateShoeSoles();
		SolesSettings solesSettings;
		SoleLiftState soleLift;
		TrousersSettings trousersSettings;
		int32 trouserSkinLinkDebug = 0; // ESkinLinkDebug of the trousers' skin link debug draw
		std::vector<uint8> shirtSleeveTriangles;    // 1 for each shirt triangle of a sleeve, in the physics' triangle order
		HString materialText;

		// The physics, rococo.tailor's
		AutoFree<IClothPhysicsSupervisor> flag;
		AutoFree<IClothPhysicsSupervisor> shirt;
		AutoFree<ITailorSupervisor> tailor;
		ClothDrawing flagDrawing;
		ClothDrawing shirtDrawing;
		ParticleCapsule capsules[3];
		int32 capsuleCount = 0;
		GustingWind wind;
		bool isWindOn = true;
		bool isShirtWindOn = false;
		float bendStiffness = 0.35f;
		float damping = 0.3f;
		int32 substepsThisFrame = 0;
		float simulationMs = 0;
		float meshMs = 0;
		float shirtSimulationMs = 0;
		float shirtMeshMs = 0;
		bool isWireframe = false;

		// The doll and her shirt
		bool isDollShown = false;
		bool isShirtOn = false;
		bool hasDoll = false;
		bool hasShirt = false;
		ROID dollBodyId;
		ROID dollAppendageIds[MAX_DOLL_APPENDAGES];
		int32 dollAppendageCount = 0;
		DollTailoring dollBody;
		TailorMeasurements measurements;
		bool hasMeasurements = false;
		ParticleCapsule garmentColliders[MAX_GARMENT_COLLIDERS];
		std::vector<Vec3> bodyColliderVertices;                           // Her body mesh in the world, as she stands, for the shirt to keep off
		std::vector<Maths::Triangulation::IndexTriangle> bodyColliderTriangles;
		int32 bodyColliderLod = -1;
		int32 garmentColliderCount = 0;
		HString dollText;
		HString shirtText;

		// The skin link debug draw of her shirt: the regions of her body triangles and of the shirt's particles, and the links of the last draw
		int32 skinLinkDebug = 0; // ESkinLinkDebug: 0 off, 1 all links, 2 seams and suspect links
		std::vector<uint32> bodyTriangleRegions;
		std::vector<uint32> shirtParticleRegions;
		std::vector<Tailor::SkinTransferDebugLink> debugLinks;
		std::vector<Vec3> shirtParticlePositions;
		Components::ROID linkDebugId;
		bool isLinkDebugInScene = false;
		bool isDiagOverlay = false;
		Components::ROID diagOverlayId;
		bool isDiagOverlayInScene = false;
		std::vector<Tailor::ShirtSeamEdge> shirtSeamEdges;
		std::vector<uint8> shirtPinnedFlags;
		std::vector<int32> shirtTrianglePanels;
		std::vector<Vec3> shirtPrevPositions;

		// The free camera: where it is, and where it looks, as the yaw of its view anticlockwise from the world's x axis seen from above and the pitch of its view up from level.
		// Nothing it does turns it towards a target. cameraTarget is only where the lights are aimed, the middle of the scene
		Degrees viewYaw{ 0.0f };
		Degrees viewPitch{ 0.0f };
		Vec3 cameraEye{ 0, 0, 0 };
		Vec3 cameraTarget = CAMERA_TARGET;
		bool isViewPlaced = false; // The free camera starts where the old orbit view was, once
	public:
		ClothStage(Platform& _platform) : platform(_platform)
		{
			wind.speed = 3.0f;
			wind.yaw = (0_degrees).ToRadians();
			wind.gustiness = 0.5f;
			flag = CreateClothPhysics();
			shirt = CreateClothPhysics();
			tailor = CreateTailor();
			flagDrawing.meshName = CLOTH_MESH;
			flagDrawing.wireName = CLOTH_WIRE_MESH;
			shirtDrawing.meshName = SHIRT_MESH;
			shirtDrawing.wireName = SHIRT_WIRE_MESH;
			ApplySettings();
		}

		void Free() override
		{
			delete this;
		}

		void Build(const AnimatrixConfig& config) override
		{
			lighting = config.lighting;
			fov = config.stage.cameraFov;
			doll = config.doll;
			if (isActive) SetLights();
		}

		// ---- Entities ----

		ROID CreateBody(cstr meshName)
		{
			ROID id = platform.world.ECS.NewROID();
			auto body = API::ForIBodyComponent::Add(id);
			body->SetModelMatrix(Matrix4x4::Identity());
			body->SetScale(Vec3{ 1, 1, 1 });
			body->SetMeshByName(to_fstring(meshName));
			return id;
		}

		void Deprecate(ROID& id)
		{
			if (id && platform.world.ECS.IsActive(id))
			{
				platform.world.ECS.Deprecate(id);
			}
			id = ROID();
		}

		void DestroyDoll()
		{
			Deprecate(dollBodyId);
			for (int32 i = 0; i < dollAppendageCount; i++) Deprecate(dollAppendageIds[i]);
			dollAppendageCount = 0;
			hasDoll = false;
			bodyColliderVertices.clear();
			bodyColliderTriangles.clear();
			bodyColliderLod = -1;
		}

		void DestroyEntities()
		{
			Deprecate(floorId);
			Deprecate(gallowsId);
			Deprecate(flagDrawing.solidId);
			Deprecate(flagDrawing.wireBodyId);
			Deprecate(shirtDrawing.solidId);
			Deprecate(shirtDrawing.wireBodyId);
			SkinLinks::DestroyMesh(platform, linkDebugId);
			isLinkDebugInScene = false;
			ShirtDiag::DestroyOverlayMesh(platform, diagOverlayId);
			isDiagOverlayInScene = false;
			trousers->Destroy(platform);
			soles->Destroy(platform);
			soleLift = SoleLiftState();
			DestroyDoll();
			hasShirt = false;
		}

		// ---- The material ----

		// The wool of the HV materials, from the cooked assets. Without -assets:, or if the file is not there, the cloth is a flat canvas colour
		// The shirt material with the gloss chosen in the Clothing panel
		MaterialVertexData GlossedShirtMaterial() const
		{
			MaterialVertexData m = shirtMaterial;
			m.gloss = clamp(shirtSettings.gloss, 0.0f, 1.0f);
			return m;
		}

		void EnsureMaterial()
		{
			if (isMaterialTried) return;
			isMaterialTried = true;
			try
			{
				auto& materials = platform.graphics.renderer.Materials();
				MaterialId id = materials.GetMaterialId(CLOTH_MATERIAL_NAME);
				if (!materials.IsDefined(id))
				{
					materials.LoadMaterialTextureFile(CLOTH_MATERIAL_FILE);
					materials.CommitMaterials();
					id = materials.GetMaterialId(CLOTH_MATERIAL_NAME);
				}

				if (materials.IsDefined(id))
				{
					clothMaterial.colour = RGBAb(255, 255, 255, 255); // Alpha 255: all texture
					clothMaterial.txColourId = materials.GetMaterialColourTextureIndex(id);
					clothMaterial.txNormalId = materials.GetMaterialNormalTextureIndex(id);
					clothMaterial.gloss = 0.05f;
					shirtMaterial = clothMaterial;
					isTextured = true;
					materialText = CLOTH_MATERIAL_FILE;
				}
				else
				{
					materialText = "flat: fabric.wool is not in the material file";
				}
			}
			catch (IException& ex)
			{
				char text[256];
				SafeFormat(text, "flat: %s. Start with -assets:<assets-cooked>", ex.Message());
				materialText = text;
			}

			// The shirt is drawn with the procedural weave shader, dyed with its vertex colours, rather than with the fabric.wool texture. The flag keeps the texture
			if (IsWeaveShaderAvailable(platform))
			{
				shirtMaterial = MaterialVertexData::Untextured(SHIRT_WOOL_COLOUR, 0.05f);
				isShirtWoven = true;
			}
		}

		// ---- Meshes ----

		void EmitRod(IRodTesselator& rod, IMeshBuilder& mb, cr_m4x4 frame)
		{
			rod.TransformVertices(frame);
			VertexTriangle t;
			while (rod.PopNextTriangle(t))
			{
				mb.AddTriangleEx(t);
			}
		}

		void SetRodMaterial(IRodTesselator& rod, RGBAb colour, float gloss)
		{
			auto material = MaterialVertexData::Untextured(colour, gloss);
			rod.SetMaterialBottom(material);
			rod.SetMaterialMiddle(material);
			rod.SetMaterialTop(material);
		}

		void AddTube(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 a, cr_vec3 b, float radius, RGBAb colour, int32 sides)
		{
			Matrix4x4 frame = Matrix4x4::Identity();
			float length = 0;
			if (!Maths::TryGetFrameAlong(a, b, 0.0005f, frame, length)) return;
			rod.Clear();
			rod.UseSmoothNormals();
			rod.SetTubeCaps(true, true);
			SetRodMaterial(rod, colour, 0.15f);
			rod.SetOrigin(Vec3{ 0, 0, 0 });
			rod.AddTube(Metres{ length }, Metres{ radius }, Metres{ radius }, sides);
			EmitRod(rod, mb, frame);
		}

		void AddBall(IRodTesselator& rod, IMeshBuilder& mb, cr_vec3 centre, float radius, RGBAb colour)
		{
			rod.Clear();
			rod.UseSmoothNormals();
			SetRodMaterial(rod, colour, 0.15f);
			rod.SetOrigin(Vec3{ 0, 0, -radius });
			rod.AddSphere(Metres{ radius }, 8, 10);
			EmitRod(rod, mb, Matrix4x4::Translate(centre));
		}

		void BuildFloorMesh()
		{
			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(FLOOR_MESH));
			int32 tiles = 8;
			float tile = FLOOR_SIZE / (float)tiles;
			float x0 = -0.5f * FLOOR_SIZE;
			for (int32 j = 0; j < tiles; j++)
			{
				for (int32 i = 0; i < tiles; i++)
				{
					float x = x0 + i * tile;
					float y = x0 + j * tile;
					AddFloorQuad(mb, x, y, x + tile, y + tile, ((i + j) & 1) ? FLOOR_DARK : FLOOR_LIGHT);
				}
			}
			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(FLOOR_MESH), false);
		}

		// The pole on a cross of feet, the beam from near its top along +y, a brace between them and a knob on the end of the beam. Their capsules are what the cloth collides with
		void BuildGallowsMesh()
		{
			auto& mb = platform.graphics.meshes;
			auto& rod = platform.tesselators.rod;
			mb.Begin(to_fstring(GALLOWS_MESH));

			Vec3 foot{ 0, POLE_Y, 0 };
			Vec3 top{ 0, POLE_Y, POLE_HEIGHT };
			AddTube(rod, mb, foot, top, POLE_RADIUS, WOOD_COLOUR, 16);
			AddTube(rod, mb, foot + Vec3{ -FOOT_LENGTH, 0, FOOT_RADIUS }, foot + Vec3{ FOOT_LENGTH, 0, FOOT_RADIUS }, FOOT_RADIUS, DARK_WOOD_COLOUR, 12);
			AddTube(rod, mb, foot + Vec3{ 0, -FOOT_LENGTH, FOOT_RADIUS }, foot + Vec3{ 0, FOOT_LENGTH, FOOT_RADIUS }, FOOT_RADIUS, DARK_WOOD_COLOUR, 12);

			Vec3 beamStart{ 0, POLE_Y - POLE_RADIUS, BEAM_Z };
			Vec3 beamEnd{ 0, BEAM_END_Y, BEAM_Z };
			AddTube(rod, mb, beamStart, beamEnd, BEAM_RADIUS, WOOD_COLOUR, 20);
			AddBall(rod, mb, beamEnd, BEAM_RADIUS * 1.25f, DARK_WOOD_COLOUR);

			Vec3 braceLow{ 0, POLE_Y, BEAM_Z - 0.45f };
			Vec3 braceHigh{ 0, POLE_Y + 0.45f, BEAM_Z };
			AddTube(rod, mb, braceLow, braceHigh, BRACE_RADIUS, DARK_WOOD_COLOUR, 12);

			rod.Clear();
			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(GALLOWS_MESH), true);

			capsuleCount = 0;
			capsules[capsuleCount++] = ParticleCapsule{ foot, top, POLE_RADIUS };
			capsules[capsuleCount++] = ParticleCapsule{ beamStart, beamEnd, BEAM_RADIUS };
			capsules[capsuleCount++] = ParticleCapsule{ braceLow, braceHigh, BRACE_RADIUS };
		}

		// ---- The physics ----

		void ApplySettings()
		{
			ClothPhysicsSettings s;
			s.particleRadius = PARTICLE_RADIUS;
			s.bendStiffness = bendStiffness;
			s.damping = damping;
			flag->SetSettings(s);

			ClothPhysicsSettings t = s;
			t.particleRadius = SHIRT_PARTICLE_RADIUS;
			t.arealDensity = 0.15f; // A cotton jersey
			shirt->SetSettings(t);

			flag->SetWind(wind, isWindOn);
			shirt->SetWind(wind, isWindOn && isShirtWindOn);
		}

		// Lays the cloth over the beam and down its +x side, at rest: the anchored row a little over to -x on the top of the beam, round the beam to its +x side, then straight down
		void HangCloth()
		{
			std::vector<Vec3> positions(PARTICLES);
			std::vector<char> pinned(PARTICLES, 0);
			float spacing = CLOTH_SIZE / (float)(COLUMNS - 1);
			float reach = BEAM_RADIUS + PARTICLE_RADIUS;
			Radians anchor = Degrees{ ANCHOR_DEGREES }.ToRadians();
			float arc = anchor.radians * reach;

			for (int32 row = 0; row < ROWS; row++)
			{
				float s = row * spacing;
				Vec3 at{ 0, 0, 0 };
				if (s <= arc)
				{
					float angle = anchor.radians - s / reach;
					at = Vec3{ reach * cosf(angle), 0, BEAM_Z + reach * sinf(angle) };
				}
				else
				{
					at = Vec3{ reach, 0, BEAM_Z - (s - arc) };
				}

				for (int32 column = 0; column < COLUMNS; column++)
				{
					positions[row * COLUMNS + column] = Vec3{ at.x, CLOTH_Y0 + column * spacing, at.z };
					pinned[row * COLUMNS + column] = row == 0 ? 1 : 0; // The anchored edge
				}
			}

			flag->LoadGrid(positions.data(), reinterpret_cast<const bool*>(pinned.data()), COLUMNS, ROWS);
			flag->SetColliders(capsules, capsuleCount);
		}

		void BuildFlagMesh()
		{
			flagDrawing.Prepare(*flag, [this](int32 t, int32 corner)
			{
				auto& tri = flag->Triangles()[t];
				int32 index = corner == 0 ? tri.a : corner == 1 ? tri.b : tri.c;
				int32 column = index % COLUMNS;
				int32 row = index / COLUMNS;
				return Vec2{ column / (float)(COLUMNS - 1), row / (float)(ROWS - 1) };
			});
			flag->UpdateNormals();
			MaterialVertexData flagMaterial = clothMaterial;
			flagMaterial.gloss = clamp(clothGloss, 0.0f, 1.0f);
			flagDrawing.Build(platform, *flag, flagMaterial);
		}

		// ---- The doll ----

		// Her bodies in her bind pose, and her body capsules in the world, from the (BodyCapsule ...) of the doll file. The bones are the file's: the C++ knows none
		void CreateDoll()
		{
			DestroyDoll();
			hasMeasurements = false;
			if (doll.path.length() == 0)
			{
				dollText = "no doll in the config";
				return;
			}

			auto& dolls = platform.world.dollHouse;
			try
			{
				IdDollModel modelId = dolls.LoadDoll(to_fstring(doll.path));
				Matrix4x4 model = Maths::GetHeadingMatrix(doll.modelForward, Degrees{ 0 }, DOLL_POSITION);

				HString meshName;
				{
					HStringPopulator populator(meshName);
					dolls.AppendDollSkinnedMeshName(populator, modelId, to_fstring(doll.body), 0);
				}
				dollBodyId = CreateBody(meshName);
				auto bodyComponent = API::ForIBodyComponent::Get(dollBodyId);
				if (bodyComponent) bodyComponent->SetModelMatrix(model);
				dolls.BindSkinnedBody(dollBodyId, modelId, to_fstring(doll.body));

				auto skeleton = API::ForISkeletonComponent::Get(dollBodyId);
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!subModel || !pose) Throw(0, "The body %s has no skeleton", doll.body.c_str());
				skeleton->MarkPaletteStale();

				for (int32 i = 0; i < doll.appendageCount && i < MAX_DOLL_APPENDAGES; i++)
				{
					auto subModelName = to_fstring(doll.appendages[i]);
					meshName = "";
					{
						HStringPopulator populator(meshName);
						dolls.AppendDollSkinnedMeshName(populator, modelId, subModelName, 0);
					}
					ROID id = CreateBody(meshName);
					auto appendage = API::ForIBodyComponent::Get(id);
					if (appendage) appendage->SetModelMatrix(model);
					dolls.BindSkinnedBody(id, modelId, subModelName);
					auto appendageSkeleton = API::ForISkeletonComponent::Get(id);
					if (appendageSkeleton) appendageSkeleton->MarkPaletteStale();
					dollAppendageIds[dollAppendageCount++] = id;
				}

				hasDoll = true;

				// Her capsules, from the bones of her bind pose
				auto bones = subModel->GetBoneArray();
				auto& rig = doll.weaponRig;
				dollBody.capsules.clear();
				for (int32 i = 0; i < rig.capsuleCount && i < MAX_BODY_CAPSULES; i++)
				{
					auto& c = rig.capsules[i];
					int32 from = FindBone(bones, c.from.c_str());
					int32 to = FindBone(bones, c.to.c_str());
					if (from < 0 || to < 0) Throw(0, "(BodyCapsule (Name %s) ...): her skeleton has no bone %s", c.name.c_str(), from < 0 ? c.from.c_str() : c.to.c_str());

					Vec3 fromOffset{ 0, 0, 0 };
					Vec3 toOffset{ 0, 0, 0 };
					TransformDirection(model, c.fromOffset, fromOffset);
					TransformDirection(model, c.toOffset, toOffset);

					TailorCapsule capsule;
					capsule.a = (model * pose->GetBindWorld(from)).GetPosition() + fromOffset;
					capsule.b = (model * pose->GetBindWorld(to)).GetPosition() + toOffset;
					capsule.radius = c.radius;
					capsule.part = ToTailorPart(c.part);
					dollBody.capsules.push_back(capsule);
				}

				Vec3 forward{ 1, 0, 0 };
				TransformDirection(model, doll.modelForward, forward);
				dollBody.forward = NormalizeOr(forward, Vec3{ 1, 0, 0 });
				dollBody.up = Vec3{ 0, 0, 1 };

				MakeBodyColliderMesh(*subModel, model);

				hasMeasurements = tailor->TryMeasure(dollBody, measurements);
				bodyTriangleRegions.assign(bodyColliderTriangles.size(), Tailor::BodyRegionMask::Any);
				if (hasMeasurements && !bodyColliderTriangles.empty())
				{
					Tailor::ClassifyBodyTrianglesByRegion(dollBody, measurements, bodyColliderVertices.data(), (int32)bodyColliderVertices.size(), bodyColliderTriangles.data(), (int32)bodyColliderTriangles.size(), bodyTriangleRegions.data());
				}
				garmentColliderCount = hasMeasurements ? tailor->GetGarmentColliders(dollBody, measurements, garmentColliders, MAX_GARMENT_COLLIDERS) : 0;

				char text[256];
				SafeFormat(text, "%s, %d body capsules%s", doll.path.c_str(), (int32)dollBody.capsules.size(), hasMeasurements ? "" : " (no Torso capsule: no shirt)");
				dollText = text;
			}
			catch (IException& ex)
			{
				char text[512];
				SafeFormat(text, "doll: %s", ex.Message());
				dollText = text;
				DestroyDoll();
			}
		}

		// Adds the triangles of one sub model of her doll to the shirt's collider: the most detailed LOD of it with no more than MAX_COLLIDER_TRIANGLES triangles, or the least
		// detailed if none is that small, in the world as she stands in her bind pose, through her model matrix. Returns the LOD taken, or -1 if the sub model has none
		int32 AppendColliderMesh(const Geometry::ISubModel& subModel, const Matrix4x4& model)
		{
			int32 lodCount = subModel.GetLODCount();
			if (lodCount <= 0) return -1;

			auto triangleCount = [](const Geometry::ILod& lod)
			{
				size_t total = 0;
				for (int32 i = 0; i < lod.GetSectionCount(); i++) total += lod.GetSection(i).GetTriangleArray().nElements;
				return total;
			};

			int32 chosen = lodCount - 1;
			for (int32 l = 0; l < lodCount; l++)
			{
				if (triangleCount(subModel.Lod(l)) <= (size_t)MAX_COLLIDER_TRIANGLES)
				{
					chosen = l;
					break;
				}
			}

			auto& lod = subModel.Lod(chosen);
			auto vertices = lod.GetVertexArray();
			int32 first = (int32)bodyColliderVertices.size();
			bodyColliderVertices.reserve(bodyColliderVertices.size() + vertices.nElements);
			for (size_t i = 0; i < vertices.nElements; i++)
			{
				bodyColliderVertices.push_back(TransformPosition(model, vertices.data[i].position));
			}

			bodyColliderTriangles.reserve(bodyColliderTriangles.size() + triangleCount(lod));
			for (int32 i = 0; i < lod.GetSectionCount(); i++)
			{
				auto sectionTriangles = lod.GetSection(i).GetTriangleArray();
				for (size_t t = 0; t < sectionTriangles.nElements; t++)
				{
					auto& tri = sectionTriangles.data[t];
					Maths::Triangulation::IndexTriangle corners;
					corners.a = first + tri.A;
					corners.b = first + tri.B;
					corners.c = first + tri.C;
					bodyColliderTriangles.push_back(corners);
				}
			}
			return chosen;
		}

		// The triangles of her doll for the shirt to keep off: those of her body sub model and of every appendage drawn with her that is skin, such as a head and neck mesh that reaches
		// down over the clavicles where the body mesh is open, but not her hair. Any doll will do: the C++ knows no LOD, section or bone of hers
		void MakeBodyColliderMesh(const Geometry::ISubModel& subModel, const Matrix4x4& model)
		{
			bodyColliderVertices.clear();
			bodyColliderTriangles.clear();
			bodyColliderLod = AppendColliderMesh(subModel, model);
			int32 bodyTriangleCount = (int32)bodyColliderTriangles.size();

			for (int32 i = 0; i < dollAppendageCount; i++)
			{
				auto appendageSkeleton = API::ForISkeletonComponent::Get(dollAppendageIds[i]);
				auto* appendageModel = appendageSkeleton ? appendageSkeleton->DollSubModel() : nullptr;
				// Hair cards are thin strips that stand off the head and would push a collar or neckline about, as well as adding many small triangles, so the shirt does not keep off them.
				// The doll file names the groom's hair sub model Hair
				if (i < doll.appendageCount && EqI(doll.appendages[i].c_str(), "Hair")) continue;
				if (appendageModel) AppendColliderMesh(*appendageModel, model);
			}

			// Surfaces of a appendage inside her body, such as the inside of her neck, would hide particles inside her from the collider: drop them
			if (bodyTriangleCount > 0 && (int32)bodyColliderTriangles.size() > bodyTriangleCount)
			{
				int32 kept = Tailor::RemoveAppendageTrianglesInsideBody(bodyColliderVertices.data(), (int32)bodyColliderVertices.size(), bodyColliderTriangles.data(), (int32)bodyColliderTriangles.size(), bodyTriangleCount);
				bodyColliderTriangles.resize((size_t)kept);
			}
		}

		// Drafts the shirt to her measurements, cuts and sews it on MPlat's cloth tesselator and takes it into the physics, placed round her
		void CreateShirt()
		{
			hasShirt = false;
			Deprecate(shirtDrawing.solidId);
			Deprecate(shirtDrawing.wireBodyId);
			SkinLinks::DestroyMesh(platform, linkDebugId);
			isLinkDebugInScene = false;
			ShirtDiag::DestroyOverlayMesh(platform, diagOverlayId);
			isDiagOverlayInScene = false;
			shirtSeamEdges.clear();
			shirtPinnedFlags.clear();
			shirtTrianglePanels.clear();
			shirtPrevPositions.clear();
			if (!hasDoll || !hasMeasurements)
			{
				shirtText = hasDoll ? "her doll file has no Torso capsule to measure" : "no doll";
				return;
			}

			try
			{
				auto& tess = platform.tesselators.cloth;
				ShirtStyle style;
				style.narrowness = shirtSettings.narrowness;
				style.lengthBelowWaist = shirtSettings.lengthBelowWaist;
				style.sleeveLength = shirtSettings.sleeveLength;
				style.upperArmTaper = shirtSettings.upperArmTaper;
				style.wristTaper = shirtSettings.wristTaper;
				style.cuffHeight = shirtSettings.cuffHeight;
				style.collarStyle = (int32)shirtSettings.collar;
				tailor->DraftShirt(measurements, style, tess);

				const uint32 bodiceRegions = Tailor::BodyRegionMask::Torso | Tailor::BodyRegionMask::Pelvis;
				const uint32 collarRegions = Tailor::BodyRegionMask::Torso | Tailor::BodyRegionMask::Head;
				int32 panelCount = tess.PanelCount();
				std::vector<uint32> panelRegions((size_t)max(panelCount, 1), bodiceRegions);
				for (int32 p = 0; p < panelCount; p++)
				{
					cstr pName = tess.PanelName(ID_CLOTH_PANEL(p));
					if (EqI(pName, "Left Sleeve") || Strings::EndsWithI(pName, "Left Cuff") || Strings::EndsWithI(pName, "Left Lip Cuff")) panelRegions[(size_t)p] = Tailor::BodyRegionMask::LeftArm;
					else if (EqI(pName, "Right Sleeve") || Strings::EndsWithI(pName, "Right Cuff") || Strings::EndsWithI(pName, "Right Lip Cuff")) panelRegions[(size_t)p] = Tailor::BodyRegionMask::RightArm;
					else if (EqI(pName, "Collar")) panelRegions[(size_t)p] = collarRegions;
					else panelRegions[(size_t)p] = bodiceRegions;
				}
				shirtParticleRegions.assign((size_t)max(tess.ParticleCount(), 0), Tailor::BodyRegionMask::Any);
				Tailor::ClassifyClothParticlesByPanelRegions(tess, panelRegions.data(), panelCount, shirtParticleRegions.data());

				// The UVs of each corner are the pattern coordinates of its panel, a texture repeat every SHIRT_UV_METRES
				std::vector<Vec2> cornerUVs;
				int32 nTriangles = tess.TriangleCount();
				cornerUVs.resize(3 * (size_t)nTriangles);
				auto* vt = tess.VertexTriangles();
				auto* vertices = tess.Vertices();
				for (int32 t = 0; t < nTriangles; t++)
				{
					const int32 corner[3] = { vt[t].a, vt[t].b, vt[t].c };
					for (int32 k = 0; k < 3; k++)
					{
						cornerUVs[3 * t + k] = vertices[corner[k]].pattern * (1.0f / SHIRT_UV_METRES);
					}
				}

				shirt->LoadFromTesselator(tess);

				// Her body mesh fits the shirt; the capsules, drawn well in under it, only backstop it. The shirt as placed is moved out of the mesh before it drapes
				bool hasBodyMesh = !bodyColliderTriangles.empty();
				ParticleCapsule shirtCapsules[MAX_GARMENT_COLLIDERS];
				for (int32 i = 0; i < garmentColliderCount; i++)
				{
					shirtCapsules[i] = garmentColliders[i];
					if (hasBodyMesh) shirtCapsules[i].radius *= MESH_CAPSULE_BACKSTOP;
				}
				shirt->SetColliders(shirtCapsules, garmentColliderCount);
				if (hasBodyMesh)
				{
					shirt->SetColliderMesh(bodyColliderVertices.data(), (int32)bodyColliderVertices.size(), bodyColliderTriangles.data(), (int32)bodyColliderTriangles.size(), SHIRT_MESH_CLEARANCE);
				}
				else
				{
					shirt->SetColliderMesh(nullptr, 0, nullptr, 0, 0);
				}

				// IClothPhysics drops triangles that a seam made degenerate, so the corners are matched to its triangles in order, skipping those
				std::vector<int32> kept;
				auto* pt = tess.ParticleTriangles();
				for (int32 t = 0; t < nTriangles; t++)
				{
					if (pt[t].a == pt[t].b || pt[t].b == pt[t].c || pt[t].c == pt[t].a) continue;
					kept.push_back(t);
				}

				shirtDrawing.Prepare(*shirt, [&cornerUVs, &kept](int32 t, int32 corner)
				{
					return cornerUVs[3 * (size_t)kept[t] + corner];
				});
				shirt->UpdateNormals();
				shirtSleeveTriangles.assign((size_t)max(shirt->TriangleCount(), 0), 0);
				shirtTrianglePanels.assign((size_t)max(shirt->TriangleCount(), 0), 0);
				for (int32 t = 0; t < shirt->TriangleCount() && (size_t)t < kept.size(); t++)
				{
					ID_CLOTH_PANEL panelId = vertices[vt[kept[(size_t)t]].a].panel;
					cstr pName = tess.PanelName(panelId);
					shirtTrianglePanels[(size_t)t] = panelId.value;
					uint8 mark = 0;
					if (EqI(pName, "Left Sleeve") || EqI(pName, "Right Sleeve")) mark = 1;
					else if (Strings::EndsWithI(pName, "Cuff"))
					{
						float minY = 0.0f;
						for (int32 k = 0; k < 3; k++) minY = min(minY, cornerUVs[3 * (size_t)kept[(size_t)t] + k].y * SHIRT_UV_METRES);
						mark = minY < -shirtSettings.cuffHeight - 0.0005f ? 3 : 2;
					}
					else if (EqI(pName, "Collar"))
					{
						float maxY = 0.0f;
						for (int32 k = 0; k < 3; k++) maxY = max(maxY, cornerUVs[3 * (size_t)kept[(size_t)t] + k].y * SHIRT_UV_METRES);
						mark = maxY < 0.019f ? 5 : 4;
					}
					shirtSleeveTriangles[(size_t)t] = mark;
				}
				int32 seamCount = Tailor::ExtractShirtSeamEdges(tess, nullptr, 0);
				shirtSeamEdges.resize((size_t)max(seamCount, 0));
				if (seamCount > 0) Tailor::ExtractShirtSeamEdges(tess, shirtSeamEdges.data(), seamCount);
				int32 nP = shirt->ParticleCount();
				auto* pArr = shirt->Particles();
				shirtPinnedFlags.assign((size_t)max(nP, 0), 0);
				shirtPrevPositions.resize((size_t)max(nP, 0));
				for (int32 pi = 0; pi < nP; pi++)
				{
					shirtPinnedFlags[(size_t)pi] = pArr[pi].inverseMass <= 0.0f ? 1 : 0;
					shirtPrevPositions[(size_t)pi] = pArr[pi].position;
				}
				MaterialVertexData bodyMat = ShirtBodyMaterial(GlossedShirtMaterial(), shirtSettings);
				shirtDrawing.Build(platform, *shirt, bodyMat, &shirtSleeveTriangles, ShirtSleeveMaterial(bodyMat, shirtSettings), ShirtCuffMaterial(bodyMat, shirtSettings));
				if (isShirtWoven)
				{
					platform.graphics.meshes.SetSpecialAmbientShader(to_fstring(SHIRT_MESH), "!shaders/compiled/object.vs"_fstring, to_fstring(ActiveClothWeaveShader(platform, shirtSettings.weave)), false);
				}
				shirtDrawing.solidId = CreateBody(SHIRT_MESH);
				shirtDrawing.wireBodyId = CreateBody(SHIRT_WIRE_MESH);
				hasShirt = true;

				ClothPhysicsStats shirtStats;
				shirt->GetStats(shirtStats);
				char text[256];
				if (shirtStats.meshTriangles > 0)
				{
					SafeFormat(text, "4 panels, %d particles, %d tris, body mesh %d tris (LOD%d)", shirt->ParticleCount(), shirt->TriangleCount(), shirtStats.meshTriangles, bodyColliderLod);
				}
				else
				{
					SafeFormat(text, "4 panels, %d particles, %d tris, capsules only", shirt->ParticleCount(), shirt->TriangleCount());
				}
				shirtText = text;
			}
			catch (IException& ex)
			{
				char text[512];
				SafeFormat(text, "shirt: %s", ex.Message());
				shirtText = text;
			}
			shirtDrawing.layerOffsets.clear();
			ApplyShirtTrouserLayer();
		}

		bool IsLinkDebugWanted() const
		{
			return skinLinkDebug != 0 && isDollShown && hasDoll && isShirtOn && hasShirt;
		}

		// Works out, for the shirt as it is now, which body point each particle takes its skin weights from, as the skinned shirt does for its bind pose,
		// and draws the links. The body weights play no part in where a link goes, so they are left at their defaults
		void UpdateLinkDebug()
		{
			float transparency = skinLinkDebug != 0 && isShirtOn && hasShirt ? SkinLinks::SHIRT_LINK_TRANSPARENCY : 0.0f;
			for (ROID id : { shirtDrawing.solidId, shirtDrawing.wireBodyId })
			{
				auto shirtBody = API::ForIBodyComponent::Get(id);
				if (shirtBody) shirtBody->SetTransparency(transparency);
			}

			if (!IsLinkDebugWanted() || bodyColliderTriangles.empty())
			{
				if (isLinkDebugInScene) { isLinkDebugInScene = false; RebuildSceneList(); }
				return;
			}

			int32 n = shirt->ParticleCount();
			auto* particles = shirt->Particles();
			shirtParticlePositions.resize((size_t)n);
			for (int32 i = 0; i < n; i++) shirtParticlePositions[(size_t)i] = particles[i].position;

			std::vector<Tailor::GarmentSkinWeights> bodyWeights(bodyColliderVertices.size());
			std::vector<Tailor::GarmentSkinWeights> clothWeights((size_t)n);
			debugLinks.assign((size_t)n, Tailor::SkinTransferDebugLink());
			Tailor::SkinWeightTransferSettings transferSettings;
			bool haveRegions = (int32)shirtParticleRegions.size() == n && bodyTriangleRegions.size() == bodyColliderTriangles.size();
			Tailor::TransferSkinWeights(
				shirtParticlePositions.data(), n, shirt->Triangles(), shirt->TriangleCount(),
				bodyColliderVertices.data(), bodyWeights.data(), (int32)bodyColliderVertices.size(),
				bodyColliderTriangles.data(), (int32)bodyColliderTriangles.size(),
				transferSettings, clothWeights.data(),
				haveRegions ? shirtParticleRegions.data() : nullptr,
				haveRegions ? bodyTriangleRegions.data() : nullptr,
				debugLinks.data());

			SkinLinks::BuildMesh(platform, SHIRT_LINK_MESH, (ESkinLinkDebug)skinLinkDebug, debugLinks.data(), (int32)debugLinks.size(),
				shirtParticlePositions.data(), n, bodyColliderVertices.data(), (int32)bodyColliderVertices.size(),
				bodyColliderTriangles.data(), (int32)bodyColliderTriangles.size(), linkDebugId);

			bool want = (bool)linkDebugId;
			if (want != isLinkDebugInScene)
			{
				isLinkDebugInScene = want;
				RebuildSceneList();
			}
		}

		// ---- The scene ----

		void RebuildSceneList()
		{
			auto& sb = platform.graphics.scene.Builder();
			sb.Clear();
			if (floorId) sb.AddStatics(floorId);
			if (gallowsId) sb.AddStatics(gallowsId);
			ROID flagBody = isWireframe ? flagDrawing.wireBodyId : flagDrawing.solidId;
			if (flagBody) sb.AddDynamicObject(flagBody);
			if (isDollShown && hasDoll)
			{
				if (dollBodyId) sb.AddDynamicObject(dollBodyId);
				for (int32 i = 0; i < dollAppendageCount; i++) sb.AddDynamicObject(dollAppendageIds[i]);
				if (showTrousers && trousers->IsCreated() && trousers->EntityId())
				{
					sb.AddStatics(trousers->EntityId());
				}
				if (showTrousers && trousers->LinkDebugEntityId())
				{
					sb.AddDynamicObject(trousers->LinkDebugEntityId());
				}
				if (showSoles && soles->IsCreated() && soles->EntityId())
				{
					sb.AddStatics(soles->EntityId());
				}
				if (isShirtOn && hasShirt)
				{
					ROID shirtBody = isWireframe ? shirtDrawing.wireBodyId : shirtDrawing.solidId;
					if (shirtBody) sb.AddDynamicObject(shirtBody);
				}
			}
			if (linkDebugId && IsLinkDebugWanted()) sb.AddDynamicObject(linkDebugId);
			if (diagOverlayId && IsDiagOverlayWanted()) sb.AddDynamicObject(diagOverlayId);
		}

		bool IsDiagOverlayWanted() const
		{
			return isDiagOverlay && isDollShown && hasDoll && isShirtOn && hasShirt;
		}

		void UpdateDiagOverlay()
		{
			if (!IsDiagOverlayWanted())
			{
				if (diagOverlayId)
				{
					ShirtDiag::DestroyOverlayMesh(platform, diagOverlayId);
					if (isDiagOverlayInScene)
					{
						isDiagOverlayInScene = false;
						RebuildSceneList();
					}
				}
				return;
			}

			int32 n = shirt->ParticleCount();
			auto* particles = shirt->Particles();
			shirtParticlePositions.resize((size_t)n);
			for (int32 i = 0; i < n; i++) shirtParticlePositions[(size_t)i] = particles[i].position;

			ShirtDiag::BuildOverlayMesh(
				platform, "animatrix.cloth.shirt.diag",
				shirtParticlePositions.data(), n,
				shirt->Triangles(), shirt->TriangleCount(),
				shirtPinnedFlags.data(), shirtTrianglePanels.data(),
				shirtSeamEdges.data(), (int32)shirtSeamEdges.size(),
				bodyColliderVertices.data(), (int32)bodyColliderVertices.size(),
				bodyColliderTriangles.data(), (int32)bodyColliderTriangles.size(),
				diagOverlayId);

			bool want = (bool)diagOverlayId;
			if (want != isDiagOverlayInScene)
			{
				isDiagOverlayInScene = want;
				RebuildSceneList();
			}
		}

		Vec3 PlaceLight(Degrees azimuthFromCamera, Degrees elevationAboveHorizon, float radius) const
		{
			Vec3 toEye = cameraEye - cameraTarget;
			Radians relative = azimuthFromCamera.ToRadians();
			Radians azimuth{ atan2f(toEye.y, toEye.x) + relative.radians };
			Radians elevation = elevationAboveHorizon.ToRadians();
			return cameraTarget + Vec3{ radius * Cos(elevation) * Cos(azimuth), radius * Cos(elevation) * Sin(azimuth), radius * Sin(elevation) };
		}

		void ApplyLighting()
		{
			auto& li = lighting;
			auto& rc = platform.graphics.rendererConfig;
			rc.SetExposure(li.exposure);
			rc.SetBloom(0.6f, 1.5f, 0.5f);
			rc.SetSkyLighting(li.skyBrightness, li.ambient, li.reflection);
			rc.SetShadowQuality(li.shadowMapSize, li.shadowFilterRadius, li.shadowNormalOffset);
			rc.SetShadowBias(li.shadowDepthBias, li.shadowSlopeBias, li.shadowBiasClamp);

			auto& sb = platform.graphics.scene.Builder();
			ID_CUBE_TEXTURE cubeId;
			if (li.skyBox.length() > 0)
			{
				try
				{
					cubeId = platform.graphics.materials.CreateCubeTexture(to_fstring(li.skyBox), to_fstring(li.skyBoxExtension));
				}
				catch (IException&)
				{
					// The track's stage reports a bad sky box
				}
			}

			sb.SetSkyBox(cubeId);
			sb.SetEnvironmentMap(cubeId);
		}

		// The key light from the front left of the camera, a fill and a rim, about the cloth, as the other stages light the doll
		void UpdateLights()
		{
			auto& li = lighting;
			auto& sb = platform.graphics.scene.Builder();

			LightSpec key;
			key.position = PlaceLight(li.keyAzimuth, li.keyElevation, 5.0f);
			key.direction = cameraTarget - key.position;
			key.fov = 60_degrees;
			key.diffuse = RGBA(li.keyIntensity, li.keyIntensity * 0.93f, li.keyIntensity * 0.82f, 1.0f);
			key.ambience = RGBA(0.45f, 0.5f, 0.6f, 0.5f);
			key.cutoffAngle = 30_degrees;
			key.cutoffPower = 10.0f;
			key.attenuation = -0.5f;
			key.nearPlane = Metres{ 1.0f };
			key.farPlane = Metres{ 20.0f };
			key.fogConstant = -0.02f;
			key.shadowFudge = 1.0f;

			bool isKeyOn = li.keyIntensity > 0;
			sb.SetLight(key, 0);
			sb.SetLightPriority(0, 100);
			sb.SetLightShadows(0, isKeyOn);
			sb.SetLightEnabled(0, isKeyOn);

			auto spot = [&](int32 slot, Degrees azimuth, Degrees elevation, float radius, RGBA tint, float intensity, int32 priority)
			{
				SpotlightSpec spec;
				spec.position = PlaceLight(azimuth, elevation, radius);
				spec.direction = cameraTarget - spec.position;
				spec.colour = tint;
				spec.intensity = intensity;
				spec.range = 14.0f;
				spec.attenuation = 0.02f;
				spec.innerAngle = 25_degrees;
				spec.outerAngle = 50_degrees;
				spec.priority = priority;
				spec.castsShadows = false;
				sb.SetSpotlight(spec, slot);
				sb.SetLightEnabled(slot, intensity > 0);
			};

			spot(1, Degrees{ -(li.keyAzimuth.degrees + 15.0f) }, 12_degrees, 5.0f, RGBA(0.62f, 0.74f, 1.0f, 1.0f), li.fillIntensity, 50);
			spot(2, Degrees{ -150.0f }, 35_degrees, 4.5f, RGBA(1.0f, 0.95f, 0.9f, 1.0f), li.rimIntensity, 40);
		}

		void SetLights()
		{
			auto& sb = platform.graphics.scene.Builder();
			sb.ClearLights();
			sb.SetClearColour(0.04f, 0.05f, 0.07f, 1.0f);
			ApplyLighting();
			UpdateLights();
		}

		// Camera space: x right, y up, looking down -z. The camera's orientation is the rotation whose columns are those axes in world space
		// The unit direction the free camera looks
		Vec3 ViewForward() const
		{
			return Maths::Kinematics::GetDirectionInFrame(viewYaw.ToRadians(), viewPitch.ToRadians(), Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 });
		}

		// Puts the free camera where the orbit view used to start: out from the middle of the scene, looking at it. After that it is Mark's to move
		void PlaceDefaultView()
		{
			bool isDollInView = isDollShown && hasDoll;
			cameraTarget = isDollInView ? CAMERA_TARGET_WITH_DOLL : CAMERA_TARGET;
			Radians yaw = (25_degrees).ToRadians();
			Radians pitch = (12_degrees).ToRadians();
			float d = isDollInView ? CAMERA_DISTANCE_WITH_DOLL : CAMERA_DISTANCE;
			cameraEye = cameraTarget + Vec3{ d * Cos(pitch) * Cos(yaw), d * Cos(pitch) * Sin(yaw), d * Sin(pitch) };
			Radians lookYaw{ 0 };
			Radians lookPitch{ 0 };
			Maths::Kinematics::GetYawPitchInFrame(cameraTarget - cameraEye, Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 }, OUT lookYaw, OUT lookPitch);
			viewYaw = Maths::WrapToFullTurn(Degrees(lookYaw));
			viewPitch = Degrees{ clamp(Degrees(lookPitch).degrees, -FREE_CAMERA_PITCH_LIMIT_DEGREES, FREE_CAMERA_PITCH_LIMIT_DEGREES) };
			isViewPlaced = true;
		}

		// Camera space: x right, y up, looking down -z. The camera's orientation is the rotation whose columns are those axes in world space
		void UpdateCamera()
		{
			if (!isViewPlaced) PlaceDefaultView();
			cameraTarget = isDollShown && hasDoll ? CAMERA_TARGET_WITH_DOLL : CAMERA_TARGET;

			Vec3 forward = ViewForward();
			Vec3 right = NormalizeOr(Cross(forward, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
			Vec3 up = Cross(right, forward);
			Vec3 back = -forward;

			Matrix4x4 rotation = Matrix4x4::Identity();
			rotation.row0 = Vec4{ right.x, up.x, back.x, 0 };
			rotation.row1 = Vec4{ right.y, up.y, back.y, 0 };
			rotation.row2 = Vec4{ right.z, up.z, back.z, 0 };

			Quat q;
			Matrix4x4::GetRotationQuat(rotation, q);

			auto& camera = platform.graphics.camera;
			camera.SetRHProjection(fov, 0.05f, 500.0f);
			camera.SetPosition(cameraEye);
			camera.SetOrientation(q);
		}

		// ---- IClothStage ----

		void Activate() override
		{
			DestroyEntities();
			isActive = true;
			EnsureMaterial();

			BuildFloorMesh();
			BuildGallowsMesh();
			HangCloth();
			BuildFlagMesh();

			floorId = CreateBody(FLOOR_MESH);
			gallowsId = CreateBody(GALLOWS_MESH);
			flagDrawing.solidId = CreateBody(CLOTH_MESH);
			flagDrawing.wireBodyId = CreateBody(CLOTH_WIRE_MESH);

			if (showTrousers || showSoles) isDollShown = true;
			if (isDollShown)
			{
				CreateDoll();
				if (isShirtOn) CreateShirt();
				if (showTrousers) CreateTrousers();
				if (showSoles) CreateSoles();
			}
				ApplyShirtTrouserLayer();

			RebuildSceneList();
			UpdateCamera();
			SetLights();
		}

		void Deactivate() override
		{
			DestroyEntities();
			isActive = false;
		}

		bool IsActive() const override
		{
			return isActive;
		}

		void Update(Seconds dt) override
		{
			if (!isActive) return;
			float frameDt = clamp((float)dt, 0.0f, 0.1f);

			Time::ticks start = Time::TickCount();
			substepsThisFrame = flag->Advance(frameDt);
			Time::ticks simulated = Time::TickCount();
			flag->UpdateNormals();
			flagDrawing.Update(platform, *flag, isWireframe);
			Time::ticks meshed = Time::TickCount();
			simulationMs = (float)Time::ToMilliseconds(simulated - start);
			meshMs = (float)Time::ToMilliseconds(meshed - simulated);

			shirtSimulationMs = 0;
			shirtMeshMs = 0;
			if (isDollShown && isShirtOn && hasShirt)
			{
				int32 nPrev = shirt->ParticleCount();
				auto* pPrev = shirt->Particles();
				shirtPrevPositions.resize((size_t)max(nPrev, 0));
				for (int32 pi = 0; pi < nPrev; pi++) shirtPrevPositions[(size_t)pi] = pPrev[pi].position;
				Time::ticks shirtStart = Time::TickCount();
				shirt->Advance(frameDt);
				Time::ticks shirtSimulated = Time::TickCount();
				shirt->UpdateNormals();
				shirtDrawing.Update(platform, *shirt, isWireframe);
				Time::ticks shirtMeshed = Time::TickCount();
				shirtSimulationMs = (float)Time::ToMilliseconds(shirtSimulated - shirtStart);
				shirtMeshMs = (float)Time::ToMilliseconds(shirtMeshed - shirtSimulated);
			}

			if (isDollShown && hasDoll && showTrousers && trousers->IsCreated()) trousers->Update(platform, dollBodyId);
			UpdateSoles();

			UpdateLinkDebug();
			UpdateDiagOverlay();

			UpdateCamera();
			UpdateLights();
		}

		void ResetCloth() override
		{
			flag->Reset();
			flag->UpdateNormals();
			flagDrawing.Update(platform, *flag, isWireframe);
			if (hasShirt)
			{
				shirt->Reset();
				shirt->UpdateNormals();
				shirtDrawing.Update(platform, *shirt, isWireframe);
			}
		}

		void SetWindOn(bool isOn) override
		{
			isWindOn = isOn;
			ApplySettings();
		}

		void SetWindSpeed(float metresPerSecond) override
		{
			wind.speed = clamp(metresPerSecond, 0.0f, 15.0f);
			ApplySettings();
		}

		void SetWindYaw(Degrees yaw) override
		{
			wind.yaw = Degrees{ clamp(yaw.degrees, -180.0f, 180.0f) }.ToRadians();
			ApplySettings();
		}

		void SetGustiness(float value) override
		{
			wind.gustiness = clamp(value, 0.0f, 1.0f);
			ApplySettings();
		}

		void SetBendStiffness(float value) override
		{
			bendStiffness = clamp(value, 0.0f, 1.0f);
			ApplySettings();
		}

		void SetDamping(float perSecond) override
		{
			damping = clamp(perSecond, 0.0f, 2.0f);
			ApplySettings();
		}

		void CreateTrousers()
		{
			if (!hasDoll) return;
			trousers->Create(platform, "animatrix.cloth.trousers", doll, dollBodyId, dollAppendageIds, dollAppendageCount, trousersSettings);
			if (trousers->IsCreated()) trousers->Update(platform, dollBodyId);
		}

		void SetTrouserSkinLinkDebug(int32 mode) override
		{
			trouserSkinLinkDebug = clamp(mode, 0, 2);
			trousers->SetLinkDebugMode((ESkinLinkDebug)trouserSkinLinkDebug);
			if (isActive && isDollShown && hasDoll && showTrousers && trousers->IsCreated()) trousers->Update(platform, dollBodyId);
			RebuildSceneList();
		}

		// Layers the cloth shirt with the trousers, as the skinned shirt is layered. The shirt's particles are where the physics has them now and the trousers are taken
		// into the world through the doll's model matrix; the offsets are drawn, so the physics is left as it is. No trousers means no layering
		void ApplyShirtTrouserLayer()
		{
			shirtDrawing.layerOffsets.clear();
			shirtDrawing.hiddenEdges.clear();
			shirtDrawing.clipHeights.clear();
			shirtDrawing.clipTucked = false;
			if (hasShirt && showTrousers && trousers->IsCreated())
			{
				// Tucked: the waistband is flared out a little, so the tucked shirt stays behind it
				trousers->SetWaistbandFlare(isShirtOn && shirtSettings.tucked ? 0.005f : 0.0f);
				if (isDollShown && hasDoll) trousers->Update(platform, dollBodyId);
				int32 trouserCount = 0;
				const Vec3* trouserBind = trousers->BindPositions(trouserCount);
				Matrix4x4 dollModel = Matrix4x4::Identity();
				if (auto dollBodyComponent = API::ForIBodyComponent::Get(dollBodyId)) dollModel = dollBodyComponent->Model();
				std::vector<Vec3> trouserWorld((size_t)max(trouserCount, 0));
				for (int32 i = 0; i < trouserCount; i++) trouserWorld[(size_t)i] = TransformPosition(dollModel, trouserBind[i]);
				Vec3 bodyUpWorld = NormalizeOr(TransformDirection(dollModel, Vec3{ 0, 0, 1 }), Vec3{ 0, 0, 1 });
				float waistZ = Dot(TransformPosition(dollModel, Vec3{ 0, 0, trousers->WaistHeight() }), bodyUpWorld);

				int32 nP = shirt->ParticleCount();
				auto* particles = shirt->Particles();
				std::vector<Vec3> shirtNow((size_t)max(nP, 0));
				for (int32 i = 0; i < nP; i++) shirtNow[(size_t)i] = particles[i].position;
				int32 nT = shirt->TriangleCount();
				auto* tris = shirt->Triangles();
				std::vector<int32> corners((size_t)max(nT, 0) * 3);
				for (int32 t = 0; t < nT; t++)
				{
					corners[3 * (size_t)t] = tris[t].a;
					corners[3 * (size_t)t + 1] = tris[t].b;
					corners[3 * (size_t)t + 2] = tris[t].c;
				}
				std::vector<Vec3> layered;
				LayerShirtOverTrousers(shirtNow.data(), nP, trouserWorld.data(), trouserCount, waistZ, bodyUpWorld, shirtSettings.tucked, layered);
				if (layered.size() == shirtNow.size())
				{
					shirtDrawing.layerOffsets.resize(layered.size());
					for (size_t i = 0; i < layered.size(); i++) shirtDrawing.layerOffsets[i] = layered[i] - shirtNow[i];
					if (shirtSettings.tucked)
					{
						shirtDrawing.clipTucked = true;
						shirtDrawing.tuckCutoff = waistZ - 0.015f;
						shirtDrawing.clipHeights.resize(shirtNow.size());
						for (size_t i = 0; i < shirtNow.size(); i++) shirtDrawing.clipHeights[i] = Dot(shirtNow[i], bodyUpWorld);
					}
				}
				shirtDrawing.ComputeHiddenEdges();
			}
			else if (showTrousers && trousers->IsCreated())
			{
				trousers->SetWaistbandFlare(0.0f);
				if (isDollShown && hasDoll) trousers->Update(platform, dollBodyId);
			}
			if (hasShirt)
			{
				// The clipped shirt carries spare triangles, so its mesh is made again, with its UVs clipped, whenever the clip changes
				MaterialVertexData bodyMat = ShirtBodyMaterial(GlossedShirtMaterial(), shirtSettings);
				shirtDrawing.Build(platform, *shirt, bodyMat, &shirtSleeveTriangles, ShirtSleeveMaterial(bodyMat, shirtSettings), ShirtCuffMaterial(bodyMat, shirtSettings));
				if (auto body = API::ForIBodyComponent::Get(shirtDrawing.solidId)) body->SetMeshByName(to_fstring(SHIRT_MESH));
				if (isShirtWoven)
				{
					platform.graphics.meshes.SetSpecialAmbientShader(to_fstring(SHIRT_MESH), "!shaders/compiled/object.vs"_fstring, to_fstring(ActiveClothWeaveShader(platform, shirtSettings.weave)), false);
				}
				shirtDrawing.Update(platform, *shirt, isWireframe);
			}
		}

		void CreateSoles()
		{
			if (!hasDoll) return;
			soles->Create(platform, "animatrix.cloth.soles", doll, dollBodyId, dollAppendageIds, dollAppendageCount, solesSettings);
		}

		// The soles ride on her feet, and wearing them raises her by their height so their bottoms rest on the floor
		void UpdateSoles()
		{
			if (!isDollShown || !hasDoll) return;
			bool worn = showSoles && soles->IsCreated();
			ApplySoleLift(dollBodyId, dollAppendageIds, dollAppendageCount, worn ? soles->LiftHeight() : 0.0f, soleLift);
			if (worn) soles->Update(platform, dollBodyId);

			// The trousers take the doll's model matrix in their own update, which runs before the lift, so they are given it again now it is lifted.
			// The Cloth shirt and its debug draws are in world space on identity matrices, as her body was before the lift, so they are raised by the lift
			FollowDollModel(dollBodyId, trousers->EntityId());
			FollowDollModel(dollBodyId, trousers->LinkDebugEntityId());
			float lift = soleLift.applied ? soleLift.lift : 0.0f;
			LiftWorldEntity(shirtDrawing.solidId, lift);
			LiftWorldEntity(shirtDrawing.wireBodyId, lift);
			LiftWorldEntity(linkDebugId, lift);
			LiftWorldEntity(diagOverlayId, lift);
		}

		void SetShowSoles(bool isShown) override
		{
			if (showSoles == isShown) return;
			showSoles = isShown;
			if (!isActive) return;
			if (showSoles)
			{
				if (!isDollShown) SetDollShown(true);
				if (!hasDoll) CreateDoll();
				CreateSoles();
			}
			UpdateSoles();
			if (isActive) RebuildSceneList();
		}

		void SetClothGloss(float gloss) override
		{
			gloss = clamp(gloss, 0.0f, 1.0f);
			if (fabsf(gloss - clothGloss) < 1.0e-4f) return;
			clothGloss = gloss;
			if (!isActive || !flag) return;
			MaterialVertexData flagMaterial = clothMaterial;
			flagMaterial.gloss = clothGloss;
			flagDrawing.Build(platform, *flag, flagMaterial);
			if (auto body = API::ForIBodyComponent::Get(flagDrawing.solidId)) body->SetMeshByName(to_fstring(CLOTH_MESH));
		}

		float ClothGloss() const override { return clothGloss; }

		void SetSolesSettings(const SolesSettings& settings) override
		{
			bool shapeChanged = fabsf(settings.soleHeight - solesSettings.soleHeight) > 1.0e-5f || fabsf(settings.toeRise - solesSettings.toeRise) > 1.0e-5f || fabsf(settings.heelElevation - solesSettings.heelElevation) > 1.0e-5f || settings.upperStyle != solesSettings.upperStyle || fabsf(settings.collarHeight - solesSettings.collarHeight) > 1.0e-5f || (settings.upperStyle == EShoeUpperStyle::Boot && fabsf(settings.bootHeight - solesSettings.bootHeight) > 1.0e-5f);
			solesSettings = settings;
			if (shapeChanged && hasDoll && soles->IsCreated()) CreateSoles();
			else if (soles->IsCreated()) soles->SetAppearance(platform, solesSettings);
			UpdateSoles();
			if (isActive) RebuildSceneList();
		}

		void SetShowTrousers(bool isShown) override
		{
			if (showTrousers == isShown) return;
			showTrousers = isShown;
			if (!isActive) return;
			if (showTrousers)
			{
				if (!isDollShown) SetDollShown(true);
				if (!hasDoll) CreateDoll();
				CreateTrousers();
			}
			else
			{
				trousers->Destroy(platform);
			}
			ApplyShirtTrouserLayer();
			RebuildSceneList();
		}

		void SetTrousersSettings(const TrousersSettings& settings, bool showIfOff) override
		{
			bool geometryChanged = settings.length != trousersSettings.length || fabsf(settings.fit - trousersSettings.fit) > 1.0e-4f;
			trousersSettings = settings;
			if (!showTrousers)
			{
				if (showIfOff) SetShowTrousers(true);
				return;
			}
			if (!isActive) return;
			if (!isDollShown) SetDollShown(true);
			if (!hasDoll) CreateDoll();
			if (geometryChanged || !trousers->IsCreated())
			{
				CreateTrousers();
				RebuildSceneList();
			}
			else
			{
				trousers->SetAppearance(platform, trousersSettings);
				trousers->Update(platform, dollBodyId);
			}
			ApplyShirtTrouserLayer();
		}

		void SetDollShown(bool isShown) override
		{
			isDollShown = isShown;
			if (!isActive) return;
			if (isDollShown && !hasDoll)
			{
				CreateDoll();
				if (isShirtOn) CreateShirt();
				if (showTrousers) CreateTrousers();
				if (showSoles) CreateSoles();
				ApplyShirtTrouserLayer();
			}
			RebuildSceneList();
			UpdateCamera();
		}

		void SetShirtSettings(const ShirtSettings& settings, bool showIfOff) override
		{
			bool geometryChanged =
				fabsf(shirtSettings.narrowness - settings.narrowness) > 1.0e-4f ||
				fabsf(shirtSettings.lengthBelowWaist - settings.lengthBelowWaist) > 1.0e-4f ||
				fabsf(shirtSettings.sleeveLength - settings.sleeveLength) > 1.0e-4f ||
				fabsf(shirtSettings.upperArmTaper - settings.upperArmTaper) > 1.0e-4f ||
				fabsf(shirtSettings.wristTaper - settings.wristTaper) > 1.0e-4f ||
				fabsf(shirtSettings.cuffHeight - settings.cuffHeight) > 1.0e-4f ||
				shirtSettings.collar != settings.collar;
			bool colourChanged =
				shirtSettings.bodyColour != settings.bodyColour ||
				shirtSettings.sleeveColour != settings.sleeveColour ||
				shirtSettings.cuffColour != settings.cuffColour ||
				shirtSettings.useCustomBodyColour != settings.useCustomBodyColour || (settings.useCustomBodyColour && !(shirtSettings.customBodyColour.red == settings.customBodyColour.red && shirtSettings.customBodyColour.green == settings.customBodyColour.green && shirtSettings.customBodyColour.blue == settings.customBodyColour.blue)) ||
				shirtSettings.useCustomSleeveColour != settings.useCustomSleeveColour || (settings.useCustomSleeveColour && !(shirtSettings.customSleeveColour.red == settings.customSleeveColour.red && shirtSettings.customSleeveColour.green == settings.customSleeveColour.green && shirtSettings.customSleeveColour.blue == settings.customSleeveColour.blue)) ||
				shirtSettings.useCustomCuffColour != settings.useCustomCuffColour || (settings.useCustomCuffColour && !(shirtSettings.customCuffColour.red == settings.customCuffColour.red && shirtSettings.customCuffColour.green == settings.customCuffColour.green && shirtSettings.customCuffColour.blue == settings.customCuffColour.blue));
			bool weaveChanged = shirtSettings.weave != settings.weave;
			bool glossChanged = fabsf(shirtSettings.gloss - settings.gloss) > 1.0e-4f;
			shirtSettings = settings;

			if (!isShirtOn)
			{
				if (showIfOff) SetShirtOn(true); // Drafts with the new settings, and shows the doll
				return;
			}
			if (!isActive) return;
			if (geometryChanged || !hasShirt)
			{
				CreateShirt();
				RebuildSceneList();
			}
			else if ((colourChanged || weaveChanged) && hasShirt)
			{
				if (colourChanged || glossChanged)
				{
					MaterialVertexData bodyMat = ShirtBodyMaterial(GlossedShirtMaterial(), shirtSettings);
					shirtDrawing.Build(platform, *shirt, bodyMat, &shirtSleeveTriangles, ShirtSleeveMaterial(bodyMat, shirtSettings), ShirtCuffMaterial(bodyMat, shirtSettings));
					if (auto body = API::ForIBodyComponent::Get(shirtDrawing.solidId)) body->SetMeshByName(to_fstring(SHIRT_MESH));
				}
				if (isShirtWoven)
				{
					platform.graphics.meshes.SetSpecialAmbientShader(to_fstring(SHIRT_MESH), "!shaders/compiled/object.vs"_fstring, to_fstring(ActiveClothWeaveShader(platform, shirtSettings.weave)), false);
				}
			}
			ApplyShirtTrouserLayer();
		}

		void SetShirtOn(bool isOn) override
		{
			isShirtOn = isOn;
			if (!isActive) return;
			if (isShirtOn)
			{
				if (!isDollShown)
				{
					isDollShown = true;
					if (!hasDoll) CreateDoll();
				}
				CreateShirt(); // Put on afresh each time, so it drapes again
			}
			RebuildSceneList();
			UpdateCamera();
		}

		void SetShirtWindOn(bool isOn) override
		{
			isShirtWindOn = isOn;
			ApplySettings();
		}

		void SetSkinLinkDebug(int32 mode) override
		{
			skinLinkDebug = clamp(mode, 0, 2);
			if (!isActive) return;
			if (skinLinkDebug != 0 && !isShirtOn)
			{
				SetShirtOn(true);
			}
			UpdateLinkDebug();
		}

		void SetWireframe(bool isOn) override
		{
			isWireframe = isOn;
			if (!isActive) return;
			flagDrawing.Update(platform, *flag, isWireframe);
			if (hasShirt) shirtDrawing.Update(platform, *shirt, isWireframe);
			RebuildSceneList();
		}

		void SetDiagOverlay(bool isOn) override
		{
			isDiagOverlay = isOn;
			if (!isActive) return;
			if (isDiagOverlay && !isShirtOn)
			{
				SetShirtOn(true);
			}
			UpdateDiagOverlay();
		}

		bool DumpShirtSnapshot(OUT char* outPath, size_t outPathCapacity, OUT char* outError, size_t outErrorCapacity) const override
		{
			if (!isDollShown || !hasDoll || !isShirtOn || !hasShirt)
			{
				if (outError && outErrorCapacity > 0) SafeFormat(outError, outErrorCapacity, "turn on Shirt before dumping");
				return false;
			}
			int32 n = shirt->ParticleCount();
			auto* particles = shirt->Particles();
			std::vector<Vec3> pos((size_t)n);
			for (int32 i = 0; i < n; i++) pos[(size_t)i] = particles[i].position;

			std::vector<Tailor::TailorCapsule> caps((size_t)dollBody.BodyCapsuleCount());
			for (int32 ci = 0; ci < dollBody.BodyCapsuleCount(); ci++) caps[(size_t)ci] = dollBody.GetBodyCapsule(ci);
			Vec3 fwd{ 1, 0, 0 };
			Vec3 upVec{ 0, 0, 1 };
			dollBody.GetBodyFrame(fwd, upVec);

			ShirtDiag::SnapshotParams sp;
			sp.modeName = "cloth";
			sp.dollName = doll.path.c_str();
			sp.shirtSettings = shirtSettings;
			sp.clothStiffness = bendStiffness;
			sp.clothDamping = damping;
			sp.isWindOn = isWindOn;
			sp.isShirtWindOn = isShirtWindOn;
			sp.skinLinkDebug = skinLinkDebug;
			sp.bodyForward = fwd;
			sp.bodyUp = upVec;
			sp.capsules = caps.data();
			sp.capsuleCount = (int32)caps.size();
			sp.clothPositions = pos.data();
			sp.prevClothPositions = (int32)shirtPrevPositions.size() == n ? shirtPrevPositions.data() : nullptr;
			sp.particleCount = n;
			sp.clothTriangles = shirt->Triangles();
			sp.triangleCount = shirt->TriangleCount();
			sp.pinnedFlags = (int32)shirtPinnedFlags.size() == n ? shirtPinnedFlags.data() : nullptr;
			sp.trianglePanels = (int32)shirtTrianglePanels.size() == shirt->TriangleCount() ? shirtTrianglePanels.data() : nullptr;
			sp.seamEdges = shirtSeamEdges.data();
			sp.seamEdgeCount = (int32)shirtSeamEdges.size();
			sp.bodyVertices = bodyColliderVertices.data();
			sp.bodyVertexCount = (int32)bodyColliderVertices.size();
			sp.bodyTriangles = bodyColliderTriangles.data();
			sp.bodyTriangleCount = (int32)bodyColliderTriangles.size();
			return ShirtDiag::WriteSnapshot(sp, outPath, outPathCapacity, outError, outErrorCapacity);
		}

		// Looks about where the camera is. Dragged to the right, the view turns to the right (the yaw is anticlockwise from +x seen from above, so it decreases)
		void DragView(int32 dx, int32 dy) override
		{
			if (!isViewPlaced) PlaceDefaultView();
			viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees - FREE_LOOK_DEGREES_PER_PIXEL * dx });
			viewPitch = Degrees{ clamp(viewPitch.degrees - FREE_LOOK_DEGREES_PER_PIXEL * dy, -FREE_CAMERA_PITCH_LIMIT_DEGREES, FREE_CAMERA_PITCH_LIMIT_DEGREES) };
			if (isActive) UpdateCamera();
		}

		// The wheel moves the camera along its view
		void ZoomBy(int32 clicks) override
		{
			if (!isViewPlaced) PlaceDefaultView();
			cameraEye = cameraEye + ViewForward() * (FREE_CAMERA_WHEEL_METRES * clicks);
			if (isActive) UpdateCamera();
		}

		void RotateViewBy(Degrees turn) override
		{
			if (!isViewPlaced) PlaceDefaultView();
			viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees + turn.degrees });
			if (isActive) UpdateCamera();
		}

		// Flies the camera: forward along its view, pitch included, so looking down and going forward goes down; right level; up vertical
		void MoveView(float forward, float right, float up, float metresPerSecond, float realSeconds) override
		{
			if (realSeconds <= 0) return;
			if (!isViewPlaced) PlaceDefaultView();
			Vec3 look = ViewForward();
			Vec3 side = NormalizeOr(Cross(look, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
			Vec3 step = look * forward + side * right + Vec3{ 0, 0, up };
			float length = Length(step);
			if (length > 1.0f) step = step / length; // Two keys together move no faster than one
			cameraEye = cameraEye + step * (metresPerSecond * realSeconds);
			if (isActive) UpdateCamera();
		}

		void ResetView() override
		{
			PlaceDefaultView();
			if (isActive) UpdateCamera();
		}

		void GetTelemetry(ClothTelemetry& t) const override
		{
			t = ClothTelemetry();
			t.isActive = isActive;
			t.clothGloss = clothGloss;
			t.isTextured = isTextured;
			t.material = materialText.length() > 0 ? materialText.c_str() : CLOTH_MATERIAL_FILE;
			ClothPhysicsStats stats;
			flag->GetStats(stats);
			t.particles = stats.particles;
			t.links = stats.links;
			t.triangles = flagDrawing.hasMesh ? flagDrawing.DrawnTriangles(isWireframe) : 0;
			t.substeps = substepsThisFrame;
			t.windSpeed = wind.speed;
			t.windYaw = Degrees(wind.yaw);
			t.gustiness = wind.gustiness;
			t.bendStiffness = bendStiffness;
			t.damping = damping;
			t.isWindOn = isWindOn;
			t.simulationMs = simulationMs;
			t.meshMs = meshMs;
			t.maxSpeed = stats.maxSpeed;
			t.kineticEnergy = stats.kineticEnergy;
			t.maxStretch = stats.maxStretch;
			t.gustNow = stats.gustNow;

			t.isDollShown = isDollShown;
			t.isShirtOn = isShirtOn;
			t.isWireframe = isWireframe;
			t.isDiagOverlay = isDiagOverlay;
			t.isShirtWindOn = isShirtWindOn;
			t.hasShirt = hasShirt && isDollShown && isShirtOn;
			t.doll = dollText.length() > 0 ? dollText.c_str() : (isDollShown ? "-" : "hidden");
			t.shirt = shirtText.length() > 0 ? shirtText.c_str() : "off";
			if (t.hasShirt)
			{
				ClothPhysicsStats shirtStats;
				shirt->GetStats(shirtStats);
				t.shirtParticles = shirtStats.particles;
				t.shirtLinks = shirtStats.links;
				t.shirtTriangles = shirtDrawing.DrawnTriangles(isWireframe);
				t.shirtMaxStretch = shirtStats.maxStretch;
				t.shirtSimulationMs = shirtSimulationMs;
				t.shirtMeshMs = shirtMeshMs;
			t.skinLinkDebug = skinLinkDebug;
			}
		}
	};
}

namespace Rococo::Animatrix
{
	IClothStage* CreateClothStage(Platform& platform)
	{
		return new ClothStage(platform);
	}
}
