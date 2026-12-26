// Animation: balanced
/* Pizza Oven: a 3D pizza turning in a wood fire.
 *
 * Left:  the kitchen. A chef tosses dough, higher when you type faster. The
 *        lit sign shows the layer, the string of lamps the Bluetooth profiles,
 *        the jars the modifiers. Last key, locks and WPM are on the counter.
 * Right: the pizza. Typing speed feeds the fire, which goes out while the
 *        split link is down.
 *
 * The toppings repeat three times around the pizza, so a third of a turn per
 * loop looks endless. All motion repeats exactly every LOOP_MS.
 */
#include "mip_canvas.h"

#define W ((int)KSM_WIDTH)
#define H ((int)KSM_HEIGHT)
#define LOOP_MS 2400u /* 24 frames, matches the simulator's export */

/* Colours: 1 is dark, 0 is light. The kitchen is always dark. In the light
 * version the status bars and bricks are bright; pizza_oven_dark builds this file
 * with PIZZA_DARK to darken those too, with larger text and icons on the jars. Both are drawn for Studio's light setting,
 * because its dark setting swaps every pixel and would show a negative. */
#ifndef PIZZA_DARK
#define PIZZA_DARK 0
#endif
#define GROUND 1
#define LINE 0
#define JOINT (!PIZZA_DARK) /* mortar between the bricks */

/* ---- Helpers ---- */

/* Sine: 256 steps per turn, -127..127 */
static int isin(int a) {
    static const uint8_t QUARTER[65] = {
        0, 3, 6, 9, 12, 16, 19, 22, 25, 28, 31, 34, 37, 40, 43, 46, 49,
        51, 54, 57, 60, 63, 65, 68, 71, 73, 76, 78, 81, 83, 85, 88, 90, 92,
        94, 96, 98, 100, 102, 104, 106, 107, 109, 111, 112, 113, 115, 116, 117, 118, 120,
        121, 122, 122, 123, 124, 125, 125, 126, 126, 126, 127, 127, 127, 127};
    int q = a & 127;
    int s = QUARTER[q > 64 ? 128 - q : q];
    return (a & 128) ? -s : s;
}

/* Distance covered so far when moving `total` steps per loop */
static int travel(uint32_t now, int total) {
    return (int)(now % LOOP_MS * (uint32_t)total / LOOP_MS);
}

