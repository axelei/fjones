#version 450
// The 3D scene: walls and floors from the level, sprites and marks. Vertices
// are in map units, the texture coordinates in texels (not wrapped: the
// fragment shader wraps them inside the texture's rectangle of the atlas).

layout(location = 0) in vec3 in_pos;
layout(location = 1) in vec2 in_uv;
layout(location = 2) in vec4 in_rect;   // the texture's rectangle in the atlas, texels
layout(location = 3) in float in_light; // 0..255, the sector's light level; negative: full bright
layout(location = 4) in float in_alpha; // 1 solid, less: see-through
layout(location = 5) in float in_mask;  // which of the moving lights reach this surface (bits)

layout(set = 1, binding = 0) uniform Frame {
    mat4 view_proj;
    vec4 atlas;       // atlas width, height, 0, 0
} frame;

layout(location = 0) out vec2 v_uv;
layout(location = 1) flat out vec4 v_rect;
layout(location = 2) out float v_light;
layout(location = 3) out float v_depth;
layout(location = 4) out vec3 v_pos;
layout(location = 5) out float v_alpha;
layout(location = 6) flat out float v_mask;

void main()
{
    vec4 p = frame.view_proj * vec4(in_pos, 1.0);
    gl_Position = p;
    v_uv = in_uv;
    v_rect = in_rect;
    v_light = in_light;
    v_depth = p.w; // distance along the view direction
    v_pos = in_pos;
    v_alpha = in_alpha;
    v_mask = in_mask;
}
