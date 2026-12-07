// SPDX-License-Identifier: GPL-2.0-only
#include "ui.h"
#include "fonts.h"
#include "paint.h"
#include "input.h"

KcUi g_kcUi;

// ------------------------------------------------------------ navigation

static u64 g_prev_held;
static bool g_suppress_until_release;
static u64 g_repeat_tick;
static u64 g_repeat_mask;
static bool g_toggles_changed;

static bool pressed(u64 held, u64 prev, u64 mask) {
    return (held & mask) == mask && (prev & mask) != mask;
}

static void changed(void) {
    __atomic_add_fetch(&g_kcUi.version, 1, __ATOMIC_RELEASE);
}

void kcUiToast(const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    kcVsnprintf(g_kcUi.toast, sizeof(g_kcUi.toast), fmt, ap);
    va_end(ap);
    g_kcUi.toast_until = kcNowTicks() + kcMsToTicks(2000);
    changed();
}

KcUiMode kcUiMode(void) {
    if (g_kcUi.open)
        return KcUiMode_Menu;
    if (g_kcUi.toast_until && kcNowTicks() < g_kcUi.toast_until)
        return KcUiMode_Toast;
    return KcUiMode_None;
}

static bool selectable(u32 index) {
    const KcCheat* c = &g_kcCheats.cheats[index];
    return !c->is_master && c->op_count > 0;
}

static void moveCursor(int delta) {
    const u32 count = g_kcCheats.count;
    if (!count)
        return;
    s32 cursor = (s32)g_kcUi.cursor;
    // Move, skipping labels (cheats with no opcodes) when possible.
    for (u32 tries = 0; tries < count; tries++) {
        cursor += delta;
        if (cursor < 0)
            cursor = (s32)count - 1;
        if (cursor >= (s32)count)
            cursor = 0;
        if (selectable((u32)cursor))
            break;
    }
    g_kcUi.cursor = (u32)cursor;
    if (g_kcUi.cursor < g_kcUi.scroll)
        g_kcUi.scroll = g_kcUi.cursor;
    if (g_kcUi.cursor >= g_kcUi.scroll + KC_MENU_LIST_ROWS)
        g_kcUi.scroll = g_kcUi.cursor - KC_MENU_LIST_ROWS + 1;
    changed();
}

static void page(int delta) {
    const u32 count = g_kcCheats.count;
    if (!count)
        return;
    s32 cursor = (s32)g_kcUi.cursor + delta * KC_MENU_LIST_ROWS;
    if (cursor < 0)
        cursor = 0;
    if (cursor >= (s32)count)
        cursor = (s32)count - 1;
    g_kcUi.cursor = (u32)cursor;
    s32 scroll = (s32)g_kcUi.scroll + delta * KC_MENU_LIST_ROWS;
    if (scroll > (s32)count - KC_MENU_LIST_ROWS)
        scroll = (s32)count - KC_MENU_LIST_ROWS;
    if (scroll < 0)
        scroll = 0;
    g_kcUi.scroll = (u32)scroll;
    if (g_kcUi.cursor < g_kcUi.scroll)
        g_kcUi.cursor = g_kcUi.scroll;
    if (g_kcUi.cursor >= g_kcUi.scroll + KC_MENU_LIST_ROWS)
        g_kcUi.cursor = g_kcUi.scroll + KC_MENU_LIST_ROWS - 1;
    changed();
}

static void toggle(u32 index) {
    if (index >= g_kcCheats.count || !selectable(index))
        return;
    kcCheatSetEnabled(index, !g_kcCheats.cheats[index].enabled);
    g_toggles_changed = true;
    changed();
}

extern bool kcOverlayAvailable(void);

static void openMenu(void) {
    g_kcUi.open = true;
    kcInputSetBlocked(true);
    if (g_kcCheats.count && !selectable(g_kcUi.cursor))
        moveCursor(1);
    changed();
    kcLog("menu opened");
}

static void closeMenu(void) {
    g_kcUi.open = false;
    g_suppress_until_release = true;
    changed();
    if (g_toggles_changed) {
        g_toggles_changed = false;
        kcCheatsSave();
    }
    kcLog("menu closed");
}

