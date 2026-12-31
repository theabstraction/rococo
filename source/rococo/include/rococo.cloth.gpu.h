// Copyright (c)2026 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#pragma once
#ifndef ROCOCO_CLOTH_GPU_H
# define ROCOCO_CLOTH_GPU_H

#include <rococo.types.h>
#include <rococo.maths.h>

namespace Rococo::Graphics
{
	// One directed incidence entry in a particle's CSR link list (12 bytes, matches cloth.api.hlsl)
	struct GPUClothLinkEntry
	{
		int32 other = -1;
		float restLength = 0.0f;
		float stiffnessScale = 1.0f;
	};

	// Static topology uploaded once when a cloth is loaded
	struct GPUClothTopologyDesc
	{
		int32 particleCount = 0;
		const Maths::Physics::PhysicsParticle* particles = nullptr;

		const int32* stretchOffsets = nullptr;      // particleCount + 1
		const GPUClothLinkEntry* stretchEntries = nullptr;
		int32 stretchEntryCount = 0;

		const int32* shearOffsets = nullptr;        // particleCount + 1, or null if none
		const GPUClothLinkEntry* shearEntries = nullptr;
		int32 shearEntryCount = 0;

		const int32* bendOffsets = nullptr;         // particleCount + 1, or null if none
		const GPUClothLinkEntry* bendEntries = nullptr;
		int32 bendEntryCount = 0;

		const int32* boneOffsets = nullptr;         // particleCount + 1, or null if none (boning band and along-seam chords)
		const GPUClothLinkEntry* boneEntries = nullptr;
		int32 boneEntryCount = 0;

		const Maths::Physics::ParticleTriangle* triangles = nullptr;
		int32 triangleCount = 0;

		const int32* particleTriOffsets = nullptr;  // particleCount + 1
		const int32* particleTris = nullptr;
		int32 particleTriCount = 0;

		const int32* edges = nullptr;               // 2 * edgeCount particle indices
		int32 edgeCount = 0;

		const int32* particleEdgeOffsets = nullptr; // particleCount + 1
		const int32* particleEdges = nullptr;
		int32 particleEdgeCount = 0;
	};

	// Parameters for one Advance call (stepsToRun * substepsPerStep substeps) on the GPU
	struct GPUClothStepDesc
	{
		float substepSeconds = 0.0f;
		float simTimeStart = 0.0f;
		float sinceResetStart = 0.0f;
		int32 stepsToRun = 0;
		int32 substepsPerStep = 0;
		int32 structuralPasses = 1;
		int32 chordSubsteps = 2;
		int32 chordPasses = 2;
		float bendStiffness = 0.35f;
		float boneStiffness = 0.0f;
		int32 bonePasses = 2;
		float damping = 0.3f;
		float friction = 0.35f;
		float maxSpeed = 12.0f;
		float floorHeight = 0.0f;
		float windRampSeconds = 0.8f;
		bool hasFloor = false;
		bool isWindOn = false;
		Maths::Physics::GustingWind wind;
		Maths::Physics::AerodynamicSettings air;
		bool hasPinTargets = false;
		bool hasTethers = false;
		bool hasPartitionPlane = false;
		Vec3 partitionOrigin{ 0, 0, 0 };
		Vec3 partitionNormal{ 0, 1, 0 };
		float partitionGap = 0.0f;
	};

	// Parameters for one-shot GPU project-out (particles + chord passes + final particle pass + optional partition plane)
	struct GPUClothProjectOutDesc
	{
		float searchDepth = 0.08f;
		int32 chordPasses = 4;
		bool hasPartitionPlane = false;
		Vec3 partitionOrigin{ 0, 0, 0 };
		Vec3 partitionNormal{ 0, 1, 0 };
		float partitionGap = 0.0f;
	};

	// One cloth simulation instance owned by a ClothPhysics object on the GPU
	ROCOCO_INTERFACE IGPUClothInstance
	{
		virtual bool UploadTopology(const GPUClothTopologyDesc& desc) = 0;
		virtual void UploadParticles(const Maths::Physics::PhysicsParticle* particles, int32 count) = 0;
		virtual void UploadCapsules(const Maths::Physics::ParticleCapsule* capsules, int32 count) = 0;
		virtual void UploadSdf(const Maths::Physics::ParticleMeshSdfView* sdf) = 0;
		// Returns true if the GPU SDF build compute shaders are loaded and available
		[[nodiscard]] virtual bool CanBuildSdf() const = 0;
		// Builds the narrow-band 3D SDF directly on the GPU into the instance's Texture3D<float> (zero CPU readback)
		virtual bool BuildSdf(const Maths::Physics::ParticleMeshSdfView& meta, const Maths::Physics::ParticleMeshSdfTriangle* triangles, int32 triangleCount) = 0;
		// Returns true if the GPU project-out compute shader is loaded and an SDF is bound
		[[nodiscard]] virtual bool CanProjectOut() const = 0;
		// Projects particles and chords out of the bound 3D SDF on the GPU at rest (zero CPU readback)
		virtual bool ProjectOut(const GPUClothProjectOutDesc& desc) = 0;
		virtual void UploadPinTargets(const Vec3* pinStart, const Vec3* pinTargets, int32 count) = 0;
		virtual void UploadTethers(const Vec3* targets, const float* stiffness, const float* maxDistance, int32 count) = 0;
		virtual void UploadPartitionSides(const int8* sides, int32 count) = 0;

		virtual bool Step(const GPUClothStepDesc& desc) = 0;
		virtual bool ComputeNormals() = 0;

		virtual bool ReadbackParticles(OUT Maths::Physics::PhysicsParticle* dst, int32 count) = 0;
		virtual bool ReadbackNormals(OUT Vec3* dst, int32 count) = 0;

		virtual void Free() = 0;
	};

	// Narrow GPU compute cloth solver interface implemented by the renderer (see dx11.gpu.cloth.cpp)
	ROCOCO_INTERFACE IGPUClothSolver
	{
		[[nodiscard]] virtual bool IsAvailable() = 0;
		[[nodiscard]] virtual IGPUClothInstance* CreateInstance() = 0;
	};
}

#endif
