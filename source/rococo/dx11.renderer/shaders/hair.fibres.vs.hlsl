// Expands braid fibres from SV_VertexID into camera-facing ribbons.
// The CPU uploads bundle centreline samples and frames, and one record per fibre. It does not build fibre vertices.
// Six vertices make one segment ribbon. See hair.fibres.ps.hlsl

#include "mplat.api.hlsl"

struct HairFibreSample
{
    float3 centre;
    float radiusN;
    float3 normal;
    float radiusB;
    float3 binormal;
    float pad0;
    float3 tangent;
    float pad1;
};

struct HairFibreDesc
{
    uint bundle;
    float offsetN;
    float offsetB;
    float seed;
    float variation;
    float shade;
    float fly;
    float pad;
};

StructuredBuffer<HairFibreSample> fibreSamples : register(t31); // TXUNIT_HAIR_FIBRE_SAMPLES
StructuredBuffer<HairFibreDesc> fibreDescs : register(t32);   // TXUNIT_HAIR_FIBRE_DESCS

struct HairFibreDrawParams
{
    uint sampleCount;
    uint lengthSegments;
    uint fibreCount;
    uint bundleCount;
    float ribbonHalfWidth;
    float noiseMetres;
    float twistTurns;
    float flyMetres;
    float4 rootColour;
    float4 tipColour;
    float4 variationColour;
    float strays;
    float pad0;
    float pad1;
    float pad2;
    uint drawStart; // Added to SV_VertexID, because D3D11 Draw leaves SV_VertexID starting at 0 whatever StartVertexLocation is
};

// t33 is TXUNIT_HAIR_FIBRE_PARAMS. One record, read by both fibre shaders
StructuredBuffer<HairFibreDrawParams> fibreParams : register(t33);

struct FibrePixel
{
    float4 position : SV_POSITION0;
    float3 worldPosition : TEXCOORD0;
    float3 tangent : TEXCOORD1;
    float3 normal : TEXCOORD2;
    float along : TEXCOORD3;
    nointerpolation float variation : TEXCOORD4;
    nointerpolation float shade : TEXCOORD5;
    nointerpolation float coverage : TEXCOORD6;
    nointerpolation float detail : TEXCOORD7;
    float across : TEXCOORD8;                          // -1 to 1 across the ribbon, for the soft edge
    nointerpolation float pixelHalf : TEXCOORD9;       // Geometric half width of the fibre, pixels
    nointerpolation float drawnHalf : TEXCOORD10;      // Half width actually drawn, pixels, including the soft margin
    nointerpolation float strayFade : TEXCOORD11;      // 1 for ordinary fibres, falling toward 0 along a stray
    nointerpolation float passMode : TEXCOORD12;       // 1 opaque dithered path, 2 opaque cores, 3 blended edges
};

static const float TWO_PI_F = 6.28318530718f;

// Integer hash of the fibre index, uniform across the bundle and the same at every point along one fibre
float FibreGrain01(uint fibreIndex)
{
    uint x = fibreIndex + 0x9e3779b9u;
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return (float)(x & 0x00ffffffu) / 16777215.0f;
}

float Hash01(float seed, float salt)
{
    float x = sin(seed * 127.1f + salt * 311.7f) * 43758.5453f;
    return frac(x);
}