/* Ordered dither: tone 0 (paper) .. 16 (solid ink) */
static uint8_t tone_px(int x, int y, int tone) {
    static const uint8_t M[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    return tone > M[y & 3][x & 3];
}

/* Repeatable noise, 0..255 */
static int noise(int n) {
    uint32_t v = (uint32_t)n * 2654435761u;
    v ^= v >> 15;
    v *= 2246822519u;
    return (int)(v >> 24);
}

static void swap_rows(uint8_t *fb, int top, int end) {
    for (int y = top; y < end; y++) {
        for (int x = 0; x < W; x++) ksm_px(fb, x, y, !ksm_get_px(fb, x, y));
    }
}

/* ---- Shared status ---- */

static void draw_header(uint8_t *fb, uint8_t level, uint8_t charging) {
    char text[6] = "--";
    if (level <= 100u) ksm_format_u8(text, level, "%");
    ksm_icon_battery(fb, 3, 3, level, charging);
    if (PIZZA_DARK) {
        ksm_text5x7(fb, 23, 4, text, 1);
    } else {
        ksm_text3x5(fb, 24, 5, text, 1);
    }
}

/* Copy src, ending in ".." when it is longer than max (max <= 11) */
static int fit(char out[12], const char *src, int max) {
    int n = 0;
    while (src[n] && n < max) {
        out[n] = src[n];
        n++;
    }
    if (src[n]) out[n - 1] = out[n - 2] = '.';
    out[n] = '\0';
    return n;
}

/* 5x7 text at double size */
static void big_text(uint8_t *fb, int x, int y, const char *text, uint8_t ink) {
    for (; *text; text++, x += 12) {
        const uint8_t *g = ksm_font5x7(*text);
        for (int i = 0; i < 10; i++) {
            for (int j = 0; j < 14; j++) {
                if (g[i / 2] >> (j / 2) & 1) ksm_px(fb, x + i, y + j, ink);
            }
        }
    }
}

/* Centred in a 14 pixel high row: double size up to 5 characters, else bold.
 * Returns whether it had to fall back to bold. */
static uint8_t readable_text(uint8_t *fb, int y, const char *src, uint8_t ink) {
    char text[12];
    int n = fit(text, src, 8);
    if (n <= 5) {
        big_text(fb, (W - (n * 12 - 2)) / 2, y, text, ink);
        return 0;
    }
    int x = (W - (n * 7 - 1)) / 2;
    for (int i = 0; i < n; i++, x += 7) {
        const char letter[2] = {text[i], '\0'};
        ksm_text5x7(fb, x, y + 2, letter, ink);
        ksm_text5x7(fb, x + 1, y + 2, letter, ink);
    }
    return 1;
}

/* Centred 5x7 text, doubled when it fits */
static void draw_title(uint8_t *fb, int y, const char *src, uint8_t ink) {
    char text[12];
    int n = fit(text, src, 11);
    int k = n <= 5 ? 2 : 1;
    int x = (W - (n * 6 - 1) * k) / 2;
    if (k == 1) y += 4;
    for (int c = 0; c < n; c++) {
        const uint8_t *g = ksm_font5x7(text[c]);
        for (int i = 0; i < 5 * k; i++) {
            for (int j = 0; j < 7 * k; j++) {
                if (g[i / k] >> (j / k) & 1) ksm_px(fb, x + c * 6 * k + i, y + j, ink);
            }
        }
    }
}

/* ---- Left half: the kitchen ---- */

#define UNIT 8 /* pizza coordinates are in 1/8 pixel */
#define COUNTER 117

static void draw_output(uint8_t *fb, const ksm_state_t *s) {
    if (s->transport == KSM_TRANSPORT_USB) {
        ksm_icon_usb(fb, 54, 3);
    } else if (s->transport == KSM_TRANSPORT_NONE) {
        ksm_icon_wireless_off(fb, 54, 3);
    } else if (s->profiles_connected >> s->active_profile & 1) {
        ksm_icon_wireless_ok(fb, 54, 3);
    } else if (s->profiles_bonded >> s->active_profile & 1) {
        ksm_icon_wireless_off(fb, 54, 3);
    } else {
        ksm_icon_wireless_open(fb, 54, 3);
    }
}

static void ball(uint8_t *fb, int cx, int cy, int rx, int ry, uint8_t on) {
    for (int dy = -ry; dy <= ry; dy++) {
        for (int dx = -rx; dx <= rx; dx++) {
            if (dx * dx * ry * ry + dy * dy * rx * rx <= rx * rx * ry * ry + rx * ry) {
                ksm_px(fb, cx + dx, cy + dy, on);
            }
        }
    }
}

static void limb(uint8_t *fb, int x0, int y0, int x1, int y1, int size, uint8_t on) {
    int dx = x1 - x0, dy = y1 - y0;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy, n = ax > ay ? ax : ay;
    for (int i = 0; i <= n; i += 2) {
        ksm_fill_rect(fb, x0 + (n ? dx * i / n : 0) - size / 2, y0 + (n ? dy * i / n : 0) - size / 2, size,
                      size, on);
    }
}

#define SIGN_X 2
#define SIGN_BIG 5 /* longest name in big letters */

/* Theatre sign: bulbs chase each other around the layer name */
static void draw_sign(uint8_t *fb, const ksm_state_t *s) {
    const int left = SIGN_X, wide = W - 2 * SIGN_X - 2; /* path of the bulbs */
    ksm_round_rect(fb, left - 1, 15, wide + 4, 25, LINE);
    int run = travel(s->now_ms, 24) / 2;
    for (int d = 0; d < 2 * wide + 40; d += 4) { /* 4 pixels apart, clockwise */
        int x = left, y = 37 - (d - 2 * wide - 20);
        if (d < wide) {
            x = left + d, y = 17;
        } else if (d < wide + 20) {
            x = left + wide, y = 17 + d - wide;
        } else if (d < 2 * wide + 20) {
            x = left + wide - (d - wide - 20), y = 37;
        }
        if ((d / 4 + 12 - run) % 3) {
            ksm_px(fb, x, y, LINE);
        } else {
            ksm_fill_rect(fb, x, y, 2, 2, LINE);
        }
    }
    const char *name = s->layer_name[0] ? s->layer_name : "BASE";
    uint8_t small = 0;
    if (PIZZA_DARK) {
        small = readable_text(fb, 21, name, LINE);
    } else {
        char text[12];
        int n = fit(text, name, 9);
        small = n > SIGN_BIG;
        if (small) {
            ksm_text5x7(fb, (W - (n * 6 - 1)) / 2, 23, text, LINE);
        } else {
            draw_title(fb, 21, name, LINE);
        }
    }
    for (int i = 0; small && i < 8; i++) {
        ksm_fill_rect(fb, 13 + i * 5 + (i > s->layer) * 2, 33, i == s->layer ? 4 : 2, 1, LINE);
    }
}

/* String of lamps: glowing = selected, ring = connected, dotted = paired */
static void draw_lamps(uint8_t *fb, const ksm_state_t *s) {
    for (int x = 0; x < W; x++) ksm_px(fb, x, 42 + (x % 14) * (13 - x % 14) / 16, LINE);
    for (int i = 0; i < (int)KSM_PROFILE_COUNT; i++) {
        uint8_t selected = s->transport == KSM_TRANSPORT_BLE && i == s->active_profile;
        uint8_t connected = s->profiles_connected >> i & 1, bonded = s->profiles_bonded >> i & 1;
        int cx = 6 + i * 14, cy = 51 + isin(travel(s->now_ms, 256) + i * 60) / 100;
        ksm_vline(fb, cx, 43, cy - 48, LINE);
        if (!selected && !connected && !bonded) {
            ball(fb, cx, cy - 3, 1, 2, LINE);
            continue;
        }
        const int rim = PIZZA_DARK ? 42 : 30, ring = PIZZA_DARK ? 30 : 20; /* squared radii */
        for (int dy = -6; dy <= 6; dy++) {
            for (int dx = -6; dx <= 6; dx++) {
                int d2 = dx * dx + dy * dy;
                if (d2 >= rim) continue;
                uint8_t lit = selected || (d2 >= ring && (connected || ((dx + dy) & 1)));
                if (selected && !connected && d2 >= ring - 7 && d2 < ring) lit = 0; /* out of reach */
                ksm_px(fb, cx + dx, cy + dy, lit ? LINE : GROUND);
            }
        }
        if (PIZZA_DARK) {
            const char digit[2] = {(char)('1' + i), '\0'};
            ksm_text5x7(fb, cx - 2, cy - 3, digit, selected ? GROUND : LINE);
        } else {
            ksm_glyph3x5(fb, cx - 1, cy - 2, (char)('1' + i), selected ? GROUND : LINE);
        }
        for (int k = 0; !PIZZA_DARK && selected && k < 8; k++) { /* rays */
            int a = k * 32 + 16, far = 8 + ((travel(s->now_ms, 8) + k) & 1);
            ksm_px(fb, cx + far * isin(a + 64) / 127, cy + far * isin(a) / 127, LINE);
        }
    }
}

/* Tiled wall with salami and garlic swinging from hooks */
static void draw_wall(uint8_t *fb, uint32_t now) {
    for (int y = 60; y < COUNTER; y++) {
        for (int x = 0; x < W; x++) {
            int row = (y - 60) / 8;
            if (((y - 60) % 8 == 7 && x % 2) || ((x + row % 2 * 6) % 12 == 11 && y % 2)) ksm_px(fb, x, y, LINE);
        }
    }
    for (int j = 0; j < 27; j++) {
        int swing = isin(travel(now, 256)) * j / 1100;
        int left = 6 + swing, right = 61 + isin(travel(now, 256) + 90) * j / 1100;
        if (j < 6) {
            ksm_px(fb, left, 60 + j, LINE);
            ksm_px(fb, right, 60 + j, LINE);
            continue;
        }
        int half = j < 8 || j > 24 ? 1 : 3;
        ksm_hline(fb, left - half - 1, 60 + j, half * 2 + 3, GROUND);
        for (int x = -half; x <= half; x++) {
            ksm_px(fb, left + x, 60 + j, (j + x + 8) % 5 ? LINE : GROUND); /* tied with string */
        }
        int knob = (j - 6) % 7, bulge = knob < 1 || knob > 5 ? 1 : 3; /* garlic */
        ksm_hline(fb, right - bulge - 1, 60 + j, bulge * 2 + 3, GROUND);
        ksm_hline(fb, right - bulge, 60 + j, bulge * 2 + 1, LINE);
        if (bulge == 3) ksm_px(fb, right + 1 - (knob > 3), 60 + j, GROUND);
    }
}

/* The dough: a floppy disc in space, spinning as it flies */
static void draw_dough(uint8_t *fb, int cx, int cy, int spin, int tip, int lean, int r) {
    for (int pass = 0; pass < 4; pass++) { /* outline below and above, then the dough */
        int layer = pass < 2 ? pass * 3 : pass - 1, reach = pass < 2 ? r + 1 : r;
        for (int dy = -reach; dy <= reach; dy++) {
            for (int dx = -reach; dx <= reach; dx++) {
                int v = (dy * 127 - dx * lean) / tip;
                int d2 = dx * dx + v * v;
                if (d2 > reach * reach) continue;
                /* the rim flops up and down as it turns */
                int flop = d2 > r * r / 3 ? isin(spin * 2 + dx * 9 + v * 5) / 90 : 0;
                int x = cx + dx, y = cy + dy - layer + flop;
                uint8_t ink = pass < 2;
                if (pass == 3) {
                    int a = dx * isin(spin + 64) + v * isin(spin), b = v * isin(spin + 64) - dx * isin(spin);
                    a /= 127, b /= 127;
                    /* two curved folds, so the turning shows */
                    int arm = a < 0 ? -a : a, off = (a < 0 ? -b : b) - arm * arm / 13 + 2;
                    if (arm > 2 && arm < 12 && off >= 0 && off < 2) ink = 1;
                }
                ksm_px(fb, x, y, ink);
                ksm_px(fb, x, y + 1, ink); /* no gaps where the dough stretches */
            }
        }
    }
}

static void draw_chef(uint8_t *fb, int wpm, uint32_t now) {
    const int cx = 34;
    int t = travel(now, 256) % 128; /* two throws per loop: 0..95 in the air, then a push */
    int high = 5 + (wpm > 108 ? 108 : wpm) / 12; /* stays clear of the lamps */
    int air = t < 96 ? high * (48 * 48 - (t - 48) * (t - 48)) / (48 * 48) : 0;
    int dip = t >= 96 ? isin((t - 96) * 4) * 4 / 127 : 0; /* knees and arms load the throw */
    int hands = t < 14 ? 3 - t / 5 : 0;                   /* follow through */
    int hy = 88 + dip / 2;

    /* body, apron and scarf */
    for (int y = hy + 20; y < COUNTER; y++) {
        int half = 9 + (y - hy - 20) / 3;
        if (half > 13) half = 13;
        ksm_hline(fb, cx - half - 1, y, half * 2 + 3, 1);
        ksm_hline(fb, cx - half, y, half * 2 + 1, 0);
        ksm_px(fb, cx - 6, y, 1);
        ksm_px(fb, cx + 6, y, 1);
    }
    ksm_px(fb, cx, hy + 27, 1);
    ksm_px(fb, cx, hy + 31, 1);

    /* arms: both outlines first, then both sleeves */
    int hand_y = 85 + dip - hands;
    for (int k = 0; k < 4; k++) {
        int side = k & 1 ? 1 : -1, size = k < 2 ? 7 : 5;
        uint8_t ink = k < 2;
        int elbow_x = cx + side * 19, elbow_y = hy + 16 + dip / 2;
        if (ink) { /* leave the shirt itself alone */
            limb(fb, cx + side * 15, hy + 21, elbow_x, elbow_y, size, ink);
        } else {
            limb(fb, cx + side * 9, hy + 24, elbow_x, elbow_y, size, ink);
        }
        limb(fb, elbow_x, elbow_y, cx + side * 15, hand_y, size - 1, ink);
        if (!ink) ksm_hline(fb, cx + side * 16 - 2, hand_y + 4, 5, 1); /* cuff */
    }

    /* head: ears, face, big moustache, hat */
    ball(fb, cx - 9, hy + 13, 2, 3, 1);
    ball(fb, cx + 9, hy + 13, 2, 3, 1);
    ball(fb, cx, hy + 13, 9, 9, 1);
    ball(fb, cx - 9, hy + 13, 1, 2, 0);
    ball(fb, cx + 9, hy + 13, 1, 2, 0);
    ball(fb, cx, hy + 13, 8, 8, 0);
    int blink = travel(now, 24) == 17;
    for (int side = -1; side <= 1; side += 2) { /* eyes follow the dough */
        ksm_fill_rect(fb, cx + side * 3 - (side < 0), hy + 10 - (air > 6), 2, blink ? 1 : 3, 1);
        ksm_hline(fb, cx + side * 4 - 1, hy + 7 - (air > 6), 3, 1);
        int curl = air > high / 2;
        ksm_fill_rect(fb, side < 0 ? cx - 5 : cx + 1, hy + 15, 5, 2, 1);
        ksm_px(fb, cx + side * 6, hy + 14, 1);
        ksm_px(fb, cx + side * 7, hy + 13 - curl, 1);
    }
    ball(fb, cx, hy + 13, 1, 1, 0);
    ksm_hline(fb, cx - 1, hy + 14, 3, 1);
    if (air > 6) {
        ksm_fill_rect(fb, cx - 1, hy + 18, 3, 2, 1); /* oh! */
    } else {
        ksm_hline(fb, cx - 2, hy + 19, 5, 1);
    }
    ball(fb, cx - 5, hy - 2, 5, 5, 1);
    ball(fb, cx + 5, hy - 2, 5, 5, 1);
    ball(fb, cx, hy - 3, 6, 5, 1);
    ksm_fill_rect(fb, cx - 8, hy + 1, 17, 5, 1);
    ball(fb, cx - 5, hy - 2, 4, 4, 0);
    ball(fb, cx + 5, hy - 2, 4, 4, 0);
    ball(fb, cx, hy - 3, 5, 4, 0);
    ksm_fill_rect(fb, cx - 7, hy + 1, 15, 4, 0);
    ksm_hline(fb, cx - 7, hy + 1, 15, 1);
    ksm_vline(fb, cx - 3, hy - 4, 4, 1);
    ksm_vline(fb, cx + 3, hy - 4, 4, 1);
    ksm_fill_rect(fb, cx - 2, hy + 21, 5, 2, 1); /* scarf */

    int lean = isin(travel(now, 512) + 40) * 24 / 127;
    draw_dough(fb, cx, 81 + dip - air, travel(now, 512), 46 + air, air > 3 ? lean : lean / 4, 15);

    for (int i = 0; i < 16; i++) { /* flour drifting down */
        int age = (travel(now, 48) + i * 11) % 48;
        int x = 14 + noise(i + 3) * 40 / 256 + isin(age * 6 + i * 40) / 60;
        if (x > 22 && x < 46) x += x < 34 ? -14 : 14;
        ksm_px(fb, x, 70 + age, LINE);
    }
}

/* The 9x9 modifier icons of Keebart Horizon, so they match the official preset.
 * Bit 8 is the left column. */
static const uint16_t MOD_ICONS[4][9] = {
    {0x010, 0x038, 0x06c, 0x0c6, 0x183, 0x1ef, 0x028, 0x028, 0x038}, /* shift */
    {0x000, 0x010, 0x038, 0x06c, 0x0c6, 0x183, 0x101, 0x000, 0x000}, /* ctrl */
    {0x000, 0x1c1, 0x060, 0x030, 0x018, 0x00c, 0x007, 0x000, 0x000}, /* alt */
    {0x0c6, 0x129, 0x0fe, 0x028, 0x028, 0x028, 0x0fe, 0x129, 0x0c6}, /* gui */
};

/* Topping jars. Holding a modifier pops the lid and lights the jar. */
static void draw_jar(uint8_t *fb, int x, const char *name, const uint16_t icon[9], uint8_t held,
                     uint32_t now) {
    int lid = held ? 4 + (travel(now, 12) & 1) : 0;
    ksm_fill_rect(fb, x - 1, COUNTER - 2, 17, 18, GROUND);
    ksm_fill_rect(fb, x + 1, COUNTER - 2 - lid, 13, 4, GROUND);
    ksm_fill_rect(fb, x + 5, COUNTER - 4 - lid, 5, 2, GROUND);
    ksm_fill_rect(fb, x + 2, COUNTER - 1 - lid, 11, 2, LINE);
    ksm_fill_rect(fb, x + 6, COUNTER - 3 - lid, 3, 1, LINE);
    if (held) {
        ksm_fill_round_rect(fb, x, COUNTER + 2, 15, 13, LINE);
        for (int i = 0; i < 4; i++) { /* toppings jump out */
            int age = (travel(now, 48) + i * 3) % 12;
            ksm_fill_rect(fb, x + 4 + i * 2 + (i - 2) * age / 6, COUNTER + 1 - age * (12 - age) / 12, 2, 1, LINE);
        }
    } else {
        ksm_round_rect(fb, x, COUNTER + 2, 15, 13, LINE);
        for (int i = 0; !PIZZA_DARK && i < 9; i++) {
            ksm_px(fb, x + 2 + i * 5 % 11, COUNTER + 11 + (i & 1), LINE);
        }
    }
    if (!PIZZA_DARK) {
        ksm_text3x5(fb, x + 2, COUNTER + 5, name, held ? GROUND : LINE);
        return;
    }
    for (int j = 0; j < 9; j++) {
        for (int i = 0; i < 9; i++) {
            if (icon[j] >> (8 - i) & 1) ksm_px(fb, x + 3 + i, COUNTER + 4 + j, held ? GROUND : LINE);
        }
    }
}

static void draw_counter(uint8_t *fb, const ksm_state_t *s) {
    /* checked tablecloth, then last key and typing speed */
    ksm_fill_rect(fb, 0, 133, W, H - 133, 0);
    for (int y = 134; y < 142; y++) {
        for (int x = 0; x < W; x++) {
            int a = x / 4 & 1, b = (y - 134) / 4 & 1;
            ksm_px(fb, x, y, a && b ? 1 : a || b ? (x + y) & 1 : 0);
        }
    }
    ksm_hline(fb, 0, 133, W, 1);
    ksm_hline(fb, 0, 142, W, 1);
    const char *lock = s->locks & KSM_LOCK_CAPS        ? "CAPS"
                       : s->locks & KSM_LOCK_CAPS_WORD ? "WORD"
                                                       : "";
    char key[12], wpm[6];
    fit(key, s->last_key, 6);
    ksm_text5x7(fb, 2, lock[0] ? 144 : 148, key, 1);
    if (lock[0]) {
        ksm_fill_rect(fb, 1, 152, 19, 8, 1);
        ksm_text3x5(fb, 3, 154, lock, 0);
    }
    ksm_format_u8(wpm, s->wpm, 0);
    ksm_text5x7(fb, W - 1 - ksm_text5x7_width(wpm), 144, wpm, 1);
    ksm_text3x5(fb, W - 12, 154, "WPM", 1);
}

/* Larger version: last key across the whole width, locks and speed below */
static void draw_big_counter(uint8_t *fb, const ksm_state_t *s) {
    for (int x = 0; x < W; x++) ksm_px(fb, x, 133 + (x / 2 & 1), LINE);
    readable_text(fb, 136, s->last_key, LINE);

    char wpm[6];
    ksm_format_u8(wpm, s->wpm, 0);
    int wide = ksm_text5x7_width(wpm) + 21; /* number, gap, WPM */
    const char *lock = s->locks & KSM_LOCK_CAPS        ? "CAPS"
                       : s->locks & KSM_LOCK_CAPS_WORD ? "WORD"
                                                       : "";
    int x = lock[0] ? W - 1 - wide : (W - wide) / 2;
    ksm_text5x7(fb, x, 152, wpm, LINE);
    ksm_text5x7(fb, x + wide - 17, 152, "WPM", LINE);
    if (lock[0]) {
        ksm_fill_rect(fb, 0, 151, 26, 9, LINE);
        ksm_text5x7(fb, 1, 152, lock, GROUND);
    }
}

void ksm_preset_render_left(uint8_t fb[KSM_FB_BYTES], const ksm_state_t *s) {
    ksm_clear(fb);
    draw_header(fb, s->central_battery, s->central_charging);
    draw_output(fb, s);
    if (PIZZA_DARK) swap_rows(fb, 0, 14);
    ksm_fill_rect(fb, 0, 14, W, H - 14, GROUND);

    draw_wall(fb, s->now_ms);
    draw_sign(fb, s);
    draw_chef(fb, s->wpm, s->now_ms);
    draw_lamps(fb, s);

    ksm_fill_rect(fb, 0, COUNTER, W, H - COUNTER, GROUND);
    draw_jar(fb, 1, "SFT", MOD_ICONS[0], s->mods & KSM_MOD_SHIFT ? 1 : 0, s->now_ms);
    draw_jar(fb, 18, "CTL", MOD_ICONS[1], s->mods & KSM_MOD_CTRL ? 1 : 0, s->now_ms);
    draw_jar(fb, 35, "ALT", MOD_ICONS[2], s->mods & KSM_MOD_ALT ? 1 : 0, s->now_ms);
    draw_jar(fb, 52, "GUI", MOD_ICONS[3], s->mods & KSM_MOD_GUI ? 1 : 0, s->now_ms);

    if (PIZZA_DARK) {
        draw_big_counter(fb, s);
    } else {
        draw_counter(fb, s);
    }
}

/* ---- Right half: the oven ---- */

#define PIZZA_X 34
#define PIZZA_Y 78
#define RADIUS 31
#define RIM 25     /* where the crust starts */
#define DOUGH 6    /* layers below the cheese */
#define CRUST 3    /* layers the crust rises above it */

typedef struct {
    int16_t u, v; /* centre on the pizza, in units */
    uint8_t r;    /* radius in units */
    uint8_t kind;
} topping_t;

enum { SALAMI, OLIVE, BASIL, CHAR };

/* One third of the pizza: distance from the middle, direction, size, kind */
static const uint8_t RECIPE[][4] = {
    {15, 8, 47, SALAMI}, {17, 51, 42, SALAMI}, {7, 30, 19, OLIVE},  {21, 29, 21, OLIVE},
    {8, 74, 17, BASIL},  {29, 14, 13, CHAR},   {29, 40, 17, CHAR},  {29, 61, 11, CHAR},
};
#define PER_THIRD ((int)(sizeof(RECIPE) / sizeof(RECIPE[0])))
#define TOPPINGS (PER_THIRD * 3)
#define CHARS 3

static void place_toppings(topping_t *t, int spin) {
    for (int i = 0; i < TOPPINGS; i++) {
        const uint8_t *r = RECIPE[i % PER_THIRD];
        /* spin and thirds are in 1/3 steps to divide the circle evenly */
        int a = (r[1] * 3 + i / PER_THIRD * 256 + spin) / 3;
        t[i].u = (int16_t)(r[0] * UNIT * isin(a + 64) / 127);
        t[i].v = (int16_t)(r[0] * UNIT * isin(a) / 127);
        t[i].r = r[2];
        t[i].kind = r[3];
    }
}

typedef struct {
    int8_t sn[3], cs[3]; /* direction of the three cuts */
} cuts_t;

/* Cheese, sauce and cuts, seen from above */
static uint8_t cheese_ink(const cuts_t *cuts, int u, int v, int d2, int x, int y) {
    const int sauce = (RIM - 2) * UNIT;
    if (d2 > sauce * sauce) return tone_px(x, y, 12);
    for (int i = 0; i < 3; i++) {
        int off = u * cuts->sn[i] - v * cuts->cs[i];
        if (off > -5 * 127 && off < 5 * 127) return 1;
    }
    return tone_px(x, y, 1);
}

/* Burnt spots on the crust. They are the last CHARS toppings of each third. */
static uint8_t rim_ink(const topping_t *t, int u, int v, int x, int y) {
    for (int i = PER_THIRD - CHARS; i < TOPPINGS; i++) {
        if (i % PER_THIRD == 0) i += PER_THIRD - CHARS;
        int du = u - t[i].u, dv = v - t[i].v;
        if (du * du + dv * dv < t[i].r * t[i].r) return tone_px(x, y, 9);
    }
    return 0;
}

/* One layer of a topping. Lower layers are solid and show as its side. */
static void draw_topping_layer(uint8_t *fb, const topping_t *t, int layer, int cx, int cy, int flat,
                               int roll) {
    int tall = t->kind == OLIVE ? 2 : 1;
    if (t->kind == CHAR || layer > tall) return;
    int px = cx + t->u / UNIT, py = cy + (t->v * flat + t->u * roll) / (127 * UNIT);
    int reach = t->r / UNIT + 1;
    for (int y = py - reach; y <= py + reach; y++) {
        for (int x = px - reach; x <= px + reach; x++) {
            int u = (x - cx) * UNIT;
            int du = u - t->u, dv = ((y - cy) * UNIT * 127 - u * roll) / flat - t->v;
            int e2 = du * du + dv * dv;
            if (e2 >= t->r * t->r) continue;
            uint8_t ink = 1;
            if (layer == tall && t->kind == SALAMI && e2 <= (t->r - 9) * (t->r - 9)) ink = tone_px(x, y, 8);
            if (layer == tall && t->kind == OLIVE) ink = e2 > 50;
            ksm_px(fb, x, y, ink);
        }
    }
}

/* Drawn as a few surfaces at different heights, far to near: side of the dough,
 * cheese, inner wall of the crust, toppings, top of the crust. The height
 * lifts each one on screen, which gives the pizza real depth. */
static void draw_pizza(uint8_t *fb, uint32_t now) {
    topping_t t[TOPPINGS];
    int spin = travel(now, 256);
    int tilt = 34 + isin(travel(now, 256)) / 14; /* 0 edge-on, 64 from above */
    int roll = isin(travel(now, 256) + 64) * 30 / 127; /* leans left, then right */
    int flat = isin(tilt), rise = isin(tilt + 64);
    int middle = PIZZA_Y + isin(travel(now, 256) + 64) / 60;
    int lean = RADIUS * (roll < 0 ? -roll : roll) / 127;
    int half = RADIUS * flat / 127 + lean + 1;
    int thick = (DOUGH + CRUST) * rise * 6 / 508;
    int v_step = UNIT * roll * 256 / flat;
    const int out2 = RADIUS * RADIUS * UNIT * UNIT + UNIT * UNIT, rim2 = RIM * RIM * UNIT * UNIT;
    place_toppings(t, spin);
    cuts_t cuts;
    for (int i = 0; i < 3; i++) { /* three cuts, six slices */
        cuts.sn[i] = (int8_t)isin((i * 128 + spin + 32) / 3);
        cuts.cs[i] = (int8_t)isin((i * 128 + spin + 32) / 3 + 64);
    }

    /* 0 cheese, 1 inner wall, 2 top of the crust */
    for (int part = 0; part < 3; part++) {
        int layer = part == 0 ? 0 : part == 1 ? 2 : CRUST;
        int cx = PIZZA_X + layer * roll / 100, cy = middle - layer * rise * 6 / 508;
        for (int i = 0; part == 2 && i < TOPPINGS; i++) {
            for (int up = 1; up <= 2; up++) {
                draw_topping_layer(fb, &t[i], up, PIZZA_X, middle - up * rise * 6 / 508, flat, roll);
            }
        }
        for (int dy = -half; dy <= (part == 1 ? lean : half); dy++) {
            int v_row = dy * UNIT * 127 * 256 / flat;
            for (int dx = -RADIUS; dx <= RADIUS; dx++) {
                int u = dx * UNIT, v = (v_row - dx * v_step) / 256;
                int d2 = u * u + v * v;
                if (d2 >= out2 || (d2 > rim2) == (part == 0)) continue;
                int x = cx + dx, y = cy + dy;
                if (part == 0) {
                    ksm_px(fb, x, y, cheese_ink(&cuts, u, v, d2, x, y));
                } else if (part == 1) {
                    ksm_px(fb, x, y, tone_px(x, y, 5));
                    ksm_px(fb, x, y + 1, tone_px(x, y + 1, 5));
                    ksm_px(fb, x, y + 2, tone_px(x, y + 2, 5));
                } else {
                    ksm_px(fb, x, y, d2 > out2 - 3 * RADIUS * UNIT * UNIT ? tone_px(x, y, 3) : rim_ink(t, u, v, x, y));
                }
            }
        }
        if (part < 2) continue;
        for (int dx = -RADIUS; dx <= RADIUS; dx++) { /* the side hangs from the near edge */
            int dy = half, u = dx * UNIT;
            while (dy > -half) {
                int v = (dy * UNIT * 127 - u * roll) / flat;
                if (u * u + v * v < out2) break;
                dy--;
            }
            for (int k = 1; k <= thick; k++) {
                int x = cx + dx, y = cy + dy + k;
                ksm_px(fb, x, y, k == thick || tone_px(x, y, 4 + k * 6 / thick));
            }
        }
    }
}

static void draw_bricks(uint8_t *fb) {
    ksm_fill_rect(fb, 0, 16, W, H - 16, 1);
    for (int y = 17; y < 66; y++) {
        for (int x = 0; x < W; x++) {
            int dx = x - PIZZA_X, dy = y - 60, d2 = dx * dx + dy * dy;
            if (d2 > 41 * 41) {
                int row = (y - 17) / 5;
                uint8_t mortar = (y - 17) % 5 == 4 || (x + row % 2 * 5) % 10 == 9;
                uint8_t shade = noise(row * 9 + (x + row % 2 * 5) / 10) > 170 && ((x + y) & 1);
                ksm_px(fb, x, y, (mortar || shade) ? JOINT : !JOINT);
            } else if (d2 > 34 * 34) { /* arch of standing bricks */
                int joint = (dx * 40 / (dy ? (dy < 0 ? -dy : dy) + 8 : 8)) % 8;
                ksm_px(fb, x, y, d2 > 39 * 39 || joint == 0 || dy > -2);
            }
        }
    }
}

/* Clouds of smoke swell as they rise, drift aside and thin out */
static void draw_smoke(uint8_t *fb, uint32_t now) {
    static const int8_t LUMPS[3][3] = {{0, 0, 0}, {-1, 1, 1}, {1, 1, 1}}; /* side, down, smaller */
    for (int i = 0; i < 6; i++) {
        int age = (travel(now, 48) + i * 8) % 48;
        int r = 2 + age / 10;
        int x = 20 + i % 3 * 14 + isin(age * 3 + i * 85) * (4 + age / 6) / 127;
        int y = 60 - age * 3 / 4;
        int thin = 1 + age * 14 / 48;
        for (int k = 0; k < 3; k++) {
            int lr = r - LUMPS[k][2], lx = x + LUMPS[k][0] * r, ly = y + LUMPS[k][1] * r / 2;
            for (int dy = -lr; dy <= lr; dy++) {
                for (int dx = -lr; dx <= lr; dx++) {
                    int px = lx + dx, py = ly + dy;
                    int ax = px - PIZZA_X, ay = py - 60;
                    if (dx * dx + dy * dy >= lr * lr + lr) continue;
                    if (ax * ax + ay * ay > 33 * 33) continue; /* stay inside the oven */
                    if (!tone_px(px, py, thin + dy)) ksm_px(fb, px, py, 0);
                }
            }
        }
    }
}

/* Adds one row of smooth noise to sum. Cells are cw by ch pixels, squeezed
 * sideways by zoom / 16. The pattern repeats after `rows` cells, so scrolling
 * rows * ch per loop is seamless. */
static void add_noise(int16_t sum[KSM_WIDTH], int y, int sway, int zoom, int cw, int ch, int rows,
                      int seed, int weight) {
    int row = y / ch, fy = y % ch * 64 / ch;
    int up = row % rows * 37 + seed, down = (row + 1) % rows * 37 + seed;
    uint8_t ease[16]; /* smooth step across one cell */
    fy = fy * fy * (192 - 2 * fy) / 4096;
    for (int i = 0; i < 16; i++) ease[i] = (uint8_t)(i * i * (48 - 2 * i) / 64);
    int step = 256 * zoom / cw; /* 4096 units per cell, centred on the screen */
    int at = 16 * 4096 + (sway - W / 2) * step;
    int cell = -1, left = 0, right = 0;
    for (int x = 0; x < W; x++, at += step) {
        int c = at >> 12;
        if (c != cell) {
            cell = c;
            left = noise(up + c) * (64 - fy) + noise(down + c) * fy;
            right = noise(up + c + 1) * (64 - fy) + noise(down + c + 1) * fy;
        }
        sum[x] = (int16_t)(sum[x] + (left * 64 + (right - left) * ease[at >> 8 & 15]) / 256 * weight / 256);
    }
}

/* Rising heat: noise streams upwards and must be stronger to glow higher up, so
 * flames lick, split and tear loose by themselves. The whole pattern is scaled
 * to `tall`, so a small fire has small flames instead of clipped big ones. */
static void draw_flames(uint8_t *fb, int base, int tall, int span, int zoom, int seed, uint8_t front,
                        uint32_t now) {
    for (int row = 0; row * span / tall < span * 3 / 2; row++) {
        int h = row * span / tall; /* height within a full-size flame */
        int16_t heat[KSM_WIDTH] = {0};
        int y = base - row;
        int sway = isin(h * 5 - travel(now, 256)) * row / 1500; /* bends more towards the top */
        add_noise(heat, h * 5 / 8 + 160 - travel(now, 80), sway, zoom, 10, 20, 4, seed, 11);
        add_noise(heat, h + 200 - travel(now, 100), sway, zoom, 5, 10, 10, seed + 500, 5);
        int cool = 122 - h * 185 / span;
        if (h > span) cool -= (h - span) * 300 / span; /* always burns out in time */
        for (int x = 0; x < W; x++) {
            int off = x - W / 2;
            int hearth = 25 - off * off / 46; /* hottest in the middle */
            int glow = (heat[x] - 124) * 2 + cool + hearth;
            if (front) {
                if (glow > 100) ksm_px(fb, x, y, glow < 124);
            } else if (glow > 58) {
                int tone = glow > 190 ? 6 : glow > 92 ? 0 : 10; /* heart, body, fringe */
                ksm_px(fb, x, y, tone_px(x, y, tone));
            }
        }
    }
}

static void draw_log(uint8_t *fb, int x0, int y0, int x1, int y1) {
    int n = x1 > x0 ? x1 - x0 : x0 - x1, dir = x1 > x0 ? 1 : -1;
    for (int i = 0; i <= n; i++) {
        int x = x0 + dir * i, y = y0 + (y1 - y0) * i / n;
        ksm_vline(fb, x, y - 5, 11, 1);
        if (i % 14 < 9) ksm_px(fb, x, y - 2, 0); /* split along the grain */
        if ((i + 7) % 14 < 5) ksm_px(fb, x, y + 2, 0);
    }
    for (int dy = -5; dy <= 5; dy++) { /* sawn end with a year ring */
        for (int dx = -5; dx <= 5; dx++) {
            int d2 = dx * dx + dy * dy;
            if (d2 < 30) ksm_px(fb, x0 + dx, y0 + dy, d2 >= 20 || (d2 >= 5 && d2 < 10));
        }
    }
}

/* Flames behind the logs, then small ones licking around the wood */
static void draw_fire(uint8_t *fb, int wpm, uint32_t now) {
    int fuel = wpm > 120 ? 120 : wpm;
    int heat = 20 + fuel * 52 / 120;
    int zoom = 30 - fuel / 12; /* a low fire has narrower flames too */
    draw_flames(fb, 154, heat, 60, zoom, 2300, 0, now);
    draw_log(fb, 60, 154, 24, 148);
    draw_log(fb, 7, 154, 48, 151);
    for (int x = 0; x < W; x++) { /* embers under the wood */
        int ember = noise(x / 2) + isin(travel(now, 256) + noise(x / 3)) / 2;
        ksm_vline(fb, x, 158, 2, ember < 130);
    }
    draw_flames(fb, 159, 6 + heat / 7, 18, zoom + 4, 900, 1, now);
    for (int i = 0; i < 8; i++) { /* sparks */
        int age = (travel(now, 24) + i * 7) % 24;
        int x = noise(i + 12) * W / 256 + isin(age * 11 + i * 50) / 30;
        int y = 140 - heat / 2 - age * (3 + i % 3) / 2;
        if (y > 100) ksm_px(fb, x, y, 0);
    }
}

/* Cold wood once the fire is out */
static void draw_cold_logs(uint8_t *fb) {
    draw_log(fb, 60, 154, 24, 148);
    draw_log(fb, 7, 154, 48, 151);
}

void ksm_preset_render_right(uint8_t fb[KSM_FB_BYTES], const ksm_state_t *s) {
    ksm_clear(fb);
    draw_header(fb, s->peripheral_battery, s->peripheral_charging);
    draw_bricks(fb);
    if (s->peripheral_connected) {
        ksm_icon_wireless_ok(fb, 54, 3);
        draw_smoke(fb, s->now_ms);
        draw_fire(fb, s->wpm, s->now_ms);
    } else {
        ksm_icon_wireless_off(fb, 54, 3);
        draw_cold_logs(fb);
    }
    draw_pizza(fb, s->now_ms);
    if (!s->peripheral_connected) {
        if (PIZZA_DARK) {
            ksm_fill_round_rect(fb, 7, 108, 54, 36, 0);
            big_text(fb, 23, 111, "NO", 1);
            big_text(fb, 11, 127, "LINK", 1);
        } else {
            ksm_fill_round_rect(fb, 7, 120, 54, 17, 0);
            ksm_text5x7_centered(fb, 125, "NO LINK", 1);
        }
    }
    if (PIZZA_DARK) swap_rows(fb, 0, 16);
}
