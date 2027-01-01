// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Garment buttons for Animatrix, placed and drawn like the chainmail point sprites.
// One sprite quad per button is laid on the bind-pose body surface, in the body's tangent plane, a little outside the fabric, and skinned with the body.
// The bind-pose quads and their bone weights are uploaded once, and the vertex shader skins them with the body palette, as the default chainmail path does.
// The button image is generated once on the GPU by buttons.cs: a greyscale dome, a raised rim and four thread holes, with a normal map and a gloss.
// The alpha of that image is a stencil. The pixel shader g.buttons.ps discards transparent texels and tints the greyscale by the vertex colour,
// which carries the button colour from the settings. No colour is baked into the image or the shader.

#include "animatrix.impl.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <3D/rococo.mesh-builder.h>
#include <rococo.strings.h>
#include <rococo.dolls.skinning.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <RAL/RAL.h>
#include <vector>
#include <exception>
#include <algorithm>
#include <math.h>
#include <string.h>

namespace Rococo::Animatrix
{
using namespace Rococo::Dolls;
using namespace Rococo::Dolls::Geometry;
using namespace Rococo::Dolls::Skinning;
using namespace Rococo::Graphics;

namespace
{
	constexpr float BUTTON_PI = 3.14159265358979323846f;
	constexpr float BUTTON_OUTLINE_FRACTION = 0.90f; // The outline radius in the sprite, so the quad half extent is half the button size over this
	constexpr uint32 BUTTON_SPAN = 128;          // Texels across the GPU generated button image
	constexpr uint32 BUTTON_GROUP = 8;           // Matches [numthreads(8, 8, 1)] in buttons.cs.hlsl
	constexpr int32 BUTTON_MAX = 256;            // Most buttons one fighter can wear
	constexpr float BUTTON_LIFT_SHIRT = 0.024f;  // Metres outside the body, past the shirt's ease
	constexpr float BUTTON_LIFT_BODYWEAR = 0.008f; // Metres outside the body, past the bodywear
	constexpr float BUTTON_RAY_START = 0.28f;    // Metres outside the target from which a ray is cast inward onto the body
	constexpr int32 CALLS_BETWEEN_RETRIES = 60;  // Updates or builds between retries after the generator fails
	constexpr cstr BUTTON_COMPUTE_SHADER = "!shaders/compiled/buttons.cs";
	constexpr cstr BUTTON_PIXEL_SHADER = "!shaders/compiled/g.buttons.ps";

	[[nodiscard]] Vec3 ButtonNormalize(Vec3 v, Vec3 fallback)
	{
		float lenSq = Dot(v, v);
		if (lenSq < 1.0e-12f) return fallback;
		return v * (1.0f / sqrtf(lenSq));
	}

	void ParseButtonBoneChain(const ISubModel& subModel, cstr chainText, std::vector<int32>& outChain)
	{
		outChain.clear();
		if (!chainText || !*chainText) return;
		const char* p = chainText;
		while (*p)
		{
			while (*p == ' ' || *p == '\t' || *p == ',' || *p == ';') p++;
			if (!*p) break;
			const char* start = p;
			while (*p && *p != ' ' && *p != '\t' && *p != ',' && *p != ';') p++;
			char token[128] = { 0 };
			size_t len = min((size_t)(p - start), sizeof(token) - 1);
			memcpy(token, start, len);
			token[len] = 0;
			int32 idx = subModel.GetBoneIndex(token);
			if (idx >= 0) outChain.push_back(idx);
		}
	}

	struct ButtonVertex
	{
		Vec3 pos{ 0, 0, 0 };
		Vec3 nrm{ 0, 0, 1 };
		Vec2 uv{ 0, 0 };
		SkinWeights4 weights{};
	};

	struct ButtonTextureCache
	{
		ID_TEXTURE colour;
		ID_TEXTURE normal;
		bool generated = false;
		bool failureLogged = false; // Show a persistent generator failure once, not on every retry
		int32 users = 0;
		int32 callsUntilRetry = 0;
	};

	ButtonTextureCache& ButtonCache()
	{
		static ButtonTextureCache cache;
		return cache;
	}

	class ButtonRig final : public IButtonRig
	{
		Platform& platform;
		HString ownerName;
		HString meshName;
		Components::ROID entityId;
		ID_SYS_MESH meshId;
		bool hasMesh = false;
		bool registered = false;

		std::vector<ButtonVertex> verts;
		std::vector<int32> indices;
		std::vector<int32> foldTargets;
		std::vector<int32> dollBoneToPalette;
		std::vector<SkinWeights4> bodyWeights;

		bool gpuSkinned = false;
		std::vector<int32> usedBones;
		std::vector<int32> boneToCompact;
		std::vector<Matrix4x4> skinMatrices;
		std::vector<Vec3> posedPos;
		std::vector<Vec3> posedNrm;
		std::vector<Vec3> scratchPos;
		std::vector<Vec3> scratchNrm;

		uint64 signature = 0;
		bool hasSignature = false;
		bool sectionBound = false; // This rig's mesh section holds the generated textures. Another rig may have generated the shared image
		int32 buildRetryDelay = 0; // Build calls to skip after an exception
		uint64 failedSignature = 0;
		cstr buildStage = "placing the buttons";
		cstr lastBuildErrorFile = "animatrix.buttons";
		char lastBuildError[1024] = { 0 };

		// The platform log that other shader errors use, which Animatrix shows as its status, and the debugger output
		void ReportError(cstr file, cstr message)
		{
			OS::PrintDebug("Animatrix buttons: %s: %s\n", file, message);
			platform.graphics.gui.ShowFileError(file, message);
		}

		void GeneratorFailed(cstr detail)
		{
			ButtonTextureCache& cache = ButtonCache();
			cache.generated = false;
			cache.callsUntilRetry = CALLS_BETWEEN_RETRIES;
			if (!cache.failureLogged)
			{
				cache.failureLogged = true;
				char message[1024] = { 0 };
				Strings::SafeFormat(message, "Error: could not generate the button image with buttons.cs: %s. Buttons stay hidden and generation will be retried", detail);
				ReportError(BUTTON_COMPUTE_SHADER, message);
			}
		}

