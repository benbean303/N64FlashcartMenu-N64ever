#include <math.h>
#include <stdio.h>
#include <string.h>

#include <libdragon.h>

#include "../fonts.h"
#include "../png_decoder.h"
#include "../sound.h"
#include "../ui_components/constants.h"
#include "../ui_components/easing.h"
#include "games_grid_nso.h"

/* Opening sequence, n64menu's exact timing: 60-frame fade-in over the logo,
   120-frame logo hold (sound cue 10 frames before the end), 20-frame slide-out
   revealing the shelf. Plays once per power-on, any button skips. */
#define NSO_INTRO_FADE      30   /* the real app's fade is snappy (~0.5s) */
#define NSO_INTRO_HOLD      120
#define NSO_INTRO_OUT       20
#define NSO_INTRO_END       (NSO_INTRO_FADE + NSO_INTRO_HOLD + NSO_INTRO_OUT)

/* Grid area — n64menu's exact region (see games_grid_nso.h) */
#define NSO_X0              NSO_REGION_X0
#define NSO_Y0              NSO_REGION_Y0
#define NSO_X1              NSO_REGION_X1
#define NSO_Y1              NSO_REGION_Y1
#define NSO_TILE_TOP        NSO_Y0

/* Selection: card enlarges, lifts on a shadow, and gets a pulsing white rim.
   10% per side = the NSO app's 1.2x select scale, whatever the card size. */
#define NSO_SEL_GROW        0.1f
#define NSO_OUTLINE_W       2
#define NSO_GAP             0   /* NSO cards touch — rows pack edge to edge */
/* n64menu's cosine pulse rate: full cycle ~42 frames at 60fps */
#define NSO_PULSE_STEP      0.15f
/* Asymptotic scroll: fraction of the remaining distance covered per frame */
#define NSO_SCROLL_EASE     0.4f
/* Popup-open grid dim (matches n64menu's 0.5 title_brightness) */
#define NSO_DIM_ALPHA       120

/* NSO palette: dark charcoal backdrop, near-black card wells, and n64menu's
   red sidebar strip (decorative here — it doesn't open a menu) */
#define NSO_COL_BG          RGBA32(0x2D, 0x2D, 0x2D, 0xFF)
#define NSO_COL_CARD        RGBA32(0x1A, 0x1A, 0x1A, 0xFF)
#define NSO_COL_SIDEBAR     RGBA32(0xFF, 0x00, 0x00, 0xFF)
#define NSO_COL_INTRO       RGBA32(0xE6, 0x00, 0x12, 0xFF)   /* Nintendo red splash */

/* ---- per-frame animation state (reset when the favorites set changes) ---- */
static float pulse_counter = 0.0f;
static float scroll_off    = 0.0f;   /* current eased view offset (px) */
static bool  scroll_valid  = false;  /* false -> snap to target on next frame */
static int   last_count    = -1;
static float dim_level     = 0.0f;   /* eased popup dim 0..1 */

/* Selected card rect as last drawn — the launch zoom animates out from it */
static float sel_rect[4]   = { 288.0f, 216.0f, 352.0f, 264.0f };

/* ---- opening sequence state (persists per power-on) ---- */
static int        intro_timer = 0;     /* frames elapsed; >= NSO_INTRO_END = done */
static bool       intro_sound_played = false;
static sprite_t  *intro_logo = NULL;
static surface_t *intro_image = NULL;  /* custom sd intro.png (fullscreen), or NULL */
static bool       intro_image_done = false;

static void intro_png_cb (png_err_t err, surface_t *img, void *data) {
    (void)data;
    intro_image = (err == PNG_OK) ? img : NULL;
    intro_image_done = true;
}

void grid_nso_intro_preload (const char *storage_prefix) {
    char png_path[280];
    snprintf(png_path, sizeof(png_path), "%smenu/n64ever/intro.png", storage_prefix);
    intro_image_done = false;
    if (png_decoder_start(png_path, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                          intro_png_cb, NULL) != PNG_OK) {
        return;   /* no file / decoder unavailable -> red + logo fallback */
    }
    while (!intro_image_done) {
        png_decoder_poll();
    }
}

