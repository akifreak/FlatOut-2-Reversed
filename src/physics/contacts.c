#include "physics/contacts.h"

#include <math.h>
#include <string.h>

int fo2_clip_quad(const float half[2], const float quad[8], float out[16], Fo2ClipTerms *terms)
{
    Fo2ClipTerms local;
    Fo2ClipTerms *t = terms ? terms : &local;
    t->scratch_count = 0;
    t->remaining = 0;
    const float *src = quad;
    int count = 4;
    /* Alternate buffers across +x, -x, +y, -y. Each pass starts with
     * the closing edge and emits its starting point before a crossing. */
    for (int side = 0; side < 4; ++side) {
        const int axis = side / 2, other = 1 - axis;
        const int lower = side & 1;
        float *dst = lower ? out : t->scratch;
        t->side = side;
        t->bound = lower ? -half[axis] : half[axis];
        int written = 0;
        int i;
        for (i = 0; i < count; ++i) {
            const float *a = src + 2 * (i ? i - 1 : count - 1);
            const float *b = src + 2 * i;
            const int inside = lower ? a[axis] > t->bound : a[axis] < t->bound;
            const int next = lower ? b[axis] > t->bound : b[axis] < t->bound;
            if (side < 3)
                t->next_inside = next;
            t->crossing = 0;
            if (inside) {
                memcpy(dst + 2 * written, a, 2 * sizeof(float));
                if (++written == 8)
                    break;
            }
            if (inside != next) {
                t->crossing = 1;
                const double fraction = ((double)t->bound - a[axis]) / ((double)b[axis] - a[axis]);
                dst[2 * written + axis] = t->bound;
                dst[2 * written + other] = (float)(a[other] + fraction * ((double)b[other] - a[other]));
                if (++written == 8)
                    break;
            }
        }
        if (!lower && written > t->scratch_count)
            t->scratch_count = written;
        if (written == 8) {
            if (!lower)
                memcpy(out, dst, 16 * sizeof(float));
            /* The last pass decrements its stack counter in groups of four. */
            if (side == 3) {
                const int grouped = count - count % 4;
                const int done = i < grouped ? i - i % 4 : i;
                t->remaining = count - done;
            }
            return written;
        }
        count = written;
        src = dst;
    }
    return count;
}

static const float pi = 3.14159274f, two_pi = 6.28318548f;

void fo2_cull_points(int n, const float *points, int m, int i0, int *kept, Fo2CullTerms *terms)
{
    Fo2CullTerms t;
    memset(&t, 0, sizeof t);
    t.chosen = -1;
    const float *p = points;
#define X(i) ((double)p[2 * (i)])
#define Y(i) ((double)p[2 * (i) + 1])

    if (n == 1) {
        kept[0] = 0;
        if (terms)
            *terms = t;
        return;
    }

    /* The centroid of the polygon. The compiler unrolled the loop over the
     * edges four times and keeps different sums in x87 registers in each of
     * the four steps; the C follows every rounding to float. */
    double cy;
    if (n == 2) {
        t.centroid_x = (float)((X(1) + X(0)) * 0.5f);
        cy = (Y(1) + Y(0)) * 0.5f;
    } else {
        const int edges = n - 1;
        double area = 0;
        float sum_x = 0, sum_y = 0;
        int i = 0;
        if (edges >= 4) {
            const int rounds = ((edges - 4) >> 2) + 1;
            for (int r = 0; r < rounds; ++r) {
                const int b = 4 * r;
                const double q0 = X(b) * Y(b + 1) - X(b + 1) * Y(b);
                t.last = (float)q0;
                area += q0;
                const double x1 = (X(b + 1) + X(b)) * t.last + sum_x;
                sum_y = (float)((Y(b + 1) + Y(b)) * t.last + sum_y);

                const double q1 = X(b + 1) * Y(b + 2) - X(b + 2) * Y(b + 1);
                t.last = (float)q1;
                float area_f = (float)(q1 + area);
                const double x2 = (X(b + 2) + X(b + 1)) * t.last + x1;
                const double y2 = (Y(b + 2) + Y(b + 1)) * t.last + sum_y;

                const double q2 = X(b + 2) * Y(b + 3) - Y(b + 2) * X(b + 3);
                area_f = (float)(area_f + q2);
                sum_x = (float)((X(b + 2) + X(b + 3)) * q2 + x2);
                sum_y = (float)((Y(b + 2) + Y(b + 3)) * q2 + y2);

                const double q3 = X(b + 3) * Y(b + 4) - X(b + 4) * Y(b + 3);
                t.last = (float)q3;
                area = q3 + area_f;
                sum_x = (float)((X(b + 4) + X(b + 3)) * t.last + sum_x);
                sum_y = (float)((Y(b + 4) + Y(b + 3)) * t.last + sum_y);
            }
            i = 4 * rounds;
            t.has_last = 1;
        }
        for (; i < edges; ++i) {
            const double q = Y(i + 1) * X(i) - X(i + 1) * Y(i);
            area += q;
            sum_x = (float)((X(i + 1) + X(i)) * q + sum_x);
            sum_y = (float)((Y(i + 1) + Y(i)) * q + sum_y);
        }
        /* The closing edge from the last point back to the first. */
        const double q = X(n - 1) * Y(0) - X(0) * Y(n - 1);
        t.last = (float)q;
        t.has_last = 1;
        const double inverse = 1.0f / ((area + q) * 3.0f);
        t.centroid_x = (float)(((X(n - 1) + X(0)) * t.last + sum_x) * inverse);
        cy = ((Y(0) + Y(n - 1)) * t.last + sum_y) * inverse;
        t.sum_y = sum_y;
    }

    for (int i = 0; i < n; ++i) {
        t.available[i] = 1;
        t.angle[i] = (float)atan2(Y(i) - cy, X(i) - t.centroid_x);
    }

    /* Walk around the circle in m steps from i0 and take the free point
     * closest to each direction. */
    kept[0] = i0;
    t.available[i0] = 0;
    if (m > 1) {
        const double step = two_pi / (double)m;
        for (int j = 1; j < m; ++j) {
            double a = j * step + t.angle[i0];
            if (a > pi)
                a -= two_pi;
            double closest = INFINITY;
            int best = 0;
            for (int i = 0; i < n; ++i) {
                if (!t.available[i])
                    continue;
                double diff = fabs(t.angle[i] - a);
                t.last = (float)diff;
                if (diff > pi) {
                    diff = two_pi - diff;
                    t.last = (float)diff;
                }
                t.has_last = 1;
                if (diff <= closest) {
                    best = i;
                    closest = t.last;
                }
            }
            kept[j] = best;
            t.available[best] = 0;
            t.chosen = best;
        }
    }
#undef X
#undef Y
    if (terms)
        *terms = t;
}