		void ReportBuildMessage(cstr file, cstr detail)
		{
			char message[1024] = { 0 };
			Strings::SafeFormat(message, "Error: buttons of %s removed while %s: %s", ownerName.c_str(), buildStage, detail);
			if (strcmp(message, lastBuildError) == 0 && strcmp(file, lastBuildErrorFile) == 0) return;
			if (lastBuildError[0]) platform.graphics.gui.ClearFileError(lastBuildErrorFile);
			memcpy(lastBuildError, message, sizeof(lastBuildError));
			lastBuildErrorFile = file;
			ReportError(file, message);
		}

		void ReportBuildError(cstr detail)
		{
			cstr file = "animatrix.buttons";
			if (loadingPixelShader) file = BUTTON_PIXEL_SHADER;
			ReportBuildMessage(file, detail);
		}

		bool loadingPixelShader = false;

		void DeprecateEntity()
		{
			if (entityId && platform.world.ECS.IsActive(entityId))
			{
				platform.world.ECS.Deprecate(entityId);
			}
			entityId = Components::ROID();
		}

		void RunGenerator()
		{
			ButtonTextureCache& cache = ButtonCache();
			auto& tm = platform.graphics.renderer.Textures();
			try
			{
				if (!cache.colour)
				{
					cache.colour = tm.CreateComputeTexture("animatrix.buttons.colour", BUTTON_SPAN, BUTTON_SPAN, TextureFormat::F_RGBA_32_BIT, true);
				}
				if (!cache.normal)
				{
					cache.normal = tm.CreateComputeTexture("animatrix.buttons.normal", BUTTON_SPAN, BUTTON_SPAN, TextureFormat::F_RGBA_32_BIT, true);
				}
				if (!cache.colour || !cache.normal)
				{
					GeneratorFailed("the renderer did not create both button textures");
					return;
				}
				const ID_TEXTURE outputs[2] = { cache.colour, cache.normal };
				const uint32 groups = (BUTTON_SPAN + BUTTON_GROUP - 1u) / BUTTON_GROUP;
				if (!tm.DispatchComputeToTextures(BUTTON_COMPUTE_SHADER, nullptr, 0, outputs, 2, groups, groups, 1))
				{
					GeneratorFailed("the compute dispatch failed; the debugger output has the shader loader's message");
					return;
				}
				tm.GenerateTextureMips(cache.colour);
				tm.GenerateTextureMips(cache.normal);
				// Only mark the image as ready once both the dispatch and the mip generation have succeeded
				cache.generated = true;
				if (cache.failureLogged)
				{
					cache.failureLogged = false;
					platform.graphics.gui.ClearFileError(BUTTON_COMPUTE_SHADER);
				}
			}
			catch (IException& ex)
			{
				GeneratorFailed(ex.Message());
			}
		}

		void EnsureTextures()
		{
			ButtonTextureCache& cache = ButtonCache();
			if (!registered)
			{
				registered = true;
				cache.users++;
			}
			if (!cache.generated)
			{
				if (cache.callsUntilRetry > 0) cache.callsUntilRetry--;
				else RunGenerator();
			}
		}

		void ReleaseTextures()
		{
			ButtonTextureCache& cache = ButtonCache();
			if (!registered) return;
			registered = false;
			cache.users--;
			if (cache.users <= 0)
			{
				auto& tm = platform.graphics.renderer.Textures();
				if (cache.colour) tm.ReleaseTexture(cache.colour);
				if (cache.normal) tm.ReleaseTexture(cache.normal);
				cache.colour = ID_TEXTURE();
				cache.normal = ID_TEXTURE();
				cache.generated = false;
				cache.failureLogged = false;
				cache.callsUntilRetry = 0;
				cache.users = 0;
			}
		}

		static bool TexturesReady(const ButtonTextureCache& cache)
		{
			return cache.generated && cache.colour && cache.normal;
		}

		// As chainmail binds its sprites: bind the generated image explicitly to the fixed slots that g.buttons.ps samples
		void BindTextures()
		{
			const ButtonTextureCache& cache = ButtonCache();
			if (!TexturesReady(cache)) return;
			auto& tm = platform.graphics.renderer.Textures();
			tm.AssignToPS(TXUNIT_DOLL_COLOUR, cache.colour);
			tm.AssignToPS(TXUNIT_DOLL_NORMAL, cache.normal);
		}

		void BindSection()
		{
			if (!hasMesh) return;
			ButtonTextureCache& cache = ButtonCache();
			sectionBound = false;
			buildStage = "binding the button textures";
			RAL::RALMeshSection section{};
			section.firstVertex = 0;
			section.vertexCount = (uint32)indices.size();
			if (!TexturesReady(cache))
			{
				// Keep the entity in the scene list, but draw nothing in any pass until the image exists
				section.isHidden = true;
				platform.graphics.renderer.Meshes().SetMeshSections(meshId, &section, 1);
				return;
			}
			section.colour = cache.colour;
			section.normal = cache.normal;
			buildStage = "loading g.buttons.ps";
			loadingPixelShader = true;
			section.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader(BUTTON_PIXEL_SHADER);
			if (!section.psAmbientShader) Throw(0, "Could not load %s", BUTTON_PIXEL_SHADER);
			loadingPixelShader = false;
			buildStage = "binding the button textures";
			section.isAlphaClipped = true;
			// At the draw itself the renderer binds these same slots again, because dolls drawn after the update overwrite t14 and t15
			platform.graphics.renderer.Meshes().SetMeshSections(meshId, &section, 1);
			sectionBound = true;
			BindTextures();
		}

