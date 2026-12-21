#include "physics/mesh_collide.h"

#include <math.h>
#include <string.h>

static uint32_t word(const unsigned char *base, uint32_t address)
{
    uint32_t value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

static float real(const unsigned char *base, uint32_t address)
{
    float value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

static int32_t signed_half(const unsigned char *base, uint32_t address)
{
    uint16_t value;
    memcpy(&value, base + address, sizeof value);
    return (int16_t)value;
}

/* fistp in round-to-nearest-even keeps the low word of the 64-bit result. A
 * value out of range, or a NaN, stores the "integer indefinite", whose low
 * word is zero. */
static int32_t round_to_cell(float coordinate, float cells_per_unit)
{
    const double rounded = nearbyint((double)coordinate * (double)cells_per_unit);
    if (!(fabs(rounded) < 0x1p63))
        return 0;
    return (int32_t)(uint32_t)(uint64_t)(int64_t)rounded;
}

/* The rows of a matrix are 16 bytes apart: a point times the matrix plus its
 * translation, summed in the order the x87 does, in double. */
static void transform_point(float out[3], const float point[3], const float matrix[16])
{
    for (int i = 0; i < 3; ++i) {
        double sum = (double)point[0] * (double)matrix[i];
        sum += (double)point[1] * (double)matrix[4 + i];
        sum += (double)point[2] * (double)matrix[8 + i];
        out[i] = (float)(sum + (double)matrix[12 + i]);
    }
}

typedef struct {
    int32_t low[3], high[3];
    uint32_t node;
} Pending;

/* The box in the grid's terms: the transform of the shape's center, the
 * inverse of the box's rotation, the matrices the cell test takes. */
static void prepare_box(const unsigned char *base, const Fo2MeshQuery *query,
                        Fo2MeshQueryFrame *frame, const Fo2MeshQueryHooks *hooks)
{
    const uint32_t shape = word(base, query->body + 0xBC) + 8;
    float matrix[16], center[3], translation[3];

    hooks->transform_bounds(hooks->context, frame, query->body, shape, shape + 0xC);
    memcpy(matrix, base + query->body, sizeof matrix);
    for (int i = 0; i < 3; ++i)
        center[i] = real(base, shape + 4u * (unsigned)i);
    transform_point(translation, center, matrix);

    /* Row i of both 3x3 blocks is column i of the box's rotation. The inverse
     * moves the origin by minus the translation, rotated. */
    memset(frame->frame, 0, sizeof frame->frame);
    memset(frame->world_to_box, 0, sizeof frame->world_to_box);
    memcpy(frame->box_to_world, matrix, sizeof matrix);
    memcpy(frame->box_to_world + 12, translation, sizeof translation);
    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            frame->frame[4 * row + column] = frame->world_to_box[4 * row + column] =
                matrix[4 * column + row];
            frame->reach[4 * row + column] = fabsf(matrix[4 * column + row]);
        }
        const float *c = &matrix[4 * row];
        frame->world_to_box[12 + row] = (float)-(((double)c[2] * (double)translation[2] +
                                                  (double)c[1] * (double)translation[1]) +
                                                 (double)c[0] * (double)translation[0]);
    }
    frame->world_to_box[15] = 1.0f;
    memcpy(frame->frame + 12, translation, sizeof translation);
    frame->frame[15] = matrix[15];
    for (int i = 0; i < 3; ++i)
        frame->reach[12 + i] = frame->half[i] = real(base, shape + 0xC + 4u * (unsigned)i);
    frame->reach[15] = frame->half[3] = 1.0f;
}

/* The leaves of the tree whose cells touch the box. A node is eight bytes:
 *   bit 2 of the first word clear: nothing here
 *   bits 0-1 == 3: a leaf, two words of the block pair for 0x0056D3D0; none
 *     if the count in the low seven bits of the second word is zero
 *   otherwise an inner node splitting the axis in bits 0-1: the word's bits
 *     8.. are the offset of the two children (near, far) from the root, the
 *     halves at +4 and +6 the last cell of the near and the first of the far
 * `low`..`high` is the range of cells the node covers; the walk keeps the far
 * child on a stack when both are in reach. */
