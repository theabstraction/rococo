// Pure-shader concealed metal dress zipper for Animatrix (no CPU textures).
// Drawn on a garment-bound strip along the centre-back closure, plus a small 3D metal pull slider and tab.
// Vertex channels carried in ObjectPixelVertex:
//   uv_and_gloss.x  : s, arc length down the closure in metres (s >= 0 on strip; s < -0.5 on 3D metal pull)
//   uv_and_gloss.y  : t, signed lateral metres across the closure (0 at centre; local coords on pull)
//   uv_and_gloss.z  : leotard fabric gloss (0 to 1)
//   colour.rgb      : leotard fabric colour
//   colour.a        : local lip gape factor (0 to 1) from spine curvature
//   textureIndices.x: floor(x) = metal preset (0 Brass, 1 Nickel, 2 Gunmetal); frac(x) = tooth pitch in metres
//   textureIndices.y: pull position along closure in metres

#include "..\mplat.api.hlsl"
#include "g.button.shadow.hlsl"

static const float ZIP_LEOTARD_POSITION_W = 0.25f; // Matches g.leotard.ps so fabric lips share the knit sheen
static const float ZIP_PI = 3.14159265f;

void GetZipperMetal(int preset, out float3 albedo, out float gloss)
{
    if (preset == 1)
    {
        // Nickel
        albedo = float3(0.76f, 0.78f, 0.80f);
        gloss = 0.86f;
    }
    else if (preset == 2)
    {
        // Gunmetal
        albedo = float3(0.28f, 0.30f, 0.34f);
        gloss = 0.72f;
    }
    else
    {
        // Brass
        albedo = float3(0.88f, 0.68f, 0.30f);
        gloss = 0.82f;
    }
}

// Analytic height of one side's row of interlocking metal teeth (rounded box with a subtle cup and ridge).
// Returns height in [0, 1] and cavity mask.
float EvalToothRow(float s, float t, float pitch, float side, float openGap)
{
    // Right side is shifted by half a pitch so teeth alternate left and right
    float phase = frac(s / pitch + (side > 0.0f ? 0.5f : 0.0f)) - 0.5f;
    float sLocal = phase * pitch;

    float halfLen = pitch * 0.33f;
    float cornerR = pitch * 0.14f;

    // Closed teeth interlock slightly across centre; above an open pull they pull back to their own side
    float tipT = -side * (pitch * 0.10f - openGap);
    float rootT = side * (pitch * 1.15f + openGap);

    // Signed distance to tooth rectangle along s and t
    float ds = abs(sLocal) - max(halfLen - cornerR, 0.0001f);
    float tMin = min(tipT, rootT) + cornerR;
    float tMax = max(tipT, rootT) - cornerR;
    float dt = max(tMin - t, t - tMax);

    float2 q = max(float2(ds, dt), 0.0f);
    float outside = length(q);
    float inside = min(max(ds, dt), 0.0f);
    float sdf = outside + inside - cornerR;

    // Smooth dome profile from bevelled edge
    float edgeMask = saturate(-sdf / max(cornerR * 0.95f, 0.0001f));
    float baseHeight = sqrt(saturate(edgeMask * (2.0f - edgeMask)));

    // Rounded crown ridge along the tooth body + tiny interlocking cup near the tip
    float distFromTip = abs(t - tipT) / max(pitch * 0.55f, 0.0001f);
    float cup = -0.14f * exp(-pow((distFromTip - 0.28f) * 4.5f, 2.0f)) * exp(-pow(sLocal / max(halfLen * 0.65f, 0.0001f), 2.0f));
    float ridge = 0.16f * exp(-pow((distFromTip - 0.72f) * 3.5f, 2.0f)) * (1.0f - 0.35f * saturate(abs(sLocal) / max(halfLen, 0.0001f)));

    return saturate(baseHeight * (0.86f + ridge + cup));
}

float EvalTeethHeight(float s, float t, float pitch, float openGap)
{
    float hL = EvalToothRow(s, t, pitch, -1.0f, openGap);
    float hR = EvalToothRow(s, t, pitch, 1.0f, openGap);
    return max(hL, hR);
}

// Reconstructs tangent vectors along s (down closure) and t (across closure) from screen-space derivatives
void BuildClosureFrame(float3 worldPos, float3 N, float2 st, out float3 Ts, out float3 Tt)
{
    float3 dp1 = ddx(worldPos);
    float3 dp2 = ddy(worldPos);
    float2 dst1 = ddx(st);
    float2 dst2 = ddy(st);

    float det = dst1.x * dst2.y - dst1.y * dst2.x;
    float invDet = abs(det) > 1.0e-10f ? (1.0f / det) : 0.0f;

    float3 rawTs = (dp1 * dst2.y - dp2 * dst1.y) * invDet;
    float3 rawTt = (dp2 * dst1.x - dp1 * dst2.x) * invDet;

    rawTs -= N * dot(rawTs, N);
    float lenS = length(rawTs);
    Ts = lenS > 1.0e-6f ? (rawTs / lenS) : normalize(abs(N.z) < 0.9f ? cross(N, float3(0.0f, 0.0f, 1.0f)) : cross(N, float3(1.0f, 0.0f, 0.0f)));

    rawTt -= N * dot(rawTt, N);
    rawTt -= Ts * dot(rawTt, Ts);
    float lenT = length(rawTt);
    Tt = lenT > 1.0e-6f ? (rawTt / lenT) : cross(N, Ts);
}

