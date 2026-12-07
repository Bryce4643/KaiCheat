// SPDX-License-Identifier: GPL-2.0-only
// sdmc:/kaihen/config/kaicheat.ini, in the INI style of kaiHEN's kaihen.ini,
// and button combos such as "ZL+ZR+DUP".
#include "kc.h"

KcConfig g_kcConfig;

void kcConfigDefaults(KcConfig* cfg) {
    cfg->enabled_by_default = false;
    cfg->interval_ms = 16;
    cfg->restore_code = true;
    cfg->log = true;
    cfg->hotkeys = true;
    cfg->menu = true;
    cfg->menu_combo = KC_KEY_L | KC_KEY_DDOWN | KC_KEY_RS;
    cfg->orientation = KcOrientation_Auto;
    cfg->flip_x = 0;
    cfg->flip_y = 0;
    cfg->scale = 0;
    cfg->fps_counter = false;
    cfg->hook_input = true;
}

static const struct {
    const char* name;
    u64 mask;
} g_buttons[] = {
    {"A", KC_KEY_A}, {"B", KC_KEY_B}, {"X", KC_KEY_X}, {"Y", KC_KEY_Y},
    {"LS", KC_KEY_LS}, {"LSTICK", KC_KEY_LS}, {"L3", KC_KEY_LS},
    {"RS", KC_KEY_RS}, {"RSTICK", KC_KEY_RS}, {"R3", KC_KEY_RS},
    {"L", KC_KEY_L}, {"R", KC_KEY_R}, {"ZL", KC_KEY_ZL}, {"ZR", KC_KEY_ZR},
    {"PLUS", KC_KEY_PLUS}, {"+", KC_KEY_PLUS}, {"START", KC_KEY_PLUS},
    {"MINUS", KC_KEY_MINUS}, {"-", KC_KEY_MINUS}, {"SELECT", KC_KEY_MINUS},
    {"DLEFT", KC_KEY_DLEFT}, {"LEFT", KC_KEY_DLEFT},
    {"DUP", KC_KEY_DUP}, {"UP", KC_KEY_DUP},
    {"DRIGHT", KC_KEY_DRIGHT}, {"RIGHT", KC_KEY_DRIGHT},
    {"DDOWN", KC_KEY_DDOWN}, {"DOWN", KC_KEY_DDOWN},
    {"SL", KC_KEY_LEFT_SL | KC_KEY_RIGHT_SL}, {"SR", KC_KEY_LEFT_SR | KC_KEY_RIGHT_SR},
};

// "PLUS" is listed before "+" so that formatting prefers the word.
static const char* const g_format_names[] = {
    "A", "B", "X", "Y", "LS", "RS", "L", "R", "ZL", "ZR", "PLUS", "MINUS",
    "DLEFT", "DUP", "DRIGHT", "DDOWN",
};

bool kcParseCombo(const char* s, size_t len, u64* out_mask) {
    u64 mask = 0;
    size_t i = 0;
    while (i < len) {
        while (i < len && kcIsSpace(s[i]))
            i++;
        size_t start = i;
        // A token ends at '+', but a lone "+" (or a "-") is itself a token.
        if (i < len && (s[i] == '+' || s[i] == '-'))
            i++;
        else
            while (i < len && s[i] != '+' && !kcIsSpace(s[i]))
                i++;
        size_t end = i;
        while (i < len && kcIsSpace(s[i]))
            i++;
        if (i < len && s[i] == '+')
            i++;
        if (end == start)
            continue;
        bool found = false;
        for (size_t b = 0; b < KC_ARRAY_SIZE(g_buttons); b++) {
            if (kcStrlen(g_buttons[b].name) == end - start &&
                kcStrCaseEqN(g_buttons[b].name, s + start, end - start)) {
                mask |= g_buttons[b].mask;
                found = true;
                break;
            }
        }
        if (!found)
            return false;
    }
    if (!mask)
        return false;
    *out_mask = mask;
    return true;
}

void kcFormatCombo(u64 mask, char* out, size_t cap) {
    size_t n = 0;
    out[0] = '\0';
    for (size_t b = 0; b < KC_ARRAY_SIZE(g_format_names); b++) {
        if (!(mask & BIT(b)))
            continue;
        n += kcSnprintf(out + n, n < cap ? cap - n : 0, "%s%s", n ? "+" : "", g_format_names[b]);
    }
    if (mask & (KC_KEY_LEFT_SL | KC_KEY_RIGHT_SL))
        n += kcSnprintf(out + n, n < cap ? cap - n : 0, "%sSL", n ? "+" : "");
    if (mask & (KC_KEY_LEFT_SR | KC_KEY_RIGHT_SR))
        kcSnprintf(out + n, n < cap ? cap - n : 0, "%sSR", n ? "+" : "");
}