/// Up and down repeat while held.
static bool repeat(u64 held, u64 down, u64 mask, u64 now) {
    if (down & mask) {
        g_repeat_mask = mask;
        g_repeat_tick = now + kcMsToTicks(400);
        return true;
    }
    if ((held & mask) && g_repeat_mask == mask && now >= g_repeat_tick) {
        g_repeat_tick = now + kcMsToTicks(90);
        return true;
    }
    return false;
}

u64 kcUiTick(u64 held) {
    const u64 prev = g_prev_held;
    g_prev_held = held;
    const u64 down = held & ~prev;
    const u64 now = kcNowTicks();

    if (!g_kcUi.open) {
        if (g_suppress_until_release) {
            // After the menu closes, the game gets input again once the
            // buttons that closed it are up.
            if (!held) {
                g_suppress_until_release = false;
                kcInputSetBlocked(false);
            }
            return 0;
        }
        if (g_kcConfig.menu && pressed(held, prev, g_kcConfig.menu_combo)) {
            if (kcOverlayAvailable()) {
                openMenu();
                return 0;
            }
            kcLog("menu combo pressed, but the overlay is not available");
        }
        if (g_kcConfig.hotkeys) {
            for (u32 i = 0; i < g_kcCheats.count; i++) {
                KcCheat* c = &g_kcCheats.cheats[i];
                if (!c->hotkey || !selectable(i) || !pressed(held, prev, c->hotkey))
                    continue;
                kcCheatSetEnabled(i, !c->enabled);
                kcUiToast("%s: %s", c->name, c->enabled ? "ON" : "OFF");
                kcLog("hotkey: %s -> %s", c->name, c->enabled ? "on" : "off");
                g_toggles_changed = true;
            }
            if (g_toggles_changed) {
                g_toggles_changed = false;
                kcCheatsSave();
            }
        }
        return held;
    }

    if (down & KC_KEY_B) {
        closeMenu();
        return 0;
    }
    if (repeat(held, down, KC_KEY_DUP, now) || (down & KC_KEY_LS_UP))
        moveCursor(-1);
    else if (repeat(held, down, KC_KEY_DDOWN, now) || (down & KC_KEY_LS_DOWN))
        moveCursor(1);
    if (down & (KC_KEY_L | KC_KEY_DLEFT | KC_KEY_ZL))
        page(-1);
    if (down & (KC_KEY_R | KC_KEY_DRIGHT | KC_KEY_ZR))
        page(1);
    if (down & KC_KEY_A)
        toggle(g_kcUi.cursor);
    if (down & KC_KEY_PLUS) {
        kcCpuBoostToggle();
        changed();
    }
    if (down & KC_KEY_MINUS) {
        kcForce60Set(!kcOverlayForcedInterval());
        changed();
    }
    if (down & KC_KEY_Y) {
        g_kcUi.fps_shown = !g_kcUi.fps_shown;
        kcLog("frame rate counter %s", g_kcUi.fps_shown ? "on" : "off");
        changed();
    }
    if (down & KC_KEY_X) {
        for (u32 i = 0; i < g_kcCheats.count; i++) {
            if (selectable(i) && g_kcCheats.cheats[i].enabled) {
                kcCheatSetEnabled(i, false);
                g_toggles_changed = true;
            }
        }
        changed();
    }
    return 0;
}

// --------------------------------------------------------------- drawing

#define PANEL PAINT_HEX(0x242528)
#define FOOTER PAINT_HEX(0x1C1D20)
#define SELECTED PAINT_HEX(0x36383C)
#define ACCENT PAINT_HEX(0x00C3E3)
#define ACCENT_DARK PAINT_HEX(0x0D4852)
#define ACCENT_TEXT PAINT_HEX(0x8BE9F7)
#define TEXT PAINT_HEX(0xEDEDED)
#define DIM PAINT_HEX(0x9A9DA3)
#define CHIP PAINT_HEX(0x35373B)
#define TRACK_OFF PAINT_HEX(0x55575C)
#define KNOB PAINT_HEX(0xF2F2F2)
#define KNOB_OFF PAINT_HEX(0xD0D1D4)
#define SCROLL_TRACK PAINT_HEX(0x313236)
#define SCROLL_THUMB PAINT_HEX(0x6B6E74)
#define FPS_BG PAINT_HEX(0x1E1F22)
#define FPS_GOOD PAINT_HEX(0x3DDC84)
#define FPS_OK PAINT_HEX(0xF2C94C)
#define FPS_BAD PAINT_HEX(0xF2655A)
#define FPS_CPU PAINT_HEX(0xD0D3D8)

