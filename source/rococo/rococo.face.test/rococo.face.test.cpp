// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
// The tests of rococo.face.dll, through its public interface only: a small synthetic doll whose face is a square sheet, then MarySue's own face if the content has her.
#include <rococo.face.h>
#include <rococo.dolls.h>
#include <rococo.io.h>
#include <rococo.os.h>
#include <rococo.strings.h>
#include <rococo.maths.h>
#include <rococo.time.h>
#include <rococo.functional.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <vector>

using namespace Rococo;
using namespace Rococo::Dolls;
using namespace Rococo::Face;
using namespace Rococo::Strings;

namespace
{
	void Validate(cstr functionName, int line, bool condition, cstr lineText)
	{
		if (!condition)
		{
			Throw(0, "Error: %s line %d. %s: Condition false", functionName, line, lineText);
		}
	}

#define VALIDATE(x) Validate(__FUNCTION__, __LINE__, x, #x)

	bool Same(cr_vec3 a, cr_vec3 b)
	{
		return a.x == b.x && a.y == b.y && a.z == b.z;
	}

	bool Near(cr_vec3 a, cr_vec3 b, float tolerance)
	{
		return Length(a - b) <= tolerance;
	}

	// The synthetic doll: a face that is a square sheet facing +x, 0.1 m on a side, 11 by 11 vertices, from z = 1.5 to 1.6, with a coarser LOD1 of 6 by 6,
	// and a body that is a strip below it whose top row is the bottom row of the face, so they meet at a seam of 11 vertices
	constexpr int32 GRID = 11;
	constexpr float FACE_X = 0.1f;
	constexpr float HALF_WIDTH = 0.05f;
	constexpr float FACE_BOTTOM = 1.5f;
	constexpr float FACE_TOP = 1.6f;

	void AppendBones(StringBuilder& sb)
	{
		sb << "  (Bones 1 (Bone 0 root child-of -1 (Transform (Scale 1 1 1) (Rotn 0 0 0 1) (Tran 0 0 0))))\n";
	}

	void AppendGridLod(StringBuilder& sb, int32 lodIndex, int32 columns, int32 rows, float bottom, float top)
	{
		sb.AppendFormat("   (LOD %d (Vertices %d\n", lodIndex, columns * rows);
		for (int32 r = 0; r < rows; r++)
		{
			for (int32 c = 0; c < columns; c++)
			{
				float y = -HALF_WIDTH + 2.0f * HALF_WIDTH * c / (columns - 1);
				float z = bottom + (top - bottom) * r / (rows - 1);
				// In pieces, as AppendFormat has a short buffer
				sb.AppendFormat("     (Vertex %d (Pos %.6f %.6f %.6f)", r * columns + c, FACE_X, y, z);
				sb << " (Tan 0 1 0) (BiT 0 0 1) (Nor 1 0 0) (RGBA 255 255 255 255)";
				sb.AppendFormat(" (UV %.4f %.4f) (Influences (0 100000)))\n", c / (float)(columns - 1), r / (float)(rows - 1));
			}
		}
		int32 nTriangles = 2 * (columns - 1) * (rows - 1);
		sb.AppendFormat("    ) (Sections 1 (Section 0 material 0 (Triangles %d\n", nTriangles);
		for (int32 r = 0; r < rows - 1; r++)
		{
			for (int32 c = 0; c < columns - 1; c++)
			{
				int32 a = r * columns + c, b = a + 1, d = a + columns, e = d + 1;
				sb.AppendFormat("      (%d %d %d) (%d %d %d)\n", a, b, e, a, e, d);
			}
		}
		sb << "    ))))\n";
	}

	const IDollModel& LoadSyntheticDoll(IDollLoader& loader)
	{
		AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(65536);
		auto& sb = dsb->Builder();
		sb << "(Sexy.Doll (Version 1.0.0.0) (Units metres) (Space local)\n";
		sb << " (Body\n";
		AppendBones(sb);
		sb << "  (LODs 1\n";
		AppendGridLod(sb, 0, GRID, 3, FACE_BOTTOM - 0.02f, FACE_BOTTOM);
		sb << "  ))\n";
		sb << " (Face\n";
		AppendBones(sb);
		sb << "  (LODs 2\n";
		AppendGridLod(sb, 0, GRID, GRID, FACE_BOTTOM, FACE_TOP);
		AppendGridLod(sb, 1, 6, 6, FACE_BOTTOM, FACE_TOP);
		sb << "  ))\n";
		sb << ")\n";
		fstring text = *sb;
		return loader.LoadFromSExprString(text, "synthetic.doll.s", [](const IDollModel&) {});
	}

	const Geometry::ISubModel& SubModel(const IDollModel& doll, cstr name)
	{
		for (int32 i = 0; i < doll.SubModelCount(); i++)
		{
			if (Eq(doll.GetSubModel(i).Name(), name)) return doll.GetSubModel(i);
		}
		Throw(0, "No sub model %s", name);
	}

