/**
 * @file easing.h
 * @brief Animation easing helpers (cubic bezier, lerp) for the grid render modes
 * @ingroup ui_components
 */

#ifndef EASING_H__
#define EASING_H__

/** @brief Linear interpolation from a to b by t (0..1). */
float easing_lerp (float t, float a, float b);

/**
 * @brief Cubic bezier easing: maps linear t (0..1) onto the curve defined by
 * control points (x1,y1) (x2,y2), CSS cubic-bezier() style. y values outside
 * 0..1 produce overshoot.
 */
float easing_bezier (float t, float x1, float y1, float x2, float y2);

/** @brief Switch-style panel open curve (overshoots past the target). */
#define EASE_NSO_OPEN(t)   easing_bezier((t), 0.44f, 0.88f, 0.57f, 1.26f)
/** @brief Switch-style panel close curve (mirrored open, milder overshoot). */
#define EASE_NSO_CLOSE(t)  (1.0f - easing_bezier(1.0f - (t), 0.44f, 0.88f, 0.57f, 1.15f))

#endif
