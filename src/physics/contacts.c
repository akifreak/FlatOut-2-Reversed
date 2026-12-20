#include "physics/contacts.h"

#include "math/basis.h"
#include "math/transform.h"

#include <math.h>
#include <string.h>

static float project(const float v[3], const float *axis, int stride)
{
    return (float)((double)v[0] * axis[0] + (double)v[1] * axis[stride]
                   + (double)v[2] * axis[2 * stride]);
}

/* The rotation rows are B's axes in A's coordinates. The compiler
 * interleaves the two radii on five of the nine edge pairs. */
static double edge_radius(const float *a, const float *b, const float *r, int i, int j)
{
    const int u = i == 0 ? 1 : 0, v = i == 2 ? 1 : 2;
    const int p = j == 0 ? 1 : 0, q = j == 2 ? 1 : 2;
    const double au = (double)a[u] * r[4*j + v], av = (double)a[v] * r[4*j + u];
    const double bp = (double)b[p] * r[4*q + i], bq = (double)b[q] * r[4*p + i];
    if (i == 1 || (i == 2 && j != 0))
        return au + bp + av + bq;
    return au + av + bp + bq;
}

Fo2ContactAxis fo2_box_contact_axis(const float a[6], const float ta[16],
                                    const float b[6], const float tb[16])
{
    float ca[3], cb[3], delta[3], local[3], rotation[16], magnitude[12];
    fo2_transform_point(ca, ta, a);
    fo2_transform_point(cb, tb, b);
    for (int i = 0; i < 3; ++i)
        delta[i] = cb[i] - ca[i];
    fo2_multiply_basis_transpose_right(rotation, tb, ta);
    for (int i = 0; i < 12; ++i)
        magnitude[i] = fabsf(rotation[i]);

    Fo2ContactAxis result = {0};
    float best = -INFINITY;
    int flip = 0;
    for (int face = 0; face < 6; ++face) {
        const int i = face % 3;
        const float *axis = (face < 3 ? ta : tb) + 4*i;
        const float distance = project(delta, axis, 1);
        float radius;
        if (face < 3) {
            local[i] = distance;
            radius = a[3+i] + project(b+3, magnitude+i, 4);
        } else {
            radius = b[3+i] + project(a+3, magnitude+4*i, 1);
        }
        const double gap = fabs((double)distance) - radius;
        if (gap > 0)
            return (Fo2ContactAxis){0};
        if (gap > best) {
            result.code = face + 1;
            best = (float)gap;
            flip = distance < 0;
            memcpy(result.normal, axis, sizeof result.normal);
        }
    }

    /* Apply the face preference once. Compare subsequent edges against
     * the normalized winner without applying the preference again. */
    float threshold = best * 0.99f;
    for (int i = 0; i < 3; ++i) {
        const int u = (i + 1) % 3, v = (i + 2) % 3;
        for (int j = 0; j < 3; ++j) {
            const float *r = rotation + 4*j;
            const double distance = (double)r[u] * local[v] - (double)r[v] * local[u];
            const double gap = fabs(distance) - edge_radius(a+3, b+3, magnitude, i, j);
            if (gap > 0)
                return (Fo2ContactAxis){0};

            /* The z square spills to float. For the last three axes
             * both squares come from earlier spills. */
            const int k = i == 0 ? 1 : 0;
            const double square = (double)r[k] * r[k];
            const double length = sqrt((i == 2 ? (float)square : square)
                                       + (double)(i == 2 ? r[1]*r[1] : r[2]*r[2]));
            if (length <= 1e-19f || threshold * length >= (float)gap)
                continue;
            best = threshold = (float)((float)gap / length);
            result.code = 8 + 4*i + j;
            flip = (float)distance < 0;
            float cross[3] = {0};
            cross[u] = -r[v];
            cross[v] = r[u];
            const float scale = 1.0f / (float)length;
            for (int c = 0; c < 3; ++c)
                result.normal[c] = project(cross, ta+c, 4) * scale;
        }
    }
    if (flip)
        for (int c = 0; c < 3; ++c)
            result.normal[c] = -result.normal[c];
    result.depth = -best;
    return result;
}