	FaceVertexIndex GridVertex(int32 column, int32 row)
	{
		return FaceVertexIndex(row * GRID + column);
	}

	// A renderer that records what the DLL asks of it, as a host's GPU buffer would see it
	struct RecordingRenderer : IFacialModellingRenderer
	{
		int32 creates = 0, updates = 0, destroys = 0;
		int32 lastVertexCount = 0, lastFirstDirty = -1, lastDirtyCount = -1;
		FaceBufferId lastDestroyed;
		std::vector<Vec3> gpuPositions;

		FaceBufferId CreateFaceBuffer(int32 vertexCount) override
		{
			creates++;
			gpuPositions.assign(vertexCount, Vec3{ 0,0,0 });
			return FaceBufferId(1000 + creates);
		}

		void UpdateFaceBuffer(FaceBufferId id, const FaceVertexStream& stream) override
		{
			VALIDATE(id.value == 1000 + creates);
			updates++;
			lastVertexCount = stream.vertexCount;
			lastFirstDirty = stream.firstDirtyVertex;
			lastDirtyCount = stream.dirtyVertexCount;
			for (int32 i = 0; i < stream.vertexCount; i++)
			{
				gpuPositions[i] = stream.positions[i];
			}
		}

		void DestroyFaceBuffer(FaceBufferId id) override
		{
			destroys++;
			lastDestroyed = id;
		}
	};

	// A node on the one bone of the synthetic face, which moves every vertex, along +x
	FaceNodeIndex AddSheetNode(IFaceSculpt& face)
	{
		FaceNodeSpec spec;
		spec.name = "Sheet";
		spec.boneName = "root";
		spec.axis = Vec3{ 1, 0, 0 };
		spec.minOffset = -0.01f;
		spec.maxOffset = 0.01f;
		return face.AddNode(spec);
	}

	// The sheet node with a secondary axis, +z, of range -4 mm to 4 mm
	FaceNodeIndex AddTwoAxisSheetNode(IFaceSculpt& face)
	{
		FaceNodeSpec spec;
		spec.name = "Sheet";
		spec.boneName = "root";
		spec.axis = Vec3{ 1, 0, 0 };
		spec.minOffset = -0.01f;
		spec.maxOffset = 0.01f;
		spec.secondaryAxis = Vec3{ 0, 0, 1 };
		spec.minSecondaryOffset = -0.004f;
		spec.maxSecondaryOffset = 0.004f;
		return face.AddNode(spec);
	}

	void TestCreate(const IDollModel& doll)
	{
		AutoFree<IFaceSculptSupervisor> face = CreateFaceSculpt(SubModel(doll, "Face"));
		VALIDATE(Eq(face->SubModelName(), "Face"));
		VALIDATE(face->LodCount() == 2);
		VALIDATE(face->VertexCount(FaceLod(0)) == GRID * GRID);
		VALIDATE(face->VertexCount(FaceLod(1)) == 36);
		VALIDATE(face->VertexCount(FaceLod(2)) == 0);
		VALIDATE(face->TriangleCount() == 2 * (GRID - 1) * (GRID - 1));
		VALIDATE(face->SectionCount() == 1);
		VALIDATE(face->Positions(FaceLod(5)) == nullptr);
		VALIDATE(face->EditedVertexCount() == 0);
		VALIDATE(face->UndoDepth() == 0);

		Vec3 lo, hi;
		face->GetBindBounds(lo, hi);
		VALIDATE(Near(lo, Vec3{ FACE_X, -HALF_WIDTH, FACE_BOTTOM }, 1.0e-5f));
		VALIDATE(Near(hi, Vec3{ FACE_X, HALF_WIDTH, FACE_TOP }, 1.0e-5f));
		printf("%s: ok\n", __FUNCTION__);
	}



	void TestPick(const IDollModel& doll)
	{
		AutoFree<IFaceSculptSupervisor> face = CreateFaceSculpt(SubModel(doll, "Face"));
		FacePick pick;
		VALIDATE(face->TryPick(Vec3{ 1.0f, 0.001f, 1.551f }, Vec3{ -1.0f, 0, 0 }, pick));
		VALIDATE(Near(pick.point, Vec3{ FACE_X, 0.001f, 1.551f }, 1.0e-5f));
		VALIDATE(Near(pick.normal, Vec3{ 1, 0, 0 }, 1.0e-4f));
		VALIDATE(pick.nearestVertex == GridVertex(5, 5));
		VALIDATE(fabsf(pick.distance - 0.9f) < 1.0e-4f);

		// From behind it is a back face, and beside it, a miss
		VALIDATE(!face->TryPick(Vec3{ -1.0f, 0, 1.55f }, Vec3{ 1.0f, 0, 0 }, pick));
		VALIDATE(!face->TryPick(Vec3{ 1.0f, 0.2f, 1.55f }, Vec3{ -1.0f, 0, 0 }, pick));

		// A section that is not pickable, such as hidden eyelashes, is not hit
		face->SetSectionPickable(FaceSection(0), false);
		VALIDATE(!face->TryPick(Vec3{ 1.0f, 0, 1.55f }, Vec3{ -1.0f, 0, 0 }, pick));
		face->SetSectionPickable(FaceSection(0), true);

		// The pick follows the node: the sheet node moves every vertex 5 mm out along +x
		FaceNodeIndex sheet = AddSheetNode(*face);
		VALIDATE(face->SetNodeOffset(sheet, 0.005f) == 0.005f);
		// Just off the centre vertex, so the ray is inside a triangle rather than on its edges
		VALIDATE(face->TryPick(Vec3{ 1.0f, 0.0005f, 1.5505f }, Vec3{ -1.0f, 0, 0 }, pick));
		VALIDATE(fabsf(pick.point.x - (FACE_X + 0.005f)) < 1.0e-5f);
		VALIDATE(pick.nearestVertex == GridVertex(5, 5));
		printf("%s: ok\n", __FUNCTION__);
	}