static void nso_shade_rect(float x0, float y0, float x1, float y1, uint8_t alpha);

bool grid_nso_intro_active (void) {
    return intro_timer < NSO_INTRO_END;
}

void grid_nso_intro_skip (void) {
    intro_timer = NSO_INTRO_END;
}

bool grid_nso_intro_anim_busy (void) {
    /* Fade and swipe are animated — SD cover decodes stutter them. The static
       logo hold is where cover loading is welcome. */
    if (intro_timer >= NSO_INTRO_END) return false;
    return (intro_timer < NSO_INTRO_FADE) ||
           (intro_timer > NSO_INTRO_FADE + NSO_INTRO_HOLD);
}

static void intro_logo_draw (int off) {
    ui_components_box_draw(off, 0, off + DISPLAY_WIDTH, DISPLAY_HEIGHT, NSO_COL_INTRO);
    if (intro_image) {
        /* Custom fullscreen splash from SD, centered (red shows behind if smaller) */
        rdpq_mode_push();
            rdpq_set_mode_standard();
            rdpq_tex_blit(intro_image,
                          off + (DISPLAY_WIDTH - intro_image->width) / 2,
                          (DISPLAY_HEIGHT - intro_image->height) / 2, NULL);
        rdpq_mode_pop();
        return;
    }
    if (intro_logo) {
        rdpq_mode_push();
            rdpq_set_mode_standard();
            rdpq_mode_alphacompare(1);
            rdpq_sprite_blit(intro_logo,
                             off + (DISPLAY_WIDTH - intro_logo->width) / 2,
                             (DISPLAY_HEIGHT - intro_logo->height) / 2, NULL);
        rdpq_mode_pop();
    }
}

/* Advance the opening; during fade/hold draws the logo screen and returns true
   (the caller skips the shelf). During slide-out returns false — the shelf
   draws normally and intro_frame_end() overlays the departing panel. */
static bool intro_frame_begin (void) {
    if (intro_timer >= NSO_INTRO_END) {
        if (intro_logo)  { sprite_free(intro_logo); intro_logo = NULL; }
        if (intro_image) { surface_free(intro_image); free(intro_image); intro_image = NULL; }
        return false;
    }
    if (!intro_logo && !intro_image) intro_logo = sprite_load("rom:/credits_logo.sprite");

    intro_timer++;
    if (!intro_sound_played) {
        /* Jingle fires WITH the fade-in, not at the end of the hold */
        intro_sound_played = true;
        sound_play_effect(SFX_INTRO);
    }

    if (intro_timer > NSO_INTRO_FADE + NSO_INTRO_HOLD) {
        return false;   /* slide-out: shelf visible behind the departing panel */
    }

    intro_logo_draw(0);
    if (intro_timer < NSO_INTRO_FADE) {
        float fade = 1.0f - (float)intro_timer / NSO_INTRO_FADE;
        nso_shade_rect(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, (uint8_t)(255.0f * fade));
    }
    return true;
}

/* Slide-out overlay: the logo panel departs to the LEFT over the shelf
   (the NSO app swipes left; n64menu went right). */
static void intro_frame_end (void) {
    if (intro_timer >= NSO_INTRO_END || intro_timer <= NSO_INTRO_FADE + NSO_INTRO_HOLD) return;
    float t = (float)(intro_timer - NSO_INTRO_FADE - NSO_INTRO_HOLD) / NSO_INTRO_OUT;
    float e = EASE_NSO_OPEN(t);   /* NSO-eased swipe, not linear (overshoot lands off-screen) */
    if (e < 0.0f) e = 0.0f;
    intro_logo_draw(-(int)(e * DISPLAY_WIDTH));
}