/* Select a corner on the supporting edge of each box. The two
 * transforms round the rotated offsets before adding the centers. */
static void support_offset(float out[3], const float box[6], const float t[16],
                           const float normal[3], int second)
{
    float corner[3];
    for (int i = 0; i < 3; ++i) {
        const float *row = t + 4*i;
        const double dot = (double)normal[2]*row[2] + (double)normal[1]*row[1]
                           + (double)normal[0]*row[0];
        corner[i] = (second ? dot < 0 : dot > 0) ? box[3+i] : -box[3+i];
    }
    for (int i = 0; i < 3; ++i)
        out[i] = project(corner, t+i, 4);
}

Fo2BoxContact fo2_edge_contact(const float a[6], const float ta[16],
                               const float b[6], const float tb[16], Fo2ContactAxis axis)
{
    const float *u = ta + 4*((axis.code - 8) / 4);
    const float *v = tb + 4*(axis.code & 3);
    float ca[3], cb[3], pa[3], offset[3];
    double pb[3], delta[3];
    fo2_transform_point(ca, ta, a);
    fo2_transform_point(cb, tb, b);
    support_offset(pa, a, ta, axis.normal, 0);
    support_offset(offset, b, tb, axis.normal, 1);
    for (int i = 0; i < 3; ++i) {
        pa[i] += ca[i];
        /* Only the middle component of B's point spills here. */
        pb[i] = i == 1 ? (float)(cb[i] + offset[i]) : (double)cb[i] + offset[i];
        delta[i] = pb[i] - pa[i];
    }

    /* Closest points on the two infinite lines. Nearly parallel lines
     * keep their original support points. */
    const double dot = (double)u[0]*v[0] + (double)u[1]*v[1] + (double)u[2]*v[2];
    const double det = 1 - dot * (float)dot;
    double along_a = 0, along_b = 0;
    if (det > 1e-4f) {
        const float inverse = (float)(1 / det);
        const float da = (float)(delta[2]*u[2] + delta[0]*u[0] + delta[1]*u[1]);
        const float db = (float)-(delta[1]*v[1] + delta[0]*v[0] + delta[2]*v[2]);
        along_a = ((double)db * (float)dot + da) * inverse;
        along_b = ((double)da * (float)dot + db) * inverse;
    }
    Fo2BoxContact contact;
    for (int i = 0; i < 3; ++i) {
        const float x = (float)(pa[i] + along_a*u[i]);
        const double y = pb[i] + along_b*v[i];
        const float sum = (float)(x + (i == 2 ? y : (float)y));
        contact.position[i] = sum * 0.5f;
        contact.normal[i] = -axis.normal[i];
    }
    contact.depth = axis.depth;
    return contact;
}

static double face_dot(const float a[3], const float b[3])
{
    return (double)a[2]*b[2] + (double)a[1]*b[1] + (double)a[0]*b[0];
}