static bool parseBool(const char* v, size_t n, bool fallback) {
    if ((n == 1 && v[0] == '1') || (n == 4 && kcStrCaseEqN(v, "true", 4)) ||
        (n == 2 && kcStrCaseEqN(v, "on", 2)) || (n == 3 && kcStrCaseEqN(v, "yes", 3)))
        return true;
    if ((n == 1 && v[0] == '0') || (n == 5 && kcStrCaseEqN(v, "false", 5)) ||
        (n == 3 && kcStrCaseEqN(v, "off", 3)) || (n == 2 && kcStrCaseEqN(v, "no", 2)))
        return false;
    return fallback;
}

static bool parseUint(const char* v, size_t n, u32* out) {
    u32 x = 0;
    if (!n)
        return false;
    for (size_t i = 0; i < n; i++) {
        if (v[i] < '0' || v[i] > '9')
            return false;
        x = x * 10 + (u32)(v[i] - '0');
    }
    *out = x;
    return true;
}

static bool keyIs(const char* section, const char* key, size_t key_len,
                  const char* want_section, const char* want_key) {
    return !kcStrcmp(section, want_section) && kcStrlen(want_key) == key_len &&
           kcStrCaseEqN(key, want_key, key_len);
}

void kcConfigParse(KcConfig* cfg, const char* text, size_t len) {
    char section[32] = "";
    size_t i = 0;
    while (i < len) {
        size_t line_start = i;
        while (i < len && text[i] != '\n')
            i++;
        size_t line_end = i;
        i++;
        // Comments: a line starting with ';' or '#', or " ;" mid-line.
        for (size_t j = line_start; j < line_end; j++) {
            if ((text[j] == ';' || text[j] == '#') &&
                (j == line_start || kcIsSpace(text[j - 1]))) {
                line_end = j;
                break;
            }
        }
        while (line_start < line_end && kcIsSpace(text[line_start]))
            line_start++;
        while (line_end > line_start && kcIsSpace(text[line_end - 1]))
            line_end--;
        if (line_start == line_end)
            continue;
        const char* line = text + line_start;
        const size_t n = line_end - line_start;
        if (line[0] == '[' && line[n - 1] == ']') {
            size_t m = n - 2 < sizeof(section) - 1 ? n - 2 : sizeof(section) - 1;
            for (size_t k = 0; k < m; k++) {
                char c = line[1 + k];
                section[k] = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
            }
            section[m] = '\0';
            continue;
        }
        size_t eq = 0;
        while (eq < n && line[eq] != '=')
            eq++;
        if (eq == n)
            continue;
        size_t key_len = eq;
        while (key_len && kcIsSpace(line[key_len - 1]))
            key_len--;
        const char* value = line + eq + 1;
        size_t value_len = n - eq - 1;
        while (value_len && kcIsSpace(*value)) {
            value++;
            value_len--;
        }
        u32 number;
        if (keyIs(section, line, key_len, "cheats", "enabled_by_default"))
            cfg->enabled_by_default = parseBool(value, value_len, cfg->enabled_by_default);
        else if (keyIs(section, line, key_len, "cheats", "interval_ms") &&
                 parseUint(value, value_len, &number))
            cfg->interval_ms = number < 1 ? 1 : number > 1000 ? 1000 : number;
        else if (keyIs(section, line, key_len, "cheats", "restore_code_on_disable"))
            cfg->restore_code = parseBool(value, value_len, cfg->restore_code);
        else if (keyIs(section, line, key_len, "cheats", "hotkeys"))
            cfg->hotkeys = parseBool(value, value_len, cfg->hotkeys);
        else if (keyIs(section, line, key_len, "general", "log"))
            cfg->log = parseBool(value, value_len, cfg->log);
        else if (keyIs(section, line, key_len, "general", "hook_input"))
            cfg->hook_input = parseBool(value, value_len, cfg->hook_input);
        else if (keyIs(section, line, key_len, "menu", "enabled"))
            cfg->menu = parseBool(value, value_len, cfg->menu);
        else if (keyIs(section, line, key_len, "menu", "open_combo")) {
            u64 mask;
            if (kcParseCombo(value, value_len, &mask))
                cfg->menu_combo = mask;
        } else if (keyIs(section, line, key_len, "menu", "orientation")) {
            // Same order as KcOrientation.
            static const char* const names[] = {"auto", "normal", "flip_y", "flip_x", "rotate_180"};
            for (int k = 0; k < (int)KC_ARRAY_SIZE(names); k++)
                if (kcStrlen(names[k]) == value_len && kcStrCaseEqN(value, names[k], value_len))
                    cfg->orientation = k;
        } else if (keyIs(section, line, key_len, "menu", "flip_x"))
            cfg->flip_x = parseBool(value, value_len, cfg->flip_x) ? 1 : 0;
        else if (keyIs(section, line, key_len, "menu", "flip_y"))
            cfg->flip_y = parseBool(value, value_len, cfg->flip_y) ? 1 : 0;
        else if (keyIs(section, line, key_len, "menu", "fps_counter"))
            cfg->fps_counter = parseBool(value, value_len, cfg->fps_counter);
        else if (keyIs(section, line, key_len, "menu", "scale") &&
                 parseUint(value, value_len, &number))
            cfg->scale = number > 3 ? 3 : (int)number;
    }
}
