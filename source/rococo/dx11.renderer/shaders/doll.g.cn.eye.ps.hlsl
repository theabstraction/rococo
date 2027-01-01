// Doll eyeball variant: colour map, normal map, as doll.g.cn.ps, but marked as an eye for the cornea shading of g.final_pass.ps,
// with the lid shadow in the y of the depth target and the tear line mask in the w of the normal target. See doll.g.api.hlsl
#define DOLL_NORMAL_MAP 1
#define DOLL_SRMF_MAP 0
#define DOLL_ALPHA_CLIP 0
#define DOLL_EYE 1
#include "doll.g.api.hlsl"
