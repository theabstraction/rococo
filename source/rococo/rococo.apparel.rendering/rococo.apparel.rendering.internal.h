// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

#include <rococo.apparel.rendering.h>
#include <vector>
#include <rococo.renderer.types.h>
#include <rococo.time.h>

namespace Rococo::IO
{
	struct IInstallation;
}

namespace Rococo::Apparel
{

	// Scopes of the clothing profiler. Each adds its lifetime to its slot, also when the code inside throws
	struct ApparelProfileScope
	{
		EApparelProfileSlot slot;
		Time::ticks start;
		ApparelProfileScope(EApparelProfileSlot _slot) : slot(_slot), start(Time::TickCount()) {}
		~ApparelProfileScope() { AddApparelProfileTime(slot, Time::TickCount() - start); }
		ApparelProfileScope(const ApparelProfileScope&) = delete;
		ApparelProfileScope& operator=(const ApparelProfileScope&) = delete;
	};
	// Parses the text of a doll SEXML, named name in the error messages, into doll. Throws Rococo::Throw when the text is not a doll file that can be used
	void ParseDollSexml(cstr name, cstr sexmlText, DollDescription& doll);

	// Throws Rococo::Throw when the description lacks what a doll dresser needs: its path, its body and its leg chains
	void RequireDollDescription(cstr name, const DollDescription& doll);

	// The ping path of the doll SEXML named as the animatrix names it: a name that starts with ! or # as it is, else !animatrix/dolls/<name>.doll.sexml
	void ToDollPing(cstr name, char* ping, size_t capacity);

	// Loads and parses the doll SEXML at the ping path. Throws Rococo::Throw, saying how to fix it, when the file cannot be loaded or is not a doll file that can be used
	void LoadDollDescription(IO::IInstallation& installation, cstr pingPath, DollDescription& doll);

	// ---- The garments of a doll dresser (rococo.apparel.rendering.garments.cpp) ----

	// The doll a doll dresser's garments are fitted to: its description and the ECS entities of its body and appendages
	struct DollDresserBinding
	{
		const DollDescription* doll = nullptr;
		Components::ROID bodyId;
		const Components::ROID* appendageIds = nullptr;
		int32 appendageCount = 0;
		cstr owner = "";   // The doll dresser, for mesh names: apparel.rendering.<n>
		cstr coveredSubModel = nullptr; // When set, the covered-body renderer hides triangles of this appendage (given as bodyId)
	};

	// Finds the doll in the ECS and fills input for rococo.apparel, as the animatrix's GatherDollApparelInput does: the body's sub model and pose,
	// and the appendages' sub models, leaving hair out. appendageModels keeps the pointers input.appendages refers to
	void GatherDollApparelInput(const DollDresserBinding& binding, std::vector<const Dolls::Geometry::ISubModel*>& appendageModels, OUT DollApparelSource& input);