		int32 AddVertex(Vec3 pos, Vec3 nrm, Vec2 uv, const SkinWeights4& w)
		{
			ButtonVertex v;
			v.pos = pos;
			v.nrm = nrm;
			v.uv = uv;
			v.weights = w;
			verts.push_back(v);
			return (int32)verts.size() - 1;
		}

		static SkinWeights4 BlendWeights(const SkinWeights4& a, const SkinWeights4& b, const SkinWeights4& c, float wa, float wb, float wc)
		{
			int32 bones[12] = { 0 };
			float ws[12] = { 0 };
			int32 n = 0;
			const SkinWeights4* src[3] = { &a, &b, &c };
			float sw[3] = { wa, wb, wc };
			for (int32 s = 0; s < 3; s++)
			{
				for (int32 k = 0; k < 4; k++)
				{
					float w = (float)src[s]->weight[k] * sw[s];
					if (w <= 0.0f) continue;
					int32 bone = src[s]->bone[k];
					int32 found = -1;
					for (int32 i = 0; i < n; i++) if (bones[i] == bone) { found = i; break; }
					if (found >= 0) ws[found] += w;
					else if (n < 12) { bones[n] = bone; ws[n] = w; n++; }
				}
			}
			SkinWeights4 out{};
			float total = 0.0f;
			for (int32 k = 0; k < 4; k++)
			{
				int32 best = -1;
				for (int32 i = 0; i < n; i++)
				{
					if (ws[i] > 0.0f && (best < 0 || ws[i] > ws[best])) best = i;
				}
				if (best < 0) break;
				out.bone[k] = bones[best];
				total += ws[best];
				ws[best] = -ws[best];
			}
			if (total <= 0.0f)
			{
				out.bone[0] = a.bone[0];
				out.weight[0] = 65535;
				return out;
			}
			int32 sum = 0;
			for (int32 k = 0; k < 4; k++)
			{
				float w = 0.0f;
				for (int32 i = 0; i < n; i++)
				{
					if (ws[i] < 0.0f && bones[i] == out.bone[k]) { w = -ws[i]; break; }
				}
				out.weight[k] = (uint16)clamp((int32)(w / total * 65535.0f + 0.5f), 0, 65535);
				sum += out.weight[k];
			}
			out.weight[0] = (uint16)clamp((int32)out.weight[0] + (65535 - sum), 0, 65535);
			return out;
		}

		struct SurfaceHit
		{
			bool hit = false;
			Vec3 pos{ 0, 0, 0 };
			Vec3 nrm{ 0, 0, 1 };
			SkinWeights4 weights{};
		};

		// Closest intersection of the ray origin + dir * t, t > 0, with the body LOD 0
		SurfaceHit RayBody(const ILod& lod, const ArrayInternal<Vertex>& bodyVerts, Vec3 origin, Vec3 dir) const
		{
			SurfaceHit best;
			float bestT = 1.0e9f;
			for (int32 s = 0; s < lod.GetSectionCount(); s++)
			{
				auto tris = lod.GetSection(s).GetTriangleArray();
				for (int32 ti = 0; ti < (int32)tris.nElements; ti++)
				{
					const Dolls::Geometry::Triangle& t = tris.data[ti];
					if (t.A < 0 || t.B < 0 || t.C < 0 || t.A >= (int32)bodyVerts.nElements || t.B >= (int32)bodyVerts.nElements || t.C >= (int32)bodyVerts.nElements) continue;
					Vec3 a = bodyVerts.data[t.A].position;
					Vec3 e1 = bodyVerts.data[t.B].position - a;
					Vec3 e2 = bodyVerts.data[t.C].position - a;
					Vec3 pv = Cross(dir, e2);
					float det = Dot(e1, pv);
					if (fabsf(det) < 1.0e-12f) continue;
					float inv = 1.0f / det;
					Vec3 tv = origin - a;
					float u = Dot(tv, pv) * inv;
					if (u < -1.0e-5f || u > 1.0f + 1.0e-5f) continue;
					Vec3 qv = Cross(tv, e1);
					float v = Dot(dir, qv) * inv;
					if (v < -1.0e-5f || u + v > 1.0f + 1.0e-5f) continue;
					float hitT = Dot(e2, qv) * inv;
					if (hitT <= 1.0e-5f || hitT >= bestT) continue;
					bestT = hitT;
					float wa = 1.0f - u - v;
					best.hit = true;
					best.pos = origin + dir * hitT;
					Vec3 faceN = Cross(e1, e2);
					Vec3 avgN = bodyVerts.data[t.A].normal * wa + bodyVerts.data[t.B].normal * u + bodyVerts.data[t.C].normal * v;
					best.nrm = ButtonNormalize(avgN, ButtonNormalize(faceN, Vec3{ 0, 0, 1 }));
					if (Dot(best.nrm, dir) > 0.0f) best.nrm = -best.nrm;
					best.weights = BlendWeights(bodyWeights[(size_t)t.A], bodyWeights[(size_t)t.B], bodyWeights[(size_t)t.C], wa, u, v);
				}
			}
			return best;
		}

		void AddButton(Vec3 centre, Vec3 nrm, const SkinWeights4& w, float quadHalf, Vec3 up, Vec3 fwd)
		{
			if ((int32)(indices.size() / 6) >= BUTTON_MAX) return;
			Vec3 ty = up - nrm * Dot(up, nrm);
			if (Dot(ty, ty) < 1.0e-4f) ty = fwd - nrm * Dot(fwd, nrm);
			ty = ButtonNormalize(ty, Vec3{ 0, 0, 1 });
			Vec3 tx = ButtonNormalize(Cross(ty, nrm), Vec3{ 1, 0, 0 });
			ty = ButtonNormalize(Cross(nrm, tx), ty);

			Vec3 c0 = centre - tx * quadHalf - ty * quadHalf;
			Vec3 c1 = centre + tx * quadHalf - ty * quadHalf;
			Vec3 c2 = centre + tx * quadHalf + ty * quadHalf;
			Vec3 c3 = centre - tx * quadHalf + ty * quadHalf;
			int32 i0 = AddVertex(c0, nrm, Vec2{ 0, 1 }, w);
			int32 i1 = AddVertex(c1, nrm, Vec2{ 1, 1 }, w);
			int32 i2 = AddVertex(c2, nrm, Vec2{ 1, 0 }, w);
			int32 i3 = AddVertex(c3, nrm, Vec2{ 0, 0 }, w);
			Vec3 cr = Cross(c1 - c0, c2 - c0);
			bool clockwiseFromOutside = Dot(cr, nrm) < 0.0f;
			if (clockwiseFromOutside)
			{
				indices.push_back(i0); indices.push_back(i1); indices.push_back(i2);
				indices.push_back(i0); indices.push_back(i2); indices.push_back(i3);
			}
			else
			{
				indices.push_back(i0); indices.push_back(i2); indices.push_back(i1);
				indices.push_back(i0); indices.push_back(i3); indices.push_back(i2);
			}
		}

