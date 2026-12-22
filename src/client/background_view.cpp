// SPDX-License-Identifier: GPL-3.0-only OR LicenseRef-Merkoba-Commercial
// Copyright (C) 2026 Merkoba

#include "client/background_view.h"

#include "client/theme.h"
#include "common/logging.h"
#include "config/settings.h"

#include <QEvent>
#include <QOpenGLBuffer>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QRandomGenerator>
#include <QTimer>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace matute::client {

namespace {

constexpr int kFps = 30;

// While paused (window hidden, minimized or unfocused with
// background.pause-unfocused) the timer only polls for the window coming
// back, so it ticks slowly instead of waking the process kFps times a second.
constexpr int kPausedPollMs = 250;

// The feedback buffers' resolution against the widget's device pixels: the
// presets are soft, and a quarter of the pixels is a quarter of the work.
constexpr double kBufferScale = 0.5;

// Longest step one frame may take (after a stall, the animation doesn't jump).
constexpr double kMaxStepSeconds = 0.1;

// How long a change of preset takes to fade from the old one to the new;
// shorter when it comes from switching tabs, which must feel immediate.
constexpr double kFadeSeconds = 2.5;
constexpr double kQuickFadeSeconds = 0.6;

constexpr QLatin1StringView kRandom("random");

// GL_RGBA16F: half-float buffers keep slow fades smooth (8 bits band and
// leave ghosts). Not in every GL header Qt ships, so spelled out.
constexpr GLenum kRgba16F = 0x881A;

// A full-screen quad as a triangle strip, in clip space.
constexpr std::array<GLfloat, 8> kQuad = {-1, -1, 1, -1, -1, 1, 1, 1};

// Shaders use the subset GLSL 1.20 (desktop) and GLSL ES 1.00 share, so
// they build on any context Qt gives us; versionHeader() picks the line.
constexpr const char* kVertexShader = R"(
attribute vec2 aPosition;
varying vec2 vUv;

void main()
{
    vUv = aPosition * 0.5 + 0.5;
    gl_Position = vec4(aPosition, 0.0, 1.0);
}
)";

// Shared by every preset: the previous frame, the animation time in
// seconds, how many nominal frames this step covers (uStep: 1 at speed 1 and
// kFps; feedback presets scale their per-frame zoom, fade and blend by it, so
// speed and dropped frames affect them like the time-based ones), the buffer
// size in pixels, and hue/noise helpers. A preset defines vec3 frame(vec2 uv),
// the color of uv in the next frame.
constexpr const char* kPresetPrelude = R"(
uniform sampler2D uPrev;
uniform float uTime;
uniform float uStep;
uniform vec2 uResolution;
varying vec2 vUv;

const float kTau = 6.28318530718;

// A smooth rainbow: t in [0, 1) goes once around the hue circle.
vec3 hue(float t)
{
    return 0.5 + 0.5 * cos(kTau * (t + vec3(0.0, 0.33, 0.67)));
}

// Pseudo-random 0..1 per point (no integer ops: GLSL ES 1.00).
float hash(vec2 p)
{
    p = fract(p * vec2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return fract(p.x * p.y);
}

// Smooth value noise, 0..1.
float noise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float bottom = mix(hash(i), hash(i + vec2(1.0, 0.0)), u.x);
    float top = mix(hash(i + vec2(0.0, 1.0)), hash(i + vec2(1.0, 1.0)), u.x);
    return mix(bottom, top, u.y);
}

// Five octaves of noise, about 0..1.
float fbm(vec2 p)
{
    float value = 0.0;
    float amplitude = 0.5;

    for (int i = 0; i < 5; ++i) {
        value += amplitude * noise(p);
        p = p * 2.03 + vec2(1.7, 9.2);
        amplitude *= 0.5;
    }

    return value;
}

// color with its hue turned by angle radians (a rotation around the grey
// axis); feedback presets apply a little every frame so trails run through
// the rainbow as they age.
vec3 hueShift(vec3 color, float angle)
{
    const vec3 kGrey = vec3(0.57735);
    return color * cos(angle) + cross(kGrey, color) * sin(angle) + kGrey * dot(kGrey, color) * (1.0 - cos(angle));
}

// A rotation by angle radians.
mat2 turn(float angle)
{
    return mat2(cos(angle), sin(angle), -sin(angle), cos(angle));
}
)";

constexpr const char* kPresetMain = R"(
void main()
{
    gl_FragColor = vec4(frame(vUv), 1.0);
}
)";

// Interfering sine waves through a dusky palette (navy, violet, teal,
// rose) that slowly shifts. No feedback.
constexpr const char* kPlasma = R"(
vec3 frame(vec2 uv)
{
    vec2 p = (uv - 0.5) * vec2(uResolution.x / uResolution.y, 1.0) * 3.0;
    float t = uTime * 0.25;
    float v = sin(p.x * 1.3 + t * 1.7);
    v += sin(p.y * 1.7 - t * 1.3);
    v += sin((p.x + p.y) * 0.9 + t);
    v += sin(length(p + vec2(sin(t * 0.7), cos(t * 0.5)) * 1.5) * 2.2 - t * 2.0);
    float s = 0.5 + 0.125 * v;

    // Bands of the field get colors; teal and rose take turns.
    vec3 color = mix(vec3(0.02, 0.03, 0.09), vec3(0.24, 0.09, 0.40), smoothstep(0.25, 0.6, s));
    color = mix(color, vec3(0.04, 0.32, 0.42), smoothstep(0.55, 0.8, s) * (0.5 + 0.5 * sin(t * 0.31)));
    color = mix(color, vec3(0.52, 0.14, 0.34), smoothstep(0.55, 0.8, s) * (0.5 - 0.5 * sin(t * 0.31)));
    return mix(color, vec3(0.75, 0.55, 0.85), smoothstep(0.82, 1.0, s) * 0.5);
}
)";