/* Translucent black rectangle (box_draw is fill-mode only, which ignores alpha) */
static void nso_shade_rect(float x0, float y0, float x1, float y1, uint8_t alpha) {
    rdpq_mode_push();
        rdpq_set_mode_standard();
        rdpq_mode_combiner(RDPQ_COMBINER_FLAT);
        rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
        rdpq_set_prim_color(RGBA32(0, 0, 0, alpha));
        rdpq_triangle(&TRIFMT_FILL,
            (float[]){ x0, y0 }, (float[]){ x1, y0 }, (float[]){ x1, y1 });
        rdpq_triangle(&TRIFMT_FILL,
            (float[]){ x0, y0 }, (float[]){ x1, y1 }, (float[]){ x0, y1 });
    rdpq_mode_pop();
}

static void nso_outline(int x0, int y0, int x1, int y1, uint8_t bright) {
    color_t c = RGBA32(bright, bright, bright, 0xFF);
    ui_components_box_draw(x0, y0, x1, y0 + NSO_OUTLINE_W, c);
    ui_components_box_draw(x0, y1 - NSO_OUTLINE_W, x1, y1, c);
    ui_components_box_draw(x0, y0, x0 + NSO_OUTLINE_W, y1, c);
    ui_components_box_draw(x1 - NSO_OUTLINE_W, y0, x1, y1, c);
}

static void nso_card(const grid_nso_ctx_t *g, int gi, int cx, int cy, int cw, int ch, float anim) {
    component_boxart_t *b = g->boxart[g->fav_indices[gi]];

    int ew = (int)(cw * NSO_SEL_GROW * anim);
    int eh = (int)(ch * NSO_SEL_GROW * anim);
    int x0 = cx - ew;
    int y0 = cy - eh;
    int x1 = cx + cw + ew;
    int y1 = cy + ch + eh;

    /* Anchor the zoom at the region edges (n64menu clamps to the viewport):
       a corner card grows out of its corner, an edge card out of its edge,
       everything else from its center. */
    if (anim > 0.01f) {
        if (x0 < NSO_X0) { x1 += NSO_X0 - x0; x0 = NSO_X0; }
        if (x1 > NSO_X1) { x0 -= x1 - NSO_X1; x1 = NSO_X1; }
        if (y0 < NSO_Y0) { y1 += NSO_Y0 - y0; y0 = NSO_Y0; }
        if (y1 > NSO_Y1) { y0 -= y1 - NSO_Y1; y1 = NSO_Y1; }
    }

    if (anim > 0.01f) {
        /* Soft two-layer drop shadow: the selected card lifts off the shelf */
        nso_shade_rect(x0 - 2, y0 + 3, x1 + 6, y1 + 7, (uint8_t)(50.0f * anim));
        nso_shade_rect(x0,     y0 + 2, x1 + 4, y1 + 5, (uint8_t)(80.0f * anim));
        sel_rect[0] = x0; sel_rect[1] = y0; sel_rect[2] = x1; sel_rect[3] = y1;
    }

    ui_components_box_draw(x0, y0, x1, y1, NSO_COL_CARD);

    int inner_w = x1 - x0;
    int inner_h = y1 - y0;

    if (b && !b->loading && b->image) {
        /* Aspect-fit into the wide card: covers letterbox/pillarbox onto the
           card well rather than stretching. */
        float sx = (float)inner_w / b->image->width;
        float sy = (float)inner_h / b->image->height;
        float scale = (sx < sy) ? sx : sy;
        int draw_w = (int)(b->image->width  * scale);
        int draw_h = (int)(b->image->height * scale);
        int off_x  = (inner_w - draw_w) / 2;
        int off_y  = (inner_h - draw_h) / 2;

        rdpq_mode_push();
            rdpq_set_mode_standard();
            rdpq_mode_filter(FILTER_BILINEAR);
            rdpq_mode_alphacompare(ui_components_boxart_alpha_threshold(b));
            rdpq_tex_blit(b->image, x0 + off_x, y0 + off_y,
                          &(rdpq_blitparms_t){ .scale_x = scale, .scale_y = scale });
        rdpq_mode_pop();
    } else {
        char name[64];
        g->name_of(gi, name, sizeof(name));
        int tlen = strlen(name);
        if (tlen > 0) {
            rdpq_text_printn(
                &(rdpq_textparms_t){
                    .width  = inner_w,
                    .height = inner_h,
                    .align  = ALIGN_CENTER,
                    .valign = VALIGN_CENTER,
                    .wrap   = WRAP_WORD,
                },
                FNT_DEFAULT, x0, y0, name, tlen);
        }
    }

    if (anim > 0.01f) {
        /* n64menu's selection pulse: 0.5 - 0.5*cos(t), never fully dark */
        float pulse = 0.5f - 0.5f * cosf(pulse_counter);
        float level = anim * (0.45f + 0.55f * pulse);
        nso_outline(x0 - 1, y0 - 1, x1 + 1, y1 + 1, (uint8_t)(255.0f * level));
    }
}

