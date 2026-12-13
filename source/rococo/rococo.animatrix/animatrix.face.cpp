// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The face of the doll in the animatrix: a sculpt of rococo.face.dll on the face sub model of the doll file, the renderer that keeps her face mesh on the GPU in step with it, and the makeovers in content/save/makeovers/.
// rococo.face.dll knows nothing of the GPU. It calls IFacialModellingRenderer, which this file implements twice: for a real renderer, through IMeshes::UpdateDynamicPositionsAndNormals, which keeps the skinned
// face mesh of the doll house in a dynamic vertex buffer, and for -null-renderer, as S-expressions in the self-test log
#include "animatrix.h"
#include <rococo.mplat.h>
#include <rococo.renderer.h>
#include <RAL/RAL.h>
#include <3D/rococo.mesh-builder.h>
#include <rococo.dolls.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.strings.h>
#include <rococo.functional.h>
#include <stdarg.h>
#include <string>
#include <vector>

using namespace Rococo;
using namespace Rococo::Strings;
using namespace Rococo::Animatrix;
using namespace Rococo::Face;
using namespace Rococo::Dolls;

namespace
{
	constexpr cstr MAKEOVER_FOLDER = "!save/makeovers/";
	constexpr int64 MAX_DOLL_SOURCE_LENGTH = 512 * 1024 * 1024;
	constexpr size_t MAX_RENDERER_LOG = 64 * 1024;

	bool EndsWithI(cstr s, cstr suffix)
	{
		size_t n = strlen(s), m = strlen(suffix);
		return n >= m && EqI(s + n - m, suffix);
	}

	// The face mesh the doll house baked: the corners of the triangles of LOD0, section by section, each a copy of the vertex of the doll file it names (MapToRenderer in mplat.dolls.dollhouse.cpp).
	// So the edited vertices are copied out to the corners, and the corners written to the dynamic vertex buffer of the mesh
	class MeshFaceRenderer final : public IFacialModellingRenderer
	{
		Platform& platform;
		ID_SYS_MESH meshId;
		std::vector<int32> cornerVertices;
		std::vector<Vec3> positions;
		std::vector<Vec3> normals;
		int64 nextId = 1;
		FaceBufferId current;

	public:
		MeshFaceRenderer(Platform& _platform, ID_SYS_MESH _meshId, const Geometry::ILod& lod0) : platform(_platform), meshId(_meshId)
		{
			for (int32 s = 0; s < lod0.GetSectionCount(); s++)
			{
				auto triangles = lod0.GetSection(s).GetTriangleArray();
				for (size_t i = 0; i < triangles.nElements; i++)
				{
					cornerVertices.push_back(triangles.data[i].A);
					cornerVertices.push_back(triangles.data[i].B);
					cornerVertices.push_back(triangles.data[i].C);
				}
			}

			uint32 meshVertices = platform.graphics.renderer.Meshes().GetBuffer(meshId).numberOfVertices;
			if (meshVertices != (uint32)cornerVertices.size())
			{
				Throw(0, "%s: the face mesh has %u vertices, but LOD0 of the face has %llu triangle corners", __ROCOCO_FUNCTION__, meshVertices, (unsigned long long) cornerVertices.size());
			}

			positions.resize(cornerVertices.size());
			normals.resize(cornerVertices.size());
		}

		FaceBufferId CreateFaceBuffer(int32 vertexCount) override
		{
			for (int32 v : cornerVertices)
			{
				if (v < 0 || v >= vertexCount) Throw(0, "%s: a corner names vertex %d of %d", __ROCOCO_FUNCTION__, v, vertexCount);
			}
			current = FaceBufferId(nextId++);
			return current;
		}

		void UpdateFaceBuffer(FaceBufferId id, const FaceVertexStream& stream) override
		{
			if (id.value != current.value || id.value == 0)
			{
				Throw(0, "%s: unknown buffer %lld", __ROCOCO_FUNCTION__, id.value);
			}

			for (size_t k = 0; k < cornerVertices.size(); k++)
			{
				int32 v = cornerVertices[k];
				positions[k] = stream.positions[v];
				normals[k] = stream.normals[v];
			}

			platform.graphics.renderer.Meshes().UpdateDynamicPositionsAndNormals(meshId, positions.data(), normals.data(), (uint32)positions.size());
		}

		void DestroyFaceBuffer(FaceBufferId id) override
		{
			if (id.value == current.value) current = FaceBufferId();
		}
	};

	// The renderer of -null-renderer: logs each call as an S-expression to the self-test log and keeps the text for the self-tests
	class NullFaceRenderer final : public IFacialModellingRenderer
	{
		std::string text;
		int64 nextId = 1;