// Milkdrop-style feedback: the previous frame is zoomed, turned and
// wobbled, then faded, and new light is drawn over it, so everything leaves
// streaming trails.
constexpr const char* kDrift = R"(
vec3 frame(vec2 uv)
{
    float aspect = uResolution.x / uResolution.y;
    vec2 c = (uv - 0.5) * vec2(aspect, 1.0);
    float t = uTime;
    float r = length(c);

    // Sampling closer to the center makes the old image grow outward.
    float angle = (0.004 + 0.006 * sin(t * 0.11)) * uStep;
    vec2 w = mat2(cos(angle), sin(angle), -sin(angle), cos(angle)) * c;
    w *= pow(0.988 + 0.006 * sin(t * 0.17 + r * 3.0), uStep);
    w += 0.0025 * uStep * vec2(sin(c.y * 7.0 + t * 0.6), cos(c.x * 6.0 - t * 0.5));
    vec3 color = texture2D(uPrev, w / vec2(aspect, 1.0) + 0.5).rgb;

    // Fade, with a small floor so trails reach black.
    color = max(color * pow(0.972, uStep) - 0.001 * uStep, 0.0);

    // Three orbiting glows: a hot core and a soft halo.
    for (int i = 0; i < 3; ++i) {
        float fi = float(i);
        vec2 orbit = vec2(sin(t * (0.23 + 0.07 * fi) + fi * 2.1), cos(t * (0.19 + 0.05 * fi) + fi * 1.3));
        vec2 d = c - orbit * vec2(0.42 * aspect, 0.32);
        float glow = exp(-dot(d, d) * 900.0) * 0.35 + exp(-dot(d, d) * 60.0) * 0.02;
        color += hue(t * 0.02 + fi * 0.33) * glow * uStep;
    }

    // A thin waving line across the middle, fading toward the sides; the
    // zoom turns it into ribbons.
    float wave = c.y - 0.22 * sin(c.x * 2.5 + t * 0.7) * sin(t * 0.13 + 1.0);
    float sides = 1.0 - smoothstep(0.2, 1.0, abs(c.x) / aspect * 2.0);
    color += hue(t * 0.02 + 0.5 + c.x * 0.15) * exp(-wave * wave * 20000.0) * 0.25 * sides * uStep;

    // Keep it from washing out to white where trails pile up.
    return min(color, vec3(0.9));
}
)";

// Ink in water: noise warped by noise warped by noise, slowly flowing, in
// navy, teal, plum and a little sand.
constexpr const char* kInk = R"(
vec3 frame(vec2 uv)
{
    vec2 p = (uv - 0.5) * vec2(uResolution.x / uResolution.y, 1.0) * 2.5;
    float t = uTime * 0.05;
    vec2 q = vec2(fbm(p + t), fbm(p + vec2(5.2, 1.3) - t));
    vec2 r = vec2(fbm(p + 4.0 * q + vec2(1.7, 9.2) + t * 1.5), fbm(p + 4.0 * q + vec2(8.3, 2.8) - t));
    float f = fbm(p + 4.0 * r);
    vec3 color = mix(vec3(0.02, 0.03, 0.08), vec3(0.08, 0.26, 0.36), clamp(f * f * 2.0, 0.0, 1.0));
    color = mix(color, vec3(0.36, 0.11, 0.32), clamp(length(q) * 0.6, 0.0, 1.0) * 0.6);
    color = mix(color, vec3(0.78, 0.62, 0.45), clamp(r.x * r.x, 0.0, 1.0) * 0.25);
    return color * (0.5 + f * 1.6);
}
)";

// A starfield rushing outward: five layers of stars on grids that grow as
// each layer comes closer, then wraps back to the distance.
constexpr const char* kStars = R"(
vec3 frame(vec2 uv)
{
    vec2 c = (uv - 0.5) * vec2(uResolution.x / uResolution.y, 1.0);
    float t = uTime * 0.05;
    vec3 color = vec3(0.005, 0.008, 0.02) + vec3(0.02, 0.01, 0.04) * (1.0 - length(c));

    for (int i = 0; i < 5; ++i) {
        float fi = float(i);
        float depth = fract(t + fi * 0.2);
        float scale = mix(16.0, 1.0, depth);
        float fade = smoothstep(0.0, 0.4, depth) * (1.0 - smoothstep(0.85, 1.0, depth));
        vec2 p = c * scale + fi * 7.3;
        vec2 id = floor(p);
        float h = hash(id + fi * 13.0);
        vec2 offset = vec2(h, fract(h * 34.7)) - 0.5;
        vec2 d = fract(p) - 0.5 - offset * 0.6;
        float size = 0.05 + 0.06 * fract(h * 91.3);
        float star = exp(-dot(d, d) / (size * size)) * step(0.45, fract(h * 7.1));
        vec3 tint = mix(vec3(0.75, 0.82, 1.0), hue(h), 0.35);
        color += tint * star * fade * (0.35 + depth);
    }

    return color;
}
)";

// A kaleidoscope: the plane folded into six mirrored wedges that turn
// slowly, a pattern of waves and noise in the fold, and the previous frame
// blended in for soft motion trails.
constexpr const char* kKaleido = R"(
vec3 frame(vec2 uv)
{
    vec2 c = (uv - 0.5) * vec2(uResolution.x / uResolution.y, 1.0);
    float t = uTime * 0.25;
    float r = length(c);
    float wedge = kTau / 6.0;
    float angle = mod(atan(c.y, c.x) + t * 0.2, wedge);
    angle = abs(angle - wedge * 0.5);
    vec2 k = vec2(cos(angle), sin(angle)) * r;

    // Petals: rings rippling outward, bent by the folded angle, crossed by
    // a lattice; thin bright edges where they meet.
    float petals = sin(r * 22.0 - t * 3.0 + sin(angle * 6.0 + t) * 2.5);
    float lattice = sin(k.x * 16.0 + t) * sin(k.y * 16.0 - t * 0.7);
    float field = petals + lattice * 0.8 + (fbm(k * 4.0 + t * 0.2) - 0.5) * 0.8;
    float shape = smoothstep(0.4, 1.2, field) + (1.0 - smoothstep(0.0, 0.12, abs(field - 0.3))) * 0.5;
    vec3 color = hue(r * 0.5 - t * 0.06 + angle * 0.1) * shape * 0.6;
    color *= 1.0 - smoothstep(0.35, 1.0, r) * 0.7;
    return mix(color, texture2D(uPrev, uv).rgb, pow(0.6, uStep));
}
)";