static uint32_t collect_leaves(const unsigned char *base, const Fo2MeshQuery *query,
                               Fo2MeshQueryFrame *frame, const Fo2MeshQueryHooks *hooks,
                               const int32_t first[3], const int32_t last[3])
{
    const uint32_t grid = query->grid, root = word(base, grid + 0x34);
    Pending pending[FO2_MESH_QUERY_STACK];
    unsigned depth = 0, leaves = 0;
    uint32_t node = root;

    for (;;) {
        while (node) {
            const uint32_t header = word(base, node);
            if (!(header & 4))
                break;
            const unsigned axis = header & 3;
            if (axis == 3) {
                if ((base[node + 4] & 0x7f) && hooks->cell_box_within_axes(hooks->context, frame) &&
                    leaves < FO2_MESH_QUERY_LEAVES) {
                    frame->leaves[leaves][0] = header;
                    frame->leaves[leaves][1] = word(base, node + 4);
                    ++leaves;
                }
                break;
            }
            const uint32_t children = root + (header >> 8);
            const int32_t near_last = signed_half(base, node + 4);
            const int32_t far_first = signed_half(base, node + 6);
            if (first[axis] > near_last) {
                if (last[axis] < far_first)
                    break;
                frame->low[axis] = far_first;
                node = children + 8;
            } else {
                const uint32_t near_node = children;
                if (last[axis] >= far_first && depth < FO2_MESH_QUERY_STACK) {
                    Pending *entry = &pending[depth++];
                    memcpy(entry->low, frame->low, sizeof entry->low);
                    memcpy(entry->high, frame->high, sizeof entry->high);
                    entry->low[axis] = far_first;
                    entry->node = children + 8;
                }
                frame->high[axis] = near_last;
                node = near_node;
            }
        }
        if (!depth)
            break;
        const Pending *entry = &pending[--depth];
        memcpy(frame->low, entry->low, sizeof entry->low);
        memcpy(frame->high, entry->high, sizeof entry->high);
        node = entry->node;
    }
    return leaves;
}

/* A vertex is three signed 16-bit coordinates in units of the grid. */
static void load_triangle(const unsigned char *base, uint32_t grid, const Fo2Triangle *record,
                          float triangle[3][4])
{
    for (int v = 0; v < 3; ++v) {
        for (int i = 0; i < 3; ++i) {
            const int32_t coordinate = signed_half(base, record->vertices[v] + 2u * (unsigned)i);
            triangle[v][i] = (float)((double)coordinate * (double)real(base, grid + 0xC + 4u * (unsigned)i));
        }
        triangle[v][3] = 0.0f;
    }
}

/* 0x00570040 */
Fo2MeshQueryResult fo2_mesh_query(unsigned char *base, const Fo2MeshQuery *query,
                                  Fo2MeshQueryFrame *frame, const Fo2MeshQueryHooks *hooks)
{
    Fo2MeshQueryResult result = {0, query->contacts};
    const uint32_t grid = query->grid;
    int32_t first[3], last[3];

    prepare_box(base, query, frame, hooks);

    /* The box's bounds in cells. A range that misses the grid on any axis ends
     * the query. Both ends are stored before either is tested. */
    for (int i = 0; i < 3; ++i) {
        const float scale = real(base, grid + 4u * (unsigned)i);
        const float lowest = (float)((double)frame->bounds[i] - (double)frame->bounds[3 + i]);
        const float highest = (float)((double)frame->bounds[3 + i] + (double)frame->bounds[i]);
        first[i] = round_to_cell(lowest, scale);
        last[i] = round_to_cell(highest, scale);
        frame->low[i] = (int32_t)word(base, grid + 0x18 + 4u * (unsigned)i);
        frame->high[i] = (int32_t)word(base, grid + 0x24 + 4u * (unsigned)i);
        if (first[i] > frame->high[i] || last[i] < frame->low[i])
            return result;
    }
    for (int i = 0; i < 3; ++i)
        frame->cell_size[i] = (float)((double)real(base, grid + 0xC + 4u * (unsigned)i) * 0.5);
    frame->cell_size[3] = 0.0f;

    const uint32_t leaves = collect_leaves(base, query, frame, hooks, first, last);
    if (!leaves)
        return result;

    /* The unpacker reads one block pair past the last. */
    frame->leaves[leaves][0] = frame->leaves[leaves - 1][0];
    frame->leaves[leaves][1] = frame->leaves[leaves - 1][1];
    const uint32_t triangles = hooks->unpack_triangles(hooks->context, frame, grid, leaves);

    uint32_t contacts = 0, out = query->contacts;
    for (uint32_t t = 0; t < triangles && t < FO2_MESH_QUERY_TRIANGLES + 16; ++t) {
        const Fo2Triangle *record = &frame->triangles[t];
        if (!(base[query->table + 20u * record->unknown_00 + 0xC] & 1))
            continue;
        load_triangle(base, grid, record, frame->triangle);
        const uint32_t made = hooks->triangle_contact(hooks->context, frame, query, record, out);
        out += FO2_MESH_CONTACT_BYTES * made;
        contacts += made;
        result.contacts_end = out;
        if ((int32_t)contacts >= FO2_MESH_QUERY_CONTACTS)
            break;
    }
    result.count = contacts;
    if ((int32_t)contacts <= 3)
        return result;

    const uint32_t kept = hooks->reduce_contacts(hooks->context, frame, query->contacts, query->limit,
                                                 contacts);
    if ((int32_t)kept < (int32_t)contacts) {
        memcpy(base + query->contacts, frame->kept, FO2_MESH_CONTACT_BYTES * (size_t)kept);
        result.count = kept;
    }
    return result;
}
