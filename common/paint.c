// SPDX-License-Identifier: GPL-2.0-only
#include "paint.h"

static float paintSqrt(float x) {
#if defined(__aarch64__)
    float r;
    __asm__("fsqrt %s0, %s1" : "=w"(r) : "w"(x));
    return r;
#else
    return __builtin_sqrtf(x);
#endif
}

static float clamp01(float v) {
    return v < 0.f ? 0.f : v > 1.f ? 1.f : v;
}

static size_t slen(const char* s) {
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

void paintInit(PaintCanvas* c, uint32_t* px, int w, int h, int stride) {
    c->px = px;
    c->w = w;
    c->h = h;
    c->stride = stride;
    paintUnclip(c);
}

void paintClip(PaintCanvas* c, int x, int y, int w, int h) {
    c->clip_x0 = x < 0 ? 0 : x;
    c->clip_y0 = y < 0 ? 0 : y;
    c->clip_x1 = x + w > c->w ? c->w : x + w;
    c->clip_y1 = y + h > c->h ? c->h : y + h;
}

void paintUnclip(PaintCanvas* c) {
    c->clip_x0 = c->clip_y0 = 0;
    c->clip_x1 = c->w;
    c->clip_y1 = c->h;
}

uint32_t paintMix(uint32_t a, uint32_t b, unsigned t) {
    if (t >= 255)
        return a;
    if (!t)
        return b;
    const unsigned it = 255 - t;
    const unsigned r = ((a & 0xFF) * t + (b & 0xFF) * it + 127) / 255;
    const unsigned g = (((a >> 8) & 0xFF) * t + ((b >> 8) & 0xFF) * it + 127) / 255;
    const unsigned bl = (((a >> 16) & 0xFF) * t + ((b >> 16) & 0xFF) * it + 127) / 255;
    const unsigned al = (((a >> 24) & 0xFF) * t + ((b >> 24) & 0xFF) * it + 127) / 255;
    return r | g << 8 | bl << 16 | al << 24;
}

/// Blends color into one pixel with coverage cov (0..255).
static inline void plot(PaintCanvas* c, int x, int y, uint32_t color, unsigned cov) {
    if (x < c->clip_x0 || y < c->clip_y0 || x >= c->clip_x1 || y >= c->clip_y1)
        return;
    const unsigned a = (color >> 24) * cov / 255;
    if (!a)
        return;
    uint32_t* p = c->px + (size_t)y * c->stride + x;
    *p = paintMix(color | 0xFF000000u, *p, a) | 0xFF000000u;
}

static void span(PaintCanvas* c, int x0, int x1, int y, uint32_t color) {
    if (y < c->clip_y0 || y >= c->clip_y1)
        return;
    if (x0 < c->clip_x0)
        x0 = c->clip_x0;
    if (x1 > c->clip_x1)
        x1 = c->clip_x1;
    if (x0 >= x1)
        return;
    uint32_t* p = c->px + (size_t)y * c->stride;
    const unsigned a = color >> 24;
    if (a == 255) {
        for (int x = x0; x < x1; x++)
            p[x] = color;
    } else if (a) {
        for (int x = x0; x < x1; x++)
            p[x] = paintMix(color | 0xFF000000u, p[x], a) | 0xFF000000u;
    }
}

void paintRect(PaintCanvas* c, int x, int y, int w, int h, uint32_t color) {
    for (int yy = y; yy < y + h; yy++)
        span(c, x, x + w, yy, color);
}

/// Coverage of pixel (px, py) by a rounded rectangle.
static float rrCoverage(int px, int py, int x, int y, int w, int h, float r) {
    const float fx = (float)px + 0.5f, fy = (float)py + 0.5f;
    float dx = 0.f, dy = 0.f;
    if (fx < (float)x + r)
        dx = (float)x + r - fx;
    else if (fx > (float)(x + w) - r)
        dx = fx - ((float)(x + w) - r);
    if (fy < (float)y + r)
        dy = (float)y + r - fy;
    else if (fy > (float)(y + h) - r)
        dy = fy - ((float)(y + h) - r);
    if (dx <= 0.f || dy <= 0.f) {
        if (fx < (float)x || fx > (float)(x + w) || fy < (float)y || fy > (float)(y + h))
            return 0.f;
        return 1.f;
    }
    return clamp01(r - paintSqrt(dx * dx + dy * dy) + 0.5f);
}

static int clampRadius(int r, int w, int h) {
    const int m = (w < h ? w : h) / 2;
    return r > m ? m : r < 0 ? 0 : r;
}

/// One row of a rounded rectangle.
static void rrRow(PaintCanvas* c, int py, int x, int y, int w, int h, int r, uint32_t color) {
    if (py < y || py >= y + h)
        return;
    if (py >= y + r && py < y + h - r) {
        span(c, x, x + w, py, color);
        return;
    }
    for (int px = x; px < x + r; px++)
        plot(c, px, py, color, (unsigned)(rrCoverage(px, py, x, y, w, h, (float)r) * 255.f + 0.5f));
    for (int px = x + w - r; px < x + w; px++)
        if (px >= x + r)
            plot(c, px, py, color, (unsigned)(rrCoverage(px, py, x, y, w, h, (float)r) * 255.f + 0.5f));
    // Between the corners the row is inside, but at the very top and bottom
    // rows the edge of the circle may still not reach full coverage: those
    // pixels belong to the straight edge, which is pixel aligned.
    span(c, x + r, x + w - r, py, color);
}

void paintRoundRect(PaintCanvas* c, int x, int y, int w, int h, int r, uint32_t color) {
    if (w <= 0 || h <= 0)
        return;
    r = clampRadius(r, w, h);
    for (int py = y; py < y + h; py++)
        rrRow(c, py, x, y, w, h, r, color);
}

void paintRoundOutline(PaintCanvas* c, int x, int y, int w, int h, int r, int t, uint32_t color) {
    if (w <= 0 || h <= 0 || t <= 0)
        return;
    r = clampRadius(r, w, h);
    const int ri = r - t > 0 ? r - t : 0;
    const int ix = x + t, iy = y + t, iw = w - 2 * t, ih = h - 2 * t;
    for (int py = y; py < y + h; py++) {
        const bool near = py < y + r || py >= y + h - r || py < iy + ri || py >= iy + ih - ri;
        if (!near) {
            span(c, x, x + t, py, color);
            span(c, x + w - t, x + w, py, color);
            continue;
        }
        for (int px = x; px < x + w; px++) {
            float cov = rrCoverage(px, py, x, y, w, h, (float)r);
            if (iw > 0 && ih > 0)
                cov -= rrCoverage(px, py, ix, iy, iw, ih, (float)ri);
            if (cov > 0.f)
                plot(c, px, py, color, (unsigned)(cov * 255.f + 0.5f));
        }
    }
}

void paintCircle(PaintCanvas* c, float cx, float cy, float r, uint32_t color) {
    const int x0 = (int)(cx - r - 1), x1 = (int)(cx + r + 2);
    const int y0 = (int)(cy - r - 1), y1 = (int)(cy + r + 2);
    for (int py = y0; py < y1; py++) {
        const float dy = (float)py + 0.5f - cy;
        for (int px = x0; px < x1; px++) {
            const float dx = (float)px + 0.5f - cx;
            const float cov = clamp01(r - paintSqrt(dx * dx + dy * dy) + 0.5f);
            if (cov > 0.f)
                plot(c, px, py, color, (unsigned)(cov * 255.f + 0.5f));
        }
    }
}

void paintRing(PaintCanvas* c, float cx, float cy, float r, float t, uint32_t color) {
    const int x0 = (int)(cx - r - 1), x1 = (int)(cx + r + 2);
    const int y0 = (int)(cy - r - 1), y1 = (int)(cy + r + 2);
    for (int py = y0; py < y1; py++) {
        const float dy = (float)py + 0.5f - cy;
        for (int px = x0; px < x1; px++) {
            const float dx = (float)px + 0.5f - cx;
            const float d = paintSqrt(dx * dx + dy * dy);
            const float cov = clamp01(r - d + 0.5f) - clamp01(r - t - d + 0.5f);
            if (cov > 0.f)
                plot(c, px, py, color, (unsigned)(cov * 255.f + 0.5f));
        }
    }
}

void paintGradient(PaintCanvas* c, int x, int y, int w, int h, int r, uint32_t top, uint32_t bottom) {
    if (w <= 0 || h <= 0)
        return;
    r = clampRadius(r, w, h);
    for (int py = y; py < y + h; py++) {
        const unsigned t = h > 1 ? (unsigned)((y + h - 1 - py) * 255 / (h - 1)) : 255;
        rrRow(c, py, x, y, w, h, r, paintMix(top, bottom, t));
    }
}

void paintImage(PaintCanvas* c, const uint32_t* src, int sw, int sh, int x, int y, int w, int h,
                int r) {
    if (w <= 0 || h <= 0 || sw <= 0 || sh <= 0)
        return;
    r = clampRadius(r, w, h);
    // 16.16 fixed point source coordinates of each pixel's center.
    const int32_t step_x = (int32_t)(((int64_t)sw << 16) / w);
    const int32_t step_y = (int32_t)(((int64_t)sh << 16) / h);
    for (int py = y; py < y + h; py++) {
        if (py < c->clip_y0 || py >= c->clip_y1)
            continue;
        int32_t sy = (int32_t)((py - y) * step_y + step_y / 2 - 0x8000);
        if (sy < 0)
            sy = 0;
        int y0 = sy >> 16;
        if (y0 > sh - 1)
            y0 = sh - 1;
        const int y1 = y0 + 1 < sh ? y0 + 1 : y0;
        const unsigned fy = (unsigned)(sy >> 8) & 0xFF;
        const bool corner_row = py < y + r || py >= y + h - r;
        for (int px = x; px < x + w; px++) {
            if (px < c->clip_x0 || px >= c->clip_x1)
                continue;
            int32_t sx = (int32_t)((px - x) * step_x + step_x / 2 - 0x8000);
            if (sx < 0)
                sx = 0;
            int x0 = sx >> 16;
            if (x0 > sw - 1)
                x0 = sw - 1;
            const int x1 = x0 + 1 < sw ? x0 + 1 : x0;
            const unsigned fx = (unsigned)(sx >> 8) & 0xFF;
            const uint32_t top = paintMix(src[y0 * sw + x1], src[y0 * sw + x0], fx);
            const uint32_t bot = paintMix(src[y1 * sw + x1], src[y1 * sw + x0], fx);
            const uint32_t v = paintMix(bot, top, fy);
            unsigned cov = 255;
            if (corner_row && (px < x + r || px >= x + w - r))
                cov = (unsigned)(rrCoverage(px, py, x, y, w, h, (float)r) * 255.f + 0.5f);
            // The image's own alpha.
            cov = cov * (v >> 24) / 255;
            if (cov == 255)
                c->px[(size_t)py * c->stride + px] = v | 0xFF000000u;
            else if (cov)
                plot(c, px, py, v | 0xFF000000u, cov);
        }
    }
}

// ------------------------------------------------------------------ text

uint32_t paintNextCodepoint(const char** s) {
    const unsigned char* p = (const unsigned char*)*s;
    uint32_t cp = p[0];
    int n = 0;
    if (cp < 0x80) {
        n = 0;
    } else if ((cp & 0xE0) == 0xC0) {
        cp &= 0x1F;
        n = 1;
    } else if ((cp & 0xF0) == 0xE0) {
        cp &= 0x0F;
        n = 2;
    } else if ((cp & 0xF8) == 0xF0) {
        cp &= 0x07;
        n = 3;
    } else {
        *s += 1;
        return 0xFFFD;
    }
    for (int i = 1; i <= n; i++) {
        if ((p[i] & 0xC0) != 0x80) {
            *s += i;
            return 0xFFFD;
        }
        cp = cp << 6 | (p[i] & 0x3F);
    }
    *s += n + 1;
    return cp;
}

char* paintUtf8(uint32_t cp, char out[5]) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        out[1] = 0;
    } else if (cp < 0x800) {
        out[0] = (char)(0xC0 | cp >> 6);
        out[1] = (char)(0x80 | (cp & 0x3F));
        out[2] = 0;
    } else if (cp < 0x10000) {
        out[0] = (char)(0xE0 | cp >> 12);
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        out[3] = 0;
    } else {
        out[0] = (char)(0xF0 | cp >> 18);
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        out[4] = 0;
    }
    return out;
}