// Retro horizon: a perspective grid scrolling toward you under a striped
// setting sun, in purple and pink.
constexpr const char* kHorizon = R"(
vec3 frame(vec2 uv)
{
    float aspect = uResolution.x / uResolution.y;
    float t = uTime * 0.4;
    float horizon = 0.4;
    vec3 color = mix(vec3(0.22, 0.05, 0.26), vec3(0.01, 0.01, 0.04), smoothstep(horizon, 1.0, uv.y));

    // The sun, cut by bands that thicken toward the horizon.
    vec2 sun = vec2((uv.x - 0.5) * aspect, uv.y - horizon - 0.14);
    float disc = 1.0 - smoothstep(0.17, 0.18, length(sun));
    float cut = step(0.0, sun.y) + (1.0 - step(0.0, sun.y)) * step(0.35 - sun.y * 3.0, fract(uv.y * 45.0));
    color += mix(vec3(0.95, 0.3, 0.55), vec3(1.0, 0.75, 0.3), smoothstep(-0.15, 0.17, sun.y)) * disc * min(cut, 1.0) * 0.8;

    if (uv.y < horizon) {
        float y = horizon - uv.y;
        float z = 0.12 / y;
        vec2 g = vec2((uv.x - 0.5) * aspect * z, z) * 4.0 + vec2(0.5, t * 2.0);
        vec2 gf = abs(fract(g) - 0.5);

        // Line widths in grid units for an even width on screen: x grows
        // with depth, depth with its square.
        float wx = 0.012 * aspect * z * 4.0;
        float wz = 0.006 * z * z / 0.12 * 4.0;
        float lines = max(1.0 - smoothstep(wx * 0.5, wx, 0.5 - gf.x), 1.0 - smoothstep(wz * 0.5, wz, 0.5 - gf.y));
        color = vec3(0.03, 0.0, 0.05) + vec3(0.95, 0.25, 0.85) * lines * exp(-z * 0.25) * 0.75;
    }

    // Haze along the horizon line.
    return color + vec3(0.6, 0.15, 0.5) * exp(-abs(uv.y - horizon) * 40.0) * 0.35;
}
)";

// Northern lights: three curtains of green light fading up into violet,
// their lower edges waving and their rays shimmering, over a night sky with
// a few twinkling stars.
constexpr const char* kAurora = R"(
vec3 frame(vec2 uv)
{
    float aspect = uResolution.x / uResolution.y;
    vec2 p = vec2((uv.x - 0.5) * aspect, uv.y);
    float t = uTime * 0.06;
    vec3 color = mix(vec3(0.01, 0.02, 0.05), vec3(0.02, 0.01, 0.06), uv.y);

    // Stars: one per grid cell at most, each twinkling at its own pace.
    vec2 grid = p * 60.0;
    float h = hash(floor(grid));
    vec2 d = fract(grid) - 0.5 - (vec2(h, fract(h * 34.7)) - 0.5) * 0.6;
    float twinkle = 0.6 + 0.4 * sin(uTime * (0.5 + h * 2.0) + h * 40.0);
    color += vec3(0.7, 0.8, 1.0) * exp(-dot(d, d) * 90.0) * step(0.8, fract(h * 7.1)) * twinkle * 0.5;

    for (int i = 0; i < 3; ++i) {
        float fi = float(i);
        float x = p.x * (0.9 + 0.3 * fi) + fi * 3.7;

        // The curtain's lower edge: sharp below, a long fade above.
        float edge = 0.3 + 0.12 * fi + 0.36 * (fbm(vec2(x * 0.8 + t * (1.0 + 0.3 * fi), t * 0.7 + fi * 5.0)) - 0.5);
        float above = uv.y - edge;
        float curtain = smoothstep(0.0, 0.04, above) * exp(-max(above, 0.0) * (2.6 - 0.4 * fi));

        // Rays: noise stretched along the height, wide bands and fine ones.
        float rays = 0.45 + 0.55 * noise(vec2(x * 9.0 + t * 3.0, above * 1.5 + t * 2.0 + fi * 9.0));
        rays *= 0.6 + 0.4 * noise(vec2(x * 30.0 - t * 4.0, fi * 3.0));
        vec3 tint = mix(vec3(0.1, 0.85, 0.5), vec3(0.45, 0.2, 0.8), smoothstep(0.0, 0.45, above));
        color += tint * curtain * rays * (0.95 - 0.15 * fi);
    }

    return color;
}
)";

// Rain on a dark pond: drops land at random spots and their rings spread
// and fade. Two grids of cells, each cell with one drop that lands somewhere
// new every cycle; a point sums the rings of its own cell and its neighbors.
constexpr const char* kRain = R"(
vec3 frame(vec2 uv)
{
    vec2 p = (uv - 0.5) * vec2(uResolution.x / uResolution.y, 1.0) * 3.0;
    float height = 0.0;

    for (int layer = 0; layer < 2; ++layer) {
        float fl = float(layer);
        vec2 q = p * (1.0 + 0.35 * fl) + fl * 17.3;
        vec2 cell = floor(q);

        for (int j = -1; j <= 1; ++j) {
            for (int i = -1; i <= 1; ++i) {
                vec2 id = cell + vec2(float(i), float(j));
                float h = hash(id + fl * 31.0);
                float clock = uTime / (4.0 + 4.0 * h) + h * 10.0;
                float cycle = floor(clock);
                float age = fract(clock);
                vec2 center = id + 0.5 + (vec2(hash(id + cycle * 1.7), hash(id.yx + cycle * 2.3 + 5.0)) - 0.5) * 0.8;

                // A ring never grows past the neighboring cells, and is
                // gone by the time its drop lands again.
                float w = length(q - center) - age;
                float fade = smoothstep(0.0, 0.05, age) * (1.0 - age) * (1.0 - age);
                height += cos(w * 30.0) * exp(-w * w * 60.0) * fade;
            }
        }
    }

    // Still water with a slow shimmer; crests catch the light.
    vec3 color = mix(vec3(0.01, 0.04, 0.07), vec3(0.03, 0.1, 0.14), fbm(p * 0.6 + uTime * 0.02));
    color *= 1.0 + height * 0.8;
    float crest = max(height, 0.0);
    return color + vec3(0.35, 0.6, 0.7) * crest * crest * 0.6;
}
)";

