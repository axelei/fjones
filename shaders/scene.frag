#version 450
// Textured and lit as the software renderer lights things: a light table
// chosen by the sector's light (16 steps) and darkened with distance. On top
// of that, lights that move (shots, blasts, flames, the muzzle flash).

layout(location = 0) in vec2 v_uv;
layout(location = 1) flat in vec4 v_rect;
layout(location = 2) in float v_light;
layout(location = 3) in float v_depth;
layout(location = 4) in vec3 v_pos;
layout(location = 5) in float v_alpha;

layout(set = 2, binding = 0) uniform sampler2D atlas;

#define MAX_LIGHTS 16

layout(set = 3, binding = 0) uniform Frame {
    vec4 atlas_size;  // width, height, smoothed (0/1), wrap inside the rectangle (0/1)
    vec4 tint;        // x: how red the picture is flashed, 0 to 1; y: mipmaps (0/1); z: lights
    vec4 light_pos[MAX_LIGHTS];   // xyz, radius
    vec4 light_col[MAX_LIGHTS];   // rgb
} frame;

layout(location = 0) out vec4 out_color;

vec4 fetch(vec2 ro, vec2 rs, vec2 q, int lod, bool wrap)
{
    if (wrap)
        q = q - rs * floor(q / rs);
    else
        q = clamp(q, vec2(-1.0), rs);
    return texelFetch(atlas, ivec2(ro + q), lod);
}

void main()
{
    // Which size of the picture: a power of two smaller for each doubling of texels a pixel.
    int lod = 0;
    bool wrap = frame.atlas_size.w > 0.5;
    if (frame.tint.y > 0.5 && wrap) {
        float rho = max(length(dFdx(v_uv)), length(dFdy(v_uv)));
        float maxl = min(4.0, log2(min(v_rect.z, v_rect.w)));
        lod = int(clamp(floor(log2(max(rho, 0.0001)) + 0.25), 0.0, maxl));
    }
    float sc = exp2(float(lod));
    vec2 ro = v_rect.xy / sc, rs = v_rect.zw / sc;
    vec2 p = v_uv / sc;
    if (!wrap)
        p = p - rs * floor(p / rs); // sprites: repeated (grates), clear margin at the seams

    vec4 c;
    if (frame.atlas_size.z > 0.5) {
        // Smoothed: four texels blended, wrapping inside the picture (not for sprites, which
        // have a clear margin), colours weighted by their opacity so that edges stay clean.
        vec2 pp = p - 0.5;
        vec2 i = floor(pp);
        vec2 f = pp - i;
        vec4 sum = vec4(0.0);
        for (int k = 0; k < 4; k++) {
            vec2 d = vec2(float(k & 1), float(k >> 1));
            vec4 s = fetch(ro, rs, i + d, lod, wrap);
            float w = (d.x > 0.5 ? f.x : 1.0 - f.x) * (d.y > 0.5 ? f.y : 1.0 - f.y);
            sum += vec4(s.rgb * s.a, s.a) * w;
        }
        c = vec4(sum.rgb / max(sum.a, 0.0001), sum.a);
    } else {
        c = fetch(ro, rs, floor(p), lod, wrap);
    }
    if (c.a < 0.5)
        discard;

    // The software tables: map = (15 - light / 16) * 4 - 1280 / distance, 0 (bright) to 31.
    float step16 = floor(v_light / 16.0);
    float map = clamp((15.0 - step16) * 4.0 - 1280.0 / max(v_depth, 1.0), 0.0, 31.0);
    vec3 lit = vec3(1.0 - map / 32.0);
    if (v_light < 0.0)
        lit = vec3(1.0);   // full bright
    else {
        for (int k = 0; k < MAX_LIGHTS; k++) {
            if (float(k) >= frame.tint.z)
                break;
            float d = distance(v_pos, frame.light_pos[k].xyz) / frame.light_pos[k].w;
            float a = clamp(1.0 - d, 0.0, 1.0);
            lit += frame.light_col[k].rgb * (a * a);
        }
        lit = min(lit, vec3(1.0));
    }
    vec3 rgb = c.rgb * lit;
    float k = frame.tint.x; // hurt and berserk: towards red, as the palette does
    out_color = vec4(rgb.r + (1.0 - rgb.r) * k, rgb.g * (1.0 - k), rgb.b * (1.0 - k), v_alpha);
}
