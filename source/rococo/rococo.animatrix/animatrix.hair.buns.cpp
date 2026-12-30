// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Ring hair bun editor and standalone SEXML bun spec serialization for the Animatrix Hair Editor.

#include "animatrix.h"
#include "animatrix.impl.h"
#include <rococo.maths.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.strings.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.sexml.h>
#include <components/rococo.components.body.h>
#include <RAL/RAL.h>
#include <algorithm>
#include <math.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Components;
using namespace Rococo::Graphics;
using namespace Rococo::Strings;
using namespace Rococo::Sex::SEXML;

namespace Rococo::Animatrix
{
	namespace
	{
		constexpr cstr BUN_DIR_PING = "!animatrix/buns";
		constexpr cstr BUN_EXT = ".bun.sexml";

		Vec3 NormalizeOrBun(cr_vec3 v, cr_vec3 fallback)
		{
			float lenSq = LengthSq(v);
			if (lenSq > 1.0e-10f) return v * (1.0f / sqrtf(lenSq));
			return fallback;
		}

		HairBunSettings ClampBunSettings(const HairBunSettings& in)
		{
			HairBunSettings s = in;
			s.ringCount = clamp(s.ringCount, 1, 8);
			s.ringRadius = clamp(s.ringRadius, 0.010f, 0.120f);
			s.tubeRadius = clamp(s.tubeRadius, 0.004f, 0.050f);
			s.height = clamp(s.height, 0.010f, 0.150f);
			s.tiltDeg = clamp(s.tiltDeg, -60.0f, 60.0f);
			s.twistDeg = clamp(s.twistDeg, -180.0f, 180.0f);
			s.braidPitch = clamp(s.braidPitch, 0.008f, 0.080f);
			s.depthStrength = clamp(s.depthStrength, 0.0f, 2.0f);
			s.seed = clamp(s.seed, 1, 999);
			s.shape = clamp(s.shape, 0, 1);
			s.tailLength = clamp(s.tailLength, 0.05f, 0.80f);
			s.rootRadius = clamp(s.rootRadius, 0.005f, 0.050f);
			s.tipRadius = clamp(s.tipRadius, 0.002f, 0.040f);
			s.curve = clamp(s.curve, 0.0f, 1.0f);
			return s;
		}

		void SanitizeFileStem(cstr rawName, OUT char* outStem, size_t cap)
		{
			if (!outStem || cap == 0) return;
			size_t w = 0;
			if (rawName)
			{
				for (cstr p = rawName; *p && w + 1 < cap; ++p)
				{
					char c = *p;
					bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
					if (ok) outStem[w++] = c;
					else if (c == ' ' && w > 0 && outStem[w - 1] != '_') outStem[w++] = '_';
				}
			}
			while (w > 0 && outStem[w - 1] == '_') w--;
			outStem[w] = 0;
			if (w == 0) SafeFormat(outStem, cap, "bun_001");
		}

		// No ping-path API exists for checking or creating resource directories.
		void EnsureDir(Platform& platform, cstr pingDir)
		{
			WideFilePath sysDir;
			platform.os.installation.ConvertPingPathToSysPath(pingDir, OUT sysDir);
			if (!IO::IsDirectory(sysDir))
			{
				IO::CreateDirectoryFolder(sysDir);
			}
		}

		float ParseFloatAttr(const ISEXMLDirective& d, cstr name, float fallback)
		{
			const auto* a = d.FindAttributeByName(name);
			if (!a) return fallback;
			cstr s = AsString(a->Value()).c_str();
			if (!s || !*s) return fallback;
			return (float)atof(s);
		}

		int32 ParseIntAttr(const ISEXMLDirective& d, cstr name, int32 fallback)
		{
			const auto* a = d.FindAttributeByName(name);
			if (!a) return fallback;
			cstr s = AsString(a->Value()).c_str();
			if (!s || !*s) return fallback;
			return atoi(s);
		}

		void AppendFloatAttr(ISEXMLBuilder& b, cstr name, float v)
		{
			char buf[32] = {};
			SafeFormat(buf, "%.5f", (double)v);
			b.AddAtomicAttribute(name, buf);
		}

		struct HairBun
		{
			uint32 id = 0;
			Vec3 attachPos{ 0.0f, 0.0f, 0.0f };
			Vec3 attachNormal{ 0.0f, 0.0f, 1.0f };
			HairBunSettings settings;
			HString meshName;
			ROID entityId;
			bool hasMesh = false;
			bool dirty = true;
			int32 triCount = 0;
			Vec3 fittedPos{ 0.0f, 0.0f, 0.0f };   // Base centre after seating into the scalp
			Vec3 fittedAxis{ 0.0f, 0.0f, 1.0f };  // Axis from the skull shape
			bool fitted = false;
			bool boundBraid = false;       // The current mesh section holds a braid texture
			float boundBraidDepth = 0.0f;  // Depth strength of the braid texture that mesh section holds
		};

		class HairBunSystem final : public IHairBunSystem
		{
			Platform& platform;
			AutoFree<IHairBraidTextures> braidTextures;
			std::vector<HairBun> buns;
			uint32 nextBunId = 1;
			uint32 nextMeshSerial = 1;
			int32 selectedIndex = -1;
			int32 pickMode = 0; // 0 = idle, 1 = placing new bun, 2 = moving selected bun
			bool hasCursor = false;
			Vec3 cursorPos{ 0.0f, 0.0f, 0.0f };
			Vec3 cursorNormal{ 0.0f, 0.0f, 1.0f };
			HairBunSettings defaultSettings{ };

			// Keeps the braid textures that live bun meshes are bound to. The renderer releases textures immediately,
			// so this runs only after the mesh sections have been replaced or the mesh removed
			void TrimBraidTextures()
			{
				std::vector<float> live;
				for (const auto& b : buns)
				{
					if (b.boundBraid) live.push_back(b.boundBraidDepth);
				}
				braidTextures->ReleaseUnused(live);
			}

			void ReleaseBunMesh(HairBun& bun)
			{
				if (bun.entityId && platform.world.ECS.IsActive(bun.entityId))
				{
					if (auto body = API::ForIBodyComponent::Get(bun.entityId))
					{
						body->SetMesh(ID_SYS_MESH::Invalid());
						body->SetTransparency(1.0f);
					}
					platform.world.ECS.Deprecate(bun.entityId);
				}
				bun.entityId = ROID();
				if (bun.meshName.length() > 0)
				{
					platform.graphics.meshes.Delete(to_fstring(bun.meshName));
					bun.meshName = "";
				}
				bun.hasMesh = false;
				bun.triCount = 0;
				bun.boundBraid = false;
				TrimBraidTextures();
			}

			void FitBun(HairBun& bun, const IHairHeadSurface& surface) const
			{
				bun.settings = ClampBunSettings(bun.settings);
				float foot = bun.settings.ringRadius + bun.settings.tubeRadius;
				bun.fittedAxis = HairBunSkullAxis(surface, bun.attachPos, foot, bun.attachNormal);
				bun.fittedPos = HairBunSeatedPos(surface, bun.attachPos, bun.fittedAxis, bun.settings);
				bun.fitted = surface.IsValid();
			}

