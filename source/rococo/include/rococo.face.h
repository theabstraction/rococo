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

namespace Rococo::Dolls::Skinning
{
	DECLARE_ROCOCO_INTERFACE ISkeletonPose;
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

	// Where a ray hits the face
	struct FacePick
	{
		Vec3 point;                   // The hit on the surface
		Vec3 normal;                  // The interpolated vertex normal there, unit length
		FaceVertexIndex nearestVertex; // The corner of the hit triangle nearest the hit
		FaceTriangleIndex triangle;
		float distance;               // Along the ray, in units of the ray direction
	};

	// A node of the face (IFaceSculpt::AddNode): a handle on a landmark, such as the tip of the nose, that the user drags as in MetaHuman Creator's sculpt mode. Not a vertex brush and not a slider:
	// a node moves one bone of the face, and its descendants, along its primary axis, and optionally a secondary axis, each by its own offset in metres, as an addition to the bind pose, and the face follows the bone by linear blend skinning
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
		Vec3 secondaryAxis{ 0, 0, 0 };  // Optional: a second direction the node moves its bone, model space. Zero, the default, makes the node single axis. Normalized; must be finite and not parallel to axis
		float minSecondaryOffset = 0;   // The range of the offset along the secondary axis, in metres. minSecondaryOffset <= 0 <= maxSecondaryOffset. Ignored without a secondary axis
		float maxSecondaryOffset = 0;
		float pickRadius = 0.004f; // Metres about the node within which a ray picks it (TryPickNode). More than 0
		Vec3 facing{ 0, 0, 0 };    // Optional: the way the landmark faces, model space. Zero, the default, derives it from the bind normals of the vertices the bone drives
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
		bool hasSecondaryAxis;    // False for a single axis node, whose secondary offset stays 0
		Vec3 secondaryAxis;       // Unit length, or zero if the node has none
		float minSecondaryOffset; // 0 if the node has no secondary axis
		float maxSecondaryOffset; // 0 if the node has no secondary axis
		float secondaryOffset;    // Metres along the secondary axis, minSecondaryOffset to maxSecondaryOffset
		Vec3 bindOrigin;    // The bone's origin at the bind pose, model space
		Vec3 position;      // bindOrigin + axis * offset + secondaryAxis * secondaryOffset
		Vec3 facing;        // Unit length, model space: the way the landmark faces, so a host hides the handle when it faces away from the camera
		int32 vertexCount;  // The vertices of LOD0 that the node moves, those with weight on the bone or its descendants
		FaceVertexIndex anchorVertex; // The vertex of LOD0 that the node moves most: the one with the greatest sum of weights on the node's bone and its descendants, chosen once when the node is added. Of vertices tied at the greatest sum, the one nearest the bone at the bind pose, then the lowest index. Invalid if no vertex has weight on them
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

		// ---- Picking ----

		// Sections that are not pickable, such as hidden eyelash cards, are ignored by TryPick. All are pickable at first. Out of range sections are ignored
		virtual void SetSectionPickable(FaceSection section, bool isPickable) = 0;

		// The nearest hit of the ray on a front face, one whose vertex normals face the ray, of a pickable section of LOD0 as edited. False if it misses
		[[nodiscard]] virtual bool TryPick(cr_vec3 rayOrigin, cr_vec3 rayDirection, FacePick& pick) const = 0;

		// ---- Sculpting ----

		// A stroke is what one undo takes back. BeginStroke snapshots the face; strokes do not nest, so a second BeginStroke ends the first
		virtual void BeginStroke() = 0;
		virtual void EndStroke() = 0;

		// ---- Nodes ----

		// Adds a node at offset 0 and returns its index, 0, 1, 2 ... in the order added. Throws if the spec is invalid, the name is taken, the bone is not a bone of the face,
		// or neither the bone nor any of its descendants has weight on a vertex of LOD0, as such a node would silently do nothing
		virtual FaceNodeIndex AddNode(const FaceNodeSpec& spec) = 0;
		[[nodiscard]] virtual int32 NodeCount() const = 0;
		// False if the index is out of range. The strings are valid for the life of the sculpt
		[[nodiscard]] virtual bool TryGetNode(FaceNodeIndex index, FaceNode& node) const = 0;