		void PlaceOnRay(const ILod& lod, const ArrayInternal<Vertex>& bodyVerts, Vec3 target, Vec3 outward, float lift, float quadHalf, Vec3 up, Vec3 fwd)
		{
			outward = ButtonNormalize(outward, Vec3{ 1, 0, 0 });
			Vec3 origin = target + outward * BUTTON_RAY_START;
			SurfaceHit h = RayBody(lod, bodyVerts, origin, -outward);
			if (!h.hit) return;
			AddButton(h.pos + h.nrm * lift, h.nrm, h.weights, quadHalf, up, fwd);
		}

		[[nodiscard]] bool BoneOrigin(Dolls::Skinning::ISkeletonPose* pose, const std::vector<int32>& chain, size_t index, OUT Vec3& origin) const
		{
			if (!pose || index >= chain.size()) return false;
			origin = pose->BindOrigin(chain[index]);
			return true;
		}

		void PlaceSleeveRow(const ILod& lod, const ArrayInternal<Vertex>& bodyVerts, Dolls::Skinning::ISkeletonPose* pose, const ISubModel& body, cstr chainText, int32 side, float endS, float lift, float quadHalf, float spacing, Vec3 up, Vec3 fwd, Vec3 left)
		{
			std::vector<int32> chain;
			ParseButtonBoneChain(body, chainText, chain);
			Vec3 shoulder{ 0, 0, 0 };
			Vec3 elbow{ 0, 0, 0 };
			if (!BoneOrigin(pose, chain, 0, OUT shoulder) || !BoneOrigin(pose, chain, 1, OUT elbow)) return;
			Vec3 wrist = elbow;
			bool hasWrist = BoneOrigin(pose, chain, 2, OUT wrist);
			Vec3 upper = elbow - shoulder;
			float upperLen = Length(upper);
			if (upperLen < 0.02f) return;
			Vec3 upperDir = upper * (1.0f / upperLen);
			Vec3 foreDir = upperDir;
			float foreLen = upperLen;
			if (hasWrist)
			{
				Vec3 fore = wrist - elbow;
				foreLen = Length(fore);
				if (foreLen > 0.02f) foreDir = fore * (1.0f / foreLen);
			}

			Vec3 axisPoint = shoulder;
			Vec3 axisDir = upperDir;
			if (endS <= upperLen || !hasWrist)
			{
				axisPoint = shoulder + upperDir * endS;
				axisDir = upperDir;
			}
			else
			{
				axisPoint = elbow + foreDir * (endS - upperLen);
				axisDir = foreDir;
			}
			// Sit a little up the sleeve from its end, on the cuff or the hem
			axisPoint = axisPoint - axisDir * 0.012f;

			Vec3 outward = side == 0 ? left : -left;
			outward = outward - axisDir * Dot(outward, axisDir);
			if (Dot(outward, outward) < 1.0e-6f) outward = fwd - axisDir * Dot(fwd, axisDir);
			outward = ButtonNormalize(outward, fwd);
			Vec3 around = ButtonNormalize(Cross(axisDir, outward), up);

			float armRadius = 0.045f;
			int32 count = clamp((int32)(0.055f / max(spacing, 0.004f) + 0.5f), 1, 4);
			for (int32 i = 0; i < count; i++)
			{
				float along = count == 1 ? 0.0f : ((float)i - 0.5f * (float)(count - 1)) * spacing;
				float angle = along / armRadius;
				Vec3 radial = ButtonNormalize(outward * cosf(angle) + around * sinf(angle), outward);
				PlaceOnRay(lod, bodyVerts, axisPoint, radial, lift, quadHalf, up, fwd);
			}
		}