			void BuildBunMesh(HairBun& bun, const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings)
			{
				FitBun(bun, surface);
				textures.EnsureGenerated(cardSettings);
				auto& mb = platform.graphics.meshes;
				if (bun.meshName.length() == 0)
				{
					for (;;)
					{
						char nameBuf[64] = {};
						SafeFormat(nameBuf, "animatrix.hair.bun.%u", nextMeshSerial++);
						ID_SYS_MESH existingId;
						AABB existingBounds{};
						if (!mb.TryGetByName(nameBuf, OUT existingId, OUT existingBounds))
						{
							bun.meshName = nameBuf;
							break;
						}
					}
				}

				std::vector<ObjectVertex> verts;
				EmitHairBunVertices(bun.fitted ? bun.fittedPos : bun.attachPos, bun.fitted ? bun.fittedAxis : bun.attachNormal, bun.settings, &*braidTextures, OUT verts);
				if (verts.size() < 3)
				{
					ReleaseBunMesh(bun);
					return;
				}

				mb.Begin(to_fstring(bun.meshName));
				for (size_t i = 0; i + 2 < verts.size(); i += 3)
				{
					mb.AddTriangle(verts[i], verts[i + 1], verts[i + 2]);
				}
				mb.End(false, false);

				ID_SYS_MESH meshId;
				AABB meshBounds{};
				if (mb.TryGetByName(bun.meshName.c_str(), OUT meshId, OUT meshBounds))
				{
					mb.SetShadowCasting(to_fstring(bun.meshName), true);
					RAL::RALMeshSection section{};
					section.firstVertex = 0;
					section.vertexCount = (uint32)verts.size();
					// The braid maps, and the hair card palette so the bun takes the same root, tip and variation colours as the rest of the hair
					braidTextures->GetMaps(bun.settings.depthStrength, bun.settings.shape == 1, OUT section.colour, OUT section.normal, OUT section.srmf, OUT section.hairTangent);
					section.hairPalette = textures.PaletteTexture();
					section.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cns.clip.hair.braid.ps");
					section.isTwoSided = true;
					section.isAlphaClipped = true;
					platform.graphics.renderer.Meshes().SetMeshSections(meshId, &section, 1);
					bun.boundBraid = true;
					bun.boundBraidDepth = bun.settings.depthStrength;
					TrimBraidTextures();

					if (!bun.entityId || !platform.world.ECS.IsActive(bun.entityId))
					{
						bun.entityId = platform.world.ECS.NewROID();
						auto body = API::ForIBodyComponent::Add(bun.entityId);
						body->SetMesh(meshId);
						body->SetModelMatrix(Matrix4x4::Identity());
						body->SetScale(Vec3{ 1.0f, 1.0f, 1.0f });
						body->SetTransparency(0.0f);
					}
					else if (auto body = API::ForIBodyComponent::Get(bun.entityId))
					{
						body->SetMesh(meshId);
						body->SetTransparency(0.0f);
					}
					bun.hasMesh = true;
					bun.dirty = false;
					bun.triCount = (int32)(verts.size() / 3);
				}
			}

		public:
			explicit HairBunSystem(Platform& _platform) : platform(_platform), braidTextures(CreateHairBraidTextures(_platform)) { defaultSettings.shape = 1; }

			~HairBunSystem()
			{
				Clear();
			}

			void Free() override { delete this; }

			void Clear() override
			{
				for (auto& b : buns) ReleaseBunMesh(b);
				buns.clear();
				selectedIndex = -1;
				pickMode = 0;
				hasCursor = false;
			}

			void BeginNewBun() override
			{
				pickMode = (pickMode == 1) ? 0 : 1;
				hasCursor = false;
			}

			void BeginMoveBun() override
			{
				if (selectedIndex < 0 || (size_t)selectedIndex >= buns.size())
				{
					pickMode = 0;
					return;
				}
				pickMode = (pickMode == 2) ? 0 : 2;
				hasCursor = false;
			}

			void CancelPick() override
			{
				pickMode = 0;
				hasCursor = false;
			}

			int32 PickMode() const override { return pickMode; }

			void SelectBun(int32 index) override
			{
				if (index < 0 || (size_t)index >= buns.size()) selectedIndex = -1;
				else selectedIndex = index;
				if (pickMode == 2 && selectedIndex < 0) pickMode = 0;
			}

			void DeleteSelectedBun() override
			{
				if (selectedIndex < 0 || (size_t)selectedIndex >= buns.size()) return;
				ReleaseBunMesh(buns[(size_t)selectedIndex]);
				buns.erase(buns.begin() + selectedIndex);
				if (buns.empty()) selectedIndex = -1;
				else selectedIndex = min(selectedIndex, (int32)buns.size() - 1);
				pickMode = 0;
			}

			void SetSelectedSettings(const HairBunSettings& settings) override
			{
				HairBunSettings clamped = ClampBunSettings(settings);
				defaultSettings = clamped;
				if (selectedIndex >= 0 && (size_t)selectedIndex < buns.size())
				{
					buns[(size_t)selectedIndex].settings = clamped;
					buns[(size_t)selectedIndex].dirty = true;
				}
			}

			void GetLiveBraidTextures(OUT ID_TEXTURE& scales, OUT ID_TEXTURE& normal, OUT ID_TEXTURE& srmf, OUT ID_TEXTURE& tangent, OUT bool& isStraight, OUT float& depthStrength) override
			{
				const HairBunSettings s = SelectedSettings();
				isStraight = (s.shape == 1);
				depthStrength = s.depthStrength;
				braidTextures->GetMaps(s.depthStrength, isStraight, OUT scales, OUT normal, OUT srmf, OUT tangent);
			}

			HairBunSettings SelectedSettings() const override
			{
				if (selectedIndex >= 0 && (size_t)selectedIndex < buns.size())
				{
					return buns[(size_t)selectedIndex].settings;
				}
				return defaultSettings;
			}

			void HoverAt(cr_vec3 rayOrig, cr_vec3 rayDir, const IHairHeadSurface& surface) override
			{
				hasCursor = false;
				if (pickMode == 0 || !surface.IsValid()) return;
				Vec3 hitPos{ 0.0f, 0.0f, 0.0f };
				Vec3 hitNormal{ 0.0f, 0.0f, 1.0f };
				if (surface.RayPick(rayOrig, rayDir, OUT hitPos, OUT hitNormal))
				{
					hasCursor = true;
					cursorPos = hitPos;
					cursorNormal = hitNormal;
				}
			}

			bool ClickAt(cr_vec3 rayOrig, cr_vec3 rayDir, const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings, OUT HString& outStatus) override
			{
				if (pickMode == 0) return false;
				if (!surface.IsValid())
				{
					outStatus = "No active head surface";
					return true;
				}
				Vec3 hitPos{ 0.0f, 0.0f, 0.0f };
				Vec3 hitNormal{ 0.0f, 0.0f, 1.0f };
				if (!surface.RayPick(rayOrig, rayDir, OUT hitPos, OUT hitNormal))
				{
					outStatus = "Click on the head to place the bun";
					return true;
				}

				if (pickMode == 1)
				{
					HairBun bun;
					bun.id = nextBunId++;
					bun.attachPos = hitPos;
					bun.attachNormal = NormalizeOrBun(hitNormal, Vec3{ 0.0f, 0.0f, 1.0f });
					bun.settings = ClampBunSettings(defaultSettings);
					bun.settings.seed = (int32)((bun.id * 29u) % 999u) + 1;
					buns.push_back(std::move(bun));
					selectedIndex = (int32)buns.size() - 1;
					BuildBunMesh(buns[(size_t)selectedIndex], surface, textures, cardSettings);
					pickMode = 0;
					hasCursor = false;
					char msg[128] = {};
					SafeFormat(msg, "Bun %u placed (%d tris)", buns[(size_t)selectedIndex].id, (int)buns[(size_t)selectedIndex].triCount);
					outStatus = msg;
					return true;
				}

				if (pickMode == 2 && selectedIndex >= 0 && (size_t)selectedIndex < buns.size())
				{
					HairBun& bun = buns[(size_t)selectedIndex];
					bun.attachPos = hitPos;
					bun.attachNormal = NormalizeOrBun(hitNormal, Vec3{ 0.0f, 0.0f, 1.0f });
					bun.dirty = true;
					BuildBunMesh(bun, surface, textures, cardSettings);
					pickMode = 0;
					hasCursor = false;
					char msg[128] = {};
					SafeFormat(msg, "Bun %u moved", bun.id);
					outStatus = msg;
					return true;
				}

				pickMode = 0;
				return true;
			}

			bool GenerateSelected(const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings) override
			{
				if (selectedIndex < 0 || (size_t)selectedIndex >= buns.size()) return false;
				BuildBunMesh(buns[(size_t)selectedIndex], surface, textures, cardSettings);
				return true;
			}

