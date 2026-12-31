// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The covered body of a doll dresser, moved from the locomotion stage of the animatrix (RebuildBodyMesh, SetBodyMesh, ApplyCoveredBodySections and SyncBodyCover in animatrix.stage.cpp):
// the LOD 0 skin of the body with the triangles the garments cover collapsed, on a mesh of the doll dresser's own, so the doll's shared mesh is unchanged.
// The body's own mesh is saved from its body component and put back when nothing is covered. The section looks come from the doll description

#include "rococo.apparel.rendering.internal.h"
#include <rococo.apparel.covered.h>
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <rococo.renderer.textures.h>
#include <rococo.io.h>
#include <RAL/RAL.h>
#include <rococo.strings.h>
#include <rococo.dolls.skinning.h>
#include <components/rococo.ecs.h>
#include <components/rococo.components.body.h>
#include <components/rococo.components.skeleton.h>
#include <vector>
#include <algorithm>

using namespace Rococo;
using namespace Rococo::Apparel;
using namespace Rococo::Components;

namespace
{
	bool AssetExists(Platform& platform, cstr pingPath)
	{
		if (pingPath == nullptr || *pingPath == 0) return false;
		try
		{
			U8FilePath sysPath;
			platform.os.installation.ConvertPingPathToSysPath(pingPath, OUT sysPath);
			return IO::IsFileExistant(sysPath.buf);
		}
		catch (IException&)
		{
			return false;
		}
	}

	class DressedCoveredBody final : public IDressedCoveredBody
	{
		Platform& platform;
		HString coveredMeshName;

		bool isHidden = false;
		Components::ROID hiddenBodyId;
		ID_SYS_MESH savedMesh;
		bool hasSavedMesh = false;
		std::vector<uint8> shownCovered;

		// Draws the given mesh on the body
		void SetBodyMesh(Components::ROID bodyId, ID_SYS_MESH meshId)
		{
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (body) body->SetMesh(meshId);
		}

		// Gives the covered body mesh the sections of the body, as the doll house gives them to the doll's shared meshes, with the looks of the doll description
		void ApplyCoveredBodySections(const DollDescription& doll, cstr bodyName, const Dolls::Geometry::ILod& lod)
		{
			ID_SYS_MESH meshId;
			AABB bounds;
			if (!platform.graphics.meshes.TryGetByName(coveredMeshName.c_str(), OUT meshId, OUT bounds)) return;

			int32 nSections = lod.GetSectionCount();
			std::vector<RAL::RALMeshSection> sections((size_t)nSections);
			for (int32 s = 0; s < nSections; s++)
			{
				Dolls::Texturing::SectionVertexRange range = Dolls::Texturing::GetSectionVertexRange(lod, s);
				sections[(size_t)s].firstVertex = (uint32)range.firstVertex;
				sections[(size_t)s].vertexCount = (uint32)range.vertexCount;
			}

			auto& renderer = platform.graphics.renderer;
			for (int32 i = 0; i < doll.sectionCount; i++)
			{
				auto& src = doll.sections[i];
				if (!Strings::Eq(src.subModel, bodyName) || src.index < 0 || src.index >= nSections) continue;
				RAL::RALMeshSection& section = sections[(size_t)src.index];

				try
				{
					Dolls::Texturing::SectionMaps maps;
					if (src.colour.length() > 0 && AssetExists(platform, src.colour.c_str()))
					{
						maps.hasColour = true;
						maps.alphaClip = src.alphaClip;
						section.colour = renderer.Textures().LoadDDSTexture(src.colour.c_str());
						if (src.normal.length() > 0 && AssetExists(platform, src.normal.c_str()))
						{
							maps.hasNormal = true;
							section.normal = renderer.Textures().LoadDDSTexture(src.normal.c_str());
						}
						if (src.srmf.length() > 0 && AssetExists(platform, src.srmf.c_str()))
						{
							maps.hasSRMF = true;
							section.srmf = renderer.Textures().LoadDDSTexture(src.srmf.c_str());
						}
						if (src.hairTangent.length() > 0 && AssetExists(platform, src.hairTangent.c_str()))
						{
							maps.hasHairTangent = true;
							section.hairTangent = renderer.Textures().LoadDDSTexture(src.hairTangent.c_str());
						}
						cstr pixelShader = Dolls::Texturing::GetSectionPixelShader(maps);
						if (pixelShader) section.psAmbientShader = renderer.Shaders().CreatePixelShader(pixelShader);
						section.isAlphaClipped = maps.alphaClip;
					}
				}
				catch (IException&)
				{
					// As the doll house: a section whose textures fail to load is drawn flat coloured
				}

				section.isTwoSided = src.twoSided;
				section.isHidden = src.hidden;
			}

			renderer.Meshes().SetMeshSections(meshId, sections.data(), (uint32)sections.size());
		}

