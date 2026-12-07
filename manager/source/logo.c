// SPDX-License-Identifier: GPL-2.0-only
// KaiCheat's logo, from the PNGs in data/ (made by tools/genlogo.py).
#include "app.h"
#include "logo_big_png.h"
#include "logo_small_png.h"
#include "stb_image.h"

const u32* logoImage(bool big, int* size) {
    static u32* images[2];
    static int sizes[2];
    static bool tried[2];
    const int i = big ? 1 : 0;
    if (!tried[i]) {
        tried[i] = true;
        int w = 0, h = 0, n = 0;
        images[i] = (u32*)stbi_load_from_memory(big ? logo_big_png : logo_small_png,
                                                (int)(big ? logo_big_png_size : logo_small_png_size),
                                                &w, &h, &n, 4);
        if (images[i] && w != h) {
            stbi_image_free(images[i]);
            images[i] = NULL;
        }
        sizes[i] = w;
    }
    *size = sizes[i];
    return images[i];
}