/* ---- sidebar rail: icons clustered at the bottom, avatar at the top ---- */
#define SB_ICON_X       20
#define SB_ICON_Y0      304   /* 4 rows of 40px ending 24px above the screen bottom */
#define SB_ICON_STEP    40

static sprite_t *sb_player = NULL;
static sprite_t *sb_icons[GRID_NSO_SIDEBAR_COUNT] = { NULL };
static const char *sb_labels[GRID_NSO_SIDEBAR_COUNT] = {
    "File Browser", "History", "Settings", "Menu Information",
};

static void sb_assets_load (void) {
    if (sb_player) return;
    sb_player   = sprite_load("rom:/nso_ic_player.sprite");
    sb_icons[0] = sprite_load("rom:/nso_ic_browser.sprite");
    sb_icons[1] = sprite_load("rom:/nso_ic_history.sprite");
    sb_icons[2] = sprite_load("rom:/nso_ic_settings.sprite");
    sb_icons[3] = sprite_load("rom:/nso_ic_info.sprite");
}

/* Rail contents at any expansion width: decorative avatar top, icon column
   bottom; the expanded panel adds a selection plate and text labels. */
static void nso_sidebar_draw (float panel_w, bool expanded, int sel) {
    sb_assets_load();

    if (expanded && sel >= 0) {
        int py = SB_ICON_Y0 + sel * SB_ICON_STEP;
        ui_components_box_draw(6, py - 8, (int)panel_w - 12, py + 32,
                               RGBA32(0xB0, 0x00, 0x0E, 0xFF));
    }

    rdpq_mode_push();
        rdpq_set_mode_standard();
        rdpq_mode_alphacompare(1);
        if (sb_player) rdpq_sprite_blit(sb_player, 12, 16, NULL);
        for (int i = 0; i < GRID_NSO_SIDEBAR_COUNT; i++) {
            if (sb_icons[i]) {
                rdpq_sprite_blit(sb_icons[i], SB_ICON_X, SB_ICON_Y0 + i * SB_ICON_STEP, NULL);
            }
        }
    rdpq_mode_pop();

    if (expanded) {
        for (int i = 0; i < GRID_NSO_SIDEBAR_COUNT; i++) {
            int iy = SB_ICON_Y0 + i * SB_ICON_STEP;
            rdpq_text_printn(
                &(rdpq_textparms_t){ .width = (int)panel_w - NSO_SIDEBAR_W - 12,
                                     .height = 24, .align = ALIGN_LEFT, .valign = VALIGN_CENTER },
                FNT_DEFAULT, NSO_SIDEBAR_W, iy, sb_labels[i], strlen(sb_labels[i]));
        }
    }
}

/* ---- ROM-load spinner: n64menu's 12-dot circle, bottom-right on black ---- */
static sprite_t *spin_dot = NULL;
static float     spin_counter = 0.0f;
static int       spin_fade_counter = 0;

