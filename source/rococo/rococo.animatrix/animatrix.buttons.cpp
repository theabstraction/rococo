// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// Garment buttons for Animatrix, placed and drawn like the chainmail point sprites.
// One sprite quad per button is bound to a triangle of the shirt or bodywear surface, a little outside the fabric.
// Each frame the dynamic mesh moves with those garment triangles.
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
#include <rococo.apparel.materials.h>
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
	constexpr float BUTTON_LIFT = 0.0012f;       // Metres outside the drawn garment surface
	constexpr float BUTTON_SHADOW_SPREAD = 1.25f; // The shadow fades out this many radii beyond the button edge. Matches g.button.shadow.hlsl
	constexpr int32 BUTTON_SHADOW_MAX_RIGS = 32;  // Most button rigs tracked for contact shadows, across all stages
	constexpr float BUTTON_RAY_START = 0.28f;    // Metres outside the target from which a ray is cast inward onto the body
	constexpr int32 CALLS_BETWEEN_RETRIES = 60;  // Updates or builds between retries after the generator fails
	constexpr cstr BUTTON_COMPUTE_SHADER = "!shaders/compiled/buttons.cs";
	constexpr cstr BUTTON_PIXEL_SHADER = "!shaders/compiled/g.buttons.ps";
	constexpr cstr ZIPPER_PIXEL_SHADER = "!shaders/compiled/g.zipper.ps";
	constexpr float ZIPPER_STEP = 0.008f;         // Metres between bound samples along the centre-back zipper
	constexpr int32 ZIPPER_MAX_SAMPLES = 64;      // Most samples along one concealed zipper strip
	constexpr float ZIPPER_OUTER_LIFT = 0.00025f; // Metres off the leotard at the outer strip edge (nearly flush)
	constexpr float ZIPPER_LIP_LIFT = 0.00135f;   // Metres off the leotard at the raised folded fabric lips
	constexpr float ZIPPER_CLEFT_LIFT = 0.00075f; // Metres off the leotard in the recessed central tooth slit
	constexpr int32 ZIPPER_COLUMNS = 5;           // Outer-left, lip-left, centre, lip-right, outer-right (4 quads across)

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

	class ButtonRig;

	struct ButtonRigList
	{
		ButtonRig* rigs[BUTTON_SHADOW_MAX_RIGS];
		int32 count;
	};

	bool shadowDataBound = false;
	const Platform* shadowOwner = nullptr;

	ButtonRigList& ButtonRigs()
	{
		static ButtonRigList list{};
		return list;
	}

	struct ButtonShadowData
	{
		Vec4 groups[2 * Graphics::BUTTON_SHADOW_MAX_GROUPS];
		Vec4 buttons[2 * Graphics::BUTTON_SHADOW_MAX_BUTTONS];
		Vec4 packed[Graphics::BUTTON_SHADOW_MAX_FLOAT4];
		int32 groupCount = 0;
		int32 buttonCount = 0;
	};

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

		std::vector<Vec3> posedPos;
		std::vector<Vec3> posedNrm;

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
			Strings::SafeFormat(message, "Error: buttons of %s failed while %s: %s", ownerName.c_str(), buildStage, detail);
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

		bool replayRig = false; // Analysis replay: the recordings do not store the shadow strength, so it uses the current setting
		float shadowStrength = 0.35f; // Fraction of ambient light removed at the button edge; direct light loses less
		bool shadowListed = false;

		void BindSection()
		{
			if (!hasMesh) return;
			ButtonTextureCache& cache = ButtonCache();
			sectionBound = false;
			RAL::RALMeshSection sections[2]{};
			uint32 sectionCount = 0;

			const bool hasButtons = zipperVertexStart > 0;
			const bool hasZipper = zipperVertexCount > 0;
			if (!hasButtons && !hasZipper) return;

			if (hasButtons)
			{
				buildStage = "binding the button textures";
				RAL::RALMeshSection& s = sections[sectionCount++];
				s.firstVertex = 0;
				s.vertexCount = zipperVertexStart;
				if (!TexturesReady(cache))
				{
					s.isHidden = true;
				}
				else
				{
					s.colour = cache.colour;
					s.normal = cache.normal;
					buildStage = "loading g.buttons.ps";
					loadingPixelShader = true;
					s.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader(BUTTON_PIXEL_SHADER);
					if (!s.psAmbientShader) Throw(0, "Could not load %s", BUTTON_PIXEL_SHADER);
					loadingPixelShader = false;
					s.isAlphaClipped = true;
				}
			}

			if (hasZipper)
			{
				buildStage = "loading g.zipper.ps";
				RAL::RALMeshSection& s = sections[sectionCount++];
				s.firstVertex = zipperVertexStart;
				s.vertexCount = zipperVertexCount;
				s.psAmbientShader = platform.graphics.renderer.Shaders().CreatePixelShader(ZIPPER_PIXEL_SHADER);
				if (!s.psAmbientShader) Throw(0, "Could not load %s", ZIPPER_PIXEL_SHADER);
				s.isAlphaClipped = false;
			}

			buildStage = "binding the closure sections";
			platform.graphics.renderer.Meshes().SetMeshSections(meshId, sections, sectionCount);
			sectionBound = !hasButtons || TexturesReady(cache);
			if (hasButtons && TexturesReady(cache)) BindTextures();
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

		[[nodiscard]] bool BoneOrigin(Dolls::Skinning::ISkeletonPose* pose, const std::vector<int32>& chain, size_t index, OUT Vec3& origin) const
		{
			if (!pose || index >= chain.size()) return false;
			origin = pose->BindOrigin(chain[index]);
			return true;
		}

		enum class EBindGarment : int32 { Shirt, Cloth, Bodywear };

		struct BoundSurface
		{
			std::vector<Apparel::AttachmentTriangle> tris;
		};

		struct GarmentHit
		{
			bool hit = false;
			int32 triangle = -1;
			Vec3 pos{ 0, 0, 0 };
			Vec3 nrm{ 0, 0, 1 };
			Vec3 bary{ 0, 0, 0 };
			float distance = 0.0f;
		};

		// One button or one short piece of the halter closure seam, bound to a garment triangle
		struct ButtonBinding
		{
			EBindGarment garment = EBindGarment::Shirt;
			int32 particle[3] = { -1, -1, -1 };
			int32 clothTriangle = -1;
			int32 appendage = -1;
			Vec3 bary{ 1, 0, 0 };
			Apparel::AttachmentCorner corner[3];
			float halfU = 0.0f;
			float halfV = 0.0f;
			float lift = BUTTON_LIFT;
			bool seam = false;
			uint8 colour[3] = { 0, 0, 0 };
		};

		struct ZipperSample
		{
			int32 appendage = -1;
			Vec3 bary{ 1, 0, 0 };
			Apparel::AttachmentCorner corner[3];
			float s = 0.0f;
			float gape = 0.0f;
		};

		BoundSurface shirtSurface;
		BoundSurface bodywearSurface;
		std::vector<ButtonBinding> bindings;
		std::vector<ZipperSample> zipperSamples;
		float zipperTotalLength = 0.0f;
		float zipperPullS = 0.0f;
		float zipperStripHalfW = 0.009f;
		float zipperLipHalfW = 0.0022f;
		float zipperToothPitch = 0.004f;
		int32 zipperMetalPreset = 0;
		RGBAb zipperFabricColour{ 26, 26, 30, 255 };
		float zipperFabricGloss = 0.16f;
		uint32 zipperVertexStart = 0;
		uint32 zipperVertexCount = 0;
		Vec3 zipperPullLocalPos[2] = { Vec3{ 0, 0, 0 }, Vec3{ 0, 0, 0 } };
		Vec3 zipperPullLocalNrm[2] = { Vec3{ 0, 0, 1 }, Vec3{ 0, 0, 1 } };
		bool hasZipperPull = false;
		bool shirtIsCloth = false;
		Components::ROID placementBody;
		Apparel::ShirtAttachment bindShirt;
		Vec3 placementUp{ 0, 0, 1 };
		Vec3 placementFwd{ 1, 0, 0 };
		float placementSize = 0.011f;
		float placementQuadHalf = 0.006f;
		uint64 boundShirtRevision = 0;
		uint64 boundBodywearRevision = 0;
		char placementProblem[1024] = { 0 };
		bool staleGarment = false;

		void NotePlacementProblem(cstr garmentName, int32 placed, int32 wanted)
		{
			if (placed >= wanted) return;
			char line[256] = { 0 };
			Strings::SafeFormat(line, "%s%s: %d of %d buttons placed on the garment", placementProblem[0] ? "; " : "", garmentName, placed, wanted);
			size_t used = strlen(placementProblem);
			size_t room = sizeof(placementProblem) - 1 - used;
			size_t len = min(strlen(line), room);
			memcpy(placementProblem + used, line, len);
			placementProblem[used + len] = 0;
		}

		static Apparel::IDollDresser* DresserOf(Components::ROID bodyId)
		{
			if (!bodyId) return nullptr;
			auto component = Components::API::ForIDollDresserComponent::Get(bodyId);
			return component ? &component->Dresser() : nullptr;
		}

		static void ClothTransform(const Apparel::IDollDresser& dresser, Components::ROID bodyId, OUT Matrix4x4& inverseModel, OUT Vec3& scale, OUT float& lift)
		{
			auto body = Components::API::ForIBodyComponent::Get(bodyId);
			if (!body) Throw(0, "The cloth shirt buttons have no doll body");
			inverseModel = InvertMatrix(body->Model());
			scale = body->Scale();
			lift = 0.0f;
			Components::ROID shirtId = dresser.ShirtEntityId();
			if (shirtId)
			{
				auto clothBody = Components::API::ForIBodyComponent::Get(shirtId);
				if (clothBody) lift = ButtonMulPoint(clothBody->Model(), Vec3{ 0, 0, 0 }).z;
			}
			if (fabsf(scale.x) < 1.0e-8f || fabsf(scale.y) < 1.0e-8f || fabsf(scale.z) < 1.0e-8f) Throw(0, "The doll scale is zero, so the cloth buttons cannot be placed");
		}

		static Vec3 ClothPoint(const Matrix4x4& inverseModel, Vec3 scale, float lift, Vec3 world)
		{
			Vec3 p = ButtonMulPoint(inverseModel, world + Vec3{ 0, 0, lift });
			return Vec3{ p.x / scale.x, p.y / scale.y, p.z / scale.z };
		}

		static Vec3 ClothNormal(const Matrix4x4& inverseModel, Vec3 scale, Vec3 world)
		{
			Vec3 n = ButtonMulDir(inverseModel, world);
			return ButtonNormalize(Vec3{ n.x / scale.x, n.y / scale.y, n.z / scale.z }, Vec3{ 0, 0, 1 });
		}

		static Vec3 ShirtParticle(const Vec3* positions, const Vec3* normals, const Apparel::ShirtAttachment& shirt, int32 i)
		{
			Vec3 p = positions[i];
			if (shirt.seamProfile) p = p + normals[i] * (shirt.seamProfile[i] * shirt.seamDepth);
			return p;
		}

		static void EvalShirt(const Apparel::ShirtAttachment& shirt, const int32* idx, Vec3 bary, bool current, OUT Vec3& position, OUT Vec3& normal)
		{
			const Vec3* p = current ? shirt.current : shirt.bind;
			const Vec3* n = current ? shirt.currentNormals : shirt.bindNormals;
			int32 a = idx[0], b = idx[1], c = idx[2];
			Vec3 p0 = ShirtParticle(p, n, shirt, a);
			Vec3 p1 = ShirtParticle(p, n, shirt, b);
			Vec3 p2 = ShirtParticle(p, n, shirt, c);
			Vec3 q = shirt.curved ? Apparel::ShirtWeave::EvalPhongPosition(p0, p1, p2, n[a], n[b], n[c], bary.x, bary.y, bary.z)
				: p0 * bary.x + p1 * bary.y + p2 * bary.z;
			Vec3 face = -Cross(p1 - p0, p2 - p0);
			normal = ButtonNormalize(n[a] * bary.x + n[b] * bary.y + n[c] * bary.z, ButtonNormalize(face, Vec3{ 0, 0, 1 }));
			position = q + normal * shirt.faceOffset;
		}

		// Closest outward-facing intersection with the selected parts of a garment
		static GarmentHit RayGarment(const BoundSurface& surface, Vec3 origin, Vec3 dir, uint32 kindMask, float maxDistance = 2.0f)
		{
			GarmentHit best;
			float bestT = maxDistance;
			const Apparel::AttachmentTriangle* tris = surface.tris.data();
			for (size_t ti = 0, n = surface.tris.size(); ti < n; ti++)
			{
				const Apparel::AttachmentTriangle& tr = tris[ti];
				if ((kindMask & (1u << tr.kind)) == 0) continue;
				const Apparel::AttachmentCorner& c0 = tr.corner[0];
				const Apparel::AttachmentCorner& c1 = tr.corner[1];
				const Apparel::AttachmentCorner& c2 = tr.corner[2];
				Vec3 e1 = c1.position - c0.position;
				Vec3 e2 = c2.position - c0.position;
				Vec3 pv = Cross(dir, e2);
				float det = Dot(e1, pv);
				if (fabsf(det) < 1.0e-12f) continue;
				float inv = 1.0f / det;
				Vec3 tv = origin - c0.position;
				float u = Dot(tv, pv) * inv;
				if (u < -1.0e-5f || u > 1.0f + 1.0e-5f) continue;
				Vec3 qv = Cross(tv, e1);
				float v = Dot(dir, qv) * inv;
				if (v < -1.0e-5f || u + v > 1.0f + 1.0e-5f) continue;
				float hitT = Dot(e2, qv) * inv;
				if (hitT <= 1.0e-5f || hitT >= bestT) continue;
				float wa = 1.0f - u - v;
				Vec3 avgN = c0.normal * wa + c1.normal * u + c2.normal * v;
				Vec3 nrm = ButtonNormalize(avgN, ButtonNormalize(-Cross(e1, e2), -dir));
				if (Dot(nrm, dir) >= 0.0f) continue;
				bestT = hitT;
				best.hit = true;
				best.triangle = (int32)ti;
				best.pos = origin + dir * hitT;
				best.nrm = nrm;
				best.bary = Vec3{ wa, u, v };
				best.distance = hitT;
			}
			return best;
		}

		static void ButtonFrame(Vec3 nrm, Vec3 up, Vec3 fwd, OUT Vec3& tx, OUT Vec3& ty)
		{
			ty = up - nrm * Dot(up, nrm);
			if (Dot(ty, ty) < 1.0e-4f) ty = fwd - nrm * Dot(fwd, nrm);
			ty = ButtonNormalize(ty, Vec3{ 0, 0, 1 });
			tx = ButtonNormalize(Cross(ty, nrm), Vec3{ 1, 0, 0 });
			ty = ButtonNormalize(Cross(nrm, tx), ty);
		}

		// The whole visible button must lie on this garment: its centre, its outline and the ring between them
		bool FootprintOnGarment(const BoundSurface& surface, uint32 mask, const GarmentHit& h)
		{
			Vec3 tx{ 0, 0, 0 }, ty{ 0, 0, 0 };
			ButtonFrame(h.nrm, placementUp, placementFwd, OUT tx, OUT ty);
			float radius = placementSize * 0.5f;
			for (int32 ring = 0; ring < 2; ring++)
			{
				float r = ring == 0 ? radius * 0.5f : radius;
				for (int32 k = 0; k < 8; k++)
				{
					float angle = (float)k * BUTTON_PI * 0.25f;
					Vec3 offset = tx * (cosf(angle) * r) + ty * (sinf(angle) * r);
					Vec3 origin = h.pos + offset + h.nrm * 0.03f;
					GarmentHit edge = RayGarment(surface, origin, -h.nrm, mask, 0.06f);
					if (!edge.hit) return false;
					if (fabsf(edge.distance - 0.03f) > max(0.008f, radius)) return false;
					if (!shirtIsCloth && &surface == &shirtSurface && bindShirt.tucked && bindShirt.unlayeredBind)
					{
						const Apparel::AttachmentTriangle& et = surface.tris[(size_t)edge.triangle];
						Vec3 b0 = bindShirt.unlayeredBind[et.particle[0]];
						Vec3 b1 = bindShirt.unlayeredBind[et.particle[1]];
						Vec3 b2 = bindShirt.unlayeredBind[et.particle[2]];
						Vec3 bp = b0 * edge.bary.x + b1 * edge.bary.y + b2 * edge.bary.z;
						if (Dot(bp, bindShirt.up) < bindShirt.tuckCutoff) return false;
					}
				}
			}
			return true;
		}

		void BindQuad(const BoundSurface& surface, const GarmentHit& h, bool seam, float halfU, float halfV, float lift)
		{
			const Apparel::AttachmentTriangle& tr = surface.tris[(size_t)h.triangle];
			ButtonBinding binding;
			binding.garment = &surface == &bodywearSurface ? EBindGarment::Bodywear : shirtIsCloth ? EBindGarment::Cloth : EBindGarment::Shirt;
			for (int32 k = 0; k < 3; k++)
			{
				binding.particle[k] = tr.particle[k];
				binding.corner[k] = tr.corner[k];
			}
			binding.clothTriangle = tr.source;
			binding.appendage = tr.appendage;
			binding.bary = h.bary;
			binding.halfU = halfU;
			binding.halfV = halfV;
			binding.lift = lift;
			binding.seam = seam;

			Vec3 pos = h.pos;
			Vec3 nrm = h.nrm;
			if (binding.garment == EBindGarment::Shirt) EvalShirt(bindShirt, binding.particle, h.bary, false, OUT pos, OUT nrm);

			Vec3 tx{ 0, 0, 0 }, ty{ 0, 0, 0 };
			ButtonFrame(nrm, placementUp, placementFwd, OUT tx, OUT ty);
			Vec3 centre = pos + nrm * lift;
			Vec3 c0 = centre - tx * halfU - ty * halfV;
			Vec3 c1 = centre + tx * halfU - ty * halfV;
			Vec3 c2 = centre + tx * halfU + ty * halfV;
			Vec3 c3 = centre - tx * halfU + ty * halfV;
			SkinWeights4 w{};
			w.weight[0] = 65535;
			float u0 = seam ? 2.0f : 0.0f;
			int32 i0 = AddVertex(c0, nrm, Vec2{ u0, 1 }, w);
			int32 i1 = AddVertex(c1, nrm, Vec2{ u0 + 1, 1 }, w);
			int32 i2 = AddVertex(c2, nrm, Vec2{ u0 + 1, 0 }, w);
			int32 i3 = AddVertex(c3, nrm, Vec2{ u0, 0 }, w);
			indices.push_back(i0); indices.push_back(i2); indices.push_back(i1);
			indices.push_back(i0); indices.push_back(i3); indices.push_back(i2);
			bindings.push_back(binding);
		}

		[[nodiscard]] bool PlaceOnGarment(const BoundSurface& surface, uint32 mask, Vec3 target, Vec3 outward, float reach = BUTTON_RAY_START)
		{
			int32 buttonCount = 0;
			for (size_t i = 0; i < bindings.size(); i++) if (!bindings[i].seam) buttonCount++;
			if (buttonCount >= BUTTON_MAX) return false;
			outward = ButtonNormalize(outward, Vec3{ 1, 0, 0 });
			GarmentHit h = RayGarment(surface, target + outward * reach, -outward, mask, reach + 0.12f);
			if (!h.hit) return false;
			if (!FootprintOnGarment(surface, mask, h)) return false;
			BindQuad(surface, h, false, placementQuadHalf, placementQuadHalf, BUTTON_LIFT);
			return true;
		}

		// Cuts the garment with a vertical centre plane and returns the lowest and highest points of the cut, on the side facing outward
		static bool CentreProfile(const BoundSurface& surface, uint32 mask, Vec3 left, Vec3 fwd, float lateral, float side, OUT float& low, OUT float& high)
		{
			low = 1.0e9f;
			high = -1.0e9f;
			const Apparel::AttachmentTriangle* tris = surface.tris.data();
			for (size_t ti = 0, n = surface.tris.size(); ti < n; ti++)
			{
				const Apparel::AttachmentTriangle& tr = tris[ti];
				if ((mask & (1u << tr.kind)) == 0) continue;
				Vec3 nn = tr.corner[0].normal + tr.corner[1].normal + tr.corner[2].normal;
				if (Dot(nn, fwd) * side <= 0.0f) continue;
				for (int32 k = 0; k < 3; k++)
				{
					Vec3 a = tr.corner[k].position;
					Vec3 b = tr.corner[(k + 1) % 3].position;
					float da = Dot(a, left) - lateral;
					float db = Dot(b, left) - lateral;
					Vec3 q{ 0, 0, 0 };
					bool cut = false;
					if (fabsf(da) < 1.0e-6f) { q = a; cut = true; }
					else if ((da < 0.0f && db > 0.0f) || (da > 0.0f && db < 0.0f))
					{
						q = a + (b - a) * (da / (da - db));
						cut = true;
					}
					if (cut)
					{
						low = min(low, q.z);
						high = max(high, q.z);
					}
				}
			}
			return low <= high;
		}

		static Vec3 SurfaceCentre(const BoundSurface& surface, uint32 mask, Vec3 fallback)
		{
			Vec3 lo{ 1.0e9f, 1.0e9f, 1.0e9f };
			Vec3 hi{ -1.0e9f, -1.0e9f, -1.0e9f };
			bool any = false;
			const Apparel::AttachmentTriangle* tris = surface.tris.data();
			for (size_t i = 0, n = surface.tris.size(); i < n; i++)
			{
				if ((mask & (1u << tris[i].kind)) == 0) continue;
				for (int32 k = 0; k < 3; k++)
				{
					Vec3 p = tris[i].corner[k].position;
					lo.x = min(lo.x, p.x); lo.y = min(lo.y, p.y); lo.z = min(lo.z, p.z);
					hi.x = max(hi.x, p.x); hi.y = max(hi.y, p.y); hi.z = max(hi.z, p.z);
					any = true;
				}
			}
			return any ? (lo + hi) * 0.5f : fallback;
		}

		void PlaceShirtFront(float spacing, Vec3 centre, Vec3 fwd, Vec3 left)
		{
			const uint32 bodice = 1u << 0;
			float radius = placementSize * 0.5f;
			float margin = radius + 0.003f;
			float centreLateral = Dot(centre, left);

			// Closed fronts close on the centre line. An open front is fastened along one of its two edges
			float chosen = centreLateral;
			float low = 0.0f, high = -1.0f;
			float bestLength = -1.0f;
			for (int32 candidate = 0; candidate < 9; candidate++)
			{
				float step = (float)((candidate + 1) / 2) * (radius * 0.75f + 0.002f);
				float lateral = centreLateral + ((candidate & 1) ? step : -step);
				float lo = 0.0f, hi = -1.0f;
				if (!CentreProfile(shirtSurface, bodice, left, fwd, lateral, 1.0f, OUT lo, OUT hi)) continue;
				if (!shirtIsCloth && bindShirt.tucked) lo = max(lo, bindShirt.tuckCutoff);
				float length = hi - lo;
				if (length > bestLength)
				{
					bestLength = length;
					chosen = lateral;
					low = lo;
					high = hi;
				}
				// Prefer the centre line unless it misses a large part of the front
				if (candidate == 0 && length > 0.0f)
				{
					Vec3 midProbe = fwd * Dot(centre, fwd) + left * lateral + placementUp * (0.5f * (lo + hi));
					GarmentHit probe = RayGarment(shirtSurface, midProbe + fwd * BUTTON_RAY_START, -fwd, bodice, BUTTON_RAY_START + 0.15f);
					if (probe.hit) break;
				}
			}
			float top = high - margin;
			float bottom = low + margin;
			if (bestLength <= 0.0f || top < bottom)
			{
				NotePlacementProblem("shirt front", 0, 2);
				return;
			}

			float range = top - bottom;
			int32 count = clamp((int32)floorf(range / max(spacing, placementSize) + 0.5f) + 1, 2, 32);
			int32 placed = 0;
			for (int32 i = 0; i < count; i++)
			{
				float t = (float)i / (float)(count - 1);
				float z = top + (bottom - top) * t;
				Vec3 target = fwd * Dot(centre, fwd) + left * chosen + placementUp * z;
				if (PlaceOnGarment(shirtSurface, bodice, target, fwd, 0.5f)) placed++;
			}
			NotePlacementProblem("shirt front", placed, count);
		}

		void PlaceShirtCollar(const ButtonGarment& garment, float spacing, Vec3 shirtCentre, Vec3 fwd, Vec3 left)
		{
			const uint32 collarMask = (1u << 4) | (1u << 5);
			Vec3 collarCentre = SurfaceCentre(shirtSurface, collarMask, shirtCentre);
			const Apparel::AttachmentTriangle* tris = shirtSurface.tris.data();
			size_t n = shirtSurface.tris.size();
			float low = 1.0e9f, high = -1.0e9f;
			for (size_t i = 0; i < n; i++)
			{
				if ((collarMask & (1u << tris[i].kind)) == 0) continue;
				for (int32 k = 0; k < 3; k++)
				{
					low = min(low, tris[i].corner[k].position.z);
					high = max(high, tris[i].corner[k].position.z);
				}
			}
			bool lapel = garment.shirt.collar == Apparel::EShirtCollar::Lapel;
			int32 count = lapel ? 2 : clamp((int32)(0.16f / max(spacing, 0.006f)) + 1, 2, 6);
			int32 placed = 0;
			if (low > high)
			{
				NotePlacementProblem("shirt collar", 0, count);
				return;
			}

			// The neck opening is the upper bodice; its centre gives the axis the collar rays converge on
			Vec3 axis = collarCentre;
			{
				float sumW = 0.0f;
				Vec3 sum{ 0, 0, 0 };
				for (size_t i = 0; i < n; i++)
				{
					uint8 kind = tris[i].kind;
					if (kind != 4 && kind != 5) continue;
					Vec3 c = (tris[i].corner[0].position + tris[i].corner[1].position + tris[i].corner[2].position) * (1.0f / 3.0f);
					sum += c;
					sumW += 1.0f;
				}
				if (lapel)
				{
					// Lapels are only on the front; use the middle of the shirt for the axis
					axis = shirtCentre;
				}
				else if (sumW > 0.0f) axis = sum * (1.0f / sumW);
			}

			for (int32 i = 0; i < count; i++)
			{
				bool done = false;
				Vec3 desired{ 0, 0, 0 };
				if (lapel)
				{
					float side = i == 0 ? 1.0f : -1.0f;
					// A point partway down this lapel, on its outer fabric
					float targetH = low + (high - low) * 0.30f;
					float bestScore = 1.0e9f;
					for (size_t t = 0; t < n; t++)
					{
						if (tris[t].kind != 4) continue;
						Vec3 c = (tris[t].corner[0].position + tris[t].corner[1].position + tris[t].corner[2].position) * (1.0f / 3.0f);
						if (Dot(c - shirtCentre, left) * side <= 0.0f) continue;
						float score = fabsf(c.z - targetH);
						if (score < bestScore) { bestScore = score; desired = c; }
					}
					if (bestScore == 1.0e9f) continue;
					Vec3 outward = ButtonNormalize(fwd + left * (0.35f * side), fwd);
					const float shifts[5] = { 0.0f, 0.004f, -0.004f, 0.008f, -0.008f };
					for (int32 s = 0; s < 5 && !done; s++)
					{
						desired.z = clamp(desired.z, low, high);
						done = PlaceOnGarment(shirtSurface, collarMask, desired + placementUp * shifts[s], outward, 0.35f);
					}
					if (!done)
					{
						done = PlaceOnGarment(shirtSurface, collarMask, desired, ButtonNormalize(desired - Vec3{ shirtCentre.x, shirtCentre.y, desired.z }, outward), 0.35f);
					}
				}
				else
				{
					float t = (float)i / (float)(count - 1);
					float angle = -0.9f + 1.8f * t;
					Vec3 radial = ButtonNormalize(fwd * cosf(angle) + left * sinf(angle), fwd);
					const float fractions[5] = { 0.5f, 0.4f, 0.6f, 0.3f, 0.7f };
					for (int32 s = 0; s < 5 && !done; s++)
					{
						Vec3 target{ axis.x, axis.y, low + (high - low) * fractions[s] };
						done = PlaceOnGarment(shirtSurface, collarMask, target, radial, 0.30f);
					}
					// A collar band that folds outward faces upward; cast down onto its fabric from above
					for (size_t collarTri = 0; collarTri < n && !done; collarTri += max((size_t)1, n / 400))
					{
						if (tris[collarTri].kind != 4) continue;
						Vec3 c = (tris[collarTri].corner[0].position + tris[collarTri].corner[1].position + tris[collarTri].corner[2].position) * (1.0f / 3.0f);
						Vec3 d = c - axis;
						d.z = 0.0f;
						if (Dot(ButtonNormalize(d, radial), radial) < 0.96f) continue;
						Vec3 cn = ButtonNormalize(tris[collarTri].corner[0].normal + tris[collarTri].corner[1].normal + tris[collarTri].corner[2].normal, radial);
						done = PlaceOnGarment(shirtSurface, collarMask, c, cn, 0.03f);
					}
				}
				if (done) placed++;
			}
			NotePlacementProblem("shirt collar", placed, count);
		}

		static float ArmDistance(Vec3 p, Vec3 shoulder, Vec3 elbow, Vec3 upperDir, Vec3 foreDir, float upperLen, bool hasWrist)
		{
			float s = Dot(p - shoulder, upperDir);
			if (!hasWrist || s <= upperLen) return s;
			return upperLen + Dot(p - elbow, foreDir);
		}

		void PlaceSleeveRow(const BoundSurface& surface, uint32 mask, Dolls::Skinning::ISkeletonPose* pose, const ISubModel& body, cstr chainText, int32 side, float spacing, Vec3 fwd, Vec3 left, Vec3 centre)
		{
			std::vector<int32> chain;
			ParseButtonBoneChain(body, chainText, chain);
			Vec3 shoulder{ 0, 0, 0 };
			Vec3 elbow{ 0, 0, 0 };
			if (!BoneOrigin(pose, chain, 0, OUT shoulder) || !BoneOrigin(pose, chain, 1, OUT elbow))
			{
				NotePlacementProblem(side == 0 ? "left sleeve" : "right sleeve", 0, 1);
				return;
			}
			Vec3 wrist = elbow;
			bool hasWrist = BoneOrigin(pose, chain, 2, OUT wrist);
			Vec3 upper = elbow - shoulder;
			float upperLen = Length(upper);
			if (upperLen < 0.02f)
			{
				NotePlacementProblem(side == 0 ? "left sleeve" : "right sleeve", 0, 1);
				return;
			}
			Vec3 upperDir = upper * (1.0f / upperLen);
			Vec3 foreDir = upperDir;
			if (hasWrist)
			{
				Vec3 fore = wrist - elbow;
				hasWrist = Length(fore) > 0.02f;
				if (hasWrist) foreDir = ButtonNormalize(fore, upperDir);
			}

			float sideSign = side == 0 ? 1.0f : -1.0f;
			float shoulderLateral = Dot(shoulder - centre, left) * sideSign;
			float minLateral = max(0.02f, shoulderLateral * 0.55f);

			// The actual end of this sleeve, from the garment's own sleeve and cuff triangles
			BoundSurface sleeve;
			float endS = -1.0e9f;
			const Apparel::AttachmentTriangle* tris = surface.tris.data();
			for (size_t i = 0, n = surface.tris.size(); i < n; i++)
			{
				const Apparel::AttachmentTriangle& tr = tris[i];
				if ((mask & (1u << tr.kind)) == 0) continue;
				Vec3 c = (tr.corner[0].position + tr.corner[1].position + tr.corner[2].position) * (1.0f / 3.0f);
				if (Dot(c - centre, left) * sideSign < minLateral) continue;
				if (ArmDistance(c, shoulder, elbow, upperDir, foreDir, upperLen, hasWrist) < -0.03f) continue;
				sleeve.tris.push_back(tr);
				for (int32 k = 0; k < 3; k++)
				{
					endS = max(endS, ArmDistance(tr.corner[k].position, shoulder, elbow, upperDir, foreDir, upperLen, hasWrist));
				}
			}

			int32 count = clamp((int32)(0.055f / max(spacing, 0.004f) + 0.5f), 1, 4);
			int32 placed = 0;
			if (!sleeve.tris.empty())
			{
				float step = max(spacing, placementSize + 0.002f);
				for (int32 i = 0; i < count; i++)
				{
					float s = endS - placementSize * 0.5f - 0.003f - (float)i * step;
					if (s < 0.0f) break;
					Vec3 axisPoint = shoulder + upperDir * s;
					Vec3 axisDir = upperDir;
					if (hasWrist && s > upperLen)
					{
						axisPoint = elbow + foreDir * (s - upperLen);
						axisDir = foreDir;
					}
					Vec3 outward = left * sideSign;
					outward = outward - axisDir * Dot(outward, axisDir);
					if (Dot(outward, outward) < 1.0e-6f) outward = fwd - axisDir * Dot(fwd, axisDir);
					outward = ButtonNormalize(outward, fwd);
					Vec3 around = ButtonNormalize(Cross(axisDir, outward), placementUp);
					// Limit the ray to this arm, so a miss cannot land on the torso or the other sleeve
					const float angles[3] = { 0.0f, 0.35f, -0.35f };
					bool done = false;
					for (int32 a = 0; a < 3 && !done; a++)
					{
						Vec3 radial = ButtonNormalize(outward * cosf(angles[a]) + around * sinf(angles[a]), outward);
						GarmentHit h = RayGarment(sleeve, axisPoint + radial * 0.12f, -radial, mask, 0.15f);
						if (!h.hit) continue;
						if (!FootprintOnGarment(sleeve, mask, h)) continue;
						if ((int32)bindings.size() >= BUTTON_MAX) break;
						// Bind against the original surface so the garment kind is preserved
						GarmentHit original = RayGarment(surface, h.pos + h.nrm * 0.002f, -h.nrm, mask, 0.006f);
						if (!original.hit) continue;
						BindQuad(surface, original, false, placementQuadHalf, placementQuadHalf, BUTTON_LIFT);
						done = true;
					}
					if (done) placed++;
				}
			}
			NotePlacementProblem(side == 0 ? "left sleeve" : "right sleeve", placed, count);
		}
		void PlaceHalter(const ButtonGarment& garment, Vec3 axis, float collarTop, float keyholeTop, float neckBase, float spacing, Vec3 fwd, Vec3 left)
		{
			const uint32 leotard = 1u << 0; // The leotard itself; the mesh bodysuit seen through the keyhole is not a fastening surface
			float radius = placementSize * 0.5f;
			float edge = radius + 0.002f;
			float bottom = keyholeTop + edge;
			float top = collarTop - edge;
			float minStep = placementSize + 0.0015f;

			Vec3 centre = fwd * Dot(axis, fwd) + left * Dot(axis, left);
			auto at = [&](float z) { return centre + placementUp * z; };

			// Use the continuous run of fabric on the centre back between the keyhole and the collar edge
			float available = top - bottom;
			if (available < 0.0f)
			{
				NotePlacementProblem("halter (no room between the keyhole and the collar for this button size)", 0, 1);
				return;
			}

			int32 capacity = 1 + (int32)floorf(available / minStep);
			int32 lowerCount = 3;
			int32 collarCount = (collarTop - neckBase) >= 2.0f * placementSize ? 2 : 1;
			while (lowerCount + collarCount > capacity)
			{
				if (collarCount > 1) collarCount--;
				else if (lowerCount > 2) lowerCount--;
				else if (collarCount > 0 && lowerCount >= 1)
				{
					if (lowerCount > collarCount) lowerCount--;
					else collarCount--;
				}
				else break;
			}
			int32 count = lowerCount + collarCount;
			int32 placed = 0;

			// The collar buttons fasten the nape band; the others run down the centre back to just above the keyhole
			float collarStart = clamp(neckBase, bottom, top);
			float collarTopButton = top;
			float collarBottomButton = collarCount > 1 ? min(top, max(collarStart, top - max(minStep, min(spacing, top - collarStart)))) : top;
			if (collarCount == 1 && collarTop - neckBase < 2.0f * edge)
			{
				collarTopButton = top;
				collarBottomButton = top;
			}

			float heights[5] = { 0, 0, 0, 0, 0 };
			int32 n = 0;
			float lowerTop = (collarCount > 0 ? collarBottomButton : top + minStep) - minStep;
			if (lowerCount > 0)
			{
				float desiredLowerTop = bottom + (float)(lowerCount - 1) * max(minStep, min(spacing, placementSize * 1.6f));
				float lowerEnd = min(lowerTop, desiredLowerTop);
				if (lowerCount == 1) lowerEnd = bottom;
				if (lowerEnd < bottom && lowerCount > 1) lowerEnd = bottom;
				for (int32 i = 0; i < lowerCount; i++)
				{
					float t = lowerCount == 1 ? 0.0f : (float)i / (float)(lowerCount - 1);
					heights[n++] = bottom + (lowerEnd - bottom) * t;
				}
			}
			for (int32 i = 0; i < collarCount; i++)
			{
				float t = collarCount == 1 ? 1.0f : (float)i / (float)(collarCount - 1);
				heights[n++] = collarBottomButton + (collarTopButton - collarBottomButton) * t;
			}

			for (int32 i = 0; i < n; i++)
			{
				if (PlaceOnGarment(bodywearSurface, leotard, at(heights[i]), -fwd, 0.22f)) placed++;
			}
			NotePlacementProblem("halter", placed, count);
			if (placed == 0) return;

			// A narrow overlap edge beside the buttons, in a shade of the leotard's own colour
			RGBAb fabric = Apparel::BodywearMaterial(garment.bodywear).colour;
			int32 luminance = ((int32)fabric.red * 3 + (int32)fabric.green * 6 + (int32)fabric.blue) / 10;
			float shade = luminance < 80 ? 1.0f : 0.72f;
			RGBAb seamColour = fabric;
			if (luminance < 80)
			{
				seamColour.red = (uint8)min(255, (int32)fabric.red + 34);
				seamColour.green = (uint8)min(255, (int32)fabric.green + 34);
				seamColour.blue = (uint8)min(255, (int32)fabric.blue + 34);
			}
			else
			{
				seamColour.red = (uint8)((float)fabric.red * shade);
				seamColour.green = (uint8)((float)fabric.green * shade);
				seamColour.blue = (uint8)((float)fabric.blue * shade);
			}

			float seamLow = keyholeTop + 0.002f;
			float seamHigh = collarTop - 0.002f;
			int32 segments = clamp((int32)ceilf((seamHigh - seamLow) / 0.008f), 1, 40);
			float segmentH = (seamHigh - seamLow) / (float)segments;
			for (int32 i = 0; i < segments; i++)
			{
				float z = seamLow + ((float)i + 0.5f) * segmentH;
				Vec3 target = at(z) + left * (radius + 0.004f);
				GarmentHit h = RayGarment(bodywearSurface, target - fwd * 0.22f, fwd, leotard, 0.30f);
				if (!h.hit) continue;
				Vec3 tx{ 0, 0, 0 }, ty{ 0, 0, 0 };
				ButtonFrame(h.nrm, placementUp, fwd, OUT tx, OUT ty);
				float along = max(0.3f, Dot(ty, placementUp));
				float halfV = segmentH * 0.55f / along;
				Vec3 a = h.pos + ty * halfV - fwd * 0.02f;
				Vec3 b = h.pos - ty * halfV - fwd * 0.02f;
				GarmentHit ha = RayGarment(bodywearSurface, a, fwd, leotard, 0.04f);
				GarmentHit hb = RayGarment(bodywearSurface, b, fwd, leotard, 0.04f);
				if (!ha.hit || !hb.hit) continue;
				BindQuad(bodywearSurface, h, true, 0.0006f, halfV, 0.0004f);
				ButtonBinding& seam = bindings.back();
				seam.colour[0] = seamColour.red;
				seam.colour[1] = seamColour.green;
				seam.colour[2] = seamColour.blue;
			}
		}

		// Marks the arm bones of a skeleton: the first bone of each arm chain and everything under it
		void FindArmBones(const ISubModel& body, const ISubModel& skeleton, Dolls::Skinning::ISkeletonPose* pose, const DollSettings& doll, std::vector<uint8>& out)
		{
			auto bones = skeleton.GetBoneArray();
			out.assign((size_t)bones.nElements, (uint8)0);
			for (int32 side = 0; side < 2; side++)
			{
				cstr chain = side == 0 ? doll.leftArm.c_str() : doll.rightArm.c_str();
				std::vector<int32> arm;
				ParseButtonBoneChain(body, chain, arm);
				if (arm.empty()) continue;
				int32 root = skeleton.GetBoneIndex(body.GetBoneArray().data[arm[0]].boneName);
				if (root < 0) continue;
				for (int32 i = 0; i < (int32)bones.nElements; i++)
				{
					if (&skeleton == &body && pose && i < pose->BoneCount())
					{
						int32 p = i;
						for (int32 guard = 0; p >= 0 && p < pose->BoneCount() && guard < (int32)bones.nElements; guard++)
						{
							if (p == root) { out[(size_t)i] = 1; break; }
							p = pose->Parent(p);
						}
					}
					else
					{
						int32 p = i;
						for (int32 guard = 0; p >= 0 && p < (int32)bones.nElements && guard < (int32)bones.nElements; guard++)
						{
							if (p == root) { out[(size_t)i] = 1; break; }
							p = bones.data[p].parentBoneId;
						}
					}
				}
			}
		}

		void RemoveArmTriangles(Apparel::IDollDresser& dresser, const ISubModel& body, Dolls::Skinning::ISkeletonPose* pose, const DollSettings& doll)
		{
			std::vector<uint8> bodyArms;
			FindArmBones(body, body, pose, doll, bodyArms);
			std::vector<uint8> appendageArms[Apparel::MAX_DOLL_APPENDAGES];
			for (int32 ai = 0; ai < Apparel::MAX_DOLL_APPENDAGES; ai++)
			{
				Components::ROID id = dresser.AppendageId(ai);
				if (!id) continue;
				auto sk = Components::API::ForISkeletonComponent::Get(id);
				if (sk && sk->DollSubModel()) FindArmBones(body, *sk->DollSubModel(), sk->DollPose(), doll, appendageArms[ai]);
			}
			auto& tris = bodywearSurface.tris;
			size_t kept = 0;
			for (size_t i = 0; i < tris.size(); i++)
			{
				const Apparel::AttachmentTriangle& tr = tris[i];
				const std::vector<uint8>& arms = tr.appendage < 0 ? bodyArms : appendageArms[tr.appendage < Apparel::MAX_DOLL_APPENDAGES ? tr.appendage : 0];
				float armWeight = 0.0f;
				for (int32 k = 0; k < 3; k++)
				{
					for (int32 b = 0; b < 4; b++)
					{
						int32 bone = tr.corner[k].bone[b];
						if (tr.corner[k].weight[b] > 0.0f && bone >= 0 && (size_t)bone < arms.size() && arms[(size_t)bone]) armWeight += tr.corner[k].weight[b];
					}
				}
				if (armWeight > 1.5f) continue; // More than half of the three corners' weight is on an arm
				if (kept != i) tris[kept] = tr;
				kept++;
			}
			tris.resize(kept);
		}

		static bool HalterButtonsOn(const ArmourSettings::ButtonSettings& b, const ButtonGarment& garment)
		{
			return garment.showBodywear && ResolveBodywearClosure(b, garment.bodywear) == ArmourSettings::EBodywearClosure::Buttons;
		}

		static bool BodywearZipperOn(const ArmourSettings::ButtonSettings& b, const ButtonGarment& garment)
		{
			return garment.showBodywear && ResolveBodywearClosure(b, garment.bodywear) == ArmourSettings::EBodywearClosure::Zip;
		}

		void PlaceZipper(const ButtonGarment& garment, const ArmourSettings::ButtonSettings& bs, Vec3 axis, float collarTop, Vec3 fwd, Vec3 left)
		{
			zipperSamples.clear();
			zipperTotalLength = 0.0f;
			hasZipperPull = false;

			const uint32 leotardMask = 1u << 0;
			const float targetLength = clamp(bs.zipperLengthMm, 60.0f, 450.0f) * 0.001f;
			Vec3 centre = fwd * Dot(axis, fwd) + left * Dot(axis, left);
			auto at = [&](float z) { return centre + placementUp * z; };

			// Find the top edge of the centre-back leotard fabric (e.g. top of the turtleneck collar on the neck appendage, or the back neckline)
			GarmentHit firstHit{};
			float startZ = collarTop + 0.04f;
			float minSearchZ = collarTop - 0.35f;
			for (float z = startZ; z >= minSearchZ; z -= 0.003f)
			{
				GarmentHit h = RayGarment(bodywearSurface, at(z) - fwd * 0.22f, fwd, leotardMask, 0.30f);
				if (h.hit)
				{
					firstHit = h;
					startZ = z;
					break;
				}
			}
			if (!firstHit.hit)
			{
				NotePlacementProblem("zipper (no centre-back leotard surface found)", 0, 1);
				return;
			}

			Vec3 hitNormals[ZIPPER_MAX_SAMPLES];
			Vec3 hitPositions[ZIPPER_MAX_SAMPLES];
			int32 count = 0;

			auto appendHit = [&](const GarmentHit& h, float arcS)
			{
				const Apparel::AttachmentTriangle& tr = bodywearSurface.tris[(size_t)h.triangle];
				ZipperSample s{};
				s.appendage = tr.appendage;
				s.bary = h.bary;
				for (int32 k = 0; k < 3; k++) s.corner[k] = tr.corner[k];
				s.s = arcS;
				zipperSamples.push_back(s);
				hitPositions[count] = h.pos;
				hitNormals[count] = h.nrm;
				count++;
			};

			appendHit(firstHit, 0.0f);
			float cumulativeS = 0.0f;
			Vec3 prevPos = firstHit.pos;
			float curZ = startZ - ZIPPER_STEP;

			while (count < ZIPPER_MAX_SAMPLES && cumulativeS < targetLength)
			{
				GarmentHit h = RayGarment(bodywearSurface, at(curZ) - fwd * 0.22f, fwd, leotardMask, 0.30f);
				if (!h.hit) break;
				Vec3 stepVec = h.pos - prevPos;
				float segLen = sqrtf(Dot(stepVec, stepVec));
				if (segLen < 0.001f)
				{
					curZ -= ZIPPER_STEP;
					continue;
				}
				cumulativeS += segLen;
				appendHit(h, cumulativeS);
				prevPos = h.pos;
				curZ -= ZIPPER_STEP;
			}

			if (count < 2)
			{
				zipperSamples.clear();
				NotePlacementProblem("zipper (closure run too short)", 0, 1);
				return;
			}

			// Local curvature along the back lets the concealed fabric lips gape slightly over curved regions
			for (int32 i = 0; i < count; i++)
			{
				int32 iPrev = i > 0 ? i - 1 : 0;
				int32 iNext = i + 1 < count ? i + 1 : count - 1;
				float bend = clamp(1.0f - Dot(hitNormals[iPrev], hitNormals[iNext]), 0.0f, 1.0f);
				zipperSamples[(size_t)i].gape = clamp(bend * 6.0f, 0.0f, 1.0f);
			}

			zipperTotalLength = cumulativeS;
			zipperToothPitch = clamp(bs.zipperToothSizeMm, 2.0f, 8.0f) * 0.001f;
			zipperStripHalfW = max(0.0090f, zipperToothPitch * 2.2f);
			zipperLipHalfW = max(0.0018f, zipperToothPitch * 0.50f);
			zipperMetalPreset = clamp((int32)bs.zipperMetal, 0, 2);
			zipperPullS = clamp(bs.zipperPullPosition, 0.0f, 1.0f) * max(zipperTotalLength - 0.012f, 0.0f);
			zipperFabricColour = Apparel::BodywearMaterial(garment.bodywear).colour;
			zipperFabricGloss = clamp(garment.bodywear.gloss, 0.0f, 1.0f);
		}

		void PlaceButtons(const ISubModel& body, const DollSettings& doll, const ArmourSettings& settings, const ButtonGarment& garment, Dolls::Skinning::ISkeletonPose* pose)
		{
			verts.clear();
			indices.clear();
			bindings.clear();
			zipperSamples.clear();
			zipperTotalLength = 0.0f;
			zipperVertexStart = 0;
			zipperVertexCount = 0;
			hasZipperPull = false;
			shirtSurface.tris.clear();
			bodywearSurface.tris.clear();
			placementProblem[0] = 0;
			bindShirt = Apparel::ShirtAttachment();
			shirtIsCloth = false;

			const ArmourSettings::ButtonSettings& bs = settings.buttons;
			placementSize = clamp(bs.sizeMm, 4.0f, 30.0f) * 0.001f;
			placementQuadHalf = placementSize * 0.5f / BUTTON_OUTLINE_FRACTION;
			float spacing = clamp(bs.spacingMm, 6.0f, 80.0f) * 0.001f;

			Vec3 fwd = ButtonNormalize(doll.modelForward, Vec3{ 1, 0, 0 });
			Vec3 up{ 0, 0, 1 };
			Vec3 left = ButtonNormalize(Cross(up, fwd), Vec3{ 0, 1, 0 });
			placementUp = up;
			placementFwd = fwd;

			bool shirtOn = garment.showShirt;
			bool bodywearOn = garment.showBodywear;
			bool leotard = bodywearOn && garment.bodywear.style == Apparel::EBodywearStyle::Leotard;
			bool halter = leotard && garment.bodywear.leotardNeckline == Apparel::ELeotardNeckline::Halter;
			bool leotardSleeves = leotard && !halter && garment.bodywear.leotardSleeve != Apparel::ELeotardSleeve::Sleeveless;
			bool bodysuitSleeves = bodywearOn && garment.bodywear.leotardMeshBodysuit && garment.bodywear.meshBodysuitSleeves == Apparel::EMeshBodysuitSleeves::Sleeved;
			bool wantShirtSleeves = bs.sleeveEnds && shirtOn;
			bool wantBodywearSleeves = bs.sleeveEnds && (leotardSleeves || (bodysuitSleeves && !shirtOn));
			bool wantShirt = shirtOn && (bs.shirtFront || (bs.collar && garment.shirt.collar != Apparel::EShirtCollar::None) || wantShirtSleeves);
			bool wantHalter = HalterButtonsOn(bs, garment);
			bool wantZipper = BodywearZipperOn(bs, garment);
			bool wantBodywear = wantHalter || wantZipper || wantBodywearSleeves;

			if (!wantShirt && !wantBodywear)
			{
				NotePlacementProblem("selected garment is hidden or has no collar or sleeves", 0, 1);
				return;
			}

			buildStage = "loading the garment surfaces";
			Apparel::IDollDresser* dresser = DresserOf(placementBody);
			if (!dresser) Throw(0, "The doll of %s has no doll dresser, so its buttons cannot find the garments", ownerName.c_str());

			if (wantShirt)
			{
				bool found = dresser->InspectSkinnedShirt([&](const Apparel::ISkinnedShirtGeometry& shirt)
				{
					if (!shirt.GetAttachmentSurface(OUT bindShirt)) return;
					boundShirtRevision = bindShirt.revision;
					shirtSurface.tris.reserve((size_t)bindShirt.triangleCount);
					for (int32 t = 0; t < bindShirt.triangleCount; t++)
					{
						uint8 kind = bindShirt.kinds[t];
						if (kind == 3 || kind > 5) continue;
						Apparel::AttachmentTriangle tr;
						tr.kind = kind;
						bool valid = true;
						bool hidden = bindShirt.tucked;
						for (int32 k = 0; k < 3; k++)
						{
							int32 p = bindShirt.corners[3 * t + k];
							if (p < 0 || p >= bindShirt.particleCount) { valid = false; break; }
							tr.particle[k] = p;
							tr.corner[k].normal = bindShirt.bindNormals[p];
							tr.corner[k].position = ShirtParticle(bindShirt.bind, bindShirt.bindNormals, bindShirt, p) + tr.corner[k].normal * bindShirt.faceOffset;
							if (hidden && Dot(bindShirt.unlayeredBind[p], bindShirt.up) >= bindShirt.tuckCutoff) hidden = false;
						}
						if (valid && !hidden) shirtSurface.tris.push_back(tr);
					}
				});
				if (!found)
				{
					Matrix4x4 inverse = Matrix4x4::Identity();
					Vec3 scale{ 1, 1, 1 };
					float lift = 0.0f;
					found = dresser->InspectClothShirt([&](const Apparel::IClothShirtGeometry& cloth)
					{
						if (!cloth.IsBuilt()) return;
						shirtIsCloth = true;
						boundShirtRevision = cloth.AttachmentRevision();
						ClothTransform(*dresser, placementBody, OUT inverse, OUT scale, OUT lift);
						cloth.GetAttachmentSurface(shirtSurface.tris);
						Apparel::AttachmentTriangle* tr = shirtSurface.tris.data();
						for (size_t i = 0, n = shirtSurface.tris.size(); i < n; i++)
						{
							for (int32 k = 0; k < 3; k++)
							{
								tr[i].corner[k].position = ClothPoint(inverse, scale, lift, tr[i].corner[k].position);
								tr[i].corner[k].normal = ClothNormal(inverse, scale, tr[i].corner[k].normal);
							}
						}
					});
				}
				if (!found || shirtSurface.tris.empty()) Throw(0, "The shirt of %s is shown but its surface could not be read for the buttons", ownerName.c_str());
			}

			Vec3 collarAxis{ 0, 0, 0 };
			float collarTop = 0.0f, keyholeTop = 0.0f, neckBase = 0.0f;
			if (wantBodywear)
			{
				bool overTights = dresser->InspectTights([](const Apparel::ITightsGeometry&) {});
				bool found = dresser->InspectBodywear([&](const Apparel::IBodywearGeometry& bodywear)
				{
					boundBodywearRevision = bodywear.AttachmentRevision();
					bodywear.GetAttachmentSurface(garment.bodywear, overTights, bodywearSurface.tris);
					bodywear.GetHalterClosure(OUT collarAxis, OUT collarTop, OUT keyholeTop, OUT neckBase);
				});
				if (!found || bodywearSurface.tris.empty()) Throw(0, "The bodywear of %s is shown but its surface could not be read for the buttons", ownerName.c_str());
			}

			buildStage = "placing the buttons";
			Vec3 bodyCentre{ 0, 0, 0 };
			const ILod& lod = body.Lod(0);
			auto bodyVerts = lod.GetVertexArray();
			if (bodyVerts.nElements == 0) Throw(0, "The body of %s has no vertices", ownerName.c_str());
			{
				Vec3 lo = bodyVerts.data[0].position;
				Vec3 hi = lo;
				for (size_t i = 1; i < (size_t)bodyVerts.nElements; i++)
				{
					Vec3 p = bodyVerts.data[i].position;
					lo.x = min(lo.x, p.x); lo.y = min(lo.y, p.y); lo.z = min(lo.z, p.z);
					hi.x = max(hi.x, p.x); hi.y = max(hi.y, p.y); hi.z = max(hi.z, p.z);
				}
				bodyCentre = (lo + hi) * 0.5f;
			}

			if (wantShirt)
			{
				Vec3 shirtCentre = SurfaceCentre(shirtSurface, 1u << 0, bodyCentre);
				if (bs.shirtFront) PlaceShirtFront(spacing, shirtCentre, fwd, left);
				if (bs.collar && garment.shirt.collar != Apparel::EShirtCollar::None) PlaceShirtCollar(garment, spacing, shirtCentre, fwd, left);
				if (wantShirtSleeves)
				{
					for (int32 side = 0; side < 2; side++)
					{
						PlaceSleeveRow(shirtSurface, (1u << 1) | (1u << 2), pose, body, side == 0 ? doll.leftArm.c_str() : doll.rightArm.c_str(), side, spacing, fwd, left, shirtCentre);
					}
				}
			}

			if (wantBodywearSleeves)
			{
				uint32 mask = leotardSleeves ? (1u << 0) : (1u << 1);
				for (int32 side = 0; side < 2; side++)
				{
					PlaceSleeveRow(bodywearSurface, mask, pose, body, side == 0 ? doll.leftArm.c_str() : doll.rightArm.c_str(), side, spacing, fwd, left, bodyCentre);
				}
			}

			if (wantHalter || wantZipper)
			{
				RemoveArmTriangles(*dresser, body, pose, doll);
				if (wantHalter) PlaceHalter(garment, collarAxis, collarTop, keyholeTop, neckBase, spacing, fwd, left);
				if (wantZipper) PlaceZipper(garment, bs, collarAxis, collarTop, fwd, left);
			}

			// Placement is finished; the bindings hold what each frame needs
			shirtSurface.tris.clear();
			shirtSurface.tris.shrink_to_fit();
			bodywearSurface.tris.clear();
			bodywearSurface.tris.shrink_to_fit();
			bindShirt = Apparel::ShirtAttachment();
		}

		void Upload(Components::ROID bodyId, const ArmourSettings& settings)
		{
			const bool hasButtons = !indices.empty();
			const bool hasZipper = zipperSamples.size() >= 2;
			if (!hasButtons && !hasZipper)
			{
				Destroy();
				return;
			}
			if (hasButtons) EnsureTextures();
			buildStage = "uploading the closure mesh";
			Strings::Format(meshName, "%s.buttons", ownerName.c_str());
			auto& mb = platform.graphics.meshes;
			mb.Begin(to_fstring(meshName.c_str()));

			if (hasButtons)
			{
				RGBAb tint = settings.buttons.colour;
				const ButtonVertex* vertData = verts.data();
				const int32* indexData = indices.data();
				for (size_t k = 0, cornerCount = indices.size(); k + 2 < cornerCount; k += 3)
				{
					ObjectVertex ov[3];
					const ButtonBinding& binding = bindings[k / 6];
					RGBAb colour = tint;
					if (binding.seam) colour = RGBAb(binding.colour[0], binding.colour[1], binding.colour[2], 255);
					for (int32 c = 0; c < 3; c++)
					{
						const ButtonVertex& mv = vertData[indexData[k + (size_t)c]];
						ov[c].position = mv.pos;
						ov[c].normal = mv.nrm;
						ov[c].uv = mv.uv;
						ov[c].material = MaterialVertexData::Untextured(colour, binding.seam ? 0.2f : 0.72f);
						ov[c].material.colour = colour;
					}
					mb.AddTriangle(ov[0], ov[1], ov[2]);
				}
			}

			zipperVertexStart = (uint32)indices.size();
			zipperVertexCount = 0;

			if (hasZipper)
			{
				const float encodedMetalPitch = (float)zipperMetalPreset + zipperToothPitch;
				const float colT[ZIPPER_COLUMNS] = { -zipperStripHalfW, -zipperLipHalfW, 0.0f, zipperLipHalfW, zipperStripHalfW };
				const size_t nSamples = zipperSamples.size();
				auto makeZipVert = [&](float s, float t, float gape) -> ObjectVertex
				{
					ObjectVertex ov{};
					ov.position = Vec3{ 0, 0, 0 };
					ov.normal = Vec3{ 0, 0, 1 };
					ov.uv = Vec2{ s, t };
					uint8 gapeByte = (uint8)clamp((int32)(gape * 255.0f + 0.5f), 0, 255);
					ov.material.colour = RGBAb(zipperFabricColour.red, zipperFabricColour.green, zipperFabricColour.blue, gapeByte);
					ov.material.txColourId = TextureSliceId(encodedMetalPitch);
					ov.material.txNormalId = TextureSliceId(zipperPullS);
					ov.material.gloss = zipperFabricGloss;
					return ov;
				};

				for (size_t r = 0; r + 1 < nSamples; r++)
				{
					const ZipperSample& s0 = zipperSamples[r];
					const ZipperSample& s1 = zipperSamples[r + 1];
					for (int32 c = 0; c < ZIPPER_COLUMNS - 1; c++)
					{
						ObjectVertex tl = makeZipVert(s0.s, colT[c], s0.gape);
						ObjectVertex tr = makeZipVert(s0.s, colT[c + 1], s0.gape);
						ObjectVertex bl = makeZipVert(s1.s, colT[c], s1.gape);
						ObjectVertex br = makeZipVert(s1.s, colT[c + 1], s1.gape);
						mb.AddTriangle(bl, tr, br);
						mb.AddTriangle(bl, tl, tr);
						zipperVertexCount += 6;
					}
				}

				// 3D pull slider body (s = -1.5) and hanging tab (s in [-3.5, -2.5])
				auto addPullBoxVerts = [&](float sBase, bool isTab)
				{
					for (int32 f = 0; f < 6; f++)
					{
						float u0 = isTab ? -0.5f : 0.0f;
						float u1 = isTab ? 0.5f : 0.0f;
						float v0 = isTab ? (sBase - 0.5f) : sBase;
						float v1 = isTab ? (sBase + 0.5f) : sBase;
						ObjectVertex tl = makeZipVert(v0, u0, 0.0f);
						ObjectVertex tr = makeZipVert(v0, u1, 0.0f);
						ObjectVertex bl = makeZipVert(v1, u0, 0.0f);
						ObjectVertex br = makeZipVert(v1, u1, 0.0f);
						mb.AddTriangle(bl, tr, br);
						mb.AddTriangle(bl, tl, tr);
						zipperVertexCount += 6;
					}
				};
				addPullBoxVerts(-1.5f, false);
				addPullBoxVerts(-3.0f, true);
			}

			mb.End(true, false);
			mb.SetShadowCasting(to_fstring(meshName.c_str()), true);
			cstr fallbackPs = hasButtons ? BUTTON_PIXEL_SHADER : ZIPPER_PIXEL_SHADER;
			buildStage = hasButtons ? "loading g.buttons.ps and the button vertex shader" : "loading g.zipper.ps";
			loadingPixelShader = hasButtons;
			mb.SetSpecialAmbientShader(to_fstring(meshName.c_str()), "!shaders/compiled/object.vs"_fstring, to_fstring(fallbackPs), false);
			mb.SetSpecialSpotlightShader(to_fstring(meshName.c_str()), "!shaders/compiled/object.vs"_fstring, to_fstring(fallbackPs), false);
			loadingPixelShader = false;
			buildStage = "attaching the closure mesh";
			AABB bounds;
			hasMesh = mb.TryGetByName(meshName.c_str(), meshId, bounds);
			if (!hasMesh) Throw(0, "The mesh builder did not return the uploaded closure mesh of %s", ownerName.c_str());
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
			if (auto buttonSkeleton = Components::API::ForISkeletonComponent::Get(entityId))
			{
				buttonSkeleton->SharePaletteFrom(Components::ROID());
			}
			size_t totalVerts = (size_t)zipperVertexStart + (size_t)zipperVertexCount;
			posedPos.assign(totalVerts, Vec3{ 0, 0, 0 });
			posedNrm.assign(totalVerts, Vec3{ 0, 0, 1 });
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

		void WriteBoundQuad(size_t index, Vec3 pos, Vec3 nrm)
		{
			const ButtonBinding& binding = bindings[index];
			Vec3 tx{ 0, 0, 0 }, ty{ 0, 0, 0 };
			ButtonFrame(nrm, placementUp, placementFwd, OUT tx, OUT ty);
			Vec3 centre = pos + nrm * binding.lift;
			Vec3 u = tx * binding.halfU;
			Vec3 v = ty * binding.halfV;
			Vec3 c0 = centre - u - v;
			Vec3 c1 = centre + u - v;
			Vec3 c2 = centre + u + v;
			Vec3 c3 = centre - u + v;
			Vec3* outPos = posedPos.data() + index * 6;
			Vec3* outNrm = posedNrm.data() + index * 6;
			outPos[0] = c0; outPos[1] = c2; outPos[2] = c1;
			outPos[3] = c0; outPos[4] = c3; outPos[5] = c2;
			for (int32 k = 0; k < 6; k++) outNrm[k] = nrm;
		}

		// Each frame only the garment triangles the buttons are bound to are read
		void FollowGarments(Components::ROID bodyId)
		{
			buildStage = "moving the buttons with the garments";
			Apparel::IDollDresser* dresser = DresserOf(bodyId);
			if (!dresser) Throw(0, "The doll of %s lost its doll dresser", ownerName.c_str());
			auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
			auto* bodyPose = skeleton ? skeleton->DollPose() : nullptr;
			if (!bodyPose) Throw(0, "The doll of %s has no pose for its buttons", ownerName.c_str());

			bool needShirt = false, needCloth = false;
			staleGarment = false;
			const ButtonBinding* bind = bindings.data();
			size_t count = bindings.size();
			for (size_t i = 0; i < count; i++)
			{
				if (bind[i].garment == EBindGarment::Shirt) needShirt = true;
				else if (bind[i].garment == EBindGarment::Cloth) needCloth = true;
			}

			if (needShirt)
			{
				bool found = dresser->InspectSkinnedShirt([&](const Apparel::ISkinnedShirtGeometry& shirt)
				{
					Apparel::ShirtAttachment surface;
					if (!shirt.GetAttachmentSurface(OUT surface)) Throw(0, "The shirt of %s could not be read", ownerName.c_str());
					if (surface.revision != boundShirtRevision) { hasSignature = false; staleGarment = true; return; }
					for (size_t i = 0; i < count; i++)
					{
						if (bind[i].garment != EBindGarment::Shirt) continue;
						Vec3 p{ 0, 0, 0 }, n{ 0, 0, 1 };
						EvalShirt(surface, bind[i].particle, bind[i].bary, true, OUT p, OUT n);
						WriteBoundQuad(i, p, n);
					}
				});
				if (!found) Throw(0, "The shirt of %s is not available for its buttons", ownerName.c_str());
			}

			if (needCloth)
			{
				Matrix4x4 inverse = Matrix4x4::Identity();
				Vec3 scale{ 1, 1, 1 };
				float lift = 0.0f;
				ClothTransform(*dresser, bodyId, OUT inverse, OUT scale, OUT lift);
				bool found = dresser->InspectClothShirt([&](const Apparel::IClothShirtGeometry& cloth)
				{
					if (cloth.AttachmentRevision() != boundShirtRevision) { hasSignature = false; staleGarment = true; return; }
					for (size_t i = 0; i < count; i++)
					{
						if (bind[i].garment != EBindGarment::Cloth) continue;
						Vec3 p{ 0, 0, 0 }, n{ 0, 0, 1 };
						if (!cloth.EvalAttachment(bind[i].clothTriangle, bind[i].bary, OUT p, OUT n)) Throw(0, "The cloth shirt of %s no longer has a triangle its buttons use", ownerName.c_str());
						WriteBoundQuad(i, ClothPoint(inverse, scale, lift, p), ClothNormal(inverse, scale, n));
					}
				});
				if (!found) Throw(0, "The cloth shirt of %s is not available for its buttons", ownerName.c_str());
			}

			Dolls::Skinning::ISkeletonPose* appendagePoses[Apparel::MAX_DOLL_APPENDAGES] = {};
			for (int32 ai = 0; ai < Apparel::MAX_DOLL_APPENDAGES; ai++) appendagePoses[ai] = nullptr;
			bool appendagesRead = false;

			for (size_t i = 0; i < count; i++)
			{
				const ButtonBinding& b = bind[i];
				if (b.garment != EBindGarment::Bodywear) continue;
				Dolls::Skinning::ISkeletonPose* pose = bodyPose;
				if (b.appendage >= 0)
				{
					if (!appendagesRead)
					{
						appendagesRead = true;
						for (int32 ai = 0; ai < Apparel::MAX_DOLL_APPENDAGES; ai++)
						{
							Components::ROID id = dresser->AppendageId(ai);
							if (!id || !platform.world.ECS.IsActive(id)) continue;
							auto sk = Components::API::ForISkeletonComponent::Get(id);
							appendagePoses[ai] = sk ? sk->DollPose() : nullptr;
						}
					}
					pose = b.appendage < Apparel::MAX_DOLL_APPENDAGES ? appendagePoses[b.appendage] : nullptr;
					if (!pose) Throw(0, "The neck of %s has no pose for its halter buttons", ownerName.c_str());
				}
				int32 boneCount = pose->BoneCount();
				const float bary[3] = { b.bary.x, b.bary.y, b.bary.z };
				Vec3 p{ 0, 0, 0 };
				Vec3 n{ 0, 0, 0 };
				for (int32 k = 0; k < 3; k++)
				{
					const Apparel::AttachmentCorner& c = b.corner[k];
					Vec3 cp{ 0, 0, 0 };
					Vec3 cn{ 0, 0, 0 };
					float total = 0.0f;
					for (int32 j = 0; j < 4; j++)
					{
						float w = c.weight[j];
						if (w <= 0.0f) continue;
						int32 bone = c.bone[j];
						if (bone < 0 || bone >= boneCount) Throw(0, "A button of %s is bound to a bone outside the skeleton", ownerName.c_str());
						Matrix4x4 m = pose->GetSkinMatrix(bone);
						cp += ButtonMulPoint(m, c.position) * w;
						cn += ButtonMulDir(m, c.normal) * w;
						total += w;
					}
					if (total > 1.0e-5f)
					{
						float inv = 1.0f / total;
						cp = cp * inv;
						cn = cn * inv;
					}
					else
					{
						cp = c.position;
						cn = c.normal;
					}
					p += cp * bary[k];
					n += cn * bary[k];
				}
				WriteBoundQuad(i, p, ButtonNormalize(n, b.corner[0].normal));
			}

			hasZipperPull = false;
			if (!staleGarment && zipperVertexCount > 0 && zipperSamples.size() >= 2)
			{
				const size_t nSamples = zipperSamples.size();
				bool zipAppendagesLoaded = false;
				const ZipperSample* samples = zipperSamples.data();
				Vec3 samplePos[ZIPPER_MAX_SAMPLES];
				Vec3 sampleNrm[ZIPPER_MAX_SAMPLES];

				for (size_t i = 0; i < nSamples; i++)
				{
					const ZipperSample& s = samples[i];
					Dolls::Skinning::ISkeletonPose* pose = bodyPose;
					if (s.appendage >= 0)
					{
						if (!zipAppendagesLoaded)
						{
							zipAppendagesLoaded = true;
							for (int32 ai = 0; ai < Apparel::MAX_DOLL_APPENDAGES; ai++)
							{
								Components::ROID id = dresser->AppendageId(ai);
								if (!id || !platform.world.ECS.IsActive(id)) continue;
								auto sk = Components::API::ForISkeletonComponent::Get(id);
								appendagePoses[ai] = sk ? sk->DollPose() : nullptr;
							}
						}
						pose = s.appendage < Apparel::MAX_DOLL_APPENDAGES ? appendagePoses[s.appendage] : nullptr;
						if (!pose) Throw(0, "The neck of %s has no pose for its zipper", ownerName.c_str());
					}
					int32 boneCount = pose->BoneCount();
					const float bary[3] = { s.bary.x, s.bary.y, s.bary.z };
					Vec3 p{ 0, 0, 0 };
					Vec3 n{ 0, 0, 0 };
					for (int32 k = 0; k < 3; k++)
					{
						const Apparel::AttachmentCorner& c = s.corner[k];
						Vec3 cp{ 0, 0, 0 };
						Vec3 cn{ 0, 0, 0 };
						float total = 0.0f;
						for (int32 j = 0; j < 4; j++)
						{
							float w = c.weight[j];
							if (w <= 0.0f) continue;
							int32 bone = c.bone[j];
							if (bone < 0 || bone >= boneCount) Throw(0, "A zipper sample of %s is bound to a bone outside the skeleton", ownerName.c_str());
							Matrix4x4 m = pose->GetSkinMatrix(bone);
							cp += ButtonMulPoint(m, c.position) * w;
							cn += ButtonMulDir(m, c.normal) * w;
							total += w;
						}
						if (total > 1.0e-5f)
						{
							float inv = 1.0f / total;
							cp = cp * inv;
							cn = cn * inv;
						}
						else
						{
							cp = c.position;
							cn = c.normal;
						}
						p += cp * bary[k];
						n += cn * bary[k];
					}
					samplePos[i] = p;
					sampleNrm[i] = ButtonNormalize(n, s.corner[0].normal);
				}

				const float colT[ZIPPER_COLUMNS] = { -zipperStripHalfW, -zipperLipHalfW, 0.0f, zipperLipHalfW, zipperStripHalfW };
				const float colLift[ZIPPER_COLUMNS] = { ZIPPER_OUTER_LIFT, ZIPPER_LIP_LIFT, ZIPPER_CLEFT_LIFT, ZIPPER_LIP_LIFT, ZIPPER_OUTER_LIFT };

				Vec3 rowPts[ZIPPER_MAX_SAMPLES][ZIPPER_COLUMNS];
				Vec3 rowDown[ZIPPER_MAX_SAMPLES];
				Vec3 rowRight[ZIPPER_MAX_SAMPLES];
				for (size_t i = 0; i < nSamples; i++)
				{
					Vec3 n = sampleNrm[i];
					Vec3 dRaw = i == 0 ? (samplePos[1] - samplePos[0])
						: (i + 1 == nSamples ? (samplePos[i] - samplePos[i - 1]) : (samplePos[i + 1] - samplePos[i - 1]));
					dRaw = dRaw - n * Dot(dRaw, n);
					Vec3 down = ButtonNormalize(dRaw, -placementUp);
					Vec3 right = ButtonNormalize(Cross(n, down), Cross(n, -placementUp));
					rowDown[i] = down;
					rowRight[i] = right;
					for (int32 c = 0; c < ZIPPER_COLUMNS; c++)
					{
						rowPts[i][c] = samplePos[i] + n * colLift[c] + right * colT[c];
					}
				}

				Vec3* outP = posedPos.data() + zipperVertexStart;
				Vec3* outN = posedNrm.data() + zipperVertexStart;
				for (size_t r = 0; r + 1 < nSamples; r++)
				{
					const Vec3 n0 = sampleNrm[r];
					const Vec3 n1 = sampleNrm[r + 1];
					for (int32 c = 0; c < ZIPPER_COLUMNS - 1; c++)
					{
						const Vec3 tl = rowPts[r][c];
						const Vec3 tr = rowPts[r][c + 1];
						const Vec3 bl = rowPts[r + 1][c];
						const Vec3 br = rowPts[r + 1][c + 1];
						outP[0] = bl; outP[1] = tr; outP[2] = br;
						outN[0] = n1; outN[1] = n0; outN[2] = n1;
						outP[3] = bl; outP[4] = tl; outP[5] = tr;
						outN[3] = n1; outN[4] = n0; outN[5] = n0;
						outP += 6;
						outN += 6;
					}
				}

				// Interpolate frame at zipperPullS for the 3D metal slider body + hanging pull tab
				size_t seg = 0;
				while (seg + 2 < nSamples && samples[seg + 1].s < zipperPullS) seg++;
				float s0 = samples[seg].s;
				float s1 = samples[seg + 1].s;
				float frac = s1 > s0 + 1.0e-6f ? clamp((zipperPullS - s0) / (s1 - s0), 0.0f, 1.0f) : 0.0f;
				Vec3 pullP = samplePos[seg] * (1.0f - frac) + samplePos[seg + 1] * frac;
				Vec3 pullN = ButtonNormalize(sampleNrm[seg] * (1.0f - frac) + sampleNrm[seg + 1] * frac, sampleNrm[seg]);
				Vec3 pullD = ButtonNormalize(rowDown[seg] * (1.0f - frac) + rowDown[seg + 1] * frac, rowDown[seg]);
				pullD = ButtonNormalize(pullD - pullN * Dot(pullD, pullN), pullD);
				Vec3 pullR = ButtonNormalize(Cross(pullN, pullD), rowRight[seg]);

				auto writeBox = [&](Vec3 centre, Vec3 axR, Vec3 axU, Vec3 axN, float hR, float hU, float hN)
				{
					auto emitFace = [&](Vec3 fCentre, Vec3 fu, Vec3 fv, Vec3 fn)
					{
						Vec3 bl = fCentre - fu - fv;
						Vec3 br = fCentre + fu - fv;
						Vec3 tr = fCentre + fu + fv;
						Vec3 tl = fCentre - fu + fv;
						outP[0] = bl; outP[1] = tr; outP[2] = br;
						outP[3] = bl; outP[4] = tl; outP[5] = tr;
						for (int32 k = 0; k < 6; k++) outN[k] = fn;
						outP += 6;
						outN += 6;
					};
					Vec3 r = axR * hR;
					Vec3 u = axU * hU;
					Vec3 n = axN * hN;
					emitFace(centre + n,  r,  u,  axN);
					emitFace(centre - n, -r,  u, -axN);
					emitFace(centre + r, -n,  u,  axR);
					emitFace(centre - r,  n,  u, -axR);
					emitFace(centre + u,  r, -n,  axU);
					emitFace(centre - u,  r,  n, -axU);
				};

				// Slider body sitting proud of the closure cleft
				Vec3 sliderCentre = pullP + pullN * 0.0026f + pullD * 0.0040f;
				writeBox(sliderCentre, pullR, -pullD, pullN, 0.0028f, 0.0042f, 0.0016f);

				// Hanging pull tab attached below the slider bridge, angled slightly off the back so it clears the fabric
				Vec3 tabDir = ButtonNormalize(pullD * 0.96f + pullN * 0.28f, pullD);
				Vec3 tabN = ButtonNormalize(Cross(tabDir, pullR), pullN);
				Vec3 tabCentre = pullP + pullN * 0.0044f + pullD * 0.0135f;
				writeBox(tabCentre, pullR, -tabDir, tabN, 0.0023f, 0.0068f, 0.0007f);

				zipperPullLocalPos[0] = pullP + pullD * 0.0040f;
				zipperPullLocalNrm[0] = pullN;
				zipperPullLocalPos[1] = pullP + pullD * 0.0135f;
				zipperPullLocalNrm[1] = pullN;
				hasZipperPull = true;
			}

			if (!staleGarment && !posedPos.empty())
			{
				platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, posedPos.data(), posedNrm.data(), (uint32)posedPos.size());
			}
		}

		void PoseButtons(Components::ROID bodyId)
		{
			if (!EntityId() || !bodyId) return;
			FollowDollModel(bodyId, entityId);
			ButtonTextureCache& cache = ButtonCache();
			try
			{
				const bool hasButtons = zipperVertexStart > 0;
				if (hasButtons && !cache.generated) EnsureTextures();
				bool ready = !hasButtons || TexturesReady(cache);
				if (ready != sectionBound) BindSection();
				else if (hasButtons) BindTextures();
				FollowGarments(bodyId);
			}
			catch (IException& ex)
			{
				failedSignature = signature;
				buildRetryDelay = CALLS_BETWEEN_RETRIES;
				ReportBuildError(ex.Message());
				Destroy();
			}
			catch (const std::exception& ex)
			{
				failedSignature = signature;
				buildRetryDelay = CALLS_BETWEEN_RETRIES;
				ReportBuildError(ex.what());
				Destroy();
			}
		}

		static uint64 Mix(uint64 h, uint32 v)
		{
			h ^= (uint64)v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2);
			return h;
		}

		static uint32 FloatBits(float value)
		{
			uint32 bits = 0;
			memcpy(&bits, &value, sizeof(bits));
			return bits;
		}

		static uint64 SignatureOf(const ArmourSettings& settings, const ButtonGarment& garment, Components::ROID bodyId)
		{
			const ArmourSettings::ButtonSettings& b = settings.buttons;
			uint64 h = 1469598103934665603ull;
			h = Mix(h, (uint32)b.sleeveEnds);
			h = Mix(h, (uint32)b.shirtFront);
			h = Mix(h, (uint32)b.collar);
			h = Mix(h, (uint32)b.halterTop);
			h = Mix(h, (uint32)b.halterAuto);
			h = Mix(h, (uint32)b.bodywearClosure);
			h = Mix(h, (uint32)b.zipperMetal);
			h = Mix(h, FloatBits(b.zipperLengthMm));
			h = Mix(h, FloatBits(b.zipperPullPosition));
			h = Mix(h, FloatBits(b.zipperToothSizeMm));
			h = Mix(h, FloatBits(garment.bodywear.extrusionMm));
			h = Mix(h, FloatBits(garment.bodywear.meshBodysuitThicknessMm));
			h = Mix(h, FloatBits(garment.shirt.fit));
			h = Mix(h, FloatBits(garment.shirt.lengthBelowWaist));
			h = Mix(h, FloatBits(garment.shirt.cuffHeight));
			h = Mix(h, FloatBits(garment.shirt.seamDepth));
			h = Mix(h, (uint32)garment.shirt.front);
			h = Mix(h, (uint32)garment.shirt.tucked);
			h = Mix(h, (uint32)garment.shirt.meshDensityExp);
			h = Mix(h, (uint32)garment.shirt.boning);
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
			Apparel::IDollDresser* dresser = DresserOf(bodyId);
			if (dresser)
			{
				auto mixRevision = [&](uint64 revision)
				{
					h = Mix(h, (uint32)revision);
					h = Mix(h, (uint32)(revision >> 32));
				};
				if (garment.showShirt && (b.sleeveEnds || b.shirtFront || b.collar))
				{
					if (!dresser->InspectSkinnedShirt([&](const Apparel::ISkinnedShirtGeometry& shirt) { mixRevision(shirt.AttachmentRevision()); }))
					{
						dresser->InspectClothShirt([&](const Apparel::IClothShirtGeometry& cloth) { mixRevision(cloth.AttachmentRevision()); });
					}
				}
				if (garment.showBodywear && (b.sleeveEnds || HalterButtonsOn(b, garment) || BodywearZipperOn(b, garment)))
				{
					dresser->InspectBodywear([&](const Apparel::IBodywearGeometry& bodywear) { mixRevision(bodywear.AttachmentRevision()); });
					h = Mix(h, (uint32)dresser->InspectTights([](const Apparel::ITightsGeometry&) {}));
					if (HalterButtonsOn(b, garment) || BodywearZipperOn(b, garment))
					{
						RGBAb c = Apparel::BodywearMaterial(garment.bodywear).colour;
						h = Mix(h, (uint32)c.red | ((uint32)c.green << 8) | ((uint32)c.blue << 16));
						h = Mix(h, FloatBits(garment.bodywear.gloss));
					}
				}
			}
			return h;
		}

	public:
		ButtonRig(Platform& _platform, cstr _ownerName) : platform(_platform), ownerName(_ownerName ? _ownerName : "buttons")
		{
			ButtonRigList& list = ButtonRigs();
			if (list.count < BUTTON_SHADOW_MAX_RIGS)
			{
				list.rigs[list.count++] = this;
				shadowListed = true;
			}
			replayRig = ownerName.c_str() && strncmp(ownerName.c_str(), "animatrix.analysis.buttons.", 27) == 0;
		}

		~ButtonRig()
		{
			if (shadowListed)
			{
				ButtonRigList& list = ButtonRigs();
				for (int32 i = 0; i < list.count; i++)
				{
					if (list.rigs[i] == this)
					{
						list.rigs[i] = list.rigs[--list.count];
						break;
					}
				}
			}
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
			verts.clear();
			indices.clear();
			bindings.clear();
			zipperSamples.clear();
			zipperTotalLength = 0.0f;
			zipperVertexStart = 0;
			zipperVertexCount = 0;
			hasZipperPull = false;
			hasSignature = false;
		}

	private:
		void ClearBuildError()
		{
			if (lastBuildError[0])
			{
				platform.graphics.gui.ClearFileError(lastBuildErrorFile);
				lastBuildError[0] = 0;
			}
		}

	public:
		void Build(Components::ROID bodyId, const DollSettings& doll, const ArmourSettings& settings, const ButtonGarment& garment) override
		{
			const ArmourSettings::ButtonSettings& b = settings.buttons;
			// Changing only the shadow does not place the buttons again
			shadowStrength = clamp(b.shadowStrength, 0.0f, 1.0f);
			if ((!b.sleeveEnds && !b.shirtFront && !b.collar && !HalterButtonsOn(b, garment) && !BodywearZipperOn(b, garment)) || !bodyId)
			{
				Destroy();
				ClearBuildError();
				return;
			}
			uint64 sig = SignatureOf(settings, garment, bodyId);
			if (hasSignature && sig == signature) return;
			if (buildRetryDelay > 0 && failedSignature == sig)
			{
				buildRetryDelay--;
				return;
			}
			buildRetryDelay = 0;
			try
			{
				buildStage = "loading the doll body";
				loadingPixelShader = false;
				auto skeleton = Components::API::ForISkeletonComponent::Get(bodyId);
				auto* bodySubModel = skeleton ? skeleton->DollSubModel() : nullptr;
				auto* pose = skeleton ? skeleton->DollPose() : nullptr;
				if (!bodySubModel || bodySubModel->GetLODCount() <= 0) Throw(0, "The doll of %s has no body mesh to put buttons on", ownerName.c_str());
				placementBody = bodyId;
				PlaceButtons(*bodySubModel, doll, settings, garment, pose);
				char problem[1024];
				memcpy(problem, placementProblem, sizeof(problem));
				Upload(bodyId, settings);
				signature = sig;
				hasSignature = true; // Also remember an empty placement; a change of settings or garment places the buttons again
				if (EntityId()) PoseButtons(bodyId);
				if (problem[0])
				{
					buildStage = "placing the buttons";
					ReportBuildMessage("animatrix.buttons", problem);
				}
				else if (!indices.empty() || zipperVertexCount > 0) ClearBuildError();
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

		bool BelongsTo(const Platform& other) const
		{
			return &platform == &other;
		}

		// Adds one group for the shirt buttons and one for the bodywear buttons, in world space as the button entity is drawn now
		void AppendContactShadows(ButtonShadowData& data, float replayStrength)
		{
			float strength = replayRig && replayStrength >= 0.0f ? replayStrength : shadowStrength;
			if (strength <= 0.0f || !EntityId() || !sectionBound || staleGarment) return;
			if (!platform.graphics.scene.ContainsDynamicObject(entityId)) return;
			auto body = Components::API::ForIBodyComponent::Get(entityId);
			if (!body || body->GetTransparency() >= 1.0f) return;
			const ButtonBinding* bind = bindings.data();
			const Vec3* positions = posedPos.data();
			const Vec3* normals = posedNrm.data();
			size_t count = bindings.size();
			if (posedPos.size() < count * 6 || posedNrm.size() < count * 6) return;
			if (count == 0 && !hasZipperPull) return;

			const Matrix4x4 model = body->Model();
			const Vec3 scale = body->Scale();
			Vec3 absScale{ fabsf(scale.x), fabsf(scale.y), fabsf(scale.z) };
			float radiusScale = max(absScale.x, max(absScale.y, absScale.z));
			float radius = placementSize * 0.5f * radiusScale;
			float inverseX = absScale.x > 1.0e-8f ? 1.0f / scale.x : 0.0f;
			float inverseY = absScale.y > 1.0e-8f ? 1.0f / scale.y : 0.0f;
			float inverseZ = absScale.z > 1.0e-8f ? 1.0f / scale.z : 0.0f;

			for (int32 garmentKind = 0; garmentKind < 2; garmentKind++)
			{
				if (data.groupCount >= Graphics::BUTTON_SHADOW_MAX_GROUPS) return;
				int32 first = data.buttonCount;
				Vec3 lo{ 1.0e9f, 1.0e9f, 1.0e9f };
				Vec3 hi{ -1.0e9f, -1.0e9f, -1.0e9f };
				for (size_t i = 0; i < count && data.buttonCount < Graphics::BUTTON_SHADOW_MAX_BUTTONS; i++)
				{
					const ButtonBinding& b = bind[i];
					if (b.seam) continue;
					int32 kind = b.garment == EBindGarment::Bodywear ? 1 : 0;
					if (kind != garmentKind) continue;
					// The first two corners of each quad's first triangle are opposite corners, see WriteBoundQuad
					Vec3 n = normals[i * 6];
					Vec3 local = (positions[i * 6] + positions[i * 6 + 1]) * 0.5f - n * b.lift;
					Vec3 world = ButtonMulPoint(model, Vec3{ local.x * scale.x, local.y * scale.y, local.z * scale.z });
					Vec3 worldN = ButtonNormalize(ButtonMulDir(model, Vec3{ n.x * inverseX, n.y * inverseY, n.z * inverseZ }), n);
					data.buttons[2 * data.buttonCount] = Vec4{ world.x, world.y, world.z, radius };
					data.buttons[2 * data.buttonCount + 1] = Vec4{ worldN.x, worldN.y, worldN.z, 0.0f };
					data.buttonCount++;
					lo = Vec3{ min(lo.x, world.x), min(lo.y, world.y), min(lo.z, world.z) };
					hi = Vec3{ max(hi.x, world.x), max(hi.y, world.y), max(hi.z, world.z) };
				}
				if (garmentKind == 1 && hasZipperPull)
				{
					const float pullRadii[2] = { 0.0045f * radiusScale, 0.0038f * radiusScale };
					for (int32 p = 0; p < 2 && data.buttonCount < Graphics::BUTTON_SHADOW_MAX_BUTTONS; p++)
					{
						Vec3 local = zipperPullLocalPos[p];
						Vec3 n = zipperPullLocalNrm[p];
						Vec3 world = ButtonMulPoint(model, Vec3{ local.x * scale.x, local.y * scale.y, local.z * scale.z });
						Vec3 worldN = ButtonNormalize(ButtonMulDir(model, Vec3{ n.x * inverseX, n.y * inverseY, n.z * inverseZ }), n);
						data.buttons[2 * data.buttonCount] = Vec4{ world.x, world.y, world.z, pullRadii[p] };
						data.buttons[2 * data.buttonCount + 1] = Vec4{ worldN.x, worldN.y, worldN.z, 0.0f };
						data.buttonCount++;
						lo = Vec3{ min(lo.x, world.x), min(lo.y, world.y), min(lo.z, world.z) };
						hi = Vec3{ max(hi.x, world.x), max(hi.y, world.y), max(hi.z, world.z) };
					}
				}
				int32 added = data.buttonCount - first;
				if (added == 0) continue;
				Vec3 centre = (lo + hi) * 0.5f;
				Vec3 half = hi - centre;
				float bound = sqrtf(Dot(half, half)) + radius * (1.0f + BUTTON_SHADOW_SPREAD);
				// The first index is into the button array; BindButtonContactShadows turns it into an index of the packed data
				data.groups[2 * data.groupCount] = Vec4{ centre.x, centre.y, centre.z, bound };
				data.groups[2 * data.groupCount + 1] = Vec4{ (float)first, (float)added, (float)garmentKind, strength };
				data.groupCount++;
			}
		}
	};
}

