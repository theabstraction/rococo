#pragma once
#include <rococo.types.h>

#ifndef ROCOCO_DOLLS_API
# define ROCOCO_DOLLS_API ROCOCO_API_IMPORT
#endif

namespace Rococo::Dolls
{
	namespace Geometry
	{
		struct Transform
		{
			Quat rotation;
			Vec3 scale;
			Vec3 translation;
		};

		struct Bone
		{
			int boneId;
			int parentBoneId;
			cstr boneName;
			Transform transform;
		};

		struct Influence
		{
			int32 boneId = 0;
			int32 weight = 0;
		};

		struct Triangle
		{
			// Vertex indices
			int32 A;
			int32 B;
			int32 C;
		};

		struct Vertex
		{
			Vec3 position;
			Vec2 uv;
			Vec3 tangent;
			Vec3 bitangent;
			Vec3 normal;
			RGBAb colour;

			enum { MAX_INFLUENCES = 12 };

			Influence influences[MAX_INFLUENCES];
		};

		ROCOCO_INTERFACE ISection
		{
			virtual int32 MaterialIndex() const = 0;
			virtual ArrayInternal<Triangle> GetTriangleArray() const = 0;
		};

		ROCOCO_INTERFACE ILod
		{
			virtual ArrayInternal<Vertex> GetVertexArray() const = 0;
			virtual int32 GetSectionCount() const = 0;
			virtual const ISection& GetSection(int32 index) const = 0;
		};

		ROCOCO_INTERFACE ISubModel
		{
			virtual cstr Name() const = 0;
			virtual int32 GetBoneIndex(cstr boneName) const = 0;
			virtual int32 GetLODCount() const = 0;
			virtual const ILod& Lod(int32 index) const = 0;
			virtual ArrayInternal<Bone> GetBoneArray() const = 0;
		};
	}

	ROCOCO_ID(IdDollModel, int32, 0);

	// The parts of a body that animations are played on separately, so a doll can walk with its legs while its arms and head do something else. See IAnimationMixer in rococo.dolls.skinning.h
	// Slots are an enum rather than names, so a misspelt slot is a compile error and not a silent no-op. Sexy has the same values as Rococo.Dolls.EAnimationSlot (Rococo.sxh).
	// No slot knows any bone name: FullBody always has every bone, and each of the other slots has the subtrees of the root bones a script gives it for the skeleton (IAnimationMixer::SetSlotBones), such as "pelvis" for the LowerBody of MarySue.
	// A bone in the subtrees of several slots belongs to the most specific one, the one with the highest value, so with LowerBody "pelvis", UpperBody "spine_01" and Head "neck_01" the spine is in the UpperBody, and the neck and head are in the Head.
	// A slot that plays nothing shows its fallback slot (GetFallbackSlot): Head shows the UpperBody, and UpperBody and LowerBody show the FullBody, which shows the bind pose.
	enum class EAnimationSlot : int32
	{
		FullBody = 0,
		LowerBody = 1,
		UpperBody = 2,
		Head = 3
	};

	enum { ANIMATION_SLOT_COUNT = 4 };

	// The name of the slot, such as "UpperBody". Throws if the value is not an EAnimationSlot
	[[nodiscard]] ROCOCO_DOLLS_API cstr GetSlotName(EAnimationSlot slot);

	// The slot shown for the bones of the slot when it is playing nothing: UpperBody for the Head, FullBody for the UpperBody and the LowerBody. The FullBody has none and returns FullBody. Throws if the value is not an EAnimationSlot
	[[nodiscard]] ROCOCO_DOLLS_API EAnimationSlot GetFallbackSlot(EAnimationSlot slot);

