// SPDX-License-Identifier: GPL-2.0-only
// Cheat files as Atmosphère reads them:
//
//   [Cheat name]             a cheat; its opcodes follow as 8-digit hex words
//   04000000 0010583C 52800049
//   {Master code}            a master code, only as the first entry
//
// KaiCheat additionally reads a button combo in a cheat's name, as cheat
// collections write them, "[Invincibility <ZL+ZR+DDOWN>]", and toggles the
// cheat when the combo is pressed.
#include "cheats.h"

static void warn(KcWarnFn fn, KcCheatList* list, const char* msg, u32 line) {
    list->warnings++;
    if (fn)
        fn(msg, line);
}

/// Finds the last "<...>" in a name that parses as a combo.
static u64 hotkeyFromName(const char* name) {
    const size_t n = kcStrlen(name);
    for (size_t close = n; close-- > 0;) {
        if (name[close] != '>')
            continue;
        for (size_t open = close; open-- > 0;) {
            if (name[open] == '<') {
                u64 mask;
                if (kcParseCombo(name + open + 1, close - open - 1, &mask))
                    return mask;
                break;
            }
        }
    }
    return 0;
}

static KcCheat* addCheat(KcCheatList* list, const char* name, size_t name_len, bool master) {
    if (list->count >= KC_MAX_CHEATS)
        return NULL;
    KcCheat* c = &list->cheats[list->count++];
    memset(c, 0, sizeof(*c));
    // Trim the name.
    while (name_len && kcIsSpace(*name)) {
        name++;
        name_len--;
    }
    while (name_len && kcIsSpace(name[name_len - 1]))
        name_len--;
    if (name_len >= sizeof(c->name))
        name_len = sizeof(c->name) - 1;
    memcpy(c->name, name, name_len);
    c->name[name_len] = '\0';
    c->is_master = master;
    c->op_start = list->ops_used;
    c->hotkey = master ? 0 : hotkeyFromName(c->name);
    return c;
}

void kcCheatsParse(KcCheatList* list, const char* text, size_t len, KcWarnFn warn_fn) {
    list->count = 0;
    list->ops_used = 0;
    list->warnings = 0;
    KcCheat* current = NULL;
    u32 line = 1;
    size_t i = 0;
    // A UTF-8 byte order mark.
    if (len >= 3 && (u8)text[0] == 0xEF && (u8)text[1] == 0xBB && (u8)text[2] == 0xBF)
        i = 3;

    while (i < len) {
        const char c = text[i];
        if (c == '\n') {
            line++;
            i++;
            continue;
        }
        if (kcIsSpace(c)) {
            i++;
            continue;
        }
        if (c == '[' || c == '{') {
            const char close = c == '[' ? ']' : '}';
            size_t end = i + 1;
            while (end < len && text[end] != close && text[end] != '\n')
                end++;
            if (end >= len || text[end] != close) {
                warn(warn_fn, list, "unterminated cheat name", line);
                i = end;
                continue;
            }
            const bool master = c == '{';
            if (master && list->count != 0) {
                warn(warn_fn, list, "a master code {..} must come first; read as a cheat", line);
            }
            current = addCheat(list, text + i + 1, end - i - 1, master && list->count == 0);
            if (!current)
                warn(warn_fn, list, "too many cheats; the rest are ignored", line);
            i = end + 1;
            continue;
        }
        if (kcHexValue(c) >= 0) {
            size_t end = i;
            u32 value = 0;
            while (end < len && kcHexValue(text[end]) >= 0) {
                value = (value << 4) | (u32)kcHexValue(text[end]);
                end++;
            }
            const bool separated = end >= len || kcIsSpace(text[end]);
            if (end - i != 8 || !separated) {
                warn(warn_fn, list, "opcode words must be 8 hex digits; line skipped", line);
                while (end < len && text[end] != '\n')
                    end++;
                i = end;
                continue;
            }
            if (!current) {
                warn(warn_fn, list, "opcode before any [cheat name]; skipped", line);
            } else if (list->ops_used >= KC_OPCODE_POOL) {
                warn(warn_fn, list, "cheat file too large; opcodes dropped", line);
            } else if (current == &list->cheats[list->count - 1]) {
                list->ops[list->ops_used++] = value;
                current->op_count++;
            }
            i = end;
            continue;
        }
        // Anything else (comments, stray text): skip the line.
        warn(warn_fn, list, "unexpected text; line skipped", line);
        while (i < len && text[i] != '\n')
            i++;
    }
}

u32 kcCheatsApplyToggles(KcCheatList* list, const char* text, size_t len) {
    u32 applied = 0;
    KcCheat* pending = NULL;
    size_t i = 0;
    while (i < len) {
        size_t start = i;
        while (i < len && text[i] != '\n')
            i++;
        size_t end = i;
        i++;
        while (start < end && kcIsSpace(text[start]))
            start++;
        while (end > start && kcIsSpace(text[end - 1]))
            end--;
        if (start == end)
            continue;
        const char* s = text + start;
        const size_t n = end - start;
        if (s[0] == '[' && s[n - 1] == ']') {
            pending = NULL;
            char name[KC_MAX_NAME];
            size_t m = n - 2 < sizeof(name) - 1 ? n - 2 : sizeof(name) - 1;
            size_t a = 0;
            while (a < m && kcIsSpace(s[1 + a]))
                a++;
            memcpy(name, s + 1 + a, m - a);
            name[m - a] = '\0';
            size_t nl = kcStrlen(name);
            while (nl && kcIsSpace(name[nl - 1]))
                name[--nl] = '\0';
            for (u32 c = 0; c < list->count; c++) {
                if (!kcStrcmp(list->cheats[c].name, name) && !list->cheats[c].is_master) {
                    pending = &list->cheats[c];
                    break;
                }
            }
            continue;
        }
        if (!pending)
            continue;
        if ((n == 4 && kcStrCaseEqN(s, "true", 4)) || (n == 1 && s[0] == '1')) {
            pending->enabled = true;
            applied++;
        } else if ((n == 5 && kcStrCaseEqN(s, "false", 5)) || (n == 1 && s[0] == '0')) {
            pending->enabled = false;
            applied++;
        }
        pending = NULL;
    }
    return applied;
}

size_t kcCheatsWriteToggles(const KcCheatList* list, char* out, size_t cap) {
    size_t n = 0;
    for (u32 c = 0; c < list->count; c++) {
        const KcCheat* cheat = &list->cheats[c];
        if (cheat->is_master || !cheat->op_count)
            continue;
        n += kcSnprintf(out + n, n < cap ? cap - n : 0, "[%s]\n%s\n\n", cheat->name,
                        cheat->enabled ? "true" : "false");
    }
    return n < cap ? n : cap ? cap - 1 : 0;
}
