#version 450
// After the 3D view is drawn: ambient occlusion (corners and where things meet the floor go
// darker), a soft glow round what is very bright, and a vignette. Fed with the picture and,
// for each pixel, its distance along the view direction.

layout(location = 0) in vec2 v_ndc;

layout(set = 2, binding = 0) uniform sampler2D scene;
layout(set = 2, binding = 1) uniform sampler2D depth;

layout(set = 3, binding = 0) uniform Post {
    vec4 size;     // width, height, effects (0/1), focal length in pixels at distance 1
    vec4 amount;   // ambient occlusion, glow, vignette, unused
    vec4 motion;   // how far the view turned since the last frame, in pixels (x, y); w: on (0/1)
} post;

layout(location = 0) out vec4 out_color;

float depth_at(ivec2 p)
{
    ivec2 sz = ivec2(post.size.xy);
    return texelFetch(depth, clamp(p, ivec2(0), sz - 1), 0).r;
}

float noise(vec2 p)
{
    return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715))));
}

void main()
{
    vec2 uv = vec2(v_ndc.x * 0.5 + 0.5, 0.5 - v_ndc.y * 0.5);
    ivec2 px = ivec2(uv * post.size.xy);
    vec3 rgb = texelFetch(scene, clamp(px, ivec2(0), ivec2(post.size.xy) - 1), 0).rgb;
    if (post.motion.w > 0.5 && dot(post.motion.xy, post.motion.xy) > 1.0) {
        // Motion blur: the picture smeared along the way the view is turning.
        vec3 sum = vec3(0.0);
        const int M = 10;
        for (int i = 0; i < M; i++) {
            float f = (float(i) + 0.5) / float(M) - 0.5;
            ivec2 q = px + ivec2(round(post.motion.xy * f));
            sum += texelFetch(scene, clamp(q, ivec2(0), ivec2(post.size.xy) - 1), 0).rgb;
        }
        rgb = sum / float(M);
    }
    if (post.size.z < 0.5) {
        out_color = vec4(rgb, 1.0);
        return;
    }

    // --- ambient occlusion, from depth alone: a neighbour that is nearer than the plane
    // this pixel lies in hides some of the light.
    float d = depth_at(px);
    if (d < 5.0e5 && post.amount.x > 0.0) {
        float gx0 = d - depth_at(px - ivec2(1, 0)), gx1 = depth_at(px + ivec2(1, 0)) - d;
        float gy0 = d - depth_at(px - ivec2(0, 1)), gy1 = depth_at(px + ivec2(0, 1)) - d;
        vec2 grad = vec2(abs(gx0) < abs(gx1) ? gx0 : gx1, abs(gy0) < abs(gy1) ? gy0 : gy1);
        float radius = 28.0; // map units
        float rpx = clamp(radius * post.size.w / d, 2.0, 48.0);
        float n = noise(vec2(px)) * 6.2831853;
        float occ = 0.0;
        const int N = 14;
        for (int i = 0; i < N; i++) {
            float r = sqrt((float(i) + 0.5) / float(N)) * rpx;
            float a = float(i) * 2.399963 + n;
            vec2 off = vec2(cos(a), sin(a)) * r;
            float ds = depth_at(px + ivec2(round(off)));
            float expected = d + dot(grad, off);
            float gap = expected - ds;
            if (gap > 0.6 + 0.01 * d && gap < radius * 1.5)
                occ += 1.0 - gap / (radius * 1.5);
        }
        rgb *= 1.0 - post.amount.x * clamp(occ / float(N) * 1.6, 0.0, 1.0);
    }

    // --- glow: what is brighter than most things bleeds a little round it
    if (post.amount.y > 0.0) {
        float R = clamp(post.size.y * 0.035, 4.0, 60.0);
        vec3 glow = vec3(0.0);
        const int G = 18;
        for (int i = 0; i < G; i++) {
            float r = sqrt((float(i) + 0.5) / float(G)) * R;
            float a = float(i) * 2.399963;
            ivec2 q = px + ivec2(round(vec2(cos(a), sin(a)) * r));
            vec3 c = texelFetch(scene, clamp(q, ivec2(0), ivec2(post.size.xy) - 1), 0).rgb;
            float l = dot(c, vec3(0.3, 0.59, 0.11));
            glow += c * max(l - 0.7, 0.0) * (1.0 - r / R);
        }
        rgb += glow / float(G) * 3.2 * post.amount.y;
    }

    // --- vignette
    vec2 e = v_ndc * vec2(1.0, post.size.y / post.size.x * 1.25);
    rgb *= 1.0 - post.amount.z * smoothstep(0.55, 1.35, length(e));
    out_color = vec4(rgb, 1.0);
}
