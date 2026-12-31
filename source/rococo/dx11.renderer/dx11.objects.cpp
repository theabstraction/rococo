#include "dx11.renderer.h"
#include "rococo.renderer.h"
#include "dx11helpers.inl"

namespace ANON
{
   D3D11_INPUT_ELEMENT_DESC objectVertexDesc[] =
   {
      { "position",	0, DXGI_FORMAT_R32G32B32_FLOAT,	0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      { "normal",	0, DXGI_FORMAT_R32G32B32_FLOAT,	0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	  { "texcoord",	0, DXGI_FORMAT_R32G32_FLOAT,    0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      { "color",	0, DXGI_FORMAT_R8G8B8A8_UNORM,	0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      { "texcoord",	1, DXGI_FORMAT_R32G32B32_FLOAT,	0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
   };

   D3D11_INPUT_ELEMENT_DESC skyVertexDesc[] = 
   {
		{ "position", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 }
   };

   D3D11_INPUT_ELEMENT_DESC skinnedObjectVertexDesc[] =
   {
	  { "position",	0, DXGI_FORMAT_R32G32B32_FLOAT,	0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	  { "normal",	0, DXGI_FORMAT_R32G32B32_FLOAT,	0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	  { "texcoord",	0, DXGI_FORMAT_R32G32_FLOAT,    0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	  { "color",	0, DXGI_FORMAT_R8G8B8A8_UNORM,	0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	  { "texcoord",	1, DXGI_FORMAT_R32G32B32_FLOAT,	0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	  // Stream 1 is Rococo::Graphics::BoneWeights, 16 bytes
	  { "blendindices",	0, DXGI_FORMAT_R16G16B16A16_UINT,	1, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	  { "blendweight",	0, DXGI_FORMAT_R16G16B16A16_UNORM,	1, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
   };

   D3D11_INPUT_ELEMENT_DESC phongObjectVertexDesc[] =
   {
	  { "position",	0, DXGI_FORMAT_R32G32B32_FLOAT,	0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	  { "normal",	0, DXGI_FORMAT_R32G32B32_FLOAT,	0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	  { "texcoord",	0, DXGI_FORMAT_R32G32_FLOAT,	0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	  { "color",	0, DXGI_FORMAT_R8G8B8A8_UNORM,	0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	  { "texcoord",	1, DXGI_FORMAT_R32G32B32_FLOAT,	0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	  // Stream 1 is Rococo::Graphics::PhongSampleVertex, 24 bytes
	  { "blendindices",	0, DXGI_FORMAT_R32G32B32_UINT,	1, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	  { "texcoord",	2, DXGI_FORMAT_R32G32B32_FLOAT,	1, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
   };
}

namespace Rococo
{
   namespace DX11
   {
	   const D3D11_INPUT_ELEMENT_DESC* const GetSkinnedObjectVertexDesc()
	   {
		   return ANON::skinnedObjectVertexDesc;
	   }

	   const uint32 NumberOfSkinnedObjectVertexElements()
	   {
		   static_assert(sizeof(ANON::skinnedObjectVertexDesc) / sizeof(D3D11_INPUT_ELEMENT_DESC) == 7, "Vertex data was not 7 fields");
		   static_assert(sizeof(Rococo::Graphics::BoneWeights) == 16, "Bone weights were not 16 bytes wide");
		   return sizeof(ANON::skinnedObjectVertexDesc) / sizeof(D3D11_INPUT_ELEMENT_DESC);
	   }

	   const D3D11_INPUT_ELEMENT_DESC* GetPhongObjectVertexDesc()
	   {
		   return ANON::phongObjectVertexDesc;
	   }

	   uint32 NumberOfPhongObjectVertexElements()
	   {
		   static_assert(sizeof(ANON::phongObjectVertexDesc) / sizeof(D3D11_INPUT_ELEMENT_DESC) == 7, "Phong vertex data was not 7 fields");
		   static_assert(sizeof(Rococo::Graphics::PhongSampleVertex) == 24, "Phong sample vertex was not 24 bytes wide");
		   return sizeof(ANON::phongObjectVertexDesc) / sizeof(D3D11_INPUT_ELEMENT_DESC);
	   }

      const D3D11_INPUT_ELEMENT_DESC* const GetObjectVertexDesc()
      {
         static_assert(sizeof(Rococo::Graphics::ObjectVertex) == 48, "Gui vertex data was not 44 bytes wide");
         return ANON::objectVertexDesc;
      }

      const uint32 NumberOfObjectVertexElements()
      {
         static_assert(sizeof(ANON::objectVertexDesc) / sizeof(D3D11_INPUT_ELEMENT_DESC) == 5, "Vertex data was not 5 fields");
         return sizeof(ANON::objectVertexDesc) / sizeof(D3D11_INPUT_ELEMENT_DESC);
      }

	  const D3D11_INPUT_ELEMENT_DESC* const GetSkyVertexDesc()
	  {
		  static_assert(sizeof(Rococo::Graphics::SkyVertex) == 12, "Sky vertex data was not 16 bytes wide");
		  return ANON::skyVertexDesc;
	  }

	  const uint32 NumberOfSkyVertexElements()
	  {
		  static_assert(sizeof(ANON::skyVertexDesc) / sizeof(D3D11_INPUT_ELEMENT_DESC) == 1, "Sky Vertex data was not 1 field");
		  return sizeof(ANON::skyVertexDesc) / sizeof(D3D11_INPUT_ELEMENT_DESC);
	  }

      ID3D11RasterizerState* CreateObjectRasterizer(ID3D11Device& device)
      {
         D3D11_RASTERIZER_DESC objRenderingDesc;
         objRenderingDesc.FillMode = D3D11_FILL_SOLID;
         objRenderingDesc.CullMode = D3D11_CULL_BACK;
         objRenderingDesc.FrontCounterClockwise = FALSE;
         objRenderingDesc.DepthBias = 0;
         objRenderingDesc.DepthBiasClamp = 0.0f;
         objRenderingDesc.SlopeScaledDepthBias = 0.0f;
         objRenderingDesc.DepthClipEnable = TRUE;
         objRenderingDesc.ScissorEnable = FALSE;
         objRenderingDesc.MultisampleEnable = FALSE;

         ID3D11RasterizerState* rs = nullptr;
         VALIDATEDX11(device.CreateRasterizerState(&objRenderingDesc, &rs));
         NameDX11Object(rs, "ObjectRasterizer");
         return rs;
      }

	  // The object rasterizer without back face culling, for two sided mesh sections such as hair cards, see RAL::RALMeshSection::isTwoSided.
	  // Its description can match that of the sky rasterizer, and D3D11 returns the existing state object, with its reference count raised, when a state with the same description is created again.
	  // So it may be the sky's state object. Each holder releases its own reference, which is safe, but the object is not given a debug name here, as that could rename the sky rasterizer
	  ID3D11RasterizerState* CreateTwoSidedObjectRasterizer(ID3D11Device& device)
	  {
		  D3D11_RASTERIZER_DESC rd;
		  rd.FillMode = D3D11_FILL_SOLID;
		  rd.CullMode = D3D11_CULL_NONE;
		  rd.FrontCounterClockwise = FALSE; // As for the object rasterizer, so SV_IsFrontFace is true for the faces that the object rasterizer draws
		  rd.DepthBias = 0;
		  rd.DepthBiasClamp = 0.0f;
		  rd.SlopeScaledDepthBias = 0.0f;
		  rd.DepthClipEnable = TRUE;
		  rd.ScissorEnable = FALSE;
		  rd.MultisampleEnable = FALSE;
		  rd.AntialiasedLineEnable = FALSE;

		  ID3D11RasterizerState* rs = nullptr;
		  VALIDATEDX11(device.CreateRasterizerState(&rd, &rs));
		  return rs;
	  }

	  // The rasterizer of the shadow pass with a raster depth bias. See ShadowSettings in rococo.renderer.types.h.
	  // The two sided rasterizer does not cull, for two sided alpha clipped sections such as hair cards, see RAL::RALMeshSection::isAlphaClipped. Its description can match that of the two sided object rasterizer,
	  // when the biases are 0, and D3D11 then returns that state object with its reference count raised, so it is not given a debug name, which would rename the other
	  ID3D11RasterizerState* CreateShadowRasterizer(ID3D11Device& device, int32 depthBias, float slopeScaledBias, float depthBiasClamp, bool isTwoSided)
	  {
		  D3D11_RASTERIZER_DESC rd;
		  rd.FillMode = D3D11_FILL_SOLID;
		  rd.CullMode = isTwoSided ? D3D11_CULL_NONE : D3D11_CULL_FRONT; // The back faces, from the light, are drawn, so the lit faces of closed casters are not compared with themselves
		  rd.FrontCounterClockwise = FALSE;
		  rd.DepthBias = depthBias;
		  rd.DepthBiasClamp = depthBiasClamp;
		  rd.SlopeScaledDepthBias = slopeScaledBias;
		  rd.DepthClipEnable = TRUE;
		  rd.ScissorEnable = FALSE;
		  rd.MultisampleEnable = FALSE;
		  rd.AntialiasedLineEnable = FALSE;

		  ID3D11RasterizerState* rs = nullptr;
		  VALIDATEDX11(device.CreateRasterizerState(&rd, &rs));
		  if (!isTwoSided)
		  {
			  NameDX11Object(rs, "ShadowRasterizer");
		  }
		  return rs;
	  }

	  ID3D11RasterizerState* CreateShadowRasterizer(ID3D11Device& device)
	  {
		  D3D11_RASTERIZER_DESC rd;
		  rd.FillMode = D3D11_FILL_SOLID;
		  rd.CullMode = D3D11_CULL_FRONT;
		  rd.FrontCounterClockwise = FALSE;
		  rd.DepthBias = 0;
		  rd.DepthBiasClamp = 0.0f;
		  rd.SlopeScaledDepthBias = 0.0f;
		  rd.DepthClipEnable = TRUE;
		  rd.ScissorEnable = FALSE;
		  rd.MultisampleEnable = FALSE;

		  ID3D11RasterizerState* rs = nullptr;
		  VALIDATEDX11(device.CreateRasterizerState(&rd, &rs));
		  NameDX11Object(rs, "ShadowRasterizer");
		  return rs;
	  }

	  ID3D11RasterizerState* CreateSkyRasterizer(ID3D11Device& device)
	  {
		  D3D11_RASTERIZER_DESC rd;
		  rd.FillMode = D3D11_FILL_SOLID;
		  rd.CullMode = D3D11_CULL_NONE;
		  rd.FrontCounterClockwise = FALSE;
		  rd.DepthBias = 0;
		  rd.DepthBiasClamp = 0.0f;
		  rd.SlopeScaledDepthBias = 0.0f;
		  rd.DepthClipEnable = TRUE;
		  rd.ScissorEnable = FALSE;
		  rd.MultisampleEnable = FALSE;

		  ID3D11RasterizerState* rs = nullptr;
		  VALIDATEDX11(device.CreateRasterizerState(&rd, &rs));
		  NameDX11Object(rs, "SkyRasterizer");
		  return rs;
	  }

      ID3D11BlendState* CreateNoBlend(ID3D11Device& device)
      {
         D3D11_BLEND_DESC disableBlendDesc;
         ZeroMemory(&disableBlendDesc, sizeof(disableBlendDesc));
         disableBlendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

         ID3D11BlendState* noBlend = nullptr;
         VALIDATEDX11(device.CreateBlendState(&disableBlendDesc, &noBlend));
         NameDX11Object(noBlend, "NoBlend");
         return noBlend;
      }

	  // Currently used to blend 2D text onto a 3D environment
	  ID3D11BlendState* CreateAlphaAdditiveBlend(ID3D11Device& device)
	  {
		  D3D11_BLEND_DESC alphaBlendDesc;
		  ZeroMemory(&alphaBlendDesc, sizeof(alphaBlendDesc));

		  auto& blender = alphaBlendDesc.RenderTarget[0];

		  blender.SrcBlendAlpha = D3D11_BLEND_ZERO;
		  blender.SrcBlend = D3D11_BLEND_SRC_ALPHA;
		  blender.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
		  blender.DestBlendAlpha = D3D11_BLEND_ONE;
		  blender.BlendOpAlpha = D3D11_BLEND_OP_MAX;
		  blender.BlendEnable = TRUE;
		  blender.BlendOp = D3D11_BLEND_OP_ADD;
		  blender.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

		  ID3D11BlendState* alphaBlend = nullptr;
		  VALIDATEDX11(device.CreateBlendState(&alphaBlendDesc, &alphaBlend));
		  NameDX11Object(alphaBlend, "AlphaAdditiveBlend");
		  return alphaBlend;
	  }

	  ID3D11BlendState* CreateAdditiveBlend(ID3D11Device& device)
	  {
		  D3D11_BLEND_DESC blendDesc;
		  ZeroMemory(&blendDesc, sizeof(blendDesc));
		  blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		  blendDesc.RenderTarget[0].BlendEnable = TRUE;
		  blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
		  blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
		  blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
		  blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
		  blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
		  blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_MAX;

		  ID3D11BlendState* d11Blend = nullptr;
		  VALIDATEDX11(device.CreateBlendState(&blendDesc, &d11Blend));
		  NameDX11Object(d11Blend, "AdditiveBlend");
		  return d11Blend;
	  }
   }
}