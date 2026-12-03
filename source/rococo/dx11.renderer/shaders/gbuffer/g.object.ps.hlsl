#include "..\mplat.api.hlsl"
#include "..\shadow.api.hlsl"
#include "..\lights.api.hlsl"

GBufferOutput main(ObjectPixelVertex p)
{
    GBufferOutput output;
	output.colour = float4(SampleMaterial(p).xyz, p.uv_and_gloss.z);
	output.normal = float4(GetBumpedWorldNormal(p), 0.0f);
    output.depth = float4(p.position.w, 0.0f, 0.0f, 0.0f);
	// The w of the position target is 1 + the emissive of the instance. A w of 1, which other G-buffer shaders and the clear value give, means no emission. See g.final_pass.ps
	output.position = float4(p.worldPosition.xyz, 1.0f + max(instance.emissive, 0.0f));
    return output;
}
