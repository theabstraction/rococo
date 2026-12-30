// Doll section variant for Animatrix braided buns and ponytails. Same colour scales as doll.g.cns.clip.hair.scales.ps, but the strand direction keeps the relief slope stored in the blue of the tangent map.
// The colour map is R8G8_UNORM holding two scales, not a colour.
// R: 0 = transparent, 1..255 = the main colour scale along the root-to-tip gradient. G: the blend of the third (variation) colour.
// The three colours come from the section's palette texture, so changing them does not regenerate the strip. See doll.g.api.hlsl
#define DOLL_NORMAL_MAP 1
#define DOLL_SRMF_MAP 1
#define DOLL_ALPHA_CLIP 1
#define DOLL_HAIR_TANGENT 1
#define DOLL_HAIR_COLOUR_SCALES 1
#define DOLL_HAIR_BRAID_RELIEF 1
#include "doll.g.api.hlsl"