			void RefitToScalp(const IHairHeadSurface& surface, IHairCardTextures& textures, const HairCardSettings& cardSettings) override
			{
				for (auto& bun : buns)
				{
					if (bun.hasMesh) BuildBunMesh(bun, surface, textures, cardSettings);
					else FitBun(bun, surface);
				}
			}

			void RefreshTextures(IHairCardTextures& textures) override
			{
				for (auto& bun : buns)
				{
					if (!bun.hasMesh || bun.meshName.length() == 0) continue;
					ID_SYS_MESH meshId;
					AABB bounds{};
					if (!platform.graphics.meshes.TryGetByName(bun.meshName.c_str(), OUT meshId, OUT bounds)) continue;
					RAL::RALMeshSection section{};
					section.firstVertex = 0;
					section.vertexCount = (uint32)(bun.triCount * 3);
					// The braid maps, and the hair card palette so the bun takes the same root, tip and variation colours as the rest of the hair
					braidTextures->GetMaps(bun.settings.depthStrength, bun.settings.shape == 1, OUT section.colour, OUT section.normal, OUT section.srmf, OUT section.hairTangent);
					section.hairPalette = textures.PaletteTexture();
					section.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cns.clip.hair.braid.ps");
					section.isTwoSided = true;
					section.isAlphaClipped = true;
					platform.graphics.renderer.Meshes().SetMeshSections(meshId, &section, 1);
					bun.boundBraid = true;
					bun.boundBraidDepth = bun.settings.depthStrength;
					TrimBraidTextures();
				}
			}

			void AppendSceneEntities(ISceneBuilder& sb) const override
			{
				for (const auto& bun : buns)
				{
					if (bun.hasMesh && bun.entityId) sb.AddDynamicObject(bun.entityId);
				}
			}

			void AppendAllVertices(const Matrix4x4& worldToHeadLocal, const IHairHeadSurface& surface, OUT std::vector<ObjectVertex>& outVerts, OUT std::vector<HairBunVertexRange>& outRanges) const override
			{
				for (const auto& bunIn : buns)
				{
					if (!bunIn.hasMesh) continue;
					HairBunVertexRange range{};
					range.firstVertex = (uint32)outVerts.size();
					HairBun bun = bunIn;
					FitBun(bun, surface);
					Vec3 localPos = TransformPosition(worldToHeadLocal, bun.fitted ? bun.fittedPos : bun.attachPos);
					Vec3 localNorm = NormalizeOrBun(TransformDirection(worldToHeadLocal, bun.fitted ? bun.fittedAxis : bun.attachNormal), Vec3{ 0.0f, 0.0f, 1.0f });
					EmitHairBunVertices(localPos, localNorm, bun.settings, &*braidTextures, OUT outVerts);
					range.vertexCount = (uint32)outVerts.size() - range.firstVertex;
					range.depthStrength = bun.settings.depthStrength;
					range.shape = bun.settings.shape;
					if (range.vertexCount > 0) outRanges.push_back(range);
				}
			}

			void ExportRecords(const Matrix4x4& worldToHeadLocal, OUT std::vector<HairStyleBunRecord>& outRecords) const override
			{
				outRecords.clear();
				for (const auto& bun : buns)
				{
					HairStyleBunRecord rec{};
					rec.attachPos = TransformPosition(worldToHeadLocal, bun.attachPos);
					rec.attachNormal = NormalizeOrBun(TransformDirection(worldToHeadLocal, bun.attachNormal), Vec3{ 0.0f, 0.0f, 1.0f });
					rec.settings = bun.settings;
					outRecords.push_back(rec);
				}
			}

			void ImportRecords(
				const std::vector<HairStyleBunRecord>& records,
				const Matrix4x4& headLocalToWorld,
				const IHairHeadSurface& surface,
				IHairCardTextures& textures,
				const HairCardSettings& cardSettings) override
			{
				Clear();
				for (const auto& rec : records)
				{
					HairBun bun;
					bun.id = nextBunId++;
					bun.attachPos = TransformPosition(headLocalToWorld, rec.attachPos);
					bun.attachNormal = NormalizeOrBun(TransformDirection(headLocalToWorld, rec.attachNormal), Vec3{ 0.0f, 0.0f, 1.0f });
					if (surface.IsValid())
					{
						surface.ProjectToScalp(bun.attachPos, OUT bun.attachNormal);
					}
					bun.settings = ClampBunSettings(rec.settings);
					buns.push_back(std::move(bun));
					BuildBunMesh(buns.back(), surface, textures, cardSettings);
				}
				if (!buns.empty()) selectedIndex = 0;
			}

			void GetOverlay(OUT HairPartingOverlay& overlay) const override
			{
				overlay.bunPickMode = pickMode;
				overlay.hasBunCursor = hasCursor;
				overlay.bunCursorPos = cursorPos;
				overlay.hasSelectedBun = (selectedIndex >= 0 && (size_t)selectedIndex < buns.size());
				if (overlay.hasSelectedBun)
				{
					const HairBun& bun = buns[(size_t)selectedIndex];
					overlay.selectedBunPos = bun.attachPos;
					if (bun.fitted)
					{
						const Vec3& N = bun.fittedAxis;
						Vec3 ref = (fabsf(N.z) < 0.9f) ? Vec3{ 0.0f, 0.0f, 1.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
						Vec3 u = NormalizeOrBun(Cross(ref, N), Vec3{ 1.0f, 0.0f, 0.0f });
						Vec3 v = NormalizeOrBun(Cross(N, u), Vec3{ 0.0f, 1.0f, 0.0f });
						float foot = bun.settings.ringRadius + bun.settings.tubeRadius;
						overlay.hasBunAxis = true;
						overlay.bunAxisBase = bun.fittedPos;
						overlay.bunAxisTip = bun.fittedPos + N * max(0.02f, bun.settings.height);
						overlay.bunRingCount = HairPartingOverlay::BUN_RING_PTS;
						for (int32 i = 0; i < HairPartingOverlay::BUN_RING_PTS; i++)
						{
							float a = 2.0f * PI() * (float)i / (float)HairPartingOverlay::BUN_RING_PTS;
							overlay.bunRing[i] = bun.fittedPos + u * (foot * cosf(a)) + v * (foot * sinf(a)) + N * 0.001f;
						}
					}
				}
			}

			void FillTelemetry(OUT HairCardTelemetry& telemetry) const override
			{
				telemetry.bunPickMode = pickMode;
				telemetry.bunCount = (int32)buns.size();
				telemetry.selectedBunIndex = selectedIndex;
				int32 listed = min((int32)buns.size(), HairCardTelemetry::MAX_BUN_NAMES);
				for (int32 i = 0; i < listed; i++)
				{
					telemetry.bunIds[i] = buns[(size_t)i].id;
				}
				if (selectedIndex >= 0 && (size_t)selectedIndex < buns.size())
				{
					const HairBun& b = buns[(size_t)selectedIndex];
					telemetry.bunSettings = b.settings;
					telemetry.bunState = !b.hasMesh ? 1 : b.dirty ? 2 : 3;
					telemetry.activeBunTriangles = b.triCount;
				}
				else
				{
					telemetry.bunSettings = defaultSettings;
					telemetry.bunState = 0;
					telemetry.activeBunTriangles = 0;
				}
			}
		};
	}

