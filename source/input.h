// SPDX-License-Identifier: GPL-2.0-only
// Controller input, seen through the game's own nn::hid calls.
#pragma once
#include "kc.h"
#include "modules.h"

/// Redirects the game's nn::hid::GetNpadState(s) imports in a module.
void kcInputHook(const KcModule* module);
/// How many import slots were redirected so far.
u32 kcInputHookedCount(void);
/// The buttons held on any controller the game read in the last 200 ms.
u64 kcInputHeld(void);
/// Whether the game read input at all recently.
bool kcInputSeen(void);
/// While set, the game reads no buttons and centered sticks.
void kcInputSetBlocked(bool blocked);
