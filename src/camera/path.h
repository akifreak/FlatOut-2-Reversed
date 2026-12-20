#ifndef FO2_CAMERA_PATH_H
#define FO2_CAMERA_PATH_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Camera paths move a point (camera position, look-at target, field of view)
 * along keyframes. The path object stores the current segment as a key index
 * at +0x04 and the position inside it, 0..1, at +0x08. The keys live in a
 * std::vector whose (begin, end, capacity) triple the object points to. */

/* The keys around the segment from key `index` to key `index + 1`.
 * A missing neighbour at either end of the path is mirrored through the
 * nearer key (2 * key - other). The game keeps the Y of one mirrored
 * neighbour in an x87 register, so before_y and after_y are double. */
typedef struct {
    float key[3], before[3], next[3], after[3];
    double before_y, after_y;
    bool has_before, has_next, has_after;
} Fo2PathSegment;

/* Values the game leaves in its stack frame while evaluating the curve. */
typedef struct {
    Fo2PathSegment segment;
    float t2, t3; /* rounded powers of t, fo2_path_point only */
    float half_before[2], half_after[2]; /* Y and Z of -before / 2 and after / 2 */
    /* 2 * key (Y, Z) as stored while mirroring: key for before, next for after. */
    float doubled_before[2], doubled_after[2];
} Fo2PathTerms;

/* 0x004CFC90 and 0x004D0630: the Catmull-Rom point at parameter t between
 * keys[index] and keys[index + 1]. The last key is returned unchanged.
 * Requires index < count. */
Fo2PathTerms fo2_path_point(float out[3], const float (*keys)[3], uint32_t count,
                            uint32_t index, float t);

/* 0x004CF710 and 0x004D0950: as above for keys given in the coordinates of
 * `frame`, a row-major affine transform held by the camera manager. Each key
 * is moved by the frame before the curve is evaluated. */
Fo2PathTerms fo2_path_point_in_frame(float out[3], const float (*keys)[3], uint32_t count,
                                     uint32_t index, float t, const float frame[16]);

/* The neighbours of a field-of-view segment, in radians, as stored. */
typedef struct {
    float before, next, after;
    bool has_before, has_next, has_after;
} Fo2PathFovTerms;

/* 0x004D0ED0: the field of view at parameter t, from keys in degrees. The
 * result is in radians and, like the game's x87 return value, not rounded
 * to float. terms may be NULL. Requires index < count. */
double fo2_path_fov(const float *degrees, uint32_t count, uint32_t index, float t,
                    Fo2PathFovTerms *terms);

/* 0x004D04E0: the current key moved by `frame` (camera manager + 0x5C). */
void fo2_path_key_in_frame(float out[3], const float key[3], const float frame[16]);

/* 0x004D0070: as above for a key that is an offset from `origin`, a vector
 * of the followed vehicle (vehicle + 0x1C78). `moved` receives the key plus
 * origin as the game stores it before the transform. */
void fo2_path_offset_key_in_frame(float out[3], float moved[3], const float key[3],
                                  const float origin[3], const float frame[16]);

#ifdef __cplusplus
}
#endif

#endif
