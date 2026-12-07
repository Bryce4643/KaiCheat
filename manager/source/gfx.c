// SPDX-License-Identifier: GPL-2.0-only
#include "gfx.h"
#include <string.h>

static Framebuffer g_fb;
static bool g_ready;
static PaintCanvas g_canvas;
static bool g_drawing;

bool gfxInit(void) {
    Result rc = framebufferCreate(&g_fb, nwindowGetDefault(), SCREEN_W, SCREEN_H,
                                  PIXEL_FORMAT_RGBA_8888, 2);
    if (R_FAILED(rc))
        return false;
    rc = framebufferMakeLinear(&g_fb);
    if (R_FAILED(rc)) {
        framebufferClose(&g_fb);
        return false;
    }
    g_ready = true;
    return true;
}

void gfxExit(void) {
    if (g_ready)
        framebufferClose(&g_fb);
    g_ready = false;
}

bool gfxBegin(void) {
    if (!g_ready)
        return false;
    u32 stride = 0;
    u32* px = framebufferBegin(&g_fb, &stride);
    if (!px)
        return false;
    paintInit(&g_canvas, px, SCREEN_W, SCREEN_H, (int)(stride / 4));
    g_drawing = true;
    paintRect(&g_canvas, 0, 0, SCREEN_W, SCREEN_H, C_BACKGROUND);
    return true;
}

void gfxEnd(void) {
    if (g_drawing)
        framebufferEnd(&g_fb);
    g_drawing = false;
}

PaintCanvas* gfxCanvas(void) {
    return &g_canvas;
}

void gfxRect(int x, int y, int w, int h, u32 color) {
    if (g_drawing)
        paintRect(&g_canvas, x, y, w, h, color);
}

void gfxRound(int x, int y, int w, int h, int r, u32 color) {
    if (g_drawing)
        paintRoundRect(&g_canvas, x, y, w, h, r, color);
}

void gfxOutline(int x, int y, int w, int h, int r, int t, u32 color) {
    if (g_drawing)
        paintRoundOutline(&g_canvas, x, y, w, h, r, t, color);
}

void gfxDim(void) {
    if (!g_drawing)
        return;
    for (int y = 0; y < SCREEN_H; y++) {
        u32* row = g_canvas.px + (size_t)y * g_canvas.stride;
        for (int x = 0; x < SCREEN_W; x++) {
            const u32 v = row[x];
            // About a third of each channel.
            row[x] = (((v & 0xFF) * 86 >> 8) | (((v >> 8) & 0xFF) * 86 >> 8) << 8 |
                      (((v >> 16) & 0xFF) * 86 >> 8) << 16) | 0xFF000000u;
        }
    }
}

void gfxImage(const u32* src, int sw, int sh, int x, int y, int w, int h, int r) {
    if (g_drawing && src)
        paintImage(&g_canvas, src, sw, sh, x, y, w, h, r);
}

int gfxText(const PaintFont* f, int x, int cy, const char* text, u32 color, int max_w) {
    if (!g_drawing)
        return paintTextWidth(f, text);
    return paintText(&g_canvas, f, x, paintCenterBaseline(f, cy), text, color, max_w);
}

int gfxTextWidth(const PaintFont* f, const char* text) {
    return paintTextWidth(f, text);
}

int gfxTextWrapped(const PaintFont* f, int x, int y, int w, int line_h, const char* text, u32 color,
                   int max_lines, bool draw) {
    const int first = y + (line_h + f->cap) / 2;
    const int lines = paintTextWrapped(draw && g_drawing ? &g_canvas : NULL, f, x, first, w, line_h, text,
                                       color, max_lines);
    return lines * line_h;
}

int gfxIcon(const PaintFont* f, u32 icon, int x, int cy, u32 color) {
    char s[5];
    paintUtf8(icon, s);
    if (!g_drawing)
        return paintTextWidth(f, s);
    return paintText(&g_canvas, f, x, paintCenterBaseline(f, cy), s, color, 0);
}

// ------------------------------------------------------------------ hints

#define KEY_R 17
#define KEY_GAP 10
#define HINT_GAP 40

/// One key in a cyan circle. Returns the circle's width.
static int key(int x, int cy, const char* label) {
    if (g_drawing) {
        paintCircle(&g_canvas, (float)x + KEY_R, (float)cy, KEY_R, C_ACCENT);
        const int w = paintTextWidth(&g_font_key, label);
        paintText(&g_canvas, &g_font_key, x + KEY_R - w / 2, paintCenterBaseline(&g_font_key, cy), label,
                  C_ON_ACCENT, 0);
    }
    return 2 * KEY_R;
}

static int hints(int x, int cy, const char* s) {
    const int x0 = x;
    bool first = true;
    while (*s) {
        while (*s == ' ')
            s++;
        if (!*s)
            break;
        if (!first)
            x += HINT_GAP;
        first = false;
        char k[4] = "";
        if (s[0] == '(' && s[1] && s[2] == ')') {
            k[0] = s[1];
            s += 3;
            while (*s == ' ')
                s++;
            x += key(x, cy, k) + KEY_GAP;
        }
        // The label runs to the next run of 2+ spaces.
        char label[96];
        size_t n = 0;
        while (*s && !(s[0] == ' ' && s[1] == ' ') && n + 1 < sizeof(label))
            label[n++] = *s++;
        label[n] = '\0';
        x += g_drawing ? gfxText(&g_font_body, x, cy, label, C_TEXT, 0) : gfxTextWidth(&g_font_body, label);
    }
    return x - x0;
}

int gfxHints(int x, int cy, const char* s, bool centered) {
    if (centered) {
        const bool drawing = g_drawing;
        g_drawing = false;
        const int w = hints(0, cy, s);
        g_drawing = drawing;
        x -= w / 2;
    }
    return hints(x, cy, s);
}