static const PaintGlyph* findGlyph(const PaintFont* f, uint32_t cp) {
    int lo = 0, hi = (int)f->count - 1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        const uint32_t v = f->glyphs[mid].codepoint;
        if (v == cp)
            return &f->glyphs[mid];
        if (v < cp)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return NULL;
}

static const PaintGlyph* glyphOrFallback(const PaintFont* f, uint32_t cp) {
    const PaintGlyph* g = findGlyph(f, cp);
    if (!g && cp == 0xA0)
        g = findGlyph(f, ' ');
    if (!g)
        g = findGlyph(f, '?');
    return g;
}

static void drawGlyph(PaintCanvas* c, const PaintFont* f, const PaintGlyph* g, int x, int y,
                      uint32_t color) {
    const uint8_t* row = f->data + g->offset;
    const int pitch = (g->w + 1) / 2;
    const int left = x + g->x, top = y + g->y;
    for (int gy = 0; gy < g->h; gy++, row += pitch) {
        const int py = top + gy;
        if (py < c->clip_y0 || py >= c->clip_y1)
            continue;
        for (int gx = 0; gx < g->w; gx++) {
            const unsigned v = (row[gx >> 1] >> ((gx & 1) ? 0 : 4)) & 0xF;
            if (v)
                plot(c, left + gx, py, color, v * 17);
        }
    }
}

