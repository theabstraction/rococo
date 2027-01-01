// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Braid Editor stage for rococo.animatrix: a standalone 3D display of interwoven vertical tubes rising from a base,
// with an orbit camera, right-hand interweave controls, and the left-hand hair card texture generator applied to the tubes.

#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.maths.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <rococo.strings.h>
#include <rococo.time.h>
#include <components/rococo.components.body.h>
#include <RAL/RAL.h>
#include <math.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Components;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;

namespace Rococo::Animatrix
{
	namespace
	{
		constexpr cstr BRAID_FLOOR_MESH = "animatrix.braid.floor";
		constexpr cstr BRAID_BASE_MESH = "animatrix.braid.base";
		constexpr cstr BRAID_TUBES_MESH = "animatrix.braid.tubes";

		constexpr float TWO_PI_F = 6.28318530f;

		constexpr float FLOOR_HALF_SPAN = 1.2f;       // Metres, half-width of the dark floor grid
		constexpr int32 FLOOR_CELLS = 12;             // Grid squares across the floor
		constexpr float BASE_HEIGHT = 0.012f;         // Metres, thickness of the circular pedestal under the tubes
		constexpr int32 BASE_SEGMENTS = 32;           // Sides around the circular pedestal

		constexpr float DRAG_DEGREES_PER_PIXEL = 0.35f;
		constexpr float MIN_PITCH_DEG = -80.0f;
		constexpr float MAX_PITCH_DEG = 80.0f;
		constexpr float MIN_VIEW_DISTANCE = 0.15f;    // Metres, closest orbit distance
		constexpr float MAX_VIEW_DISTANCE = 4.0f;     // Metres, farthest orbit distance
		constexpr float CAMERA_NEAR_PLANE = 0.02f;
		constexpr float CAMERA_FAR_PLANE = 50.0f;

		constexpr int32 MIN_STRAND_COUNT = 2;
		constexpr int32 MAX_STRAND_COUNT = 8;
		constexpr int32 MIN_LENGTH_SEGMENTS = 16;
		constexpr int32 MAX_LENGTH_SEGMENTS = 240;
		constexpr int32 MIN_RADIAL_SEGMENTS = 6;
		constexpr int32 MAX_RADIAL_SEGMENTS = 24;

		constexpr float MIN_CROSSING_PITCH = 0.02f;   // Metres per full interweave cycle
		constexpr float MAX_CROSSING_PITCH = 0.25f;
		constexpr float MIN_LATERAL_SPREAD = 0.005f;  // Metres, horizontal half-amplitude
		constexpr float MAX_LATERAL_SPREAD = 0.080f;
		constexpr float MIN_TUBE_RADIUS = 0.003f;     // Metres
		constexpr float MAX_TUBE_RADIUS = 0.035f;
		constexpr float MIN_TOTAL_LENGTH = 0.10f;     // Metres
		constexpr float MAX_TOTAL_LENGTH = 1.20f;

		// Distinct muted strand colours for flat-shaded interweave inspection before applying a hair strip texture
		const RGBAb STRAND_PALETTE[MAX_STRAND_COUNT] =
		{
			RGBAb(196, 146, 98, 255),
			RGBAb(152, 110, 74, 255),
			RGBAb(224, 184, 134, 255),
			RGBAb(126, 92, 64, 255),
			RGBAb(176, 138, 108, 255),
			RGBAb(210, 162, 112, 255),
			RGBAb(140, 118, 96, 255),
			RGBAb(188, 158, 128, 255)
		};

		constexpr float PLAIT_RATIO_AT_ZERO = 1.00f;        // Strand width-to-thickness ratio when Tightness is 0: a round bundle
		constexpr float PLAIT_RATIO_CAP = 1.60f;            // Strand width-to-thickness ratio when Tightness is 1, the flattest a plait bundle gets
		constexpr float PLAIT_ROUNDNESS_RESTORE = 0.65f;    // Fraction of contact compression undone for fully round bundles, less for flatter ones
		constexpr float PLAIT_WIDE_OF_SPREAD = 0.58f;       // Wide half-axis of a strand, as a fraction of the lateral spread, so neighbouring strands meet
		constexpr float PLAIT_CONTACT_TOLERANCE = 0.88f;    // Contact squash, as a fraction of the depth gap. Below 1 the crossing strands compress into each other
		constexpr float PLAIT_SPREAD_OF_WIDTH = 0.50f;      // Default lateral spread as a fraction of the bundle width (2 * tube radius). Half the bundle width puts neighbouring bundles in contact
		constexpr float PLAIT_PITCH_OF_WIDTH = 4.0f;        // Default crossing pitch as a multiple of the bundle width. Pitch is the height of one full figure-eight cycle
		constexpr float PLAIT_LOBE_CENTRE_WIDE = 0.92f;     // Wide-axis scale where a strand crosses the middle and tucks under its neighbour
		constexpr float PLAIT_LOBE_OUTER_WIDE = 0.28f;      // Extra wide-axis scale added toward the outside, so the exposed lobe widens
		constexpr float PLAIT_LOBE_EDGE_PINCH = 0.10f;      // Fraction of the wide axis removed at the lateral edge, where the bundle folds under
		constexpr float PLAIT_LOBE_EDGE_ROUND = 0.70f;      // Fraction of the way the thin axis is restored toward the wide axis at that fold, so the fold is rounded
		constexpr float PLAIT_LOBE_OUTWARD_START = 0.05f;   // Lateral fraction, |x| / spread, where the lobe starts widening toward the outside
		constexpr float PLAIT_LOBE_OUTWARD_END = 0.82f;     // Lateral fraction where the lobe reaches its full outer width
		constexpr float PLAIT_LOBE_EDGE_START = 0.86f;      // Lateral fraction where the edge fold starts to pinch and round
		constexpr float PLAIT_SPREAD_SLIDER_DEFAULT = 0.010f; // Lateral spread slider value that means the derived default
		constexpr float PLAIT_PITCH_SLIDER_DEFAULT = 0.08f;   // Crossing pitch slider value that means the derived default
		constexpr int32 BRAID_DENSE_SAMPLES = 4096;          // Dense centreline samples used to place the rendered samples by arc length and curvature
		constexpr float BRAID_CURVATURE_WEIGHT = 0.012f;   // Metres. Curvature weight, so samples bunch where the centreline turns
		constexpr float PLAIT_MIN_THIN = 0.0004f;           // Metres, smallest thin half-axis after contact squash
		constexpr float PLAIT_DEPTH_RATIO_ROUND = 0.50f;    // Depth swing as a fraction of the lateral swing when Flatness is 0, the earlier braid
		constexpr float PLAIT_DEPTH_RATIO_FLAT = 0.08f;     // Depth swing as a fraction of the lateral swing when Flatness is 1
		constexpr float PLAIT_SECTION_DEPTH_FLAT = 0.55f;   // Fraction of the front-to-back half-thickness kept when Flatness is 1, so flat plaits have flatter bundles too
		constexpr float PLAIT_FILL_OF_SPREAD = 1.00f;       // Least wide half-axis of a plait bundle, as a fraction of the lateral spread at that height, so taper cannot open gaps toward the tip
		constexpr float PLAIT_TUCK_WIDEN = 0.12f;           // Extra wide-axis fraction where a strand crosses the middle and tucks under its neighbour
		constexpr float PLAIT_CROSS_LATERAL_NEAR = 0.35f;   // Lateral centre separation, in wide half-axes, within which two bundles fully overlap at a crossing
		constexpr float PLAIT_CROSS_LATERAL_FAR = 1.30f;    // Lateral centre separation, in wide half-axes, beyond which two bundles no longer overlap
		constexpr float PLAIT_CROSS_DEPTH_NEAR = 0.25f;     // Depth separation of the centres, in thin half-axes, below which neither bundle is clearly over the other
		constexpr float PLAIT_CROSS_DEPTH_FAR = 0.90f;      // Depth separation of the centres, in thin half-axes, from which one bundle is fully over the other