void FibrePoint(HairFibreDrawParams fp, HairFibreDesc fibre, uint sampleIndex, out float3 world, out float3 tangent, out float3 outward, out float strayLift, out float strayKindOut)
{
    uint index = fibre.bundle * fp.sampleCount + sampleIndex;
    HairFibreSample s = fibreSamples[index];
    float t = fp.sampleCount > 1 ? (float)sampleIndex / (float)(fp.sampleCount - 1) : 0.0f;

    // pad stores the stray kind (0, 1 or 2) plus 4 times the clump index
    float clumpIndex = floor(fibre.pad * 0.25f + 0.001f);
    float strayKind = fibre.pad - 4.0f * clumpIndex;
    strayKindOut = strayKind; // Not reset below, unlike strayLift

    float clumpCount = max(fp.pad0, 1.0f);
    float clumpRadius = sqrt((clumpIndex + 0.5f) / clumpCount);
    float clumpAngle = clumpIndex * 2.39996323f + (float)fibre.bundle * 0.61f;
    float clumpN, clumpB;
    sincos(clumpAngle, clumpB, clumpN);
    clumpN *= clumpRadius;
    clumpB *= clumpRadius;

    // Gentle low-frequency lumpiness of this clump along the strand
    float lump = 1.0f + 0.10f * sin(t * TWO_PI_F * 1.3f + clumpIndex * 1.7f + (float)fibre.bundle);
    clumpN *= lump;
    clumpB *= lump;

    float relN = fibre.offsetN - clumpN / max(lump, 1.0e-4f);
    float relB = fibre.offsetB - clumpB / max(lump, 1.0e-4f);
    float clumpTwist = 0.45f * sin(t * TWO_PI_F * 0.8f + clumpIndex * 2.3f);
    float tc, ts;
    sincos(clumpTwist, ts, tc);
    float spunN = relN * tc - relB * ts;
    float spunB = relN * ts + relB * tc;
    float tightness = saturate(fp.pad1);
    float baseN = clumpN + spunN * (1.0f - tightness) * lump;
    float baseB = clumpB + spunB * (1.0f - tightness) * lump;

    // All regular fibres turn together, so the fibres of a clump stay together. Strays keep their own random angle around the bundle
    float fibrePhase = strayKind > 0.5f ? fibre.seed * TWO_PI_F : 0.0f;
    float twist = fp.twistTurns * TWO_PI_F * t + fibrePhase;
    float c, sn;
    sincos(twist, sn, c);
    float on = baseN * c - baseB * sn;
    float ob = baseN * sn + baseB * c;

    float n1 = sin(t * 9.0f + fibre.seed * 17.0f);
    float n2 = sin(t * 13.0f + fibre.seed * 29.0f);
    float taper = 1.0f - 0.45f * smoothstep(0.78f, 1.0f, t);
    on *= taper;
    ob *= taper;

    float tip = smoothstep(0.72f, 1.0f, t);
    float flyAngle = fibre.fly * TWO_PI_F;
    strayLift = 0.0f; // Metres a stray has moved away from its place in the bundle, used to fade it
    on += fp.flyMetres * tip * tip * cos(flyAngle) / max(s.radiusN, 1.0e-5f);
    ob += fp.flyMetres * tip * tip * sin(flyAngle) / max(s.radiusB, 1.0e-5f);

    // Strays stay close to the bundle, at most about 1.5 mm from where they would otherwise lie, and are short.
    // pad 1: a stray fibre drifts slightly sideways. pad 2: an outer fibre lifts away and settles back over a short stretch, not a long loop
    if (strayKind > 0.5f && strayKind < 1.5f)
    {
        float drift = fp.strays * 0.0008f;
        float dn = drift * sin(t * 11.0f + fibre.seed * 21.0f);
        float db = drift * sin(t * 9.0f + fibre.seed * 13.0f);
        strayLift = length(float2(dn, db));
        on += dn / max(s.radiusN, 1.0e-5f);
        ob += db / max(s.radiusB, 1.0e-5f);
    }
    else if (strayKind > 1.5f)
    {
        float centre = 0.15f + 0.7f * fibre.fly;
        float u = saturate(1.0f - abs(t - centre) / 0.09f);
        float bump = u * u * (3.0f - 2.0f * u);
        float lift = fp.strays * 0.0015f * bump;
        strayLift = lift;
        on += lift * cos(flyAngle) / max(s.radiusN, 1.0e-5f);
        ob += lift * sin(flyAngle) / max(s.radiusB, 1.0e-5f);
    }

    // Camera-facing side of this bundle along its depth axis, and how far this fibre lies toward that side
    float3 toEyeHere = global.eye.xyz - s.centre;
    float depthFacing = dot(s.binormal, toEyeHere);
    float camSign = depthFacing >= 0.0f ? 1.0f : -1.0f;

    // Clumps on the camera-facing side of the bundle are drawn together along the depth axis, so the shadowed bundle behind
    // shows through fewer gaps. The lateral edges keep their separation, which carries the texture there
    if (s.pad1 > 0.5f && strayKind < 0.5f)
    {
        const float FIBRE_OUTER_CLUMP_PULL = 0.40f; // Fraction of the depth offset removed at the camera-facing surface
        float camSide = saturate(ob * camSign);
        float lateralEdge = smoothstep(0.55f, 0.95f, abs(on));
        ob *= 1.0f - FIBRE_OUTER_CLUMP_PULL * camSide * (1.0f - lateralEdge);
    }

    // Crisp tucks. pad0 is a signed crossing weight from the CPU: its size grows smoothly toward a crossing, and its sign
    // says which side of the overlapping neighbour this bundle lies on (+1 on the +y side of it).
    // The bundle behind the neighbour, seen from the eye, is compressed along the depth axis so all its fibres tuck together.
    // The bundle in front is left full
    float overWeight = 0.0f;
    if (s.pad1 > 0.5f)
    {
        const float FIBRE_TUCK_DEPTH_SCALE = 0.28f; // Depth spread kept by the under-going bundle at the middle of a crossing
        float crossing = abs(s.pad0);
        float eyeSide = global.eye.y - s.centre.y; // Positive when the eye is on the +y side of the braid
        bool onPlusY = s.pad0 > 0.0f;
        bool eyeOnPlusY = eyeSide > 0.0f;
        bool behind = onPlusY != eyeOnPlusY; // On the +y side while the eye is on -y, or the reverse, means farther from the eye
        if (behind)
        {
            ob *= lerp(1.0f, FIBRE_TUCK_DEPTH_SCALE, crossing);
        }
        else
        {
            overWeight = crossing;
        }
    }

    float3 offset = s.normal * (on * s.radiusN + fp.noiseMetres * n1) + s.binormal * (ob * s.radiusB + fp.noiseMetres * n2);
    world = s.centre + offset;

    // The overlying bundle lifts slightly toward the eye along the depth axis, so it visibly presses over the tuck
    if (overWeight > 0.0f)
    {
        const float FIBRE_OVER_LIFT = 0.00045f; // Metres, lift of the overlying bundle toward the eye at the middle of a crossing
        float eyeDepth = global.eye.y - s.centre.y;
        world.y += (eyeDepth >= 0.0f ? 1.0f : -1.0f) * FIBRE_OVER_LIFT * overWeight;
    }
    tangent = s.tangent;
    float3 radial = offset;
    outward = dot(radial, radial) > 1.0e-12f ? normalize(radial) : s.normal;
}

