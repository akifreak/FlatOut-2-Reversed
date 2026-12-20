#ifndef FO2_PRESENTATION_H
#define FO2_PRESENTATION_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint32_t left, top, right, bottom;
} Fo2PresentRect;

/* Fit a back buffer to the client area in pixels. DXVK clears the uncovered
 * area. A false result lets DXVK use the whole window, including during
 * minimization and for aspect differences below half a percent. */
static inline bool fo2_present_rect(uint32_t bw, uint32_t bh, uint32_t ww, uint32_t wh,
                                    Fo2PresentRect *rect)
{
    if (!bw || !bh || !ww || !wh)
        return false;

    const uint64_t window = (uint64_t)ww * bh;
    const uint64_t picture = (uint64_t)wh * bw;
    const uint64_t delta = window > picture ? window - picture : picture - window;
    if (delta <= (picture - 1) / 200)
        return false;

    uint32_t w = ww, h = wh;
    if (window > picture)
        w = (uint32_t)((picture + bh / 2) / bh);
    else
        h = (uint32_t)((window + bw / 2) / bw);

    /* A very small window must still have a nonempty destination. */
    if (!w) w = 1;
    if (!h) h = 1;
    rect->left = (ww - w) / 2;
    rect->top = (wh - h) / 2;
    rect->right = rect->left + w;
    rect->bottom = rect->top + h;
    return true;
}

#endif