	// The facing of a node: derived from the bind normals of the vertices its bone drives, or given by the spec
	void TestNodeFacing(const IDollModel& doll)
	{
		AutoFree<IFaceSculptSupervisor> face = CreateFaceSculpt(SubModel(doll, "Face"));
		FaceNodeIndex sheet = AddSheetNode(*face);
		FaceNode node;
		VALIDATE(face->TryGetNode(sheet, node));
		VALIDATE(Near(node.facing, Vec3{ 1, 0, 0 }, 1.0e-5f)); // The sheet faces +x

		FaceNodeSpec spec;
		spec.name = "Given";
		spec.boneName = "root";
		spec.facing = Vec3{ 0, 0, 3 };
		FaceNodeIndex given = face->AddNode(spec);
		VALIDATE(face->TryGetNode(given, node) && Near(node.facing, Vec3{ 0, 0, 1 }, 1.0e-5f));

		spec.name = "Bad";
		spec.facing = Vec3{ NAN, 0, 0 };
		bool threw = false;
		try { (void) face->AddNode(spec); }
		catch (IException&) { threw = true; }
		VALIDATE(threw && face->NodeCount() == 2);
		printf("%s: ok\n", __FUNCTION__);
	}

	// A node that moves the whole sheet by the same amount leaves its normals as the doll file has them
	void TestNormals(const IDollModel& doll)
	{
		AutoFree<IFaceSculptSupervisor> face = CreateFaceSculpt(SubModel(doll, "Face"));
		FaceNodeIndex sheet = AddSheetNode(*face);
		VALIDATE(face->SetNodeOffset(sheet, 0.004f) == 0.004f);

		const Vec3* n = face->Normals(FaceLod(0));
		const Vec3* bindN = face->BindNormals(FaceLod(0));
		int32 count = GRID * GRID;
		for (int32 i : { 0, count / 2, count - 1 })
		{
			VALIDATE(Same(n[i], bindN[i]));
			VALIDATE(fabsf(face->Positions(FaceLod(0))[i].x - (FACE_X + 0.004f)) < 1.0e-6f);
		}
		VALIDATE(face->EditedVertexCount() == count);
		printf("%s: ok\n", __FUNCTION__);
	}

	void TestUndoAndReset(const IDollModel& doll)
	{
		AutoFree<IFaceSculptSupervisor> face = CreateFaceSculpt(SubModel(doll, "Face"));
		FaceNodeIndex sheet = AddSheetNode(*face);
		VALIDATE(!face->Undo());

		face->BeginStroke();
		VALIDATE(face->SetNodeOffset(sheet, 0.002f) == 0.002f);
		VALIDATE(face->SetNodeOffset(sheet, 0.004f) == 0.004f);
		face->EndStroke();
		VALIDATE(face->UndoDepth() == 1); // One stroke, one undo

		std::vector<Vec3> afterStroke(face->Positions(FaceLod(0)), face->Positions(FaceLod(0)) + GRID * GRID);
		VALIDATE(fabsf(afterStroke[GridVertex(5, 5).value].x - (FACE_X + 0.004f)) < 1.0e-5f);

		face->Reset();
		VALIDATE(face->EditedVertexCount() == 0);
		VALIDATE(face->UndoDepth() == 2);

		FaceNode node;
		VALIDATE(face->Undo()); // Back to the stroke
		for (int32 i : { 0, GRID * GRID / 2, GRID * GRID - 1 }) VALIDATE(Same(face->Positions(FaceLod(0))[i], afterStroke[i]));
		VALIDATE(face->TryGetNode(sheet, node) && node.offset == 0.004f);

		VALIDATE(face->Undo()); // Back to the doll file
		VALIDATE(face->EditedVertexCount() == 0 && face->TryGetNode(sheet, node) && node.offset == 0);
		VALIDATE(!face->Undo());

		// The undo stack is bounded
		for (int32 i = 1; i <= 40; i++) (void) face->SetNodeOffset(sheet, 0.0001f * i);
		VALIDATE(face->UndoDepth() == 32);
		printf("%s: ok\n", __FUNCTION__);
	}

