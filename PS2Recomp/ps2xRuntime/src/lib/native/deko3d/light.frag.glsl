#version 460
// v191 RTX-like lighting (the user's request: RTX-like lighting and reflections, cheaper), in screen space
// over the 3D world (layers 1-3, before the layers drawn over it): ambient occlusion, one bounce of light and
// reflections, from the picture and its depth (native.vert writes depth = 1 - 0.1 / w, so w = 0.1 / (1 - d),
// the view depth in world units). The game's fog is already in the picture: each effect fades with the fog's
// own amount at its depth. Built twice: DEPTH_MS (the depth multisampled, sample 0 read) and plain.
//  30 at half size: rgb = light added, a = the picture's multiplier (occlusion x what the reflection hides)
//  32 at half size: 3 x 3 blur of mode 30's result that keeps depth edges
//  33 at full size (v213): the raw depth copied out (R32F), read by 30 / 32 / 31 through the plain shader
//  34 (v222) also writes the picture's even texels (RGBA8, second target), read by 30 for the albedo and bounce
//  31 at full size: mode 32's result read at this pixel (4 depth-weighted taps), laid over as
//     picture x a + rgb (blend One, SrcAlpha)
// u.directions[0] = projection (fx, fy, cx, cy: ndc = fx x / w + cx); [1] = fog (start, width, on, -);
// [2] = strengths (occlusion, bounce, reflection, radius in m); [3] = sizes (scene w, h, half w, h).
// params.zw = 1 / this target's size. alpha.x = the mode.
layout(std140,binding=0) uniform Material {
    mat4 clip, directions, colours;
    vec4 params, fog, fogColour, lod, alpha, debug, bgFog;
} u;
layout(binding=0) uniform sampler2D image;
#ifdef DEPTH_MS
layout(binding=1) uniform sampler2DMS depthImage;
float rawDepth(ivec2 p) { return texelFetch(depthImage, p, 0).r; }
#else
layout(binding=1) uniform sampler2D depthImage;
float rawDepth(ivec2 p) { return texelFetch(depthImage, p, 0).r; }
#endif
layout(location=0) out vec4 outputColour;
#if !defined(LIGHT_MODE) || LIGHT_MODE == 34
// v222: mode 34 also writes the picture's even texel to a second target (the half-size colour; v221's mode 37)
layout(location=1) out vec4 outputColour1;
#endif
// v215: the view depth (w) at half size, texel h = viewW(2h) (mode 34), for the passes that read depth at even pixels
layout(binding=2) uniform sampler2D halfDepth;
// v221: the picture at half size, texel h = the picture's texel 2h (v222: mode 34's second target; RGBA8 as the
// picture: the same values),
// read by mode 30 for the albedo (at 2 x its texel) and the bounce taps (at even pixels since v220)
layout(binding=3) uniform sampler2D halfColour;
#if !defined(AO_FULL_DEPTH) && !defined(FULL_COLOUR)
#define HALF_COLOUR 1
#endif
vec3 halfColourAt(ivec2 h) { return texelFetch(halfColour, clamp(h, ivec2(0), ivec2(u.directions[3].zw) - 1), 0).rgb; }

const float Sky = 1500.0;
vec2 sceneSize() { return u.directions[3].xy; }
float viewW(ivec2 p) {
    p = clamp(p, ivec2(0), ivec2(sceneSize()) - 1);
    float d = rawDepth(p);
    return d >= 0.999999 ? 1e9 : 0.1 / max(1.0 - d, 1e-7);
}
float viewWHalf(ivec2 h) {
    h = clamp(h, ivec2(0), ivec2(u.directions[3].zw) - 1);
    return texelFetch(halfDepth, h, 0).r;
}
// A full-size pixel centre and its depth to view space (camera at 0, w along +z).
vec3 viewPos(vec2 pix, float w) {
    vec4 pr = u.directions[0];
    vec2 ndc = pix / sceneSize() * 2.0 - 1.0;
    return vec3((ndc.x - pr.z) * w / pr.x, (ndc.y - pr.w) * w / pr.y, w);
}
vec2 project(vec3 v) {
    vec4 pr = u.directions[0];
    vec2 ndc = vec2(v.x * pr.x / v.z + pr.z, v.y * pr.y / v.z + pr.w);
    return (ndc * 0.5 + 0.5) * sceneSize();
}
// The fog's amount at this depth (zFog: clamp((w - start) / width)), and everything past 150 m fading out.
float fogAt(float w) {
    vec4 f = u.directions[1];
    float a = f.z > 0.5 ? clamp((w - f.x) / max(f.y, 1e-3), 0.0, 1.0) : 0.0;
    return max(a, smoothstep(150.0, 300.0, w));
}
float noise(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }

