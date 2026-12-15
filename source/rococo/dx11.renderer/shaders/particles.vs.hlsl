// Draws the GPU particles of a draw list, written by particles.simulate.cs, as camera facing billboards: six vertices per instance, instance i the ith particle of the list, with no
// vertex buffers. The billboard turns by the rotation of the particle about the view axis. See particles.api.hlsl and particles.ps
#include "mplat.api.hlsl"
#include "particles.api.hlsl"

StructuredBuffer<GPUParticleDraw> drawList : register(t25); // TXUNIT_PARTICLE_DRAW_LIST

struct ParticlePixelVertex
{
    float4 position : SV_POSITION0;
    float2 uv : TEXCOORD0;
    float4 colour : COLOR0;
    float viewDepth : TEXCOORD1;
    float softDistance : TEXCOORD2;
    nointerpolation uint flags : TEXCOORD3;
};

static const float2 billboardCorners[6] =
{
    float2(-1, -1), float2(1, -1), float2(-1, 1),
    float2(-1, 1), float2(1, -1), float2(1, 1)
};

ParticlePixelVertex main(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    GPUParticleDraw d = drawList[instanceId];
    float2 corner = billboardCorners[vertexId % 6];

    float2 rotationAndSoft = f16tof32(uint2(d.rotationAndSoft & 0xFFFF, d.rotationAndSoft >> 16));
    float s, c;
    sincos(rotationAndSoft.x, s, c);
    float2 turned = float2(corner.x * c - corner.y * s, corner.x * s + corner.y * c);

    // The rows of the world to camera matrix are the camera axes in world space
    float3 right = global.worldToCameraMatrix[0].xyz;
    float3 up = global.worldToCameraMatrix[1].xyz;
    float3 world = d.position + (right * turned.x + up * turned.y) * d.size;

    ParticlePixelVertex v;
    v.position = Project_World_To_Screen(float4(world, 1.0f));
    v.uv = corner;
    v.colour = float4(f16tof32(uint2(d.colour.x & 0xFFFF, d.colour.x >> 16)), f16tof32(uint2(d.colour.y & 0xFFFF, d.colour.y >> 16)));
    v.viewDepth = v.position.w;
    v.softDistance = rotationAndSoft.y;
    v.flags = d.flags;
    return v;
}