	void TestNodesAndLods(const IDollModel& doll)
	{
		AutoFree<IFaceSculptSupervisor> face = CreateFaceSculpt(SubModel(doll, "Face"));

		// The sheet node pushes the whole face out by 5 mm
		FaceNodeIndex sheet = AddSheetNode(*face);
		VALIDATE(face->SetNodeOffset(sheet, 0.005f) == 0.005f);

		// LOD1 follows: its corner (5, 5) is at the corner (10, 10) of LOD0, which moved 5 mm
		const Vec3* p1 = face->Positions(FaceLod(1));
		const Vec3* b1 = face->BindPositions(FaceLod(1));
		VALIDATE(Near(p1[35] - b1[35], Vec3{ 0.005f, 0, 0 }, 1.0e-6f));
		// and its bottom row moves with it
		VALIDATE(Near(p1[2] - b1[2], Vec3{ 0.005f, 0, 0 }, 1.0e-6f));

		// A single axis node has no secondary axis: it stays at 0
		FaceNode node;
		VALIDATE(face->SetNodeSecondaryOffset(sheet, 0.003f) == 0 && face->TryGetNode(sheet, node) && !node.hasSecondaryAxis && node.secondaryOffset == 0);

		// A two axis node moves along its secondary axis too, clamped to its own range, and the moves add
		AutoFree<IFaceSculptSupervisor> two = CreateFaceSculpt(SubModel(doll, "Face"));
		FaceNodeIndex sheet2 = AddTwoAxisSheetNode(*two);
		VALIDATE(two->SetNodeOffset(sheet2, 0.002f) == 0.002f);
		VALIDATE(two->SetNodeSecondaryOffset(sheet2, 0.003f) == 0.003f);
		VALIDATE(two->SetNodeSecondaryOffset(sheet2, 0.02f) == 0.004f);
		VALIDATE(two->TryGetNode(sheet2, node) && node.hasSecondaryAxis && node.offset == 0.002f && node.secondaryOffset == 0.004f && Near(node.secondaryAxis, Vec3{ 0, 0, 1 }, 1.0e-6f));
		const Vec3* p0 = two->Positions(FaceLod(0));
		const Vec3* b0 = two->BindPositions(FaceLod(0));
		for (int32 i : { 0, GRID * GRID / 2, GRID * GRID - 1 }) VALIDATE(Near(p0[i] - b0[i], Vec3{ 0.002f, 0, 0.004f }, 1.0e-6f));
		VALIDATE(two->UndoDepth() == 3 && two->Undo() && two->TryGetNode(sheet2, node) && node.secondaryOffset == 0.003f && node.offset == 0.002f);

		// A secondary axis parallel to the axis is refused
		FaceNodeSpec parallel;
		parallel.name = "Parallel";
		parallel.boneName = "root";
		parallel.axis = Vec3{ 1, 0, 0 };
		parallel.secondaryAxis = Vec3{ -2, 0, 0 };
		parallel.minSecondaryOffset = -0.001f;
		parallel.maxSecondaryOffset = 0.001f;
		bool threw = false;
		try { (void) two->AddNode(parallel); }
		catch (IException&) { threw = true; }
		VALIDATE(threw && two->NodeCount() == 1);
		printf("%s: ok\n", __FUNCTION__);
	}

	void TestRenderer(const IDollModel& doll)
	{
		RecordingRenderer gpu;
		{
			AutoFree<IFaceSculptSupervisor> face = CreateFaceSculpt(SubModel(doll, "Face"));
			VALIDATE(!face->IsDirty()); // No renderer, nothing to write
			face->AttachRenderer(&gpu);
			VALIDATE(gpu.creates == 1);
			VALIDATE(face->BufferId().value == 1001);
			VALIDATE(face->IsDirty());
			VALIDATE(face->Flush());
			VALIDATE(gpu.updates == 1 && gpu.lastVertexCount == GRID * GRID && gpu.lastFirstDirty == 0 && gpu.lastDirtyCount == GRID * GRID);
			VALIDATE(!face->Flush());

			FaceNodeIndex sheet = AddSheetNode(*face);
			VALIDATE(face->SetNodeOffset(sheet, 0.003f) == 0.003f);
			VALIDATE(face->IsDirty());
			VALIDATE(face->Flush());
			VALIDATE(gpu.updates == 2);
			VALIDATE(gpu.lastDirtyCount > 0 && gpu.lastFirstDirty + gpu.lastDirtyCount <= GRID * GRID);
			for (int32 i : { 0, GRID * GRID / 2, GRID * GRID - 1 }) VALIDATE(Same(gpu.gpuPositions[i], face->Positions(FaceLod(0))[i]));
		}
		VALIDATE(gpu.destroys == 1 && gpu.lastDestroyed.value == 1001);
		printf("%s: ok\n", __FUNCTION__);
	}