	// A doll loaded from a .doll.s file has the sub models Body and Face, in that order, and optionally a third, Hair, which is the hair cards of a groom.
	// The Hair has its own skeleton, the chain of bones from the root to the head of the Face, with every vertex bound rigidly to the head, so it is animated as the Face is.
	// The (Hair ...) block of the file has the same layout as (Body ...) and (Face ...). A derived doll has whichever of them CreateFilteredDoll kept
	ROCOCO_INTERFACE IDollModel
	{
		virtual IdDollModel Id() const = 0;
		virtual cstr Name() const = 0;
		virtual int32 SubModelCount() const = 0;
		virtual const Geometry::ISubModel& GetSubModel(int32 index) const = 0;
	};

	// Reversible bind-pose body morph: waist nip (0/4/7/10% with smooth upper/lower transition distances)
	// and upper/lower leg lengthening (0% to 50% each), bulk (body girth in X and Y, 0.75 to 2.0), torso length (torso and arms, 0.75 to 1.25),
	// and arm size (arm cross-section width and lower-to-upper shoulder vertical band, 0.75 to 3.0),
	// with smooth normal recomputation and consistent bone bind translations. Bulk, torso length and arm size leave the head unscaled.
	struct DollMorphSettings
	{
		int32 waistNipPercent = 0;     // 0, 4, 7 or 10 (% horizontal radius reduction at the waist line)
		float waistNipAbove = 0.14f;   // Metres above the waist line where the nip lerp begins (0.02 to 0.30 m)
		float waistNipBelow = 0.12f;   // Metres below the waist line where the nip lerp begins (0.02 to 0.30 m)
		float upperLegLengthen = 0.0f; // 0.0 to 0.50 (0% to 50% hip-to-knee lengthening)
		float lowerLegLengthen = 0.0f; // 0.0 to 50% (0.0 to 0.50 knee-to-ankle lengthening)
		float bulk = 1.0f;             // 0.75 to 2.0: multiplies body girth in X and Y about the torso axis, blended to 1 across the neck so the head is not scaled
		float torsoLength = 1.0f;      // 0.75 to 1.25: lengthens the torso above the pelvis, and the arms along their bones, but not the legs or the head
		float armSize = 1.0f;          // 0.75 to 3.0: widens the arms perpendicular to their bones (not length), and scales the lower-to-upper shoulder band vertically upward
		float headSize = 1.0f;         // 1.0 to 1.2: uniform scale of the head and neck about the base of the neck, blended from 1 at the neck/torso join
		float legSize = 1.0f;          // 0.8 to 1.5: radial scale of the thigh and calf about each leg's bone axis (not length), blended into the pelvis and tapered to 1 at the ankle
		float tShape = 0.0f;           // 0.0 to 0.25: extra sideways width at the shoulders, 0 at and below the waist, fading out above the shoulders so the neck and head keep their width
	};

	// Model-agnostic anatomical landmarks for ApplyDollMorph, taken from the doll's configuration and capsules
	struct DollMorphLandmarks
	{
		cstr bodySubModel = "";
		Vec3 modelForward{ 1, 0, 0 };
		cstr pelvisBone = "";
		cstr leftLeg = "";
		cstr rightLeg = "";
		cstr leftArm = "";
		cstr rightArm = "";
		cstr headChain = "";           // The chain from the base of the neck to the head, root first, such as "neck_01 neck_02 head", or blank to find it from the skeleton
		float waistHeight = 0.0f;
		Vec3 torsoAxis{ 0, 0, 0 };
		bool hasTorsoMeasurement = false;
	};

	ROCOCO_INTERFACE IDollModelSupervisor: IDollModel
	{
		virtual void Free() = 0;
		virtual void ApplyMorph(const DollMorphLandmarks& landmarks, const DollMorphSettings& morph) { UNUSED(landmarks); UNUSED(morph); }
		// A new doll that copies this one as it was before any morph, with the given id and name. The caller keeps it. Throws for a doll that cannot be copied
		virtual IDollModelSupervisor* CloneUnmorphed(IdDollModel cloneId, cstr cloneName) { UNUSED(cloneId); UNUSED(cloneName); Throw(0, "This doll cannot be copied"); }
	};

