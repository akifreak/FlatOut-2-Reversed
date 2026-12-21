#ifndef FO2_PHYSICS_SWEEP_H
#define FO2_PHYSICS_SWEEP_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Absolute projections of the three half axes, before summation. */
typedef struct { float x[3], y[3], z[3]; } Fo2ProjectedAxes;

/* Bounds are center XYZ followed by half extents XYZ. */
Fo2ProjectedAxes fo2_transform_bounds(float out[6], const float transform[16],
                                      const float center[3], const float half_size[3]);

/* Each axis has a sorted list of object endpoints interspersed with 64
 * fixed search markers. Positions and half extents use 1024 units per meter.
 * The two lists cover X and Z. The final overlap check also includes Y. */
typedef struct {
    int32_t center[3], half_size[3];
    uint32_t handle;
} Fo2SweepBox;

/* Each overlapping pair belongs to two address-sorted lists. The links
 * contain 32-bit addresses relative to the same arena as the boxes. */
typedef struct {
    uint32_t tagged_other, next, prev;
} Fo2PairLink;

typedef struct {
    uint32_t next_free;
    Fo2PairLink links[2];
} Fo2SweepPair;

typedef struct {
    int32_t position;
    uint32_t prev, next, tagged_box;
} Fo2SweepEndpoint;

typedef struct {
    Fo2SweepEndpoint endpoints[2][2]; /* axis, then lower/upper */
    int32_t bounds[3][2];            /* center, half extent */
    uint32_t first_pair, pair_count;
    /* Two boxes pair up when one's category meets the other's mask, and
     * never within the same nonzero group. */
    uint32_t category, collides_with, group;
} Fo2SweepProxy;

typedef struct {
    unsigned char *base; /* address zero in the guest, start of the arena in tests */
    uint32_t *free_head;
} Fo2PairStorage;

/* Search the shorter list first. On a miss, link is the first larger
 * entry or zero at the end. On a hit, pair is the recycled record. */
typedef struct {
    uint32_t other, link, last_other, pair;
    bool opposite_has_next;
} Fo2PairRemoval;

Fo2PairRemoval fo2_sweep_remove_pair(Fo2PairStorage storage, uint32_t a, uint32_t b);

/* Called when the record pool is empty. It must make the pool's free head
 * nonzero (the game grows the pool with 0x0054D260). The arguments are the
 * register values that the lifted refill saves on its stack. */
typedef void (*Fo2PairRefill)(void *context, uint32_t fewer, uint32_t more, uint32_t anchor);

/* The box with fewer pairs (the first on a tie) is searched first. A pair that
 * is already listed changes nothing and returns pair == 0. The other fields
 * carry what the game leaves in registers: the first partner address seen,
 * the last neighbor examined and the new count of the box with more pairs. */
typedef struct {
    uint32_t pair, fewer, more, anchor;
    uint32_t first_other, last_other, count;
    bool has_last;
} Fo2PairAddition;

/* The refill must succeed; the game does not check the pool again and a
 * pool that stays empty aborts here. */
Fo2PairAddition fo2_sweep_add_pair(Fo2PairStorage storage, uint32_t a, uint32_t b,
                                   Fo2PairRefill refill, void *context);
void fo2_sweep_clear_pairs(Fo2PairStorage storage, uint32_t box);

/* A pair is added when a lower endpoint passes an upper one and removed on the
 * way back, and the other way round for an upper endpoint. The callbacks get
 * the passed endpoint, the moving box and the other box. */
typedef struct {
    void (*add)(void *context, uint32_t node, uint32_t box, uint32_t other);
    void (*remove)(void *context, uint32_t node, uint32_t box, uint32_t other);
    void *context;
} Fo2PairEvents;

/* What the game leaves in registers and on the stack when an endpoint moves.
 * `set` says which of eax, ecx and edx hold values; the others keep their
 * old contents. The flags come from a test of flag_a or, with `compare`,
 * from comparing flag_a with flag_b. `mask` is the last category test. */
enum { FO2_MOVE_EAX = 1, FO2_MOVE_ECX = 2, FO2_MOVE_EDX = 4 };
typedef struct {
    uint32_t eax, ecx, edx, flag_a, flag_b, mask;
    unsigned set;
    bool compare, has_mask;
} Fo2EndpointMove;

/* 0x0056EC90: move a lower endpoint of one axis (0 for X, 1 for Z). */
Fo2EndpointMove fo2_sweep_move_lower(Fo2PairStorage storage, uint32_t grid, uint32_t axis,
                                     uint32_t endpoint, int32_t position, Fo2PairEvents events);
/* 0x0056EE30: the same for an upper endpoint. */
Fo2EndpointMove fo2_sweep_move_upper(Fo2PairStorage storage, uint32_t axis, uint32_t endpoint,
                                     int32_t position, Fo2PairEvents events);

/* Allow the runtime to supply the active floating-point rounding mode. */
typedef double (*Fo2SweepRound)(double);