		// The anchor vertex of the node (FaceNode::anchorVertex) as the GPU draws it: its current edited position and normal of LOD0, node offsets included,
		// skinned by linear blend skinning with the four heaviest influences, as the skinned vertex shaders do. boneSkinMatrices[b] is the skinning matrix of bone b of the face,
		// ISkeletonPose::GetSkinMatrix(b). foldTargets, if given, moves each influence to its fold target first, as BuildSubModelSkin does for the helper bones (MapSkinFolds);
		// pass none if the skin is not folded. The normal is skinned as a direction and normalized. False if the node is out of range, has no anchor vertex, or the matrices do not cover its bones
		[[nodiscard]] virtual bool TryGetNodeAnchor(FaceNodeIndex node, ArrayInternal<Matrix4x4> boneSkinMatrices, ArrayInternal<int32> foldTargets, Vec3& position, Vec3& normal) const = 0;
		// The node with the name, ignoring case, else FaceNodeIndex::Invalid()
		[[nodiscard]] virtual FaceNodeIndex FindNode(cstr name) const = 0;

		// Moves the node to the offset, clamped to its range, and returns the offset it took. Its bone moves by axis * offset from the bind pose, so each vertex of LOD0 moves by axis * offset * w,
		// where w is the vertex's skin weight on the bone and its descendants, and the normals are recomputed. Outside a stroke a change is its own one step stroke. Throws if the index is out of range or the offset not finite
		virtual float SetNodeOffset(FaceNodeIndex index, float offset) = 0;
		// As SetNodeOffset, along the node's secondary axis, clamped to its secondary range. A node with no secondary axis stays at 0, and 0 is returned
		virtual float SetNodeSecondaryOffset(FaceNodeIndex index, float offset) = 0;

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

		// The makeover as an s-expression, (Sexy.FaceMakeover ...), holding the offset of each node by name, (Nodes <n> (N <name> <offset> <secondary offset>) ...), which is the whole face state,
		// so it loads back exactly. sourceDoll is recorded, such as !models/MarySue.doll.s
		virtual void WriteMakeover(Strings::StringBuilder& sb, cstr sourceDoll) const = 0;
		// Writes the makeover to the file, making its folder if need be. Throws on failure
		virtual void SaveMakeover(crwstr sysPath, cstr sourceDoll) const = 0;

		// Puts the makeover on the face, replacing the node offsets; it can be undone. The sub model name must match. A node the face lacks is ignored, an (N <name> <offset>) with one offset, as older makeovers have, sets the primary offset and zeroes the secondary, and each offset is clamped to its range, so a makeover outlives changes to the node configuration. Throws, leaving the face as it was, if the text is not a makeover of the face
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

	// ---- Expressions of a posed face: its bones moved on its skeleton pose, for a face that is skinned on the GPU rather than sculpted. Nothing here knows a bone name ----

	// A node of the face (a FaceNodeSpec, (FaceNode ...) in the animatrix's doll file) as a bone of the skeleton pose of the face: the one direction it moves its bone and how far
	struct FacePoseNode
	{
		int32 bone = -1;          // The bone in the skeleton pose of the face. Out of range bones are skipped
		Vec3 axis{ 0, 0, 1 };     // The doll's model space. Normalized by MakeAnguished; a zero axis is skipped
		float minOffset = 0;      // Metres, minOffset <= 0 <= maxOffset
		float maxOffset = 0;
	};

	// How MakeAnguished slackens a face. Each node moves to one side of its rest, chosen by the seed, by a fraction of its range on that side, never further than maxOffset
	struct FaceAnguish
	{
		uint32 seed = 0;            // The same seed gives the same face, so it can be put on again each frame without changing
		float minFraction = 0.25f;  // Of the node's range on the side chosen
		float maxFraction = 0.55f;
		float maxOffset = 0.003f;   // Metres. A few millimetres slackens lips, brow and chin without tearing the skin
		float weight = 1.0f;        // 0 to 1 of the offsets, to ease the face in
	};

	// The anguished, slack face of the dead: each node's bone, and with it its descendants and the vertices weighted to them, moved along the node's axis by an offset the seed rolls, as described by FaceAnguish.
	// The moves are put on the IK corrections of the bones in their own space, after the corrections there, so call it each frame after the pose is set (after IK::FollowLeaderPose for a appendage)
	// and the next ClearIKCorrections of the pose takes the face back to life. Nodes are taken in order, so a node below another moves with it as well. Returns the number of nodes moved
	ROCOCO_FACE_API int32 MakeAnguished(Dolls::Skinning::ISkeletonPose& facePose, const FacePoseNode* nodes, int32 nodeCount, const FaceAnguish& anguish);

	// The extension of makeover files, ".doll.s"
	[[nodiscard]] ROCOCO_FACE_API cstr GetMakeoverExtension();

	// Calls back with the file name, such as Elf.doll.s, of each makeover in the folder, not its subfolders, sorted by name. Returns the count. A folder that does not exist has none
	ROCOCO_FACE_API int32 ForEachMakeover(crwstr sysFolder, IEventCallback<cstr>& onFileName);
}