		// Front-to-back swing of a plait strand, as a fraction of its sideways swing. Lower Flatness keeps the earlier, rounder braid
		inline float PlaitDepthRatioFor(float flatness)
		{
			const float f = clamp(flatness, 0.0f, 1.0f);
			return PLAIT_DEPTH_RATIO_ROUND + (PLAIT_DEPTH_RATIO_FLAT - PLAIT_DEPTH_RATIO_ROUND) * f;
		}

		// Scale on the front-to-back half-thickness of a plait bundle for the Flatness slider
		inline float PlaitSectionDepthScale(float flatness)
		{
			return 1.0f + (PLAIT_SECTION_DEPTH_FLAT - 1.0f) * clamp(flatness, 0.0f, 1.0f);
		}
		constexpr float FISHTAIL_CROSS_POWER = 0.62f;       // Below 1, so a fishtail strand stays near its side and crosses the middle quickly

		inline bool IsPlaitPattern(EBraidPattern pattern)
		{
			return pattern != EBraidPattern::Rope;
		}

		// Smooth 0 to 1 ramp between edge0 and edge1
		inline float SmoothBand(float edge0, float edge1, float x)
		{
			const float span = edge1 - edge0;
			const float u = span > 1.0e-8f ? clamp((x - edge0) / span, 0.0f, 1.0f) : (x >= edge1 ? 1.0f : 0.0f);
			return u * u * (3.0f - 2.0f * u);
		}

		inline float PlaitFlattenRatio(float tightness)
		{
			return PLAIT_RATIO_AT_ZERO + (PLAIT_RATIO_CAP - PLAIT_RATIO_AT_ZERO) * clamp(tightness, 0.0f, 1.0f);
		}

		// Evaluates the 3D centreline position of strand k (0 .. strandCount-1) at height z (0 .. totalLength)
		inline Vec3 EvalStrandPoint(const BraidEditorSettings& s, int32 k, float z, float t)
		{
			const int32 N = s.strandCount;
			const float invN = 1.0f / (float)N;
			const float phi = TWO_PI_F * z / s.crossingPitch;
			// Narrow the lateral spread gently toward the tip so tapered tubes stay snug rather than drifting apart
			const float spreadAtZ = s.lateralSpread * (1.0f - 0.50f * s.taper * t);
			const float depthAmp = spreadAtZ * PlaitDepthRatioFor(s.flatness);

			float x = 0.0f;
			float y = 0.0f;

			switch (s.pattern)
			{
			case EBraidPattern::Plain:
			case EBraidPattern::Round4:
			{
				// Figure-eight in plan: x = W sin(theta) across the width, y = D sin(2 theta) front to back.
				// Strands are one Nth of a cycle apart, so the outer strand crosses over the middle from alternating sides.
				const float theta = phi + (float)k * (TWO_PI_F * invN);
				x = spreadAtZ * sinf(theta);
				y = depthAmp * sinf(2.0f * theta);
				break;
			}
			case EBraidPattern::Fishtail:
			{
				// Same figure-eight, with the lateral swing sharpened so each strand stays toward one side and crosses the middle quickly.
				const float theta = phi + (float)k * (TWO_PI_F * invN);
				const float sTheta = sinf(theta);
				const float shaped = (sTheta < 0.0f ? -1.0f : 1.0f) * powf(fabsf(sTheta), FISHTAIL_CROSS_POWER);
				x = spreadAtZ * shaped;
				y = depthAmp * sinf(2.0f * theta);
				break;
			}
			case EBraidPattern::Rope:
			default:
			{
				const float angle = phi + (float)k * (TWO_PI_F * invN);
				const float rad = spreadAtZ * (1.0f - 0.35f * s.tightness);
				x = rad * cosf(angle);
				y = rad * sinf(angle);
				break;
			}
			}

			return Vec3{ x, y, z };
		}

		class BraidStage final : public IBraidStage
		{
			Platform& platform;
			AnimatrixConfig config;
			bool isActive = false;

			ROID floorId{};
			ROID baseId{};
			ROID tubesId{};

			BraidEditorSettings settings{};
			HairCardSettings cardSettings{};
			AutoFree<IHairCardTextures> cardTextures;
			bool textureApplied = false;

			// Orbit camera state
			Vec3 focusPoint{ 0.0f, 0.0f, 0.25f };
			Degrees viewYaw{ -35.0f };
			Degrees viewPitch{ 12.0f };
			float viewDistance = 0.72f;

			// Reusable scratch buffers so Debug rebuilds avoid repeated heap churn
			std::vector<Vec3> centres;
			std::vector<Vec3> tangents;
			std::vector<Vec3> normals;
			std::vector<Vec3> binormals;
			std::vector<Vec3> allCentres;
			std::vector<float> sampleT;
			std::vector<float> sectionWide;
			std::vector<float> sectionThin;
			std::vector<float> sectionScratch;
			std::vector<float> denseWeight;
			std::vector<HairFibreSample> fibreSamples;
			std::vector<HairFibreDesc> fibreDescs;
			int32 fibreCount = 0;
			int32 fibreSampleCount = 0;
			int32 fibreBundleCount = 0;
			float fibreBuildMs = 0.0f;
			float maxStrandAngleDeg = 0.0f;
			std::vector<ObjectVertex> prevRing;
			std::vector<ObjectVertex> curRing;

			int32 triangleCount = 0;
			int32 vertexCount = 0;
			float lastRebuildMs = 0.0f;
			HString status{ "Ready" };

			void Deprecate(ROID& id)
			{
				if (id && platform.world.ECS.IsActive(id))
				{
					platform.world.ECS.Deprecate(id);
				}
				id = ROID();
			}

			ROID CreateBodyEntity(cstr meshName)
			{
				ROID id = platform.world.ECS.NewROID();
				auto body = API::ForIBodyComponent::Add(id);
				body->SetModelMatrix(Matrix4x4::Identity());
				body->SetScale(Vec3{ 1.0f, 1.0f, 1.0f });
				body->SetMeshByName(to_fstring(meshName));
				return id;
			}

			void ClampSettings()
			{
				settings.strandCount = clamp(settings.strandCount, MIN_STRAND_COUNT, MAX_STRAND_COUNT);
				settings.crossingPitch = clamp(settings.crossingPitch, MIN_CROSSING_PITCH, MAX_CROSSING_PITCH);
				settings.lateralSpread = clamp(settings.lateralSpread, MIN_LATERAL_SPREAD, MAX_LATERAL_SPREAD);
				settings.tubeRadius = clamp(settings.tubeRadius, MIN_TUBE_RADIUS, MAX_TUBE_RADIUS);
				settings.taper = clamp(settings.taper, 0.0f, 0.95f);
				settings.tightness = clamp(settings.tightness, 0.0f, 1.0f);
				settings.totalLength = clamp(settings.totalLength, MIN_TOTAL_LENGTH, MAX_TOTAL_LENGTH);
				settings.lengthSegments = clamp(settings.lengthSegments, MIN_LENGTH_SEGMENTS, MAX_LENGTH_SEGMENTS);
				settings.radialSegments = clamp(settings.radialSegments, MIN_RADIAL_SEGMENTS, MAX_RADIAL_SEGMENTS);
				settings.fibresPerBundle = clamp(settings.fibresPerBundle, 50, 5000);
				settings.strays = clamp(settings.strays, 0.0f, 1.0f);
				settings.clumps = clamp(settings.clumps, 10, 20);
				settings.clumpTightness = clamp(settings.clumpTightness, 0.0f, 1.0f);
				settings.flatness = clamp(settings.flatness, 0.0f, 1.0f);
			}

			void BuildFloorMesh()
			{
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(BRAID_FLOOR_MESH));

