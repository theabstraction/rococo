#include "..\mplat.api.hlsl"
#include "..\shadow.api.hlsl"
#include "..\lights.api.hlsl"

GBufferOutput main(ObjectPixelVertex p)
{
    // A translucent instance, such as a doll body with IBody.SetTransparency, drops a dithered fraction of its pixels
    ClipScreenDoor(p.position);

    // Gloss, metalness and the occlusion of the material's ORM map, if it has one. Without one they are the vertex gloss, 0 and 0, as before ORM maps. See SampleMaterialOrm
    MaterialOrm orm = SampleMaterialOrm(p);

    // Colour slice -2 marks bare metal with no material, such as the Animatrix plate armour. See ArmourRig::UploadBindMesh
    if (p.textureIndices.x < -1.5f)
    {
        orm.metalness = 1.0f;
    }

    GBufferOutput output;
	output.colour = float4(SampleMaterial(p).xyz, orm.gloss);
	output.normal = float4(GetBumpedWorldNormal(p), orm.metalness);
    output.depth = float4(p.position.w, orm.occlusion, 0.0f, 0.0f);
	// The w of the position target is 1 + the emissive of the instance. A w of 1, which other G-buffer shaders and the clear value give, means no emission. See g.final_pass.ps
	output.position = float4(p.worldPosition.xyz, 1.0f + max(instance.emissive, 0.0f));
    return output;
}