void BindButtonContactShadows(Platform& platform, bool firstPass, float replayStrength)
{
	Graphics::IRenderer& renderer = platform.graphics.renderer;
	if (!firstPass)
	{
		renderer.RebindButtonContactShadows();
		return;
	}
	ButtonRigList& list = ButtonRigs();
	static ButtonShadowData data{};
	data.groupCount = 0;
	data.buttonCount = 0;
	for (int32 i = 0; i < list.count; i++)
	{
		ButtonRig* rig = list.rigs[i];
		if (rig->BelongsTo(platform)) rig->AppendContactShadows(data, replayStrength);
	}
	if (data.buttonCount == 0)
	{
		if (shadowDataBound && shadowOwner == &platform)
		{
			renderer.BindButtonContactShadows(nullptr, 0);
			shadowDataBound = false;
			shadowOwner = nullptr;
		}
		return;
	}
	int32 buttonStart = 1 + 2 * data.groupCount;
	data.packed[0] = Vec4{ (float)data.groupCount, 0.0f, 0.0f, 0.0f };
	for (int32 g = 0; g < data.groupCount; g++)
	{
		data.packed[1 + 2 * g] = data.groups[2 * g];
		Vec4 info = data.groups[2 * g + 1];
		info.x = (float)buttonStart + info.x * 2.0f;
		data.packed[2 + 2 * g] = info;
	}
	memcpy(data.packed + buttonStart, data.buttons, sizeof(Vec4) * 2 * (size_t)data.buttonCount);
	uint32 total = (uint32)(buttonStart + 2 * data.buttonCount);
	renderer.BindButtonContactShadows(data.packed, total);
	shadowDataBound = true;
	shadowOwner = &platform;
}

IButtonRig* CreateButtonRig(Platform& platform, cstr ownerName)
{
	return new ButtonRig(platform, ownerName);
}
}