				const float step = (2.0f * FLOOR_HALF_SPAN) / (float)FLOOR_CELLS;
				for (int32 ix = 0; ix < FLOOR_CELLS; ix++)
				{
					for (int32 iy = 0; iy < FLOOR_CELLS; iy++)
					{
						const float x0 = -FLOOR_HALF_SPAN + (float)ix * step;
						const float y0 = -FLOOR_HALF_SPAN + (float)iy * step;
						const float x1 = x0 + step;
						const float y1 = y0 + step;
						const bool light = ((ix + iy) & 1) == 0;
						const RGBAb col = light ? RGBAb(42, 46, 54, 255) : RGBAb(32, 36, 42, 255);
						const MaterialVertexData mat = MaterialVertexData::Untextured(col, 0.08f);
						auto mk = [&](float x, float y)
						{
							ObjectVertex v{};
							v.position = Vec3{ x, y, -BASE_HEIGHT };
							v.normal = Vec3{ 0.0f, 0.0f, 1.0f };
							v.uv = Vec2{ 0.0f, 0.0f };
							v.material = mat;
							return v;
						};
						ObjectVertex a = mk(x0, y0);
						ObjectVertex b = mk(x1, y0);
						ObjectVertex c = mk(x1, y1);
						ObjectVertex d = mk(x0, y1);
						mb.AddTriangle(a, c, b);
						mb.AddTriangle(a, d, c);
					}
				}
				mb.End(false, false);
				mb.SetShadowCasting(to_fstring(BRAID_FLOOR_MESH), false);
			}

			void BuildBaseMesh()
			{
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(BRAID_BASE_MESH));

				const float radius = max(0.05f, settings.lateralSpread + settings.tubeRadius * 2.2f);
				const MaterialVertexData topMat = MaterialVertexData::Untextured(RGBAb(64, 70, 82, 255), 0.18f);
				const MaterialVertexData sideMat = MaterialVertexData::Untextured(RGBAb(50, 56, 66, 255), 0.15f);

				ObjectVertex centre{};
				centre.position = Vec3{ 0.0f, 0.0f, 0.0f };
				centre.normal = Vec3{ 0.0f, 0.0f, 1.0f };
				centre.uv = Vec2{ 0.5f, 0.5f };
				centre.material = topMat;

				for (int32 i = 0; i < BASE_SEGMENTS; i++)
				{
					const float a0 = TWO_PI_F * (float)i / (float)BASE_SEGMENTS;
					const float a1 = TWO_PI_F * (float)(i + 1) / (float)BASE_SEGMENTS;
					const float c0 = cosf(a0), s0 = sinf(a0);
					const float c1 = cosf(a1), s1 = sinf(a1);

					ObjectVertex t0{};
					t0.position = Vec3{ radius * c0, radius * s0, 0.0f };
					t0.normal = Vec3{ 0.0f, 0.0f, 1.0f };
					t0.material = topMat;

					ObjectVertex t1{};
					t1.position = Vec3{ radius * c1, radius * s1, 0.0f };
					t1.normal = Vec3{ 0.0f, 0.0f, 1.0f };
					t1.material = topMat;
					mb.AddTriangle(centre, t1, t0);

					ObjectVertex st0{};
					st0.position = Vec3{ radius * c0, radius * s0, 0.0f };
					st0.normal = Vec3{ c0, s0, 0.0f };
					st0.material = sideMat;

					ObjectVertex st1{};
					st1.position = Vec3{ radius * c1, radius * s1, 0.0f };
					st1.normal = Vec3{ c1, s1, 0.0f };
					st1.material = sideMat;

					ObjectVertex sb0 = st0;
					sb0.position.z = -BASE_HEIGHT;

					ObjectVertex sb1 = st1;
					sb1.position.z = -BASE_HEIGHT;

					mb.AddTriangle(sb0, st1, sb1);
					mb.AddTriangle(sb0, st0, st1);
				}

				mb.End(false, false);
				mb.SetShadowCasting(to_fstring(BRAID_BASE_MESH), false);
			}

			void ApplyTubeSections()
			{
				ID_SYS_MESH meshId{};
				AABB bounds{};
				if (!platform.graphics.meshes.TryGetByName(BRAID_TUBES_MESH, OUT meshId, OUT bounds)) return;
				if (vertexCount <= 0) return;

				if (textureApplied && cardTextures)
				{
					cardTextures->EnsureGenerated(cardSettings);
					RAL::RALMeshSection section{};
					section.firstVertex = 0;
					section.vertexCount = (uint32)vertexCount;
					section.colour = cardTextures->ColourTexture();
					section.hairPalette = cardTextures->PaletteTexture();
					section.normal = cardTextures->NormalTexture();
					section.srmf = cardTextures->SrmfTexture();
					section.hairTangent = cardTextures->TangentTexture();
					section.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cns.clip.hair.scales.ps");
					section.isTwoSided = true;
					section.isAlphaClipped = true;
					section.isHidden = false;
					platform.graphics.renderer.Meshes().SetMeshSections(meshId, &section, 1);
				}
				else
				{
					platform.graphics.renderer.Meshes().SetMeshSections(meshId, nullptr, 0);
				}
			}

			void RebuildTubesMesh()
			{
				const Time::ticks t0 = Time::TickCount();

				const int32 N = settings.strandCount;
				int32 lenSegs = settings.lengthSegments;
				const int32 radSegs = settings.radialSegments;
				const int32 ringStride = radSegs + 1;
				int32 sampleCount = lenSegs + 1;

				centres.resize((size_t)sampleCount);
				tangents.resize((size_t)sampleCount);
				normals.resize((size_t)sampleCount);
				binormals.resize((size_t)sampleCount);
				prevRing.resize((size_t)ringStride);
				curRing.resize((size_t)ringStride);

				Vec3* pCentres = centres.data();
				Vec3* pTangents = tangents.data();
				Vec3* pNormals = normals.data();
				Vec3* pBinormals = binormals.data();
				ObjectVertex* pPrev = prevRing.data();
				ObjectVertex* pCur = curRing.data();

				// Precompute unit circle for the radial cross-section once per rebuild
				float ringCos[MAX_RADIAL_SEGMENTS + 1] = {};
				float ringSin[MAX_RADIAL_SEGMENTS + 1] = {};
				const float invRadSegs = 1.0f / (float)radSegs;
				for (int32 j = 0; j <= radSegs; j++)
				{
					const float a = TWO_PI_F * (float)j * invRadSegs;
					ringCos[j] = cosf(a);
					ringSin[j] = sinf(a);
				}

				const bool plait = IsPlaitPattern(settings.pattern);
				const float flatMajor = plait ? 1.0f : (1.0f + 0.15f * settings.tightness);
				const float flatMinor = plait ? 1.0f : (1.0f - 0.25f * settings.tightness);
				const float flattenRatio = PlaitFlattenRatio(settings.tightness);

				// Spread and pitch sliders are multipliers on values derived from the strand width.
				// At the slider defaults, spread is 0.50 of the bundle width and pitch is 5.2 times the bundle width.
				// The bundle is then about half the overall braid width, and the shorter pitch gives more crossings per length.
				// Pitch is one full figure-eight cycle, so a strand crosses the centre twice per pitch.
				BraidEditorSettings path = settings;
				if (plait)
				{
					const float bundleWidth = 2.0f * max(0.0005f, settings.tubeRadius);
					path.lateralSpread = (settings.lateralSpread / PLAIT_SPREAD_SLIDER_DEFAULT) * PLAIT_SPREAD_OF_WIDTH * bundleWidth;
					path.crossingPitch = (settings.crossingPitch / PLAIT_PITCH_SLIDER_DEFAULT) * PLAIT_PITCH_OF_WIDTH * bundleWidth;
					path.lateralSpread = max(0.0005f, path.lateralSpread);
					path.crossingPitch = max(0.002f, path.crossingPitch);
					const float cycles = settings.totalLength / path.crossingPitch;
					const int32 needed = (int32)(cycles * 64.0f + 0.5f);
					lenSegs = min(2048, max(lenSegs, needed));
					sampleCount = lenSegs + 1;
					centres.resize((size_t)sampleCount);
					tangents.resize((size_t)sampleCount);
					normals.resize((size_t)sampleCount);
					binormals.resize((size_t)sampleCount);
					pCentres = centres.data();
					pTangents = tangents.data();
					pNormals = normals.data();
					pBinormals = binormals.data();
				}

				sampleT.resize((size_t)sampleCount);
				float* pSampleT = sampleT.data();
				{
					const int32 dense = BRAID_DENSE_SAMPLES;
					denseWeight.resize((size_t)dense + 1);
					float* pWeight = denseWeight.data();
					pWeight[0] = 0.0f;
					Vec3 prev{};
					Vec3 prevTan{};
					bool havePrev = false;
					bool haveTan = false;
					for (int32 j = 0; j <= dense; j++)
					{
						const float td = (float)j / (float)dense;
						const float zd = td * settings.totalLength;
						Vec3 pos = EvalStrandPoint(path, 0, zd, td);
						float kappa = 0.0f;
						if (havePrev)
						{
							const Vec3 d = pos - prev;
							const float ds = Length(d);
							const Vec3 tan = NormalizeOr(d, Vec3{ 0.0f, 0.0f, 1.0f });
							if (haveTan && ds > 1.0e-8f)
							{
								const float c = clamp(Dot(prevTan, tan), -1.0f, 1.0f);
								kappa = acosf(c) / ds;
							}
							// Other strands share the same curve up to a phase, so strand 0 is enough for the shared sample grid
							pWeight[j] = pWeight[j - 1] + ds * (1.0f + kappa * BRAID_CURVATURE_WEIGHT * 40.0f);
							prevTan = tan;
							haveTan = true;
						}
						prev = pos;
						havePrev = true;
					}
					const float totalW = pWeight[dense];
					int32 cursor = 0;
					for (int32 i = 0; i <= lenSegs; i++)
					{
						const float target = totalW * (float)i / (float)lenSegs;
						while (cursor < dense && pWeight[cursor + 1] < target) cursor++;
						const float w0 = pWeight[cursor];
						const float w1 = pWeight[min(cursor + 1, dense)];
						const float u = (w1 > w0) ? (target - w0) / (w1 - w0) : 0.0f;
						const float td = ((float)cursor + clamp(u, 0.0f, 1.0f)) / (float)dense;
						pSampleT[i] = clamp(td, 0.0f, 1.0f);
					}
					pSampleT[0] = 0.0f;
					pSampleT[lenSegs] = 1.0f;
				}

				if (plait)
				{
					allCentres.resize((size_t)N * (size_t)sampleCount);
				}

				fibreSamples.assign((size_t)N * (size_t)sampleCount, HairFibreSample{});
				fibreSampleCount = sampleCount;
				fibreBundleCount = N;

				if (plait)
				{
					Vec3* pAll = allCentres.data();
					for (int32 strand = 0; strand < N; strand++)
					{
						for (int32 i = 0; i <= lenSegs; i++)
						{
							const float t = pSampleT[i];
							pAll[strand * sampleCount + i] = EvalStrandPoint(path, strand, t * settings.totalLength, t);
						}
					}
				}

				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(BRAID_TUBES_MESH));