	// How LoadFromPingPath obtained an asset. See the loaders below.
	enum class CacheOutcome
	{
		AlreadyLoaded,   // The loader already held the asset, nothing was read
		LoadedBinary,    // The binary cache was current, so the s-expression file was not parsed
		BuiltBinary,     // The binary cache was missing, stale or unusable, so the s-expression file was parsed and the binary cache was written
		TextOnly         // The s-expression file was parsed, but the binary cache could not be written. The load still succeeded
	};

	// What CreateFilteredDoll keeps of a doll, such as just the arms and legs, for a first person view in which the player sees their own limbs but the GPU does not draw the head and chest
	struct FilteredDollSpec
	{
		// The bones whose subtrees are kept, such as clavicle_l, clavicle_r, thigh_l and thigh_r for the arms and legs of MarySue. Every name has to be a bone of some sub model of the doll, so a misspelt name is rejected, but a sub model that lacks the bone is fine: it has nothing to keep for it. There has to be at least one
		ArrayInternal<cstr> keepRootBones { nullptr, 0 };

		// The bones whose subtrees are cut out of the kept subtrees, such as spine_03 to keep the pelvis and lower torso but not the chest, neck and head. A root may be kept again under a culled bone, as clavicle_l is under spine_03.
		// Whether a bone is kept is decided by the nearest bone, among itself and its ancestors, that is in either list: kept if it is in keepRootBones, culled if it is in cullRootBones, and culled if neither list has any of them.
		// Every name has to be a bone of some sub model of the doll, and no bone may be in both lists. May be empty
		ArrayInternal<cstr> cullRootBones { nullptr, 0 };

		// The sub models that are dropped altogether, such as Face. Every name has to be that of a sub model of the doll, and at least one sub model has to be left.
		// A sub model that the filter leaves with no triangles in LOD0, such as the Hair, which only has the bones from the root to the head, when the spec keeps the limbs, is left out of the derived doll, so it need not be listed here
		ArrayInternal<cstr> dropSubModels { nullptr, 0 };

		// A vertex scores the fraction of its influence weight that is on the kept bones, from 0 to 1.
		// A triangle is kept when the average score of its three vertices is at least the threshold, so 0.5 cuts the seams at the shoulders and hips about half way across the blend between torso and limb.
		// Lower thresholds keep more of the torso around the seams. The threshold has to be in the range [0, 1]
		float weightThreshold = 0.5f;

		// Closes the holes the cut leaves, such as the tops of the thighs, so that a mesh drawn with back faces culled is not seen through. A hole is a loop of edges that the kept triangles use once,
		// at least one of which two source triangles shared, so holes the source doll already had, such as MarySue's neck, are closed only where the cut meets them. Edges are matched by vertex position, not index, so UV seams do not count as holes.
		// A loop is closed by a fan of triangles from its centroid, wound as the kept triangles are, with a flat normal, the UV of one vertex of the loop, and the skin weights of the loop vertices, averaged at the centroid
		bool capCuts = true;
	};

	// Creates a doll from the source doll that has only the triangles of the bones that the spec keeps. The caller owns the result and has to call Free() on it. The source doll is not changed and may be freed first.
	//  - The skeleton of every sub model that is kept is copied unchanged: the same bones, in the same order, with the same names, parents and bind transforms, so animations, portfolios and bone indices work as they do for the source doll.
	//  - Every LOD of a kept sub model keeps the triangles that pass the weight threshold, and the vertices they use, in their original order. The triangles are re-indexed to the kept vertices. Vertices keep all their influences, including those on bones whose own triangles were dropped, so the seams skin as before.
	//  - If spec.capCuts is set, the cap vertices follow the kept vertices, and the cap triangles of a hole follow the kept triangles of the section of the first edge of the hole. Without it nothing is added to the source's vertices and triangles.
	//  - Sections are kept, even if they lose all their triangles, so section indices, and so section textures, are the same as those of the source doll.
	//  - A sub model that is not dropped by name, but whose LOD0 has no triangles of the kept bones left, is left out of the derived doll, so the derived doll can have fewer sub models than the source. The sub models that are left keep their source order.
	// Throws if the spec is invalid, if a kept or culled root bone is in no sub model of the doll, or if no sub model has any triangles of the kept bones left
	[[nodiscard]] ROCOCO_DOLLS_API IDollModelSupervisor* CreateFilteredDoll(const IDollModel& source, IdDollModel id, cstr name, const FilteredDollSpec& spec);

