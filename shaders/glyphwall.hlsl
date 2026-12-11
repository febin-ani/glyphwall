// Glyphwall shaders. Per frame:
//   TrailMain (optional) advances the cursor's wake, a low-resolution velocity + heat field
//   LifeMain  (optional) advances the Game of Life board one generation
//   EdgeMain  (optional) finds each ASCII cell's outline glyph, one texel per cell
//   PSMain    source -> levels -> mouse field (displace + boost) -> ASCII (with edge glyphs), dither or
//             halftone -> colour mode (mono, source, grayscale, gradient) -> blend with the picture itself
//   PostMain  CRT curvature -> chromatic fringing -> bloom -> aperture mask -> scanlines, grain, vignette
// Edit this file while Glyphwall runs: it recompiles on save. Compile errors go to %APPDATA%\Glyphwall\glyphwall.log.

cbuffer Frame : register(b0)
{
    float2 resolution;   float time;        float cellW;
    float  cellH;        float glyphCount;  float effect;       float colorMode;
    float2 mouse;        float mouseActive; float mouseRadius;
    float  mouseStrength; float mouseMode;  float spotlight;    float rippleSpeed;
    float4 foreground;
    float4 background;
    float  brightness;   float contrast;    float gammaValue;   float invert;
    float  grain;        float scanlines;   float vignette;     float speed;
    float  sourceMode;   float scene;       float pixelScale;   float rippleCount;
    float2 imageSize;    float glow;        float rippleLife;
    float  halftoneSize; float halftoneAngle; float ditherPattern; float bloom;
    float  bloomThreshold; float curvature; float chromatic;    float mask;
    float  dt;           float trail;       float trailDecay;   float lifeReset;
    float2 mousePrev;    float2 trailSize;
    float2 lifeCell;     float2 lifeGrid;
    float2 origin;       float2 targetSize;   // this surface (monitor) within the render target
    float  saturation;   float cellBackground; float sourceBlend; float edges;
    float  paletteCount; float edgeGlyph;   float2 pad0;
    float4 paletteColors[8];
    float4 ripples[16];  // xy position px, z start time, w strength
};

Texture2D<float>  GlyphAtlas  : register(t0);
Texture2D<float4> SourceImage : register(t1);
Texture2D<float>  BlueNoise   : register(t2);  // 64x64 void-and-cluster ranks, 0..1
Texture2D<float4> Scene       : register(t3);  // PostMain input: PSMain's output, with mips for bloom
Texture2D<float4> Trail       : register(t4);  // xy velocity px/s, z heat 0..1
Texture2D<float4> Life        : register(t5);  // r alive, g afterglow
Texture2D<float4> Previous    : register(t6);  // TrailMain / LifeMain input: last frame's state
Texture2D<float>  Edges       : register(t7);  // EdgeMain output: outline glyph per ASCII cell, or -1
SamplerState      LinearClamp : register(s0);

static const float PI = 3.14159265;

struct VSOut
{
    float4 pos : SV_Position;
};

