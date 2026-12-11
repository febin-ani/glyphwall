// Glyphwall main pass.
// source -> levels -> mouse field (displace + boost) -> ASCII glyph or ordered dither -> colour -> post.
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
    float4 ripples[16];  // xy position px, z start time, w strength
};

Texture2D<float>  GlyphAtlas  : register(t0);
Texture2D<float4> SourceImage : register(t1);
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
        float v = scene < 0.5 ? sceneFlow(p, t) : (scene < 1.5 ? scenePlasma(p, t) : sceneRain(p, t));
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

float glyphCoverage(float2 pix, float lum)
{
    float idx = clamp(floor(lum * (glyphCount - 1.0) + 0.5), 0.0, glyphCount - 1.0);
    float2 cell = float2(cellW, cellH);
    float2 local = pix - floor(pix / cell) * cell;
    int2 texel = int2(idx * cellW + min(local.x, cellW - 1.0), min(local.y, cellH - 1.0));
    return GlyphAtlas.Load(int3(texel, 0));
}

static const float BAYER4[16] = { 0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5 };

float bayerThreshold(float2 blockId)
{
    int2 m = int2(blockId) & 3;
    return (BAYER4[m.y * 4 + m.x] + 0.5) / 16.0;
}

float3 postProcess(float3 col, float2 pix)
{
    float n = hash21(pix + frac(time * 7.3) * 317.0) - 0.5;
    col += n * grain;
    col *= 1.0 - scanlines * step(fmod(floor(pix.y), 3.0), 0.5);
    float2 v = pix / resolution - 0.5;
    col *= 1.0 - vignette * saturate(dot(v, v) * 2.2);
    return saturate(col);
}

float4 PSMain(VSOut input) : SV_Target
{
    float2 pix = input.pos.xy;
    float t = time * speed;

    bool ascii = effect < 0.5;
    float2 block = ascii ? float2(cellW, cellH) : float2(pixelScale, pixelScale);
    float2 blockId = floor(pix / block);
    float2 center = (blockId + 0.5) * block;

    float2 disp;
    float boost;
    float nearCursor;
    mouseField(center, disp, boost, nearCursor);

    float3 src;
    float lum;
    sampleSource(center - disp, block, t, src, lum);
    lum = saturate(adjustLevels(lum) + boost);

    float coverage = ascii ? glyphCoverage(pix, lum) : step(bayerThreshold(blockId), lum);

    float3 ink = colorMode > 0.5 ? saturate(src * 1.15 + boost * 0.3) : foreground.rgb;
    float3 col = lerp(background.rgb, ink, coverage);
    col += foreground.rgb * glow * nearCursor * nearCursor * 0.18;
    return float4(postProcess(col, pix), 1.0);
}
