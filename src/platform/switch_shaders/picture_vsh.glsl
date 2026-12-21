#version 460

// The 2D picture: one rectangle, from the two corners in rect (x0, y0, x1, y1 in screen space) and
// the texture coordinates in uvr (u0, v0, u1, v1).
layout (location = 0) out vec2 outUv;

layout (std140, binding = 0) uniform Picture
{
    vec4 rect;
    vec4 uvr;
} u;

const vec2 corners[6] = vec2[](
    vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(1.0, 1.0),
    vec2(0.0, 0.0), vec2(1.0, 1.0), vec2(0.0, 1.0)
);

void main()
{
    vec2 c = corners[gl_VertexID];
    gl_Position = vec4(mix(u.rect.xy, u.rect.zw, c), 0.0, 1.0);
    outUv = mix(u.uvr.xy, u.uvr.zw, c);
}
