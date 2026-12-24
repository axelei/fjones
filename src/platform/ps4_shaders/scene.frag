#version 100
precision mediump float;
varying vec2 vUv;
varying vec4 vColor;
varying float vZ;
uniform sampler2D tex;
void main()
{
    vec4 t = texture2D(tex, vUv);
    if (t.a < 0.5)
        discard;
    gl_FragColor = t * vColor;
}
