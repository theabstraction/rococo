// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once

// Rococo apparel: the clothing profiler

#include <rococo.apparel.h>
#include <rococo.time.h>

namespace Rococo::Apparel
{
	// ---- Clothing profiler (rococo.apparel.internal.cpp) ----
	// Cheap CPU timers around clothing generation and the per-frame clothing updates, shown in the Profiling section of the Animatrix apparel panel.
	// Slots are a fixed array: adding to one is two clock reads and an add, with no allocation and no strings

	enum class EApparelProfileSlot : int32
	{
		Dresser,                 // The whole doll dresser update of a frame
		DresserMakeGarments,     // MakeChangedGarments: making again the garments whose settings changed
		DresserLayer,            // Layering the shirt with the trousers
		DresserSoles,            // UpdateSoles: heel pose, sole lift and the soles update
		DresserBodyCover,        // Hiding the body triangles the garments cover

		Shirt,                   // Skinned shirt, per frame
		ShirtPose,               // Skinning its control points, and CPU Phong tessellation when that fallback is on
		ShirtUpload,             // GPU Phong control points, or the CPU draw arrays
		ShirtPlacement,          // Following the doll's model matrix
		ShirtGenerate,           // Last build: Create or a mesh rebuild
		ShirtBuildShape,         // geometry->Build
		ShirtBuildMesh,          // RebuildMesh: draw corners into the renderer mesh, and the Phong samples

		LiveShirt,               // Live-physics shirt, per frame
		LiveShirtSimulate,       // Cloth physics
		LiveShirtMesh,           // Normals and the vertex upload
		LiveShirtGenerate,
		LiveShirtBuildShape,
		LiveShirtBuildMesh,

		Trousers,
		TrousersAdvance,         // Advance: skinning, and the wind simulation when the wind is on
		TrousersUpload,
		TrousersPlacement,
		TrousersGenerate,
		TrousersBuildShape,
		TrousersBuildMesh,

		Footwear,                // Soles, shoes, boots and Wellingtons
		FootwearPose,            // CPU skinning of every shoe corner, both sides
		FootwearUpload,          // UpdateDynamicPositionsAndNormals
		FootwearPlacement,
		FootwearGenerate,
		FootwearBuildShape,
		FootwearBuildMesh,

		Tights,                  // Skinned on the GPU: only the placement each frame
		TightsGenerate,
		TightsBuildShape,
		TightsBuildMesh,

		Bodywear,                // Skinned on the GPU: only the placement each frame
		BodywearGenerate,
		BodywearBuildShape,

		Mail,                    // Chainmail and scale mail, per frame
		MailPlacement,           // Binding the sprite textures and following the doll's model matrix
		MailBones,               // CPU skinning: reading the skin matrices of the bones the mail uses. GPU skinning: sharing the body palette
		MailSkin,                // CPU skinning of the sprite vertices and normals. Zero when the mail is skinned on the GPU
		MailCorners,             // Expanding the skinned vertices into triangle corners. Zero when the mail is skinned on the GPU
		MailUpload,              // UpdateDynamicPositionsAndNormals. Zero when the mail is skinned on the GPU

		// ---- Generation, last run: kept until the next run, wherever in the frame or between frames the build happens ----
		GenStudio,               // Garment design studios (shirt, trousers, outfit, tights, bodywear): the whole RebuildIfDirty
		GenStudioDoll,           // Building the studio's doll
		GenStudioGeometry,       // Building the garment geometry of the studio
		GenStudioLayerPose,      // Outfit layering and posing the built garments
		GenStudioMeshes,         // Renderer meshes of the studio's garment layers
		GenStudioBody,           // The body display mesh, with the covered triangles hidden
		GenStudioBones,
		GenStudioHighlight,
		GenShoeStudio,           // Shoe design studio: the whole RebuildIfDirty
		GenShoeStudioDoll,
		GenShoeStudioGeometry,
		GenShoeStudioFootPose,   // Heel, bend and toe seating, posing the shoes and baking the posed body
		GenShoeStudioMeshes,
		GenShoeStudioLeg,
		GenShoeStudioBones,