		void Log(cstr format, ...)
		{
			char line[512];
			va_list args;
			va_start(args, format);
			SafeVFormat(line, sizeof line, format, args);
			va_end(args);

			SelfTestPrintf("  %s\n", line);

			if (text.size() > MAX_RENDERER_LOG) text.clear();
			text += line;
			text += "\n";
		}

	public:
		FaceBufferId CreateFaceBuffer(int32 vertexCount) override
		{
			FaceBufferId id(nextId++);
			Log("(face.null-renderer (create-buffer (id %lld) (vertex-count %d)))", id.value, vertexCount);
			return id;
		}

		void UpdateFaceBuffer(FaceBufferId id, const FaceVertexStream& stream) override
		{
			Log("(face.null-renderer (update-buffer (id %lld) (vertex-count %d) (first-dirty %d) (dirty-count %d)))", id.value, stream.vertexCount, stream.firstDirtyVertex, stream.dirtyVertexCount);
		}

		void DestroyFaceBuffer(FaceBufferId id) override
		{
			Log("(face.null-renderer (destroy-buffer (id %lld)))", id.value);
		}

		cstr Text() const { return text.c_str(); }
		void Clear() { text.clear(); }
	};

	class FaceStudio final : public IFaceStudio
	{
		Platform& platform;
		bool isNullRenderer;
		AutoFree<IDollLoaderSupervisor> loader;
		AutoFree<IFaceSculptSupervisor> sculpt;
		MeshFaceRenderer* meshRenderer = nullptr;
		NullFaceRenderer nullRenderer;
		HString dollPath;
		HString selected;
		std::vector<std::string> makeovers;
		WideFilePath folder;
		FaceBrush brush;

	public:
		FaceStudio(Platform& _platform, bool _isNullRenderer) : platform(_platform), isNullRenderer(_isNullRenderer)
		{
			loader = CreateDollLoader();
			platform.os.installation.ConvertPingPathToSysPath(MAKEOVER_FOLDER, folder);
			brush.radius = 0.015f;
			brush.strength = 1.0f;
			brush.isMirrored = true;
		}

		~FaceStudio()
		{
			Unbind();
		}

		void Free() override
		{
			delete this;
		}

		static const Geometry::ISubModel* FindSubModel(const IDollModel& doll, cstr name)
		{
			for (int32 i = 0; i < doll.SubModelCount(); i++)
			{
				if (Eq(doll.GetSubModel(i).Name(), name)) return &doll.GetSubModel(i);
			}
			return nullptr;
		}

		void Bind(cstr dollPingPath, cstr faceSubModel, cstr bodySubModel, cstr faceMeshName, const FaceNodeSpec* nodes, int32 nodeCount) override
		{
			Unbind();

			auto& doll = loader->LoadFromPingPath(dollPingPath, platform.os.installation, MAX_DOLL_SOURCE_LENGTH, [](const IDollModel&) {});
			auto* face = FindSubModel(doll, faceSubModel);
			if (!face) Throw(0, "%s: the doll %s has no sub model %s", __ROCOCO_FUNCTION__, dollPingPath, faceSubModel);
			auto* body = FindSubModel(doll, bodySubModel);
			if (!body) Throw(0, "%s: the doll %s has no sub model %s", __ROCOCO_FUNCTION__, dollPingPath, bodySubModel);

			AutoFree<IFaceSculptSupervisor> newSculpt = CreateFaceSculpt(*face);
			newSculpt->PinSeamWith(*body, FaceSeamSpec());

			for (int32 i = 0; i < nodeCount; i++)
			{
				(void) newSculpt->AddNode(nodes[i]);
			}

			if (isNullRenderer)
			{
				newSculpt->AttachRenderer(&nullRenderer);
			}
			else
			{
				ID_SYS_MESH meshId;
				AABB bounds;
				if (!platform.graphics.meshes.TryGetByName(faceMeshName, meshId, bounds))
				{
					Throw(0, "%s: no mesh %s", __ROCOCO_FUNCTION__, faceMeshName);
				}

				meshRenderer = new MeshFaceRenderer(platform, meshId, face->Lod(0));
				try
				{
					newSculpt->AttachRenderer(meshRenderer);
				}
				catch (...)
				{
					delete meshRenderer;
					meshRenderer = nullptr;
					throw;
				}
			}

			sculpt = newSculpt.Detach();
			dollPath = dollPingPath;

			// A doll that is rebuilt keeps the face she had
			if (selected.length() > 0)
			{
				HString keep = selected;
				try
				{
					SelectMakeover(keep.c_str());
				}
				catch (IException& ex)
				{
					selected = "";
					SelfTestPrintf("  face: the makeover %s was not put back: %s\n", keep.c_str(), ex.Message());
				}
			}
		}

