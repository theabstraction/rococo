#pragma once
// Rococo facial modelling (rococo.face.dll): sculpting the face of a doll, saving the result as a makeover and putting a makeover back on.
// Everything here is independent of the user interface and of the graphics API, so a character customization screen, a game, or a procedural generator of face sets can drive the same calls.
// The DLL owns an editable CPU copy of the vertices of a face sub model (Rococo.Dolls.Geometry.ISubModel), and talks to the GPU only through IFacialModellingRenderer, which the host implements.
// Positions and directions are in the doll's model space, metres, as the doll file gives them. The host turns its mouse rays and its camera into model space.
#include <rococo.types.h>

#ifndef ROCOCO_FACE_API
# define ROCOCO_FACE_API ROCOCO_API_IMPORT
#endif

namespace Rococo::Dolls::Geometry
{
	DECLARE_ROCOCO_INTERFACE ISubModel;
}

namespace Rococo::Strings
{
	struct StringBuilder;
}

namespace Rococo::Face
{
	// A vertex of a LOD of the face, its index in the vertex array of the LOD in the doll file
	ROCOCO_ID(FaceVertexIndex, int32, -1);

	// A triangle of LOD0, counted through the sections in order
	ROCOCO_ID(FaceTriangleIndex, int32, -1);

	// A LOD of the face sub model, 0 the most detailed
	ROCOCO_ID(FaceLod, int32, -1);

	// A section of LOD0 of the face sub model
	ROCOCO_ID(FaceSection, int32, -1);

	// A dynamic vertex buffer that the host made for the face. 0 is no buffer
	ROCOCO_ID(FaceBufferId, int64, 0);

	// The vertices of the edited LOD as the GPU wants them: positions and normals in the order of the vertex array of LOD0 of the face sub model.
	// The arrays always hold every vertex, and the dirty range says which ones changed since the last upload, so a host can write a slice or the whole buffer
	struct FaceVertexStream
	{
		const Vec3* positions;
		const Vec3* normals;
		int32 vertexCount;
		int32 firstDirtyVertex;
		int32 dirtyVertexCount;
	};

	// The host's side of the GPU: dynamic vertex buffers for the edited face. The DLL calls it and never a graphics API, so the face can be edited under DirectX, a mobile API or no renderer at all.
	// Calls are made on the thread that calls IFaceSculpt::AttachRenderer, Flush and Free
	ROCOCO_INTERFACE IFacialModellingRenderer
	{
		// Makes a dynamic buffer for vertexCount face vertices and returns its id, which must not be 0. Throw if it cannot be made
		virtual FaceBufferId CreateFaceBuffer(int32 vertexCount) = 0;

		// Writes the stream to the buffer. The stream's arrays are valid only during the call
		virtual void UpdateFaceBuffer(FaceBufferId id, const FaceVertexStream& stream) = 0;

		// The buffer is no longer used by the DLL. Must not throw
		virtual void DestroyFaceBuffer(FaceBufferId id) = 0;
	};

	// A soft brush. Each vertex within the radius of the brush moves by the displacement times the weight:
	// strength * falloff(distance / radius) * pin weight, where the falloff is a smooth cosine bell, 1 at the centre and 0 at the radius, made flatter towards 1 by hardness
	struct FaceBrush
	{
		float radius = 0.015f;   // Metres. Clamped to 0.0005 to 0.25
		float strength = 1.0f;   // 0 to 1
		float hardness = 0.0f;   // 0 to 1
		bool isMirrored = true;  // The stroke is applied again reflected in the mirror plane, so the face stays symmetric
	};

	// The plane of left/right symmetry: points p with Dot(normal, p) = offset. The normal is the doll's side axis in model space
	struct FaceMirrorPlane
	{
		Vec3 normal;
		float offset;
	};