	Vec3 HairBunSkullAxis(const IHairHeadSurface& surface, cr_vec3 attachPos, float footprint, cr_vec3 fallback)
	{
		Vec3 fb = NormalizeOrBun(fallback, Vec3{ 0.0f, 0.0f, 1.0f });
		if (!surface.IsValid()) return fb;
		Vec3 centre = surface.CraniumCentre();
		Vec3 axis = NormalizeOrBun(attachPos - centre, fb);
		// Average the outward directions of scalp points spread over the bun footprint, so one dent or ridge does not tilt the bun
		Vec3 ref = (fabsf(axis.z) < 0.9f) ? Vec3{ 0.0f, 0.0f, 1.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
		Vec3 u = NormalizeOrBun(Cross(ref, axis), Vec3{ 1.0f, 0.0f, 0.0f });
		Vec3 v = NormalizeOrBun(Cross(axis, u), Vec3{ 0.0f, 1.0f, 0.0f });
		Vec3 sum = axis;
		const int32 SAMPLES = 12;
		float ring = max(0.01f, footprint * 0.6f);
		for (int32 i = 0; i < SAMPLES; i++)
		{
			float a = 2.0f * PI() * (float)i / (float)SAMPLES;
			Vec3 q = attachPos + u * (ring * cosf(a)) + v * (ring * sinf(a));
			Vec3 n{ 0.0f, 0.0f, 1.0f };
			surface.ProjectToScalp(q, OUT n);
			Vec3 d = q - centre;
			if (LengthSq(d) > 1.0e-8f) sum = sum + NormalizeOrBun(d, axis);
		}
		axis = NormalizeOrBun(sum, axis);
		// Keep the axis pointing out of the head
		if (Dot(axis, attachPos - centre) < 0.0f) axis = -axis;
		return axis;
	}

	Vec3 HairBunSeatedPos(const IHairHeadSurface& surface, cr_vec3 attachPos, cr_vec3 axis, const HairBunSettings& settings)
	{
		if (!surface.IsValid()) return attachPos - axis * 0.002f;
		HairBunSettings s = settings;
		s.tubeRadius = clamp(s.tubeRadius, 0.004f, 0.050f);
		s.ringRadius = clamp(s.ringRadius, 0.010f, 0.120f);
		// Outer edge of the base: the bottom ring centre circle plus its tube
		float foot = s.ringRadius + s.tubeRadius;
		Vec3 ref = (fabsf(axis.z) < 0.9f) ? Vec3{ 0.0f, 0.0f, 1.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
		Vec3 u = NormalizeOrBun(Cross(ref, axis), Vec3{ 1.0f, 0.0f, 0.0f });
		Vec3 v = NormalizeOrBun(Cross(axis, u), Vec3{ 0.0f, 1.0f, 0.0f });
		float sink = 0.002f;
		const int32 SAMPLES = 24;
		for (int32 i = 0; i < SAMPLES; i++)
		{
			float a = 2.0f * PI() * (float)i / (float)SAMPLES;
			Vec3 rim = attachPos + u * (foot * cosf(a)) + v * (foot * sinf(a));
			Vec3 scalp = rim;
			Vec3 n{ 0.0f, 0.0f, 1.0f };
			surface.ProjectToScalp(scalp, OUT n);
			// How far the rim point floats outside the scalp, measured along the axis
			float gap = Dot(rim - scalp, axis);
			if (gap > sink) sink = gap;
		}
		sink = min(sink, 0.06f);
		return attachPos - axis * sink;
	}

	namespace
	{
		constexpr float BUN_TOP_RING_SCALE = 0.55f;      // Radius of the top ring as a fraction of the bottom ring radius, so the stack narrows to a dome
		constexpr int32 BUN_TUBE_SEGMENTS = 14;          // Minimum quads round the tube of a ring
		constexpr int32 BUN_SEGMENTS_PER_PLAIT = 12;     // Quads round the tube for each plait laid round it, so the displaced lobes are resolved
		constexpr int32 BUN_SEGMENTS_PER_BRAID_PERIOD = 8; // Quads along the ring for each braid period, so the displaced lobes are resolved
		constexpr float BUN_MIN_RING_STEP_RAD = 0.12f;   // Radians, largest step round a ring, about 7 degrees, for a smooth silhouette
		constexpr int32 BUN_MIN_RING_SEGMENTS = 24;
		constexpr int32 BUN_MAX_TRIANGLES_PER_RING = 12000;  // Limits the tessellation of one ring
		constexpr int32 BUN_MAX_RING_TRIANGLES = 48000;      // Limits the tessellation of all rings of one bun
		constexpr int32 BUN_MAX_RING_SEGMENTS = 320;
		constexpr float BUN_CAP_OVERLAP = 0.35f;         // Cap edge reaches this fraction of a tube radius into the top ring, so no gap shows
		constexpr float BUN_CORE_INSET = 0.6f;           // Core radius inside the ring centre circles, in tube radii, closing gaps between stacked rings
		constexpr int32 BUN_CAP_RINGS = 3;               // Concentric rings of vertices on the top cap
		constexpr float BUN_DEG_TO_RAD = 3.14159265f / 180.0f;

		void AddTri(OUT std::vector<Graphics::ObjectVertex>& out, const ObjectVertex& a, const ObjectVertex& b, const ObjectVertex& c, cr_vec3 outward)
		{
			Vec3 faceN = Cross(b.position - a.position, c.position - a.position);
			if (Dot(faceN, outward) < 0.0f)
			{
				out.push_back(a);
				out.push_back(c);
				out.push_back(b);
			}
			else
			{
				out.push_back(a);
				out.push_back(b);
				out.push_back(c);
			}
		}

		ObjectVertex MakeVertex(cr_vec3 p, cr_vec3 n, float u, float v)
		{
			ObjectVertex ov{};
			ov.position = p;
			ov.normal = n;
			ov.uv = Vec2{ u, v };
			ov.material = MaterialVertexData::Untextured(RGBAb(255, 255, 255, 255), 0.5f);
			return ov;
		}

		// Plaits laid side by side round the tube, a whole number so the texture joins round the tube, chosen so one plait is about as wide as one braid period is long
		int32 PlaitsRoundTube(float tubeR, float braidPitch)
		{
			const float tubeCircumference = 2.0f * PI() * tubeR;
			return clamp((int32)floorf(tubeCircumference / max(braidPitch, 0.001f) + 0.5f), 1, 8);
		}

		// Texture repeats along the ring: one repeat holds HAIR_BRAID_PERIODS_PER_REPEAT braid periods, and braid pitch is the length of one period
		int32 TextureRepeatsAlong(float circumference, float braidPitch)
		{
			const float repeatLength = braidPitch * (float)HAIR_BRAID_PERIODS_PER_REPEAT;
			return max(1, (int32)floorf(circumference / max(repeatLength, 0.001f) + 0.5f));
		}

		// One ring: a tube of radius tubeR bent round a circle of radius ringR, centred at centre in the plane of U and V, axis N.
		// V runs round the ring with a whole number of texture repeats, U a whole number of plaits round the tube. The seam duplicates vertices so no triangle spans a UV jump
		void EmitRing(cr_vec3 centre, cr_vec3 U, cr_vec3 V, cr_vec3 N, float ringR, float tubeR, float braidPitch, float twistTurns, float depthStrength, int32 ringCount, const IHairBraidTextures* braids, OUT std::vector<Graphics::ObjectVertex>& out)
		{
			const float circumference = 2.0f * PI() * ringR;
			const int32 repeats = TextureRepeatsAlong(circumference, braidPitch);
			const int32 plaits = PlaitsRoundTube(tubeR, braidPitch);
			int32 segments = (int32)ceilf(2.0f * PI() / BUN_MIN_RING_STEP_RAD);
			segments = max(segments, repeats * HAIR_BRAID_PERIODS_PER_REPEAT * BUN_SEGMENTS_PER_BRAID_PERIOD);
			segments = clamp(segments, BUN_MIN_RING_SEGMENTS, BUN_MAX_RING_SEGMENTS);
			int32 tubeSegments = max(BUN_TUBE_SEGMENTS, plaits * BUN_SEGMENTS_PER_PLAIT);
			const int32 triangleLimit = min(BUN_MAX_TRIANGLES_PER_RING, BUN_MAX_RING_TRIANGLES / max(ringCount, 1));
			if (2 * segments * tubeSegments > triangleLimit)
			{
				const float scale = sqrtf((float)triangleLimit / (float)(2 * segments * tubeSegments));
				segments = max(8, (int32)floorf((float)segments * scale));
				tubeSegments = max(8, (int32)floorf((float)tubeSegments * scale));
			}

			// Sample the braid relief once per grid point. The closing row and column reuse the first, so the seams have no crack
			std::vector<float> reliefGrid((size_t)segments * (size_t)tubeSegments, 0.0f);
			if (braids && depthStrength > 0.0f)
			{
				for (int32 i = 0; i < segments; i++)
				{
					for (int32 j = 0; j < tubeSegments; j++)
					{
						const float u = (float)plaits * (float)j / (float)tubeSegments;
						const float v = (float)repeats * (float)i / (float)segments + twistTurns;
						reliefGrid[(size_t)i * (size_t)tubeSegments + (size_t)j] = braids->SampleRelief(depthStrength, u, v);
					}
				}
			}

			for (int32 i = 0; i < segments; i++)
			{
				for (int32 j = 0; j < tubeSegments; j++)
				{
					ObjectVertex q[4] = {};
					Vec3 outward{ 0.0f, 0.0f, 1.0f };
					for (int32 c = 0; c < 4; c++)
					{
						int32 ii = i + (c >> 1);
						int32 jj = j + (c & 1);
						// The seam duplicates the UVs, but takes exactly the same position as the start of the ring or tube
						float phi = 2.0f * PI() * (float)(ii % segments) / (float)segments;
						float psi = 2.0f * PI() * (float)(jj % tubeSegments) / (float)tubeSegments;
						Vec3 radial = U * cosf(phi) + V * sinf(phi);
						// psi = 0 on the outside of the ring, pi/2 on top
						Vec3 n = radial * cosf(psi) + N * sinf(psi);
						float v = (float)repeats * (float)ii / (float)segments + twistTurns;
						float u = (float)plaits * (float)jj / (float)tubeSegments;
						// Displace the tube by the same braid relief and UVs as the texture, so the lobes stand out of the silhouette.
						// Keep the smooth tube normal: the normal map already supplies the braid relief, and tilting both would count it twice
						float relief = reliefGrid[(size_t)(ii % segments) * (size_t)tubeSegments + (size_t)(jj % tubeSegments)];
						float radius = tubeR * (1.0f + relief);
						Vec3 p = centre + radial * (ringR + radius * cosf(psi)) + N * (radius * sinf(psi));
						q[c] = MakeVertex(p, n, u, v);
						if (c == 0) outward = n;
					}
					AddTri(OUT out, q[0], q[2], q[3], outward);
					AddTri(OUT out, q[0], q[3], q[1], outward);
				}
			}
		}

		// Closes the top of the bun with a slightly domed cap, so the scalp cannot be seen through the hole of the top ring.
		// The braid texture is laid on it with V running round the cap, continuing the direction of the rings
		void EmitTopCap(cr_vec3 centre, cr_vec3 U, cr_vec3 V, cr_vec3 N, float capR, float domeH, float braidPitch, float twistTurns, OUT std::vector<Graphics::ObjectVertex>& out)
		{
			const int32 repeats = TextureRepeatsAlong(2.0f * PI() * capR, braidPitch);
			int32 segments = clamp((int32)ceilf(2.0f * PI() / BUN_MIN_RING_STEP_RAD), BUN_MIN_RING_SEGMENTS, BUN_MAX_RING_SEGMENTS);
			auto capPoint = [&](float phi, float r, OUT Vec3& p, OUT Vec3& n)
			{
				float t = capR > 1.0e-5f ? r / capR : 0.0f;
				Vec3 radial = U * cosf(phi) + V * sinf(phi);
				p = centre + radial * r + N * (domeH * (1.0f - t * t));
				n = NormalizeOrBun(N + radial * (2.0f * domeH * t / max(capR, 1.0e-5f)), N);
			};
			// Centre fan
			for (int32 i = 0; i < segments; i++)
			{
				float phi0 = 2.0f * PI() * (float)i / (float)segments;
				float phi1 = 2.0f * PI() * (float)(i + 1) / (float)segments;
				float r1 = capR / (float)BUN_CAP_RINGS;
				Vec3 pc{ 0, 0, 0 }, nc{ 0, 0, 1 }, p0{ 0, 0, 0 }, n0{ 0, 0, 1 }, p1{ 0, 0, 0 }, n1{ 0, 0, 1 };
				capPoint(0.0f, 0.0f, OUT pc, OUT nc);
				capPoint(phi0, r1, OUT p0, OUT n0);
				capPoint(phi1, r1, OUT p1, OUT n1);
				float uCentre = 0.25f;
				ObjectVertex c = MakeVertex(pc, nc, uCentre, twistTurns);
				ObjectVertex a = MakeVertex(p0, n0, uCentre + 0.25f / (float)BUN_CAP_RINGS, (float)repeats * (float)i / (float)segments + twistTurns);
				ObjectVertex b = MakeVertex(p1, n1, uCentre + 0.25f / (float)BUN_CAP_RINGS, (float)repeats * (float)(i + 1) / (float)segments + twistTurns);
				AddTri(OUT out, c, a, b, N);
			}
			for (int32 k = 1; k < BUN_CAP_RINGS; k++)
			{
				float ra = capR * (float)k / (float)BUN_CAP_RINGS;
				float rb = capR * (float)(k + 1) / (float)BUN_CAP_RINGS;
				for (int32 i = 0; i < segments; i++)
				{
					ObjectVertex q[4] = {};
					for (int32 c = 0; c < 4; c++)
					{
						int32 ii = i + (c >> 1);
						float rr = (c & 1) ? rb : ra;
						float phi = 2.0f * PI() * (float)ii / (float)segments;
						Vec3 p{ 0, 0, 0 }, n{ 0, 0, 1 };
						capPoint(phi, rr, OUT p, OUT n);
						float u = 0.25f + 0.25f * rr / capR;
						q[c] = MakeVertex(p, n, u, (float)repeats * (float)ii / (float)segments + twistTurns);
					}
					AddTri(OUT out, q[0], q[2], q[3], N);
					AddTri(OUT out, q[0], q[3], q[1], N);
				}
			}
		}

		// A core inside the rings, from the scalp up to the top cap, so gaps between stacked rings show hair and not the scalp
		void EmitCore(cr_vec3 base, cr_vec3 U, cr_vec3 V, cr_vec3 N, float coreR, float zBottom, float zTop, float braidPitch, float twistTurns, OUT std::vector<Graphics::ObjectVertex>& out)
		{
			if (zTop <= zBottom || coreR <= 0.001f) return;
			const int32 repeats = TextureRepeatsAlong(2.0f * PI() * coreR, braidPitch);
			int32 segments = clamp((int32)ceilf(2.0f * PI() / BUN_MIN_RING_STEP_RAD), BUN_MIN_RING_SEGMENTS, BUN_MAX_RING_SEGMENTS);
			for (int32 i = 0; i < segments; i++)
			{
				ObjectVertex q[4] = {};
				Vec3 outward{ 0, 0, 1 };
				for (int32 c = 0; c < 4; c++)
				{
					int32 ii = i + (c >> 1);
					float phi = 2.0f * PI() * (float)ii / (float)segments;
					Vec3 radial = U * cosf(phi) + V * sinf(phi);
					float z = (c & 1) ? zTop : zBottom;
					// U runs up the core, once round the braid texture over the core's circumference, so the frame is not degenerate
						float u = 0.5f + (z - zBottom) / max(2.0f * PI() * coreR, 0.001f);
						q[c] = MakeVertex(base + radial * coreR + N * z, radial, u, (float)repeats * (float)ii / (float)segments + twistTurns);
					if (c == 0) outward = radial;
				}
				AddTri(OUT out, q[0], q[2], q[3], outward);
				AddTri(OUT out, q[0], q[3], q[1], outward);
			}
		}
	}

		constexpr float TAIL_OVAL_DEPTH = 0.72f;          // Depth of the plait cross section as a fraction of its width
		constexpr float TAIL_UNWRAP_ASPECT = 6.0f / 1.62f; // Length of one braid texture repeat divided by the width of one plait, from the unwrap
		constexpr float TAIL_PITCH_REFERENCE = 0.025f;    // Metres, default braid pitch, at which the lobe aspect matches the unwrap
		constexpr int32 TAIL_LENGTH_SEGMENTS = 96;        // Segments along the ponytail, enough for the braid lobes
		constexpr int32 TAIL_TUBE_SEGMENTS = 36;          // Segments round the ponytail tube
				constexpr float TAIL_ROOT_SINK = 0.012f;          // Metres the root is pushed into the scalp so the open root is hidden
		constexpr float TAIL_TIP_CAP = 0.35f;             // Tip cap length as a fraction of the tip radius

		Vec3 BezierPoint(cr_vec3 p0, cr_vec3 p1, cr_vec3 p2, cr_vec3 p3, float t)
		{
			const float u = 1.0f - t;
			return p0 * (u * u * u) + p1 * (3.0f * u * u * t) + p2 * (3.0f * u * t * t) + p3 * (t * t * t);
		}

		Vec3 BezierTangent(cr_vec3 p0, cr_vec3 p1, cr_vec3 p2, cr_vec3 p3, float t)
		{
			const float u = 1.0f - t;
			return (p1 - p0) * (3.0f * u * u) + (p2 - p1) * (6.0f * u * t) + (p3 - p2) * (3.0f * t * t);
		}

		// Curved tapered ponytail: one untwisted three strand plait wrapped once round the tube.
		// The centre line leaves along the scalp normal and bends to hang down. The plait face is kept facing outward.
		void EmitPonytail(cr_vec3 attachPos, cr_vec3 attachNormal, const HairBunSettings& s, const IHairBraidTextures* braids, OUT std::vector<Graphics::ObjectVertex>& out)
		{
			const Vec3 N = NormalizeOrBun(attachNormal, Vec3{ 0.0f, 0.0f, 1.0f });
			const Vec3 down{ 0.0f, 0.0f, -1.0f };
			Vec3 hang = down - N * Dot(down, N);
			if (LengthSq(hang) < 1.0e-6f) hang = Vec3{ 0.0f, -1.0f, 0.0f } - N * Dot(Vec3{ 0.0f, -1.0f, 0.0f }, N);
			hang = NormalizeOrBun(hang, Vec3{ 0.0f, 0.0f, -1.0f });

			// Twist turns the hanging direction round the scalp normal, tilt leans the leaving direction
			const float twistRad = s.twistDeg * BUN_DEG_TO_RAD;
			Vec3 side = NormalizeOrBun(Cross(N, hang), Vec3{ 1.0f, 0.0f, 0.0f });
			hang = NormalizeOrBun(hang * cosf(twistRad) + side * sinf(twistRad), hang);
			const float tiltRad = s.tiltDeg * BUN_DEG_TO_RAD;
			Vec3 leave = NormalizeOrBun(N * cosf(tiltRad) + hang * sinf(tiltRad), N);

			const float length = s.tailLength;
			const float curve = s.curve;
			const Vec3 root = attachPos - N * TAIL_ROOT_SINK;
			const float outReach = length * (0.42f - 0.22f * curve);
			const float drop = length * (0.55f + 0.25f * curve);
			const Vec3 p0 = root;
			const Vec3 p1 = root + leave * (length * (0.38f - 0.16f * curve));
			const Vec3 p3 = root + leave * outReach + hang * drop;
			const Vec3 p2 = p3 - hang * (length * (0.18f + 0.28f * curve));

			const int32 segments = TAIL_LENGTH_SEGMENTS;
			const int32 tubeSegments = TAIL_TUBE_SEGMENTS;
			std::vector<Vec3> centre((size_t)segments + 1);
			std::vector<Vec3> tangent((size_t)segments + 1);
			std::vector<Vec3> face((size_t)segments + 1);
			std::vector<Vec3> across((size_t)segments + 1);
			std::vector<float> arc((size_t)segments + 1, 0.0f);
			std::vector<float> radius((size_t)segments + 1, 0.0f);
			std::vector<float> texV((size_t)segments + 1, 0.0f);

			for (int32 i = 0; i <= segments; i++)
			{
				const float t = (float)i / (float)segments;
				centre[(size_t)i] = BezierPoint(p0, p1, p2, p3, t);
				tangent[(size_t)i] = NormalizeOrBun(BezierTangent(p0, p1, p2, p3, t), leave);
				radius[(size_t)i] = s.rootRadius + (s.tipRadius - s.rootRadius) * t;
				if (i > 0) arc[(size_t)i] = arc[(size_t)i - 1] + Length(centre[(size_t)i] - centre[(size_t)i - 1]);
			}

			// At the root the tube leaves along the scalp normal, so that normal is not in the cross section.
			// The outside of the downward bend is opposite the hang direction, and that side becomes the outward face once the tail hangs.
			Vec3 face0 = -hang - tangent[0] * Dot(-hang, tangent[0]);
			if (LengthSq(face0) < 1.0e-5f)
			{
				face0 = N - tangent[0] * Dot(N, tangent[0]);
			}
			face[0] = NormalizeOrBun(face0, -hang);
			for (int32 i = 1; i <= segments; i++)
			{
				Vec3 transported = face[(size_t)i - 1] - tangent[(size_t)i] * Dot(face[(size_t)i - 1], tangent[(size_t)i]);
				face[(size_t)i] = NormalizeOrBun(transported, face[(size_t)i - 1]);
			}
			for (int32 i = 0; i <= segments; i++)
			{
				across[(size_t)i] = NormalizeOrBun(Cross(tangent[(size_t)i], face[(size_t)i]), side);
				face[(size_t)i] = NormalizeOrBun(Cross(across[(size_t)i], tangent[(size_t)i]), face[(size_t)i]);
			}

			// V advances by arc length divided by the local width, so lobes shrink toward the tip instead of stretching
			// One wrap of the unwrap around the tube. The repeat length follows the local circumference so the lobes keep the unwrap aspect,
			// and braid pitch scales that length. At the default pitch the repeat is the circumference times the unwrap length over its width.
			const float rootCircumference = PI() * s.rootRadius * (1.0f + TAIL_OVAL_DEPTH);
			const float repeatAtRoot = rootCircumference * TAIL_UNWRAP_ASPECT * (s.braidPitch / TAIL_PITCH_REFERENCE);
			for (int32 i = 1; i <= segments; i++)
			{
				const float r0 = max(radius[(size_t)i - 1], 0.001f);
				const float r1 = max(radius[(size_t)i], 0.001f);
				const float localRepeat = repeatAtRoot * (0.5f * (r0 + r1) / max(s.rootRadius, 0.001f));
				texV[(size_t)i] = texV[(size_t)i - 1] + (arc[(size_t)i] - arc[(size_t)i - 1]) / max(localRepeat, 0.001f);
			}

			std::vector<float> relief((size_t)(segments + 1) * (size_t)tubeSegments, 0.0f);
			if (braids && s.depthStrength > 0.0f)
			{
				for (int32 i = 0; i <= segments; i++)
				{
					for (int32 j = 0; j < tubeSegments; j++)
					{
						const float u = (float)j / (float)tubeSegments;
						relief[(size_t)i * (size_t)tubeSegments + (size_t)j] = braids->SampleRelief(s.depthStrength, u + 0.5f, texV[(size_t)i], true);
					}
				}
			}

			for (int32 i = 0; i < segments; i++)
			{
				for (int32 j = 0; j < tubeSegments; j++)
				{
					ObjectVertex q[4] = {};
					Vec3 outward{ 0.0f, 0.0f, 1.0f };
					for (int32 c = 0; c < 4; c++)
					{
						const int32 ii = i + (c >> 1);
						const int32 jj = j + (c & 1);
						const int32 jm = jj % tubeSegments;
						const float psi = 2.0f * PI() * (float)jj / (float)tubeSegments;
						// psi = 0 on the outward face of the plait
						const Vec3 radial = face[(size_t)ii] * cosf(psi) + across[(size_t)ii] * sinf(psi);
						const float widthR = radius[(size_t)ii];
						const float depthR = widthR * TAIL_OVAL_DEPTH;
						const float reliefHere = relief[(size_t)ii * (size_t)tubeSegments + (size_t)jm];
						const Vec3 offset = face[(size_t)ii] * (depthR * (1.0f + reliefHere) * cosf(psi)) + across[(size_t)ii] * (widthR * (1.0f + reliefHere) * sinf(psi));
						// Smooth oval normal, so the normal map is not counted twice
						Vec3 n = face[(size_t)ii] * (cosf(psi) / max(depthR, 0.001f)) + across[(size_t)ii] * (sinf(psi) / max(widthR, 0.001f));
						n = NormalizeOrBun(n, radial);
						// Shift U by half a turn, so the overlapping lobes at the middle of the map face outward and the texture wrap is on the scalp side
						const float u = (float)jj / (float)tubeSegments + 0.5f;
						q[c] = MakeVertex(centre[(size_t)ii] + offset, n, u, texV[(size_t)ii]);
						if (c == 0) outward = n;
					}
					AddTri(OUT out, q[0], q[2], q[3], outward);
					AddTri(OUT out, q[0], q[3], q[1], outward);
				}
			}

			// Root cap, facing back into the scalp
			{
				const Vec3 capN = -tangent[0];
				ObjectVertex c = MakeVertex(centre[0], capN, 0.5f, texV[0]);
				for (int32 j = 0; j < tubeSegments; j++)
				{
					const float psi0 = 2.0f * PI() * (float)j / (float)tubeSegments;
					const float psi1 = 2.0f * PI() * (float)(j + 1) / (float)tubeSegments;
					const float widthR = radius[0];
					const float depthR = widthR * TAIL_OVAL_DEPTH;
					Vec3 o0 = face[0] * (depthR * cosf(psi0)) + across[0] * (widthR * sinf(psi0));
					Vec3 o1 = face[0] * (depthR * cosf(psi1)) + across[0] * (widthR * sinf(psi1));
					ObjectVertex a = MakeVertex(centre[0] + o0, capN, 0.5f, texV[0]);
					ObjectVertex b = MakeVertex(centre[0] + o1, capN, 0.5f, texV[0]);
					AddTri(OUT out, c, a, b, capN);
				}
			}

			// Tip cap, rounded off over a few rings of a half ellipsoid so the end closes smoothly
			{
				const Vec3 capN = tangent[(size_t)segments];
				const float widthR = radius[(size_t)segments];
				const float depthR = widthR * TAIL_OVAL_DEPTH;
				const float tipLen = widthR * TAIL_TIP_CAP;
				const int32 tipRings = 4;
				Vec3 prevCentre = centre[(size_t)segments];
				float prevScale = 1.0f;
				for (int32 ring = 1; ring <= tipRings; ring++)
				{
					const float ang = (0.5f * PI() * (float)ring) / (float)tipRings;
					const float scale = cosf(ang);
					const Vec3 ringCentre = centre[(size_t)segments] + capN * (tipLen * sinf(ang));
					if (ring == tipRings)
					{
						ObjectVertex c = MakeVertex(ringCentre, capN, 0.5f, texV[(size_t)segments]);
						for (int32 j = 0; j < tubeSegments; j++)
						{
							const float psi0 = 2.0f * PI() * (float)j / (float)tubeSegments;
							const float psi1 = 2.0f * PI() * (float)(j + 1) / (float)tubeSegments;
							Vec3 o0 = face[(size_t)segments] * (depthR * prevScale * cosf(psi0)) + across[(size_t)segments] * (widthR * prevScale * sinf(psi0));
							Vec3 o1 = face[(size_t)segments] * (depthR * prevScale * cosf(psi1)) + across[(size_t)segments] * (widthR * prevScale * sinf(psi1));
							ObjectVertex a = MakeVertex(prevCentre + o0, NormalizeOrBun(o0 + capN, capN), 0.5f, texV[(size_t)segments]);
							ObjectVertex b = MakeVertex(prevCentre + o1, NormalizeOrBun(o1 + capN, capN), 0.5f, texV[(size_t)segments]);
							AddTri(OUT out, c, a, b, capN);
						}
					}
					else
					{
						for (int32 j = 0; j < tubeSegments; j++)
						{
							ObjectVertex q[4] = {};
							Vec3 outward{ 0.0f, 0.0f, 1.0f };
							for (int32 c = 0; c < 4; c++)
							{
								const bool nextRing = (c >> 1) != 0;
								const int32 jj = j + (c & 1);
								const float psi = 2.0f * PI() * (float)jj / (float)tubeSegments;
								const float sc = nextRing ? scale : prevScale;
								const Vec3 rc = nextRing ? ringCentre : prevCentre;
								Vec3 o = face[(size_t)segments] * (depthR * sc * cosf(psi)) + across[(size_t)segments] * (widthR * sc * sinf(psi));
								Vec3 n = NormalizeOrBun(o + capN, capN);
								q[c] = MakeVertex(rc + o, n, 0.5f, texV[(size_t)segments]);
								if (c == 0) outward = n;
							}
							AddTri(OUT out, q[0], q[2], q[3], outward);
							AddTri(OUT out, q[0], q[3], q[1], outward);
						}
					}
					prevCentre = ringCentre;
					prevScale = scale;
				}
			}
		}

	void EmitHairBunVertices(
		cr_vec3 attachPos,
		cr_vec3 attachNormal,
		const HairBunSettings& rawSettings,
		const IHairBraidTextures* braids,
		OUT std::vector<Graphics::ObjectVertex>& outVerts)
	{
		const HairBunSettings s = ClampBunSettings(rawSettings);
		if (s.shape == 1)
		{
			EmitPonytail(attachPos, attachNormal, s, braids, OUT outVerts);
			return;
		}
		const Vec3 N0 = NormalizeOrBun(attachNormal, Vec3{ 0.0f, 0.0f, 1.0f });
		Vec3 ref = (fabsf(N0.z) < 0.9f) ? Vec3{ 0.0f, 0.0f, 1.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
		Vec3 baseU = NormalizeOrBun(Cross(ref, N0), Vec3{ 1.0f, 0.0f, 0.0f });
		Vec3 baseV = NormalizeOrBun(Cross(N0, baseU), Vec3{ 0.0f, 1.0f, 0.0f });

		const float twistRad = s.twistDeg * BUN_DEG_TO_RAD;
		const Vec3 U = baseU * cosf(twistRad) + baseV * sinf(twistRad);
		const Vec3 V = -baseU * sinf(twistRad) + baseV * cosf(twistRad);

		// Tilt leans the bun axis away from the scalp normal, towards U, which the twist turns round the scalp normal
		const float tiltRad = s.tiltDeg * BUN_DEG_TO_RAD;
		const Vec3 N = NormalizeOrBun(N0 * cosf(tiltRad) + U * sinf(tiltRad), N0);
		const Vec3 U2 = NormalizeOrBun(U - N * Dot(U, N), U);
		const Vec3 V2 = NormalizeOrBun(Cross(N, U2), V);

		const float twistTurns = s.twistDeg / 360.0f;

		const int32 rings = s.ringCount;
		const float tubeR = s.tubeRadius;
		const float zBottom = tubeR;
		const float zTop = max(s.height - tubeR, tubeR);
		float topRingR = s.ringRadius;
		float topZ = zBottom;
		for (int32 i = 0; i < rings; i++)
		{
			float f = rings > 1 ? (float)i / (float)(rings - 1) : 0.0f;
			float ringR = s.ringRadius * (1.0f - (1.0f - BUN_TOP_RING_SCALE) * f);
			float z = rings > 1 ? zBottom + (zTop - zBottom) * f : zBottom;
			EmitRing(attachPos + N * z, U2, V2, N, ringR, tubeR, s.braidPitch, twistTurns, s.depthStrength, rings, braids, OUT outVerts);
			topRingR = ringR;
			topZ = z;
		}

		// Top cap closes the hole of the top ring
		float capR = max(topRingR - tubeR, 0.0f) + tubeR * BUN_CAP_OVERLAP;
		EmitTopCap(attachPos + N * topZ, U2, V2, N, capR, tubeR * 0.5f, s.braidPitch, twistTurns, OUT outVerts);

		float coreR = max(0.002f, topRingR - tubeR * BUN_CORE_INSET);
		EmitCore(attachPos, U2, V2, N, coreR, -0.004f, topZ, s.braidPitch, twistTurns, OUT outVerts);
	}

	// Writes the ring bun settings of a bun spec or a hairstyle bun
	void WriteBunSettingsAttributes(ISEXMLBuilder& b, const HairBunSettings& s)
	{
		b.AddAtomicAttribute("Rings", s.ringCount);
		AppendFloatAttr(b, "RingRadius", s.ringRadius);
		AppendFloatAttr(b, "TubeRadius", s.tubeRadius);
		AppendFloatAttr(b, "Height", s.height);
		AppendFloatAttr(b, "TiltDeg", s.tiltDeg);
		AppendFloatAttr(b, "TwistDeg", s.twistDeg);
		AppendFloatAttr(b, "BraidPitch", s.braidPitch);
		AppendFloatAttr(b, "DepthStrength", s.depthStrength);
		b.AddAtomicAttribute("Seed", s.seed);
		b.AddAtomicAttribute("Shape", s.shape == 1 ? "Ponytail" : "RingBun");
		AppendFloatAttr(b, "TailLength", s.tailLength);
		AppendFloatAttr(b, "RootRadius", s.rootRadius);
		AppendFloatAttr(b, "TipRadius", s.tipRadius);
		AppendFloatAttr(b, "Curve", s.curve);
	}

	// Reads ring bun settings. Older Strands and Braids attributes are ignored: every bun is a three strand plait. A bun saved by the older coiled bun editor has Coils and no Rings: its size is mapped to rings,
	// keeping the outer footprint (base radius plus half a coil width) and taking the tube radius from half the coil width
	void ReadBunSettingsAttributes(const ISEXMLDirective& d, OUT HairBunSettings& s)
	{
		s.seed = ParseIntAttr(d, "Seed", s.seed);
		// Old specs have no Shape, and stay ring buns
		s.shape = 0;
		if (auto* shapeAttr = d.FindAttributeByName("Shape"))
		{
			s.shape = EqI(AsString(shapeAttr->Value()).c_str(), "Ponytail") ? 1 : 0;
		}
		s.tailLength = ParseFloatAttr(d, "TailLength", s.tailLength);
		s.rootRadius = ParseFloatAttr(d, "RootRadius", s.rootRadius);
		s.tipRadius = ParseFloatAttr(d, "TipRadius", s.tipRadius);
		s.curve = ParseFloatAttr(d, "Curve", s.curve);
		s.height = ParseFloatAttr(d, "Height", s.height);
		s.twistDeg = ParseFloatAttr(d, "TwistDeg", s.twistDeg);
		if (d.FindAttributeByName("Rings"))
		{
			s.ringCount = ParseIntAttr(d, "Rings", s.ringCount);
			s.ringRadius = ParseFloatAttr(d, "RingRadius", s.ringRadius);
			s.tubeRadius = ParseFloatAttr(d, "TubeRadius", s.tubeRadius);
			s.tiltDeg = ParseFloatAttr(d, "TiltDeg", s.tiltDeg);
			s.braidPitch = ParseFloatAttr(d, "BraidPitch", s.braidPitch);
			s.depthStrength = ParseFloatAttr(d, "DepthStrength", s.depthStrength);
			return;
		}
		if (!d.FindAttributeByName("Coils")) return;
		const int32 coils = clamp(ParseIntAttr(d, "Coils", 3), 1, 12);
		const float coilWidth = clamp(ParseFloatAttr(d, "CoilWidth", 0.025f), 0.008f, 0.200f);
		const float turns = clamp(ParseFloatAttr(d, "Turns", 2.0f), 0.5f, 6.0f);
		const float oldRadius = clamp(ParseFloatAttr(d, "Radius", 0.045f), 0.015f, 0.150f);
		const float oldFoot = oldRadius * 1.06f + 0.5f * coilWidth;
		s.tubeRadius = clamp(0.5f * coilWidth, 0.004f, 0.050f);
		s.ringRadius = clamp(oldFoot - s.tubeRadius, 0.010f, 0.120f);
		// The old coils were ribbons spiralling up a dome; one ring for every two coils, at least two, gives a similar stack
		s.ringCount = coils == 1 ? 1 : clamp((coils + 1) / 2, 2, 8);
		// Old turns wound each coil round the bun; more turns meant a tighter wind, mapped to a shorter braid repeat
		s.braidPitch = clamp(0.06f / turns, 0.008f, 0.080f);
		s.tiltDeg = 0.0f;
	}

	bool SaveBunSpecSEXML(Platform& platform, cstr name, const HairBunSettings& rawSettings, OUT char* errBuf, size_t errCap)
	{
		try
		{
			EnsureDir(platform, "!animatrix");
			EnsureDir(platform, BUN_DIR_PING);
			char stem[96] = {};
			SanitizeFileStem(name, OUT stem, sizeof(stem));
			char pingPath[256] = {};
			SafeFormat(pingPath, "%s/%s%s", BUN_DIR_PING, stem, BUN_EXT);
			WideFilePath sysPath;
			platform.os.installation.ConvertPingPathToSysPath(pingPath, OUT sysPath);

			HairBunSettings s = ClampBunSettings(rawSettings);
			OS::SaveSXMLBySysPath(sysPath, false, [&s](ISEXMLBuilder& b)
			{
				b.AddDirective("HairBunSpec");
				b.AddAtomicAttribute("Version", 2);
				WriteBunSettingsAttributes(b, s);
				b.CloseDirective();
			});
			return true;
		}
		catch (IException& ex)
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "%s", ex.Message());
			return false;
		}
	}

	bool LoadBunSpecSEXML(Platform& platform, cstr fileName, OUT HairBunSettings& outSettings, OUT char* errBuf, size_t errCap)
	{
		try
		{
			if (!fileName || !*fileName)
			{
				if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "No bun spec selected");
				return false;
			}
			char pingPath[256] = {};
			SafeFormat(pingPath, "%s/%s", BUN_DIR_PING, fileName);
			HairSEXMLResource resource;
			if (!resource.TryLoad(platform, pingPath))
			{
				if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "Bun spec file not found: %s", fileName);
				return false;
			}

			HairBunSettings loaded{};
			bool found = false;
			const std::vector<char> sexmlText = resource.Text();
			OS::ParseSXMLFromString(pingPath, sexmlText.data(), [&loaded, &found](const ISEXMLDirectiveList& top)
			{
				for (size_t i = 0; i < top.NumberOfDirectives(); i++)
				{
					auto& d = top[i];
					if (!EqI(d.FQName(), "HairBunSpec")) continue;
					ReadBunSettingsAttributes(d, OUT loaded);
					found = true;
					break;
				}
			});
			if (!found)
			{
				if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "No (HairBunSpec ...) directive in %s", fileName);
				return false;
			}
			outSettings = ClampBunSettings(loaded);
			return true;
		}
		catch (IException& ex)
		{
			if (errBuf && errCap > 0) SafeFormat(errBuf, errCap, "%s", ex.Message());
			return false;
		}
	}

	void ListSavedBunSpecs(Platform& platform, OUT std::vector<HString>& outFiles)
	{
		outFiles.clear();
		HairResourceListing listing(platform, BUN_DIR_PING);
		platform.plumbing.utilities.EnumerateFiles(listing, BUN_DIR_PING);
		for (const auto& file : listing.names)
		{
			char name[256] = {};
			size_t w = 0;
			for (cstr p = file.c_str(); *p && w + 1 < sizeof(name); ++p)
			{
				name[w++] = ((unsigned char)*p < 128) ? *p : '_';
			}
			name[w] = 0;
			const size_t extLen = strlen(BUN_EXT);
			if (w > extLen && EqI(name + (w - extLen), BUN_EXT))
			{
				outFiles.push_back(HString(name));
			}
		}

		std::sort(outFiles.begin(), outFiles.end(), [](const HString& a, const HString& b)
		{
			return strcmp(a.c_str(), b.c_str()) < 0;
		});
	}

	IHairBunSystem* CreateHairBunSystem(Platform& platform)
	{
		return new HairBunSystem(platform);
	}
}