vec4 lightAt(ivec2 full) {
    float w = viewW(full);
    if (w > Sky) return vec4(0.0, 0.0, 0.0, 1.0);
    float fogged = fogAt(w);
    if (fogged > 0.995) return vec4(0.0, 0.0, 0.0, 1.0);
    vec2 pix = vec2(full) + 0.5;
    vec3 P = viewPos(pix, w);
    // The normal from the nearer neighbour on each axis (no smearing across depth edges).
    vec3 l = viewPos(pix - vec2(2.0, 0.0), viewW(full - ivec2(2, 0))), r = viewPos(pix + vec2(2.0, 0.0), viewW(full + ivec2(2, 0)));
    vec3 d = viewPos(pix - vec2(0.0, 2.0), viewW(full - ivec2(0, 2))), t = viewPos(pix + vec2(0.0, 2.0), viewW(full + ivec2(0, 2)));
    vec3 dx = abs(r.z - P.z) < abs(P.z - l.z) ? r - P : P - l;
    vec3 dy = abs(t.z - P.z) < abs(P.z - d.z) ? t - P : P - d;
    vec3 n = normalize(cross(dx, dy));
    if (dot(n, -P) < 0.0) n = -n;
#ifdef HALF_COLOUR
    vec3 albedo = halfColourAt(full >> 1); // full is even (mode 30 runs at 2 x its texel)
#else
    vec3 albedo = texture(image, pix / sceneSize()).rgb;
#endif
    vec4 s = u.directions[2];
    float radius = s.w;
    // Occlusion and bounced light: 12 samples on a spiral within `radius` metres around the point (v191b: 8).
    float pxPerUnit = u.directions[0].x / w * 0.5 * sceneSize().x;
    float reach = clamp(radius * pxPerUnit, 3.0, 160.0);
    float spin = noise(pix) * 6.2831853;
    float occ = 0.0; vec3 bounce = vec3(0.0);
    for (int i = 0; i < 12; ++i) {
        float a = spin + float(i) * 2.3999632;
        float k = sqrt((float(i) + 0.5) / 12.0);
        vec2 sp = pix + vec2(cos(a), sin(a)) * reach * k;
#ifdef AO_FULL_DEPTH
        ivec2 si = ivec2(sp);
        float ws = viewW(si);
#else
        // v220: the tap at the even pixel below it, its depth from the half-size view depth (mode 34: texel h =
        // viewW(2h), the same value): a quarter of the memory for these scattered reads (l30 is cache-bound: SSR off
        // saved only 0.3-0.7 ms of its 4.5-8.4). The spiral's taps (3-160 px out) move by at most one pixel.
        ivec2 hs = ivec2(floor(sp * 0.5));
        ivec2 si = hs * 2;
        float ws = viewWHalf(hs);
#endif
        if (ws > Sky) continue;
        vec3 v = viewPos(vec2(si) + 0.5, ws) - P;
        float len = length(v);
        if (len < 1e-4) continue;
        float c = dot(n, v) / len;
        float fall = 1.0 - clamp(len / (radius * 1.5), 0.0, 1.0);
        fall *= fall;
        occ += max(c - 0.15, 0.0) * fall;
#ifdef HALF_COLOUR
        if (c > 0.05) bounce += halfColourAt(hs) * c * fall; // v221: si = 2 hs
#else
        if (c > 0.05) bounce += texture(image, (vec2(si) + 0.5) / sceneSize()).rgb * c * fall;
#endif
    }
    // v191b (user: hardly shows): deeper (down to 0.2) and with more contrast (squared).
    float ao = clamp(1.0 - s.x * occ * (1.6 / 12.0), 0.2, 1.0);
    ao *= ao;
    vec3 add = bounce * (1.0 / 12.0) * albedo * s.y * (0.5 + 0.5 * ao);
    // Reflection: the view ray mirrored on the surface, marched in view space with growing steps, the first
    // place it passes behind what the picture shows (within a thickness) taken; grazing angles reflect most.
    float keep = 1.0;
    vec3 V = normalize(P), R = reflect(V, n);
    float fresnel = 0.03 + 0.97 * pow(1.0 - max(dot(n, -V), 0.0), 5.0);
    float want = fresnel * s.z;
    if (want > 0.01 && R.z > -0.25) {
        vec3 start = P + n * (0.02 * w * 0.05 + 0.02);
        // (v219 tried two march points per round + a diag path: l30 5.2 -> 7.1 ms, reverted; this pass is
        // register-bound: more code in it costs more than the waits it saves.)
        float step = 0.08 + w * 0.012, t0 = 0.0;
        for (int i = 0; i < 20; ++i) {
            float t1 = t0 + step;
            vec3 q = start + R * t1;
            if (q.z <= 0.05) break;
            vec2 sp = project(q);
            if (sp.x < 0.0 || sp.y < 0.0 || sp.x >= sceneSize().x || sp.y >= sceneSize().y) break;
            float ws = viewW(ivec2(sp));
            float behind = q.z - ws;
            if (behind > 0.0 && behind < max(0.3, step * 1.5) && ws < Sky) {
                // 4 halvings between the last two points
                float lo = t0, hi = t1;
                for (int j = 0; j < 4; ++j) {
                    float m = 0.5 * (lo + hi);
                    vec3 qm = start + R * m;
                    vec2 spm = project(qm);
                    if (qm.z - viewW(ivec2(spm)) > 0.0) hi = m; else lo = m;
                }
                vec2 hit = project(start + R * hi);
                vec2 edge = min(hit, sceneSize() - hit) / (0.12 * sceneSize());
                float fade = clamp(min(edge.x, edge.y), 0.0, 1.0) * (1.0 - float(i) / 20.0);
                float k = want * fade * (1.0 - fogAt(ws));
                add += texture(image, hit / sceneSize()).rgb * k;
                keep = 1.0 - k;
                break;
            }
            t0 = t1;
            step *= 1.35;
        }
    }
    float mul = ao * keep;
    mul = mix(mul, 1.0, fogged);
    add *= 1.0 - fogged;
    return vec4(add, mul);
}