		void PlaceButtons(const ISubModel& body, const DollSettings& doll, const ArmourSettings& settings, const ButtonGarment& garment, Dolls::Skinning::ISkeletonPose* pose)
		{
			verts.clear();
			indices.clear();
			if (body.GetLODCount() <= 0) return;
			const ILod& lod = body.Lod(0);
			auto bodyVerts = lod.GetVertexArray();
			if (bodyVerts.nElements == 0) return;

			const ArmourSettings::ButtonSettings& bs = settings.buttons;
			float size = clamp(bs.sizeMm, 4.0f, 30.0f) * 0.001f;
			float quadHalf = size * 0.5f / BUTTON_OUTLINE_FRACTION;
			float spacing = clamp(bs.spacingMm, 6.0f, 80.0f) * 0.001f;

			Vec3 fwd = ButtonNormalize(doll.modelForward, Vec3{ 1, 0, 0 });
			Vec3 up{ 0, 0, 1 };
			Vec3 left = ButtonNormalize(Cross(up, fwd), Vec3{ 0, 1, 0 });

			{
				auto bones = body.GetBoneArray();
				int32 n = (int32)bones.nElements;
				foldTargets.resize((size_t)n);
				for (int32 i = 0; i < n; i++) foldTargets[(size_t)i] = i;
				for (int32 s = 0; s < doll.skinFoldCount; s++)
				{
					if (Strings::EqI(doll.skinFolds[s].subModel.c_str(), body.Name()) && doll.skinFolds[s].helperBones.length() > 0)
					{
						try { (void)MapSkinFolds(bones, doll.skinFolds[s].helperBones.c_str(), foldTargets.data(), n); }
						catch (IException&) { for (int32 i = 0; i < n; i++) foldTargets[(size_t)i] = i; }
						break;
					}
				}
			}
			ArrayInternal<int32> foldArr{ foldTargets.data(), foldTargets.size() };
			bodyWeights.resize((size_t)bodyVerts.nElements);
			for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
			{
				bodyWeights[(size_t)i] = SelectTopInfluences(bodyVerts.data[i].influences, Vertex::MAX_INFLUENCES, foldArr);
			}

			float zMin = 1.0e9f;
			float zMax = -1.0e9f;
			Vec3 centreSum{ 0, 0, 0 };
			for (int32 i = 0; i < (int32)bodyVerts.nElements; i++)
			{
				zMin = min(zMin, bodyVerts.data[i].position.z);
				zMax = max(zMax, bodyVerts.data[i].position.z);
				centreSum += bodyVerts.data[i].position;
			}
			Vec3 bodyCentre = centreSum * (1.0f / (float)bodyVerts.nElements);

			bool shirtOn = garment.showShirt;
			bool bodywearOn = garment.showBodywear;
			bool leotard = bodywearOn && garment.bodywear.style == Apparel::EBodywearStyle::Leotard;
			bool halter = leotard && garment.bodywear.leotardNeckline == Apparel::ELeotardNeckline::Halter;
			bool leotardSleeves = leotard && !halter && garment.bodywear.leotardSleeve != Apparel::ELeotardSleeve::Sleeveless;
			bool bodysuitSleeves = bodywearOn && garment.bodywear.leotardMeshBodysuit && garment.bodywear.meshBodysuitSleeves == Apparel::EMeshBodysuitSleeves::Sleeved;

			if (bs.sleeveEnds && (shirtOn || leotardSleeves || bodysuitSleeves))
			{
				for (int32 side = 0; side < 2; side++)
				{
					cstr chain = side == 0 ? doll.leftArm.c_str() : doll.rightArm.c_str();
					std::vector<int32> bones;
					ParseButtonBoneChain(body, chain, bones);
					Vec3 shoulder{ 0, 0, 0 };
					Vec3 elbow{ 0, 0, 0 };
					if (!BoneOrigin(pose, bones, 0, OUT shoulder) || !BoneOrigin(pose, bones, 1, OUT elbow)) continue;
					float upperLen = max(Length(elbow - shoulder), 0.05f);
					Vec3 wrist{ 0, 0, 0 };
					bool hasWrist = BoneOrigin(pose, bones, 2, OUT wrist);
					float foreLen = hasWrist ? max(Length(wrist - elbow), 0.05f) : upperLen * 0.85f;

					if (shirtOn)
					{
						float sl = clamp(garment.shirt.sleeveLength, 0.20f, 1.95f);
						float endS = sl <= 1.0f ? upperLen * sl : upperLen + foreLen * (sl - 1.0f);
						PlaceSleeveRow(lod, bodyVerts, pose, body, chain, side, endS, BUTTON_LIFT_SHIRT, quadHalf, spacing, up, fwd, left);
					}
					if (leotardSleeves)
					{
						float endS = upperLen * 0.52f;
						switch (garment.bodywear.leotardSleeve)
						{
						case Apparel::ELeotardSleeve::Cap: endS = upperLen * 0.24f; break;
						case Apparel::ELeotardSleeve::Short: endS = upperLen * 0.52f; break;
						case Apparel::ELeotardSleeve::Long: endS = hasWrist ? upperLen + foreLen * 0.96f : upperLen * 1.85f; break;
						default: break;
						}
						PlaceSleeveRow(lod, bodyVerts, pose, body, chain, side, endS, BUTTON_LIFT_BODYWEAR, quadHalf, spacing, up, fwd, left);
					}
					else if (bodysuitSleeves && !shirtOn)
					{
						float endS = hasWrist ? upperLen + foreLen * 0.96f : upperLen * 1.85f;
						PlaceSleeveRow(lod, bodyVerts, pose, body, chain, side, endS, BUTTON_LIFT_BODYWEAR, quadHalf, spacing, up, fwd, left);
					}
				}
			}

			Vec3 neck{ bodyCentre.x, bodyCentre.y, zMin + 0.86f * (zMax - zMin) };
			{
				std::vector<int32> head;
				ParseButtonBoneChain(body, doll.spine.c_str(), head);
				Vec3 neckBone{ 0, 0, 0 };
				if (!head.empty() && BoneOrigin(pose, head, head.size() - 1, OUT neckBone)) neck = neckBone;
			}

			if (bs.shirtFront && shirtOn)
			{
				float top = neck.z - 0.045f;
				float bottom = zMin + 0.58f * (zMax - zMin);
				if (bottom > top - spacing) bottom = top - spacing;
				int32 count = clamp((int32)((top - bottom) / max(spacing, 0.006f)) + 1, 2, 12);
				for (int32 i = 0; i < count; i++)
				{
					float t = count == 1 ? 0.0f : (float)i / (float)(count - 1);
					float z = top + (bottom - top) * t;
					Vec3 target{ neck.x, neck.y, z };
					PlaceOnRay(lod, bodyVerts, target, fwd, BUTTON_LIFT_SHIRT, quadHalf, up, fwd);
				}
			}

			if (bs.collar && shirtOn && garment.shirt.collar != Apparel::EShirtCollar::None)
			{
				if (garment.shirt.collar == Apparel::EShirtCollar::Lapel)
				{
					for (int32 side = 0; side < 2; side++)
					{
						Vec3 sideDir = side == 0 ? left : -left;
						Vec3 target = neck + sideDir * 0.055f + fwd * 0.035f - up * 0.02f;
						Vec3 outward = ButtonNormalize(sideDir * 0.45f + fwd, fwd);
						PlaceOnRay(lod, bodyVerts, target, outward, BUTTON_LIFT_SHIRT, quadHalf, up, fwd);
					}
				}
				else
				{
					int32 count = clamp((int32)(0.16f / max(spacing, 0.006f)) + 1, 2, 6);
					for (int32 i = 0; i < count; i++)
					{
						float t = count == 1 ? 0.5f : (float)i / (float)(count - 1);
						float angle = (-0.9f + 1.8f * t);
						Vec3 radial = ButtonNormalize(fwd * cosf(angle) + left * sinf(angle), fwd);
						Vec3 target = neck + radial * 0.06f - up * 0.01f;
						PlaceOnRay(lod, bodyVerts, target, radial, BUTTON_LIFT_SHIRT, quadHalf, up, fwd);
					}
				}
			}

			if (bs.halterTop && halter)
			{
				int32 count = clamp((int32)(0.14f / max(spacing, 0.006f)) + 1, 3, 7);
				for (int32 i = 0; i < count; i++)
				{
					float t = count == 1 ? 0.5f : (float)i / (float)(count - 1);
					// Back and sides of the neck: from the left side, round the back, to the right side
					float angle = 0.55f * BUTTON_PI + t * 0.90f * BUTTON_PI;
					Vec3 radial = ButtonNormalize(fwd * cosf(angle) + left * sinf(angle), -fwd);
					Vec3 target = neck + radial * 0.055f + up * 0.035f;
					PlaceOnRay(lod, bodyVerts, target, radial, BUTTON_LIFT_BODYWEAR, quadHalf, up, fwd);
				}
			}
		}