				int32 tris = 0;
				for (int32 k = 0; k < N; k++)
				{
					const RGBAb strandCol = STRAND_PALETTE[k % MAX_STRAND_COUNT];
					const MaterialVertexData mat = MaterialVertexData::Untextured(strandCol, 0.25f);

					// 1. Sample centreline points
					for (int32 i = 0; i <= lenSegs; i++)
					{
						const float t = pSampleT[i];
						const float z = t * settings.totalLength;
						pCentres[i] = EvalStrandPoint(path, k, z, t);
					}

					// 2. Unit tangents by central differences (one-sided at ends)
					for (int32 i = 0; i <= lenSegs; i++)
					{
						const Vec3 d = (i == 0)
							? (pCentres[1] - pCentres[0])
							: (i == lenSegs ? (pCentres[lenSegs] - pCentres[lenSegs - 1]) : (pCentres[i + 1] - pCentres[i - 1]));
						pTangents[i] = NormalizeOr(d, Vec3{ 0.0f, 0.0f, 1.0f });
					}

					// 3. Parallel-transport sweep frames (minimal rotation along the curve, no twist flips)
					{
						const Vec3 tStart = pTangents[0];
						Vec3 ref{ 1.0f, 0.0f, 0.0f };
						if (fabsf(Dot(tStart, ref)) > 0.9f) ref = Vec3{ 0.0f, 1.0f, 0.0f };
						Vec3 n0 = NormalizeOr(ref - tStart * Dot(ref, tStart), Vec3{ 1.0f, 0.0f, 0.0f });
						pNormals[0] = n0;
						pBinormals[0] = NormalizeOr(Cross(tStart, n0), Vec3{ 0.0f, 1.0f, 0.0f });
					}

					for (int32 i = 1; i <= lenSegs; i++)
					{
						const Vec3 tPrev = pTangents[i - 1];
						const Vec3 tCur = pTangents[i];
						Vec3 nCur = pNormals[i - 1];
						const Vec3 axis = Cross(tPrev, tCur);
						const float sinA = Length(axis);
						if (sinA > 1.0e-6f)
						{
							const Vec3 axisUnit = axis * (1.0f / sinA);
							const float cosA = clamp(Dot(tPrev, tCur), -1.0f, 1.0f);
							nCur = nCur * cosA + Cross(axisUnit, nCur) * sinA + axisUnit * (Dot(axisUnit, nCur) * (1.0f - cosA));
						}
						nCur = NormalizeOr(nCur - tCur * Dot(nCur, tCur), pNormals[i - 1]);
						pNormals[i] = nCur;
						pBinormals[i] = NormalizeOr(Cross(tCur, nCur), pBinormals[i - 1]);
					}

					// Plait sections are sized before the rings are emitted, so the front-to-back contact thickness can be smoothed along the strand
					if (plait)
					{
						sectionWide.resize((size_t)sampleCount);
						sectionThin.resize((size_t)sampleCount);
						sectionScratch.resize((size_t)sampleCount);
						for (int32 i = 0; i <= lenSegs; i++)
						{
							const float t = pSampleT[i];
							const float rBase = max(0.0005f, settings.tubeRadius * (1.0f - settings.taper * t));
							const Vec3 cPos = pCentres[i];
							const Vec3 tangent = pTangents[i];
							Vec3 nVec = pNormals[i];
							Vec3 bVec = pBinormals[i];

							Vec3 depthAxis{ 0.0f, 1.0f, 0.0f };
							Vec3 across = Cross(depthAxis, tangent);
							if (LengthSq(across) < 1.0e-8f)
							{
								across = nVec;
							}
							Vec3 wideDir = NormalizeOr(across, nVec);
							if (i > 0 && Dot(wideDir, pNormals[i - 1]) < 0.0f)
							{
								wideDir = -wideDir;
							}
							Vec3 thinDir = NormalizeOr(Cross(tangent, wideDir), bVec);
							pNormals[i] = wideDir;
							pBinormals[i] = thinDir;

							const float spreadAtZ = path.lateralSpread * (1.0f - 0.50f * settings.taper * t);
							// Taper shrinks the tube radius faster than the spread, which opened gaps toward the tip. Keep the bundle at least as wide as the spread there
							float wide = max(max(rBase, spreadAtZ * PLAIT_WIDE_OF_SPREAD), spreadAtZ * PLAIT_FILL_OF_SPREAD);
							// Lobe profile: narrower where the strand crosses the middle, wider toward the outside, then a small pinch at the lateral edge
							const float lateral = clamp(fabsf(cPos.x) / max(spreadAtZ, 1.0e-5f), 0.0f, 1.0f);
							const float outward = SmoothBand(PLAIT_LOBE_OUTWARD_START, PLAIT_LOBE_OUTWARD_END, lateral);
							const float edgeFold = SmoothBand(PLAIT_LOBE_EDGE_START, 1.0f, lateral);
							wide *= (PLAIT_LOBE_CENTRE_WIDE + PLAIT_LOBE_OUTER_WIDE * outward) * (1.0f - PLAIT_LOBE_EDGE_PINCH * edgeFold);
							// Tuck: where the strand crosses the middle it passes under its neighbour, so widen it a little there to fill the crossing
							wide *= 1.0f + PLAIT_TUCK_WIDEN * (1.0f - SmoothBand(0.0f, 0.45f, lateral));
							float thin = wide / flattenRatio;
							const Vec3* pAll = allCentres.data();

							for (int32 m = 0; m < N; m++)
							{
								if (m == k) continue;
								const Vec3 delta = pAll[m * sampleCount + i] - cPos;
								const Vec3 deltaPerp = delta - tangent * Dot(delta, tangent);
								const float absLat = fabsf(Dot(deltaPerp, wideDir));
								const float absDep = fabsf(Dot(deltaPerp, thinDir));

								// Close a lateral gap by widening toward the neighbour, faded in over a band so the outline stays continuous
								const float latIn = SmoothBand(wide * 1.7f, wide * 2.3f, absLat);
								const float depNear = 1.0f - SmoothBand(thin * 2.4f, thin * 3.6f, absDep);
								const float gapWeight = latIn * depNear;
								if (gapWeight > 0.0f)
								{
									const float widened = min(absLat * 0.52f, wide * 1.45f);
									wide = wide + (widened - wide) * gapWeight;
								}
							}
							thin = wide / flattenRatio;

							for (int32 m = 0; m < N; m++)
							{
								if (m == k) continue;
								const Vec3 delta = pAll[m * sampleCount + i] - cPos;
								const Vec3 deltaPerp = delta - tangent * Dot(delta, tangent);
								const float absLat = fabsf(Dot(deltaPerp, wideDir));
								const float absDep = fabsf(Dot(deltaPerp, thinDir));

								// Where strands stack front to back, size the thin axis so they meet. The weight ramps across a band instead of switching on at a threshold
								const float stackLat = 1.0f - SmoothBand(wide * 1.25f, wide * 1.9f, absLat);
								const float stackNear = SmoothBand(0.0f, max(thin * 0.35f, 1.0e-5f), absDep);
								const float stackFar = 1.0f - SmoothBand(wide * 1.5f, wide * 2.2f, absDep);
								const float stackWeight = stackLat * stackNear * stackFar;
								if (stackWeight > 0.0f && absDep > 1.0e-5f)
								{
									const float halfGap = 0.5f * absDep;
									const float compress = 1.0f - SmoothBand(thin, thin * 1.25f, halfGap);
									const float scale = compress * PLAIT_CONTACT_TOLERANCE + (1.0f - compress);
									const float target = clamp(halfGap * scale, PLAIT_MIN_THIN, wide);
									thin = thin + (target - thin) * stackWeight;
								}
							}

							sectionWide[(size_t)i] = wide;
							sectionThin[(size_t)i] = thin;
						}

						// Smooth the contact thickness along the strand so neighbouring rings do not step
						for (int32 pass = 0; pass < 3; pass++)
						{
							for (int32 i = 0; i <= lenSegs; i++)
							{
								const float prev = sectionThin[(size_t)max(i - 1, 0)];
								const float here = sectionThin[(size_t)i];
								const float next = sectionThin[(size_t)min(i + 1, lenSegs)];
								sectionScratch[(size_t)i] = 0.25f * prev + 0.5f * here + 0.25f * next;
							}
							sectionThin.swap(sectionScratch);
						}

						// Contact otherwise sets most of the thickness on its own. Rounder settings restore some thickness along the whole strand
						const float restore = PLAIT_ROUNDNESS_RESTORE * (PLAIT_RATIO_CAP - flattenRatio) / (PLAIT_RATIO_CAP - PLAIT_RATIO_AT_ZERO);
						const float* pWide = sectionWide.data();
						float* pThin = sectionThin.data();
						for (int32 i = 0; i <= lenSegs; i++)
						{
							const float thin = pThin[i];
							const float roundThin = max(thin, pWide[i]);
							pThin[i] = thin + (roundThin - thin) * restore;
						}

						// At each lateral edge the bundle turns under, so round that fold after contact has set the thickness
						for (int32 i = 0; i <= lenSegs; i++)
						{
							const float t = pSampleT[i];
							const float spreadAtZ = path.lateralSpread * (1.0f - 0.50f * settings.taper * t);
							const float lateral = clamp(fabsf(pCentres[i].x) / max(spreadAtZ, 1.0e-5f), 0.0f, 1.0f);
							const float edgeFold = SmoothBand(PLAIT_LOBE_EDGE_START, 1.0f, lateral);
							if (edgeFold > 0.0f)
							{
								const float wide = pWide[i];
								const float thin = pThin[i];
								const float roundThin = max(thin, wide);
								pThin[i] = thin + (roundThin - thin) * (PLAIT_LOBE_EDGE_ROUND * edgeFold);
							}
						}

						// Flatness also flattens the bundle section front to back, so the plait is wider than it is deep
						{
							const float depthScale = PlaitSectionDepthScale(settings.flatness);
							float* pThinFlat = sectionThin.data();
							for (int32 i = 0; i <= lenSegs; i++)
							{
								pThinFlat[i] = max(PLAIT_MIN_THIN, pThinFlat[i] * depthScale);
							}
						}
					}

					// Rococo front faces are clockwise seen from outside: Cross(b - a, c - a) points against the outward normal.
					// 4. Emit swept rings and side quads
					for (int32 i = 0; i <= lenSegs; i++)
					{
						const float t = pSampleT[i];
						const float rBase = max(0.0005f, settings.tubeRadius * (1.0f - settings.taper * t));
						float rN = rBase * flatMajor;
						float rB = rBase * flatMinor;
						const Vec3 cPos = pCentres[i];
						Vec3 nVec = pNormals[i];
						Vec3 bVec = pBinormals[i];

						if (plait)
						{
							// The strand-following frame and the smoothed section were prepared above
							nVec = pNormals[i];
							bVec = pBinormals[i];
							rN = sectionWide[(size_t)i];
							rB = sectionThin[(size_t)i];
						}

						{
							HairFibreSample& fs = fibreSamples[(size_t)k * (size_t)sampleCount + (size_t)i];
							fs.centre = cPos;
							fs.radiusN = rN;
							fs.normal = nVec;
							fs.radiusB = rB;
							fs.binormal = bVec;
							fs.pad0 = 0.0f;
							fs.tangent = pTangents[i];
							fs.pad1 = 0.0f;
						}
						// A tapering tube leans inward like a cone, so its outward lighting normal tilts toward the tip
						const float taperSlope = settings.tubeRadius * (1.0f - settings.taper * t) > 0.0005f
							? settings.tubeRadius * settings.taper / settings.totalLength : 0.0f;

						for (int32 j = 0; j <= radSegs; j++)
						{
							const float cs = ringCos[j];
							const float sn = ringSin[j];
							const Vec3 offset = nVec * (rN * cs) + bVec * (rB * sn);
							const Vec3 radialGradient = nVec * (cs / max(1.0e-4f, rN)) + bVec * (sn / max(1.0e-4f, rB));
							const Vec3 outNormal = NormalizeOr(radialGradient + pTangents[i] * (taperSlope / rBase), nVec);

							ObjectVertex& v = pCur[j];
							v = ObjectVertex{};
							v.position = cPos + offset;
							v.normal = outNormal;
							v.uv = Vec2{ (float)j * invRadSegs, t };
							v.material = mat;
						}

						if (i == 0)
						{
							// Bottom cap facing downward (-T[0])
							ObjectVertex capCentre{};
							capCentre.position = cPos;
							capCentre.normal = -pTangents[0];
							capCentre.uv = Vec2{ 0.5f, 0.0f };
							capCentre.material = mat;
							for (int32 j = 0; j < radSegs; j++)
							{
								ObjectVertex a = pCur[j];
								ObjectVertex b = pCur[j + 1];
								a.normal = capCentre.normal;
								b.normal = capCentre.normal;
								mb.AddTriangle(capCentre, a, b);
								tris++;
							}
						}
						else
						{
							for (int32 j = 0; j < radSegs; j++)
							{
								const ObjectVertex& a = pPrev[j];
								const ObjectVertex& b = pPrev[j + 1];
								const ObjectVertex& d = pCur[j];
								const ObjectVertex& e = pCur[j + 1];
								mb.AddTriangle(a, e, b);
								mb.AddTriangle(a, d, e);
								tris += 2;
							}
						}

						if (i == lenSegs)
						{
							// Top cap facing upward (+T[lenSegs])
							ObjectVertex capCentre{};
							capCentre.position = cPos;
							capCentre.normal = pTangents[lenSegs];
							capCentre.uv = Vec2{ 0.5f, 1.0f };
							capCentre.material = mat;
							for (int32 j = 0; j < radSegs; j++)
							{
								ObjectVertex a = pCur[j];
								ObjectVertex b = pCur[j + 1];
								a.normal = capCentre.normal;
								b.normal = capCentre.normal;
								mb.AddTriangle(capCentre, b, a);
								tris++;
							}
						}

						std::swap(pPrev, pCur);
					}
				}