	// Where a ray hits the face
	struct FacePick
	{
		Vec3 point;                   // The hit on the surface
		Vec3 normal;                  // The interpolated vertex normal there, unit length
		FaceVertexIndex nearestVertex; // The corner of the hit triangle nearest the hit
		FaceTriangleIndex triangle;
		float distance;               // Along the ray, in units of the ray direction
	};

	// How the seam where the face meets its neighbour, the body, is found and pinned (IFaceSculpt::PinSeamWith)
	struct FaceSeamSpec
	{
		float weldTolerance = 0.0005f; // A face vertex within this distance of a vertex of the neighbour is on the seam. Metres
		float falloff = 0.02f;         // The pin fades from full on the seam to none at this distance from it. Metres
	};

	// A node of the face (IFaceSculpt::AddNode): a handle on a landmark, such as the tip of the nose, that the user drags as in MetaHuman Creator's sculpt mode. Not a vertex brush and not a slider:
	// a node moves one bone of the face, and its descendants, along one direction only, by an offset in metres, as an addition to the bind pose, and the face follows the bone by linear blend skinning
	// with the weights of the doll file, so the falloff is the one the rig was painted with. Which bone, which way and how far is the configuration's business (for the animatrix, (FaceNode ...) in the doll's SEXML file);
	// nothing here knows a bone name. A mirrored pair of landmarks is two nodes, each with its own bone and axis
	ROCOCO_ID(FaceNodeIndex, int32, -1);

	struct FaceNodeSpec
	{
		cstr name = nullptr;      // Unique among the nodes of the face, such as NoseTip: letters, digits, _ . and -. Makeovers record nodes by name
		cstr boneName = nullptr;  // A bone of the face sub model, matched ignoring case. The vertices weighted to it and to its descendants follow it
		Vec3 axis{ 0, 0, 1 };     // The one direction the node moves its bone, in the doll's model space. Normalized; must be finite and non zero
		float minOffset = -0.005f; // The range of the offset along the axis, in metres. minOffset <= 0 <= maxOffset
		float maxOffset = 0.005f;
		float pickRadius = 0.004f; // Metres about the node within which a ray picks it (TryPickNode). More than 0
	};

	// A node as it is now
	struct FaceNode
	{
		cstr name;
		cstr boneName;      // As the doll file has it
		Vec3 axis;          // Unit length
		float minOffset;
		float maxOffset;
		float pickRadius;
		float offset;       // Metres along the axis, minOffset to maxOffset. 0 is the doll file's face
		Vec3 bindOrigin;    // The bone's origin at the bind pose, model space
		Vec3 position;      // bindOrigin + axis * offset, where a host draws the handle
		int32 vertexCount;  // The vertices of LOD0 that the node moves, those with weight on the bone or its descendants
	};

