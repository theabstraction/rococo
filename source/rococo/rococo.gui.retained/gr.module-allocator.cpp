// Copyright (c)2025 Mark Anthony Taylor. Email: mark.anthony.taylor@gmail.com. All rights reserved.
#include <allocators/rococo.allocators.trackers.inl>

#include <allocators/rococo.allocators.dll.inl>

DEFINE_DLL_IALLOCATOR(g_iAllocator)
DEFINE_FACTORY_DLL_IALLOCATOR_AS_BLOCK(g_iAllocator, 128, GuiRetainedModule)

#include <allocators/rococo.allocators.inl>

/* Uncomment for use with deep tracking allocator
*
#include <allocators/rococo.allocators.trackers.inl>

Rococo::Memory::AllocatorLogFlags GetDefaultMetrics()
{
	Rococo::Memory::AllocatorLogFlags flags;
	flags.LogDetailedMetrics = true;
	flags.LogLeaks = true;
	flags.LogOnModuleExit = true;
	return flags;
}

static Rococo::Memory::AllocatorLogFlags moduleLogFlags = GetDefaultMetrics();
*/

Rococo::Memory::AllocatorLogFlags GetDefaultMetrics()
{
	Rococo::Memory::AllocatorLogFlags flags;
	flags.LogDetailedMetrics = true;
	flags.LogLeaks = true;
	flags.LogOnModuleExit = true;
	return flags;
}

static Rococo::Memory::AllocatorLogFlags moduleLogFlags = GetDefaultMetrics();

// The deep tracking allocator walks the call stack with DbgHelp on every allocation, which made GR, and every frame, panel rebuild and self-test that uses it, many times slower:
// -gr-panel-selftest took 176 seconds under Wine with it and 7 without. Set to 1 to find the call site of a GR leak; the tracking allocator still logs the leaks by size on exit
#define DEEP_TRACK_GR_ALLOCATIONS 0

#if DEEP_TRACK_GR_ALLOCATIONS
DeclareAllocator(DeepTrackingAllocator, GuiRetainedModule, g_allocator)
#else
DeclareAllocator(DefaultAllocator, GuiRetainedModule, g_allocator)
#endif
Rococo::Memory::AllocatorMonitor<GuiRetainedModule> monitor; // When the progam terminates this object is cleared up and triggers the allocator log
OVERRIDE_MODULE_ALLOCATORS_WITH_FUNCTOR(g_allocator)