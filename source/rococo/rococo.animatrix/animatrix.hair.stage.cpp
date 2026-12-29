// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Hair Editor stage for rococo.animatrix: the doll's head alone, framed by a free WASD + right-drag camera,
// with 8 preset viewing angles, a hair on/off toggle (default off), and a procedural 256x2048 hair card generator
// that can be applied onto a stage-owned copy of the doll's hair cards without mutating the shared doll model.

#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.apparel.h>
#include <rococo.dolls.skinning.h>
#include <rococo.maths.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <rococo.strings.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <RAL/RAL.h>
#include <algorithm>
#include <math.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Components;
using namespace Rococo::Dolls;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;

namespace Rococo::Animatrix
{
	namespace
	{
		constexpr cstr HAIR_FLOOR_MESH = "animatrix.hair.floor";
		constexpr cstr HAIR_HEAD_MESH = "animatrix.hair.head";
		constexpr float FLOOR_HALF_SPAN = 3.0f;
		constexpr float DRAG_DEGREES_PER_PIXEL = 0.30f;
		constexpr float FREE_PITCH_LIMIT = 85.0f;
		constexpr float CAMERA_NEAR_PLANE = 0.02f;
		constexpr float CAMERA_FAR_PLANE = 100.0f;

		bool ContainsIgnoreCase(cstr haystack, cstr needle)
		{
			if (!haystack || !needle || !*needle) return false;
			size_t nlen = strlen(needle);
			for (cstr p = haystack; *p; p++)
			{
				size_t i = 0;
				while (i < nlen && p[i])
				{
					char a = p[i];
					char b = needle[i];
					if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
					if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
					if (a != b) break;
					i++;
				}
				if (i == nlen) return true;
			}
			return false;
		}

		class HairStage final : public IHairStage
		{
			Platform& platform;
			AnimatrixConfig config;
			bool isActive = false;

			ROID floorId;
			ROID bodyId;
			ROID appendageIds[MAX_DOLL_APPENDAGES];
			int32 appendageCount = 0;
			int32 headAppendage = -1;          // The appendage shown as the head, or -1 when the head is the Body
			bool headIsCutBody = false;        // The head is this stage's own mesh of the Body, cut below the neck
			int32 hairAppendages[MAX_DOLL_APPENDAGES] = {};
			int32 hairAppendageCount = 0;
			ROID appliedHairIds[MAX_DOLL_APPENDAGES];
			int32 appliedHairCount = 0;

			IdDollModel dollModelId;
			Matrix4x4 dollModelMatrix = Matrix4x4::Identity();
			bool hasDoll = false;
			bool showHair = false;
			bool isApplied = false;
			HString status{ "Ready" };

			HairCardSettings cardSettings;
			AutoFree<IHairCardTextures> cardTextures;

			// Free camera: WASD moves cameraEye, right button drags viewYaw/viewPitch, wheel dollies along ViewForward()
			Vec3 focusPoint{ 0.0f, 0.0f, 1.5f };
			float defaultViewDistance = 0.8f;
			Vec3 cameraEye{ 0.8f, 0.0f, 1.55f };
			Degrees viewYaw{ 180.0f };
			Degrees viewPitch{ 0.0f };
			bool isViewPlaced = false;
			AABB headBounds{};
			Vec2i viewScreen{ 0, 0 };
			GuiRect viewVisible{};
			Degrees lastAzimuth{ 0.0f };
			Degrees lastElevation{ 6.0f };
			bool isPresetView = true;

			Vec3 ViewForward() const
			{
				return Maths::Kinematics::GetDirectionInFrame(viewYaw.ToRadians(), viewPitch.ToRadians(), Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 });
			}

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
				body->SetModelMatrix(dollModelMatrix);
				body->SetScale(Vec3{ 1.0f, 1.0f, 1.0f });
				body->SetMeshByName(to_fstring(meshName));
				return id;
			}

			void BuildFloorMesh()
			{
				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(HAIR_FLOOR_MESH));

