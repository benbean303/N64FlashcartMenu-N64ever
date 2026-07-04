#include <math.h>

#include "easing.h"

float easing_lerp (float t, float a, float b) {
    return a + (b - a) * t;
}

float easing_bezier (float t, float x1, float y1, float x2, float y2) {
    float f0 = 1.0f - 3.0f * x2 + 3.0f * x1;
    float f1 = 3.0f * x2 - 6.0f * x1;
    float f2 = 3.0f * x1;
    float rt = t;

    /* Newton-Raphson: find the curve parameter whose x equals t */
    for (int i = 0; i < 5; i++) {
        float rt2 = rt * rt;
        float rt3 = rt2 * rt;
        float x = f0 * rt3 + f1 * rt2 + f2 * rt;
        float denom = 3.0f * f0 * rt2 + 2.0f * f1 * rt + f2;
        /* degenerate control points (x1=0 at t=0) make the tangent vertical */
        if (denom > -1e-6f && denom < 1e-6f) denom = 1e-6f;
        rt -= (x - t) / denom;
        if (rt < 0.0f) rt = 0.0f;
        if (rt > 1.0f) rt = 1.0f;
    }

    float omt = 1.0f - rt;
    return 3.0f * omt * omt * rt * y1 + 3.0f * omt * rt * rt * y2 + rt * rt * rt;
}
