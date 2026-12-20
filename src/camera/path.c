#include "camera/path.h"
#include "math/transform.h"

#include <stddef.h>
#include <string.h>

/* Catmull-Rom with tension 1/2, as the game writes it out:
 *   p(t) = p0 + t (p1 - p) / 2
 *        + t^2 (p - 5 p0 / 2 + 2 p1 - q / 2)
 *        + t^3 (3 p0 / 2 - p / 2 - 3 p1 / 2 + q / 2)
 * where p is the key before p0 and q the key after p1. The x87 code keeps
 * -p / 2 and q / 2 unrounded for X but stores them as floats for Y and Z,
 * so the caller passes them in. */
static double catmull_rom(double before, double key, double next, double half_before,
                          double half_after, double t, double t2, double t3)
{
    const double cubic = ((key * 1.5f + half_before) - next * 1.5f + half_after) * t3;
    const double square = (((before - key * 2.5f) + (next + next)) - half_after) * t2;
    const double linear = (next * 0.5f + half_before) * t;
    return cubic + square + linear + key;
}

/* 2 * a - b. The doubled X stays in a register, the doubled Y and Z are
 * stored as floats first. Returns Y before its final rounding. */
static double mirror(float out[3], float doubled[2], const float a[3], const float b[3])
{
    doubled[0] = (float)(2.0 * a[1]);
    doubled[1] = (float)(2.0 * a[2]);
    const double y = doubled[0] - (double)b[1];
    out[0] = (float)(2.0 * a[0] - b[0]);
    out[1] = (float)y;
    out[2] = (float)(doubled[1] - (double)b[2]);
    return y;
}

/* Copy the keys around the segment, optionally moved by a frame. */
static Fo2PathSegment gather(const float (*keys)[3], uint32_t count, uint32_t index,
                             const float *frame)
{
    Fo2PathSegment s = {.has_before = index != 0,
                        .has_next = index + 1 < count,
                        .has_after = index + 2 < count};
    const struct { bool present; float *to; uint32_t from; } copies[] = {
        {s.has_before, s.before, index - 1},
        {true, s.key, index},
        {s.has_next, s.next, index + 1},
        {s.has_after, s.after, index + 2},
    };
    for (size_t i = 0; i < sizeof copies / sizeof copies[0]; ++i) {
        if (!copies[i].present)
            continue;
        if (frame)
            fo2_transform_point(copies[i].to, frame, keys[copies[i].from]);
        else
            memcpy(copies[i].to, keys[copies[i].from], 3 * sizeof(float));
    }
    s.before_y = s.before[1];
    s.after_y = s.after[1];
    return s;
}

static void evaluate(float out[3], Fo2PathTerms *terms, float t, double t2, double t3)
{
    const Fo2PathSegment *s = &terms->segment;
    terms->half_before[0] = (float)(s->before_y * -0.5);
    terms->half_after[0] = (float)(s->after_y * 0.5);
    terms->half_before[1] = (float)(s->before[2] * -0.5);
    terms->half_after[1] = (float)(s->after[2] * 0.5);
    const double before[3] = {s->before[0], s->before_y, s->before[2]};
    const double half_before[3] = {s->before[0] * -0.5, terms->half_before[0],
                                   terms->half_before[1]};
    const double half_after[3] = {s->after[0] * 0.5, terms->half_after[0], terms->half_after[1]};
    for (int i = 0; i < 3; ++i)
        out[i] = (float)catmull_rom(before[i], s->key[i], s->next[i], half_before[i],
                                    half_after[i], t, t2, t3);
}

Fo2PathTerms fo2_path_point(float out[3], const float (*keys)[3], uint32_t count,
                            uint32_t index, float t)
{
    Fo2PathTerms terms = {.segment = gather(keys, count, index, NULL)};
    Fo2PathSegment *s = &terms.segment;
    if (!s->has_next) {
        memcpy(out, s->key, sizeof s->key);
        return terms;
    }
    /* This variant keeps the mirrored after.y unrounded. */
    if (!s->has_before) {
        mirror(s->before, terms.doubled_before, s->key, s->next);
        s->before_y = s->before[1];
    }
    if (!s->has_after)
        s->after_y = mirror(s->after, terms.doubled_after, s->next, s->key);
    terms.t2 = (float)((double)t * t);
    terms.t3 = (float)((double)t * t * t);
    evaluate(out, &terms, t, terms.t2, terms.t3);
    return terms;
}

Fo2PathTerms fo2_path_point_in_frame(float out[3], const float (*keys)[3], uint32_t count,
                                     uint32_t index, float t, const float frame[16])
{
    Fo2PathTerms terms = {.segment = gather(keys, count, index, frame)};
    Fo2PathSegment *s = &terms.segment;
    if (!s->has_next) {
        memcpy(out, s->key, sizeof s->key);
        return terms;
    }
    /* This variant keeps the mirrored before.y unrounded, and t^2 and t^3 too. */
    if (!s->has_before)
        s->before_y = mirror(s->before, terms.doubled_before, s->key, s->next);
    if (!s->has_after) {
        mirror(s->after, terms.doubled_after, s->next, s->key);
        s->after_y = s->after[1];
    }
    const double t2 = (double)t * t;
    evaluate(out, &terms, t, t2, t * t2);
    return terms;
}

/* The game's single-precision degree-to-radian factor (0x0067DBEC). */
static const float radians_per_degree = (float)(3.14159265358979323846 / 180);

double fo2_path_fov(const float *degrees, uint32_t count, uint32_t index, float t,
                    Fo2PathFovTerms *terms)
{
    Fo2PathFovTerms local;
    Fo2PathFovTerms *s = terms ? terms : &local;
    *s = (Fo2PathFovTerms){.has_before = index != 0,
                           .has_next = index + 1 < count,
                           .has_after = index + 2 < count};
    /* Only the current key stays in a register, unrounded. */
    const double key = (double)degrees[index] * radians_per_degree;
    if (s->has_before)
        s->before = (float)((double)degrees[index - 1] * radians_per_degree);
    if (s->has_next)
        s->next = (float)((double)degrees[index + 1] * radians_per_degree);
    if (s->has_after)
        s->after = (float)((double)degrees[index + 2] * radians_per_degree);
    if (!s->has_next)
        return key;
    if (!s->has_before)
        s->before = (float)(key + key - s->next);
    if (!s->has_after)
        s->after = (float)(2.0 * s->next - key);
    const double t2 = (double)t * t;
    return catmull_rom(s->before, key, s->next, s->before * -0.5, s->after * 0.5,
                       t, t2, t * t2);
}

void fo2_path_key_in_frame(float out[3], const float key[3], const float frame[16])
{
    fo2_transform_point(out, frame, key);
}

void fo2_path_offset_key_in_frame(float out[3], float moved[3], const float key[3],
                                  const float origin[3], const float frame[16])
{
    for (int i = 0; i < 3; ++i)
        moved[i] = (float)((double)key[i] + origin[i]);
    fo2_transform_point(out, frame, moved);
}