typedef struct {
    const PaintFont* title;
    const PaintFont* body;
    const PaintFont* small;
    const PaintFont* key; ///< Letters in button circles, chips.
    int w, pad, header_h, row_h, list_pad, footer_h, radius;
    int toggle_w, toggle_h, key_r, bar_w, chip_h, chip_pad, scroll_w;
    int toast_h, fps_h, fps_pad, fps_radius;
} Metrics;

static const Metrics g_small = {
    &g_font_title_s, &g_font_body_s, &g_font_small_s, &g_font_key_s,
    448, 18, 48, 32, 6, 42, 10,
    38, 21, 9, 4, 22, 9, 3,
    40, 32, 12, 8,
};
static const Metrics g_large = {
    &g_font_title_l, &g_font_body_l, &g_font_small_l, &g_font_key_l,
    704, 27, 72, 48, 9, 63, 15,
    57, 31, 13, 6, 33, 13, 4,
    60, 48, 18, 12,
};

/// Widths are multiples of 64 pixels, so that every row of a panel starts
/// 256-byte aligned for the GPU's copy.
static int align64(int v) {
    return (v + 63) & ~63;
}

static const Metrics* metrics(u32 size) {
    return size ? &g_large : &g_small;
}

static int panelHeight(const Metrics* m) {
    return m->header_h + 2 * m->list_pad + KC_MENU_LIST_ROWS * m->row_h + m->footer_h;
}

void kcUiPanelSize(KcUiMode mode, u32 size, u32* w, u32* h) {
    const Metrics* m = metrics(size);
    if (mode == KcUiMode_Toast) {
        const int tw = align64(2 * m->pad + m->bar_w + paintTextWidth(m->body, g_kcUi.toast));
        *w = (u32)(tw > m->w ? m->w : tw);
        *h = (u32)m->toast_h;
        return;
    }
    *w = (u32)m->w;
    *h = (u32)panelHeight(m);
}

u32 kcUiPanelRadius(KcUiMode mode, u32 size) {
    const Metrics* m = metrics(size);
    return mode == KcUiMode_Toast ? (u32)m->fps_radius : (u32)m->radius;
}

static void canvasFrom(PaintCanvas* pc, const KcCanvas* c) {
    paintInit(pc, c->pixels, (int)c->width, (int)c->height, (int)c->width);
}

/// A pill with text; returns its width. With x negative, ends at -x.
static int chip(PaintCanvas* c, const Metrics* m, int x, int cy, const char* s, bool accent) {
    const int w = paintTextWidth(m->key, s) + 2 * m->chip_pad;
    if (x < 0)
        x = -x - w;
    const int y = cy - m->chip_h / 2;
    paintRoundRect(c, x, y, w, m->chip_h, m->chip_h / 2, accent ? ACCENT_DARK : CHIP);
    if (accent)
        paintRoundOutline(c, x, y, w, m->chip_h, m->chip_h / 2, 1, ACCENT);
    paintText(c, m->key, x + m->chip_pad, paintCenterBaseline(m->key, cy), s,
              accent ? ACCENT_TEXT : DIM, 0);
    return w;
}

static void toggleSwitch(PaintCanvas* c, const Metrics* m, int x, int cy, bool on) {
    const int y = cy - m->toggle_h / 2;
    paintRoundRect(c, x, y, m->toggle_w, m->toggle_h, m->toggle_h / 2, on ? ACCENT : TRACK_OFF);
    const float r = (float)m->toggle_h / 2.f - (float)m->toggle_h / 7.f;
    const float kx = on ? (float)(x + m->toggle_w) - (float)m->toggle_h / 2.f
                        : (float)x + (float)m->toggle_h / 2.f;
    paintCircle(c, kx, (float)y + (float)m->toggle_h / 2.f, r, on ? KNOB : KNOB_OFF);
}

/// A button hint: the letter in a colored circle, then the label. Returns
/// the x after it.
static int keyHint(PaintCanvas* c, const Metrics* m, int x, int cy, const char* key, uint32_t color,
                   const char* label) {
    const float r = (float)m->key_r;
    paintRing(c, (float)x + r, (float)cy, r, m->key_r > 10 ? 2.f : 1.5f, color);
    const int kw = paintTextWidth(m->key, key);
    paintText(c, m->key, x + m->key_r - kw / 2, paintCenterBaseline(m->key, cy), key, color, 0);
    x += 2 * m->key_r + m->key_r / 2;
    x += paintText(c, m->small, x, paintCenterBaseline(m->small, cy), label, TEXT, 0);
    return x + m->key_r + m->key_r / 3;
}