FibrePixel main(uint rawVertexId : SV_VertexID)
{
    HairFibreDrawParams fp = fibreParams[0];
    uint vertexId = rawVertexId + fp.drawStart;
    // Vertices are laid out by bundle, then segment, then fibre, so the renderer can draw one bundle's fibres over a range of segments
    // with Draw(count, start). That lets it draw the bundles of each stretch back to front
    uint vertsPerSegment = 6;
    uint segments = max(fp.lengthSegments, 1u);
    uint bundleTotal = max(fp.bundleCount, 1u);
    uint fibresPerBundle = max(fp.fibreCount / bundleTotal, 1u);
    uint vertsPerBundleSegment = fibresPerBundle * vertsPerSegment;
    uint bundleOfVertex = vertexId / (vertsPerBundleSegment * segments);
    uint local = vertexId - bundleOfVertex * vertsPerBundleSegment * segments;
    uint segment = local / vertsPerBundleSegment;
    uint inSegment = local - segment * vertsPerBundleSegment;
    uint fibreIndex = bundleOfVertex * fibresPerBundle + inSegment / vertsPerSegment;
    uint corner = inSegment - (inSegment / vertsPerSegment) * vertsPerSegment;

    HairFibreDesc fibre = fibreDescs[min(fibreIndex, max(fp.fibreCount, 1u) - 1u)];

    uint sampleA = segment;
    uint sampleB = min(segment + 1, fp.sampleCount - 1);

    float3 p0, t0, n0;
    float3 p1, t1, n1;
    float liftA, liftB;
    float kindA, kindB;
    FibrePoint(fp, fibre, sampleA, p0, t0, n0, liftA, kindA);
    FibrePoint(fp, fibre, sampleB, p1, t1, n1, liftB, kindB);

    bool atEnd = (corner == 2 || corner == 5);
    bool positiveSide = (corner == 1 || corner == 4 || corner == 5);
    // corners: 0 start-, 1 start+, 2 end-, 3 end-, 4 start+, 5 end+
    if (corner == 3) atEnd = true;
    if (corner == 3) positiveSide = false;

    float strayLift = atEnd ? liftB : liftA;
    float strayKind = atEnd ? kindB : kindA;

    float3 p = atEnd ? p1 : p0;
    float3 tangent = normalize(atEnd ? t1 : t0);
    float3 outward = atEnd ? n1 : n0;
    HairFibreSample selfSample = fibreSamples[fibre.bundle * fp.sampleCount + (atEnd ? sampleB : sampleA)];
    float sRadius = max(selfSample.radiusN, selfSample.radiusB);

    float3 toEye = global.eye.xyz - p;
    float3 side = cross(tangent, toEye);
    float sideLen = length(side);
    side = sideLen > 1.0e-8f ? side / sideLen : normalize(cross(tangent, float3(0, 0, 1)) + float3(1, 0, 0));
    // Screen size of the fibre. A 0.08 mm fibre is usually sub-pixel, so the ribbon is drawn wider, with a margin for a soft edge,
    // and the pixel shader turns the true width into coverage alpha
    float halfWidth = fp.ribbonHalfWidth;
    float pixelHalf = 1.0f;
    float4 clipCentre = Project_World_To_Screen(float4(p, 1.0f));
    float4 clipSide = Project_World_To_Screen(float4(p + side * fp.ribbonHalfWidth, 1.0f));
    if (clipCentre.w > 1.0e-5f && clipSide.w > 1.0e-5f)
    {
        float2 ndcCentre = clipCentre.xy / clipCentre.w;
        float2 ndcSide = clipSide.xy / clipSide.w;
        float2 pixelDelta = (ndcSide - ndcCentre) * float2(0.5f / max(global.guiScale.OOScreenWidth, 1.0e-6f), 0.5f / max(global.guiScale.OOScreenHeight, 1.0e-6f));
        pixelHalf = length(pixelDelta);
    }
    float drawnHalf = max(pixelHalf + 0.65f, 1.0f);
    {
        float scale = pixelHalf > 1.0e-5f ? drawnHalf / pixelHalf : 12.0f;
        scale = clamp(scale, 1.0f, 12.0f);
        halfWidth *= scale;
        drawnHalf = pixelHalf * scale;
    }

    // Pass mode from pad2: the upload holds 0 for the blended generator view and 1 for the opaque path. The renderer writes 2 or 3 for the two blended passes
    float passMode = fp.pad2 < 0.5f ? 2.0f : fp.pad2;
    if (passMode < 1.5f)
    {
        // Opaque path: keep the earlier minimum width of 0.6 pixel half-width, and let the pixel shader dither
        const float minHalfPixels = 0.6f;
        if (pixelHalf < minHalfPixels)
        {
            float scale = pixelHalf > 1.0e-5f ? minHalfPixels / pixelHalf : 8.0f;
            scale = min(scale, 8.0f);
            halfWidth = fp.ribbonHalfWidth * scale;
        }
    }

    p += side * (positiveSide ? halfWidth : -halfWidth);

    FibrePixel o;
    o.position = Project_World_To_Screen(float4(p, 1.0f));
    o.coverage = passMode < 1.5f ? saturate(pixelHalf / 0.6f) : 1.0f;
    o.across = positiveSide ? 1.0f : -1.0f;
    o.pixelHalf = pixelHalf;
    o.drawnHalf = max(drawnHalf, 1.0e-3f);
    o.passMode = passMode;
    // A stray fades toward its tip, and fades where it lifts away, so it reads as a soft flyaway rather than a wire
    float strayFade = 1.0f;
    if (strayKind > 0.5f)
    {
        float alongHere = fp.sampleCount > 1 ? (float)(atEnd ? sampleB : sampleA) / (float)(fp.sampleCount - 1) : 0.0f;
        strayFade = 1.0f - 0.8f * smoothstep(0.45f, 1.0f, alongHere);
        strayFade *= 1.0f - 0.6f * saturate(strayLift / 0.0015f);
    }
    o.strayFade = strayFade;
    o.worldPosition = p;
    o.tangent = tangent;
    o.normal = outward;
    o.along = fp.sampleCount > 1 ? (float)(atEnd ? sampleB : sampleA) / (float)(fp.sampleCount - 1) : 0.0f;
    o.variation = fibre.variation;

    // Inner fibres sit deeper in the bundle ellipse, so they are darker
    float radial = saturate(sqrt(fibre.offsetN * fibre.offsetN + fibre.offsetB * fibre.offsetB));
    float shade = fibre.shade * lerp(0.62f, 1.0f, radial);
    float clumpForShade = floor(fibre.pad * 0.25f + 0.001f);
    float clumpShade = Hash01(clumpForShade + 1.0f, (float)fibre.bundle + 3.0f);

    // Dark crease between clumps, from the distance to the clump centre divided by the typical clump radius
    float clumpTotal = max(fp.pad0, 1.0f);
    float centreRadius = sqrt((clumpForShade + 0.5f) / clumpTotal);
    float centreSin, centreCos;
    sincos(clumpForShade * 2.39996323f + (float)fibre.bundle * 0.61f, centreSin, centreCos);
    float2 fromClump = float2(fibre.offsetN, fibre.offsetB) - float2(centreCos, centreSin) * centreRadius;
    float clumpDistance = length(fromClump) * sqrt(clumpTotal);
    float creaseDepth = lerp(0.14f, 0.30f, saturate(fp.pad1));
    float crease = 1.0f - creaseDepth * smoothstep(0.20f, 1.05f, clumpDistance);
    float grain = lerp(0.85f, 1.12f, FibreGrain01(fibreIndex));
    o.detail = crease * grain * lerp(0.95f, 1.05f, clumpShade);

    float innerOcclusion = lerp(0.62f, 1.0f, radial);
    float crossingOcclusion = 1.0f;

    // Crossing occlusion: another bundle lying outward of this fibre darkens it
    uint here = atEnd ? sampleB : sampleA;
    for (uint ob = 0; ob < bundleTotal; ob++)
    {
        if (ob == fibre.bundle) continue;
        float best = 1.0e9f;
        float3 bestCentre = p;
        float bestRadius = 0.0f;
        int j0 = (int)here - 3;
        int j1 = (int)here + 3;
        for (int j = j0; j <= j1; j++)
        {
            uint jj = (uint)clamp(j, 0, (int)fp.sampleCount - 1);
            HairFibreSample other = fibreSamples[ob * fp.sampleCount + jj];
            float3 d = other.centre - p;
            float dist2 = dot(d, d);
            if (dist2 < best)
            {
                best = dist2;
                bestCentre = other.centre;
                bestRadius = max(other.radiusN, other.radiusB);
            }
        }
        float dist = sqrt(best);
        float reach = max(bestRadius + max(sRadius, 1.0e-5f), 1.0e-4f) * 1.35f;
        if (dist < reach && dist > 1.0e-6f)
        {
            float3 toward = (bestCentre - p) / dist;
            float align = dot(toward, outward);
            if (align > 0.05f)
            {
                float closeness = saturate(1.0f - dist / reach);
                float crossingShade = lerp(1.0f, 0.42f, closeness * saturate(align));
                shade *= crossingShade;
                crossingOcclusion *= crossingShade;
            }
        }
    }

    // Ease the inner and crossing shade slightly to lift the mid-tones. The clump creases above keep their strength
    o.detail *= lerp(0.92f, 1.0f, (innerOcclusion - 0.62f) / 0.38f) * lerp(1.0f, crossingOcclusion, 0.40f);
    o.shade = shade;
    return o;
}