				// Plait crossings, for the fibre vertex shader. pad0 is a signed weight, -1 to 1: its size is how strongly this bundle
				// overlaps another front to back, and its sign says which side of that neighbour this bundle lies on (+1 on the +y side).
				// The weight falls smoothly with the lateral separation of the centres, which grows with the distance from the crossing along the phase.
				// pad1 is 1 for a plait, so the shader leaves rope braids alone. The shader decides from the eye which side is behind
				if (IsPlaitPattern(settings.pattern) && !fibreSamples.empty() && sectionWide.size() >= (size_t)sampleCount && sectionThin.size() >= (size_t)sampleCount)
				{
					for (int32 k = 0; k < N; k++)
					{
						for (int32 i = 0; i < sampleCount; i++)
						{
							HairFibreSample& fs = fibreSamples[(size_t)k * (size_t)sampleCount + (size_t)i];
							const float wide = max(sectionWide[(size_t)i], 0.0005f);
							const float thin = max(sectionThin[(size_t)i], 0.0002f);
							float best = 0.0f;
							for (int32 m = 0; m < N; m++)
							{
								if (m == k) continue;
								const HairFibreSample& other = fibreSamples[(size_t)m * (size_t)sampleCount + (size_t)i];
								const float lateral = fabsf(other.centre.x - fs.centre.x);
								const float depth = fs.centre.y - other.centre.y;
								const float overlap = 1.0f - SmoothBand(PLAIT_CROSS_LATERAL_NEAR * wide, PLAIT_CROSS_LATERAL_FAR * wide, lateral);
								const float stacked = SmoothBand(PLAIT_CROSS_DEPTH_NEAR * thin, PLAIT_CROSS_DEPTH_FAR * thin, fabsf(depth));
								const float w = overlap * stacked;
								if (w > fabsf(best)) best = depth >= 0.0f ? w : -w;
							}
							fs.pad0 = best;
							fs.pad1 = 1.0f;
						}
					}
				}

