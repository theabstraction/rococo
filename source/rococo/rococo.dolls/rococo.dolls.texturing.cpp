#include <rococo.dolls.h>
#include <rococo.strings.h>

// Section texturing: the choice of pixel shader variant for the maps of a doll section, and where the vertices of a section are in the baked mesh. See the notes in rococo.dolls.h
// The shaders are in source/rococo/dx11.renderer/shaders, doll.g.<maps>[.clip].ps.hlsl, and all include doll.g.api.hlsl, which has the code. The variant files only differ in the macros they define.

namespace Rococo::Dolls::Texturing
{
	// Indexed by (hasNormal ? 1 : 0) + (hasSRMF ? 2 : 0) + (alphaClip ? 4 : 0) + (hasHairTangent ? 8 : 0)
	static const cstr sectionPixelShaders[16] =
	{
		"!shaders/compiled/doll.g.c.ps",
		"!shaders/compiled/doll.g.cn.ps",
		"!shaders/compiled/doll.g.cs.ps",
		"!shaders/compiled/doll.g.cns.ps",
		"!shaders/compiled/doll.g.c.clip.ps",
		"!shaders/compiled/doll.g.cn.clip.ps",
		"!shaders/compiled/doll.g.cs.clip.ps",
		"!shaders/compiled/doll.g.cns.clip.ps",
		"!shaders/compiled/doll.g.c.hair.ps",
		"!shaders/compiled/doll.g.cn.hair.ps",
		"!shaders/compiled/doll.g.cs.hair.ps",
		"!shaders/compiled/doll.g.cns.hair.ps",
		"!shaders/compiled/doll.g.c.clip.hair.ps",
		"!shaders/compiled/doll.g.cn.clip.hair.ps",
		"!shaders/compiled/doll.g.cs.clip.hair.ps",
		"!shaders/compiled/doll.g.cns.clip.hair.ps"
	};

	ROCOCO_DOLLS_API cstr GetSectionPixelShader(const SectionMaps& maps)
	{
		if (!maps.hasColour)
		{
			if (maps.hasNormal || maps.hasSRMF || maps.alphaClip || maps.hasHairTangent)
			{
				Throw(0, "%s: a doll section with a normal map, an SRMF map, alpha clipping or hair shading needs a colour map too", __ROCOCO_FUNCTION__);
			}

			return nullptr;
		}

		int index = (maps.hasNormal ? 1 : 0) + (maps.hasSRMF ? 2 : 0) + (maps.alphaClip ? 4 : 0) + (maps.hasHairTangent ? 8 : 0);
		return sectionPixelShaders[index];
	}

	ROCOCO_DOLLS_API SectionVertexRange GetSectionVertexRange(const Geometry::ILod& lod, int32 sectionIndex)
	{
		int32 nSections = lod.GetSectionCount();
		if (sectionIndex < 0 || sectionIndex >= nSections)
		{
			Throw(0, "%s: section index %d is out of range. The LOD has %d sections", __ROCOCO_FUNCTION__, sectionIndex, nSections);
		}

		// Counted in 64 bits so that a LOD too big for the int32 range throws rather than wraps
		int64 firstVertex = 0;
		for (int32 i = 0; i < sectionIndex; i++)
		{
			firstVertex += 3 * (int64)lod.GetSection(i).GetTriangleArray().nElements;
		}

		int64 vertexCount = 3 * (int64)lod.GetSection(sectionIndex).GetTriangleArray().nElements;

		if (firstVertex + vertexCount > 0x7FFF'FFFFLL)
		{
			Throw(0, "%s: section %d ends at vertex %lld, which is beyond the int32 range", __ROCOCO_FUNCTION__, sectionIndex, firstVertex + vertexCount);
		}

		return SectionVertexRange{ (int32)firstVertex, (int32)vertexCount };
	}
}