// Misty mountains at dusk: five ridges drifting sideways at different
// speeds (the near ones faster), darker toward the front, with mist pooled
// in the valleys between them and a pale moon in the sky.
constexpr const char* kMist = R"(
vec3 frame(vec2 uv)
{
    float aspect = uResolution.x / uResolution.y;
    float x = (uv.x - 0.5) * aspect;
    float t = uTime * 0.02;
    vec3 color = mix(vec3(0.42, 0.2, 0.3), vec3(0.03, 0.04, 0.12), smoothstep(0.35, 1.0, uv.y));

    // The moon: a disc and its halo.
    float moon = length(vec2(x - 0.28 * aspect, uv.y - 0.74));
    color += vec3(0.9, 0.8, 0.7) * (1.0 - smoothstep(0.045, 0.05, moon)) * 0.5;
    color += vec3(0.5, 0.3, 0.35) * exp(-moon * 7.0) * 0.25;

    for (int i = 0; i < 5; ++i) {
        float fi = float(i);
        float depth = fi / 4.0;
        float along = x * mix(2.2, 0.9, depth) + t * (0.3 + depth * 1.2) + fi * 11.0;
        float ridge = mix(0.56, 0.12, depth) + mix(0.2, 0.32, depth) * (fbm(vec2(along, fi * 3.1)) - 0.5);
        vec3 layer = mix(vec3(0.3, 0.16, 0.3), vec3(0.015, 0.02, 0.05), depth);
        layer += vec3(0.25, 0.15, 0.22) * (1.0 - depth) * smoothstep(0.0, 0.25, ridge - uv.y) * 0.5;
        color = mix(color, layer, 1.0 - smoothstep(0.0, 0.004, uv.y - ridge));
    }

    return color;
}
)";

// A fractal mandala texture from video feedback: the plane is folded into
// mirrored wedges, and each frame shows the previous one inside every wedge,
// smaller, turned and hue-shifted. Rings, spokes and a lattice of cells seed
// it across the whole plane, and lookups that fall off the screen mirror
// back in, so copies of copies fill the background with lace that reshapes
// as the fold's parameters drift.
constexpr const char* kMandala = R"(
vec3 frame(vec2 uv)
{
    // Below 1 shows the middle of the pattern enlarged.
    const float kZoom = 0.6;
    vec2 extent = vec2(uResolution.x / uResolution.y, 1.0) * kZoom;
    vec2 c = (uv - 0.5) * extent;
    float t = uTime;
    float r = length(c);
    float wedge = kTau / 8.0;
    float a = abs(mod(atan(c.y, c.x) + t * 0.05, wedge) - wedge * 0.5);
    vec2 k = vec2(cos(a), sin(a)) * r;

    // Where this point looks in the previous frame: scaling up from a
    // point along the wedge shows the whole picture again, smaller.
    vec2 w = turn(0.6 + 0.3 * sin(t * 0.07)) * (k - vec2(0.22 + 0.06 * sin(t * 0.11), 0.0)) * (1.6 + 0.25 * sin(t * 0.09));
    vec2 s = abs(mod(w / extent + 1.5, 2.0) - 1.0);
    vec3 nested = hueShift(texture2D(uPrev, s).rgb, 0.9) * 0.74;

    // The seed: breathing rings every 0.3, a spoke down the middle of each
    // wedge and a lattice of soft cells.
    float off = (fract(r / 0.3 - 0.15 * sin(t * 0.5)) - 0.5) * 0.3 * 40.0;
    float spoke = exp(-k.y * k.y * 20000.0) * smoothstep(0.02, 0.1, r);
    float cells = smoothstep(0.45, 1.0, sin(k.x * 24.0 - t * 0.8) * cos(k.y * 24.0 + t * 0.5));
    vec3 color = hue(t * 0.04 + r * 0.8) * (exp(-off * off) * 0.5 + spoke * 0.35) + hue(t * 0.04 + r * 0.8 + 0.4) * cells * 0.22 + nested;

    // Eased toward the new picture, so changes ripple down the levels.
    return min(mix(color, texture2D(uPrev, uv).rgb, pow(0.7, uStep)), vec3(0.95));
}
)";

// Liquid acid: the previous frame is carried along a swirling flow (its
// direction from slowly changing noise), its hue turning as it goes, while
// the nodes of three interfering waves keep injecting thin neon lines that
// smear into marbling.
constexpr const char* kAcid = R"(
vec3 frame(vec2 uv)
{
    float aspect = uResolution.x / uResolution.y;
    vec2 c = (uv - 0.5) * vec2(aspect, 1.0);
    vec2 p = c * 2.5;
    float t = uTime;
    float direction = fbm(p + vec2(t * 0.04, -t * 0.03)) * kTau * 2.0;
    vec2 w = c * pow(0.997, uStep) - vec2(cos(direction), sin(direction)) * 0.004 * uStep;
    vec3 color = hueShift(texture2D(uPrev, w / vec2(aspect, 1.0) + 0.5).rgb, 0.03 * uStep);
    color = max(color * pow(0.965, uStep) - 0.001 * uStep, 0.0);
    float v = sin(p.x * 4.0 + t * 0.5) + sin(p.y * 5.0 - t * 0.65) + sin(length(p) * 8.0 - t);
    color += hue(fbm(p * 0.8 - t * 0.02) * 1.5 + t * 0.05) * exp(-v * v * 40.0) * 0.07 * uStep;
    return min(color, vec3(0.9));
}
)";

// A night sea: six rows of swells, small and slow in the distance, tall and
// quick up close, each darker than the one behind it and lit along its crest.
constexpr const char* kWaves = R"(
vec3 frame(vec2 uv)
{
    float aspect = uResolution.x / uResolution.y;
    float x = (uv.x - 0.5) * aspect;
    float t = uTime * 0.3;
    vec3 color = mix(vec3(0.05, 0.09, 0.2), vec3(0.01, 0.015, 0.05), smoothstep(0.45, 1.0, uv.y));

    for (int i = 0; i < 6; ++i) {
        float fi = float(i);
        float depth = fi / 5.0;
        float frequency = mix(9.0, 2.5, depth);
        float swell = sin(x * frequency + t * (0.6 + depth) + fi * 2.3) + 0.5 * sin(x * frequency * 2.3 - t * (0.9 + depth) + fi * 5.1);
        float below = mix(0.52, 0.06, depth) + mix(0.012, 0.045, depth) * swell - uv.y;
        vec3 layer = mix(vec3(0.05, 0.16, 0.26), vec3(0.01, 0.03, 0.07), depth);

        // Light along the crest, fading down the wave's face.
        layer += vec3(0.25, 0.5, 0.6) * exp(-max(below, 0.0) * mix(90.0, 30.0, depth)) * 0.35;
        color = mix(color, layer, smoothstep(0.0, 0.004, below));
    }

    return color;
}
)";