static int runWidth(const PaintFont* f, const char* s, size_t len) {
    const char* end = s + len;
    uint32_t pen = 0;
    while (s < end && *s) {
        const PaintGlyph* g = glyphOrFallback(f, paintNextCodepoint(&s));
        if (g)
            pen += g->advance;
    }
    return (int)((pen + 8) >> 4);
}

int paintTextWidth(const PaintFont* f, const char* s) {
    return runWidth(f, s, slen(s));
}

/// Draws len bytes of s; past max_w (or with ellipsis set) ends with "...".
static int drawRun(PaintCanvas* c, const PaintFont* f, int x, int y, const char* s, size_t len,
                   uint32_t color, int max_w, bool ellipsis) {
    const int full = runWidth(f, s, len);
    if (!ellipsis && (max_w <= 0 || full <= max_w)) {
        const char* end = s + len;
        uint32_t pen = 0;
        while (s < end && *s) {
            const PaintGlyph* g = glyphOrFallback(f, paintNextCodepoint(&s));
            if (!g)
                continue;
            if (c)
                drawGlyph(c, f, g, x + (int)((pen + 8) >> 4), y, color);
            pen += g->advance;
        }
        return full;
    }
    const PaintGlyph* dot = findGlyph(f, 0x2026);
    int dots = 1;
    if (!dot) {
        dot = findGlyph(f, '.');
        dots = 3;
    }
    const uint32_t dots_w = dot ? (uint32_t)dot->advance * dots : 0;
    const uint32_t limit = max_w > 0 ? (uint32_t)max_w << 4 : (uint32_t)full << 4;
    const char* end = s + len;
    uint32_t pen = 0;
    while (s < end && *s) {
        const char* save = s;
        const PaintGlyph* g = glyphOrFallback(f, paintNextCodepoint(&s));
        if (!g)
            continue;
        if (pen + g->advance + dots_w > limit) {
            s = save;
            break;
        }
        if (c)
            drawGlyph(c, f, g, x + (int)((pen + 8) >> 4), y, color);
        pen += g->advance;
    }
    for (int i = 0; dot && i < dots; i++) {
        if (c)
            drawGlyph(c, f, dot, x + (int)((pen + 8) >> 4), y, color);
        pen += dot->advance;
    }
    return (int)((pen + 8) >> 4);
}