static void drawMenu(PaintCanvas* c, const Metrics* m) {
    const int w = c->w, h = c->h;
    paintRect(c, 0, 0, w, h, PANEL);

    // Header: the game, then chips for what is on.
    const u32 count = g_kcCheats.count;
    u32 enabled = 0;
    for (u32 i = 0; i < count; i++)
        enabled += g_kcCheats.cheats[i].enabled && !g_kcCheats.cheats[i].is_master &&
                   g_kcCheats.cheats[i].op_count > 0;
    const int hcy = m->header_h / 2 + m->list_pad / 2;
    int right = w - m->pad;
    if (kcCpuBoostOn())
        right -= chip(c, m, -right, hcy, "CPU+", true) + m->chip_pad / 2;
    if (kcOverlayForcedInterval())
        right -= chip(c, m, -right, hcy, "60 FPS", true) + m->chip_pad / 2;
    if (count) {
        char on[16];
        kcSnprintf(on, sizeof(on), "%u on", enabled);
        right -= chip(c, m, -right, hcy, on, false) + m->chip_pad / 2;
    }
    paintText(c, m->title, m->pad, paintCenterBaseline(m->title, hcy), g_kcUi.header, TEXT,
              right - m->pad - m->chip_pad);

    // The list.
    const int top = m->header_h + m->list_pad;
    const int scroll_x = w - m->pad / 2 - m->scroll_w;
    const int toggle_x = scroll_x - m->pad / 2 - m->toggle_w;
    if (!count) {
        paintTextWrapped(c, m->body, m->pad, top + m->row_h, w - 2 * m->pad, m->row_h,
                         g_kcUi.status[0] ? g_kcUi.status : "No cheats loaded.", TEXT, 2);
        paintText(c, m->small, m->pad, top + 3 * m->row_h, "See sdmc:/kaihen/kaicheat/log.txt", DIM,
                  w - 2 * m->pad);
    }
    for (u32 i = 0; i < KC_MENU_LIST_ROWS; i++) {
        const u32 index = g_kcUi.scroll + i;
        if (index >= count)
            break;
        const KcCheat* cheat = &g_kcCheats.cheats[index];
        const int y = top + (int)i * m->row_h;
        const int cy = y + m->row_h / 2;
        if (index == g_kcUi.cursor) {
            // Off the left edge, so only the right corners are round.
            paintRoundRect(c, -m->radius, y + 1, toggle_x + m->toggle_w + m->pad / 4 + m->radius,
                           m->row_h - 2, m->row_h / 5, SELECTED);
            paintRect(c, 0, y + 1, m->bar_w, m->row_h - 2, ACCENT);
        }
        const int name_w = toggle_x - m->pad - m->pad / 2;
        if (cheat->is_master) {
            const char* always = "ALWAYS ON";
            const int aw = paintTextWidth(m->key, always);
            paintText(c, m->key, toggle_x + m->toggle_w - aw, paintCenterBaseline(m->key, cy), always,
                      DIM, 0);
            paintText(c, m->body, m->pad, paintCenterBaseline(m->body, cy),
                      cheat->name[0] ? cheat->name : "Master code", DIM, toggle_x + m->toggle_w - aw - m->pad * 3 / 2);
        } else if (!cheat->op_count) {
            paintText(c, m->small, m->pad, paintCenterBaseline(m->small, cy), cheat->name, DIM,
                      w - 2 * m->pad);
        } else {
            paintText(c, m->body, m->pad, paintCenterBaseline(m->body, cy), cheat->name, TEXT, name_w);
            toggleSwitch(c, m, toggle_x, cy, cheat->enabled);
        }
    }
    if (count > KC_MENU_LIST_ROWS) {
        const int track = KC_MENU_LIST_ROWS * m->row_h;
        int bar = track * KC_MENU_LIST_ROWS / (int)count;
        if (bar < m->row_h / 2)
            bar = m->row_h / 2;
        const int pos = (track - bar) * (int)g_kcUi.scroll / (int)(count - KC_MENU_LIST_ROWS);
        paintRoundRect(c, scroll_x, top, m->scroll_w, track, m->scroll_w / 2 + 1, SCROLL_TRACK);
        paintRoundRect(c, scroll_x, top + pos, m->scroll_w, bar, m->scroll_w / 2 + 1, SCROLL_THUMB);
    }

    // Footer: button hints.
    const int fy = h - m->footer_h;
    paintRect(c, 0, fy, w, m->footer_h, FOOTER);
    const int fcy = fy + m->footer_h / 2;
    int x = m->pad;
    x = keyHint(c, m, x, fcy, "A", PAINT_HEX(0x4CC35E), "Toggle");
    x = keyHint(c, m, x, fcy, "B", PAINT_HEX(0xE5534B), "Close");
    x = keyHint(c, m, x, fcy, "X", PAINT_HEX(0x3C8DF0), "All off");
    keyHint(c, m, x, fcy, "Y", PAINT_HEX(0xE8C440), "FPS");
    static const char minus[] = "\xE2\x88\x92 60 FPS", plus[] = "+ CPU";
    const int line = m->small->ascent * 9 / 10;
    const int mw = paintTextWidth(m->small, minus), pw = paintTextWidth(m->small, plus);
    paintText(c, m->small, w - m->pad - mw, fcy - line / 2 + m->small->cap / 2 - 1, minus, DIM, 0);
    paintText(c, m->small, w - m->pad - pw, fcy + line / 2 + m->small->cap / 2 + 1, plus, DIM, 0);
}