				mb.End(false, false);
				mb.SetShadowCasting(to_fstring(BRAID_TUBES_MESH), true);

				// Strands are phase shifts of one curve, so the last strand's tangents give the maximum angle from the braid axis
				maxStrandAngleDeg = 0.0f;
				for (int32 i = 0; i <= lenSegs; i++)
				{
					const Vec3 tangent = pTangents[i];
					const float along = clamp(fabsf(tangent.z), 0.0f, 1.0f);
					const float angle = acosf(along) * (180.0f / 3.14159265f);
					if (angle > maxStrandAngleDeg) maxStrandAngleDeg = angle;
				}

				triangleCount = tris;
				vertexCount = tris * 3;
				ApplyTubeSections();
				RebuildFibres();

				if (!tubesId || !platform.world.ECS.IsActive(tubesId))
				{
					tubesId = CreateBodyEntity(BRAID_TUBES_MESH);
				}
				else if (auto body = API::ForIBodyComponent::Get(tubesId))
				{
					body->SetMeshByName(to_fstring(BRAID_TUBES_MESH));
				}

				const Time::ticks t1 = Time::TickCount();
				const Time::ticks hz = Time::TickHz();
				lastRebuildMs = hz > 0 ? (float)(t1 - t0) * 1000.0f / (float)hz : 0.0f;

