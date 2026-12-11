#pragma once
// Must match `cbuffer Frame` in shaders/glyphwall.hlsl, field for field (HLSL 16-byte packing rules).
#include <cstdint>

namespace glyphwall {

constexpr int kMaxRipples = 16;

struct FrameConstants {
  float resolution[2];  // this surface's size in px
  float time;           // seconds, wrapped
  float cellW;          // glyph cell width in px

  float cellH;          // glyph cell height in px
  float glyphCount;
  float effect;         // 0 ascii, 1 dither, 2 halftone
  float colorMode;      // 0 mono, 1 source, 2 grayscale, 3 gradient

  float mouse[2];       // cursor in px, relative to this surface
  float mouseActive;    // 0..1, eased; 0 when the cursor is over an app window
  float mouseRadius;    // px

  float mouseStrength;
  float mouseMode;      // 0 none, 1 repel, 2 attract, 3 vortex
  float spotlight;
  float rippleSpeed;    // px per second

  float foreground[4];
  float background[4];

  float brightness;
  float contrast;
  float gamma;
  float invert;

  float grain;
  float scanlines;
  float vignette;
  float speed;

  float sourceMode;     // 0 procedural, 1 image
  float scene;          // 0 flow, 1 plasma, 2 rain, 3 life
  float pixelScale;     // px
  float rippleCount;

  float imageSize[2];
  float glow;
  float rippleLife;     // seconds

  float halftoneSize;   // px
  float halftoneAngle;  // radians
  float ditherPattern;  // 0 bayer, 1 blue noise
  float bloom;

  float bloomThreshold;
  float curvature;
  float chromatic;
  float mask;

  float dt;             // seconds since the last frame
  float trail;          // wake strength, 0 off
  float trailDecay;     // seconds
  float lifeReset;      // 1 when LifeMain should seed a fresh board

  float mousePrev[2];   // cursor last frame, px
  float trailSize[2];   // trail field size in texels

  float lifeCell[2];    // Game of Life cell size in px
  float lifeGrid[2];    // board size in cells

  float origin[2];      // this surface's top-left in render-target px
  float targetSize[2];  // whole render target in px

  float saturation;     // source colours
  float cellBackground; // 0..1
  float sourceBlend;    // 0..1, mix in the picture itself
  float edges;          // 0 off .. 1 most outlines

  float paletteCount;   // gradient colours in use, 2..8
  float edgeGlyph;      // atlas index of '-'; '|', '/', '\' follow
  float pad0[2];

  float palette[8][4];  // gradient colours, dark to bright

  float ripples[kMaxRipples][4];  // xy px, z start time, w strength
};

static_assert(sizeof(FrameConstants) % 16 == 0, "constant buffers must be a multiple of 16 bytes");
static_assert(sizeof(FrameConstants) == 416 + 16 * kMaxRipples, "layout drifted from the HLSL cbuffer");

}  // namespace glyphwall