	// A makeover holds the node offsets by name, and nothing else, and loads them back exactly
	void TestMakeovers(const IDollModel& doll)
	{
		AutoFree<IFaceSculptSupervisor> face = CreateFaceSculpt(SubModel(doll, "Face"));
		FaceNodeIndex sheet = AddSheetNode(*face);
		VALIDATE(face->SetNodeOffset(sheet, 0.0025f) == 0.0025f);
		std::vector<Vec3> moved(face->Positions(FaceLod(0)), face->Positions(FaceLod(0)) + GRID * GRID);

		AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(4096);
		face->WriteMakeover(dsb->Builder(), "!models/synthetic.doll.s");
		fstring text = *dsb->Builder();
		VALIDATE(strstr(text.buffer, "(Sexy.FaceMakeover") == text.buffer);
		VALIDATE(strstr(text.buffer, "(SubModel Face)") != nullptr);
		VALIDATE(strstr(text.buffer, "(N Sheet 0.0025") != nullptr);
		VALIDATE(strstr(text.buffer, "(Edits") == nullptr && strstr(text.buffer, "(LOD") == nullptr);

		AutoFree<IFaceSculptSupervisor> copy = CreateFaceSculpt(SubModel(doll, "Face"));
		AddSheetNode(*copy);
		copy->LoadMakeoverFromString(text.buffer, (size_t) text.length, "round-trip");
		FaceNode node;
		VALIDATE(copy->TryGetNode(sheet, node) && node.offset == 0.0025f);
		for (int32 i : { 0, GRID * GRID / 2, GRID * GRID - 1 }) VALIDATE(Same(copy->Positions(FaceLod(0))[i], moved[i]));
		VALIDATE(copy->UndoDepth() == 1); // A load can be undone
		VALIDATE(copy->Undo());
		VALIDATE(copy->TryGetNode(sheet, node) && node.offset == 0);

		// Both offsets of a two axis node go round, and a makeover from before secondary axes, one offset per node, loads it as the primary with the secondary at 0
		{
			AutoFree<IFaceSculptSupervisor> two = CreateFaceSculpt(SubModel(doll, "Face"));
			FaceNodeIndex sheet2 = AddTwoAxisSheetNode(*two);
			VALIDATE(two->SetNodeOffset(sheet2, 0.0025f) == 0.0025f && two->SetNodeSecondaryOffset(sheet2, -0.0015f) == -0.0015f);
			AutoFree<IDynamicStringBuilder> dsb2 = CreateDynamicStringBuilder(4096);
			two->WriteMakeover(dsb2->Builder(), "!models/synthetic.doll.s");
			fstring text2 = *dsb2->Builder();
			VALIDATE(strstr(text2.buffer, "(N Sheet 0.0025") != nullptr);

			AutoFree<IFaceSculptSupervisor> back = CreateFaceSculpt(SubModel(doll, "Face"));
			FaceNodeIndex sheetBack = AddTwoAxisSheetNode(*back);
			back->LoadMakeoverFromString(text2.buffer, (size_t) text2.length, "two-axis");
			VALIDATE(back->TryGetNode(sheetBack, node) && node.offset == 0.0025f && node.secondaryOffset == -0.0015f);

			cstr old = "(Sexy.FaceMakeover (Version 1.0.0.0) (Units metres) (Source \"x\") (SubModel Face) (Nodes 1 (N Sheet 0.001)))";
			back->LoadMakeoverFromString(old, strlen(old), "one-value");
			VALIDATE(back->TryGetNode(sheetBack, node) && node.offset == 0.001f && node.secondaryOffset == 0);

			cstr clampedText = "(Sexy.FaceMakeover (Version 1.0.0.0) (Units metres) (Source \"x\") (SubModel Face) (Nodes 1 (N Sheet 0.001 0.5)))";
			back->LoadMakeoverFromString(clampedText, strlen(clampedText), "clamped");
			VALIDATE(back->TryGetNode(sheetBack, node) && node.secondaryOffset == 0.004f);
		}

		// A makeover of another face, or without its nodes, is refused and the face is left as it was
		cstr bad1 = "(Sexy.FaceMakeover (Version 1.0.0.0) (Units metres) (Source \"x\") (SubModel Head) (Nodes 1 (N Sheet 0.001)))";
		cstr bad2 = "(Sexy.FaceMakeover (Version 1.0.0.0) (Units metres) (Source \"x\") (SubModel Face))";
		cstr bad3 = "(Sexy.Doll (Version 1.0.0.0))";
		for (cstr bad : { bad1, bad2, bad3 })
		{
			bool threw = false;
			try { copy->LoadMakeoverFromString(bad, strlen(bad), "bad"); }
			catch (IException&) { threw = true; }
			VALIDATE(threw);
			VALIDATE(copy->TryGetNode(sheet, node) && node.offset == 0);
		}

		// To a file and back, and listed among the makeovers of its folder. The test file is deleted after
		AutoFree<IO::IOSSupervisor> ios = IO::GetIOS();
		AutoFree<IO::IInstallationSupervisor> installation = IO::CreateInstallation(L"content.indicator.txt", *ios);
		WideFilePath folder;
		installation->ConvertPingPathToSysPath("!save/makeovers/", folder);
		WideFilePath file;
		Format(file, L"%lsface.test.round-trip%hs", folder.buf, GetMakeoverExtension());
		face->SaveMakeover(file, "!models/synthetic.doll.s");

		struct : IEventCallback<cstr>
		{
			int32 found = 0;
			void OnEvent(cstr& name) override
			{
				if (Eq(name, "face.test.round-trip.doll.s")) found++;
			}
		} onName;
		VALIDATE(ForEachMakeover(folder, onName) >= 1);
		VALIDATE(onName.found == 1);

		AutoFree<IFaceSculptSupervisor> loaded = CreateFaceSculpt(SubModel(doll, "Face"));
		AddSheetNode(*loaded);
		loaded->LoadMakeover(file);
		VALIDATE(loaded->TryGetNode(sheet, node) && node.offset == 0.0025f);
		VALIDATE(IO::TryDeleteFile(file));

		WideFilePath missing;
		Format(missing, L"%lsno-such-folder\\", folder.buf);
		struct : IEventCallback<cstr> { void OnEvent(cstr&) override {} } none;
		VALIDATE(ForEachMakeover(missing, none) == 0);
		VALIDATE(Eq(GetMakeoverExtension(), ".doll.s"));
		printf("%s: ok\n", __FUNCTION__);
	}