/* 0x0056E8F0: a box takes new bounds (center XYZ, then half extents XYZ, in
 * meters). Its four endpoints follow, one axis after the other. An endpoint
 * moves lower side first when the center went down and upper side first
 * otherwise, so that the box never passes through itself. */
typedef struct {
    uint32_t endpoint;  /* offset from the box */
    bool upper;
    uint32_t axis;
    int32_t position;
} Fo2EndpointStep;

void fo2_sweep_set_bounds(Fo2PairStorage storage, uint32_t box, const float bounds[6],
                          Fo2SweepRound round_value, Fo2EndpointStep steps[4]);

/* The two halves of that, as the batch update of 0x0056EA50 uses them: first
 * store new bounds for every body, remembering the old center X and Z, then
 * move the endpoints of each body by the steps those centers give. */
void fo2_sweep_store_bounds(Fo2PairStorage storage, uint32_t box, const float bounds[6],
                            Fo2SweepRound round_value);
void fo2_sweep_bound_steps(Fo2PairStorage storage, uint32_t box, int32_t old_center_x,
                           int32_t old_center_z, Fo2EndpointStep steps[4]);

/* 0x0056E590: a new box. Its bounds and endpoints are filled in, in the order
 * lower X, upper X, lower Z, upper Z. The caller links each into its list. */
void fo2_sweep_place_box(Fo2PairStorage storage, uint32_t box, const float bounds[6],
                         Fo2SweepRound round_value, Fo2EndpointStep steps[4]);

/* What the scan after an insert makes of one endpoint behind the box's lower
 * one. The extra fields are what the game leaves in registers. */
typedef enum {
    FO2_SCAN_SELF,     /* the box's own upper endpoint */
    FO2_SCAN_MARKER,   /* a search marker, which belongs to no box */
    FO2_SCAN_APART,    /* the boxes do not overlap in X and Z */
    FO2_SCAN_GROUP,    /* both in the same nonzero group */
    FO2_SCAN_NO_MASK,  /* neither's category meets the other's mask */
    FO2_SCAN_PAIR
} Fo2ScanKind;

typedef struct {
    Fo2ScanKind kind;
    uint32_t other, tag;
    uint32_t gap_x, apart, half_x;   /* gap_x: |dx| - both half extents - 1 */
    uint32_t mask, second, category; /* second: the other box's mask & this category */
} Fo2Scan;

Fo2Scan fo2_sweep_scan_node(Fo2PairStorage storage, uint32_t box, uint32_t own_upper,
                            uint32_t node);

typedef struct Fo2SweepNode {
    int32_t position;
    struct Fo2SweepNode *prev, *next;
    const Fo2SweepBox *box;  /* NULL for a search marker */
    bool upper;
} Fo2SweepNode;

typedef struct {
    float transform[16];
    Fo2SweepNode *head[2];
    Fo2SweepNode markers[2][64];
    float offset[2], inverse_spacing[2];
    uint32_t free_pair, pair_size, pair_capacity, unknown_864, unknown_868, unknown_86c;
} Fo2Sweep;

/* The lists refer to their own markers. Keep the initialized grid at a
 * stable address. Resetting the markers discards any inserted endpoints.
 * Use finite scene coordinates and a positive half span within the signed
 * 32-bit fixed-point range, with default round-to-nearest arithmetic. */
/* Allow the runtime to supply the active floating-point rounding mode. */
void fo2_sweep_init_rounded(Fo2Sweep *grid, Fo2SweepRound round_value);
void fo2_sweep_reset_rounded(Fo2Sweep *grid, float half_span, Fo2SweepRound round_value);
typedef struct {
    int64_t rounded;
    uint32_t index;
} Fo2MarkerIndex;
Fo2MarkerIndex fo2_sweep_marker_index(int32_t position, float offset, float inverse_spacing,
                                      Fo2SweepRound round_value);

void fo2_sweep_init(Fo2Sweep *grid);
void fo2_sweep_reset_markers(Fo2Sweep *grid, float half_span);
Fo2SweepNode *fo2_sweep_marker(Fo2Sweep *grid, int axis, int32_t position);
Fo2SweepNode *fo2_sweep_find(Fo2Sweep *grid, int axis, Fo2SweepNode *hint, int32_t position);
void fo2_sweep_insert(Fo2Sweep *grid, int axis, Fo2SweepNode *hint, Fo2SweepNode *node);
void fo2_sweep_remove(Fo2Sweep *grid, int axis, Fo2SweepNode *node);

typedef struct {
    float point[3];
    int32_t center[3], extent, start, end;
} Fo2SweepRegion;

Fo2SweepRegion fo2_sweep_region(const float transform[16], const float point[3], float radius,
                                Fo2SweepRound round_value);
bool fo2_sweep_overlaps(const Fo2SweepRegion *region, const Fo2SweepBox *box);

/* Collect handles whose bounds strictly overlap a cube around the point.
 * The caller supplies space for capacity entries. */
uint32_t fo2_sweep_query(Fo2Sweep *grid, uint32_t *handles, uint32_t capacity,
                         const float point[3], float radius);

#ifdef __cplusplus
}
#endif

#endif