GBufferOutput main(ObjectPixelVertex p)
{
    ClipScreenDoor(p.position);

    float s = p.uv_and_gloss.x;
    float t = p.uv_and_gloss.y;
    float fabricGloss = saturate(p.uv_and_gloss.z);
    float3 N = normalize(p.worldNormal.xyz);

    float metalAndPitch = p.textureIndices.x;
    int metalPreset = clamp((int)floor(metalAndPitch + 1.0e-4f), 0, 2);
    float pitch = clamp(metalAndPitch - (float)metalPreset, 0.002f, 0.008f);
    float pullS = max(p.textureIndices.y, 0.0f);

    float3 metalAlbedo;
    float metalGloss;
    GetZipperMetal(metalPreset, metalAlbedo, metalGloss);

    // 3D metal pull slider body (s in [-2.5, -0.5)) and hanging tab (s < -2.5)
    if (s < -0.5f)
    {
        float3 worldNormal = N;
        float occlusion = 0.08f;
        float gloss = metalGloss;
        float3 albedo = metalAlbedo;

        // Subtle recessed decorative slot on the pull tab faces
        if (s < -2.5f)
        {
            float tabV = s + 3.0f; // -0.5 (top) to +0.5 (bottom)
            float tabU = t;        // -0.5 to +0.5 across tab
            float slotDist = max(abs(tabU) - 0.14f, abs(tabV - 0.08f) - 0.20f);
            float inSlot = 1.0f - smoothstep(-0.04f, 0.04f, slotDist);
            occlusion = lerp(0.06f, 0.42f, inSlot);
            albedo *= lerp(1.0f, 0.78f, inSlot);
            gloss = lerp(metalGloss, metalGloss * 0.72f, inSlot);
        }

        GBufferOutput pullOut;
        pullOut.colour = float4(albedo, gloss);
        pullOut.normal = float4(worldNormal, 0.96f);
        pullOut.depth = float4(p.position.w, occlusion, 0.0f, 0.0f);
        pullOut.position = float4(p.worldPosition.xyz, 1.0f + max(instance.emissive, 0.0f));
        return pullOut;
    }

    float3 fabricColour = p.colour.xyz;
    float gapeFactor = saturate(p.colour.w);

    float3 Ts, Tt;
    BuildClosureFrame(p.worldPosition.xyz, N, float2(s, t), Ts, Tt);

    // Concealed dress zipper: two folded fabric lips meet over the zip, leaving only a narrow sliver of teeth (~1.2 to 2 mm total)
    float baseHalfSlit = clamp(pitch * 0.22f, 0.00055f, 0.00125f);
    // Slightly wider where the back curves, and gently parting above the pull if pulled down
    float openAbove = pullS > 0.004f ? saturate((pullS - s) / max(pullS, 0.01f)) : 0.0f;
    float openGap = openAbove * pitch * 0.30f;
    float halfSlit = baseHalfSlit + gapeFactor * 0.00035f + openGap;

    float absT = abs(t);
    float sideSign = t >= 0.0f ? 1.0f : -1.0f;

    // Slight parallax inside the recessed cleft so teeth sit physically underneath the overhanging fabric lips at grazing angles
    float3 viewDir = normalize(GetEyePosition() - p.worldPosition.xyz);
    float NdotV = max(dot(N, viewDir), 0.30f);
    float viewS = clamp(dot(viewDir, Ts) / NdotV, -1.6f, 1.6f);
    float viewT = clamp(dot(viewDir, Tt) / NdotV, -1.6f, 1.6f);

    float3 albedo = fabricColour;
    float gloss = fabricGloss;
    float metalness = 0.0f;
    float occlusion = 0.0f;
    float3 worldNormal = N;
    float posW = ZIP_LEOTARD_POSITION_W;

    if (absT < halfSlit)
    {
        // Recessed metal teeth sliver visible between the concealed fabric lips
        float cleftDepth = 0.00065f;
        float ps = s - viewS * cleftDepth;
        float pt = t - viewT * cleftDepth;

        float h = EvalTeethHeight(ps, pt, pitch, openGap);
        float eps = pitch * 0.025f;
        float hs = EvalTeethHeight(ps + eps, pt, pitch, openGap);
        float ht = EvalTeethHeight(ps, pt + eps, pitch, openGap);

        float slopeScale = 0.0011f;
        float dHds = (hs - h) / eps * slopeScale;
        float dHdt = (ht - h) / eps * slopeScale;
        worldNormal = normalize(N - Ts * dHds - Tt * dHdt);

        // Cavity darkening between teeth and immediately beneath the overhanging fabric lips
        float lipEdgeFade = smoothstep(0.0f, max(halfSlit * 0.45f, 0.00025f), halfSlit - absT);
        float toothMask = smoothstep(0.10f, 0.28f, h);

        // Dark woven twill tape glimpsed in the tiny cavities between teeth
        float twillPhase = (ps + pt) * 650.0f;
        float twill = 0.85f + 0.15f * sin(twillPhase * ZIP_PI);
        float3 tapeColour = float3(0.055f, 0.055f, 0.065f) * twill;

        albedo = lerp(tapeColour, metalAlbedo * lerp(0.55f, 1.0f, h), toothMask);
        gloss = lerp(0.12f, metalGloss, toothMask);
        metalness = lerp(0.0f, 0.96f, toothMask);

        float cavityAO = lerp(0.82f, 0.10f, smoothstep(0.05f, 0.72f, h));
        float overhangAO = (1.0f - lipEdgeFade) * 0.55f;
        occlusion = saturate(max(cavityAO, overhangAO));
        posW = lerp(ZIP_LEOTARD_POSITION_W, 1.0f, toothMask);
    }
    else
    {
        // Concealed fabric lips meeting over the zipper, with a stitched seam line on each side
        float distFromSlit = absT - halfSlit;
        float lipBevel = 0.0022f;
        float lipFrac = saturate(distFromSlit / lipBevel);

        // Rounded fabric tuck curving downward into the central cleft
        float tuckSlope = (1.0f - lipFrac) * (1.0f - lipFrac) * 0.85f;
        float3 nLip = normalize(N - Tt * (sideSign * tuckSlope));
        float lipCreaseAO = (1.0f - smoothstep(0.0f, lipBevel * 1.15f, distFromSlit)) * 0.42f;

        // Running topstitch seam line on each side, parallel to the closure
        float seamDist = 0.0042f;
        float dSeam = absT - (halfSlit + seamDist);
        float seamGroove = exp(-pow(dSeam / 0.00075f, 2.0f));
        float seamSlope = -(dSeam / 0.00075f) * seamGroove * 0.32f;
        nLip = normalize(nLip + Tt * (sideSign * seamSlope));

        // Individual stitch dashes along s
        float stitchPitch = 0.0032f;
        float stitchU = frac(s / stitchPitch) - 0.5f; // -0.5 to +0.5
        float dashHalf = 0.33f;
        float alongDash = 1.0f - smoothstep(dashHalf - 0.05f, dashHalf + 0.04f, abs(stitchU));
        float acrossThread = 1.0f - smoothstep(0.00018f, 0.00038f, abs(dSeam));
        float threadMask = alongDash * acrossThread;

        // Tiny pinprick indentation at each stitch hole
        float holeDist = length(float2((abs(stitchU) - dashHalf) * stitchPitch, dSeam));
        float holeAO = (1.0f - smoothstep(0.00015f, 0.00045f, holeDist)) * 0.45f;

        // Cylindrical normal across the raised stitch thread
        float threadNormalT = clamp(dSeam / 0.00038f, -1.0f, 1.0f) * threadMask * 0.65f;
        float threadNormalS = clamp(stitchU / dashHalf, -1.0f, 1.0f) * threadMask * 0.25f;
        worldNormal = normalize(nLip + Tt * (sideSign * threadNormalT) + Ts * threadNormalS);

        // Tonal thread colour: slightly brighter on dark leotards, slightly darker on light ones
        float luma = dot(fabricColour, float3(0.2126f, 0.7152f, 0.0722f));
        float3 threadColour = luma < 0.25f ? saturate(fabricColour + float3(0.09f, 0.09f, 0.10f)) : fabricColour * 0.76f;

        albedo = lerp(fabricColour, threadColour, threadMask * 0.85f);
        gloss = lerp(fabricGloss, min(fabricGloss + 0.12f, 0.55f), threadMask);
        occlusion = saturate(max(lipCreaseAO, max(seamGroove * 0.22f, holeAO)));
    }

    float contactShadow = ButtonContactShadow(p.worldPosition.xyz, N, 1.0f);

    GBufferOutput output;
    output.colour = float4(albedo, gloss);
    output.normal = float4(worldNormal, metalness);
    output.depth = float4(p.position.w, StoreButtonShadow(occlusion, contactShadow), 0.0f, 0.0f);
    output.position = float4(p.worldPosition.xyz, instance.emissive > 0.0f ? 1.0f + instance.emissive : posW);
    return output;
}
