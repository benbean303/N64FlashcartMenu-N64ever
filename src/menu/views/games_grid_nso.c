#include <math.h>
#include <string.h>

#include <libdragon.h>

#include "../fonts.h"
#include "../ui_components/constants.h"
#include "../ui_components/easing.h"
#include "games_grid_nso.h"

/* Grid area — same bounds as the classic renderer */
#define NSO_X0              (VISIBLE_AREA_X0)
#define NSO_Y0              (VISIBLE_AREA_Y0)
#define NSO_X1              (VISIBLE_AREA_X1)
#define NSO_Y1              LAYOUT_ACTIONS_SEPARATOR_Y

/* Top strip: selected game title, NSO-style */
#define NSO_TITLE_H         24
#define NSO_TILE_TOP        (NSO_Y0 + NSO_TITLE_H)

/* Selection: card enlarges, lifts on a shadow, and gets a pulsing white rim */
#define NSO_SEL_ENLARGE     8
#define NSO_OUTLINE_W       2
#define NSO_GAP             6
/* n64menu's cosine pulse rate: full cycle ~42 frames at 60fps */
#define NSO_PULSE_STEP      0.15f
/* Asymptotic scroll: fraction of the remaining distance covered per frame */
#define NSO_SCROLL_EASE     0.4f
/* Popup-open grid dim (matches n64menu's 0.5 title_brightness) */
#define NSO_DIM_ALPHA       120

/* NSO palette: dark charcoal backdrop, near-black card wells */
#define NSO_COL_BG          RGBA32(0x2D, 0x2D, 0x2D, 0xFF)
#define NSO_COL_CARD        RGBA32(0x1A, 0x1A, 0x1A, 0xFF)

/* ---- per-frame animation state (reset when the favorites set changes) ---- */
static float pulse_counter = 0.0f;
static float scroll_off    = 0.0f;   /* current eased view offset (px) */
static bool  scroll_valid  = false;  /* false -> snap to target on next frame */
static int   last_count    = -1;
static float dim_level     = 0.0f;   /* eased popup dim 0..1 */

/* Selected card rect as last drawn — the launch zoom animates out from it */
static float sel_rect[4]   = { 288.0f, 216.0f, 352.0f, 264.0f };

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

    int enlarge = (int)(NSO_SEL_ENLARGE * anim);
    int x0 = cx - enlarge;
    int y0 = cy - enlarge;
    int x1 = cx + cw + enlarge;
    int y1 = cy + ch + enlarge;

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

/* Absolute Y (px from the top of the flow) of a row's first pixel. */
static int nso_row_abs_y(const grid_nso_ctx_t *g, int row) {
    int y = 0;
    for (int r = 0; r < row; r++) y += g->row_h[r] + NSO_GAP;
    return y;
}

/* Last flow row fully visible in the NSO tile area. */
static int nso_visible_last_row(const grid_nso_ctx_t *g) {
    int bottom = NSO_Y1 - NSO_GAP;
    int y = NSO_TILE_TOP, r = g->scroll_row;
    if (r >= g->total_rows) return g->total_rows - 1;
    while (r < g->total_rows) {
        if (y + g->row_h[r] > bottom) break;
        y += g->row_h[r] + NSO_GAP;
        r++;
    }
    if (r == g->scroll_row) return g->scroll_row;
    return r - 1;
}

void grid_nso_draw_scene (grid_nso_ctx_t *g) {
    if (g->count != last_count) {      /* grid rebuilt -> don't glide from stale offsets */
        last_count   = g->count;
        scroll_valid = false;
    }
    pulse_counter += NSO_PULSE_STEP;
    if (pulse_counter > 2.0f * 3.14159265f) pulse_counter -= 2.0f * 3.14159265f;

    ui_components_box_draw(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT, NSO_COL_BG);

    /* Selected game title, top-left like the NSO header */
    if (g->sel >= 0 && g->sel < g->count) {
        char name[64];
        g->name_of(g->sel, name, sizeof(name));
        int tlen = strlen(name);
        if (tlen > 0) {
            rdpq_text_printn(
                &(rdpq_textparms_t){
                    .width  = NSO_X1 - NSO_X0,
                    .height = NSO_TITLE_H,
                    .align  = ALIGN_LEFT,
                    .valign = VALIGN_CENTER,
                },
                FNT_DEFAULT, NSO_X0, NSO_Y0, name, tlen);
        }
    }

    /* ---- Smooth scrolling ----
       The grid view still snaps scroll_row (shared with classic navigation);
       here we turn that into a target offset and glide toward it, drawing any
       row that intersects the tile area on the way. */
    int lastr = nso_visible_last_row(g);

    int mid = (NSO_TILE_TOP + NSO_Y1) / 2;
    int visible_h = 0;
    for (int r = g->scroll_row; r <= lastr; r++) visible_h += g->row_h[r] + NSO_GAP;
    if (visible_h > 0) visible_h -= NSO_GAP;
    int yy_start = mid - visible_h / 2;
    if (yy_start < NSO_TILE_TOP) yy_start = NSO_TILE_TOP;

    float target_off = (float)(nso_row_abs_y(g, g->scroll_row) - yy_start);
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
       viewport scroll so popups fade the shelf down instead of snapping. */
    float dim_target = g->dim ? 1.0f : 0.0f;
    float dim_diff = dim_target - dim_level;
    if (fabsf(dim_diff) > 0.02f) dim_level += dim_diff * NSO_SCROLL_EASE;
    else                         dim_level = dim_target;
    if (dim_level > 0.02f) {
        nso_shade_rect(0, 0, DISPLAY_WIDTH, DISPLAY_HEIGHT,
                       (uint8_t)(NSO_DIM_ALPHA * dim_level));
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
        nso_shade_rect(x0, y0, x1, y1, (uint8_t)(255.0f * t));
    }
}