		// Rebuilds the body's LOD 0 skinned renderer mesh from the doll, as the doll house baked it: three vertices a triangle, section by section,
		// with each covered body triangle collapsed to a point and given one corner's bone weights, so skinning keeps it degenerate
		void RebuildBodyMesh(const DollDresserBinding& binding, const uint8* covered, int32 coveredCount)
		{
			Components::ROID bodyId = binding.bodyId;
			const DollDescription& doll = *binding.doll;
			cstr bodyName = binding.coveredSubModel ? binding.coveredSubModel : doll.body.c_str();

			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
			if (!subModel)
			{
				Throw(0, "The covered skin of the body %s, entity #%llX, cannot be built: it has no skeleton sub model. Bind the body to its doll with BindSkinnedBody", bodyName, (unsigned long long) bodyId.Value());
			}
			if (subModel->GetLODCount() <= 0)
			{
				Throw(0, "The covered skin of the body %s cannot be built: the body has no LOD", bodyName);
			}
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (!body)
			{
				Throw(0, "The covered skin of the body %s, entity #%llX, cannot be built: it has no body component. Give the body entity a body component", bodyName, (unsigned long long) bodyId.Value());
			}

			if (!covered)
			{
				Restore(bodyId);
				return;
			}

			// Save the body's own mesh before the covered mesh replaces it, unless the covered mesh is already on it
			if (!isHidden || hiddenBodyId != bodyId || body->Mesh() != CoveredMeshId())
			{
				savedMesh = body->Mesh();
				hasSavedMesh = true;
			}

			auto& lod = subModel->Lod(0);

			cstr helpers = "";
			for (int32 i = 0; i < doll.skinFoldCount; i++)
			{
				if (Strings::EqI(doll.skinFolds[i].subModel.c_str(), bodyName)) helpers = doll.skinFolds[i].helperBones.c_str();
			}

			// rococo.apparel fills the corners of the covered skin, three a triangle, which are then added to the renderer mesh
			int32 cornerCapacity = 0;
			for (int32 s = 0; s < lod.GetSectionCount(); s++) cornerCapacity += 3 * (int32)lod.GetSection(s).GetTriangleArray().nElements;
			std::vector<CoveredBodyCorner> corners((size_t)cornerCapacity);
			int32 cornerCount = BuildCoveredBodySkin(*subModel, helpers, bodyName, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, covered, coveredCount, corners.data(), cornerCapacity);

			auto toBoneWeights = [](const CoveredBodyBoneWeights& w)
			{
				Graphics::BoneWeights result;
				for (int k = 0; k < CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; k++)
				{
					result.index[k] = w.index[k];
					result.weight[k] = w.weight[k];
				}
				return result;
			};
			auto toVertex = [](const CoveredBodyCorner& c)
			{
				Graphics::ObjectVertex v;
				v.position = c.position;
				v.normal = c.normal;
				v.uv = c.uv;
				v.material = Graphics::MaterialVertexData::Untextured(c.colour, c.gloss);
				return v;
			};

			auto& meshes = platform.graphics.meshes;
			meshes.Begin(to_fstring(coveredMeshName.c_str()));
			for (int32 i = 0; i + 2 < cornerCount; i += 3)
			{
				meshes.AddTriangle(toVertex(corners[(size_t)i]), toVertex(corners[(size_t)i + 1]), toVertex(corners[(size_t)i + 2]));
				meshes.AddBoneWeights(toBoneWeights(corners[(size_t)i].boneWeights), toBoneWeights(corners[(size_t)i + 1].boneWeights), toBoneWeights(corners[(size_t)i + 2].boneWeights));
			}
			meshes.End(false, false);

			// The doll house draws its skinned meshes with the skinned vertex shaders, which apply the bone palette. Without them the body would be drawn in its bind pose
			meshes.SetSpecialAmbientShader(to_fstring(coveredMeshName.c_str()), "!shaders/compiled/skinned_2bone.ambient.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
			meshes.SetSpecialSpotlightShader(to_fstring(coveredMeshName.c_str()), "!shaders/compiled/skinned_2bone.vs"_fstring, "!shaders/compiled/object.ps"_fstring, false);

			// The new mesh has no sections, which carry the textures and hidden flags: give it the body's
			ApplyCoveredBodySections(doll, bodyName, lod);

			ID_SYS_MESH coveredId = CoveredMeshId();
			body->SetMesh(coveredId);
			hiddenBodyId = bodyId;
		}

		ID_SYS_MESH CoveredMeshId()
		{
			ID_SYS_MESH id;
			AABB bounds;
			if (!platform.graphics.meshes.TryGetByName(coveredMeshName.c_str(), OUT id, OUT bounds)) return ID_SYS_MESH();
			return id;
		}

	public:
		DressedCoveredBody(Platform& _platform, cstr name) : platform(_platform), coveredMeshName(name) {}

		void Reset() override
		{
			isHidden = false;
			hiddenBodyId = Components::ROID();
			hasSavedMesh = false;
			shownCovered.clear();
		}

		void Restore(Components::ROID bodyId) override
		{
			if (isHidden && hasSavedMesh && hiddenBodyId == bodyId && platform.world.ECS.IsActive(bodyId))
			{
				auto body = API::ForIBodyComponent::Get(bodyId);
				// Only put the saved mesh back if the covered mesh is still the one drawn, so a mesh the app changed meanwhile is kept
				if (body && body->Mesh() == CoveredMeshId()) body->SetMesh(savedMesh);
			}
			isHidden = false;
			shownCovered.clear();
		}

		void BakePosedBody(const DollDresserBinding& binding, const uint8* covered, int32 coveredCount) override
		{
			if (!covered || coveredCount <= 0 || !isHidden) return;
			Components::ROID bodyId = binding.bodyId;
			const DollDescription& doll = *binding.doll;
			cstr bodyName = binding.coveredSubModel ? binding.coveredSubModel : doll.body.c_str();

			auto skeleton = API::ForISkeletonComponent::Get(bodyId);
			auto* subModel = skeleton ? skeleton->DollSubModel() : nullptr;
			auto* pose = skeleton ? skeleton->DollPose() : nullptr;
			auto body = API::ForIBodyComponent::Get(bodyId);
			if (!subModel || !pose || !body || subModel->GetLODCount() <= 0) return;
			auto& lod = subModel->Lod(0);

			cstr helpers = "";
			for (int32 i = 0; i < doll.skinFoldCount; i++)
			{
				if (Strings::EqI(doll.skinFolds[i].subModel.c_str(), bodyName)) helpers = doll.skinFolds[i].helperBones.c_str();
			}

			auto bones = subModel->GetBoneArray();
			std::vector<int32> foldTargets(bones.nElements);
			(void)Dolls::Skinning::MapSkinFolds(bones, helpers, foldTargets.data(), (int32)foldTargets.size());
			AutoFree<Dolls::Skinning::ISubModelSkin> skin = Dolls::Skinning::BuildSubModelSkin(lod, (int32)bones.nElements, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, { foldTargets.data(), foldTargets.size() });
			auto paletteBones = skin->PaletteBones();

			int32 cornerCapacity = 0;
			for (int32 s = 0; s < lod.GetSectionCount(); s++) cornerCapacity += 3 * (int32)lod.GetSection(s).GetTriangleArray().nElements;
			std::vector<CoveredBodyCorner> corners((size_t)cornerCapacity);
			int32 cornerCount = BuildCoveredBodySkin(*subModel, helpers, bodyName, Graphics::BoneMatrices::BONE_MATRIX_CAPACITY, covered, coveredCount, corners.data(), cornerCapacity);

			int32 boneCount = pose->BoneCount();
			std::vector<Matrix4x4> palette((size_t)paletteBones.nElements, Matrix4x4::Identity());
			pose->ComputePalette(paletteBones, palette.data());

			auto toVertex = [&](const CoveredBodyCorner& c)
			{
				Graphics::ObjectVertex v;
				Vec3 p{ 0, 0, 0 }, n{ 0, 0, 0 };
				float total = 0.0f;
				for (int k = 0; k < CoveredBodyBoneWeights::MAX_BONES_PER_VERTEX; k++)
				{
					float w = (float)c.boneWeights.weight[k];
					size_t pi = c.boneWeights.index[k];
					if (w <= 0.0f || pi >= palette.size()) continue;
					p = p + TransformPosition(palette[pi], c.position) * w;
					n = n + TransformDirection(palette[pi], c.normal) * w;
					total += w;
				}
				v.position = total > 0.0f ? p * (1.0f / total) : c.position;
				v.normal = total > 0.0f ? NormalizeOr(n, c.normal) : c.normal;
				v.uv = c.uv;
				v.material = Graphics::MaterialVertexData::Untextured(c.colour, c.gloss);
				return v;
			};
			UNUSED(boneCount);

			auto& meshes = platform.graphics.meshes;
			meshes.Begin(to_fstring(coveredMeshName.c_str()));
			for (int32 i = 0; i + 2 < cornerCount; i += 3)
			{
				meshes.AddTriangle(toVertex(corners[(size_t)i]), toVertex(corners[(size_t)i + 1]), toVertex(corners[(size_t)i + 2]));
			}
			meshes.End(false, false);

			// The corners are already posed, so the mesh is drawn with the object shaders, which do not apply the bone palette
			meshes.SetSpecialAmbientShader(to_fstring(coveredMeshName.c_str()), "!shaders/compiled/object.vs"_fstring, "!shaders/compiled/g.object.ps"_fstring, false);
			meshes.SetSpecialSpotlightShader(to_fstring(coveredMeshName.c_str()), "!shaders/compiled/object.vs"_fstring, "!shaders/compiled/object.ps"_fstring, false);

			ApplyCoveredBodySections(doll, bodyName, lod);
			body->SetMesh(CoveredMeshId());
		}

		void Sync(const DollDresserBinding& binding, const uint8* covered, int32 coveredCount) override
		{
			bool wantHidden = covered != nullptr && coveredCount > 0;
			bool sameBody = hiddenBodyId == binding.bodyId;
			bool sameFlags = !wantHidden || (sameBody && coveredCount == (int32)shownCovered.size() && std::equal(shownCovered.begin(), shownCovered.end(), covered));

			// If the app gave the body another mesh while it was covered, hide again on the new mesh
			if (wantHidden && isHidden && sameBody)
			{
				auto body = API::ForIBodyComponent::Get(binding.bodyId);
				if (body && body->Mesh() != CoveredMeshId()) sameFlags = false;
			}

			if (wantHidden == isHidden && sameFlags && (sameBody || !wantHidden)) return;

			if (isHidden && !sameBody)
			{
				// The body changed: the old body is left as it is, and the new one is covered below
				isHidden = false;
				hasSavedMesh = false;
			}

			RebuildBodyMesh(binding, wantHidden ? covered : nullptr, coveredCount);
			isHidden = wantHidden;
			if (wantHidden)
			{
				shownCovered.assign(covered, covered + coveredCount);
				hiddenBodyId = binding.bodyId;
			}
			else
			{
				shownCovered.clear();
			}
		}

		void Free() override
		{
			delete this;
		}
	};
}

namespace Rococo::Apparel
{
	void ApplySoleLift(Components::ROID bodyId, const Components::ROID* appendageIds, int32 appendageCount, float lift, SoleLiftState& state)
	{
		auto body = API::ForIBodyComponent::Get(bodyId);
		if (!body)
		{
			state = SoleLiftState();
			return;
		}
		Matrix4x4 m = body->Model();
		float z = m.row2.w;
		float base = z;
		if (state.applied && fabsf(z - state.lastZ) < 1.0e-6f) base = z - state.lift;
		float newZ = base + lift;
		state.applied = true;
		state.lift = lift;
		state.lastZ = newZ;
		if (newZ == z) return;
		m.row2.w = newZ;
		body->SetModelMatrix(m);
		for (int32 i = 0; appendageIds && i < appendageCount; i++)
		{
			auto appendage = API::ForIBodyComponent::Get(appendageIds[i]);
			if (!appendage) continue;
			Matrix4x4 fm = appendage->Model();
			fm.row2.w += newZ - z;
			appendage->SetModelMatrix(fm);
		}
	}

	void FollowDollModel(Components::ROID dollBodyId, Components::ROID garmentId)
	{
		if (!dollBodyId || !garmentId) return;
		auto dollBody = API::ForIBodyComponent::Get(dollBodyId);
		auto garment = API::ForIBodyComponent::Get(garmentId);
		if (!dollBody || !garment) return;
		garment->SetModelMatrix(dollBody->Model());
		garment->SetScale(dollBody->Scale());
	}

	IDressedCoveredBody* CreateDressedCoveredBody(Platform& platform, cstr coveredMeshName)
	{
		return new DressedCoveredBody(platform, coveredMeshName);
	}
}
