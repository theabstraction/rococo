#include <rococo.mplat.h>
#include <rococo.io.h>
#include <rococo.strings.h>
#include <rococo.dolls.h>
#include <rococo.renderer.h>
#include <3D/rococo.mesh-builder.h>
#include "rococo.mplat.dolls.h"
#include <vector>

using namespace Rococo::Graphics;
using namespace Rococo::Strings;

namespace Rococo::Dolls
{
	namespace Impl
	{
		// Mesh naming. The renderer meshes created for a doll are named <doll name>.<sub model name>.LOD<n>
		// For example, the doll loaded from !models/MarySue.doll.s has the mesh !models/MarySue.doll.s.Body.LOD0 for its body, and !models/MarySue.doll.s.Face.LOD0 for its face
		// The names can be used with IBody.SetMeshByName. Scripts can obtain the name through IDollHouse.AppendDollMeshName
		// Only LOD0 is mapped for now.
		void FormatDollMeshName(char (&meshName)[MAX_FQ_NAME_LEN + 1], cstr dollName, cstr subModelName, int32 lod)
		{
			// SecureFormat throws if the name does not fit in the mesh builder's name buffer
			SecureFormat(meshName, "%s.%s.LOD%d", dollName, subModelName, lod);
		}

		// The doll format does not (yet) carry textures, only a material index per section.
		// Until it does, each material index is given a flat colour.
		// ObjectVertex colour alpha is the blend factor between vertex colour and material texture, so zero gives flat colour.
		const RGBAb sectionColours[] =
		{
			RGBAb(222, 184, 160, 0), // 0 skin
			RGBAb(70,   45,  35, 0), // 1 dark brown
			RGBAb(235, 235, 235, 0), // 2 white
			RGBAb(60,  100, 160, 0), // 3 blue
			RGBAb(150,  60,  60, 0), // 4 red
			RGBAb(80,  140,  80, 0), // 5 green
			RGBAb(180, 150,  60, 0), // 6 ochre
			RGBAb(120,  80, 160, 0), // 7 purple
			RGBAb(60,   60,  60, 0), // 8 grey
		};

		MaterialVertexData GetPlaceholderMaterial(int32 dollMaterialIndex)
		{
			constexpr size_t nColours = sizeof(sectionColours) / sizeof(RGBAb);

			MaterialVertexData material;
			material.colour = sectionColours[((size_t)dollMaterialIndex) % nColours];
			material.gloss = 0.1f;
			return material;
		}

		// The doll's UVs are used as they are. Direct3D and Unreal both put the texture origin at the top left, so no flip is expected.
		// If the doll exporter flips V (some DCC exporters do) then set this to true.
		constexpr bool flipV = false;

		struct DollHouseImpl : IDollHouseSupervisor, IDollHouse
		{
			IRenderer& renderer;
			IMeshBuilder& meshes;
			IDollLoader& dollLoader;
			AutoFree<IExpandingBuffer> dollBuffer;

			DollHouseImpl(IRenderer& _renderer, IMeshBuilder& _meshes, IDollLoader& _dollLoader) : renderer(_renderer), meshes(_meshes), dollLoader(_dollLoader)
			{
				dollBuffer = CreateExpandingBuffer(32_megabytes);
			}

			void Free() override
			{
				delete this;
			}

			IDollHouse& Interop() override
			{
				return *this;
			}

			// Builds a static, bind pose mesh from the LOD
			// The doll's UE style cm, left handed coordinates are converted to Rococo metres and right handed coordinates, see rococo.dolls.ue.h
			// There is a single mesh for the whole LOD. Sections only differ by their material, which is a placeholder flat colour
			void BakeBindPoseMesh(cstr meshName, const Geometry::ILod& lod)
			{
				auto vertices = lod.GetVertexArray();

				std::vector<ObjectVertex> converted;
				converted.resize(vertices.nElements);

				for (size_t i = 0; i < vertices.nElements; i++)
				{
					const Geometry::Vertex& src = vertices.data[i];
					ObjectVertex& dest = converted[i];
					dest.position = src.position;
					dest.normal = src.normal;
					dest.uv = src.uv;

					if constexpr (flipV)
					{
						dest.uv.y = 1.0f - src.uv.y;
					}
					dest.material = GetPlaceholderMaterial(0);
				}

				meshes.Begin(to_fstring(meshName));

				for (int32 sectionIndex = 0; sectionIndex < lod.GetSectionCount(); sectionIndex++)
				{
					const Geometry::ISection& section = lod.GetSection(sectionIndex);
					MaterialVertexData material = GetPlaceholderMaterial(section.MaterialIndex());

					auto triangles = section.GetTriangleArray();
					for (size_t i = 0; i < triangles.nElements; i++)
					{
						// The loader guarantees triangle indices are within the vertex array
						Geometry::Triangle t = triangles.data[i];

						ObjectVertex a = converted[t.A];
						ObjectVertex b = converted[t.B];
						ObjectVertex c = converted[t.C];
						a.material = b.material = c.material = material;

						meshes.AddTriangle(a, b, c);
					}
				}

				// The mesh is static and we do not need the vertices again on the CPU
				meshes.End(false, false);
			}