				char buf[160] = {};
				SafeFormat(buf, "%d strands, %d tris (%.2f ms)%s",
					settings.strandCount,
					triangleCount,
					lastRebuildMs,
					textureApplied ? " | hair strip applied" : " | flat");
				status = buf;
			}

			static float FibreHash01(uint32 x)
			{
				x ^= x >> 16;
				x *= 0x7feb352du;
				x ^= x >> 15;
				x *= 0x846ca68bu;
				x ^= x >> 16;
				return (float)(x & 0x00FFFFFFu) / 16777215.0f;
			}

			void RebuildFibres()
			{
				const Time::ticks t0 = Time::TickCount();
				const int32 perBundle = clamp(settings.fibresPerBundle, 50, 5000);
				const int32 bundles = max(1, fibreBundleCount);
				fibreCount = perBundle * bundles;
				fibreDescs.resize((size_t)fibreCount);
				HairFibreDesc* out = fibreDescs.data();

				const float golden = 2.39996322973f;
				int32 written = 0;
				for (int32 bundle = 0; bundle < bundles; bundle++)
				{
					for (int32 i = 0; i < perBundle; i++)
					{
						const float radius = sqrtf(((float)i + 0.5f) / (float)perBundle);
						const float angle = (float)i * golden + (float)bundle * 0.37f;
						HairFibreDesc& f = out[written++];
						f.bundle = (uint32)bundle;
						f.offsetN = radius * cosf(angle);
						f.offsetB = radius * sinf(angle);
						const uint32 key = (uint32)(bundle * 10007 + i * 9176 + 17);
						f.seed = FibreHash01(key);
						f.variation = FibreHash01(key + 91u);
						f.shade = FibreHash01(key + 173u);
						f.fly = FibreHash01(key + 311u);
						const float strayPick = FibreHash01(key + 509u);
						float stray = 0.0f;
						if (strayPick < 0.03f)
						{
							stray = (radius > 0.82f && FibreHash01(key + 701u) > 0.45f) ? 2.0f : 1.0f;
						}

						// Nearest stratified clump centre on the bundle ellipse. The vertex shader rebuilds the same centres from the clump count
						const int32 clumpCount = clamp(settings.clumps, 10, 20);
						int32 nearest = 0;
						float best = 1.0e9f;
						for (int32 c = 0; c < clumpCount; c++)
						{
							const float cr = sqrtf(((float)c + 0.5f) / (float)clumpCount);
							const float ca = (float)c * golden + (float)bundle * 0.61f;
							const float dn = f.offsetN - cr * cosf(ca);
							const float db = f.offsetB - cr * sinf(ca);
							const float d2 = dn * dn + db * db;
							if (d2 < best)
							{
								best = d2;
								nearest = c;
							}
						}
						// pad stores the stray kind in 0, 1 or 2, plus 4 times the clump index
						f.pad = stray + 4.0f * (float)nearest;
					}
				}

				UploadFibres();

				const Time::ticks t1 = Time::TickCount();
				const Time::ticks hz = Time::TickHz();
				fibreBuildMs = hz > 0 ? (float)(t1 - t0) * 1000.0f / (float)hz : 0.0f;
			}

			static Vec4 ColourToVec4(RGBAb c)
			{
				return Vec4{ c.red / 255.0f, c.green / 255.0f, c.blue / 255.0f, 1.0f };
			}

			void UploadFibres()
			{
				IHairFibreRenderer* fibres = platform.graphics.renderer.HairFibres();
				if (!fibres) return;
				if (!isActive || !settings.showFibres || fibreCount <= 0 || fibreSamples.empty())
				{
					fibres->SetVisible(false);
					return;
				}

				HairFibreDrawParams params{};
				params.sampleCount = (uint32)fibreSampleCount;
				params.lengthSegments = (uint32)max(1, fibreSampleCount - 1);
				params.fibreCount = (uint32)fibreCount;
				params.bundleCount = (uint32)fibreBundleCount;
				params.ribbonHalfWidth = 0.00004f; // 0.08 mm wide ribbon
				params.noiseMetres = 0.00025f;
				params.twistTurns = 0.12f;
				params.flyMetres = 0.0010f; // Metres, tip flyaway of ordinary fibres, kept within about 1 mm
				params.rootColour = ColourToVec4(cardSettings.rootColour);
				params.tipColour = ColourToVec4(cardSettings.tipColour);
				params.variationColour = ColourToVec4(cardSettings.variationColour);
				params.strays = clamp(settings.strays, 0.0f, 1.0f);
				params.pad0 = (float)clamp(settings.clumps, 10, 20); // Clumps per bundle
				params.pad1 = clamp(settings.clumpTightness, 0.0f, 1.0f); // Pull of each fibre toward its clump centre
				params.pad2 = 0.0f; // 0 draws the generator view with alpha blended fibre edges. 1 keeps the opaque dithered path for a later bake
				fibres->Upload(fibreSamples.data(), (int32)fibreSamples.size(), fibreDescs.data(), fibreCount, params);
			}

			void RebuildSceneList()
			{
				if (!isActive) return;
				auto& sb = platform.graphics.scene.Builder();
				sb.Clear();
				if (floorId) sb.AddStatics(floorId);
				if (baseId) sb.AddStatics(baseId);
				if (tubesId && !settings.showFibres) sb.AddDynamicObject(tubesId);
			}

			Vec3 OrbitOffset() const
			{
				const Radians y = viewYaw.ToRadians();
				const Radians p = viewPitch.ToRadians();
				const float cp = Cos(p);
				return Vec3{ viewDistance * cp * Cos(y), viewDistance * cp * Sin(y), viewDistance * Sin(p) };
			}

			void UpdateCamera()
			{
				const Vec3 eye = focusPoint + OrbitOffset();
				const Vec3 forward = NormalizeOr(focusPoint - eye, Vec3{ 1.0f, 0.0f, 0.0f });
				const Vec3 right = NormalizeOr(Cross(forward, Vec3{ 0.0f, 0.0f, 1.0f }), Vec3{ 0.0f, -1.0f, 0.0f });
				const Vec3 up = Cross(right, forward);
				const Vec3 back = -forward;

				Matrix4x4 rotation = Matrix4x4::Identity();
				rotation.row0 = Vec4{ right.x, up.x, back.x, 0.0f };
				rotation.row1 = Vec4{ right.y, up.y, back.y, 0.0f };
				rotation.row2 = Vec4{ right.z, up.z, back.z, 0.0f };

				Quat q{};
				Matrix4x4::GetRotationQuat(rotation, q);

				auto& camera = platform.graphics.camera;
				camera.SetRHProjection(config.stage.cameraFov, CAMERA_NEAR_PLANE, CAMERA_FAR_PLANE);
				camera.SetPosition(eye);
				camera.SetOrientation(q);
			}

			Vec3 PlaceLight(cr_vec3 centre, Degrees azimuth, Degrees elevation, float radius) const
			{
				const Radians a = azimuth.ToRadians();
				const Radians e = elevation.ToRadians();
				return centre + Vec3{ radius * Cos(e) * Cos(a), radius * Cos(e) * Sin(a), radius * Sin(e) };
			}

			void SetLights()
			{
				auto& sb = platform.graphics.scene.Builder();
				sb.ClearLights();
				sb.SetClearColour(0.05f, 0.06f, 0.08f, 1.0f);

				const auto& li = config.lighting;
				const Vec3 centre{ 0.0f, 0.0f, 0.5f * settings.totalLength };

				LightSpec key{};
				key.position = PlaceLight(centre, li.keyAzimuth, li.keyElevation, 3.0f);
				key.direction = NormalizeOr(centre - key.position, Vec3{ 0.0f, 0.0f, -1.0f });
				key.fov = 45_degrees;
				key.diffuse = RGBA(li.keyIntensity, li.keyIntensity * 0.95f, li.keyIntensity * 0.88f, 1.0f);
				key.ambience = RGBA(0.18f, 0.19f, 0.21f, 1.0f);
				key.cutoffAngle = 42_degrees;
				key.cutoffPower = 8.0f;
				key.attenuation = -0.4f;
				key.nearPlane = Metres{ 0.3f };
				key.farPlane = Metres{ 12.0f };
				key.fogConstant = -0.02f;
				key.shadowFudge = 1.0f;

				const bool isKeyOn = li.keyIntensity > 0.0f;
				sb.SetLight(key, 0);
				sb.SetLightPriority(0, 100);
				sb.SetLightShadows(0, isKeyOn);
				sb.SetLightEnabled(0, isKeyOn);

				auto spot = [&](int32 slot, Degrees az, Degrees el, float dist, RGBA tint, float intensity, int32 priority)
				{
					SpotlightSpec spec{};
					spec.position = PlaceLight(centre, az, el, dist);
					spec.direction = centre - spec.position;
					spec.colour = tint;
					spec.intensity = intensity;
					spec.range = 10.0f;
					spec.attenuation = 0.02f;
					spec.innerAngle = 32_degrees;
					spec.outerAngle = 58_degrees;
					spec.priority = priority;
					spec.castsShadows = false;
					sb.SetSpotlight(spec, slot);
					sb.SetLightEnabled(slot, intensity > 0.0f);
				};

				spot(1, Degrees{ -(li.keyAzimuth.degrees + 20.0f) }, 16_degrees, 3.0f, RGBA(0.75f, 0.84f, 1.0f, 1.0f), max(li.fillIntensity, 0.8f), 50);
				spot(2, Degrees{ -145.0f }, 30_degrees, 3.0f, RGBA(1.0f, 0.96f, 0.92f, 1.0f), max(li.rimIntensity, 0.7f), 40);
			}

		public:
			explicit BraidStage(Platform& _platform)
				: platform(_platform)
				, cardTextures(CreateHairCardTextures(_platform))
			{
			}

			~BraidStage()
			{
				if (isActive) Deactivate();
				if (cardTextures) cardTextures->ReleaseGpu();
			}

			void Build(const AnimatrixConfig& newConfig) override
			{
				const bool wasActive = isActive;
				if (wasActive) Deactivate();
				config = newConfig;
				if (wasActive) Activate();
			}

			void Activate() override
			{
				isActive = true;
				Deprecate(floorId);
				Deprecate(baseId);
				Deprecate(tubesId);

				ClampSettings();
				if (cardTextures) cardTextures->EnsureGenerated(cardSettings);

				BuildFloorMesh();
				floorId = CreateBodyEntity(BRAID_FLOOR_MESH);

				BuildBaseMesh();
				baseId = CreateBodyEntity(BRAID_BASE_MESH);

				RebuildTubesMesh();
				ResetView();
				RebuildSceneList();
				SetLights();
				UpdateCamera();
			}

			void Deactivate() override
			{
				if (!isActive) return;
				Deprecate(tubesId);
				Deprecate(baseId);
				Deprecate(floorId);
				isActive = false;
				if (IHairFibreRenderer* fibres = platform.graphics.renderer.HairFibres())
				{
					fibres->SetVisible(false);
				}
			}

			bool IsActive() const override { return isActive; }

			void Update(Seconds dt) override
			{
				UNUSED(dt);
				if (!isActive) return;
				UpdateCamera();
			}

			void DragView(int32 dx, int32 dy) override
			{
				if (!isActive) return;
				viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees - dx * DRAG_DEGREES_PER_PIXEL });
				viewPitch = Degrees{ clamp(viewPitch.degrees + dy * DRAG_DEGREES_PER_PIXEL, MIN_PITCH_DEG, MAX_PITCH_DEG) };
				UpdateCamera();
			}

			void MoveView(float forward, float right, float up, float speed, Seconds dt) override
			{
				if (!isActive) return;
				const float step = speed * (float)dt;
				if (step <= 0.0f) return;
				const Vec3 eye = focusPoint + OrbitOffset();
				const Vec3 fwd = NormalizeOr(focusPoint - eye, Vec3{ 1.0f, 0.0f, 0.0f });
				const Vec3 rgt = NormalizeOr(Cross(fwd, Vec3{ 0.0f, 0.0f, 1.0f }), Vec3{ 0.0f, -1.0f, 0.0f });
				focusPoint = focusPoint + fwd * (forward * step) + rgt * (right * step) + Vec3{ 0.0f, 0.0f, up * step };
				UpdateCamera();
			}

			void RotateViewBy(Degrees yaw) override
			{
				if (!isActive) return;
				viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees + yaw.degrees });
				UpdateCamera();
			}

			void ZoomBy(int32 clicks) override
			{
				if (!isActive || clicks == 0) return;
				viewDistance = clamp(viewDistance * powf(0.90f, (float)clicks), MIN_VIEW_DISTANCE, MAX_VIEW_DISTANCE);
				UpdateCamera();
			}

			void ResetView() override
			{
				focusPoint = Vec3{ 0.0f, 0.0f, 0.5f * settings.totalLength };
				viewYaw = Degrees{ -35.0f };
				viewPitch = Degrees{ 12.0f };
				viewDistance = clamp(max(0.45f, settings.totalLength * 1.45f), MIN_VIEW_DISTANCE, MAX_VIEW_DISTANCE);
				if (isActive) UpdateCamera();
			}

			void SetSettings(const BraidEditorSettings& newSettings) override
			{
				const float oldLength = settings.totalLength;
				const float oldSpread = settings.lateralSpread;
				const float oldRadius = settings.tubeRadius;
				settings = newSettings;
				ClampSettings();
				if (!isActive) return;
				if (fabsf(settings.lateralSpread - oldSpread) > 1.0e-5f || fabsf(settings.tubeRadius - oldRadius) > 1.0e-5f)
				{
					BuildBaseMesh();
					if (auto body = API::ForIBodyComponent::Get(baseId))
					{
						body->SetMeshByName(to_fstring(BRAID_BASE_MESH));
					}
				}
				if (fabsf(settings.totalLength - oldLength) > 1.0e-5f)
				{
					focusPoint.z = 0.5f * settings.totalLength;
					SetLights();
				}
				RebuildTubesMesh();
				RebuildSceneList();
				UpdateCamera();
			}

			const BraidEditorSettings& Settings() const override { return settings; }

			void SetCardSettings(const HairCardSettings& newCardSettings) override
			{
				cardSettings = newCardSettings;
				cardSettings.strandCount = clamp(cardSettings.strandCount, 20, 256);
				cardSettings.hairLength = clamp(cardSettings.hairLength, 0.1f, 1.0f);
				cardSettings.tangleChance = clamp(cardSettings.tangleChance, 0.0f, 1.0f);
				cardSettings.tangleAmount = clamp(cardSettings.tangleAmount, 0.0f, 1.0f);
				cardSettings.seed = clamp(cardSettings.seed, 1, 999);
				if (isActive && cardTextures)
				{
					cardTextures->EnsureGenerated(cardSettings);
					if (textureApplied)
					{
						ApplyTubeSections();
					}
				}
				if (isActive) UploadFibres();
			}

			const HairCardSettings& CardSettings() const override { return cardSettings; }

			void ApplyTextureToTubes() override
			{
				textureApplied = true;
				if (!isActive) return;
				if (cardTextures) cardTextures->EnsureGenerated(cardSettings);
				ApplyTubeSections();
				char buf[160] = {};
				SafeFormat(buf, "%d strands, %d tris (%.2f ms) | hair strip applied", settings.strandCount, triangleCount, lastRebuildMs);
				status = buf;
			}

			void ClearTextureFromTubes() override
			{
				textureApplied = false;
				if (!isActive) return;
				ApplyTubeSections();
				char buf[160] = {};
				SafeFormat(buf, "%d strands, %d tris (%.2f ms) | flat", settings.strandCount, triangleCount, lastRebuildMs);
				status = buf;
			}

			void SetShowFibres(bool showFibres) override
			{
				settings.showFibres = showFibres;
				if (!isActive) return;
				RebuildSceneList();
				UploadFibres();
			}

			void DrawFibres() override
			{
				if (!isActive || !settings.showFibres) return;
				if (IHairFibreRenderer* fibres = platform.graphics.renderer.HairFibres())
				{
					fibres->SetEye(focusPoint + OrbitOffset());
					fibres->Draw();
				}
			}

			ID_TEXTURE PreviewStripTexture() override
			{
				if (!cardTextures) return ID_TEXTURE::Invalid();
				cardTextures->EnsureGenerated(cardSettings);
				return cardTextures->PreviewTexture(cardSettings.previewMap);
			}

			BraidEditorTelemetry Telemetry() const override
			{
				BraidEditorTelemetry t{};
				t.settings = settings;
				t.cardSettings = cardSettings;
				t.textureApplied = textureApplied;
				t.showFibres = settings.showFibres;
				t.fibreCount = fibreCount;
				t.fibreBuildMs = fibreBuildMs;
				t.triangleCount = triangleCount;
				t.vertexCount = vertexCount;
				t.lastRebuildMs = lastRebuildMs;
				t.status = status;
				float lobesPer10cm = 0.0f;
				if (IsPlaitPattern(settings.pattern))
				{
					const float bundleWidth = 2.0f * max(0.0005f, settings.tubeRadius);
					const float pitch = max(0.002f, (settings.crossingPitch / PLAIT_PITCH_SLIDER_DEFAULT) * PLAIT_PITCH_OF_WIDTH * bundleWidth);
					// Each strand reaches each side once per cycle, so a cycle shows two side lobes per strand
					const float lobes = 2.0f * (float)settings.strandCount;
					lobesPer10cm = lobes * 0.10f / pitch;
				}

				const float depthRatio = IsPlaitPattern(settings.pattern) ? PlaitDepthRatioFor(settings.flatness) : 1.0f;

				char buf[256] = {};
				if (!settings.showFibres)
				{
					SafeFormat(buf, "%s | max strand angle %.1f deg | lobes/10cm %.1f | depth/width swing %.2f", status.c_str(), maxStrandAngleDeg, lobesPer10cm, depthRatio);
				}
				else
				{
					IHairFibreRenderer* fibres = platform.graphics.renderer.HairFibres();
					if (!fibres)
					{
						SafeFormat(buf, "%s | max strand angle %.1f deg | lobes/10cm %.1f | depth/width swing %.2f | no fibre renderer", status.c_str(), maxStrandAngleDeg, lobesPer10cm, depthRatio);
					}
					else
					{
						HairFibreDrawStats stats = fibres->DrawStats();
						cstr shaderState = stats.shadersReady ? "shaders ok" : (stats.shadersTried ? "shaders missing" : "shaders not loaded yet");
						SafeFormat(buf, "%s | max strand angle %.1f deg | lobes/10cm %.1f | depth/width swing %.2f | draws %u, verts %u, %s%s%s",
							status.c_str(),
							maxStrandAngleDeg,
							lobesPer10cm,
							depthRatio,
							stats.drawsIssued,
							stats.verticesDrawn,
							shaderState,
							stats.visible ? "" : ", hidden",
							stats.rangesCoverAll ? "" : ", fibre ranges incomplete");
					}
				}
				t.status = buf;
				return t;
			}

			cstr Status() const override { return status.c_str(); }

			void Free() override { delete this; }
		};
	}

	IBraidStage* CreateBraidStage(Platform& platform)
	{
		return new BraidStage(platform);
	}
}