	ROCOCO_INTERFACE IDollLoader
	{
		virtual IDollModel& LoadFromSExprString(fstring s_expression, cstr sourceName, Rococo::Function<void (const IDollModel&)> onLoad) = 0;

		// Loads the doll in the file with the given ping path, using the binary cache, keyed by the ping path. The ping path should have the form of those passed to IInstallation::LoadResource, and should end in '.doll.s'
		// The binary is the sibling of the source file, with the final 's' of the extension replaced by 'bin': 'models/MarySue.doll.s' is cached in 'models/MarySue.doll.bin'.
		// If the binary exists, is no older than the source, and was made from the source as it is now (same length and write time), the binary is loaded and the source file is not parsed.
		// Otherwise the source is parsed and the binary is rewritten. A binary that fails validation is treated as missing. Failure to write the binary does not fail the load.
		// A doll previously loaded with the same ping path is returned without reading anything, and onLoad is not called. onLoad is called once for new dolls, before they are cached, as for LoadFromSExprString.
		// Throws if the source cannot be read or parsed, and nothing is cached for it. The optional outcome receives how the doll was obtained
		virtual IDollModel& LoadFromPingPath(cstr pingPath, IO::IInstallation& installation, int64 maxSourceLength, Rococo::Function<void(const IDollModel&)> onLoad, CacheOutcome* outcome = nullptr) = 0;

		// Attempts to find the model with the given id. If zero is supplied, returns nullptr. 
		// Otherwise returns the doll, throwing if the id is out of bounds altogether
		virtual IDollModel* Find(IdDollModel id) = 0;

		// Attempts to find the model with the given source name. If blank is supplied, throws
		// Otherwise returns the doll or null if no match
		virtual IDollModel* Find(cstr sourceName) = 0;

		// Derives a doll from the doll with the source id using CreateFilteredDoll, and keeps it under the derived name, which has to differ from the names of the other dolls, as it is the name Find and the doll house use.
		// If a doll already has the derived name it is returned and onLoad is not called, as for the other loaders, so scripts can run again. The derived doll has no source file and no binary cache.
		// onLoad is called once for a new doll, before it is kept, and if it throws then nothing is kept. Throws if the source id is invalid or the spec is rejected by CreateFilteredDoll
		virtual IDollModel& DeriveFilteredDoll(IdDollModel sourceId, cstr derivedName, const FilteredDollSpec& spec, Rococo::Function<void(const IDollModel&)> onLoad) = 0;

		// Applies a reversible bind-pose morph to the loaded doll model (always computed from its unmorphed snapshot).
		virtual void ApplyDollMorph(IdDollModel id, const DollMorphLandmarks& landmarks, const DollMorphSettings& morph) = 0;

		// Copies the doll with the source id as it was before any morph, and keeps the copy under cloneName, which has to differ from the names of the other dolls.
		// If a doll already has the clone name it is returned and onLoad is not called. onLoad is called once for a new copy, before it is kept, and if it throws then nothing is kept.
		// The copy has no source file and no binary cache. Throws if the source id is invalid or the source cannot be copied
		virtual IDollModel& CloneUnmorphedDoll(IdDollModel sourceId, cstr cloneName, Rococo::Function<void(const IDollModel&)> onLoad) = 0;
	};