// One triangle that covers the screen; no vertex buffer needed.
VSOut VSMain(uint id : SV_VertexID)
{
    float2 uv = float2((id << 1) & 2, id & 2);
    VSOut o;
    o.pos = float4(uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

// ---------------------------------------------------------------- noise

float hash21(float2 p)
{
    p = frac(p * float2(123.34, 456.21));
    p += dot(p, p + 45.32);
    return frac(p.x * p.y);
}

float valueNoise(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    float2 u = f * f * (3.0 - 2.0 * f);
    float a = hash21(i);
    float b = hash21(i + float2(1.0, 0.0));
    float c = hash21(i + float2(0.0, 1.0));
    float d = hash21(i + float2(1.0, 1.0));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

float fbm(float2 p)
{
    const float2x2 rot = float2x2(1.6, 1.2, -1.2, 1.6);
    float v = 0.0;
    float a = 0.5;
    [unroll] for (int i = 0; i < 5; ++i)
    {
        v += a * valueNoise(p);
        p = mul(rot, p);
        a *= 0.5;
    }
    return v;
}

// ---------------------------------------------------------------- procedural scenes (return 0..1)

float sceneFlow(float2 p, float t)
{
    float2 uv = p / resolution.y * 3.0;
    float2 warp = float2(fbm(uv + float2(0.0, t * 0.05)), fbm(uv + float2(5.2, 1.3) - t * 0.04));
    float v = fbm(uv + 2.0 * warp + t * 0.03);
    return saturate((v - 0.22) * 2.0);
}

float scenePlasma(float2 p, float t)
{
    float2 uv = p / resolution.y * 6.0;
    float2 orbit = float2(sin(t * 0.3), cos(t * 0.4)) * 3.0;
    float v = sin(uv.x + t) + sin((uv.y + t) * 0.7) + sin((uv.x + uv.y + t) * 0.5) +
              sin(length(uv - float2(6.0, 3.0) + orbit) * 1.3);
    return saturate(0.5 + v * 0.125);
}

// Falling glyph columns. Works in cell units so each column of the grid has its own drop.
float sceneRain(float2 p, float t)
{
    float col = floor(p.x / cellW);
    float row = p.y / cellH;
    float rows = resolution.y / cellH;
    float rate = 0.35 + hash21(float2(col, 3.1)) * 0.9;
    float head = frac(t * rate * 0.12 + hash21(float2(col, 7.7))) * (rows + 40.0) - 20.0;
    float behind = head - row;
    float tail = 2.5 + 7.0 * hash21(float2(col, 1.9));
    float trail = behind >= 0.0 ? exp(-behind / tail) : 0.0;
    float flicker = hash21(float2(col, floor(row) + floor(t * 8.0)));
    float headGlow = behind >= 0.0 && behind < 1.0 ? 0.35 : 0.0;
    return saturate(smoothstep(0.12, 1.0, trail) * (0.7 + 0.3 * flicker) + headGlow);
}

// Game of Life, one board cell per glyph / dither block. Dead cells keep a fading afterglow.
float sceneLife(float2 p)
{
    int2 cell = int2(clamp(floor(p / lifeCell), 0.0, lifeGrid - 1.0));
    float2 s = Life.Load(int3(cell, 0)).rg;
    return max(s.r, s.g * 0.55);
}

float3 palette(float v)
{
    return 0.5 + 0.5 * cos(2.0 * PI * (v + float3(0.0, 0.10, 0.20)));
}

float3 sampleImage(float2 p)
{
    // Cover-fit: fill the screen, crop the overflow, keep the aspect ratio.
    float s = max(resolution.x / imageSize.x, resolution.y / imageSize.y);
    float2 uv = (p - resolution * 0.5) / (imageSize * s) + 0.5;
    return SourceImage.SampleLevel(LinearClamp, uv, 0).rgb;
}

void sampleSource(float2 p, float2 block, float t, out float3 rgb, out float lum)
{
    if (sourceMode > 0.5)
    {
        float2 o = block * 0.25;  // 4 taps per cell to tame aliasing
        rgb = (sampleImage(p + float2(-o.x, -o.y)) + sampleImage(p + float2(o.x, -o.y)) +
               sampleImage(p + float2(-o.x, o.y)) + sampleImage(p + o)) * 0.25;
        lum = dot(rgb, float3(0.299, 0.587, 0.114));
    }
    else
    {
        float v = scene < 0.5 ? sceneFlow(p, t)
                : scene < 1.5 ? scenePlasma(p, t)
                : scene < 2.5 ? sceneRain(p, t)
                              : sceneLife(p);
        lum = v;
        rgb = palette(v);
    }
}

// ---------------------------------------------------------------- mouse field

// disp: how far to move the sample point (content appears pushed by -disp)
// boost: extra brightness; nearCursor: 0..1 falloff used for glow
void mouseField(float2 c, out float2 disp, out float boost, out float nearCursor)
{
    disp = float2(0.0, 0.0);
    boost = 0.0;

    float2 d = c - mouse;
    float dist = length(d);
    float2 dir = dist > 0.001 ? d / dist : float2(0.0, 0.0);
    float fall = (1.0 - smoothstep(0.0, mouseRadius, dist)) * mouseActive;
    nearCursor = fall;

    float push = fall * fall * (3.0 - 2.0 * fall) * mouseStrength * mouseRadius * 0.7;
    // repel is capped below `dist` so content never folds across the cursor: it reads as a bubble.
    if (abs(mouseMode - 1.0) < 0.5)      disp += dir * min(push, dist * 0.95);          // repel
    else if (abs(mouseMode - 2.0) < 0.5) disp -= dir * push * 0.5;                      // attract
    else if (abs(mouseMode - 3.0) < 0.5) disp += float2(-dir.y, dir.x) * push * 0.8;    // vortex

    boost += spotlight * fall * 0.6;

    if (trail > 0.0)
    {
        // The wake drags content along the cursor's path and lights it up, then fades.
        float4 w = Trail.SampleLevel(LinearClamp, c / resolution, 0);
        float2 drag = w.xy * trail * 0.02;
        float limit = mouseRadius * 0.6;
        float dl = length(drag);
        disp += dl > limit ? drag * (limit / dl) : drag;
        boost += w.z * trail * 0.45;
        nearCursor = max(nearCursor, w.z * saturate(trail));
    }

    float ringWidth = max(cellH, 8.0) * 2.5;
    [loop] for (uint i = 0; i < 16; ++i)
    {
        if (i >= (uint)rippleCount) break;
        float4 r = ripples[i];
        float age = time - r.z;
        if (age < 0.0 || age > rippleLife) continue;
        float2 rd = c - r.xy;
        float rdist = length(rd);
        float2 rdir = rdist > 0.001 ? rd / rdist : float2(0.0, 0.0);
        float x = (rdist - age * rippleSpeed) / ringWidth;
        float ring = exp(-x * x) * (1.0 - age / rippleLife) * r.w;
        disp += rdir * ring * ringWidth * 0.6;
        boost += ring * 0.35;
    }
}

// ---------------------------------------------------------------- effects

float adjustLevels(float l)
{
    l = saturate((l - 0.5) * contrast + 0.5 + brightness);
    l = pow(l, gammaValue);
    return invert > 0.5 ? 1.0 - l : l;
}

float glyphAt(float2 pix, float idx)
{
    float2 cell = float2(cellW, cellH);
    float2 local = pix - floor(pix / cell) * cell;
    int2 texel = int2(idx * cellW + min(local.x, cellW - 1.0), min(local.y, cellH - 1.0));
    return GlyphAtlas.Load(int3(texel, 0));
}

float glyphCoverage(float2 pix, float lum)
{
    return glyphAt(pix, clamp(floor(lum * (glyphCount - 1.0) + 0.5), 0.0, glyphCount - 1.0));
}

// Brightness after levels at one point, for edge detection.
float levelLumAt(float2 p, float t)
{
    float3 rgb;
    float lum;
    sampleSource(p, float2(0.0, 0.0), t, rgb, lum);
    return adjustLevels(lum);
}

// Atlas index of the outline glyph for the edge through `p`, or -1 when there is no edge here.
float edgeGlyphAt(float2 p, float2 block, float t)
{
    float gx = levelLumAt(p + float2(block.x, 0.0), t) - levelLumAt(p - float2(block.x, 0.0), t);
    float gy = levelLumAt(p + float2(0.0, block.y), t) - levelLumAt(p - float2(0.0, block.y), t);
    if (length(float2(gx, gy)) < lerp(0.7, 0.08, edges)) return -1.0;
    // The outline runs across the gradient. Screen y points down, so a gradient towards the lower right
    // is an edge running up to the right: '/'.
    float a = atan2(gy, gx);
    if (a < 0.0) a += PI;
    float bin = floor(a / (PI / 4.0) + 0.5);                // 0 or 4: across x; 1: diagonal; 2: across y; 3
    float glyph = (bin == 0.0 || bin == 4.0) ? 1.0          // '|'
                : bin == 1.0 ? 2.0                          // '/'
                : bin == 2.0 ? 0.0                          // '-'
                             : 3.0;                         // '\'
    return edgeGlyph + glyph;
}

// ---------------------------------------------------------------- colour

float luma(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }

float3 paletteAt(float v)
{
    float n = max(paletteCount, 2.0);
    float x = saturate(v) * (n - 1.0);
    float i = min(floor(x), n - 2.0);
    return lerp(paletteColors[(uint)i].rgb, paletteColors[(uint)i + 1].rgb, x - i);
}

float3 sourceColor(float3 src)
{
    return saturate(lerp(luma(src).xxx, src, saturation));
}

// Glyph, dot or dither ink for a cell with colour `src` and brightness `lum` (after levels).
float3 inkColor(float3 src, float lum)
{
    if (colorMode < 0.5) return foreground.rgb;                  // mono
    if (colorMode < 1.5) return saturate(sourceColor(src) * 1.15);
    if (colorMode < 2.5) return lum.xxx;                         // grayscale
    return paletteAt(lum);                                       // gradient
}

// The picture itself in the chosen colours: what the effect converges to as blend reaches 1.
float3 pictureColor(float3 src, float lum)
{
    if (colorMode < 0.5) return lerp(background.rgb, foreground.rgb, lum);
    if (colorMode < 1.5) return sourceColor(src);
    if (colorMode < 2.5) return lum.xxx;
    return paletteAt(lum);
}

static const float BAYER4[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

float ditherThreshold(float2 blockId)
{
    int2 m = int2(blockId);
    if (ditherPattern > 0.5) return BlueNoise.Load(int3(m & 63, 0));  // organic, no crosshatch
    m &= 3;
    return (BAYER4[m.y * 4 + m.x] + 0.5) / 16.0;
}

float4 PSMain(VSOut input) : SV_Target
{
    float2 pix = input.pos.xy - origin;
    float t = time * speed;

    bool ascii = effect < 0.5;
    bool halftone = effect > 1.5;
    float2 block = ascii ? float2(cellW, cellH) : (halftone ? halftoneSize.xx : pixelScale.xx);

    // Halftone works on a grid rotated by the screen angle; the others on the screen grid.
    float sa, ca;
    sincos(halftone ? halftoneAngle : 0.0, sa, ca);
    float2x2 toGrid = float2x2(ca, sa, -sa, ca);
    float2 q = mul(toGrid, pix);
    float2 blockId = floor(q / block);
    float2 gridCenter = (blockId + 0.5) * block;
    float2 center = mul(transpose(toGrid), gridCenter);

    float2 disp;
    float boost;
    float nearCursor;
    mouseField(center, disp, boost, nearCursor);

    float3 src;
    float lum;
    sampleSource(center - disp, block, t, src, lum);
    lum = saturate(adjustLevels(lum) + boost);

    float coverage;
    if (ascii)
    {
        // EdgeMain found each cell's outline glyph already. Real branches, not ?: (which evaluates both sides).
        float edge = -1.0;
        [branch] if (edges > 0.0) edge = Edges.Load(int3(blockId, 0));
        [branch] if (edge >= 0.0) coverage = glyphAt(pix, edge);
        else coverage = glyphCoverage(pix, lum);
    }
    else if (halftone)
    {
        // Dot area tracks brightness; at full brightness neighbouring dots merge. 1px antialiased edge.
        float radius = 0.5 * block.x * sqrt(lum) * 1.42;
        coverage = saturate(radius - length(q - gridCenter) + 0.5);
    }
    else
    {
        coverage = step(ditherThreshold(blockId), lum);
    }

    float3 ink = inkColor(src, lum);
    if (colorMode > 0.5) ink = saturate(ink + boost * 0.3);
    float3 cellBg = lerp(background.rgb, pictureColor(src, lum) * 0.55, cellBackground);
    float3 col = lerp(cellBg, ink, coverage);

    // Blend towards the picture itself. Glyphs a few pixels tall can't carry an image or a video, so ASCII
    // over a picture fades into it by itself as the glyphs shrink.
    float autoBlend = (ascii && sourceMode > 0.5) ? 1.0 - smoothstep(5.0, 10.0, cellH) : 0.0;
    float mixAmount = max(sourceBlend, autoBlend);
    [branch] if (mixAmount > 0.0)
    {
        float3 prgb;
        float plum;
        sampleSource(pix - disp, float2(0.0, 0.0), t, prgb, plum);
        plum = saturate(adjustLevels(plum) + boost);
        col = lerp(col, pictureColor(prgb, plum), mixAmount);
    }

    col += foreground.rgb * glow * nearCursor * nearCursor * 0.18;
    return float4(saturate(col), 1.0);
}

// One texel per ASCII cell: the outline glyph through the cell's centre (moved by the cursor like PSMain's
// sample), or -1. Running it per cell rather than per pixel keeps outlines cheap on procedural scenes.
float4 EdgeMain(VSOut input) : SV_Target
{
    float2 block = float2(cellW, cellH);
    float2 center = (floor(input.pos.xy) + 0.5) * block;
    float2 disp;
    float boost;
    float nearCursor;
    mouseField(center, disp, boost, nearCursor);
    return float4(edgeGlyphAt(center - disp, block, time * speed), 0.0, 0.0, 1.0);
}

// ---------------------------------------------------------------- post pass

// Samples this surface's part of the scene texture; never reads across into a neighbouring monitor at mip 0.
float3 sceneAt(float2 uv, float lod)
{
    float2 px = clamp(uv * resolution, 0.5, resolution - 0.5);
    return Scene.SampleLevel(LinearClamp, (origin + px) / targetSize, lod).rgb;
}

float4 PostMain(VSOut input) : SV_Target
{
    float2 pix = input.pos.xy - origin;
    float2 uv = pix / resolution;

    // CRT barrel: bend the picture so the edges bow outwards, and fade to the background past the rim.
    float rim = 1.0;
    if (curvature > 0.0)
    {
        float2 c = uv * 2.0 - 1.0;
        c *= 1.0 + curvature * 0.2 * (c.yx * c.yx);
        uv = c * 0.5 + 0.5;
        float2 soft = 4.0 / resolution;
        float2 inside = smoothstep(0.0, soft, uv) * smoothstep(0.0, soft, 1.0 - uv);
        rim = inside.x * inside.y;
    }

    float3 col;
    if (chromatic > 0.0)
    {
        float2 shift = (uv - 0.5) * chromatic * 0.012;
        col = float3(sceneAt(uv + shift, 0.0).r, sceneAt(uv, 0.0).g, sceneAt(uv - shift, 0.0).b);
    }
    else
    {
        col = sceneAt(uv, 0.0);
    }

    if (bloom > 0.0)
    {
        // Wide, cheap glow from the scene's mip chain.
        float3 wide = sceneAt(uv, 2.0) * 0.25 + sceneAt(uv, 3.5) * 0.35 + sceneAt(uv, 5.0) * 0.4;
        col += max(wide - bloomThreshold, 0.0) / (1.0 - bloomThreshold) * bloom;
    }

    if (mask > 0.0)
    {
        // Aperture grille: each screen pixel column favours one of R, G, B.
        float phase = fmod(floor(input.pos.x), 3.0);
        float3 stripe = phase < 0.5 ? float3(1.0, 0.3, 0.3) : (phase < 1.5 ? float3(0.3, 1.0, 0.3) : float3(0.3, 0.3, 1.0));
        col *= lerp(1.0.xxx, stripe * 1.7, mask);
    }

    col = lerp(background.rgb, col, rim);

    float n = hash21(pix + frac(time * 7.3) * 317.0) - 0.5;
    col += n * grain;
    col *= 1.0 - scanlines * step(fmod(floor(pix.y), 3.0), 0.5);
    float2 v = pix / resolution - 0.5;
    col *= 1.0 - vignette * saturate(dot(v, v) * 2.2);
    return float4(saturate(col), 1.0);
}


// ---------------------------------------------------------------- simulations

// The cursor's wake: velocity (px/s) and heat painted along the segment the cursor moved this frame. The
// field drifts along its own velocity and fades over trailDecay seconds. Runs at 1/8 resolution.
float4 TrailMain(VSOut input) : SV_Target
{
    float2 uv = input.pos.xy / trailSize;
    float2 px = uv * resolution;
    float4 here = Previous.SampleLevel(LinearClamp, uv, 0);
    float4 o = Previous.SampleLevel(LinearClamp, uv - here.xy * dt * 0.35 / resolution, 0);
    o *= exp(-dt / max(trailDecay, 0.05));

    float2 ab = mouse - mousePrev;
    float len = length(ab);
    // A very long step is the cursor coming back onto the desktop from elsewhere, not a stroke.
    if (mouseActive > 0.01 && len > 0.5 && len < 400.0)
    {
        float h = saturate(dot(px - mousePrev, ab) / (len * len));
        float d = length(px - (mousePrev + ab * h));
        float fall = (1.0 - smoothstep(0.0, mouseRadius * 0.4, d)) * mouseActive;
        float2 vel = ab / max(dt, 0.001);
        float speedPx = length(vel);
        if (speedPx > 3000.0) vel *= 3000.0 / speedPx;
        o.xy = lerp(o.xy, vel, fall * 0.6);
        o.z = max(o.z, fall * saturate(speedPx / 1200.0));
    }
    o.z = saturate(o.z);
    return o;
}

// One generation of Conway's Game of Life (B3/S23) on a wrapping board. The cursor sows live cells where it
// passes, and now and then a glider drops in somewhere so the board never settles into still life for good.
float4 LifeMain(VSOut input) : SV_Target
{
    int2 cell = int2(input.pos.xy);
    int2 grid = int2(lifeGrid);
    float seed = frac(time * 0.731);

    if (lifeReset > 0.5)
    {
        float alive = hash21(float2(cell) * 1.13 + seed * 97.0) < 0.22 ? 1.0 : 0.0;
        return float4(alive, alive, 0.0, 0.0);
    }

    int n = 0;
    [unroll] for (int y = -1; y <= 1; ++y)
    {
        [unroll] for (int x = -1; x <= 1; ++x)
        {
            if (x == 0 && y == 0) continue;
            int2 c = (cell + int2(x, y) + grid) % grid;
            n += Previous.Load(int3(c, 0)).r > 0.5 ? 1 : 0;
        }
    }
    float2 prev = Previous.Load(int3(cell, 0)).rg;
    bool alive = prev.r > 0.5 ? (n == 2 || n == 3) : (n == 3);

    float2 centerPx = (float2(cell) + 0.5) * lifeCell;
    float near = (1.0 - smoothstep(0.0, mouseRadius * 0.35, length(centerPx - mouse))) * mouseActive;
    if (hash21(float2(cell) * 1.37 + seed * 57.0) < near * 0.35) alive = true;

    // Glider drop: about one generation in eight, at a random spot and in a random orientation.
    if (hash21(float2(seed * 311.0, 7.0)) < 0.125)
    {
        int2 site = int2(float2(hash21(float2(seed * 17.0, 1.0)), hash21(float2(seed * 23.0, 2.0))) * lifeGrid);
        int2 local = (cell - site + grid) % grid;
        if (local.x < 3 && local.y < 3)
        {
            if (hash21(float2(seed * 5.0, 3.0)) < 0.5) local.x = 2 - local.x;
            if (hash21(float2(seed * 9.0, 4.0)) < 0.5) local.y = 2 - local.y;
            // .X.
            // ..X
            // XXX
            bool on = (local.y == 0 && local.x == 1) || (local.y == 1 && local.x == 2) || local.y == 2;
            if (on) alive = true;
        }
    }

    return float4(alive ? 1.0 : 0.0, alive ? 1.0 : prev.g * 0.8, 0.0, 0.0);
}