void grid_nso_spinner_frame (void) {
    ui_components_box_draw(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, RGBA32(0, 0, 0, 0xFF));

    if (!spin_dot) spin_dot = sprite_load("rom:/nso_dot.sprite");
    if (!spin_dot) return;

    /* n64menu: spinner appears after 10 frames, fades in over the next 30 */
    spin_fade_counter++;
    if (spin_fade_counter < 10) return;
    float alpha = (spin_fade_counter - 10) / 30.0f;
    if (alpha > 1.0f) alpha = 1.0f;

    float cx = DISPLAY_WIDTH - 55.0f, cy = DISPLAY_HEIGHT - 48.0f, radius = 20.0f;
    float dot_size = (11.0f * 0.5f) * 0.4f;

    rdpq_mode_push();
        rdpq_set_mode_standard();
        rdpq_set_prim_color(RGBA32(255, 255, 255, (uint8_t)(alpha * 255.0f)));
        rdpq_mode_combiner(RDPQ_COMBINER1((0,0,0,PRIM), (TEX0,0,PRIM,0)));
        rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
        for (int a = 11; a >= 0; a--) {
            /* trailing dots shrink: the "chase" highlight cycles the ring */
            float sz = (12.0f - fmodf(spin_counter + a, 12.0f)) - 9.0f;
            if (sz < 0.0f) sz = 0.0f;
            float scaled = 0.4f + (sz / 3.0f) * 0.6f;
            float ang = (a / 12.0f) * 2.0f * 3.14159265f;
            rdpq_sprite_blit(spin_dot,
                             cx + sinf(ang) * radius - dot_size * scaled,
                             cy + cosf(ang) * radius - dot_size * scaled,
                             &(rdpq_blitparms_t){ .scale_x = scaled, .scale_y = scaled });
        }
    rdpq_mode_pop();
    spin_counter += 0.25f;
}

/* Absolute Y (px from the top of the flow) of a row's first pixel. */
static int nso_row_abs_y(const grid_nso_ctx_t *g, int row) {
    int y = 0;
    for (int r = 0; r < row; r++) y += g->row_h[r] + NSO_GAP;
    return y;
}