	// The skin weight of each vertex of LOD0 of the sub model on the bone and its descendants, 0 to 1, read from the doll file, as linear blend skinning gives it
	std::vector<float> SubtreeWeights(const Geometry::ISubModel& sub, int32 bone)
	{
		auto bones = sub.GetBoneArray();
		std::vector<uint8> inTree(bones.nElements, 0);
		for (size_t b = 0; b < bones.nElements; b++)
		{
			for (int32 a = (int32)b; a >= 0; a = bones.data[a].parentBoneId)
			{
				if (a == bone) { inTree[b] = 1; break; }
			}
		}

		auto vertices = sub.Lod(0).GetVertexArray();
		std::vector<float> weights(vertices.nElements, 0.0f);
		for (size_t i = 0; i < vertices.nElements; i++)
		{
			int32 sum = 0;
			for (const auto& influence : vertices.data[i].influences)
			{
				if (influence.weight > 0 && influence.boneId >= 0 && influence.boneId < (int32)bones.nElements && inTree[influence.boneId]) sum += influence.weight;
			}
			weights[i] = sum / 65535.0f;
		}
		return weights;
	}

	// The node of the tip of her nose, MetaHuman's FACIAL_C_NoseTip, which moves up and down. Her vertices follow it by their skin weights, nothing else moves, the offset clamps to its range, and a makeover keeps it
	void TestMarySueNoseNode(const IDollModel& doll)
	{
		const Geometry::ISubModel& sub = SubModel(doll, "Face");
		AutoFree<IFaceSculptSupervisor> face = CreateFaceSculpt(sub);

		FaceNodeSpec spec;
		spec.name = "NoseTip";
		spec.boneName = "FACIAL_C_NoseTip"; // MetaHuman's name. The doll file has it in lower case
		spec.axis = Vec3{ 0, 0, 2 };
		spec.minOffset = -0.005f;
		spec.maxOffset = 0.005f;
		spec.pickRadius = 0.004f;
		FaceNodeIndex nose = face->AddNode(spec);
		VALIDATE(nose.value == 0 && face->NodeCount() == 1 && face->FindNode("nosetip") == nose && !face->FindNode("Chin"));

		int32 bone = sub.GetBoneIndex("facial_c_nosetip");
		VALIDATE(bone >= 0);
		std::vector<float> w = SubtreeWeights(sub, bone);
		int32 weighted = 0, tip = -1;
		for (int32 i = 0; i < (int32)w.size(); i++)
		{
			if (w[i] > 0) weighted++;
			if (w[i] > 0 && (tip < 0 || w[i] > w[tip])) tip = i;
		}

		FaceNode node;
		VALIDATE(face->TryGetNode(nose, node));
		VALIDATE(node.facing.x > 0.8f && fabsf(Length(node.facing) - 1.0f) < 1.0e-4f); // The tip of her nose faces ahead, +x
		VALIDATE(node.offset == 0 && node.vertexCount == weighted && weighted > 500 && Near(node.axis, Vec3{ 0, 0, 1 }, 1.0e-6f));
		// The bone's origin is in the tip of her nose, which is ahead of her face (+x) at the height of the vertices weighted to it
		Vec3 lo, hi;
		face->GetBindBounds(lo, hi);
		VALIDATE(node.bindOrigin.x > hi.x - 0.03f && node.bindOrigin.x < hi.x && fabsf(node.bindOrigin.y) < 0.002f && fabsf(node.bindOrigin.z - face->BindPositions(FaceLod(0))[tip].z) < 0.005f);

		// Raising the node raises her vertices by their weights, and nothing else
		VALIDATE(face->SetNodeOffset(nose, 0.003f) == 0.003f);
		VALIDATE(face->UndoDepth() == 1);
		const Vec3* p = face->Positions(FaceLod(0));
		const Vec3* bind = face->BindPositions(FaceLod(0));
		int32 movedUnweighted = 0, wrong = 0;
		int32 n0 = face->VertexCount(FaceLod(0));
		// A large buffer is checked at its first, middle and last vertex
		for (int32 i : { 0, n0 / 2, n0 - 1 })
		{
			if (w[i] == 0)
			{
				if (!Same(p[i], bind[i])) movedUnweighted++;
				continue;
			}
			float expected = 0.003f * w[i];
			if (fabsf((p[i].z - bind[i].z) - expected) > 1.0e-6f || p[i].x != bind[i].x || p[i].y != bind[i].y) wrong++;
		}
		VALIDATE(movedUnweighted == 0 && wrong == 0);
		VALIDATE(face->EditedVertexCount() >= weighted && face->EditedVertexCount() < 4 * weighted); // The nose and the normals of the ring about it, not the whole face
		float tipRise = p[tip].z - bind[tip].z;
		VALIDATE(w[tip] > 0.5f && fabsf(tipRise - 0.003f * w[tip]) < 1.0e-6f);
		VALIDATE(face->TryGetNode(nose, node) && fabsf(node.position.z - (node.bindOrigin.z + 0.003f)) < 1.0e-6f);

		// The normals of the nose turn with it
		{
			const Vec3* n = face->Normals(FaceLod(0));
			const Vec3* bindN = face->BindNormals(FaceLod(0));
			// The normal of the vertex the nose tip bone moves most turns with the node
			VALIDATE(tip >= 0 && Length(n[tip] - bindN[tip]) > 0.0001f);
		}

		// The range clamps
		VALIDATE(face->SetNodeOffset(nose, 0.02f) == 0.005f);
		VALIDATE(face->SetNodeOffset(nose, -1.0f) == -0.005f);
		VALIDATE(face->TryGetNode(nose, node) && node.offset == -0.005f);

		// A ray from in front through the node picks it, one 2 cm beside it does not
		FaceNodeIndex picked;
		VALIDATE(face->TryPickNode(node.position + Vec3{ 1, 0, 0 }, Vec3{ -1, 0, 0 }, picked) && picked == nose);
		VALIDATE(!face->TryPickNode(node.position + Vec3{ 1, 0.02f, 0 }, Vec3{ -1, 0, 0 }, picked));

		// A makeover keeps the offset by name, and loads back exactly
		VALIDATE(face->SetNodeOffset(nose, 0.0025f) == 0.0025f);
		std::vector<Vec3> raised(p, p + face->VertexCount(FaceLod(0)));
		AutoFree<IDynamicStringBuilder> dsb = CreateDynamicStringBuilder(4096);
		face->WriteMakeover(dsb->Builder(), "!models/MarySue.doll.s");
		HString text((*dsb->Builder()).buffer);
		VALIDATE(strstr(text.c_str(), "(N NoseTip 0.00249999") != nullptr || strstr(text.c_str(), "(N NoseTip 0.0025") != nullptr);
		VALIDATE(text.length() < 4096); // Node values, not the vertices they move
		face->Reset();
		VALIDATE(face->EditedVertexCount() == 0 && face->TryGetNode(nose, node) && node.offset == 0);
		face->LoadMakeoverFromString(text.c_str(), text.length(), "nose.doll.s");
		VALIDATE(face->TryGetNode(nose, node) && node.offset == 0.0025f);
		p = face->Positions(FaceLod(0));
		int32 differ = 0;
		for (int32 i : { 0, n0 / 2, n0 - 1 }) if (!Same(p[i], raised[i])) differ++;
		VALIDATE(differ == 0);

		// Undo takes the load back, then the offsets one by one, to the doll file's face
		VALIDATE(face->Undo() && face->TryGetNode(nose, node) && node.offset == 0);
		while (face->Undo()) {}
		VALIDATE(face->EditedVertexCount() == 0 && face->TryGetNode(nose, node) && node.offset == 0);

		// Specs that would fail silently are refused
		auto throws = [&](const FaceNodeSpec& bad)
		{
			try { (void) face->AddNode(bad); return false; }
			catch (IException&) { return true; }
		};
		VALIDATE(throws(spec)); // The name is taken
		FaceNodeSpec bad = spec;
		bad.name = "Other";
		bad.boneName = "no_such_bone";
		VALIDATE(throws(bad));
		bad.boneName = "facial_c_12ipv_nosetip1"; // Has no weight on any vertex of LOD0
		VALIDATE(throws(bad));
		bad.boneName = spec.boneName;
		bad.axis = Vec3{ 0, 0, 0 };
		VALIDATE(throws(bad));
		bad.axis = spec.axis;
		bad.minOffset = 0.001f;
		VALIDATE(throws(bad));
		bad.minOffset = spec.minOffset;
		bad.name = "bad name";
		VALIDATE(throws(bad));
		VALIDATE(face->NodeCount() == 1);

		// The handle of a node is on the vertex the node moves most. For the nose tip that is the tip vertex. The upper lip bone has no weight of its own,
		// its helper bones carry the lip, and the handle is still on the lip vertex with the greatest weight on the bone and its descendants
		VALIDATE(node.anchorVertex.value == tip);
		int32 lipBone = sub.GetBoneIndex("facial_c_lipupper");
		VALIDATE(lipBone >= 0);
		std::vector<float> lipWeights = SubtreeWeights(sub, lipBone);
		float lipPeak = 0;
		for (float lw : lipWeights) lipPeak = max(lipPeak, lw);

		FaceNodeSpec lipSpec = spec;
		lipSpec.name = "UpperLip";
		lipSpec.boneName = "facial_c_lipupper";
		FaceNodeIndex lipNode = face->AddNode(lipSpec);
		FaceNode lip;
		VALIDATE(face->TryGetNode(lipNode, lip));
		VALIDATE(lip.anchorVertex.value >= 0 && lip.anchorVertex.value < (int32)lipWeights.size() && lipWeights[lip.anchorVertex.value] == lipPeak && lipPeak > 0.99f);

		printf("%s: ok. %d vertices follow the nose tip, the tip vertex rises %.3f mm of 3 mm (weight %.3f)\n", __FUNCTION__, weighted, 1000.0f * tipRise, w[tip]);
	}

