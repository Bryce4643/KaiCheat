// SPDX-License-Identifier: GPL-2.0-only
// Software drawing into 32-bit RGBA pixels (red in the low byte), shared by
// the in-game overlay and KaiCheat Manager: anti-aliased rounded shapes,
// scaled images and text in pre-rendered fonts (tools/genfonts.py). No C
// library: the overlay runs inside the game without one.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/// A color as it is stored: R | G << 8 | B << 16 | A << 24.
#define PAINT_RGBA(r, g, b, a) \
    ((uint32_t)(r) | (uint32_t)(g) << 8 | (uint32_t)(b) << 16 | (uint32_t)(a) << 24)
#define PAINT_RGB(r, g, b) PAINT_RGBA(r, g, b, 0xFF)
/// 0xRRGGBB to a color.
#define PAINT_HEX(v) PAINT_RGB(((v) >> 16) & 0xFF, ((v) >> 8) & 0xFF, (v) & 0xFF)

typedef struct {
    uint32_t codepoint;
    uint32_t offset;  ///< Into the font's data: rows of 4-bit alpha, 2 pixels a byte.
    uint8_t w, h;     ///< The bitmap's size.
    int8_t x, y;      ///< Its top left, from the pen on the baseline.
    uint16_t advance; ///< In 1/16 pixels.
} PaintGlyph;

typedef struct {
    const PaintGlyph* glyphs; ///< Sorted by code point.
    const uint8_t* data;
    uint16_t count;
    uint8_t ascent, descent; ///< Above and below the baseline.
    uint8_t cap;             ///< Height of a capital letter.
} PaintFont;

typedef struct {
    uint32_t* px;
    int w, h;
    int stride; ///< In pixels.
    int clip_x0, clip_y0, clip_x1, clip_y1;
} PaintCanvas;

void paintInit(PaintCanvas* c, uint32_t* px, int w, int h, int stride);
/// Limits drawing to a rectangle (inside the canvas).
void paintClip(PaintCanvas* c, int x, int y, int w, int h);
void paintUnclip(PaintCanvas* c);

/// a over b by t (0: b, 255: a).
uint32_t paintMix(uint32_t a, uint32_t b, unsigned t);

/// Fills a rectangle; a color with alpha below 255 is blended.
void paintRect(PaintCanvas* c, int x, int y, int w, int h, uint32_t color);
/// A rectangle with corners of radius r (anti-aliased). r above half the
/// height gives a pill.
void paintRoundRect(PaintCanvas* c, int x, int y, int w, int h, int r, uint32_t color);
/// The outline of a rounded rectangle, t pixels thick, inside its bounds.
void paintRoundOutline(PaintCanvas* c, int x, int y, int w, int h, int r, int t, uint32_t color);
void paintCircle(PaintCanvas* c, float cx, float cy, float r, uint32_t color);
void paintRing(PaintCanvas* c, float cx, float cy, float r, float t, uint32_t color);
/// A vertical gradient with rounded corners.
void paintGradient(PaintCanvas* c, int x, int y, int w, int h, int r, uint32_t top, uint32_t bottom);
/// Draws src (sw x sh, packed) scaled into x, y, w, h (bilinear), with
/// rounded corners.
void paintImage(PaintCanvas* c, const uint32_t* src, int sw, int sh, int x, int y, int w, int h,
                int r);

/// The next code point of UTF-8 text (invalid bytes give U+FFFD).
uint32_t paintNextCodepoint(const char** s);
/// The width of text in pixels.
int paintTextWidth(const PaintFont* f, const char* s);
/// Draws one line of text with its baseline at y, clipped to max_w pixels
/// with an ellipsis (0: no limit). Returns the width drawn.
int paintText(PaintCanvas* c, const PaintFont* f, int x, int y, const char* s, uint32_t color, int max_w);
/// The baseline that centers capital letters of f on cy.
int paintCenterBaseline(const PaintFont* f, int cy);
/// Draws text wrapped at word boundaries to w pixels, first baseline at y,
/// lines line_h apart, at most max_lines (the last one with an ellipsis if
/// cut). With c NULL only measures. Returns the number of lines.
int paintTextWrapped(PaintCanvas* c, const PaintFont* f, int x, int y, int w, int line_h,
                     const char* s, uint32_t color, int max_lines);
/// Encodes a code point as UTF-8 (out: 5 bytes). Returns out.
char* paintUtf8(uint32_t cp, char out[5]);
