#version 460

// A texel with alpha 0 is a hole (palette index 255): it is left out, and so does not count for depth.
layout (location = 0) in vec2 inUv;
layout (location = 1) in vec4 inColor;

layout (location = 0) out vec4 outColor;

layout (binding = 0) uniform sampler2D tex;

void main()
{
    vec4 t = texture(tex, inUv);
    if (t.a < 0.5)
        discard;
    outColor = t * inColor;
}