// Living cells: a Voronoi pattern whose points wander slowly. Each cell has
// its own tint and breathes at its own pace; the walls between them glow.
constexpr const char* kCells = R"(
vec3 frame(vec2 uv)
{
    vec2 p = (uv - 0.5) * vec2(uResolution.x / uResolution.y, 1.0) * 4.0;
    float t = uTime * 0.15;
    vec2 cell = floor(p);
    float nearest = 8.0;
    float second = 8.0;
    float id = 0.0;

    for (int j = -1; j <= 1; ++j) {
        for (int i = -1; i <= 1; ++i) {
            vec2 n = cell + vec2(float(i), float(j));
            float h = hash(n);
            vec2 point = n + 0.5 + 0.4 * vec2(sin(t * (0.6 + h) + h * 40.0), cos(t * (0.5 + fract(h * 7.3)) + h * 23.0));
            float d = length(p - point);

            if (d < nearest) {
                second = nearest;
                nearest = d;
                id = h;
            } else if (d < second) {
                second = d;
            }
        }
    }

    // 0 on the wall between the two nearest points, growing into the cell.
    float inside = second - nearest;
    vec3 tint = mix(vec3(0.05, 0.2, 0.3), vec3(0.3, 0.1, 0.35), id);
    vec3 color = tint * (0.25 + 0.5 * smoothstep(0.0, 0.9, inside)) * (0.6 + 0.4 * sin(t * 2.0 + id * 30.0));
    return color + vec3(0.35, 0.7, 0.8) * exp(-inside * inside * 600.0) * 0.35;
}
)";

// A honeycomb: hexagons that light up and fade, each at its own pace, with
// a slow wave of light spreading out from the middle and faint outlines.
constexpr const char* kHex = R"(
vec3 frame(vec2 uv)
{
    vec2 p = (uv - 0.5) * vec2(uResolution.x / uResolution.y, 1.0) * 9.0;
    float t = uTime;

    // Two offset rectangular grids give the hexagons' centers: the nearer
    // of the two is this point's hexagon.
    const vec2 kStep = vec2(1.0, 1.7320508);
    vec2 a = mod(p, kStep) - kStep * 0.5;
    vec2 b = mod(p - kStep * 0.5, kStep) - kStep * 0.5;
    vec2 g = dot(a, a) < dot(b, b) ? a : b;

    // The center as whole numbers, so every pixel of a hexagon hashes alike.
    vec2 id = floor(vec2((p.x - g.x) * 2.0, (p.y - g.y) / 0.8660254) + 0.5);
    float h = hash(id * 0.37 + 3.1);

    // 0 on the hexagon's border, 0.5 at its center.
    vec2 q = abs(g);
    float inside = 0.5 - max(dot(q, vec2(0.5, 0.8660254)), q.x);
    float pulse = pow(0.5 + 0.5 * sin(t * (0.2 + 0.5 * h) + h * 50.0), 4.0);
    float wave = 0.5 + 0.5 * sin(length(id) * 0.35 - t * 0.4);
    vec3 tint = hue(0.55 + 0.15 * h + t * 0.005);
    vec3 color = vec3(0.01, 0.015, 0.03) + tint * (pulse * 0.35 + wave * 0.08) * smoothstep(0.0, 0.08, inside);
    return color + tint * (1.0 - smoothstep(0.0, 0.04, inside)) * 0.12;
}
)";

// Silk: a dozen fine glowing threads that wave together across the screen,
// spreading apart and gathering again, with the previous frame blended in
// so they leave a soft blur.
constexpr const char* kSilk = R"(
vec3 frame(vec2 uv)
{
    vec2 c = (uv - 0.5) * vec2(uResolution.x / uResolution.y, 1.0);
    float t = uTime * 0.2;
    vec3 color = vec3(0.01, 0.01, 0.03);

    for (int i = 0; i < 12; ++i) {
        float fi = float(i);
        float phase = fi * 0.17;
        float y = 0.28 * sin(c.x * 1.6 + t + phase * 3.0) * sin(t * 0.31 + phase * 2.0);
        y += 0.12 * sin(c.x * 3.7 - t * 0.7 + phase * 5.0) + (fi - 5.5) * 0.012;
        float d = c.y - y;
        color += hue(0.6 + phase * 0.25 + t * 0.03) * (exp(-d * d * 9000.0) * 0.22 + exp(-d * d * 150.0) * 0.025);
    }

    return mix(min(color, vec3(0.9)), texture2D(uPrev, uv).rgb, pow(0.8, uStep));
}
)";

// A tunnel: rings and eight spokes on its wall slide toward you, the spokes
// twisting along the way, colored by depth and dark at the far end.
constexpr const char* kTunnel = R"(
vec3 frame(vec2 uv)
{
    vec2 c = (uv - 0.5) * vec2(uResolution.x / uResolution.y, 1.0);
    float t = uTime * 0.15;
    float r = length(c) + 0.0001;
    float depth = 1.2 / r + t * 3.0;
    float around = atan(c.y, c.x) / kTau * 8.0 + sin(depth * 0.08 + t) * 0.8;
    float rings = smoothstep(0.38, 0.5, abs(fract(depth) - 0.5));
    float spokes = smoothstep(0.38, 0.5, abs(fract(around) - 0.5));
    vec3 color = hue(depth * 0.02 + t * 0.1) * (max(rings, spokes) * 0.45 + 0.05);

    // The far end packs the rings tighter than pixels: it fades to black.
    return color * smoothstep(0.03, 0.4, r);
}
)";

