#include "mplat.api.hlsl"

// Displays a 2D texture in the GUI with channel selection via p.sd.matIndex:
//   0 = RGB (opaque alpha 1, so maps with AO or shade in alpha remain visible)
//   1 = R (greyscale)
//   2 = G (greyscale)
//   3 = B (greyscale)
//   4 = A (greyscale)
float4 main(GuiPixelVertexOpaque p_opaque) : SV_TARGET
{
    GuiPixelVertex p = ToGuiPixelVertex(p_opaque);
    float4 t = tx_SelectedTexture.Sample(spriteSampler, float2(p.base.uv));
    int mode = (int)(p.sd.matIndex + 0.5f);
    if (mode == 1) return float4(t.rrr, 1.0f);
    if (mode == 2) return float4(t.ggg, 1.0f);
    if (mode == 3) return float4(t.bbb, 1.0f);
    if (mode == 4) return float4(t.aaa, 1.0f);
    return float4(t.rgb, 1.0f);
}