		GenTrousers,             // ISkinnedTrousersGeometry::Build, end to end
		GenTrousersCollider,     // Body and appendage collider, regions, frame, crotch height
		GenTrousersLegRings,     // Slicing the legs and fitting the leg rings
		GenTrousersPelvisRings,  // Slicing the pelvis and fitting the pelvis rings and waistband
		GenTrousersParticles,    // Particle indices, panels, transition smoothing, pockets
		GenTrousersTriangulate,  // Emitting the panel quads
		GenTrousersOrient,       // Orienting each panel outward
		GenTrousersDrapeSetup,   // Links, physics, colliders and 3D SDF build
		GenTrousersDrapeWeldGrid,// Collider mesh weld, corner normals and spatial hash grid
		GenTrousersDrapeSdfGpu,  // Narrow-band 3D SDF rasterization on GPU compute
		GenTrousersDrapeSdfCpu,  // Narrow-band 3D SDF rasterization on CPU fallback
		GenTrousersDrapeSdfUpload,// Uploading CPU-built 3D SDF texture to GPU
		GenTrousersDrapeLinksLoad,  // Building links, loading physics, capsules and partition plane
		GenTrousersDrapeProjectGpu, // One-shot particle and chord project-out on GPU compute
		GenTrousersDrapeProjectCpu, // One-shot particle and chord project-out on CPU fallback
		GenTrousersSettleGpu,    // The settle frames on GPU compute
		GenTrousersSettleCpu,    // The settle frames on CPU fallback
		GenTrousersSettleReadback, // Reading settled particles back from GPU (or copying on CPU)
		GenTrousersFairing,      // Taubin fairing and mirror symmetry
		GenTrousersUVs,          // Pattern UVs from the settled cloth
		GenTrousersDrawCorners,  // Draw corners, normals, boning and waistband flare
		GenTrousersSkinWeights,  // Transferring skin weights from the body
		GenTrousersCoverage,     // Body triangles the trousers cover
		GenTrousersDrawArrays,   // Smooth and split normals and the draw arrays

		GenShirt,                // Skinned shirt geometry Build, end to end
		GenShirtCollider,
		GenShirtDraft,           // Drafting the shirt pattern and UVs
		GenShirtDrapeSetup,      // Loading physics, colliders, 3D SDF build, pin snap and armhole conform
		GenShirtDrapeWeldGrid,   // Collider mesh weld, corner normals and spatial hash grid
		GenShirtDrapeSdfGpu,     // Narrow-band 3D SDF rasterization on GPU compute
		GenShirtDrapeSdfCpu,     // Narrow-band 3D SDF rasterization on CPU fallback
		GenShirtDrapeSdfUpload,  // Uploading CPU-built 3D SDF texture to GPU
		GenShirtDrapeLoad,       // Loading physics and backstop capsules
		GenShirtBoningBand,      // Building the boning stiffness band and along-seam bone chords
		GenShirtDrapePinSnap,    // Snapping pinned neckline/shoulder loop to collider mesh
		GenShirtDrapeArmholes,   // Conforming armhole band to collider mesh
		GenShirtDrapeProjectGpu, // One-shot particle and chord project-out on GPU compute
		GenShirtDrapeProjectCpu, // One-shot particle and chord project-out on CPU fallback
		GenShirtSettleGpu,       // The settle frames and normals on GPU compute
		GenShirtSettleCpu,       // The settle frames and normals on CPU fallback
		GenShirtSettleReadback,  // Reading settled particles and normals back from GPU (or copying on CPU)
		GenShirtSkinWeights,
		GenShirtFinish,          // Collar, palette, corner tables, edges, leg colliders
		GenShirtDrawArrays,      // Subdivision plan, Phong samples and draw arrays

		GenLiveShirt,
		GenLiveShirtDraft,
		GenLiveShirtFinish,

		GenFootwear,             // Shoe geometry Build, end to end
		GenFootwearFitFeet,
		GenFootwearSoles,
		GenFootwearUppers,       // Uppers, boot shafts and Wellingtons
		GenFootwearFinish,       // Lining, normals, gloss, winding
		GenFootwearSkinning,     // Corner skin weights
		GenFootwearHiddenFeet,   // Foot triangles the shoes hide

		GenTights,
		GenTightsMeasureSkin,    // Measuring, folded skin weights, gathering the body
		GenTightsExtract,        // Covered triangles and waistband edges
		GenTightsBands,          // Top band and boned risers

		GenBodywear,
		GenBodywearMeasureSkin,
		GenBodywearShape,        // Pelvis midline and the V-cut signed distance
		GenBodywearClip,         // Clipping body triangles against the cut
		GenBodywearOverlay,      // Nude overlay, trims and appendages

		BodywearBuildMesh,

