#include <rococo.audio.h>
#include <rococo.allocators.h>
#include "rococo.audio.internal.h"

#include <new>

using namespace Rococo;
using namespace Rococo::Memory;

namespace Rococo::Audio
{
	void FreeAudioAllocator();

	void* AudioAllocWithNoThrow(size_t nBytes)
	{
		return operator new(nBytes, ::std::nothrow_t());
	}

	void AudioFreeMemory(void* buffer)
	{
		return operator delete(buffer);
	}

	void* AudioAlignedAlloc(size_t nBytes, int32 alignment)
	{
		return Rococo::Memory::AlignedAlloc(nBytes, alignment, AudioAllocWithNoThrow);
	}

	void AudioAlignedFree(void* buffer)
	{
		Rococo::Memory::AlignedFree(buffer, AudioFreeMemory);
	}
}

#include <allocators/rococo.allocators.dll.inl>


DEFINE_DLL_IALLOCATOR(audioAllocator)
DEFINE_FACTORY_DLL_IALLOCATOR_AS_BLOCK(audioAllocator, 128, Audio)

#include <allocators/rococo.allocators.inl>

// Audio allocates from the streaming and loader threads, so a tracking allocator is the wrong default here.
// The DLL factory above is already a block allocator; DefaultAllocator only records totals, with no per-block map.
DeclareAllocator(DefaultAllocator, AudioModule, g_allocator)
Rococo::Memory::AllocatorMonitor<AudioModule> monitor; // When the progam terminates this object is cleared up and triggers the allocator log
OVERRIDE_MODULE_ALLOCATORS_WITH_FUNCTOR(g_allocator)

#define OGG_MEMORY_API_REQUIRED
#include <ogg/os_types.h>

#include <stdint.h>
#include <string.h>

namespace Rococo::Audio::Internal
{
	// Every block handed to libogg/libvorbis carries its payload size in a header, so that OggRealloc knows how many bytes it may copy from the old block.
	// 16 bytes keeps the payload as aligned as the block that operator new returned
	enum { OGG_BLOCK_HEADER = 16 };

	void* OggAlloc(size_t nBytes)
	{
		if (nBytes > SIZE_MAX - OGG_BLOCK_HEADER)
		{
			return nullptr;
		}

		uint8* block = (uint8*)AudioAllocWithNoThrow(nBytes + OGG_BLOCK_HEADER);
		if (!block)
		{
			return nullptr;
		}

		*(size_t*)block = nBytes;
		return block + OGG_BLOCK_HEADER;
	}

	void OggFree(void* buffer)
	{
		if (buffer)
		{
			AudioFreeMemory((uint8*)buffer - OGG_BLOCK_HEADER);
		}
	}

	static size_t OggPayloadSize(const void* buffer)
	{
		return *(const size_t*)((const uint8*)buffer - OGG_BLOCK_HEADER);
	}

	void* OggCalloc(size_t nItems, size_t sizeofEachItem)
	{
		if (sizeofEachItem != 0 && nItems > SIZE_MAX / sizeofEachItem)
		{
			return nullptr;
		}

		size_t totalBytes = nItems * sizeofEachItem;
		void* buffer = OggAlloc(totalBytes);
		if (buffer)
		{
			memset(buffer, 0, totalBytes);
		}
		return buffer;
	}

	void* OggRealloc(void* existingBuffer, size_t nBytes)
	{
		if (!existingBuffer)
		{
			return OggAlloc(nBytes);
		}

		void* result = OggAlloc(nBytes);
		if (!result)
		{
			// Allocation failed. As with realloc the existing buffer stays valid and is not freed
			return nullptr;
		}

		// Copy what the old block holds, or what fits in the new one when shrinking
		size_t oldBytes = OggPayloadSize(existingBuffer);
		memcpy(result, existingBuffer, oldBytes < nBytes ? oldBytes : nBytes);
		OggFree(existingBuffer);
		return result;
	}
}

namespace Rococo::Audio
{
	void InitOggMemoryHandlers()
	{
		OggSetAllocators(Internal::OggAlloc, Internal::OggCalloc, Internal::OggRealloc, Internal::OggFree);
	}
}