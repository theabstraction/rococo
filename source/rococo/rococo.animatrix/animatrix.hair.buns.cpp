// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Coiled hair bun editor and standalone SEXML bun spec serialization for the Animatrix Hair Editor.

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
			s.coilCount = clamp(s.coilCount, 1, 12);
			s.coilWidth = clamp(s.coilWidth, 0.008f, 0.200f);
			s.turns = clamp(s.turns, 0.5f, 6.0f);
			s.radius = clamp(s.radius, 0.015f, 0.150f);
			s.height = clamp(s.height, 0.010f, 0.150f);
			s.twistDeg = clamp(s.twistDeg, -180.0f, 180.0f);
			s.seed = clamp(s.seed, 1, 999);
			s.braidCount = clamp(s.braidCount, 0, s.coilCount);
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
		};

		class HairBunSystem final : public IHairBunSystem
		{
			Platform& platform;
			std::vector<HairBun> buns;
			uint32 nextBunId = 1;
			uint32 nextMeshSerial = 1;
			int32 selectedIndex = -1;
			int32 pickMode = 0; // 0 = idle, 1 = placing new bun, 2 = moving selected bun
			bool hasCursor = false;
			Vec3 cursorPos{ 0.0f, 0.0f, 0.0f };
			Vec3 cursorNormal{ 0.0f, 0.0f, 1.0f };
			HairBunSettings defaultSettings;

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
			}

			void FitBun(HairBun& bun, const IHairHeadSurface& surface) const
			{
				bun.settings = ClampBunSettings(bun.settings);
				float foot = bun.settings.radius * 1.06f + 0.5f * bun.settings.coilWidth;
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
				EmitHairBunVertices(bun.fitted ? bun.fittedPos : bun.attachPos, bun.fitted ? bun.fittedAxis : bun.attachNormal, bun.settings, OUT verts);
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
					section.colour = textures.ColourTexture();
					section.hairPalette = textures.PaletteTexture();
					section.normal = textures.NormalTexture();
					section.srmf = textures.SrmfTexture();
					section.hairTangent = textures.TangentTexture();
					section.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cns.clip.hair.scales.ps");
					section.isTwoSided = true;
					section.isAlphaClipped = true;
					platform.graphics.renderer.Meshes().SetMeshSections(meshId, &section, 1);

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
			explicit HairBunSystem(Platform& _platform) : platform(_platform) {}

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
					section.colour = textures.ColourTexture();
					section.hairPalette = textures.PaletteTexture();
					section.normal = textures.NormalTexture();
					section.srmf = textures.SrmfTexture();
					section.hairTangent = textures.TangentTexture();
					section.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader("!shaders/compiled/doll.g.cns.clip.hair.scales.ps");
					section.isTwoSided = true;
					section.isAlphaClipped = true;
					platform.graphics.renderer.Meshes().SetMeshSections(meshId, &section, 1);
				}
			}

			void AppendSceneEntities(ISceneBuilder& sb) const override
			{
				for (const auto& bun : buns)
				{
					if (bun.hasMesh && bun.entityId) sb.AddDynamicObject(bun.entityId);
				}
			}

			void AppendAllVertices(const Matrix4x4& worldToHeadLocal, const IHairHeadSurface& surface, OUT std::vector<ObjectVertex>& outVerts) const override
			{
				for (const auto& bunIn : buns)
				{
					if (!bunIn.hasMesh) continue;
					HairBun bun = bunIn;
					FitBun(bun, surface);
					Vec3 localPos = TransformPosition(worldToHeadLocal, bun.fitted ? bun.fittedPos : bun.attachPos);
					Vec3 localNorm = NormalizeOrBun(TransformDirection(worldToHeadLocal, bun.fitted ? bun.fittedAxis : bun.attachNormal), Vec3{ 0.0f, 0.0f, 1.0f });
					EmitHairBunVertices(localPos, localNorm, bun.settings, OUT outVerts);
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
						float foot = bun.settings.radius * 1.06f + 0.5f * bun.settings.coilWidth;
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
		s.coilWidth = clamp(s.coilWidth, 0.008f, 0.200f);
		s.radius = clamp(s.radius, 0.015f, 0.150f);
		// Outer edge of the base: the outermost coil centre plus half a coil width lying across the scalp
		float foot = s.radius * 1.06f + 0.5f * s.coilWidth;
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
		void EmitRibbonStrip(
			const std::vector<Vec3>& pts,
			const std::vector<Vec3>& sides,
			const std::vector<Vec3>& outs,
			float halfW,
			float arch,
			cr_vec3 basePos,
			cr_vec3 N,
			bool clampBase,
			OUT std::vector<Graphics::ObjectVertex>& outVerts)
		{
			const int32 steps = (int32)pts.size() - 1;
			const auto mat = MaterialVertexData::Untextured(RGBAb(255, 255, 255, 255), 0.5f);
			ObjectVertex prev[3] = {};
			ObjectVertex cur[3] = {};
			for (int32 k = 0; k <= steps; k++)
			{
				const float t = steps > 0 ? (float)k / (float)steps : 0.0f;
				const Vec3& p = pts[(size_t)k];
				const Vec3& sideVec = sides[(size_t)k];
				const Vec3& outN = outs[(size_t)k];
				Vec3 pL = p - sideVec * halfW;
				Vec3 pC = p + outN * arch;
				Vec3 pR = p + sideVec * halfW;
				if (clampBase)
				{
					auto clampPt = [&](Vec3& pt)
					{
						float alongN = Dot(pt - basePos, N);
						if (alongN < -0.003f) pt = pt + N * (-0.003f - alongN);
					};
					clampPt(pL);
					clampPt(pC);
					clampPt(pR);
				}
				const float us[3] = { 0.0f, 0.5f, 1.0f };
				const Vec3 ps[3] = { pL, pC, pR };
				const Vec3 ns[3] = { NormalizeOrBun(outN - sideVec * 0.20f, outN), outN, NormalizeOrBun(outN + sideVec * 0.20f, outN) };
				for (int32 col = 0; col < 3; col++)
				{
					cur[col] = ObjectVertex{};
					cur[col].position = ps[col];
					cur[col].normal = ns[col];
					cur[col].uv = Vec2{ us[col], t };
					cur[col].material = mat;
				}
				if (k > 0)
				{
					for (int32 col = 0; col < 2; col++)
					{
						outVerts.push_back(prev[col]);
						outVerts.push_back(prev[col + 1]);
						outVerts.push_back(cur[col + 1]);
						outVerts.push_back(prev[col]);
						outVerts.push_back(cur[col + 1]);
						outVerts.push_back(cur[col]);
					}
				}
				for (int32 col = 0; col < 3; col++) prev[col] = cur[col];
			}
		}
	}

	void EmitHairBunVertices(
		cr_vec3 attachPos,
		cr_vec3 attachNormal,
		const HairBunSettings& rawSettings,
		OUT std::vector<Graphics::ObjectVertex>& outVerts)
	{
		const HairBunSettings s = ClampBunSettings(rawSettings);
		const Vec3 N = NormalizeOrBun(attachNormal, Vec3{ 0.0f, 0.0f, 1.0f });
		Vec3 ref = (fabsf(N.z) < 0.9f) ? Vec3{ 0.0f, 0.0f, 1.0f } : Vec3{ 1.0f, 0.0f, 0.0f };
		Vec3 baseU = NormalizeOrBun(Cross(ref, N), Vec3{ 1.0f, 0.0f, 0.0f });
		Vec3 baseV = NormalizeOrBun(Cross(N, baseU), Vec3{ 0.0f, 1.0f, 0.0f });

		const float twistRad = s.twistDeg * (PI() / 180.0f);
		const float ct = cosf(twistRad);
		const float st = sinf(twistRad);
		const Vec3 U = baseU * ct + baseV * st;
		const Vec3 V = -baseU * st + baseV * ct;

		const Vec3 bunCentre = attachPos + N * (s.height * 0.28f);
		const int32 steps = clamp((int32)ceilf(s.turns * 18.0f), 16, 96);
		const int32 braids = clamp(s.braidCount, 0, s.coilCount);

		for (int32 c = 0; c < s.coilCount; c++)
		{
			const float fracC = (s.coilCount > 1) ? ((float)c / (float)(s.coilCount - 1)) : 0.5f;
			const float baseAngle = (2.0f * PI() * (float)c) / (float)s.coilCount;
			const float rScale = 0.92f + 0.14f * fracC;
			const float hScale = 0.94f + 0.10f * (1.0f - fracC);
			// The outermost coils (largest radius scale) are the braided ones
			const bool braided = c >= s.coilCount - braids;

			std::vector<Vec3> centrePts((size_t)steps + 1);
			for (int32 k = 0; k <= steps; k++)
			{
				const float t = (float)k / (float)steps;
				const float theta = baseAngle + 2.0f * PI() * s.turns * t;
				const float r = s.radius * rScale * (1.0f - 0.86f * powf(t, 1.25f));
				const float h = s.height * hScale * sinf(0.5f * PI() * powf(t, 0.85f));
				centrePts[(size_t)k] = attachPos + U * (r * cosf(theta)) + V * (r * sinf(theta)) + N * (h - 0.002f);
			}

			std::vector<Vec3> tangs((size_t)steps + 1), sides((size_t)steps + 1), outs((size_t)steps + 1);
			for (int32 k = 0; k <= steps; k++)
			{
				const Vec3& p = centrePts[(size_t)k];
				Vec3 rawT = (k == 0) ? (centrePts[1] - centrePts[0]) :
					(k == steps ? (centrePts[(size_t)k] - centrePts[(size_t)(k - 1)]) :
					(centrePts[(size_t)(k + 1)] - centrePts[(size_t)(k - 1)]));
				Vec3 tang = NormalizeOrBun(rawT, U);
				// Ribbon width lies across the coil, roughly along the scalp, so even a coil wider than the bun radius stays a flat coil
				Vec3 side = Cross(tang, N);
				Vec3 radial = p - attachPos;
				radial = radial - N * Dot(radial, N);
				if (LengthSq(side) < 1.0e-8f) side = radial;
				side = NormalizeOrBun(side, U);
				if (LengthSq(radial) > 1.0e-8f && Dot(side, radial) < 0.0f) side = -side;
				Vec3 domeOut = NormalizeOrBun(p - bunCentre, N);
				Vec3 outN = NormalizeOrBun(domeOut - tang * Dot(domeOut, tang), N);
				if (Dot(outN, domeOut) < 0.0f) outN = -outN;
				tangs[(size_t)k] = tang;
				sides[(size_t)k] = side;
				outs[(size_t)k] = outN;
			}

			if (!braided)
			{
				const float halfW = 0.5f * s.coilWidth * 0.86f;
				const float arch = min(0.006f, halfW * 0.30f);
				EmitRibbonStrip(centrePts, sides, outs, halfW, arch, attachPos, N, true, OUT outVerts);
				continue;
			}

			// Three-strand plait: each strand orbits the coil path, crossing over and under the others
			const int32 bsteps = clamp(steps * 3, 48, 240);
			const float strandHalfW = 0.5f * s.coilWidth / 3.0f * 1.15f;
			const float orbit = s.coilWidth / 3.0f * 0.55f;
			const float crossings = max(4.0f, s.turns * 6.0f);
			for (int32 strand = 0; strand < 3; strand++)
			{
				std::vector<Vec3> pts((size_t)bsteps + 1), ss((size_t)bsteps + 1), os((size_t)bsteps + 1);
				const float phase = 2.0f * PI() * (float)strand / 3.0f;
				for (int32 k = 0; k <= bsteps; k++)
				{
					const float t = (float)k / (float)bsteps;
					const float f = t * (float)steps;
					int32 i0 = clamp((int32)floorf(f), 0, steps - 1);
					float fr = f - (float)i0;
					Vec3 p = centrePts[(size_t)i0] + (centrePts[(size_t)(i0 + 1)] - centrePts[(size_t)i0]) * fr;
					Vec3 side = NormalizeOrBun(sides[(size_t)i0] + (sides[(size_t)(i0 + 1)] - sides[(size_t)i0]) * fr, sides[(size_t)i0]);
					Vec3 outN = NormalizeOrBun(outs[(size_t)i0] + (outs[(size_t)(i0 + 1)] - outs[(size_t)i0]) * fr, outs[(size_t)i0]);
					const float ang = phase + 2.0f * PI() * crossings * t;
					// Taper the plait at both ends so the strands meet
					const float taper = min(1.0f, min(t, 1.0f - t) * 12.0f + 0.15f);
					pts[(size_t)k] = p + side * (orbit * cosf(ang) * taper) + outN * (orbit * 0.8f * sinf(ang) * taper);
					ss[(size_t)k] = side;
					os[(size_t)k] = outN;
				}
				EmitRibbonStrip(pts, ss, os, strandHalfW, min(0.003f, strandHalfW * 0.3f), attachPos, N, true, OUT outVerts);
			}
		}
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
				b.AddAtomicAttribute("Version", 1);
				b.AddAtomicAttribute("Coils", s.coilCount);
				AppendFloatAttr(b, "CoilWidth", s.coilWidth);
				AppendFloatAttr(b, "Turns", s.turns);
				AppendFloatAttr(b, "Radius", s.radius);
				AppendFloatAttr(b, "Height", s.height);
				AppendFloatAttr(b, "TwistDeg", s.twistDeg);
				b.AddAtomicAttribute("Seed", s.seed);
				b.AddAtomicAttribute("Braids", s.braidCount);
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
					loaded.coilCount = ParseIntAttr(d, "Coils", loaded.coilCount);
					loaded.coilWidth = ParseFloatAttr(d, "CoilWidth", loaded.coilWidth);
					loaded.turns = ParseFloatAttr(d, "Turns", loaded.turns);
					loaded.radius = ParseFloatAttr(d, "Radius", loaded.radius);
					loaded.height = ParseFloatAttr(d, "Height", loaded.height);
					loaded.twistDeg = ParseFloatAttr(d, "TwistDeg", loaded.twistDeg);
					loaded.seed = ParseIntAttr(d, "Seed", loaded.seed);
					loaded.braidCount = ParseIntAttr(d, "Braids", 0);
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
