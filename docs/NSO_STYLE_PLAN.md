# NSO-Style Favorites Grid — Integration Plan

> **Status (2026-07-04):** Phases 1–4 implemented and verified on an Analogue 3D
> (commits `ff13c1a`, `df2de4b`). Deviations from the plan below: cards are
> 180×126 at 3-per-row (the planned 4-per-row collided visually with classic
> Large tiles); the sidebar became a dim-the-shelf treatment under the existing
> centered popups (the context-menu component is hard-centered); A launches
> directly in Switch mode with Inspect moved to the R menu; grid SFX use the
> existing SD-override mechanism (`sd:/menu/n64ever/audio/`) — no new slots
> needed. Phase 5 (below) in progress.

Goal: add an alternate "Switch style" render mode to the favorites grid, porting the
presentation layer of [ArthCarvalho/n64menu](https://github.com/ArthCarvalho/n64menu)
(reference clone: `~/n64menu-reference/src/main.c`) into `src/menu/views/games_grid.c`.
Data model, art caching, input, and boot path stay N64ever's; only layout, animation,
and feel change.

## Why this is tractable

- Both codebases are libdragon/rdpq at 640×480 and both animate with fixed-60Hz frame
  counters — no timing-model conversion needed.
- games_grid.c already separates layout (`compute_flow`, ~line 489), tile rendering
  (`draw_tile`, ~line 1147), per-frame updates (`process`) and drawing (`draw`, ~line 3317).
  The new mode is a second layout function + a second draw path behind a dispatch.
- The boxart cache (`boxart_cache[fav_i]`, async PNG decode, contiguous-block probe) is
  layout-agnostic and reused untouched.

## What gets ported from n64menu (main.c line refs)

| Piece | Source | Notes |
|---|---|---|
| `bezier_interp` (cubic bezier + 5 Newton iterations) | lines 21–40 | drop-in; becomes shared helper |
| Card select grow: `scaleGrow += 0.1/frame`, target scale `(h+16)/h` ≈ 1.089, center-anchored | lines 284–324 | replaces N64ever's `sel_enter_t` glow-grow in NSO mode |
| Outline pulse: `0.5 − 0.5·cos(counter)`, `counter += 0.15/frame` | lines 284–299 | white 1px outline, replaces rainbow glow |
| Viewport scroll: center selected row, `y += (target − y) · 0.4/frame` | lines 707–724 | replaces row-snap scrolling |
| Sidebar: width 64→320px over 10 frames, open ease `bezier(0.44,0.88,0.57,1.26)` (overshoot), close mirrored with 1.15; grid dims to 50% brightness | lines 355–423 | maps onto the existing context-menu trigger |
| Shadow under selected card (64×64 gradient texture, 2 textured tris, multiply blend) | lines 159–186 | need an original shadow PNG asset |
| Loading spinner (12 dots, `counter += 0.25/frame`, fade-in after 10 frames over 30) | lines 46–87 | drawn from ROM-load progress callback |
| Zoom-to-black launch transition (64×64 quad at card center lerps to fullscreen over 15 frames) | lines 727–761 | hook before `load_rom` handoff |
| Row layout: fixed card aspect 256×179, rows of 4, row scales to fit width when >2 items | lines 451–527 | adapted: center rows (n64menu left-aligns), clamp min scale |

Explicitly NOT ported: 40-title cap, load-all-at-boot, title.csv, NSO assets.

## What stays N64ever's

- Favorites data (`bookkeeping.c`, 2048 slots), grid entry cache, ROM header/DB metadata.
- Async boxart pipeline (`png_decoder`, one decode/frame, eviction, `ART_FIT_PROBE`).
- Input handling in `process()` (already has repeat/held logic), context menus, load path.
- Settings/persistence, sound framework (`sound.c` — new SFX slot in existing enum).

## Phases

### Phase 1 — Plumbing (small, buildable, no visual change)
1. `settings.h/c`: add `grid_render_mode` (`GRID_RENDER_CLASSIC=0`, `GRID_RENDER_SWITCH=1`),
   INI key `grid_render_mode`, default classic.
2. `settings_editor.c`: toggle entry ("Grid style: Classic / Switch").
3. `games_grid.c`: dispatch in `draw()` and layout invalidation on mode change.
4. New file `src/menu/ui_components/easing.c/h`: `bezier_interp`, `lerp`,
   named curves (`EASE_NSO_OPEN`, `EASE_NSO_CLOSE`).

### Phase 2 — NSO layout + static render
5. `compute_flow_switch()`: uniform wide cards (fit 3–4 per row from LAND cell art),
   row-fit scaling, centered rows, smooth `viewport_y` float scroll instead of
   `scroll_row` snapping. Reuses `row_of/xof/wof/hof` arrays.
6. NSO tile draw: boxart aspect-fit into wide card (letterbox with dark fill — N64ever
   art is box covers, not NSO's wide screenshots), 1px white outline, no rounded corners
   (RDP cost not worth it), title text below selected card only.

### Phase 3 — Motion
7. Selection grow + cosine outline pulse + shadow (needs `assets/images/shadow.png`,
   original, radial gradient → auto-converted to sprite by existing Makefile rule).
8. Smooth centered scrolling (0.4 asymptotic).
9. Two-pass draw (selected card last, on top) — N64ever already does this.

### Phase 4 — Chrome
10. Sidebar-style context panel: reskin existing grid context menu as the sliding
    left panel with overshoot bezier + grid dimming (`title_brightness` equivalent:
    modulate `rdpq_set_prim_color` on tiles).
11. Launch transition: zoom-to-black quad, then hand off to existing `load_rom` flow;
    12-dot spinner in the load progress callback.
12. Sounds: add `SFX_NSO_*` slots loaded like grid SFX — **original placeholder WAVs**
    baked in ROM, with SD-card override path (`sd:/menu/n64ever/audio/`) so users can
    drop in their own (e.g. NSO-extracted) files. Never ship Nintendo assets.

### Phase 5 — Polish & verify
13. Frame-budget check: NSO mode draws fewer, larger tiles than classic (≤12 visible)
    — verify no RDP overrun with scaled blits + shadow tris (test in ares + real SC64).
14. Memory check: larger cards want higher-res art; existing cache probes handle
    fallback, but confirm eviction behaves when 4-per-row scaled up.
15. Opening logo sequence: optional, off by default (N64ever has its own splash).

## Risks / constraints

- **RDP texture limits**: `rdpq_tex_blit`/`rdpq_sprite_blit` at >1.0 scale on large
  boxart may hit TMEM tiling limits — n64menu used pre-sized 256×179 sprites; we blit
  cached PNG surfaces. Mitigation: keep card inner size ≤ boxart decode size, scale down not up.
- **Art shape mismatch**: covers are portrait/landscape box shots, not NSO's wide art.
  Letterboxing is the honest default; a future `GRID_IMAGE_*` "wide" art type could use
  the SD-card art override path.
- **games_grid.c size** (3889 lines): keep NSO code in a new `games_grid_nso.c` compiled
  alongside, sharing state via a small internal header, to keep the diff reviewable for
  a potential upstream PR.

## Build/test loop

`./build-rom.sh` → `output/sc64menu.n64` → `sc64deployer sd upload output/sc64menu.n64 /sc64menu.n64`
→ power-cycle N64. Emulator check: `N64FlashcartMenu.n64` in ares.