	ROCOCO_INTERFACE IDollLoaderSupervisor : IDollLoader
	{
		virtual void Free() = 0;
	};

	ROCOCO_DOLLS_API IDollLoaderSupervisor* CreateDollLoader();

	namespace Animation
	{
		// A key of a bone channel. Local space, like Geometry::Transform in the doll: position in metres relative to the parent bone, rotation as a unit quaternion
		struct Frame
		{
			Vec3 position;
			Quat rotation;
			Vec3 scale;
		};
	}

	// The keys of one bone of the doll skeleton. Bones are matched to the doll by name, exactly, so they use the same (lower case) names.
	ROCOCO_INTERFACE IDollBoneChannel
	{
		virtual cstr BoneName() const = 0;

		// The keys of the channel. The array has one of three lengths:
		//   0: the bone is not animated, use its bind transform in the doll
		//   1: the bone is constant, the single key applies to every frame of the animation
		//   IDollAnimation::FrameCount(): the key for each frame in order
		virtual ArrayInternal<Animation::Frame> GetFrameArray() const = 0;
	};

	ROCOCO_ID(IdDollAnimation, int32, 0);

	ROCOCO_INTERFACE IDollAnimation
	{
		virtual IdDollAnimation Id() const = 0;

		// The source name supplied to the loader
		virtual cstr Name() const = 0;

		// The sequence name authored in the file, i.e (Name BPA_AS_DiscoDance)
		virtual cstr SequenceName() const = 0;

		// The length of the animation in seconds. Always > 0
		virtual float Duration() const = 0;

		// Frames per second. Frame i is at i / FramesPerSecond() seconds. Zero for an animation of a single frame.
		virtual float FramesPerSecond() const = 0;

		// The number of frames in the animation. Always >= 1
		virtual int32 FrameCount() const = 0;

		// The number of bone channels. Channels are in file order
		virtual int32 ChannelCount() const = 0;
		virtual const IDollBoneChannel& GetChannel(int32 index) const = 0;

		// Returns the channel for the bone name, or nullptr if the animation does not have the bone. The match is exact.
		virtual const IDollBoneChannel* FindChannel(cstr boneName) const = 0;
	};

	ROCOCO_INTERFACE IDollAnimationSupervisor : IDollAnimation
	{
		virtual void Free() = 0;
	};

	ROCOCO_INTERFACE IDollAnimationLoader
	{
		// Loads (Sexy.DollAnimation ...). Loading a sourceName that was already loaded returns the cached animation. onLoad is called once for new animations, before they are cached.
		// Throws on malformed files, and nothing is cached for them.
		virtual IDollAnimation& LoadFromSExprString(fstring s_expression, cstr sourceName, Rococo::Function<void(const IDollAnimation&)> onLoad) = 0;

		// As IDollLoader::LoadFromPingPath, for '.anim.s' files, cached in the sibling '.anim.bin'
		virtual IDollAnimation& LoadFromPingPath(cstr pingPath, IO::IInstallation& installation, int64 maxSourceLength, Rococo::Function<void(const IDollAnimation&)> onLoad, CacheOutcome* outcome = nullptr) = 0;

		// Attempts to find the animation with the given id. If zero is supplied, returns nullptr. 
		// Otherwise returns the animation, throwing if the id is out of bounds altogether
		virtual IDollAnimation* Find(IdDollAnimation id) = 0;

		// Attempts to find the animation with the given source name. If blank is supplied, throws
		// Otherwise returns the animation or null if no match
		virtual IDollAnimation* Find(cstr sourceName) = 0;
	};

	ROCOCO_INTERFACE IDollAnimationLoaderSupervisor : IDollAnimationLoader
	{
		virtual void Free() = 0;
	};

	ROCOCO_DOLLS_API IDollAnimationLoaderSupervisor* CreateDollAnimationLoader();