void main() {
#ifdef LIGHT_MODE
    // v216: one build of this file per pass (the build's celosia_light_mNN): the other passes' code (and the
    // registers it needs) gone, the same arithmetic.
    const int mode = LIGHT_MODE;
#else
    int mode = int(u.alpha.x);
#endif
    ivec2 at = ivec2(gl_FragCoord.xy);
    if (mode == 30) { outputColour = lightAt(at * 2); return; }
    // v213: mode 33 copies the depth (sample 0 with MSAA) into an R32F target read by the other modes
    if (mode == 33) { outputColour = vec4(rawDepth(at), 0.0, 0.0, 1.0); return; }
    // v215: mode 34 (half size) the view depth at even pixels, as viewW(2 x this texel) reads it
#if !defined(LIGHT_MODE) || LIGHT_MODE == 34
    // v222: and the picture's texel at 2 x this one into the second target (read by mode 30): one pass, one wait
    if (mode == 34) { outputColour = vec4(viewW(at * 2), 0.0, 0.0, 1.0); outputColour1 = texelFetch(image, at * 2, 0); return; }
#endif
    ivec2 halfSize = ivec2(u.directions[3].zw);
    if (mode == 32) {
        float w0 = viewWHalf(at);
        vec4 sum = vec4(0.0); float total = 0.0;
        for (int y = -1; y <= 1; ++y)
            for (int x = -1; x <= 1; ++x) {
                ivec2 h = clamp(at + ivec2(x, y), ivec2(0), halfSize - 1);
                float wh = viewWHalf(h);
                float k = (x == 0 && y == 0 ? 2.0 : 1.0) * exp(-abs(wh - w0) / (0.04 * w0 + 0.05));
                sum += texelFetch(image, h, 0) * k; total += k;
            }
        outputColour = sum / max(total, 1e-4);
        return;
    }
    // mode 31: the halfSize-size result at this pixel, from the 4 nearest texels weighted by depth likeness
    float w0 = viewW(at);
    if (w0 > Sky) { outputColour = vec4(0.0, 0.0, 0.0, 1.0); return; }
    vec2 hc = (vec2(at) + 0.5) * 0.5 - 0.5;
    ivec2 base = ivec2(floor(hc));
    vec2 f = hc - vec2(base);
    vec4 sum = vec4(0.0); float total = 0.0;
    for (int y = 0; y <= 1; ++y)
        for (int x = 0; x <= 1; ++x) {
            ivec2 h = clamp(base + ivec2(x, y), ivec2(0), halfSize - 1);
            float bil = (x == 0 ? 1.0 - f.x : f.x) * (y == 0 ? 1.0 - f.y : f.y) + 1e-3;
            float k = bil * exp(-abs(viewWHalf(h) - w0) / (0.03 * w0 + 0.05));
            sum += texelFetch(image, h, 0) * k; total += k;
        }
    outputColour = total > 1e-3 ? sum / total : vec4(0.0, 0.0, 0.0, 1.0);
}
