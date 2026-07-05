/**
 * @file games_grid_nso.h
 * @brief Switch-style (NSO) render mode for the favorites grid — internal to the grid view.
 * @ingroup view
 */

#ifndef VIEW_GAMES_GRID_NSO_H__
#define VIEW_GAMES_GRID_NSO_H__

#include "../ui_components.h"
#include "views.h"

/* NSO screen geometry, taken verbatim from n64menu: a 64px sidebar strip on
   the left, cards from there to x=624, 16px top/bottom margin. Shared with
   games_grid.c so layout and navigation use the same bounds. */
#define NSO_SIDEBAR_W       64
#define NSO_REGION_X0       64
#define NSO_REGION_X1       624
#define NSO_REGION_Y0       16
#define NSO_REGION_Y1       464

/**
 * @brief Read-only snapshot of the grid view's state for one Switch-style frame.
 *
 * The grid view owns all layout and caches; this hands the renderer pointers to
 * them so the Switch-style code can live in its own file without widening the
 * grid's statics into globals. Layout arrays are indexed by favorite order (gi),
 * the boxart cache by bookkeeping slot (fav_indices[gi]).
 */
typedef struct {
    menu_t *menu;
    int count;                    /**< number of favorites in the grid */
    int sel;                      /**< selected favorite (gi) */
    int scroll_row;               /**< first visible flow row */
    int total_rows;
    const int *row_of;            /**< flow row of each favorite */
    const int *xof;               /**< tile x position */
    const int *wof;               /**< tile width */
    const int *hof;               /**< tile height */
    const int *row_h;             /**< height of each flow row */
    const int *row_first;         /**< first favorite of each row */
    const int *fav_indices;       /**< gi -> bookkeeping slot */
    component_boxart_t *const *boxart;   /**< boxart cache, indexed by bookkeeping slot */
    float sel_anim;               /**< selection-grow progress 0..1 */
    bool dim;                     /**< a popup/panel is open: dim the grid behind it */
    float launch_t;               /**< zoom-to-black launch progress 0..1, or <0 = inactive */
    float sidebar_t;              /**< sidebar expansion 0..1 (pre-easing) */
    bool sidebar_opening;         /**< pick the open (overshoot) vs close curve */
    int sidebar_sel;              /**< selected sidebar entry */
    void (*name_of)(int gi, char *out, int out_size);   /**< display name of a favorite */
} grid_nso_ctx_t;

/**
 * @brief Draw the Switch-style grid scene (backdrop, header, cards, dim and
 * launch overlays). The caller owns the rdpq attach/detach cycle and draws any
 * popups and the actions bar after this.
 */
void grid_nso_draw_scene (grid_nso_ctx_t *g);

/**
 * @brief Synchronously load the optional custom intro image
 * (sd:/menu/n64ever/intro.png, up to 640x480). Called from menu_init while the
 * screen is black, BEFORE the grid starts decoding covers — the PNG decoder is
 * single-slot, so the intro must never race the box-art pipeline for it.
 */
void grid_nso_intro_preload (const char *storage_prefix);

/**
 * @brief Draw one Switch-style ROM-load frame: black screen with the 12-dot
 * spinner bottom-right (n64menu's spinner, fade-in after 10 frames). Called
 * from the load view's progress callback; owns nothing — caller attaches.
 */
void grid_nso_spinner_frame (void);

/** @brief True while the boot opening sequence (fade/logo/slide) is playing. */
bool grid_nso_intro_active (void);

/** @brief True during the intro's ANIMATED phases (fade/swipe) — defer SD cover
 *  decodes then so the animation doesn't stutter; load during the static hold. */
bool grid_nso_intro_anim_busy (void);

/** @brief Number of sidebar entries (labels live in the renderer). */
#define GRID_NSO_SIDEBAR_COUNT 4

/** @brief Skip the rest of the opening sequence (any button). */
void grid_nso_intro_skip (void);

#endif