	// The editable face. Created from a face sub model with CreateFaceSculpt, which copies what it needs, so the sub model need not outlive it.
	// Only LOD0 is edited. Edits reach the other LODs by displacement transfer: each vertex of LODn follows the LOD0 vertex nearest to it at the bind pose, so a face looks the same at every distance
	ROCOCO_INTERFACE IFaceSculpt
	{
		[[nodiscard]] virtual cstr SubModelName() const = 0;
		[[nodiscard]] virtual int32 LodCount() const = 0;
		[[nodiscard]] virtual int32 VertexCount(FaceLod lod) const = 0; // 0 if the LOD is out of range
		[[nodiscard]] virtual int32 TriangleCount() const = 0;          // Of LOD0
		[[nodiscard]] virtual int32 SectionCount() const = 0;           // Of LOD0

		// The vertices of the LOD as edited, and as the doll file has them. Null if the LOD is out of range. Valid until the next call that changes the face
		[[nodiscard]] virtual const Vec3* Positions(FaceLod lod) const = 0;
		[[nodiscard]] virtual const Vec3* Normals(FaceLod lod) const = 0;
		[[nodiscard]] virtual const Vec3* BindPositions(FaceLod lod) const = 0;
		[[nodiscard]] virtual const Vec3* BindNormals(FaceLod lod) const = 0;

		// The bounding box of LOD0 at the bind pose, to frame a camera on the face
		virtual void GetBindBounds(Vec3& minPoint, Vec3& maxPoint) const = 0;

		// ---- The seam ----

		// Finds the vertices of LOD0 that the neighbour's LOD0, such as the body, also has (to within spec.weldTolerance) and pins them, fading the pin out to spec.falloff, so no brush can open a crack at the seam.
		// Replaces any earlier pinning. Returns the number of seam vertices, 0 if the two meshes do not meet, in which case nothing is pinned
		virtual int32 PinSeamWith(const Dolls::Geometry::ISubModel& neighbour, const FaceSeamSpec& spec) = 0;
		[[nodiscard]] virtual int32 SeamVertexCount() const = 0;
		// 0 for a seam vertex, which never moves, up to 1 for a vertex free of the pin. 0 if out of range
		[[nodiscard]] virtual float PinWeight(FaceVertexIndex v) const = 0;
		[[nodiscard]] virtual bool IsSeamVertex(FaceVertexIndex v) const = 0;

		// ---- Picking ----

		// Sections that are not pickable, such as hidden eyelash cards, are ignored by TryPick. All are pickable at first. Out of range sections are ignored
		virtual void SetSectionPickable(FaceSection section, bool isPickable) = 0;

		// The nearest hit of the ray on a front face, one whose vertex normals face the ray, of a pickable section of LOD0 as edited. False if it misses
		[[nodiscard]] virtual bool TryPick(cr_vec3 rayOrigin, cr_vec3 rayDirection, FacePick& pick) const = 0;

		// ---- Sculpting ----

		virtual void SetMirrorPlane(const FaceMirrorPlane& plane) = 0; // Throws if the normal is zero or not finite
		[[nodiscard]] virtual FaceMirrorPlane MirrorPlane() const = 0;

		// A stroke is what one undo takes back. BeginStroke snapshots the face; strokes do not nest, so a second BeginStroke ends the first
		virtual void BeginStroke() = 0;
		virtual void EndStroke() = 0;

		// Brush strokes, offsets, makeovers and nodes add up: the face is the doll file's, plus the vertex edits, plus what the nodes give it.
		// Moves the vertices of LOD0 about the centre by the brush, and its mirror image if the brush is mirrored. Recomputes the normals. Returns the number of vertices moved.
		// Outside a stroke it makes its own one step stroke. Throws if the centre or displacement is not finite
		virtual int32 Displace(cr_vec3 centre, cr_vec3 displacement, const FaceBrush& brush) = 0;

		// For procedural generators: adds offsets[i] to vertex i of LOD0, for i in 0 to count - 1, times its pin weight if respectPins. Recomputes the normals. Returns the number of vertices moved.
		// Throws if count is more than the vertices of LOD0, or an offset is not finite
		virtual int32 ApplyOffsets(const Vec3* offsets, int32 count, bool respectPins) = 0;

		// ---- Nodes ----

		// Adds a node at offset 0 and returns its index, 0, 1, 2 ... in the order added. Throws if the spec is invalid, the name is taken, the bone is not a bone of the face,
		// or neither the bone nor any of its descendants has weight on a vertex of LOD0, as such a node would silently do nothing
		virtual FaceNodeIndex AddNode(const FaceNodeSpec& spec) = 0;
		[[nodiscard]] virtual int32 NodeCount() const = 0;
		// False if the index is out of range. The strings are valid for the life of the sculpt
		[[nodiscard]] virtual bool TryGetNode(FaceNodeIndex index, FaceNode& node) const = 0;
		// The node with the name, ignoring case, else FaceNodeIndex::Invalid()
		[[nodiscard]] virtual FaceNodeIndex FindNode(cstr name) const = 0;

		// Moves the node to the offset, clamped to its range, and returns the offset it took. Its bone moves by axis * offset from the bind pose, so each vertex of LOD0 moves by axis * offset * w * pin weight,
		// where w is the vertex's skin weight on the bone and its descendants, and the normals are recomputed. Outside a stroke a change is its own one step stroke. Throws if the index is out of range or the offset not finite
		virtual float SetNodeOffset(FaceNodeIndex index, float offset) = 0;

		// The node, of those whose sphere of pickRadius about their position the ray passes through ahead of its origin, nearest the origin along the ray. False if none
		[[nodiscard]] virtual bool TryPickNode(cr_vec3 rayOrigin, cr_vec3 rayDirection, FaceNodeIndex& node) const = 0;

		// Takes back the last stroke, reset or load. False if there is nothing to take back
		virtual bool Undo() = 0;
		[[nodiscard]] virtual int32 UndoDepth() const = 0;

		// Back to the face of the doll file, every node at 0. It can be undone
		virtual void Reset() = 0;

		// The number of vertices of LOD0 whose position or normal differs from the doll file
		[[nodiscard]] virtual int32 EditedVertexCount() const = 0;

		// Goes up by one each time the face changes
		[[nodiscard]] virtual int64 Revision() const = 0;

		// ---- The GPU ----

		// Hands the edited LOD0 to the renderer: makes a buffer with it, and from then on Flush writes the changes to it. Null detaches, destroying the buffer. The renderer must outlive the attachment
		virtual void AttachRenderer(IFacialModellingRenderer* renderer) = 0;
		[[nodiscard]] virtual FaceBufferId BufferId() const = 0;
		// True if the face changed since the renderer last had it
		[[nodiscard]] virtual bool IsDirty() const = 0;
		// Writes the changes to the renderer's buffer, once a frame say. Returns true if it wrote anything
		virtual bool Flush() = 0;

		// ---- Makeovers ----

		// The makeover as an s-expression, (Sexy.FaceMakeover ...): the vertex edits of LOD0, positions and normals, nine significant digits, and the offset of each node by name, (Nodes <n> (N <name> <offset>) ...),
		// so it loads back exactly. The positions exclude what the nodes give, as the nodes are put back by offset. sourceDoll is recorded, such as !models/MarySue.doll.s
		virtual void WriteMakeover(Strings::StringBuilder& sb, cstr sourceDoll) const = 0;
		// Writes the makeover to the file, making its folder if need be. Throws on failure
		virtual void SaveMakeover(crwstr sysPath, cstr sourceDoll) const = 0;

		// Puts the makeover on the face, replacing any edits and node offsets; it can be undone. The sub model name and the vertex count of LOD0 must match. A node the face lacks is ignored, and an offset is clamped to the node's range, so a makeover outlives changes to the node configuration. Throws, leaving the face as it was, if the text is not a makeover of the face
		virtual void LoadMakeoverFromString(cstr text, size_t length, cstr sourceName) = 0;
		virtual void LoadMakeover(crwstr sysPath) = 0;
	};

	ROCOCO_INTERFACE IFaceSculptSupervisor : IFaceSculpt
	{
		// Destroys the renderer's buffer, if attached, and the sculpt
		virtual void Free() = 0;
	};

	// Makes an editable face from the sub model, all of whose LODs it copies. Throws if LOD0 has no triangles
	[[nodiscard]] ROCOCO_FACE_API IFaceSculptSupervisor* CreateFaceSculpt(const Dolls::Geometry::ISubModel& face);

	// The extension of makeover files, ".doll.s"
	[[nodiscard]] ROCOCO_FACE_API cstr GetMakeoverExtension();

	// Calls back with the file name, such as Elf.doll.s, of each makeover in the folder, not its subfolders, sorted by name. Returns the count. A folder that does not exist has none
	ROCOCO_FACE_API int32 ForEachMakeover(crwstr sysFolder, IEventCallback<cstr>& onFileName);
}
