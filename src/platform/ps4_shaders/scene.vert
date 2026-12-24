#version 100
attribute vec3 inPos;
attribute vec2 inUv;
attribute vec4 inColor;
uniform vec4 proj;
varying vec2 vUv;
varying vec4 vColor;
varying float vZ;
void main()
{
    gl_Position = vec4(inPos.x * proj.x, inPos.y * proj.y, inPos.z * proj.z + proj.w, inPos.z);
    vUv = inUv;
    vColor = inColor;
    vZ = inPos.z;
}