	// ---- Animation portfolios ----
	//
	// A portfolio is a named collection of animations that were made for one rig (skeleton), looked up by a short name such as "disco".
	// Scripts and game code can then ask an entity to play "disco" without knowing where the animation file is.
	//
	// The rig of a portfolio is identified by the names of its bones. The names are compared exactly (case sensitive, as animations are matched to bones, and doll bone names are lower case) and in no particular order,
	// so a RigSignature is the same for two skeletons if they have the same set of bone names (and, up to hash collisions, only if. The portfolio keeps the names and uses them, not the hash, to decide compatibility).
	//
	// Compatibility rules:
	//  - An animation can be added to a portfolio if every channel of the animation that has keys (a constant channel has one key) names a bone of the portfolio's rig, and at least one does.
	//    Channels without keys are ignored, as they use the bind pose. This rejects an animation made for another skeleton at the time it is added, rather than when it is played.
	//  - A skeleton can use a portfolio with RigMatch::Exact if its bone names are the same set as the portfolio's rig, and with RigMatch::Partial if it shares at least one bone name with the rig.
	//    Partial is for sub models that carry a few of the bones of the portfolio's rig, like the face of MarySue, which shares 32 bones of its 875 with the 342 bones of her body.
	//    The animation then drives the shared bones, and the rest stay at the bind pose. Partial is explicit, so that binding a portfolio to the wrong kind of skeleton by mistake still fails.

	// Identifies a rig by its bone names. The hash is of the sorted names.
	struct RigSignature
	{
		uint64 hash;
		int32 boneCount;
	};

	// Two signatures are equal if both the hash and the bone count are equal
	[[nodiscard]] ROCOCO_DOLLS_API bool operator == (const RigSignature& a, const RigSignature& b);

	// Computes the signature of a skeleton. Throws if a bone has no name, or two bones have the same name. A skeleton with no bones has a valid signature
	[[nodiscard]] ROCOCO_DOLLS_API RigSignature ComputeRigSignature(ArrayInternal<Geometry::Bone> bones);

	enum class RigMatch : int32
	{
		Exact,   // The skeleton has precisely the bone names of the portfolio's rig
		Partial  // The skeleton has at least one bone name of the portfolio's rig
	};

	// The result of comparing a skeleton with the rig of a portfolio
	struct RigCompatibility
	{
		int32 portfolioBones; // The number of bones in the portfolio's rig
		int32 targetBones;    // The number of bones in the skeleton that was compared
		int32 sharedBones;    // The number of bone names in both
		bool isExact;         // True if the two have the same set of bone names, i.e shared == portfolioBones == targetBones
	};

	ROCOCO_INTERFACE IAnimationPortfolio
	{
		// The name supplied when the portfolio was created
		[[nodiscard]] virtual cstr Name() const = 0;

		// The signature of the portfolio's rig
		[[nodiscard]] virtual RigSignature Rig() const = 0;

		// Adds the animation under the short name. The match of short names is exact (case sensitive).
		// Throws if the name is blank, if the name is already used in the portfolio (even for the same animation), or if the animation is not compatible with the rig.
		// The animation is not copied, and has to outlive the portfolio. Animations live as long as their loader.
		virtual void Add(cstr shortName, const IDollAnimation& animation) = 0;

		// The number of animations. They are indexed in the order they were added
		[[nodiscard]] virtual int32 Count() const = 0;

		// Throw if the index is out of range
		[[nodiscard]] virtual cstr ShortName(int32 index) const = 0;
		[[nodiscard]] virtual const IDollAnimation& Animation(int32 index) const = 0;

		// Returns the animation with the short name, or nullptr if there is none. Throws if the name is blank
		[[nodiscard]] virtual const IDollAnimation* Find(cstr shortName) const = 0;

		// Returns the animation with the short name. Throws if there is none, listing the names that the portfolio does have
		[[nodiscard]] virtual const IDollAnimation& Get(cstr shortName) const = 0;

		// Compares the bone names of a skeleton with the portfolio's rig
		[[nodiscard]] virtual RigCompatibility Compare(ArrayInternal<Geometry::Bone> bones) const = 0;

		// Throws if the skeleton cannot use the portfolio under the match rule. The message gives the counts of the rig, the skeleton, and the bones in common
		virtual void ThrowIfIncompatible(ArrayInternal<Geometry::Bone> bones, RigMatch match) const = 0;
	};