			// Creates the rendering meshes associated with the model on the GPU
			// This is called as the doll is loaded, and an exception thrown here discards the doll, so we also discard the meshes
			void MapToRenderer(const IDollModel& model)
			{
				std::vector<HString> createdMeshes;

				try
				{
					for (int32 subModelIndex = 0; subModelIndex < model.SubModelCount(); subModelIndex++)
					{
						const Geometry::ISubModel& subModel = model.GetSubModel(subModelIndex);

						char meshName[MAX_FQ_NAME_LEN + 1];
						FormatDollMeshName(meshName, model.Name(), subModel.Name(), 0);

						// Record the name first, as MeshBuilder::Delete ignores meshes that do not exist
						createdMeshes.push_back(meshName);

						BakeBindPoseMesh(meshName, subModel.Lod(0));
					}
				}
				catch (...)
				{
					// If the failure was part way through a mesh, then the mesh builder is left expecting an End()
					meshes.Clear();

					for (const HString& meshName : createdMeshes)
					{
						meshes.Delete(to_fstring(meshName));
					}

					throw;
				}
			}

			void AppendDollMeshName(IStringPopulator& populator, IdDollModel id, const fstring& subModelName, int32 lod) override
			{
				if (!id)
				{
					Throw(0, "IDollHouse.AppendDollMeshName: Invalid doll id = 0");
				}

				if (lod != 0)
				{
					Throw(0, "IDollHouse.AppendDollMeshName: Only LOD 0 is available as a renderer mesh. Requested LOD %d", lod);
				}

				auto* model = dollLoader.Find(id);
				if (!model)
				{
					Throw(0, "IDollHouse.AppendDollMeshName: No doll with id %lld", (int64) id.value);
				}

				for (int32 i = 0; i < model->SubModelCount(); i++)
				{
					const Geometry::ISubModel& subModel = model->GetSubModel(i);
					if (Eq(subModel.Name(), subModelName))
					{
						char meshName[MAX_FQ_NAME_LEN + 1];
						FormatDollMeshName(meshName, model->Name(), subModel.Name(), lod);
						populator.Populate(meshName);
						return;
					}
				}

				Throw(0, "IDollHouse.AppendDollMeshName: Doll %s has no sub model named '%s'", model->Name(), (cstr) subModelName);
			}

			void AppendDollModelName(IStringPopulator& populator, IdDollModel id) override
			{
				if (!id)
				{
					Throw(0, "IDollHouse.AppendDollModelName: Invalid doll id = 0");
				}

				auto* model = dollLoader.Find(id);
				populator.Populate(model->Name());
			}

			IdDollModel LoadDoll(const fstring& pingPath) override
			{
				U8FilePath sysPath;
				renderer.Installation().ConvertPingPathToSysPath(pingPath, OUT sysPath);

				U8FilePath canPath; // The cannonical path
				renderer.Installation().ConvertSysPathToPingPath(sysPath, OUT canPath);

				auto* existingDoll = dollLoader.Find(canPath);
				if (!existingDoll)
				{
					renderer.Installation().LoadResource(canPath, *dollBuffer, 256_megabytes);

					fstring s_expression = { (cstr)dollBuffer->GetData(), (int32)dollBuffer->Length() };

					auto& doll = dollLoader.LoadFromSExprString(s_expression, canPath,
						[this](const IDollModel& model)
						{
							MapToRenderer(model);
						}
					);

					return doll.Id();
				}
				else
				{
					return existingDoll->Id();
				}
			}
		};
	}

	IDollHouseSupervisor* CreateDollHouse(IRenderer& renderer, IMeshBuilder& meshes, IDollLoader& dollLoader)
	{
		return new Impl::DollHouseImpl(renderer, meshes, dollLoader);
	}
}