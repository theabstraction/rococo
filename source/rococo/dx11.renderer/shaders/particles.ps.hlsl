// The pixel of a GPU particle billboard: a round soft sprite, faded where it meets the scene behind it (soft particles, from the G-buffer depth), output with premultiplied alpha.
// The blend is ONE, INV_SRC_ALPHA for every particle: alpha blended particles (smoke, dust) give their opacity in alpha and cover the scene, additive particles (fire, sparks, spells)
// give an alpha of 0 and so add to it. Colours are HDR radiance, bloomed and tonemapped later. See particles.vs and particles.api.hlsl
#include "mplat.api.hlsl"
#include "particles.api.hlsl"

struct ParticlePixelVertex
{
    float4 position : SV_POSITION0;
    float2 uv : TEXCOORD0;
    float4 colour : COLOR0;
    float viewDepth : TEXCOORD1;
    float softDistance : TEXCOORD2;
    nointerpolation uint flags : TEXCOORD3;
};

float4 main(ParticlePixelVertex p) : SV_TARGET
{
    float r2 = dot(p.uv, p.uv);
    if (r2 >= 1.0f)
    {
        discard;
    }

    float shape = (1.0f - r2) * (1.0f - r2);

    float fade = 1.0f;
    if (p.flags & PARTICLE_DRAW_HAS_DEPTH)
    {
        float sceneDepth = tx_GBuffer_Depth.Load(int3(p.position.xy, 0)).x;

        // The sky keeps the clear depth of exactly 1, see IsGBufferSky
        if (sceneDepth != 1.0f)
        {
            fade = SoftParticleFade(sceneDepth, p.viewDepth, p.softDistance);
        }
    }

    float a = saturate(p.colour.a * shape * fade);
    float coverage = (p.flags & PARTICLE_DRAW_ALPHA_BLEND) ? a : 0.0f;
    return float4(p.colour.rgb * a, coverage);
}