// A lava lamp: seven blobs rise and sink on their own paths and merge where
// they meet (a sum of fields, cut at a threshold), warm against deep purple.
constexpr const char* kLava = R"(
vec3 frame(vec2 uv)
{
    float aspect = uResolution.x / uResolution.y;
    vec2 c = (uv - 0.5) * vec2(aspect, 1.0);
    float t = uTime * 0.12;
    float field = 0.0;

    for (int i = 0; i < 7; ++i) {
        float fi = float(i);
        vec2 position = vec2(0.44 * aspect * sin(t * (0.5 + 0.13 * fi) + fi * 2.4), 0.42 * sin(t * (0.7 + 0.09 * fi) + fi * 1.7));
        float radius = 0.1 + 0.03 * sin(fi * 3.1);
        vec2 d = c - position;
        field += radius * radius / (dot(d, d) + 0.0005);
    }

    vec3 color = mix(vec3(0.04, 0.01, 0.06), vec3(0.12, 0.02, 0.1), uv.y);
    color += vec3(0.5, 0.1, 0.3) * smoothstep(0.3, 1.0, field) * 0.25;
    vec3 blob = mix(vec3(0.85, 0.25, 0.2), vec3(0.95, 0.6, 0.2), smoothstep(1.0, 2.5, field));
    return mix(color, blob, smoothstep(0.9, 1.1, field) * 0.75);
}
)";

// Scales the latest frame up to the widget, with the hue turn, saturation,
// brightness and dithering (dark gradients band visibly on 8-bit screens
// without it). Mid-fade, the frame is mixed over the previous preset's.
constexpr const char* kDisplayShader = R"(
uniform sampler2D uFrame;
uniform sampler2D uFrom;
uniform float uFade;
uniform float uBrightness;
uniform float uHue;
uniform float uSaturation;
varying vec2 vUv;

void main()
{
    vec3 color = mix(texture2D(uFrom, vUv).rgb, texture2D(uFrame, vUv).rgb, uFade);

    // The hue turned around the grey axis, then pulled toward (or pushed
    // away from) the pixel's own grey.
    const vec3 kGrey = vec3(0.57735);
    color = color * cos(uHue) + cross(kGrey, color) * sin(uHue) + kGrey * dot(kGrey, color) * (1.0 - cos(uHue));
    color = mix(vec3(dot(color, vec3(0.2126, 0.7152, 0.0722))), color, uSaturation) * uBrightness;
    float noise = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453);
    color += (noise - 0.5) / 255.0;
    gl_FragColor = vec4(clamp(color, 0.0, 1.0), 1.0);
}
)";

struct Preset {
    QLatin1StringView name;
    const char* source;
};

// One per background.animation preset (config::kBackgroundPresets).
constexpr std::array kPresets = {
    Preset{QLatin1StringView("plasma"), kPlasma},
    Preset{QLatin1StringView("drift"), kDrift},
    Preset{QLatin1StringView("ink"), kInk},
    Preset{QLatin1StringView("stars"), kStars},
    Preset{QLatin1StringView("kaleido"), kKaleido},
    Preset{QLatin1StringView("horizon"), kHorizon},
    Preset{QLatin1StringView("aurora"), kAurora},
    Preset{QLatin1StringView("rain"), kRain},
    Preset{QLatin1StringView("mist"), kMist},
    Preset{QLatin1StringView("mandala"), kMandala},
    Preset{QLatin1StringView("acid"), kAcid},
    Preset{QLatin1StringView("waves"), kWaves},
    Preset{QLatin1StringView("cells"), kCells},
    Preset{QLatin1StringView("hex"), kHex},
    Preset{QLatin1StringView("silk"), kSilk},
    Preset{QLatin1StringView("tunnel"), kTunnel},
    Preset{QLatin1StringView("lava"), kLava},
};

static_assert(kPresets.size() == config::kBackgroundPresets.size(), "one shader per background.animation preset");

const char* presetSource(QStringView name)
{
    const auto* found = std::ranges::find_if(kPresets, [&](const Preset& preset) {
        return name == preset.name;
    });

    return found != kPresets.end() ? found->source : nullptr;
}

// The presets "random" picks from: background.rotate-set, or all of them
// when it is empty (or names none).
QStringList rotation(const config::Settings& settings)
{
    QStringList names;

    for (const Preset& preset : kPresets) {
        if (settings.backgroundRotateSet.contains(preset.name)) {
            names.append(preset.name);
        }
    }

    if (!names.isEmpty()) {
        return names;
    }

    for (const Preset& preset : kPresets) {
        names.append(preset.name);
    }

    return names;
}

// One of names at random, other than current when there is another.
QString pickPreset(QStringList names, const QString& current)
{
    if (names.size() > 1) {
        names.removeAll(current);
    }

    return names.at(QRandomGenerator::global()->bounded(static_cast<int>(names.size())));
}

// The #version line (and precision for GLSL ES) for the current context.
QByteArray versionHeader(bool fragment)
{
    const QOpenGLContext* context = QOpenGLContext::currentContext();

    if (context != nullptr && context->isOpenGLES()) {
        return fragment ? QByteArrayLiteral("#version 100\nprecision highp float;\n") : QByteArrayLiteral("#version 100\n");
    }

    return QByteArrayLiteral("#version 120\n");
}

// A linked program from a vertex and a fragment source, or null (logged).
std::unique_ptr<QOpenGLShaderProgram> linkProgram(const QByteArray& fragment)
{
    auto program = std::make_unique<QOpenGLShaderProgram>();
    const QByteArray vertex = versionHeader(false) + kVertexShader;

    const bool ok = program->addShaderFromSourceCode(QOpenGLShader::Vertex, vertex)
        && program->addShaderFromSourceCode(QOpenGLShader::Fragment, versionHeader(true) + fragment);

    program->bindAttributeLocation("aPosition", 0);

    if (!ok || !program->link()) {
        qCWarning(lcUi) << "background shader failed:" << program->log();
        return nullptr;
    }

    return program;
}

} // namespace

BackgroundView::BackgroundView(QWidget* parent)
    : QOpenGLWidget(parent)
    , m_timer(new QTimer(this))
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    m_timer->setTimerType(Qt::PreciseTimer);
    m_timer->setInterval(1000 / kFps);

    connect(m_timer, &QTimer::timeout, this, &BackgroundView::tick);

    applySettings();
}

BackgroundView::~BackgroundView()
{
    // ~QOpenGLWidget destroys the context after this destructor; its
    // aboutToBeDestroyed must not reach the lambda below by then.
    if (QOpenGLContext* current = context()) {
        disconnect(current, nullptr, this, nullptr);
    }

    makeCurrent();
    releaseGl();
    doneCurrent();
}