		[[nodiscard]] bool MapBonesToBodyPalette(Components::ROID bodyId, const ISubModel& body)
		{
			dollBoneToPalette.clear();
			auto bones = body.GetBoneArray();
			int32 boneCount = (int32)bones.nElements;
			auto bodySkeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			const Matrix4x4* bodyPalette = nullptr;
			uint32 bodyPaletteCount = 0;
			if (boneCount <= 0 || body.GetLODCount() <= 0 || !bodySkeleton) return false;
			if (!bodySkeleton->TryGetBonePalette(OUT bodyPalette, OUT bodyPaletteCount) || bodyPaletteCount == 0) return false;
			try
			{
				ArrayInternal<int32> foldArr{ foldTargets.data(), foldTargets.size() };
				AutoFree<ISubModelSkin> bodySkin = BuildSubModelSkin(body.Lod(0), boneCount, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, foldArr);
				auto paletteBones = bodySkin->PaletteBones();
				if (paletteBones.nElements != (size_t)bodyPaletteCount) return false;
				dollBoneToPalette.assign((size_t)boneCount, -1);
				int32* map = dollBoneToPalette.data();
				for (size_t pi = 0; pi < paletteBones.nElements; pi++)
				{
					int32 b = paletteBones.data[pi];
					if (b >= 0 && b < boneCount) map[b] = (int32)pi;
				}
			}
			catch (IException&)
			{
				dollBoneToPalette.clear();
				return false;
			}
			const ButtonVertex* v = verts.data();
			const int32* map = dollBoneToPalette.data();
			int32 mapCount = (int32)dollBoneToPalette.size();
			for (size_t i = 0, n = verts.size(); i < n; i++)
			{
				for (int32 k = 0; k < 4; k++)
				{
					if (v[i].weights.weight[k] == 0) continue;
					int32 b = v[i].weights.bone[k];
					if (b < 0 || b >= mapCount || map[b] < 0) return false;
				}
			}
			return true;
		}

		void Upload(Components::ROID bodyId, const ISubModel& bodySubModel, const ArmourSettings& settings)
		{
			if (indices.empty())
			{
				Destroy();
				return;
			}
			EnsureTextures();
			buildStage = "uploading the button mesh";
			bool useGpuSkin = MapBonesToBodyPalette(bodyId, bodySubModel);
			Strings::Format(meshName, "%s.buttons", ownerName.c_str());
			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(meshName.c_str()));
			RGBAb tint = settings.buttons.colour;
			const ButtonVertex* vertData = verts.data();
			const int32* indexData = indices.data();
			const int32* paletteMap = useGpuSkin ? dollBoneToPalette.data() : nullptr;
			for (size_t k = 0, cornerCount = indices.size(); k + 2 < cornerCount; k += 3)
			{
				ObjectVertex ov[3];
				Graphics::BoneWeights bw[3] = {};
				for (int32 c = 0; c < 3; c++)
				{
					const ButtonVertex& mv = vertData[indexData[k + (size_t)c]];
					ov[c].position = mv.pos;
					ov[c].normal = mv.nrm;
					ov[c].uv = mv.uv;
					ov[c].material = MaterialVertexData::Untextured(tint, 0.72f);
					ov[c].material.colour = tint;
					if (useGpuSkin)
					{
						for (int32 j = 0; j < Graphics::BoneWeights::MAX_BONES_PER_VERTEX; j++)
						{
							int32 b = mv.weights.bone[j];
							bool mapped = b >= 0 && b < (int32)dollBoneToPalette.size() && paletteMap[b] >= 0;
							bw[c].index[j] = (uint16)(mapped ? paletteMap[b] : 0);
							bw[c].weight[j] = mv.weights.weight[j];
						}
					}
				}
				mb.AddTriangle(ov[0], ov[1], ov[2]);
				if (useGpuSkin) mb.AddBoneWeights(bw[0], bw[1], bw[2]);
			}
			mb.End(!useGpuSkin, false);
			mb.SetShadowCasting(to_fstring(meshName.c_str()), true);
			buildStage = "loading g.buttons.ps and the button vertex shader";
			loadingPixelShader = true;
			if (useGpuSkin)
			{
				mb.SetSpecialAmbientShader(to_fstring(meshName.c_str()), "!shaders/compiled/skinned_2bone.ambient.vs"_fstring, "!shaders/compiled/g.buttons.ps"_fstring, false);
				mb.SetSpecialSpotlightShader(to_fstring(meshName.c_str()), "!shaders/compiled/skinned_2bone.vs"_fstring, "!shaders/compiled/g.buttons.ps"_fstring, false);
			}
			else
			{
				mb.SetSpecialAmbientShader(to_fstring(meshName.c_str()), "!shaders/compiled/object.vs"_fstring, "!shaders/compiled/g.buttons.ps"_fstring, false);
				mb.SetSpecialSpotlightShader(to_fstring(meshName.c_str()), "!shaders/compiled/object.vs"_fstring, "!shaders/compiled/g.buttons.ps"_fstring, false);
			}