void grid_nso_draw_scene (grid_nso_ctx_t *g) {
    if (intro_frame_begin()) return;   /* opening fade/hold: logo screen only */

    if (g->count != last_count) {      /* grid rebuilt -> don't glide from stale offsets */
        last_count   = g->count;
        scroll_valid = false;
    }
    pulse_counter += NSO_PULSE_STEP;
    if (pulse_counter > 2.0f * 3.14159265f) pulse_counter -= 2.0f * 3.14159265f;

    ui_components_box_draw(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, NSO_COL_BG);

    /* n64menu's red sidebar strip, with the NSO rail: avatar top (decorative),
       system icons clustered at the bottom */
    ui_components_box_draw(0, 0, NSO_SIDEBAR_W, DISPLAY_HEIGHT, NSO_COL_SIDEBAR);
    nso_sidebar_draw(NSO_SIDEBAR_W, false, -1);

    /* ---- Smooth scrolling ----
       n64menu centers the SELECTED card's midpoint in the region (clamped to
       the flow's ends); we glide toward that with its 40%-per-frame ease,
       drawing any row that intersects the tile area on the way. */
    int view_h  = NSO_Y1 - NSO_TILE_TOP;
    int total_h = nso_row_abs_y(g, g->total_rows);
    int selr    = (g->sel >= 0 && g->sel < g->count) ? g->row_of[g->sel] : 0;
    float target_off = (float)(nso_row_abs_y(g, selr) + g->row_h[selr] / 2 - view_h / 2);
    float max_off = (float)(total_h - view_h);
    if (max_off < 0.0f) max_off = 0.0f;
    if (target_off < 0.0f) target_off = 0.0f;
    if (target_off > max_off) target_off = max_off;
    target_off -= (float)NSO_TILE_TOP;   /* rows draw at NSO_TILE_TOP + absY - off */
    if (!scroll_valid) {
        scroll_off   = target_off;
        scroll_valid = true;
    } else {
        float diff = target_off - scroll_off;
        if (fabsf(diff) > 0.5f) scroll_off += diff * NSO_SCROLL_EASE;
        else                    scroll_off = target_off;
    }

    /* Pass 1: every non-selected card that intersects the tile area */
    rdpq_set_scissor(NSO_X0, NSO_TILE_TOP, NSO_X1, NSO_Y1);
    int abs_y = 0;
    int sel_y = 0;
    bool sel_on_screen = false;
    for (int r = 0; r < g->total_rows; r++) {
        int ry = abs_y - (int)scroll_off;
        abs_y += g->row_h[r] + NSO_GAP;
        if (ry + g->row_h[r] < NSO_TILE_TOP) continue;
        if (ry > NSO_Y1) break;
        for (int gi = g->row_first[r]; gi < g->count && g->row_of[gi] == r; gi++) {
            int cy = ry + (g->row_h[r] - g->hof[gi]) / 2;
            if (gi == g->sel) {
                sel_y = cy;
                sel_on_screen = true;
                continue;
            }
            nso_card(g, gi, g->xof[gi], cy, g->wof[gi], g->hof[gi], 0.0f);
        }
    }

    /* Pass 2: selected card on top (shadow + enlarge + pulsing outline) */
    if (sel_on_screen) {
        nso_card(g, g->sel, g->xof[g->sel], sel_y,
                 g->wof[g->sel], g->hof[g->sel], g->sel_anim);
    }
    rdpq_set_scissor(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT);

    /* Popup/panel open: dim the shelf behind it, NSO-style. Eased like the
       viewport scroll so popups fade the shelf down instead of snapping.
       Drawn before the sidebar so the panel stays bright over the dim shelf. */
    float dim_target = g->dim ? 1.0f : 0.0f;
    float dim_diff = dim_target - dim_level;
    if (fabsf(dim_diff) > 0.02f) dim_level += dim_diff * NSO_SCROLL_EASE;
    else                         dim_level = dim_target;
    if (dim_level > 0.02f) {
        nso_shade_rect(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                       (uint8_t)(NSO_DIM_ALPHA * dim_level));
    }

    /* Sidebar: n64menu's expanding panel, 64 -> 320px with the overshoot
       bezier on open, mirrored curve on close. Entries fade in with width. */
    if (g->sidebar_t > 0.001f) {
        float e = g->sidebar_opening ? EASE_NSO_OPEN(g->sidebar_t)
                                     : (1.0f - EASE_NSO_CLOSE(1.0f - g->sidebar_t));
        if (e < 0.0f) e = 0.0f;
        float w = NSO_SIDEBAR_W + e * 256.0f;
        ui_components_box_draw(0, 0, (int)w, DISPLAY_HEIGHT, NSO_COL_SIDEBAR);
        nso_sidebar_draw(w, g->sidebar_t > 0.5f, g->sidebar_sel);
    }

    /* Launch: black quad zooms out from the selected card to fullscreen while
       fading in — n64menu's gametitle_fade, eased with the NSO open curve. */
    if (g->launch_t >= 0.0f) {
        float t = g->launch_t > 1.0f ? 1.0f : g->launch_t;
        float e = EASE_NSO_OPEN(t);
        if (e > 1.0f) e = 1.0f;
        float x0 = easing_lerp(e, sel_rect[0], 0.0f);
        float y0 = easing_lerp(e, sel_rect[1], 0.0f);
        float x1 = easing_lerp(e, sel_rect[2], (float)DISPLAY_WIDTH);
        float y1 = easing_lerp(e, sel_rect[3], (float)DISPLAY_HEIGHT);
        /* Alpha rides the SAME eased value as the size, so the box turns fully
           black exactly as it reaches fullscreen (linear alpha lagged behind
           the overshoot curve and left a translucent full-screen box). */
        nso_shade_rect(x0, y0, x1, y1, (uint8_t)(255.0f * e));
    }

    /* Opening slide-out: the logo panel departs over the finished shelf */
    intro_frame_end();
}