		void Unbind() override
		{
			sculpt = nullptr; // Free detaches the renderer, destroying its buffer
			delete meshRenderer;
			meshRenderer = nullptr;
		}

		bool IsBound() const override
		{
			return static_cast<bool>(sculpt);
		}

		IFaceSculpt* Sculpt() override
		{
			return sculpt;
		}

		const IFaceSculpt* Sculpt() const override
		{
			return sculpt;
		}

		void Flush() override
		{
			if (sculpt) sculpt->Flush();
		}

		int32 ScanMakeovers() override
		{
			makeovers.clear();
			struct : IEventCallback<cstr>
			{
				std::vector<std::string>* names = nullptr;
				void OnEvent(cstr& name) override { names->push_back(name); }
			} onName;
			onName.names = &makeovers;
			ForEachMakeover(folder, onName);
			return (int32)makeovers.size();
		}

		int32 MakeoverCount() const override
		{
			return (int32)makeovers.size();
		}

		cstr MakeoverName(int32 index) const override
		{
			return index >= 0 && index < (int32)makeovers.size() ? makeovers[index].c_str() : "";
		}

		cstr SelectedMakeover() const override
		{
			return selected.c_str();
		}

		void ToSysPath(cstr fileName, WideFilePath& path) const
		{
			if (fileName == nullptr || *fileName == 0 || strchr(fileName, '/') || strchr(fileName, '\\') || strchr(fileName, ':') || !EndsWithI(fileName, GetMakeoverExtension()) || strlen(fileName) <= strlen(GetMakeoverExtension()))
			{
				Throw(0, "%s: '%s' is not the name of a makeover file, such as Elf%s", __ROCOCO_FUNCTION__, fileName ? fileName : "", GetMakeoverExtension());
			}
			Format(path, L"%ls%hs", folder.buf, fileName);
		}

		void SelectMakeover(cstr fileName) override
		{
			if (fileName == nullptr || *fileName == 0)
			{
				if (sculpt && sculpt->EditedVertexCount() > 0) sculpt->Reset();
				selected = "";
				return;
			}

			WideFilePath path;
			ToSysPath(fileName, path);
			if (sculpt) sculpt->LoadMakeover(path);
			selected = fileName;
		}

		void CycleMakeover(int32 delta) override
		{
			ScanMakeovers();
			int32 n = (int32)makeovers.size() + 1;
			int32 index = 0;
			for (int32 i = 0; i < (int32)makeovers.size(); i++)
			{
				if (EqI(makeovers[i].c_str(), selected.c_str())) index = i + 1;
			}
			int32 next = ((index + delta) % n + n) % n;
			SelectMakeover(next == 0 ? "" : makeovers[next - 1].c_str());
		}

		void SaveMakeover(cstr fileName) override
		{
			if (!sculpt) Throw(0, "%s: there is no face to save", __ROCOCO_FUNCTION__);
			WideFilePath path;
			ToSysPath(fileName, path);
			sculpt->SaveMakeover(path, dollPath.c_str());
			selected = fileName;
			ScanMakeovers();
		}

		cstr SaveNewMakeover() override
		{
			for (int32 n = 1; n < 1000; n++)
			{
				char name[32];
				SafeFormat(name, "face-%03d%s", n, GetMakeoverExtension());
				WideFilePath path;
				ToSysPath(name, path);
				if (!IO::IsFileExistant(path))
				{
					SaveMakeover(name);
					return selected.c_str();
				}
			}
			Throw(0, "%s: face-001 to face-999 are all taken", __ROCOCO_FUNCTION__);
		}

		bool DeleteMakeover(cstr fileName) override
		{
			WideFilePath path;
			ToSysPath(fileName, path);
			bool isDeleted = IO::TryDeleteFile(path);
			if (EqI(selected.c_str(), fileName)) selected = "";
			ScanMakeovers();
			return isDeleted;
		}

		crwstr MakeoverFolder() const override
		{
			return folder;
		}

		FaceBrush& Brush() override
		{
			return brush;
		}

		cstr RendererLog() const override
		{
			return nullRenderer.Text();
		}

		void ClearRendererLog() override
		{
			nullRenderer.Clear();
		}
	};
}

namespace Rococo::Animatrix
{
	IFaceStudio* CreateFaceStudio(Platform& platform, bool isNullRenderer)
	{
		return new FaceStudio(platform, isNullRenderer);
	}
}
