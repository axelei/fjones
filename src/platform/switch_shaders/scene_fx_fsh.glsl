#version 460

// As scene_fsh, and the distance along the view direction goes to the second target (for the effects).
layout (location = 0) in vec2 inUv;
layout (location = 1) in vec4 inColor;
layout (location = 2) in float inZ;

layout (location = 0) out vec4 outColor;
layout (location = 1) out float outDist;

layout (binding = 0) uniform sampler2D tex;

void main()
{
    vec4 t = texture(tex, inUv);
    if (t.a < 0.5)
        discard;
    outColor = t * inColor;
    outDist = inZ;
}