int paintText(PaintCanvas* c, const PaintFont* f, int x, int y, const char* s, uint32_t color, int max_w) {
    return drawRun(c, f, x, y, s, slen(s), color, max_w, false);
}

int paintCenterBaseline(const PaintFont* f, int cy) {
    return cy + f->cap / 2;
}

int paintTextWrapped(PaintCanvas* c, const PaintFont* f, int x, int y, int w, int line_h,
                     const char* s, uint32_t color, int max_lines) {
    const char* p = s;
    int lines = 0;
    while (*p && lines < max_lines) {
        const char* line = p;
        const char* end = p;
        const char* next = p;
        const char* q = p;
        for (;;) {
            const char* we = q;
            while (*we && *we != ' ' && *we != '\n')
                we++;
            if (runWidth(f, line, (size_t)(we - line)) <= w) {
                end = we;
                next = we;
                if (*we == '\n') {
                    next = we + 1;
                    break;
                }
                while (*next == ' ')
                    next++;
                if (!*next)
                    break;
                if (*next == '\n') {
                    end = next;
                    next++;
                    break;
                }
                q = next;
                continue;
            }
            if (end == line) {
                // One word longer than the line: cut it.
                const char* r = line;
                while (*r && *r != '\n') {
                    const char* r2 = r;
                    paintNextCodepoint(&r2);
                    if (runWidth(f, line, (size_t)(r2 - line)) > w)
                        break;
                    r = r2;
                }
                if (r == line)
                    paintNextCodepoint(&r);
                end = next = r;
            }
            break;
        }
        lines++;
        const bool cut = lines == max_lines && *next;
        if (c)
            drawRun(c, f, x, y, line, (size_t)(end - line), color, w, cut);
        y += line_h;
        p = next;
    }
    return lines;
}