	// The skinned shirt: drafted and settled once in the bind pose, skinned to the body, and posed with the doll's pose
	ROCOCO_INTERFACE IDressedSkinnedShirt
	{
		[[nodiscard]] virtual bool IsCreated() const = 0;
		[[nodiscard]] virtual Components::ROID EntityId() const = 0;
		virtual void Create(const DollDresserBinding& binding, const ShirtSettings& settings) = 0;
		// Takes the colours, gloss, weave and mesh density of the settings on the existing shirt, without drafting or settling it again
		virtual void SetAppearance(const ShirtSettings& settings) = 0;
		virtual void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) = 0;
		virtual void Update(Components::ROID bodyId) = 0;
		virtual void Destroy() = 0;
		[[nodiscard]] virtual const uint8* CoveredBodyTriangles(OUT int32& count) const = 0;
		[[nodiscard]] virtual ISkinnedShirtGeometry* Geometry() = 0;
		virtual void InspectGeometry(Rococo::Function<void(const ISkinnedShirtGeometry&)> lambda) const = 0;
		virtual void UpdateSkinLinks(Dolls::Skinning::ISkeletonPose& pose) = 0;
		virtual void Free() = 0;
	};

	// The skinned trousers
	ROCOCO_INTERFACE IDressedTrousers
	{
		[[nodiscard]] virtual bool IsCreated() const = 0;
		[[nodiscard]] virtual Components::ROID EntityId() const = 0;
		virtual void Create(const DollDresserBinding& binding, const TrousersSettings& settings) = 0;
		// Takes the colour, gloss and weave of the settings on the existing trousers, without drafting them again
		virtual void SetAppearance(const TrousersSettings& settings) = 0;
		virtual void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) = 0;
		virtual void SetWind(cr_vec3 wind, bool isWindOn, float gustiness) = 0;
		virtual void ResetSimulation() = 0;
		virtual void SetBootOpenings(const BootOpening& leftBoot, const BootOpening& rightBoot) = 0;
		virtual void Update(Components::ROID bodyId, float dt = 0.0f) = 0;
		virtual void Destroy() = 0;
		[[nodiscard]] virtual const uint8* CoveredBodyTriangles(OUT int32& count) const = 0;
		[[nodiscard]] virtual ISkinnedTrousersGeometry* Geometry() = 0;
		virtual void InspectGeometry(Rococo::Function<void(const ISkinnedTrousersGeometry&)> lambda) const = 0;
		virtual void UpdateSkinLinks(Dolls::Skinning::ISkeletonPose& pose) = 0;
		virtual void Free() = 0;
	};

	// The soles: shoes, sandals or boots fitted to the doll's feet
	ROCOCO_INTERFACE IDressedSoles
	{
		[[nodiscard]] virtual bool IsCreated() const = 0;
		[[nodiscard]] virtual bool IsGpuSkinned() const = 0;
		[[nodiscard]] virtual Components::ROID EntityId() const = 0;
		[[nodiscard]] virtual float SoleLift() const = 0;
		[[nodiscard]] virtual float PoseBindFeetForHeel(Dolls::Skinning::ISkeletonPose& pose) const = 0;
		// IShoeGeometry.SeatHeeledToes
		virtual void SeatHeeledToes(Dolls::Skinning::ISkeletonPose& pose) const = 0;
		virtual void Create(const DollDresserBinding& binding, const ShoeSettings& settings) = 0;
		// Takes the colours and gloss of the settings on the existing soles, without building them again
		virtual void SetAppearance(const ShoeSettings& settings) = 0;
		virtual void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) = 0;
		virtual void Update(Components::ROID bodyId) = 0;
		virtual void Destroy() = 0;
		[[nodiscard]] virtual const uint8* CoveredFootTriangles(OUT int32& count) const = 0;
		virtual void GetBootOpenings(OUT BootOpening& leftBoot, OUT BootOpening& rightBoot) const = 0;
		virtual void Free() = 0;
	};

	// The live-physics shirt: drafted to the doll and simulated every frame in the world
	ROCOCO_INTERFACE IDressedClothShirt
	{
		// Sets the doll, in the world where model places it, that the shirt is drafted to
		virtual void SetDoll(const DollDresserBinding& binding, const Matrix4x4& model) = 0;
		virtual void ClearDoll() = 0;

		// Drafts and builds the shirt. Computes which LOD 0 body triangles it covers, from the shirt as drafted, before any Advance
		virtual void Create(const DollDresserBinding& binding, const ShirtSettings& settings) = 0;
		// Takes the colours, gloss and weave of the settings on the existing shirt, without drafting it again or restarting the physics
		virtual void SetAppearance(const ShirtSettings& settings) = 0;
		virtual void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) = 0;
		virtual void Destroy() = 0;
		[[nodiscard]] virtual bool IsCreated() const = 0;
		[[nodiscard]] virtual Components::ROID EntityId() const = 0;

		// The bend stiffness and damping of the shirt's physics, kept across shirts made again
		virtual void SetPhysics(float bendStiffness, float damping) = 0;

		// Puts the shirt back as it was drafted
		virtual void ResetSimulation() = 0;

		virtual void SetWind(cr_vec3 wind, bool isWindOn, float gustiness) = 0;

		// Advances the physics by dt seconds, clamped to 0.1 s, updates the normals and refreshes the drawing
		virtual void Advance(float dt) = 0;

		// The CPU time, milliseconds, of the physics of the last Advance, or 0 when no shirt was made
		[[nodiscard]] virtual float SimulationMs() const = 0;

		// The CPU time, milliseconds, of the normals and the vertex update of the last Advance, or 0 when no shirt was made
		[[nodiscard]] virtual float MeshMs() const = 0;

		// Makes the shirt mesh again from the draw corners, as after the layering with the trousers changed its clip
		virtual void RebuildMeshes() = 0;

		// Raises the shirt's entity, which is in world space on an identity matrix, by lift metres
		virtual void LiftWorld(float lift) = 0;

		[[nodiscard]] virtual const uint8* CoveredBodyTriangles(OUT int32& count) const = 0;
		[[nodiscard]] virtual IClothShirtGeometry* Geometry() = 0;
		virtual void InspectGeometry(Rococo::Function<void(const IClothShirtGeometry&)> lambda) const = 0;
		virtual void RefreshWireDraw() = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IDressedSkinnedShirt* CreateDressedSkinnedShirt(Platform& platform);
	[[nodiscard]] IDressedTrousers* CreateDressedTrousers(Platform& platform);
	[[nodiscard]] IDressedSoles* CreateDressedSoles(Platform& platform);
	[[nodiscard]] IDressedClothShirt* CreateDressedClothShirt(Platform& platform);

	ROCOCO_INTERFACE IDressedTights
	{
		[[nodiscard]] virtual bool IsCreated() const = 0;
		[[nodiscard]] virtual Components::ROID EntityId() const = 0;
		[[nodiscard]] virtual ITightsGeometry* Geometry() = 0;
		virtual void InspectGeometry(Rococo::Function<void(const ITightsGeometry&)> lambda) const = 0;
		[[nodiscard]] virtual const uint8* CoveredBodyTriangles(OUT int32& count) const = 0;
		virtual void Create(const DollDresserBinding& binding, const TightsSettings& settings, const uint8* excludedBodyTriangles = nullptr, int32 excludedCount = 0, bool nudeBodysuit = false, const uint8* hiddenFootTriangles = nullptr, int32 hiddenFootCount = 0) = 0;
		virtual void SetAppearance(const TightsSettings& settings) = 0;
		virtual void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) = 0;
		virtual void Update(Components::ROID bodyId) = 0;
		virtual void Destroy() = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IDressedTights* CreateDressedTights(Platform& platform);

	// Checks whether !shaders/compiled/g.tights.ps can be created and whether the doll's Body section has colour/normal DDS textures
	[[nodiscard]] bool QueryTightsShaderSupport(Platform& platform, const DollDescription& doll, OUT bool& outHasColourTex, OUT bool& outHasNormalTex);

	// Tight-fitting bodywear entity reusing and overlaying the doll body's LOD 0 skinned mesh (rococo.apparel.rendering.garments.cpp)
	ROCOCO_INTERFACE IDressedBodywear
	{
		[[nodiscard]] virtual bool IsCreated() const = 0;
		[[nodiscard]] virtual Components::ROID EntityId() const = 0;
		[[nodiscard]] virtual IBodywearGeometry* Geometry() = 0;
		virtual void InspectGeometry(Rococo::Function<void(const IBodywearGeometry&)> lambda) const = 0;
		[[nodiscard]] virtual const uint8* CoveredBodyTriangles(OUT int32& count) const = 0;
		[[nodiscard]] virtual const uint8* FullyCoveredBodyTriangles(OUT int32& count) const = 0;
		virtual void Create(const DollDresserBinding& binding, const BodywearSettings& settings, bool overTights) = 0;
		virtual void SetAppearance(const BodywearSettings& settings, bool overTights) = 0;
		virtual void SetExcludedNudeTriangles(const uint8* excluded, int32 count) = 0;
		virtual void SetPaintedTriangles(const TriangleColourOverride* overrides, int32 count) = 0;
		virtual void Update(Components::ROID bodyId) = 0;
		virtual void Destroy() = 0;
		[[nodiscard]] virtual Components::ROID AppendageBodysuitEntityId(int32 appendageIndex) const = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IDressedBodywear* CreateDressedBodywear(Platform& platform);

	// Binds the doll's Body colour/normal maps and !shaders/compiled/g.tights.ps onto a single RALMeshSection covering [0, cornerCount) of meshName
	void ApplyTightsShaderSection(Platform& platform, const DollDescription& doll, cstr meshName, int32 cornerCount, bool nudeBodysuit = false);

	// Binds the doll's Body skin shader & textures onto [0, cornerCount) of meshName (for straddling skin-trim triangles)
	void ApplyBodySkinShaderSection(Platform& platform, const DollDescription& doll, cstr meshName, int32 cornerCount);

	// Binds two RALMeshSections on a bodywear mesh: [0, fabricCornerCount) with g.tights.ps (when sheerShader is true), and [fabricCornerCount, skinTrimCornerCount) with the body's skin shader
	void ApplyBodywearShaderSections(Platform& platform, const DollDescription& doll, cstr meshName, bool sheerShader, int32 fabricCornerCount, int32 skinTrimCornerCount, bool nudeBodysuit = false, int32 neckTrimCornerCount = 0, cstr skinSubModel = nullptr);

	// The fabric of a shirt, as the locomotion shirt loads it: the weave shader's flat colour when a weave shader is there, else the wool texture, else a flat colour
	Graphics::MaterialVertexData LoadShirtFabricMaterial(Platform& platform, EShirtWeave weave);

	// Binds the shirt's weave pixel shader, or the plain weave when that weave's shader is not there, when a weave shader is there
	void ApplyShirtWeaveShader(Platform& platform, cstr meshName, EShirtWeave weave);


	// ---- The covered body (rococo.apparel.rendering.covered.cpp) ----

	// Hides the body triangles the garments cover, on a covered mesh of the doll dresser's own, and restores the body's own mesh when nothing is covered
	ROCOCO_INTERFACE IDressedCoveredBody
	{
		// The body entity changed, or the doll was loaded again: forget the saved mesh of the old body
		virtual void Reset() = 0;

		// covered marks the LOD 0 body triangles to hide, in the order BuildCoveredBodySkin takes them, or null when nothing is covered
		virtual void Sync(const DollDresserBinding& binding, const uint8* covered, int32 coveredCount) = 0;

		// Shoe Design: rebuilds the covered mesh with its corners skinned on the CPU by the body's current pose, and drawn without skinning,
		// so the studio shows the posed legs even where the skinned draw would show the bind pose. Sync puts the skinned covered mesh back
		virtual void BakePosedBody(const DollDresserBinding& binding, const uint8* covered, int32 coveredCount) = 0;

		// Puts the body's own mesh back, if the covered mesh is on it
		virtual void Restore(Components::ROID bodyId) = 0;
		virtual void Free() = 0;
	};

	[[nodiscard]] IDressedCoveredBody* CreateDressedCoveredBody(Platform& platform, cstr coveredMeshName);

	// ---- Sole lift and following the doll ----

	struct SoleLiftState
	{
		bool applied = false;
		float lift = 0;
		float lastZ = 0;
	};

	// Raises the body and its appendages by lift metres, without lifting again a body that is still where the last lift left it
	void ApplySoleLift(Components::ROID bodyId, const Components::ROID* appendageIds, int32 appendageCount, float lift, SoleLiftState& state);

	// Gives the garment the doll body's model matrix and scale
	void FollowDollModel(Components::ROID dollBodyId, Components::ROID garmentId);
}