	// Owns portfolios, finding them by name
	ROCOCO_INTERFACE IAnimationPortfolioLibrary
	{
		// Creates an empty portfolio for the rig defined by the bones of a skeleton. The name must not be blank and must not be in use (case sensitive).
		// The rig is copied. The portfolio lives as long as the library. Throws if the bones are not a valid rig: there must be at least one, and see ComputeRigSignature.
		virtual IAnimationPortfolio& Create(cstr name, ArrayInternal<Geometry::Bone> rigBones) = 0;

		// Finds the portfolio with the name, or returns nullptr if there is none. Throws if the name is blank
		[[nodiscard]] virtual IAnimationPortfolio* Find(cstr name) = 0;

		// The number of portfolios. They are indexed in the order they were created
		[[nodiscard]] virtual int32 Count() const = 0;

		// Throws if the index is out of range
		[[nodiscard]] virtual IAnimationPortfolio& Get(int32 index) = 0;
	};

	ROCOCO_INTERFACE IAnimationPortfolioLibrarySupervisor : IAnimationPortfolioLibrary
	{
		virtual void Free() = 0;
	};

	[[nodiscard]] ROCOCO_DOLLS_API IAnimationPortfolioLibrarySupervisor* CreateAnimationPortfolioLibrary();

	// ---- Section texturing ----
	//
	// Each section of a doll LOD can be given its own textures: a colour map, a tangent space normal map, and an SRMF data map (specular, roughness, metallic and one more channel, linear, not sRGB).
	// The doll house draws a textured section with the G-buffer pixel shader variant that matches the maps it has, chosen on the CPU, so a section without a normal map never samples one or builds a tangent frame,
	// and a section without an SRMF map never samples one. Sections without maps keep the default doll shading.
	namespace Texturing
	{
		// The maps a section has. Normal, SRMF and alpha clipping all work on the colour map, so they need one
		struct SectionMaps
		{
			bool hasColour = false;
			bool hasNormal = false;
			bool hasSRMF = false;

			// Pixels with colour map alpha under one half are discarded, for alpha tested cards such as eyelashes
			bool alphaClip = false;

			// Hair shading: a strand direction map gives the direction of the hair, which the final pass lights with an anisotropic sheen. See IDollHouse.SetSectionHairShading
			bool hasHairTangent = false;
		};

		// Returns the ping path of the compiled G-buffer pixel shader variant for the maps, such as !shaders/compiled/doll.g.cn.ps for colour and normal maps.
		// Returns nullptr if there are no maps, as the section then keeps the default doll shading. Throws if there is a normal map, an SRMF map, alpha clipping or hair shading without a colour map.
		// The hair shading variants are named doll.g.<maps>[.clip].hair.ps
		[[nodiscard]] ROCOCO_DOLLS_API cstr GetSectionPixelShader(const SectionMaps& maps);

		struct SectionVertexRange
		{
			int32 firstVertex;
			int32 vertexCount;
		};

		// The doll house bakes the triangles of a LOD into a mesh section by section, in section order, with three vertices per triangle.
		// This returns the vertices of the mesh that belong to the section. Throws if the section index is out of range, or the LOD has more vertices than an int32 counts
		[[nodiscard]] ROCOCO_DOLLS_API SectionVertexRange GetSectionVertexRange(const Geometry::ILod& lod, int32 sectionIndex);
	}
}
