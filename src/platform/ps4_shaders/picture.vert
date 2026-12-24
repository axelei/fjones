#version 100
attribute vec2 inPos;
attribute vec2 inUv;
varying vec2 vUv;
void main()
{
    gl_Position = vec4(inPos, 0.0, 1.0);
    vUv = inUv;
}
