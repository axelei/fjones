#version 460

// The 3D view: positions are in view space (x right, y up, z ahead), perspective is made here.
// proj: 1 / tx, 1 / ty (negative where the screen's y runs down), the depth's scale and offset.
layout (location = 0) in vec3 inPos;
layout (location = 1) in vec2 inUv;
layout (location = 2) in vec4 inColor;

layout (location = 0) out vec2 outUv;
layout (location = 1) out vec4 outColor;
layout (location = 2) out float outZ;

layout (std140, binding = 0) uniform Scene
{
    vec4 proj;
} u;

void main()
{
    gl_Position = vec4(inPos.x * u.proj.x, inPos.y * u.proj.y, inPos.z * u.proj.z + u.proj.w, inPos.z);
    outUv = inUv;
    outColor = inColor;
    outZ = inPos.z;
}
