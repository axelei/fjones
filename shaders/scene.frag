#version 450
// Textured and lit as the software renderer lights things: a light table
// chosen by the sector's light (16 steps) and darkened with distance. On top
// of that, lights that move (shots, blasts, flames, the muzzle flash) that
// reach the surface's sector.

layout(location = 0) in vec2 v_uv;
layout(location = 1) flat in vec4 v_rect;
layout(location = 2) in float v_light;
layout(location = 3) in float v_depth;
layout(location = 4) in vec3 v_pos;
layout(location = 5) in float v_alpha;
layout(location = 6) flat in float v_mask;

layout(set = 2, binding = 0) uniform sampler2D atlas;

#define MAX_LIGHTS 16

layout(set = 3, binding = 0) uniform Frame {
    vec4 atlas_size;  // width, height, texture mode (0 crisp, 1 balanced, 2 smooth), wrap inside the rectangle (0/1)
    vec4 tint;        // x: how red the picture is flashed, 0 to 1; y: mipmaps (0/1); z: lights; w: seconds, or -1 without effects
    vec4 light_pos[MAX_LIGHTS];   // xyz, radius
    vec4 light_col[MAX_LIGHTS];   // rgb
} frame;

layout(location = 0) out vec4 out_color;
layout(location = 1) out float out_depth;

vec4 fetch(vec2 ro, vec2 rs, vec2 q, int lod, bool wrap)
{
    if (wrap)
        q = q - rs * floor(q / rs);
    else
        q = clamp(q, vec2(-1.0), rs);
    return texelFetch(atlas, ivec2(ro + q), lod);
}

// One look at the picture at this place (texels of the level `lod`), as the texture mode wants.
// Colours come back weighted by their opacity.
vec4 look(vec2 ro, vec2 rs, vec2 p, int lod, bool wrap, float texel_px)
{
    float mode = frame.atlas_size.z;
    if (mode < 0.5) {
        vec4 s = fetch(ro, rs, floor(p), lod, wrap);
        return vec4(s.rgb * s.a, s.a);
    }
    vec2 pp = p - 0.5;
    vec2 i = floor(pp);
    vec2 f = pp - i;
    if (mode < 1.5) {
        // Balanced: the blend is squeezed into one screen pixel at the texel's edges, so the
        // pixels stay square but do not shimmer.
        float s = max(texel_px, 1.0);
        f = clamp((f - 0.5) * s + 0.5, 0.0, 1.0);
    }
    vec4 sum = vec4(0.0);
    for (int k = 0; k < 4; k++) {
        vec2 d = vec2(float(k & 1), float(k >> 1));
        vec4 s = fetch(ro, rs, i + d, lod, wrap);
        float w = (d.x > 0.5 ? f.x : 1.0 - f.x) * (d.y > 0.5 ? f.y : 1.0 - f.y);
        sum += vec4(s.rgb * s.a, s.a) * w;
    }
    return sum;
}

void main()
{
    bool wrap = frame.atlas_size.w > 0.5;
    uint bits = uint(v_mask + 0.5);
    bool water = ((bits >> 16u) & 1u) != 0u && frame.tint.w >= 0.0; // a floor that hurts
    vec2 uv = v_uv;
    if (water) {
        float t = frame.tint.w;
        uv += vec2(sin(t * 1.7 + v_uv.y * 0.35 + v_uv.x * 0.1), cos(t * 1.3 + v_uv.x * 0.35 - v_uv.y * 0.1)) * 1.4;
    }
    vec2 dx = dFdx(v_uv), dy = dFdy(v_uv);
    float lx = length(dx), ly = length(dy);
    float major = max(lx, ly), minor = max(min(lx, ly), 0.0001);

    // Which size of the picture, and how many looks along the slant (anisotropic filtering):
    // a power of two smaller for each doubling of texels a pixel.
    int lod = 0;
    int taps = 1;
    vec2 along = vec2(0.0);
    if (frame.tint.y > 0.5 && wrap) {
        taps = int(clamp(ceil(major / minor), 1.0, 8.0));
        float maxl = min(4.0, log2(min(v_rect.z, v_rect.w)));
        lod = int(clamp(floor(log2(max(major / float(taps), 0.0001)) + 0.25), 0.0, maxl));
        along = (lx > ly ? dx : dy);
    }
    float sc = exp2(float(lod));
    vec2 ro = v_rect.xy / sc, rs = v_rect.zw / sc;
    float texel_px = sc / max(major, 0.0001); // screen pixels across one texel of this level

    vec4 sum = vec4(0.0);
    for (int t = 0; t < 8; t++) {
        if (t >= taps)
            break;
        vec2 tuv = uv + along * ((float(t) + 0.5) / float(taps) - 0.5);
        vec2 p = tuv / sc;
        if (!wrap)
            p = p - rs * floor(p / rs); // sprites: repeated (grates), clear margin at the seams
        sum += look(ro, rs, p, lod, wrap, texel_px);
    }
    sum /= float(taps);
    vec4 c = vec4(sum.rgb / max(sum.a, 0.0001), sum.a);
    if (c.a < 0.5)
        discard;

    // The software tables: map = (15 - light / 16) * 8 / 3 - 1280 / distance, 0 (bright) to 31.
    // v_light is the same all over a surface and usually a multiple of 16, but it arrives
    // interpolated, a hair off in either direction: rounded first, or one triangle of a wall
    // would come out a step darker than the other.
    float step16 = floor(floor(v_light + 0.5) / 16.0);
    float map = clamp(floor((15.0 - step16) * 8.0 / 3.0) - 1280.0 / max(v_depth, 1.0), 0.0, 31.0);
    vec3 lit = vec3(1.0 - map / 32.0);
    if (v_light < 0.0)
        lit = vec3(1.0);   // full bright
    else {
        uint mask = bits & 0xFFFFu;
        for (int k = 0; k < MAX_LIGHTS; k++) {
            if (float(k) >= frame.tint.z)
                break;
            if (((mask >> uint(k)) & 1u) == 0u)
                continue;   // that light is in a room this surface is not in
            float d = distance(v_pos, frame.light_pos[k].xyz) / frame.light_pos[k].w;
            float a = clamp(1.0 - d, 0.0, 1.0);
            lit += frame.light_col[k].rgb * (a * a);
        }
        lit = min(lit, vec3(1.0));
    }
    if (water)
        lit *= 1.0 + 0.1 * sin(frame.tint.w * 2.1 + v_pos.x * 0.07 + v_pos.y * 0.09); // the glint of it
    vec3 rgb = c.rgb * lit;
    float k = frame.tint.x; // hurt and berserk: towards red, as the palette does
    out_color = vec4(rgb.r + (1.0 - rgb.r) * k, rgb.g * (1.0 - k), rgb.b * (1.0 - k), v_alpha);
    out_depth = v_depth;
}
