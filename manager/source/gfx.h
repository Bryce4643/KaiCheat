// SPDX-License-Identifier: GPL-2.0-only
// Drawing into the app's framebuffer, through paint.h: shapes, images, text
// in the fonts of fonts.h, and button hints.
#pragma once
#include <switch.h>
#include <stdbool.h>

#include "fonts.h"
#include "paint.h"

#define SCREEN_W 1280
#define SCREEN_H 720

#define COLOR(r, g, b) PAINT_RGB(r, g, b)

#define C_BACKGROUND PAINT_HEX(0x1E1F22)
#define C_SURFACE PAINT_HEX(0x2B2C30)
#define C_SURFACE_HI PAINT_HEX(0x383A3F)
#define C_LINE PAINT_HEX(0x3A3C41)
#define C_TEXT PAINT_HEX(0xF2F2F2)
#define C_DIM PAINT_HEX(0xA3A6AD)
#define C_ACCENT PAINT_HEX(0x00C3E3)
#define C_ACCENT_DARK PAINT_HEX(0x0D4852)
#define C_ON_ACCENT PAINT_HEX(0x0B2328)
#define C_GOOD PAINT_HEX(0x5CD68B)
#define C_GOOD_BG PAINT_HEX(0x1E8A4C)
#define C_WARN PAINT_HEX(0xE8B94A)
#define C_BAD PAINT_HEX(0xEE6B6B)

bool gfxInit(void);
void gfxExit(void);
/// Starts a frame (cleared to the background). Returns false if the
/// framebuffer is unavailable.
bool gfxBegin(void);
void gfxEnd(void);
PaintCanvas* gfxCanvas(void);

void gfxRect(int x, int y, int w, int h, u32 color);
void gfxRound(int x, int y, int w, int h, int r, u32 color);
void gfxOutline(int x, int y, int w, int h, int r, int t, u32 color);
/// Darkens the whole frame, behind a dialog.
void gfxDim(void);
/// Draws src (w x h pixels) scaled into a rounded rectangle.
void gfxImage(const u32* src, int sw, int sh, int x, int y, int w, int h, int r);

/// Draws one line of text, its capitals centered on cy, clipped to max_w
/// (0: no limit) with an ellipsis. Returns the width drawn.
int gfxText(const PaintFont* f, int x, int cy, const char* text, u32 color, int max_w);
int gfxTextWidth(const PaintFont* f, const char* text);
/// Draws text wrapped to w pixels from y (its top), lines line_h apart.
/// With draw false only measures. Returns the height used.
int gfxTextWrapped(const PaintFont* f, int x, int y, int w, int line_h, const char* text, u32 color,
                   int max_lines, bool draw);
/// Draws an icon (ICON_*) centered on cy from x. Returns its width.
int gfxIcon(const PaintFont* f, u32 icon, int x, int cy, u32 color);

/// Draws button hints such as "(A) Open     (+) Exit": each key as a cyan
/// circle with its letter, then its label. Returns the width; with
/// centered, x is the center.
int gfxHints(int x, int cy, const char* hints, bool centered);