			loadingPixelShader = false;
			buildStage = "attaching the button mesh";
			AABB bounds;
			hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
			if (!hasMesh)
			{
				ReportBuildError("the mesh builder did not return the uploaded mesh");
				Destroy();
				return;
			}
			BindSection();

			if (!entityId || !platform.world.ECS.IsActive(entityId))
			{
				entityId = platform.world.ECS.NewROID();
				auto body = Components::API::ForIBodyComponent::Add(entityId);
				body->SetMeshByName(to_fstring(meshName.c_str()));
			}
			else if (auto body = Components::API::ForIBodyComponent::Get(entityId))
			{
				body->SetMeshByName(to_fstring(meshName.c_str()));
			}
			FollowDollModel(bodyId, entityId);

			gpuSkinned = useGpuSkin;
			if (gpuSkinned)
			{
				auto buttonSkeleton = Components::API::ForISkeletonComponent::Get(entityId);
				if (!buttonSkeleton) buttonSkeleton = Components::API::ForISkeletonComponent::Add(entityId);
				if (buttonSkeleton) buttonSkeleton->SharePaletteFrom(bodyId);
				usedBones.clear();
				boneToCompact.clear();
				skinMatrices.clear();
				posedPos.clear();
				posedNrm.clear();
				scratchPos.clear();
				scratchNrm.clear();
				return;
			}
			if (auto buttonSkeleton = Components::API::ForISkeletonComponent::Get(entityId))
			{
				buttonSkeleton->SharePaletteFrom(Components::ROID());
			}

			usedBones.clear();
			int32 maxBone = 0;
			for (const ButtonVertex& v : verts)
			{
				for (int32 k = 0; k < 4; k++) if (v.weights.weight[k] > 0) maxBone = max(maxBone, v.weights.bone[k]);
			}
			boneToCompact.assign((size_t)(maxBone + 1), -1);
			for (const ButtonVertex& v : verts)
			{
				for (int32 k = 0; k < 4; k++)
				{
					if (v.weights.weight[k] == 0) continue;
					int32 b = v.weights.bone[k];
					if (b >= 0 && (size_t)b < boneToCompact.size() && boneToCompact[(size_t)b] < 0)
					{
						boneToCompact[(size_t)b] = (int32)usedBones.size();
						usedBones.push_back(b);
					}
				}
			}
			skinMatrices.resize(usedBones.size());
			posedPos.assign(indices.size(), Vec3{ 0, 0, 0 });
			posedNrm.assign(indices.size(), Vec3{ 0, 0, 1 });
		}

		static Vec3 ButtonMulPoint(const Matrix4x4& m, Vec3 p)
		{
			Vec4 r = m * Vec4{ p.x, p.y, p.z, 1.0f };
			return Vec3{ r.x, r.y, r.z };
		}

		static Vec3 ButtonMulDir(const Matrix4x4& m, Vec3 d)
		{
			Vec4 r = m * Vec4{ d.x, d.y, d.z, 0.0f };
			return Vec3{ r.x, r.y, r.z };
		}