	// MarySue's own face, if the content has her: her face meets her body at the neck, can be picked from the front and sculpted, and the neck does not move
	// MarySue's own face, if the content has her: it can be picked from the front, and its nose tip node moves her nose and keeps its offset in a makeover
	void TestMarySue(IDollLoader& loader)
	{
		AutoFree<IO::IOSSupervisor> ios = IO::GetIOS();
		AutoFree<IO::IInstallationSupervisor> installation = IO::CreateInstallation(L"content.indicator.txt", *ios);

		WideFilePath sysPath;
		installation->ConvertPingPathToSysPath("!models/MarySue.doll.s", sysPath);
		if (!IO::IsFileExistant(sysPath))
		{
			printf("%s: skipped, the content has no MarySue\n", __FUNCTION__);
			return;
		}

		Time::ticks start = Time::TickCount();
		auto& doll = loader.LoadFromPingPath("!models/MarySue.doll.s", *installation, 256 * 1024 * 1024, [](const IDollModel&) {});
		Time::ticks loaded = Time::TickCount();

		AutoFree<IFaceSculptSupervisor> face = CreateFaceSculpt(SubModel(doll, "Face"));
		Time::ticks created = Time::TickCount();

		Vec3 lo, hi;
		face->GetBindBounds(lo, hi);
		Vec3 centre = (lo + hi) * 0.5f;

		// She faces +x. A ray from in front, at her right cheek beside the nose (the middle would hit the underside of the nose), hits it
		FacePick pick;
		VALIDATE(face->TryPick(Vec3{ hi.x + 1.0f, centre.y + 0.03f, centre.z + 0.03f }, Vec3{ -1, 0, 0 }, pick));
		VALIDATE(pick.normal.x > 0.3f);
		Time::ticks picked = Time::TickCount();

		double hz = (double)Time::TickHz();
		printf("%s: ok. LOD0 %d vertices %d triangles, %d LODs. Load %.0f ms, create %.0f ms, pick %.1f ms\n", __FUNCTION__,
			face->VertexCount(FaceLod(0)), face->TriangleCount(), face->LodCount(),
			1000.0 * (loaded - start) / hz, 1000.0 * (created - loaded) / hz, 1000.0 * (picked - created) / hz);

		TestMarySueNoseNode(doll);
	}
}

int main(int argc, char* argv[])
{
	UNUSED(argc);
	UNUSED(argv);

	try
	{
		AutoFree<IDollLoaderSupervisor> loader = CreateDollLoader();
		const IDollModel& doll = LoadSyntheticDoll(*loader);
		TestCreate(doll);
		TestPick(doll);
		TestNodeFacing(doll);
		TestNormals(doll);
		TestUndoAndReset(doll);
		TestNodesAndLods(doll);
		TestRenderer(doll);
		TestMakeovers(doll);
		TestMarySue(*loader);
		printf("rococo.face.test: all passed\n");
		return 0;
	}
	catch (IException& ex)
	{
		printf("Exception: %s\n", ex.Message());
		return ex.ErrorCode() != 0 ? ex.ErrorCode() : -1;
	}
}
