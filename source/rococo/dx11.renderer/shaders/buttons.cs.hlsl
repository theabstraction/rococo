// Button image for Animatrix garment buttons, generated once on the GPU.
// Writes a greyscale button with no colour baked in: a domed face, a raised rim and four thread holes.
// u0: rgb = shade, a = stencil (1 on the button, 0 outside the outline and inside the holes)
// u1: rgb = tangent space normal * 0.5 + 0.5, a = gloss
// The button pixel shader g.buttons.ps samples these through a mesh section, and clips the stencil. The colour comes from the vertex colour.

RWTexture2D<unorm float4> outColour : register(u0);
RWTexture2D<unorm float4> outNormal : register(u1);

static const float BUTTON_OUTLINE = 0.90;      // Outer radius of the button, in sprite units where the quad spans -1..1
static const float BUTTON_HOLE_RADIUS = 0.085; // Radius of each thread hole
static const float BUTTON_HOLE_OFFSET = 0.26;  // Distance of each hole centre from the middle, along x and y
static const float BUTTON_DOME = 0.22;         // Height of the domed face at the centre
static const float BUTTON_RIM = 0.16;          // Extra height of the raised rim
static const float BUTTON_RIM_RADIUS = 0.74;   // Radius of the rim crest
static const float BUTTON_RIM_WIDTH = 0.085;   // Width of the rim
static const float BUTTON_GLOSS = 0.72;        // Gloss written to the normal alpha, as chainmail writes gloss into its normal target
static const uint BUTTON_SPAN = 128;          // Texels across the square image

float ButtonHeight(float2 p)
{
    float r = length(p);
    float dome = BUTTON_DOME * saturate(1.0f - r * r);
    float rimD = (r - BUTTON_RIM_RADIUS) / BUTTON_RIM_WIDTH;
    float rim = BUTTON_RIM * exp(-rimD * rimD);
    return dome + rim;
}

bool ButtonHole(float2 p)
{
    float2 h0 = float2( BUTTON_HOLE_OFFSET,  BUTTON_HOLE_OFFSET);
    float2 h1 = float2( BUTTON_HOLE_OFFSET, -BUTTON_HOLE_OFFSET);
    float2 h2 = float2(-BUTTON_HOLE_OFFSET,  BUTTON_HOLE_OFFSET);
    float2 h3 = float2(-BUTTON_HOLE_OFFSET, -BUTTON_HOLE_OFFSET);
    float r2 = BUTTON_HOLE_RADIUS * BUTTON_HOLE_RADIUS;
    return dot(p - h0, p - h0) < r2 || dot(p - h1, p - h1) < r2 || dot(p - h2, p - h2) < r2 || dot(p - h3, p - h3) < r2;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= BUTTON_SPAN || id.y >= BUTTON_SPAN) return;
    float2 p;
    p.x = ((float)id.x + 0.5f) / (float)BUTTON_SPAN * 2.0f - 1.0f;
    p.y = 1.0f - ((float)id.y + 0.5f) / (float)BUTTON_SPAN * 2.0f;

    float r = length(p);
    bool inside = r <= BUTTON_OUTLINE && !ButtonHole(p);
    float4 colour = float4(0.0f, 0.0f, 0.0f, 0.0f);
    float4 normal = float4(0.5f, 0.5f, 1.0f, BUTTON_GLOSS);
    if (inside)
    {
        const float e = 0.012f;
        float hx = ButtonHeight(p + float2(e, 0.0f)) - ButtonHeight(p - float2(e, 0.0f));
        float hy = ButtonHeight(p + float2(0.0f, e)) - ButtonHeight(p - float2(0.0f, e));
        float3 n = normalize(float3(-hx / (2.0f * e), -hy / (2.0f * e), 1.0f));
        float3 lightDir = normalize(float3(-0.35f, 0.40f, 0.85f));
        float shade = 0.58f + 0.42f * saturate(dot(n, lightDir));
        colour = float4(shade, shade, shade, 1.0f);
        normal = float4(n * 0.5f + 0.5f, BUTTON_GLOSS);
    }
    outColour[id.xy] = colour;
    outNormal[id.xy] = normal;
}