		void PoseButtons(Components::ROID bodyId)
		{
			if (!EntityId() || !bodyId) return;
			FollowDollModel(bodyId, entityId);
			ButtonTextureCache& cache = ButtonCache();
			try
			{
				if (!cache.generated) EnsureTextures();
				if (TexturesReady(cache) != sectionBound) BindSection();
				else BindTextures();
			}
			catch (IException& ex)
			{
				failedSignature = signature;
				buildRetryDelay = CALLS_BETWEEN_RETRIES;
				ReportBuildError(ex.Message());
				Destroy();
				return;
			}
			if (gpuSkinned)
			{
				auto buttonSkeleton = Components::API::ForISkeletonComponent::Get(entityId);
				if (buttonSkeleton) buttonSkeleton->SharePaletteFrom(bodyId);
				return;
			}

			auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!pose || usedBones.empty()) return;
			auto* bodySubModel = skeleton->DollSubModel();
			if (!bodySubModel) return;
			int32 boneCount = (int32)bodySubModel->GetBoneArray().nElements;
			const int32* used = usedBones.data();
			Matrix4x4* matrices = skinMatrices.data();
			for (size_t i = 0, n = usedBones.size(); i < n; i++)
			{
				int32 b = used[i];
				matrices[i] = (b >= 0 && b < boneCount) ? pose->GetSkinMatrix(b) : Matrix4x4::Identity();
			}
			constexpr float INV_W = 1.0f / 65535.0f;
			scratchPos.resize(verts.size());
			scratchNrm.resize(verts.size());
			Vec3* sp = scratchPos.data();
			Vec3* sn = scratchNrm.data();
			const ButtonVertex* vertData = verts.data();
			const int32* compact = boneToCompact.data();
			for (size_t vi = 0, n = verts.size(); vi < n; vi++)
			{
				const ButtonVertex& v = vertData[vi];
				Vec3 p{ 0, 0, 0 };
				Vec3 nn{ 0, 0, 0 };
				float wsum = 0.0f;
				for (int32 k = 0; k < 4; k++)
				{
					uint16 w16 = v.weights.weight[k];
					if (w16 == 0) continue;
					float wf = (float)w16 * INV_W;
					int32 b = v.weights.bone[k];
					if (b < 0 || b >= (int32)boneToCompact.size()) continue;
					int32 ci = compact[b];
					if (ci < 0) continue;
					const Matrix4x4& m = matrices[ci];
					p += ButtonMulPoint(m, v.pos) * wf;
					nn += ButtonMulDir(m, v.nrm) * wf;
					wsum += wf;
				}
				if (wsum <= 0.0f) { p = v.pos; nn = v.nrm; }
				sp[vi] = p;
				sn[vi] = ButtonNormalize(nn, v.nrm);
			}
			Vec3* outPos = posedPos.data();
			Vec3* outNrm = posedNrm.data();
			const int32* indexData = indices.data();
			for (size_t k = 0, n = indices.size(); k < n; k++)
			{
				outPos[k] = sp[indexData[k]];
				outNrm[k] = sn[indexData[k]];
			}
			if (!posedPos.empty())
			{
				platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, posedPos.data(), posedNrm.data(), (uint32)posedPos.size());
			}
		}

		static uint64 Mix(uint64 h, uint32 v)
		{
			h ^= (uint64)v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
			return h;
		}

		static uint64 SignatureOf(const ArmourSettings& settings, const ButtonGarment& garment, Components::ROID bodyId)
		{
			const ArmourSettings::ButtonSettings& b = settings.buttons;
			uint64 h = 1469598103934665603ull;
			h = Mix(h, (uint32)b.sleeveEnds);
			h = Mix(h, (uint32)b.shirtFront);
			h = Mix(h, (uint32)b.collar);
			h = Mix(h, (uint32)b.halterTop);
			h = Mix(h, (uint32)b.colour.red | ((uint32)b.colour.green << 8) | ((uint32)b.colour.blue << 16));
			uint32 sizeBits = 0;
			uint32 spacingBits = 0;
			memcpy(&sizeBits, &b.sizeMm, sizeof(sizeBits));
			memcpy(&spacingBits, &b.spacingMm, sizeof(spacingBits));
			h = Mix(h, sizeBits);
			h = Mix(h, spacingBits);
			h = Mix(h, (uint32)garment.showShirt);
			h = Mix(h, (uint32)garment.showBodywear);
			h = Mix(h, (uint32)garment.shirt.collar);
			h = Mix(h, (uint32)garment.bodywear.style);
			h = Mix(h, (uint32)garment.bodywear.leotardSleeve);
			h = Mix(h, (uint32)garment.bodywear.leotardNeckline);
			h = Mix(h, (uint32)garment.bodywear.leotardMeshBodysuit);
			h = Mix(h, (uint32)garment.bodywear.meshBodysuitSleeves);
			uint32 sleeveBits = 0;
			memcpy(&sleeveBits, &garment.shirt.sleeveLength, sizeof(sleeveBits));
			h = Mix(h, sleeveBits);
			h = Mix(h, (uint32)bodyId.index);
			return h;
		}

	public:
		ButtonRig(Platform& _platform, cstr _ownerName) : platform(_platform), ownerName(_ownerName ? _ownerName : "buttons") {}

		~ButtonRig()
		{
			Destroy();
			ReleaseTextures();
		}

		void Free() override
		{
			delete this;
		}

		Components::ROID EntityId() const override
		{
			return (entityId && hasMesh) ? entityId : Components::ROID();
		}

		void Destroy() override
		{
			DeprecateEntity();
			meshId = ID_SYS_MESH();
			hasMesh = false;
			sectionBound = false;
			gpuSkinned = false;
			verts.clear();
			indices.clear();
			hasSignature = false;
		}

		void Build(Components::ROID bodyId, const DollSettings& doll, const ArmourSettings& settings, const ButtonGarment& garment) override
		{
			const ArmourSettings::ButtonSettings& b = settings.buttons;
			if ((!b.sleeveEnds && !b.shirtFront && !b.collar && !b.halterTop) || !bodyId)
			{
				Destroy();
				return;
			}
			uint64 sig = SignatureOf(settings, garment, bodyId);
			if (hasSignature && sig == signature && EntityId()) return;
			if (buildRetryDelay > 0 && failedSignature == sig)
			{
				buildRetryDelay--;
				return;
			}
			buildRetryDelay = 0;
			auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			auto* bodySubModel = skeleton ? skeleton->DollSubModel() : nullptr;
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			if (!bodySubModel || bodySubModel->GetLODCount() <= 0)
			{
				Destroy();
				return;
			}
			try
			{
				buildStage = "placing the buttons";
				loadingPixelShader = false;
				PlaceButtons(*bodySubModel, doll, settings, garment, pose);
				if (indices.empty())
				{
					buildStage = "placing the buttons (check that the selected garment is shown)";
					ReportBuildMessage("animatrix.buttons", "no button quads were placed on the garments that are shown");
				}
				Upload(bodyId, *bodySubModel, settings);
				signature = sig;
				hasSignature = EntityId() != Components::ROID();
				if (EntityId()) PoseButtons(bodyId);
				if (EntityId() && lastBuildError[0])
				{
					platform.graphics.gui.ClearFileError(lastBuildErrorFile);
					lastBuildError[0] = 0;
				}
			}
			catch (IException& ex)
			{
				ReportBuildError(ex.Message());
				failedSignature = sig;
				buildRetryDelay = CALLS_BETWEEN_RETRIES;
				Destroy();
			}
			catch (const std::exception& ex)
			{
				ReportBuildError(ex.what());
				failedSignature = sig;
				buildRetryDelay = CALLS_BETWEEN_RETRIES;
				Destroy();
			}
		}

		void Update(Components::ROID bodyId) override
		{
			if (!EntityId() || !bodyId) return;
			PoseButtons(bodyId);
		}
	};
}

IButtonRig* CreateButtonRig(Platform& platform, cstr ownerName)
{
	return new ButtonRig(platform, ownerName);
}
}
