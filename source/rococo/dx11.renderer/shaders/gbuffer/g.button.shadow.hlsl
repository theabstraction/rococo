// Contact shadows of garment buttons, drawn into the fabric by the leotard and shirt pixel shaders.
// t34 is TXUNIT_BUTTON_CONTACT_SHADOWS. See Rococo::Animatrix::BindButtonContactShadows for the layout:
// [0].x = number of groups; then two float4 per group: bounding sphere, and (first button index, button count, 0 shirt or 1 bodywear, strength).
// Each button is two float4: world centre and radius in metres, and world normal. An unbound buffer reads 0, so no shadow is drawn.
#ifndef G_BUTTON_SHADOW_HLSL
#define G_BUTTON_SHADOW_HLSL

StructuredBuffer<float4> buttonShadowData : register(t34);

static const float BUTTON_SHADOW_SPREAD = 1.25f; // The shadow fades out this many radii beyond the button edge
static const int BUTTON_SHADOW_MAX_GROUPS = 32;
static const int BUTTON_SHADOW_MAX_BUTTONS = 256;

float ButtonContactShadow(float3 world, float3 N, float garment)
{
    float shadow = 0.0f;
    int groupCount = clamp((int)buttonShadowData[0].x, 0, BUTTON_SHADOW_MAX_GROUPS);
    [loop] for (int g = 0; g < groupCount; g++)
    {
        float4 info = buttonShadowData[2 + g * 2];
        float4 bounds = buttonShadowData[1 + g * 2];
        float3 toGroup = world - bounds.xyz;
        [branch] if (info.z == garment && dot(toGroup, toGroup) < bounds.w * bounds.w)
        {
            int first = (int)info.x;
            int count = clamp((int)info.y, 0, BUTTON_SHADOW_MAX_BUTTONS);
            [loop] for (int i = 0; i < count; i++)
            {
                float4 centre = buttonShadowData[first + i * 2];
                float3 d = world - centre.xyz;
                float radius = centre.w;
                float outer = radius * (1.0f + BUTTON_SHADOW_SPREAD);
                float dd = dot(d, d);
                [branch] if (dd < outer * outer)
                {
                    float3 n = buttonShadowData[first + i * 2 + 1].xyz;
                    float facing = dot(N, n);
                    [branch] if (facing > 0.0f)
                    {
                        // 3D distance follows a gently curved fabric; the plane distance removes a separate layer of fabric lying beneath or above it
                        float edge = max(sqrt(dd) - radius, 0.0f);
                        float falloff = 1.0f - smoothstep(0.0f, radius * BUTTON_SHADOW_SPREAD, edge);
                        float layer = 1.0f - smoothstep(radius * 0.6f, radius * 1.5f, abs(dot(d, n)));
                        shadow = max(shadow, falloff * layer * smoothstep(0.0f, 0.35f, facing) * info.w);
                    }
                }
            }
        }
    }
    return shadow;
}

// The depth target has no free channel, so a shadowed pixel stores both occlusions in y as a negative integer below 2^24, which a float holds exactly.
// g.final_pass.ps decodes it. Without a button shadow the material occlusion is stored unchanged
float StoreButtonShadow(float materialOcclusion, float buttonShadow)
{
    uint shadow = (uint)round(saturate(buttonShadow) * 2047.0f);
    if (shadow == 0) return materialOcclusion;
    uint material = (uint)round(saturate(materialOcclusion) * 4095.0f);
    return -(1.0f + (float)(material + shadow * 4096u));
}

#endif