		GenMail,                 // Chainmail or scale mail build, end to end, with the armour triangles under which it is hidden
		GenMailPrepare,          // Body skin weights, footwear clip and bone regions
		GenMailOccluders,        // Gathering worn armour triangles and building their spatial hash
		GenMailPlace,            // Sampling the body surface, spacing, armour hiding and writing sprite quads
		GenMailTextures,         // Making the sprite texture array once, or reusing the cached one
		GenMailMesh,             // Renderer mesh and its entity
		GenMailBuffers,          // GPU skinning: mapping doll bones to the body palette. CPU skinning: compact bone palette and posed corner buffers
		GenMailFirstPose,        // The first pose at the end of the build: sharing the body palette, or the first CPU skin and upload

		Count,

		GenFirst = GenStudio     // Slots from GenStudio up to Count are generation slots: their last run is kept. Declared after Count, which would otherwise follow on from GenStudio
	};

	// One row per slot. Per-frame slots give the smoothed milliseconds of a frame; generation slots give the last build
	struct ApparelProfileSnapshot
	{
		float solveMs = 0;       // Smoothed CPU time of the scene update, as the solve figure of the overlay
		float slotMs[(int32)EApparelProfileSlot::Count] = {};     // Smoothed milliseconds a frame, summed over every doll dresser
		float lastMs[(int32)EApparelProfileSlot::Count] = {};     // The last run of a generation slot, or the last frame in which a per-frame slot ran
		int32 lastCalls[(int32)EApparelProfileSlot::Count] = {};  // Times the slot ran in that run or frame
		int32 lastCount[(int32)EApparelProfileSlot::Count] = {};  // Work count recorded for the slot in that run or frame, such as settle frames or collider triangles
	};

	// Starts a frame: clears the frame sums. Call it before the scene update
	ROCOCO_APPAREL_API void BeginApparelProfileFrame();

	// Ends a frame: smooths the slots and records the solve time. Call it after the scene update
	ROCOCO_APPAREL_API void EndApparelProfileFrame(Time::ticks solveTicks);

	ROCOCO_APPAREL_API void GetApparelProfile(OUT ApparelProfileSnapshot& snapshot);

	// Adds the time since construction to a slot. Used through ApparelProfileScope
	ROCOCO_APPAREL_API void AddApparelProfileTime(EApparelProfileSlot slot, Time::ticks elapsed);

	// Adds a work count to a slot, shown beside its time
	ROCOCO_APPAREL_API void AddApparelProfileCount(EApparelProfileSlot slot, int32 count);

	// Starts and ends a generation run: the generation slots of one run are summed, and become the last run when the outermost run ends.
	// A generation slot timed outside any run becomes the last run as soon as it ends
	// Called when a scope starts: outside a run, a generation slot starts its own run, keeping any count added before it
	ROCOCO_APPAREL_API void BeginApparelProfileScope(EApparelProfileSlot slot);
	ROCOCO_APPAREL_API void EndApparelProfileScope(EApparelProfileSlot slot);

	ROCOCO_APPAREL_API void BeginApparelGenerationRun();
	ROCOCO_APPAREL_API void EndApparelGenerationRun();

	// Scopes of the clothing profiler. Each adds its lifetime to its slot, also when the code inside throws
	struct ApparelProfileScope
	{
		EApparelProfileSlot slot;
		Time::ticks start;
		ApparelProfileScope(EApparelProfileSlot _slot) : slot(_slot), start(Time::TickCount()) { BeginApparelProfileScope(slot); }
		~ApparelProfileScope() { AddApparelProfileTime(slot, Time::TickCount() - start); EndApparelProfileScope(slot); }
		ApparelProfileScope(const ApparelProfileScope&) = delete;
		ApparelProfileScope& operator=(const ApparelProfileScope&) = delete;
	};

	// Times consecutive steps of one function: each step runs from the previous mark to this one.
	// Steps that never run cost nothing, and a step left out simply joins the next
	struct ApparelProfilePhase
	{
		Time::ticks mark;
		ApparelProfilePhase() : mark(Time::TickCount()) {}
		void Next(EApparelProfileSlot slot)
		{
			Time::ticks now = Time::TickCount();
			AddApparelProfileTime(slot, now - mark);
			mark = now;
		}
		ApparelProfilePhase(const ApparelProfilePhase&) = delete;
		ApparelProfilePhase& operator=(const ApparelProfilePhase&) = delete;
	};

	// Marks one generation run, such as a studio rebuild or the dresser's making of changed garments
	struct ApparelGenerationRunScope
	{
		ApparelGenerationRunScope() { BeginApparelGenerationRun(); }
		~ApparelGenerationRunScope() { EndApparelGenerationRun(); }
		ApparelGenerationRunScope(const ApparelGenerationRunScope&) = delete;
		ApparelGenerationRunScope& operator=(const ApparelGenerationRunScope&) = delete;
	};
}