/* Reference and incident boxes are in that order, even when B won. */
static int face_contacts(const float ref[6], const float tr[16], const float inc[6],
                         const float ti[16], Fo2ContactAxis axis, int limit, Fo2BoxContact *out)
{
    const int face = (axis.code - 1) % 3;
    float origin[3], center[3], normal[3], alignment[3];
    fo2_transform_point(origin, tr, ref);
    fo2_transform_point(center, ti, inc);
    for (int k = 0; k < 3; ++k)
        normal[k] = axis.code <= 3 ? axis.normal[k] : -axis.normal[k];
    for (int k = 0; k < 3; ++k)
        alignment[k] = fabsf(project(normal, ti + 4*k, 1));
    int opposite = alignment[1] > alignment[0] ? 1 : 0;
    if (alignment[2] >= alignment[opposite])
        opposite = 2;

    const float *inward = ti + 4*opposite;
    const float shift = project(normal, inward, 1) < 0 ? inc[3+opposite] : -inc[3+opposite];
    for (int k = 0; k < 3; ++k) {
        double delta = (double)center[k] - origin[k];
        if (k == 1)
            delta = (float)delta;
        center[k] = (float)(delta + (double)shift * inward[k]);
    }

    /* Project the incident face onto the two remaining reference axes. */
    const int x = face == 0 ? 1 : 0, y = face == 2 ? 1 : 2;
    const int u = opposite == 0 ? 1 : 0, v = opposite == 2 ? 1 : 2;
    const float *rx = tr + 4*x, *ry = tr + 4*y;
    const float *iu = ti + 4*u, *iv = ti + 4*v;
    const float cx = (float)face_dot(center, rx), cy = (float)face_dot(center, ry);
    const float xu = (float)face_dot(iu, rx), xv = (float)face_dot(iv, rx);
    const float yu = (float)face_dot(iu, ry), yv = (float)face_dot(iv, ry);
    const double ux = (double)xu * inc[3+u], uy = (double)yu * inc[3+u];
    const double vx = (double)xv * inc[3+v], vy = (float)(yv * inc[3+v]);
    const float quad[8] = {
        (float)(cx - ux - vx), (float)(cy - uy - vy),
        (float)(cx - ux + vx), (float)(cy - uy + vy),
        (float)(ux + vx + cx), (float)(uy + vy + cy),
        (float)(ux + cx - vx), (float)(uy + cy - vy)
    };
    const float half[2] = {ref[3+x], ref[3+y]};
    float clipped[16], points[8][3], depth[8];
    const int count = fo2_clip_quad(half, quad, clipped, NULL);
    if (!count)
        return 0;

    /* Invert the projection. The first coordinate rounds to float
     * before the first offset is added, the other stays in double. */
    const double det = (double)xu*yv - (double)xv*yu;
    const double inverse = 1.0 / det;
    const float a = (float)(xu*inverse), b = (float)(xv*inverse);
    const float c = (float)(yu*inverse), d = (float)(yv*inverse);
    int valid = 0;
    for (int i = 0; i < count; ++i) {
        const double dx = (double)clipped[2*i] - cx, dy = (double)clipped[2*i+1] - cy;
        const float du = (float)(d*dx - b*dy);
        const double dv = a*dy - c*dx;
        for (int k = 0; k < 3; ++k) {
            const float partial = (float)(center[k] + (double)du*iu[k]);
            points[valid][k] = (float)(partial + dv*iv[k]);
        }
        const double penetration = ref[3+face] - face_dot(normal, points[valid]);
        if (penetration >= 0) {
            depth[valid] = (float)penetration;
            clipped[2*valid] = clipped[2*i];
            clipped[2*valid+1] = clipped[2*i+1];
            ++valid;
        }
    }

    int kept[8];
    if (valid > limit) {
        int deepest = 0;
        for (int i = 1; i < valid; ++i)
            if (depth[i] > depth[deepest])
                deepest = i;
        fo2_cull_points(valid, clipped, limit, deepest, kept, NULL);
    }
    const int written = valid > limit ? limit : valid;
    for (int i = 0; i < written; ++i) {
        const int index = valid > limit ? kept[i] : i;
        for (int k = 0; k < 3; ++k) {
            out[i].position[k] = origin[k] + points[index][k];
            out[i].normal[k] = -axis.normal[k];
        }
        out[i].depth = depth[index];
    }
    return written;
}

int fo2_box_contacts(const float a[6], const float ta[16], const float b[6], const float tb[16],
                     int limit, Fo2BoxContact out[8])
{
    const Fo2ContactAxis axis = fo2_box_contact_axis(a, ta, b, tb);
    if (!axis.code)
        return 0;
    if (axis.code >= 8) {
        out[0] = fo2_edge_contact(a, ta, b, tb, axis);
        return 1;
    }
    if (axis.code <= 3)
        return face_contacts(a, ta, b, tb, axis, limit, out);
    return face_contacts(b, tb, a, ta, axis, limit, out);
}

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