void BackgroundView::applySettings(bool quickFade)
{
    const config::Settings& settings = theme::settings();
    const QString& animation = theme::backgroundAnimation();
    const bool random = animation == kRandom;
    const double fadeSeconds = quickFade ? kQuickFadeSeconds : kFadeSeconds;
    m_speed = settings.backgroundSpeed;
    m_brightness = settings.backgroundBrightness;
    m_hue = settings.backgroundHue * std::numbers::pi / 180.0;
    m_saturation = settings.backgroundSaturation;

    // "random" keeps its pick through other settings changes and through
    // tabs with a background of their own (coming back shows it again, and
    // its time keeps counting), unless background.rotate-set no longer has it.
    if (const QStringList names = rotation(settings); random && !names.contains(m_randomPreset)) {
        m_randomPreset = pickPreset(names, m_preset);
        m_rotateClock.start();
    }

    showPreset(random ? m_randomPreset : animation, fadeSeconds);
    m_animation = animation;
    updateRunning();
    update();
}

void BackgroundView::rotate()
{
    if (m_animation != kRandom) {
        return;
    }

    m_randomPreset = pickPreset(rotation(theme::settings()), m_randomPreset);
    m_rotateClock.start();
    showPreset(m_randomPreset, kFadeSeconds);
    update();
}

void BackgroundView::showPreset(const QString& name, double fadeSeconds)
{
    if (name == m_preset) {
        return;
    }

    m_preset = name;
    m_fadeSeconds = fadeSeconds;
    m_programsStale = true;
    m_failed = false;
    Q_EMIT presetChanged(m_preset);
}

void BackgroundView::advance(int frames)
{
    // A grab initializes the widget's context if it hasn't been shown yet.
    grabFramebuffer();
    makeCurrent();

    if (ensureResources()) {
        m_stepPending = false;

        for (int i = 0; i < frames; ++i) {
            step(1.0 / kFps);
        }
    }

    doneCurrent();
    update();
}

void BackgroundView::initializeGL()
{
    // The context can go away without the widget (reparenting to another
    // window); its GL objects go with it.
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, [this] {
        makeCurrent();
        releaseGl();
        doneCurrent();
    });

    m_programsStale = true;
}

bool BackgroundView::buildPrograms()
{
    m_simulate.reset();
    m_display.reset();
    const char* source = presetSource(m_preset);

    if (source == nullptr) {
        return false;
    }

    m_simulate = linkProgram(QByteArray(kPresetPrelude) + source + kPresetMain);
    m_display = linkProgram(kDisplayShader);

    if (m_simulate == nullptr || m_display == nullptr) {
        return false;
    }

    if (m_quad == nullptr) {
        m_vao = std::make_unique<QOpenGLVertexArrayObject>();

        // Needed on core profiles, optional elsewhere (create() fails there).
        if (!m_vao->create()) {
            m_vao.reset();
        }

        m_quad = std::make_unique<QOpenGLBuffer>(QOpenGLBuffer::VertexBuffer);
        m_quad->create();
        m_quad->bind();
        m_quad->allocate(kQuad.data(), static_cast<int>(sizeof(kQuad)));
        m_quad->release();
    }

    return true;
}

QSize BackgroundView::bufferSize() const
{
    const qreal dpr = devicePixelRatioF();

    return {
        std::max(1, static_cast<int>(std::lround(width() * dpr * kBufferScale))),
        std::max(1, static_cast<int>(std::lround(height() * dpr * kBufferScale))),
    };
}

void BackgroundView::createBuffers(QOpenGLFramebufferObject* seed)
{
    QOpenGLFunctions* gl = context()->functions();
    const QSize size = bufferSize();

    QOpenGLFramebufferObjectFormat format;

    if (!context()->isOpenGLES() && context()->format().majorVersion() >= 3) {
        format.setInternalTextureFormat(kRgba16F);
    }

    for (auto& buffer : m_buffers) {
        buffer = std::make_unique<QOpenGLFramebufferObject>(size, format);

        // Linear filtering for the warps and the upscale; edges repeat
        // their last pixel instead of wrapping around.
        gl->glBindTexture(GL_TEXTURE_2D, buffer->texture());
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        buffer->bind();
        gl->glClearColor(0, 0, 0, 1);
        gl->glClear(GL_COLOR_BUFFER_BIT);
    }

    gl->glBindTexture(GL_TEXTURE_2D, 0);
    m_current = 0;

    if (seed != nullptr && QOpenGLFramebufferObject::hasOpenGLFramebufferBlit()) {
        QOpenGLFramebufferObject::blitFramebuffer(m_buffers.at(0).get(), seed, GL_COLOR_BUFFER_BIT, GL_LINEAR);
    }
}

void BackgroundView::releaseGl()
{
    m_simulate.reset();
    m_display.reset();
    m_buffers = {};
    m_fadeFrom.reset();
    m_fade = 1;

    if (m_quad != nullptr) {
        m_quad->destroy();
        m_quad.reset();
    }

    if (m_vao != nullptr) {
        m_vao->destroy();
        m_vao.reset();
    }

    m_programsStale = true;
}

void BackgroundView::drawQuad(QOpenGLShaderProgram& program)
{
    if (m_vao != nullptr) {
        m_vao->bind();
    }

    m_quad->bind();
    program.enableAttributeArray(0);
    program.setAttributeBuffer(0, GL_FLOAT, 0, 2);
    context()->functions()->glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    program.disableAttributeArray(0);
    m_quad->release();

    if (m_vao != nullptr) {
        m_vao->release();
    }
}

bool BackgroundView::ensureResources()
{
    if (m_programsStale) {
        m_programsStale = false;
        m_failed = !buildPrograms();

        // Another preset: its last frame stays under the new one while that
        // fades in. A held animation (speed 0) takes no steps to fade over,
        // so it changes at once.
        m_fadeFrom = std::move(m_buffers.at(m_current));
        m_buffers = {};
        m_fade = 0;

        if (m_failed || m_speed <= 0) {
            m_fadeFrom.reset();
        }

        updateRunning();
    }

    if (m_failed) {
        return false;
    }

    if (m_buffers[0] == nullptr) {
        // A new preset (or a new context, with nothing to fade from). It
        // starts from the old one's frame too, so the feedback presets grow
        // out of that instead of out of black.
        createBuffers(m_fadeFrom.get());
        m_stepPending = true;
    } else if (m_buffers[0]->size() != bufferSize()) {
        // The widget was resized: the latest frame is scaled into the new
        // buffers, so the feedback presets keep their trails.
        const std::unique_ptr<QOpenGLFramebufferObject> latest = std::move(m_buffers.at(m_current));
        createBuffers(latest.get());
        m_stepPending = true;
    }

    return true;
}

