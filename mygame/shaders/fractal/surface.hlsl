#ifndef MAIN_FRACTAL_SURFACE_HLSL
#define MAIN_FRACTAL_SURFACE_HLSL

// Штатная поверхность движка своим fsd, а не движковый main_surface_fs: тот собран с
// TEXTURE_VARIANTS, и AnchorObject пришлось бы биндить три буфера вариантов. Путь в манифесте
// считается от корня игры, поэтому движковый исходник достаётся только через include.
#include "main_pass/surface.hlsl"

#endif
