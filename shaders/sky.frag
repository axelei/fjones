#version 450
// The sky as the software renderer shows it: a cylinder round the player,
// 1024 columns for the full turn, one texel a pixel at a 320 wide view,
// always full bright. Looking up past its top shows it again mirrored.

layout(location = 0) in vec2 v_ndc;

layout(set = 2, binding = 0) uniform sampler2D sky;

layout(set = 3, binding = 0) uniform Cam {
    vec4 fwd;
    vec4 right;
    vec4 up;
    vec4 params;   // tan(hfov/2), tan(vfov/2), rows per unit of tangent, unused
    vec4 size;     // sky width, height
} cam;

layout(location = 0) out vec4 out_color;
layout(location = 1) out float out_depth;

void main()
{
    vec3 ray = cam.fwd.xyz + cam.right.xyz * (v_ndc.x * cam.params.x) + cam.up.xyz * (v_ndc.y * cam.params.y);
    float az = atan(ray.y, ray.x);                       // 0 = east, counter-clockwise
    float col = floor(fract(az / 6.28318530718) * 1024.0);
    float row = 100.0 - cam.params.z * ray.z / max(length(ray.xy), 0.0001);
    if (row < 4.0)
        row = 8.0 - row;
    row = floor(row);
    row = row - cam.size.y * floor(row / cam.size.y);
    col = col - cam.size.x * floor(col / cam.size.x);
    vec4 c = texture(sky, (vec2(col, row) + 0.5) / cam.size.xy);
    float k = cam.size.z;
    out_color = vec4(c.r + (1.0 - c.r) * k, c.g * (1.0 - k), c.b * (1.0 - k), 1.0);
    out_depth = 1.0e6; // beyond everything
}