void BackgroundView::step(double seconds)
{
    QOpenGLFunctions* gl = context()->functions();
    gl->glDisable(GL_BLEND);
    gl->glDisable(GL_DEPTH_TEST);
    gl->glDisable(GL_SCISSOR_TEST);
    m_time += seconds * m_speed;
    const std::size_t next = 1 - m_current;
    QOpenGLFramebufferObject& target = *m_buffers.at(next);
    target.bind();
    gl->glViewport(0, 0, target.width(), target.height());
    m_simulate->bind();
    m_simulate->setUniformValue("uPrev", 0);
    m_simulate->setUniformValue("uTime", static_cast<GLfloat>(m_time));
    m_simulate->setUniformValue("uStep", static_cast<GLfloat>(seconds * m_speed * kFps));
    m_simulate->setUniformValue("uResolution", QSizeF(target.size()));
    gl->glActiveTexture(GL_TEXTURE0);
    gl->glBindTexture(GL_TEXTURE_2D, m_buffers.at(m_current)->texture());
    drawQuad(*m_simulate);
    m_current = next;

    // The fade runs in real time, whatever the animation's speed.
    if (m_fadeFrom != nullptr) {
        m_fade += seconds / m_fadeSeconds;

        if (m_fade >= 1) {
            m_fadeFrom.reset();
        }
    }
}

void BackgroundView::paintGL()
{
    QOpenGLFunctions* gl = context()->functions();

    if (!ensureResources()) {
        const QColor background = theme::color(theme::settings().background);
        gl->glClearColor(background.redF(), background.greenF(), background.blueF(), 1);
        gl->glClear(GL_COLOR_BUFFER_BIT);
        return;
    }

    // One simulation step per timer tick; other repaints (resizes, the
    // compositor) only show the latest frame again.
    if (m_stepPending) {
        m_stepPending = false;
        double elapsed = 0;

        if (m_clock.isValid()) {
            elapsed = std::min(static_cast<double>(m_clock.restart()) / 1000.0, kMaxStepSeconds);
        }

        step(elapsed);
    }

    gl->glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    const qreal dpr = devicePixelRatioF();
    gl->glViewport(0, 0, static_cast<GLsizei>(std::lround(width() * dpr)), static_cast<GLsizei>(std::lround(height() * dpr)));
    m_display->bind();
    m_display->setUniformValue("uFrame", 0);
    m_display->setUniformValue("uBrightness", static_cast<GLfloat>(m_brightness));
    m_display->setUniformValue("uHue", static_cast<GLfloat>(m_hue));
    m_display->setUniformValue("uSaturation", static_cast<GLfloat>(m_saturation));

    // Mid-fade, the previous preset's last frame under this one (eased);
    // otherwise uFade 1 shows the latest frame alone.
    const GLuint latest = m_buffers.at(m_current)->texture();
    const double fade = m_fadeFrom != nullptr ? std::clamp(m_fade, 0.0, 1.0) : 1.0;
    m_display->setUniformValue("uFrom", 1);
    m_display->setUniformValue("uFade", static_cast<GLfloat>(fade * fade * (3.0 - (2.0 * fade))));
    gl->glActiveTexture(GL_TEXTURE1);
    gl->glBindTexture(GL_TEXTURE_2D, m_fadeFrom != nullptr ? m_fadeFrom->texture() : latest);
    gl->glActiveTexture(GL_TEXTURE0);
    gl->glBindTexture(GL_TEXTURE_2D, latest);
    drawQuad(*m_display);
    gl->glActiveTexture(GL_TEXTURE1);
    gl->glBindTexture(GL_TEXTURE_2D, 0);
    gl->glActiveTexture(GL_TEXTURE0);
    gl->glBindTexture(GL_TEXTURE_2D, 0);
}

void BackgroundView::showEvent(QShowEvent* event)
{
    QOpenGLWidget::showEvent(event);
    updateRunning();
}

void BackgroundView::hideEvent(QHideEvent* event)
{
    QOpenGLWidget::hideEvent(event);
    updateRunning();
}

void BackgroundView::updateRunning()
{
    const bool run = !m_failed && m_speed > 0 && isVisible();

    // Full rate at first; tick() slows it down again if the window is still paused.
    if (run && !m_timer->isActive()) {
        m_timer->start(1000 / kFps);
    } else if (!run && m_timer->isActive()) {
        m_timer->stop();
        m_clock.invalidate();
    }
}

void BackgroundView::tick()
{
    // Visible is enough by default, focused or not (side by side with
    // another window); a minimized or hidden window always holds it.
    // Checked on every tick rather than from window events, which don't
    // reliably reach a child widget.
    const QWindow* handle = window()->windowHandle();
    const bool seen = handle != nullptr && handle->isExposed();
    const bool paused = !seen || (theme::settings().backgroundPauseUnfocused && !isActiveWindow());
    const int interval = paused ? kPausedPollMs : 1000 / kFps;

    // setInterval restarts the timer, so only on a change.
    if (m_timer->interval() != interval) {
        m_timer->setInterval(interval);
    }

    if (paused) {
        // Paused time doesn't count.
        m_clock.invalidate();
        return;
    }

    if (!m_clock.isValid()) {
        m_clock.start();
    }

    // "random" moves on once its preset has had background.rotate-minutes
    // (0: never). Checked here, so nothing changes behind a hidden window.
    const double rotateMinutes = theme::settings().backgroundRotateMinutes;

    if (m_animation == kRandom && rotateMinutes > 0 && m_rotateClock.isValid() && m_rotateClock.hasExpired(std::llround(rotateMinutes * 60'000))) {
        rotate();
    }

    m_stepPending = true;
    update();
}

} // namespace matute::client