static void drawToast(PaintCanvas* c, const Metrics* m) {
    paintRect(c, 0, 0, c->w, c->h, PANEL);
    paintRect(c, 0, 0, m->bar_w, c->h, ACCENT);
    paintText(c, m->body, m->pad + m->bar_w, paintCenterBaseline(m->body, c->h / 2), g_kcUi.toast, TEXT,
              c->w - 2 * m->pad - m->bar_w);
}

void kcUiDraw(const KcCanvas* canvas, KcUiMode mode) {
    PaintCanvas c;
    canvasFrom(&c, canvas);
    const Metrics* m = metrics(canvas->size);
    if (mode == KcUiMode_Menu)
        drawMenu(&c, m);
    else
        drawToast(&c, m);
}

// ------------------------------------------------------ frame rate counter

static void fpsText(const KcFpsInfo* info, char* fps, size_t fps_size, char* cpu, size_t cpu_size) {
    kcSnprintf(fps, fps_size, "%u FPS", (info->fps_x10 + 5) / 10);
    if (info->cpu_mhz)
        kcSnprintf(cpu, cpu_size, "  \xC2\xB7  CPU %u", info->cpu_mhz);
    else
        cpu[0] = '\0';
}

void kcUiFpsSize(const KcFpsInfo* info, u32 size, u32* w, u32* h) {
    const Metrics* m = metrics(size);
    char fps[24], cpu[32];
    fpsText(info, fps, sizeof(fps), cpu, sizeof(cpu));
    *w = (u32)align64(2 * m->fps_pad + paintTextWidth(m->title, fps) + paintTextWidth(m->title, cpu));
    *h = (u32)m->fps_h;
}

u32 kcUiFpsRadius(u32 size) {
    return (u32)metrics(size)->fps_radius;
}

void kcUiDrawFps(const KcCanvas* canvas, const KcFpsInfo* info) {
    PaintCanvas c;
    canvasFrom(&c, canvas);
    const Metrics* m = metrics(canvas->size);
    char fps[24], cpu[32];
    fpsText(info, fps, sizeof(fps), cpu, sizeof(cpu));
    paintRect(&c, 0, 0, c.w, c.h, FPS_BG);
    // Green near the rate the game aims for, yellow below, red far below.
    const u32 target = 600 / (u32)(info->interval > 0 ? info->interval : 1);
    const uint32_t color = info->fps_x10 * 100 >= target * 95   ? FPS_GOOD
                           : info->fps_x10 * 100 >= target * 75 ? FPS_OK
                                                                : FPS_BAD;
    const int base = paintCenterBaseline(m->title, c.h / 2);
    const int tw = paintTextWidth(m->title, fps) + paintTextWidth(m->title, cpu);
    const int x0 = (c.w - tw) / 2;
    const int x = x0 + paintText(&c, m->title, x0, base, fps, color, 0);
    paintText(&c, m->title, x, base, cpu, FPS_CPU, 0);
}