				const int32 cells = 12;
				float step = (2.0f * FLOOR_HALF_SPAN) / (float)cells;
				for (int32 ix = 0; ix < cells; ix++)
				{
					for (int32 iy = 0; iy < cells; iy++)
					{
						float x0 = -FLOOR_HALF_SPAN + ix * step;
						float y0 = -FLOOR_HALF_SPAN + iy * step;
						float x1 = x0 + step;
						float y1 = y0 + step;
						bool dark = ((ix + iy) & 1) == 0;
						RGBAb col = dark ? RGBAb(46, 50, 58, 0) : RGBAb(56, 61, 70, 0);
						auto mat = MaterialVertexData::Untextured(col, 0.08f);
						auto mk = [&](float x, float y)
						{
							ObjectVertex v{};
							v.position = Vec3{ x, y, 0.0f };
							v.normal = Vec3{ 0, 0, 1 };
							v.uv = Vec2{ 0, 0 };
							v.material = mat;
							return v;
						};
						ObjectVertex a = mk(x0, y0);
						ObjectVertex b = mk(x1, y0);
						ObjectVertex c = mk(x1, y1);
						ObjectVertex d = mk(x0, y1);
						mb.AddTriangle(a, b, c);
						mb.AddTriangle(a, c, d);
					}
				}
				mb.End(false, false);
				mb.SetShadowCasting(to_fstring(HAIR_FLOOR_MESH), false);
			}

			static bool IsHairSection(const SectionSettings& s)
			{
				// Hair cards: a strand direction map, or alpha clipped and drawn from both sides
				return s.hairTangent.length() > 0 || (s.alphaClip && s.twoSided);
			}

			bool SectionIsHair(cstr subModel, int32 index) const
			{
				auto& doll = config.doll;
				for (int32 i = 0; i < doll.sectionCount; i++)
				{
					if (EqI(doll.sections[i].subModel.c_str(), subModel) && doll.sections[i].index == index)
					{
						return IsHairSection(doll.sections[i]);
					}
				}
				return false;
			}

			bool SectionIsHiddenInConfig(cstr subModel, int32 index) const
			{
				auto& doll = config.doll;
				for (int32 i = 0; i < doll.sectionCount; i++)
				{
					if (EqI(doll.sections[i].subModel.c_str(), subModel) && doll.sections[i].index == index)
					{
						return doll.sections[i].hidden;
					}
				}
				return false;
			}

			bool AppendageHasHairSection(cstr subModel) const
			{
				auto& doll = config.doll;
				for (int32 i = 0; i < doll.sectionCount; i++)
				{
					if (EqI(doll.sections[i].subModel.c_str(), subModel) && IsHairSection(doll.sections[i]))
					{
						return true;
					}
				}
				return ContainsIgnoreCase(subModel, "hair");
			}

			// The height, in the bind model space, below which the Body is cut: the first bone of the head chain, the neck, as the doll file names it
			bool TryGetNeckHeight(const Skinning::ISkeletonPose& pose, ArrayInternal<Geometry::Bone> bones, OUT float& height) const
			{
				cstr chain = config.doll.gaze.headChain.c_str();
				char first[128] = { 0 };
				int32 n = 0;
				while (*chain == ' ' || *chain == ',') chain++;
				while (*chain && *chain != ' ' && *chain != ',' && n < 127) first[n++] = *chain++;
				first[n] = 0;
				if (n == 0) return false;
				for (size_t b = 0; b < bones.nElements; b++)
				{
					if (Eq(bones.data[b].boneName, first))
					{
						height = pose.GetBindWorld((int32)b).GetPosition().z;
						return true;
					}
				}
				return false;
			}

			cstr FoldHelpersOf(cstr subModel) const
			{
				auto& doll = config.doll;
				for (int32 i = 0; i < doll.skinFoldCount; i++)
				{
					if (EqI(doll.skinFolds[i].subModel.c_str(), subModel)) return doll.skinFolds[i].helperBones.c_str();
				}
				return "";
			}

			ID_TEXTURE LoadTextureOrNone(const HString& pingPath)
			{
				if (pingPath.length() == 0) return ID_TEXTURE::Invalid();
				try
				{
					return platform.graphics.renderer.Textures().LoadDDSTexture(pingPath.c_str());
				}
				catch (IException&)
				{
					return ID_TEXTURE::Invalid();
				}
			}

			ID_PIXEL_SHADER ResolveSectionShader(const RAL::RALMeshSection& section)
			{
				if (!section.colour) return ID_PIXEL_SHADER::Invalid();
				Texturing::SectionMaps maps{};
				maps.hasColour = true;
				maps.hasNormal = (bool)section.normal;
				maps.hasSRMF = (bool)section.srmf;
				maps.alphaClip = section.isAlphaClipped;
				maps.hasHairTangent = (bool)section.hairTangent;
				cstr ps = Texturing::GetSectionPixelShader(maps);
				return ps ? platform.graphics.renderer.Shaders().CreatePixelShader(ps) : ID_PIXEL_SHADER::Invalid();
			}

			// Makes this stage's own mesh of the head sub model, the Body or the Face appendage: the hair sections, and when cutBelowNeck is set the triangles below the neck,
			// collapse to a point, and the sections keep the textures of the doll file
			bool BuildCutHead(ROID entity, cstr bodyName, bool cutBelowNeck)
			{
				auto skeleton = API::ForISkeletonComponent::Get(entity);
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!subModel || !pose || subModel->GetLODCount() <= 0) return false;

				auto& doll = config.doll;
				float neckHeight = 0.0f;
				bool hasNeck = cutBelowNeck && TryGetNeckHeight(*pose, subModel->GetBoneArray(), OUT neckHeight);

				const Geometry::ILod& lod = subModel->Lod(0);
				int32 triangleCount = 0;
				int32 cornerCapacity = 0;
				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					int32 n = (int32)lod.GetSection(s).GetTriangleArray().nElements;
					triangleCount += n;
					cornerCapacity += 3 * n;
				}
				if (triangleCount <= 0) return false;

				auto vertices = lod.GetVertexArray();
				std::vector<uint8> covered((size_t)triangleCount, 0);
				int32 t = 0;
				int32 kept = 0;
				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					bool hair = SectionIsHair(bodyName, s);
					auto triangles = lod.GetSection(s).GetTriangleArray();
					for (size_t i = 0; i < triangles.nElements; i++, t++)
					{
						Geometry::Triangle tri = triangles.data[i];
						float z = (vertices.data[tri.A].position.z + vertices.data[tri.B].position.z + vertices.data[tri.C].position.z) / 3.0f;
						bool belowNeck = hasNeck && z < neckHeight;
						if (hair || belowNeck) covered[(size_t)t] = 1;
						else kept++;
					}
				}
				if (kept == 0) return false;

				std::vector<Apparel::CoveredBodyCorner> corners((size_t)cornerCapacity);
				int32 cornerCount = Apparel::BuildCoveredBodySkin(*subModel, FoldHelpersOf(bodyName), bodyName, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, covered.data(), triangleCount, corners.data(), cornerCapacity);

				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(HAIR_HEAD_MESH));
				for (int32 i = 0; i + 2 < cornerCount; i += 3)
				{
					ObjectVertex v[3];
					Graphics::BoneWeights w[3];
					for (int32 k = 0; k < 3; k++)
					{
						const Apparel::CoveredBodyCorner& c = corners[(size_t)(i + k)];
						v[k] = ObjectVertex{};
						v[k].position = c.position;
						v[k].normal = c.normal;
						v[k].uv = c.uv;
						v[k].material = MaterialVertexData::Untextured(c.colour, c.gloss);
						for (int32 b = 0; b < Apparel::CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; b++)
						{
							w[k].index[b] = c.boneWeights.index[b];
							w[k].weight[b] = c.boneWeights.weight[b];
						}
					}
					mb.AddTriangle(v[0], v[1], v[2]);
					mb.AddBoneWeights(w[0], w[1], w[2]);
				}
				mb.End(false, false);
				mb.SetShadowCasting(to_fstring(HAIR_HEAD_MESH), true);
				mb.SetSpecialAmbientShader(to_fstring(HAIR_HEAD_MESH), "!shaders/compiled/skinned_2bone.ambient.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
				mb.SetSpecialSpotlightShader(to_fstring(HAIR_HEAD_MESH), "!shaders/compiled/skinned_2bone.vs"_fstring, "!shaders/compiled/object.ps"_fstring, false);

				ID_SYS_MESH meshId;
				AABB bounds;
				if (!mb.TryGetByName(HAIR_HEAD_MESH, OUT meshId, OUT bounds)) return false;

				// The sections of the Body, as the doll house gives them to its shared mesh, with the looks of the doll file
				int32 sectionCount = lod.GetSectionCount();
				std::vector<RAL::RALMeshSection> sections((size_t)sectionCount);
				for (int32 s = 0; s < sectionCount; s++)
				{
					RAL::RALMeshSection& section = sections[(size_t)s];
					Texturing::SectionVertexRange range = Texturing::GetSectionVertexRange(lod, s);
					section.firstVertex = (uint32)range.firstVertex;
					section.vertexCount = (uint32)range.vertexCount;
					section.isHidden = SectionIsHiddenInConfig(bodyName, s) || SectionIsHair(bodyName, s);
				}
				for (int32 i = 0; i < doll.sectionCount; i++)
				{
					auto& src = doll.sections[i];
					if (!EqI(src.subModel.c_str(), bodyName) || src.index < 0 || src.index >= sectionCount) continue;
					RAL::RALMeshSection& section = sections[(size_t)src.index];
					section.colour = LoadTextureOrNone(src.colour);
					section.normal = LoadTextureOrNone(src.normal);
					section.srmf = LoadTextureOrNone(src.srmf);
					section.hairTangent = LoadTextureOrNone(src.hairTangent);
					section.isTwoSided = src.twoSided;
					section.isAlphaClipped = src.alphaClip;
					section.psAmbientShader = ResolveSectionShader(section);
				}
				platform.graphics.renderer.Meshes().SetMeshSections(meshId, sections.data(), (uint32)sections.size());

				auto body = API::ForIBodyComponent::Get(entity);
				if (!body) return false;
				body->SetMesh(meshId);
				return true;
			}


			// Groups the LOD 0 triangles of a hair appendage into UV islands: triangles are joined when they share an edge whose two ends match in position and UV.
			// Each island is one card of the atlas. Its UVs are then stretched onto the full 0..1 strip, keeping the authored direction, so low V stays the root.
			// Every other island has U mirrored, which cuts repetition when many cards share one atlas region. Only this stage's copy of the corners is changed.
			void RemapHairCardIslands(const Geometry::ILod& lod, cstr subName, Apparel::CoveredBodyCorner* corners, int32 cornerCount)
			{
				int32 triangleCount = 0;
				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					triangleCount += (int32)lod.GetSection(s).GetTriangleArray().nElements;
				}
				if (triangleCount <= 0 || cornerCount < 3 * triangleCount) return;

				bool anyHairSection = false;
				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					if (SectionIsHair(subName, s)) anyHairSection = true;
				}

				auto vertices = lod.GetVertexArray();

				struct CornerKey
				{
					int32 px = 0;
					int32 py = 0;
					int32 pz = 0;
					int32 u = 0;
					int32 v = 0;
				};
				struct EdgeRef
				{
					CornerKey a;
					CornerKey b;
					int32 triangle = 0;
				};

				auto quantize = [](float value, float scale) -> int32
				{
					return (int32)floorf(value * scale + 0.5f);
				};
				auto keyOf = [&](int32 index) -> CornerKey
				{
					CornerKey key;
					if (index < 0 || (size_t)index >= vertices.nElements) return key;
					const auto& src = vertices.data[index];
					key.px = quantize(src.position.x, 100000.0f);
					key.py = quantize(src.position.y, 100000.0f);
					key.pz = quantize(src.position.z, 100000.0f);
					key.u = quantize(src.uv.x, 100000.0f);
					key.v = quantize(src.uv.y, 100000.0f);
					return key;
				};
				auto lessKey = [](const CornerKey& a, const CornerKey& b) -> bool
				{
					if (a.px != b.px) return a.px < b.px;
					if (a.py != b.py) return a.py < b.py;
					if (a.pz != b.pz) return a.pz < b.pz;
					if (a.u != b.u) return a.u < b.u;
					return a.v < b.v;
				};
				auto sameKey = [](const CornerKey& a, const CornerKey& b) -> bool
				{
					return a.px == b.px && a.py == b.py && a.pz == b.pz && a.u == b.u && a.v == b.v;
				};

				std::vector<uint8> remapTriangle((size_t)triangleCount, 0);
				std::vector<int32> parent((size_t)triangleCount, 0);
				for (int32 t = 0; t < triangleCount; t++) parent[(size_t)t] = t;

				auto findRoot = [&](int32 x) -> int32
				{
					while (parent[(size_t)x] != x)
					{
						parent[(size_t)x] = parent[(size_t)parent[(size_t)x]];
						x = parent[(size_t)x];
					}
					return x;
				};

				std::vector<EdgeRef> edges;
				edges.reserve((size_t)triangleCount * 3);
				int32 triangleIndex = 0;
				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					bool remap = !anyHairSection || SectionIsHair(subName, s);
					auto triangles = lod.GetSection(s).GetTriangleArray();
					for (size_t i = 0; i < triangles.nElements; i++, triangleIndex++)
					{
						if (!remap) continue;
						remapTriangle[(size_t)triangleIndex] = 1;
						Geometry::Triangle tri = triangles.data[i];
						int32 idx[3] = { tri.A, tri.B, tri.C };
						for (int32 k = 0; k < 3; k++)
						{
							EdgeRef edge;
							edge.a = keyOf(idx[k]);
							edge.b = keyOf(idx[(k + 1) % 3]);
							if (lessKey(edge.b, edge.a)) std::swap(edge.a, edge.b);
							edge.triangle = triangleIndex;
							edges.push_back(edge);
						}
					}
				}

				std::sort(edges.begin(), edges.end(), [&](const EdgeRef& lhs, const EdgeRef& rhs)
				{
					if (!sameKey(lhs.a, rhs.a)) return lessKey(lhs.a, rhs.a);
					if (!sameKey(lhs.b, rhs.b)) return lessKey(lhs.b, rhs.b);
					return lhs.triangle < rhs.triangle;
				});

				for (size_t i = 1; i < edges.size(); i++)
				{
					if (sameKey(edges[i].a, edges[i - 1].a) && sameKey(edges[i].b, edges[i - 1].b))
					{
						int32 ra = findRoot(edges[i].triangle);
						int32 rb = findRoot(edges[i - 1].triangle);
						if (ra != rb) parent[(size_t)ra] = rb;
					}
				}

				std::vector<int32> islandOf((size_t)triangleCount, -1);
				std::vector<int32> islandRoot;
				for (int32 t = 0; t < triangleCount; t++)
				{
					if (!remapTriangle[(size_t)t]) continue;
					int32 root = findRoot(t);
					int32 island = -1;
					for (size_t k = 0; k < islandRoot.size(); k++)
					{
						if (islandRoot[k] == root) { island = (int32)k; break; }
					}
					if (island < 0)
					{
						island = (int32)islandRoot.size();
						islandRoot.push_back(root);
					}
					islandOf[(size_t)t] = island;
				}

				int32 islandCount = (int32)islandRoot.size();
				if (islandCount <= 0) return;

				std::vector<float> uMin((size_t)islandCount, 0.0f);
				std::vector<float> uMax((size_t)islandCount, 0.0f);
				std::vector<float> vMin((size_t)islandCount, 0.0f);
				std::vector<float> vMax((size_t)islandCount, 0.0f);
				std::vector<uint8> seen((size_t)islandCount, 0);
				for (int32 t = 0; t < triangleCount; t++)
				{
					int32 island = islandOf[(size_t)t];
					if (island < 0) continue;
					for (int32 k = 0; k < 3; k++)
					{
						Vec2 uv = corners[3 * t + k].uv;
						if (!seen[(size_t)island])
						{
							uMin[(size_t)island] = uMax[(size_t)island] = uv.x;
							vMin[(size_t)island] = vMax[(size_t)island] = uv.y;
							seen[(size_t)island] = 1;
						}
						else
						{
							uMin[(size_t)island] = min(uMin[(size_t)island], uv.x);
							uMax[(size_t)island] = max(uMax[(size_t)island], uv.x);
							vMin[(size_t)island] = min(vMin[(size_t)island], uv.y);
							vMax[(size_t)island] = max(vMax[(size_t)island], uv.y);
						}
					}
				}

				for (int32 t = 0; t < triangleCount; t++)
				{
					int32 island = islandOf[(size_t)t];
					if (island < 0) continue;
					float du = uMax[(size_t)island] - uMin[(size_t)island];
					float dv = vMax[(size_t)island] - vMin[(size_t)island];
					bool mirror = (island & 1) != 0;
					for (int32 k = 0; k < 3; k++)
					{
						Vec2& uv = corners[3 * t + k].uv;
						float u = du > 1.0e-6f ? (uv.x - uMin[(size_t)island]) / du : 0.5f;
						float v = dv > 1.0e-6f ? (uv.y - vMin[(size_t)island]) / dv : 0.5f;
						u = clamp(u, 0.0f, 1.0f);
						v = clamp(v, 0.0f, 1.0f);
						if (mirror) u = 1.0f - u;
						uv.x = u;
						uv.y = v;
					}
				}
			}

			// Builds a stage-owned skinned mesh for a hair appendage with the generated hair card textures attached
			bool BuildAppliedHairMesh(int32 hairSlot, int32 appIndex)
			{
				if (appIndex < 0 || appIndex >= appendageCount) return false;
				ROID srcEntity = appendageIds[appIndex];
				cstr subName = config.doll.appendages[appIndex].c_str();

				auto skeleton = API::ForISkeletonComponent::Get(srcEntity);
				auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
				if (!subModel || subModel->GetLODCount() <= 0) return false;

				const Geometry::ILod& lod = subModel->Lod(0);
				int32 triangleCount = 0;
				int32 cornerCapacity = 0;
				for (int32 s = 0; s < lod.GetSectionCount(); s++)
				{
					int32 n = (int32)lod.GetSection(s).GetTriangleArray().nElements;
					triangleCount += n;
					cornerCapacity += 3 * n;
				}
				if (triangleCount <= 0) return false;

				std::vector<uint8> covered((size_t)triangleCount, 0);
				std::vector<Apparel::CoveredBodyCorner> corners((size_t)cornerCapacity);
				int32 cornerCount = Apparel::BuildCoveredBodySkin(*subModel, FoldHelpersOf(subName), subName, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, covered.data(), triangleCount, corners.data(), cornerCapacity);
				RemapHairCardIslands(lod, subName, corners.data(), cornerCount);

				char meshName[96];
				SafeFormat(meshName, "animatrix.hair.cards.%d", hairSlot);

				auto& mb = platform.graphics.meshes;
				mb.Begin(to_fstring(meshName));
				for (int32 i = 0; i + 2 < cornerCount; i += 3)
				{
					ObjectVertex v[3];
					Graphics::BoneWeights w[3];
					for (int32 k = 0; k < 3; k++)
					{
						const Apparel::CoveredBodyCorner& c = corners[(size_t)(i + k)];
						v[k] = ObjectVertex{};
						v[k].position = c.position;
						v[k].normal = c.normal;
						v[k].uv = c.uv;
						v[k].material = MaterialVertexData::Untextured(c.colour, c.gloss);
						for (int32 b = 0; b < Apparel::CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; b++)
						{
							w[k].index[b] = c.boneWeights.index[b];
							w[k].weight[b] = c.boneWeights.weight[b];
						}
					}
					mb.AddTriangle(v[0], v[1], v[2]);
					mb.AddBoneWeights(w[0], w[1], w[2]);
				}
				mb.End(false, false);
				mb.SetShadowCasting(to_fstring(meshName), true);
				mb.SetSpecialAmbientShader(to_fstring(meshName), "!shaders/compiled/skinned_2bone.ambient.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
				mb.SetSpecialSpotlightShader(to_fstring(meshName), "!shaders/compiled/skinned_2bone.vs"_fstring, "!shaders/compiled/object.ps"_fstring, false);

				ID_SYS_MESH meshId;
				AABB bounds;
				if (!mb.TryGetByName(meshName, OUT meshId, OUT bounds)) return false;

				int32 sectionCount = lod.GetSectionCount();
				std::vector<RAL::RALMeshSection> sections((size_t)sectionCount);
				for (int32 s = 0; s < sectionCount; s++)
				{
					RAL::RALMeshSection& section = sections[(size_t)s];
					Texturing::SectionVertexRange range = Texturing::GetSectionVertexRange(lod, s);
					section.firstVertex = (uint32)range.firstVertex;
					section.vertexCount = (uint32)range.vertexCount;
					section.isHidden = SectionIsHiddenInConfig(subName, s);
					section.colour = cardTextures->ColourTexture();
					section.normal = cardTextures->NormalTexture();
					section.srmf = cardTextures->SrmfTexture();
					section.hairTangent = cardTextures->TangentTexture();
					section.isAlphaClipped = true;
					section.isTwoSided = true;
					section.psAmbientShader = ResolveSectionShader(section);
				}
				platform.graphics.renderer.Meshes().SetMeshSections(meshId, sections.data(), (uint32)sections.size());

				ROID id = CreateBodyEntity(meshName);
				platform.world.dollHouse.BindSkinnedBody(id, dollModelId, to_fstring(subName));
				if (auto body = API::ForIBodyComponent::Get(id))
				{
					body->SetMesh(meshId);
				}
				appliedHairIds[appliedHairCount++] = id;
				return true;
			}

			void DestroyAppliedHair()
			{
				for (int32 i = 0; i < appliedHairCount; i++)
				{
					Deprecate(appliedHairIds[i]);
				}
				appliedHairCount = 0;
				isApplied = false;
			}

			void DestroyDoll()
			{
				DestroyAppliedHair();
				Deprecate(bodyId);
				for (int32 i = 0; i < appendageCount; i++)
				{
					Deprecate(appendageIds[i]);
				}
				appendageCount = 0;
				headAppendage = -1;
				headIsCutBody = false;
				hairAppendageCount = 0;
				hasDoll = false;
			}

			void CreateDoll()
			{
				DestroyDoll();
				auto& doll = config.doll;
				if (doll.path.length() == 0)
				{
					status = "No doll in config";
					return;
				}

				auto& dolls = platform.world.dollHouse;
				try
				{
					dollModelId = dolls.LoadDoll(to_fstring(doll.path));
					dollModelMatrix = Maths::GetHeadingMatrix(doll.modelForward, Degrees{ 0.0f }, Vec3{ 0.0f, 0.0f, 0.0f });

					HString meshName;
					{
						HStringPopulator populator(meshName);
						dolls.AppendDollSkinnedMeshName(populator, dollModelId, to_fstring(doll.body), 0);
					}
					bodyId = CreateBodyEntity(meshName.c_str());
					dolls.BindSkinnedBody(bodyId, dollModelId, to_fstring(doll.body));

					for (int32 i = 0; i < doll.appendageCount && i < MAX_DOLL_APPENDAGES; i++)
					{
						auto subModelName = to_fstring(doll.appendages[i]);
						meshName = "";
						{
							HStringPopulator populator(meshName);
							dolls.AppendDollSkinnedMeshName(populator, dollModelId, subModelName, 0);
						}
						ROID id = CreateBodyEntity(meshName.c_str());
						dolls.BindSkinnedBody(id, dollModelId, subModelName);
						int32 slot = appendageCount++;
						appendageIds[slot] = id;
						if (doll.face.length() > 0 && EqI(doll.face.c_str(), doll.appendages[i].c_str()))
						{
							headAppendage = slot;
						}
						else if (AppendageHasHairSection(doll.appendages[i].c_str()))
						{
							hairAppendages[hairAppendageCount++] = slot;
						}
					}

					// Fallback: if no appendage was identified as hair, treat any non-head appendage as hair cards
					if (hairAppendageCount == 0)
					{
						for (int32 i = 0; i < appendageCount; i++)
						{
							if (i != headAppendage) hairAppendages[hairAppendageCount++] = i;
						}
					}

					if (headAppendage >= 0)
					{
						// Hair sections of the Face appendage itself, if the doll file gives it any, are collapsed on a mesh of this stage's own
						cstr faceName = doll.appendages[headAppendage].c_str();
						bool faceHasHair = false;
						for (int32 i = 0; i < doll.sectionCount; i++)
						{
							if (EqI(doll.sections[i].subModel.c_str(), faceName) && IsHairSection(doll.sections[i])) faceHasHair = true;
						}
						if (faceHasHair) headIsCutBody = BuildCutHead(appendageIds[headAppendage], faceName, false);
					}
					else
					{
						// No Face appendage: the Body holds the head, so it is cut below the neck on a mesh of this stage's own
						headIsCutBody = BuildCutHead(bodyId, doll.body.c_str(), true);
					}
					hasDoll = true;
					status = showHair ? "Hair shown" : "Head: bald (hair off)";
				}
				catch (IException& ex)
				{
					char msg[512];
					SafeFormat(msg, "Hair Editor doll error: %s", ex.Message());
					status = msg;
					DestroyDoll();
				}
			}

			ROID HeadEntity() const
			{
				return headAppendage >= 0 ? appendageIds[headAppendage] : bodyId;
			}

			void RebuildSceneList()
			{
				if (!isActive) return;
				auto& sb = platform.graphics.scene.Builder();
				sb.Clear();
				if (floorId) sb.AddStatics(floorId);
				ROID head = hasDoll ? HeadEntity() : ROID();
				if (head) sb.AddDynamicObject(head);
				if (hasDoll && showHair)
				{
					if (isApplied && appliedHairCount > 0)
					{
						for (int32 i = 0; i < appliedHairCount; i++)
						{
							if (appliedHairIds[i]) sb.AddDynamicObject(appliedHairIds[i]);
						}
					}
					else
					{
						for (int32 i = 0; i < hairAppendageCount; i++)
						{
							ROID hid = appendageIds[hairAppendages[i]];
							if (hid) sb.AddDynamicObject(hid);
						}
					}
				}
			}

			// The visible head: the vertices of the LOD 0 triangles that are drawn, mostly weighted to the last bone of the head chain or to its children
			void ComputeHeadBounds()
			{
				Vec3 centre{ 0.0f, 0.0f, 1.5f };
				headBounds.Empty();
				headBounds << Vec3{ -0.2f, -0.2f, 1.3f };
				headBounds << Vec3{ 0.2f, 0.2f, 1.7f };

				ROID head = hasDoll ? HeadEntity() : ROID();
				auto body = head ? API::ForIBodyComponent::Get(head) : Ref<IBodyComponent>();
				if (body)
				{
					const Matrix4x4 model = body->Model();
					const Vec3 scale = body->Scale();
					bool found = false;
					AABB visible;
					visible.Empty();

					auto skeleton = API::ForISkeletonComponent::Get(head);
					auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
					auto* pose = skeleton ? skeleton->DollPose() : nullptr;
					if (subModel && subModel->GetLODCount() > 0)
					{
						cstr subName = headAppendage >= 0 ? config.doll.appendages[headAppendage].c_str() : config.doll.body.c_str();
						auto bones = subModel->GetBoneArray();
						std::vector<uint8> isHeadBone(bones.nElements, 0);
						int32 headBone = -1;
						cstr chain = config.doll.gaze.headChain.c_str();
						cstr last = chain;
						for (int32 i = 0; chain[i]; i++)
						{
							if (chain[i] == ' ' || chain[i] == ',') last = chain + i + 1;
						}
						if (*last)
						{
							for (size_t b = 0; b < bones.nElements; b++)
							{
								if (Eq(bones.data[b].boneName, last))
								{
									headBone = (int32)b;
									break;
								}
							}
						}
						for (size_t b = 0; b < bones.nElements; b++)
						{
							int32 parent = bones.data[b].parentBoneId;
							if ((int32)b == headBone || (parent >= 0 && parent < (int32)b && isHeadBone[(size_t)parent]))
							{
								isHeadBone[(size_t)b] = 1;
							}
						}

						std::vector<Matrix4x4> skin;
						if (pose && pose->BoneCount() == (int32)bones.nElements)
						{
							skin.reserve(bones.nElements);
							for (size_t b = 0; b < bones.nElements; b++) skin.push_back(pose->GetSkinMatrix((int32)b));
						}

						const Geometry::ILod& lod = subModel->Lod(0);
						auto vertices = lod.GetVertexArray();
						std::vector<uint8> used(vertices.nElements, 0);
						for (int32 s = 0; s < lod.GetSectionCount(); s++)
						{
							if (SectionIsHiddenInConfig(subName, s)) continue;
							if (headIsCutBody && SectionIsHair(subName, s)) continue;
							auto triangles = lod.GetSection(s).GetTriangleArray();
							for (size_t i = 0; i < triangles.nElements; i++)
							{
								const Geometry::Triangle& tri = triangles.data[i];
								int32 corners[3] = { tri.A, tri.B, tri.C };
								for (int32 k = 0; k < 3; k++)
								{
									if (corners[k] >= 0 && (size_t)corners[k] < vertices.nElements) used[(size_t)corners[k]] = 1;
								}
							}
						}

						AABB headOnly;
						headOnly.Empty();
						bool foundHead = false;
						for (size_t i = 0; i < vertices.nElements; i++)
						{
							if (!used[i]) continue;
							const Geometry::Vertex& v = vertices.data[i];
							float totalWeight = 0.0f;
							float headWeight = 0.0f;
							float skinWeight = 0.0f;
							Vec3 skinned{ 0.0f, 0.0f, 0.0f };
							for (int32 k = 0; k < Geometry::Vertex::MAX_INFLUENCES; k++)
							{
								const Geometry::Influence& inf = v.influences[k];
								if (inf.weight <= 0) continue;
								float w = (float)inf.weight;
								totalWeight += w;
								if (inf.boneId >= 0 && (size_t)inf.boneId < bones.nElements)
								{
									if (isHeadBone[(size_t)inf.boneId]) headWeight += w;
									if (!skin.empty())
									{
										skinned += TransformPosition(skin[(size_t)inf.boneId], v.position) * w;
										skinWeight += w;
									}
								}
							}
							Vec3 p = skinWeight > 0.0f ? skinned / skinWeight : v.position;
							Vec3 scaled{ p.x * scale.x, p.y * scale.y, p.z * scale.z };
							Vec3 world = TransformPosition(model, scaled);
							visible << world;
							found = true;
							if (totalWeight > 0.0f && headWeight * 2.0f >= totalWeight)
							{
								headOnly << world;
								foundHead = true;
							}
						}
						if (foundHead) visible = headOnly;
					}

					if (!found)
					{
						visible.Empty();
						AABB meshBounds = platform.graphics.meshes.Bounds(body->Mesh());
						for (int32 c = 0; c < 8; c++)
						{
							Vec3 p{
								((c & 1) ? meshBounds.maxXYZ.x : meshBounds.minXYZ.x) * scale.x,
								((c & 2) ? meshBounds.maxXYZ.y : meshBounds.minXYZ.y) * scale.y,
								((c & 4) ? meshBounds.maxXYZ.z : meshBounds.minXYZ.z) * scale.z
							};
							visible << TransformPosition(model, p);
						}
					}
					headBounds = visible;
					centre = (visible.minXYZ + visible.maxXYZ) * 0.5f;
				}
				focusPoint = centre;
			}

			void ViewFrame(Vec2i& screen, GuiRect& visible) const
			{
				screen = viewScreen;
				visible = viewVisible;
				if (screen.x <= 0 || screen.y <= 0)
				{
					GuiMetrics metrics{};
					platform.graphics.renderer.GetGuiMetrics(metrics);
					screen = metrics.screenSpan;
					visible = GuiRect{ 0, 0, screen.x, screen.y };
				}
				if (screen.x <= 0 || screen.y <= 0)
				{
					screen = Vec2i{ 16, 9 };
					visible = GuiRect{ 0, 0, 16, 9 };
				}
				visible.left = clamp(visible.left, 0, screen.x);
				visible.right = clamp(visible.right, 0, screen.x);
				visible.top = clamp(visible.top, 0, screen.y);
				visible.bottom = clamp(visible.bottom, 0, screen.y);
				if (visible.right <= visible.left || visible.bottom <= visible.top)
				{
					visible = GuiRect{ 0, 0, screen.x, screen.y };
				}
			}

			// Places the camera at the preset angle and moves it sideways so that the head is in the middle of the part of the screen the panels leave free.
			// The distance puts every corner of the head's bounds inside that part, with a margin around the head
			void PlaceAngle(Degrees azimuthFromFront, Degrees elevation)
			{
				lastAzimuth = azimuthFromFront;
				lastElevation = elevation;
				isPresetView = true;

				Vec3 front = NormalizeOr(TransformDirection(dollModelMatrix, Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
				front.z = 0.0f;
				front = NormalizeOr(front, Vec3{ 1, 0, 0 });
				Radians baseAngle{ atan2f(front.y, front.x) };
				Radians a{ baseAngle.radians + azimuthFromFront.ToRadians().radians };
				Radians e = elevation.ToRadians();
				Vec3 offset{ Cos(e) * Cos(a), Cos(e) * Sin(a), Sin(e) };
				Radians lookYaw{ 0 };
				Radians lookPitch{ 0 };
				Maths::Kinematics::GetYawPitchInFrame(-offset, Vec3{ 1, 0, 0 }, Vec3{ 0, 0, 1 }, OUT lookYaw, OUT lookPitch);
				viewYaw = Maths::WrapToFullTurn(Degrees(lookYaw));
				viewPitch = Degrees{ clamp(Degrees(lookPitch).degrees, -FREE_PITCH_LIMIT, FREE_PITCH_LIMIT) };

				Vec3 forward = ViewForward();
				Vec3 right = NormalizeOr(Cross(forward, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
				Vec3 up = Cross(right, forward);

				Vec2i screen{ 0, 0 };
				GuiRect visible;
				ViewFrame(OUT screen, OUT visible);
				float sw = (float)screen.x;
				float sh = (float)screen.y;
				float tanX = Tan(Radians{ config.stage.cameraFov.ToRadians().radians * 0.5f });
				float tanY = tanX * sh / sw;

				// The centre and half size of the free area in the projection's -1..1 coordinates, y up
				float midX = ((float)visible.left + (float)visible.right) / sw - 1.0f;
				float midY = 1.0f - ((float)visible.top + (float)visible.bottom) / sh;
				constexpr float HEAD_FILL = 0.78f;
				float halfX = (float)(visible.right - visible.left) / sw * HEAD_FILL;
				float halfY = (float)(visible.bottom - visible.top) / sh * HEAD_FILL;

				float leftLimit = (midX - halfX) * tanX;
				float rightLimit = (midX + halfX) * tanX;
				float bottomLimit = (midY - halfY) * tanY;
				float topLimit = (midY + halfY) * tanY;

				Vec3 span = headBounds.maxXYZ - headBounds.minXYZ;
				float radius = max(0.01f, 0.5f * Length(span));
				float distance = CAMERA_NEAR_PLANE + radius;
				for (int32 c = 0; c < 8; c++)
				{
					Vec3 corner{
						(c & 1) ? headBounds.maxXYZ.x : headBounds.minXYZ.x,
						(c & 2) ? headBounds.maxXYZ.y : headBounds.minXYZ.y,
						(c & 4) ? headBounds.maxXYZ.z : headBounds.minXYZ.z
					};
					Vec3 q = corner - focusPoint;
					float x = Dot(q, right);
					float y = Dot(q, up);
					float z = Dot(q, forward);
					distance = max(distance, CAMERA_NEAR_PLANE * 2.0f - z);
					distance = max(distance, (x - rightLimit * z) / (halfX * tanX));
					distance = max(distance, (leftLimit * z - x) / (halfX * tanX));
					distance = max(distance, (y - topLimit * z) / (halfY * tanY));
					distance = max(distance, (bottomLimit * z - y) / (halfY * tanY));
				}
				defaultViewDistance = distance;
				cameraEye = focusPoint - forward * distance - right * (midX * tanX * distance) - up * (midY * tanY * distance);
				isViewPlaced = true;
			}

			void PlaceDefaultView()
			{
				ComputeHeadBounds();
				PlaceAngle(0_degrees, 6_degrees);
			}

			void UpdateCamera()
			{
				if (!isViewPlaced) PlaceDefaultView();
				Vec3 forward = ViewForward();
				Vec3 right = NormalizeOr(Cross(forward, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
				Vec3 up = Cross(right, forward);
				Vec3 back = -forward;

				Matrix4x4 rotation = Matrix4x4::Identity();
				rotation.row0 = Vec4{ right.x, up.x, back.x, 0.0f };
				rotation.row1 = Vec4{ right.y, up.y, back.y, 0.0f };
				rotation.row2 = Vec4{ right.z, up.z, back.z, 0.0f };

				Quat q;
				Matrix4x4::GetRotationQuat(rotation, q);

				auto& camera = platform.graphics.camera;
				camera.SetRHProjection(config.stage.cameraFov, CAMERA_NEAR_PLANE, CAMERA_FAR_PLANE);
				camera.SetPosition(cameraEye);
				camera.SetOrientation(q);
			}

			Vec3 PlaceLight(cr_vec3 centre, Degrees azimuthFromFront, Degrees elevation, float radius) const
			{
				Vec3 front = NormalizeOr(TransformDirection(dollModelMatrix, Vec3{ 1, 0, 0 }), Vec3{ 1, 0, 0 });
				Radians base{ atan2f(front.y, front.x) };
				Radians a{ base.radians + azimuthFromFront.ToRadians().radians };
				Radians e = elevation.ToRadians();
				return centre + Vec3{ radius * Cos(e) * Cos(a), radius * Cos(e) * Sin(a), radius * Sin(e) };
			}

			void SetLights()
			{
				auto& sb = platform.graphics.scene.Builder();
				sb.ClearLights();
				sb.SetClearColour(0.05f, 0.06f, 0.08f, 1.0f);

				auto& li = config.lighting;
				Vec3 centre = focusPoint;
				LightSpec key{};
				key.position = PlaceLight(centre, li.keyAzimuth, li.keyElevation, 3.0f);
				key.direction = NormalizeOr(centre - key.position, Vec3{ 0, 0, -1 });
				key.fov = 45_degrees;
				key.diffuse = RGBA(li.keyIntensity, li.keyIntensity * 0.95f, li.keyIntensity * 0.88f, 1.0f);
				key.ambience = RGBA(0.16f, 0.17f, 0.19f, 1.0f);
				key.cutoffAngle = 42_degrees;
				key.cutoffPower = 8.0f;
				key.attenuation = -0.4f;
				key.nearPlane = Metres{ 0.3f };
				key.farPlane = Metres{ 12.0f };
				key.fogConstant = -0.02f;
				key.shadowFudge = 1.0f;

				bool isKeyOn = li.keyIntensity > 0;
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
					sb.SetLightEnabled(slot, intensity > 0);
				};

				spot(1, Degrees{ -(li.keyAzimuth.degrees + 20.0f) }, 16_degrees, 3.0f, RGBA(0.75f, 0.84f, 1.0f, 1.0f), max(li.fillIntensity, 0.8f), 50);
				spot(2, Degrees{ -145.0f }, 30_degrees, 3.0f, RGBA(1.0f, 0.96f, 0.92f, 1.0f), max(li.rimIntensity, 0.7f), 40);
			}

		public:
			HairStage(Platform& _platform) : platform(_platform), cardTextures(CreateHairCardTextures(_platform))
			{
			}

			~HairStage()
			{
				if (isActive) Deactivate();
				if (cardTextures) cardTextures->ReleaseGpu();
			}

			void Free() override
			{
				delete this;
			}

			void Build(const AnimatrixConfig& newConfig) override
			{
				bool wasActive = isActive;
				if (wasActive) Deactivate();
				config = newConfig;
				if (wasActive) Activate();
			}

			void Activate() override
			{
				isActive = true;
				showHair = false;
				isApplied = false;
				Deprecate(floorId);
				BuildFloorMesh();
				floorId = CreateBodyEntity(HAIR_FLOOR_MESH);
				if (auto floor = API::ForIBodyComponent::Get(floorId)) floor->SetModelMatrix(Matrix4x4::Identity());
				CreateDoll();
				if (cardTextures) cardTextures->EnsureGenerated(cardSettings);
				isViewPlaced = false;
				PlaceDefaultView();
				RebuildSceneList();
				SetLights();
				UpdateCamera();
			}

			void Deactivate() override
			{
				if (!isActive) return;
				DestroyDoll();
				Deprecate(floorId);
				isActive = false;
				isViewPlaced = false;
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
				isPresetView = false;
				viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees - dx * DRAG_DEGREES_PER_PIXEL });
				viewPitch = Degrees{ clamp(viewPitch.degrees - dy * DRAG_DEGREES_PER_PIXEL, -FREE_PITCH_LIMIT, FREE_PITCH_LIMIT) };
				UpdateCamera();
			}

			void MoveView(float forward, float right, float up, float speed, Seconds dt) override
			{
				if (!isActive) return;
				float step = speed * (float)dt;
				if (step <= 0.0f) return;
				isPresetView = false;
				Vec3 fwd = ViewForward();
				Vec3 rgt = NormalizeOr(Cross(fwd, Vec3{ 0, 0, 1 }), Vec3{ 0, -1, 0 });
				Vec3 delta = fwd * (forward * step) + rgt * (right * step) + Vec3{ 0, 0, up * step };
				cameraEye = cameraEye + delta;
				UpdateCamera();
			}

			void RotateViewBy(Degrees yaw) override
			{
				if (!isActive) return;
				isPresetView = false;
				viewYaw = Maths::WrapToFullTurn(Degrees{ viewYaw.degrees + yaw.degrees });
				UpdateCamera();
			}

			void ZoomBy(int32 clicks) override
			{
				if (!isActive || clicks == 0) return;
				isPresetView = false;
				float dist = max(0.08f, Length(focusPoint - cameraEye));
				float delta = (float)clicks * dist * 0.12f;
				cameraEye = cameraEye + ViewForward() * delta;
				UpdateCamera();
			}

			void SetViewRect(Vec2i screen, const GuiRect& visible) override
			{
				bool changed = screen.x != viewScreen.x || screen.y != viewScreen.y ||
					visible.left != viewVisible.left || visible.right != viewVisible.right ||
					visible.top != viewVisible.top || visible.bottom != viewVisible.bottom;
				if (!changed) return;
				viewScreen = screen;
				viewVisible = visible;
				if (isActive && isPresetView)
				{
					ComputeHeadBounds();
					PlaceAngle(lastAzimuth, lastElevation);
					UpdateCamera();
				}
			}

			void SetViewAngle(EHairViewAngle angle) override
			{
				if (!isActive) return;
				ComputeHeadBounds();
				switch (angle)
				{
				case EHairViewAngle::Front:            PlaceAngle(0_degrees, 6_degrees); break;
				case EHairViewAngle::Back:             PlaceAngle(180_degrees, 8_degrees); break;
				case EHairViewAngle::Left:             PlaceAngle(-90_degrees, 6_degrees); break;
				case EHairViewAngle::Right:            PlaceAngle(90_degrees, 6_degrees); break;
				case EHairViewAngle::FrontLeft:        PlaceAngle(-45_degrees, 8_degrees); break;
				case EHairViewAngle::FrontRight:       PlaceAngle(45_degrees, 8_degrees); break;
				case EHairViewAngle::BackThreeQuarter: PlaceAngle(135_degrees, 12_degrees); break;
				case EHairViewAngle::Top:              PlaceAngle(0_degrees, 76_degrees); break;
				default:                               PlaceAngle(0_degrees, 6_degrees); break;
				}
				UpdateCamera();
			}

			void ResetView() override
			{
				if (!isActive) return;
				PlaceDefaultView();
				UpdateCamera();
			}

			void SetShowHair(bool show) override
			{
				if (showHair == show) return;
				showHair = show;
				status = showHair ? (isApplied ? "Applied hair cards shown" : "Original hair shown") : "Hair hidden (bald head)";
				RebuildSceneList();
			}

			bool ShowHair() const override { return showHair; }

			void SetCardSettings(const HairCardSettings& settings) override
			{
				cardSettings = settings;
				cardSettings.strandCount = clamp(cardSettings.strandCount, 20, 256);
				cardSettings.hairLength = clamp(cardSettings.hairLength, 0.1f, 1.0f);
				cardSettings.tangleChance = clamp(cardSettings.tangleChance, 0.0f, 1.0f);
				cardSettings.tangleAmount = clamp(cardSettings.tangleAmount, 0.0f, 1.0f);
				cardSettings.seed = clamp(cardSettings.seed, 1, 999);
				if (isActive && cardTextures)
				{
					cardTextures->EnsureGenerated(cardSettings);
				}
			}

			const HairCardSettings& CardSettings() const override { return cardSettings; }

			void ApplyToHairCards() override
			{
				if (!isActive || !hasDoll || !cardTextures) return;
				cardTextures->EnsureGenerated(cardSettings);
				if (!isApplied)
				{
					DestroyAppliedHair();
					for (int32 i = 0; i < hairAppendageCount; i++)
					{
						BuildAppliedHairMesh(i, hairAppendages[i]);
					}
					isApplied = appliedHairCount > 0;
				}
				if (isApplied)
				{
					showHair = true;
					status = "Generated 256x2048 hair strip applied to hair cards";
				}
				else
				{
					status = "No hair card mesh found on doll";
				}
				RebuildSceneList();
			}

			ID_TEXTURE PreviewStripTexture() override
			{
				if (!cardTextures) return ID_TEXTURE::Invalid();
				cardTextures->EnsureGenerated(cardSettings);
				return cardTextures->PreviewTexture(cardSettings.previewMap);
			}

			HairCardTelemetry Telemetry() const override
			{
				HairCardTelemetry t{};
				t.settings = cardSettings;
				t.showHair = showHair;
				t.isApplied = isApplied;
				t.status = status;
				return t;
			}

			cstr Status() const override
			{
				return status.c_str();
			}
		};
	}

	IHairStage* CreateHairStage(Platform& platform)
	{
		return new HairStage(platform);
	}
}
