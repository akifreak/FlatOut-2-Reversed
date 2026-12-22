#include "physics/narrowphase.h"

#include <math.h>
#include <string.h>

/* Offsets of the frame's slots from its address (the original's esp after the
 * prologue). Several slots serve one purpose after another; the comments say
 * which. The names stop where the original only spills registers. */
enum {
    NF_COUNT = 0x0C,         /* contacts of the pair */
    NF_SPIN_SECOND = 0x10,   /* the second body's angular velocity (pointer) */
    NF_LIMIT = 0x14,         /* contacts a pair may produce */
    NF_CURSOR = 0x18,        /* where the next contact's record goes */
    NF_INDEX = 0x1C,         /* the contact being visited, then the normal speed */
    NF_TEMP = 0x20,          /* |normal speed| of the contact being visited */
    NF_FIRST = 0x24,         /* the pair's first body */
    NF_BEST = 0x28,          /* the pressing contact, then the second body's speed */
    NF_PAIR = 0x2C,          /* the pair's cursor */
    NF_WEIGHT_SECOND = 0x30, /* share of the second body (float) */
    NF_RECORD_END = 0x34,    /* the contact's record, +0x14 */
    NF_SECOND = 0x5C,        /* the pair's second body */
    NF_LEVER_SECOND_PTR = 0x60,
    NF_BEST_SPEED = 0x64,    /* the best normal speed so far (float) */
    NF_WEIGHT_FIRST = 0x68,  /* share of the first body (float) */
    NF_STRONG = 0x6C,        /* the strongest contact of a pair: velocity, point, value, ids */
    NF_STRONG_VALUE = 0x84,
    NF_STRONG_IDS = 0x88,
    NF_SPIN_FIRST = 0xA4,    /* the first body's angular velocity (pointer) */
    NF_SPEED = 0xA8,         /* the normal speed of the contact being visited (float) */
    NF_RELATIVE = 0xAC,      /* the relative velocity at the pressing contact */
    NF_LOCAL_SECOND = 0xB8,  /* the pressing contact relative to the second body */
    NF_LOCAL_FIRST = 0xC4,   /* the pressing contact relative to the first body */
    NF_JOINT_FIRST = 0xD0,   /* the record that the first body keeps (0x38 bytes) */
    NF_LEVER_FIRST_PTR = 0x11C,
    NF_LEVER_FIRST = 0x120,  /* the contact relative to each body */
    NF_LEVER_SECOND = 0x12C,
    NF_JOINT_SECOND = 0x138, /* the record that the second body keeps */
    NF_CONTACTS = 0x170      /* the contacts of the pair, 0x38 bytes each */
};

enum {
    WORLD_PAIRS_BEGIN = 0x904, WORLD_PAIRS_END = 0x908, WORLD_CONTACTS = 0x914,
    WORLD_CONTACT_COUNT = 0xF714, WORLD_STEP = 0x20724, WORLD_REDUCED = 0x20748,
    WORLD_EVENT = 0x2074C, WORLD_EVENT_LIMIT = 0x20750,
    CONTACT_BYTES = 0x38, CONTACT_CAPACITY = 0x400,
    PAIR_HITS = 0x00, PAIR_FIRST = 0x04, PAIR_SECOND = 0x10, SWEEP_BODY = 0x6C,
    BODY_POSITION = 0x30, BODY_GROUP = 0xB0, BODY_STATE = 0xB8, BODY_VELOCITY = 0xD0,
    BODY_FACTOR = 0xDC, BODY_SPIN = 0xE0, BODY_WEIGHT = 0x10C, BODY_HIT_COUNT = 0x114,
    BODY_ID = 0x11C, BODY_THRESHOLD = 0x120, BODY_RESET = 0x124, BODY_TAG = 0x128,
    BODY_CONTACTS = 0x140, BODY_ARGUMENT = 0x144, BODY_CALLBACK = 0x158,
    STATE_WATCH = 0x40, STATE_RECORDS = 0x100, STATE_CLEAR_HITS = 0x8000,
    STATE_EVENT = 0x400, STATE_ONE_SIDED = 0x4000, ONE_SIDED_TAG = 1000
};

static uint32_t word(const unsigned char *base, uint32_t address)
{
    uint32_t value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

static void set_word(unsigned char *base, uint32_t address, uint32_t value)
{
    memcpy(base + address, &value, sizeof value);
}

static uint16_t half(const unsigned char *base, uint32_t address)
{
    uint16_t value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

static void set_half(unsigned char *base, uint32_t address, uint16_t value)
{
    memcpy(base + address, &value, sizeof value);
}

static float real(const unsigned char *base, uint32_t address)
{
    float value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

static void set_real(unsigned char *base, uint32_t address, float value)
{
    memcpy(base + address, &value, sizeof value);
}

int fo2_narrow_pair_limit(int pairs, bool flag)
{
    if (flag)
        return pairs > 0x20 ? 1 : pairs > 0x10 ? 2 : 4;
    return pairs > 0x60 ? 1 : pairs > 0x30 ? 2 : pairs > 0x10 ? 4 : 8;
}

/* The original computes in the x87's double precision and rounds to a float
 * where it stores, so every sum here is a double. */

void fo2_narrow_point_velocity(unsigned char *base, uint32_t body, uint32_t contact,
                               uint32_t velocity, uint32_t lever)
{
    for (uint32_t i = 0; i < 12; i += 4)
        set_real(base, lever + i, (float)((double)real(base, contact + i) -
                                          (double)real(base, body + BODY_POSITION + i)));
    for (uint32_t i = 0; i < 12; i += 4)
        set_word(base, velocity + i, word(base, body + BODY_VELOCITY + i));
    const double wx = real(base, body + BODY_SPIN), wy = real(base, body + BODY_SPIN + 4),
                 wz = real(base, body + BODY_SPIN + 8);
    const double rx = real(base, lever), ry = real(base, lever + 4), rz = real(base, lever + 8);
    /* velocity = spin x lever + velocity */
    const double x = wy * rz - wz * ry, y = wz * rx - wx * rz, z = wx * ry - wy * rx;
    set_real(base, velocity, (float)(x + real(base, velocity)));
    set_real(base, velocity + 4, (float)(y + real(base, velocity + 4)));
    set_real(base, velocity + 8, (float)(z + real(base, velocity + 8)));
}

double fo2_narrow_normal_speed(const unsigned char *base, uint32_t contact)
{
    const double dx = (double)real(base, contact + 0x18) - (double)real(base, contact + 0x24);
    const double dy = (double)real(base, contact + 0x1C) - (double)real(base, contact + 0x28);
    const double dz = (double)real(base, contact + 0x20) - (double)real(base, contact + 0x2C);
    return (dz * real(base, contact + 0x14) + dx * real(base, contact + 0x0C)) +
           dy * real(base, contact + 0x10);
}

typedef struct {
    unsigned char *base;
    uint32_t world, frame;
    const Fo2NarrowHooks *hooks;
} Narrow;

/* A watched body (bit 0x40) is hit hard enough: its threshold is reset, the
 * other body's impact source is handed over, its group is dissolved, the watch
 * ends and its callback runs. */
static void watch_hit(const Narrow *n, uint32_t body, uint32_t other)
{
    unsigned char *base = n->base;
    set_word(base, body + BODY_THRESHOLD, word(base, body + BODY_RESET));
    n->hooks->inherit_impact(n->hooks->context, body, other);
    const uint32_t state = word(base, body + BODY_STATE);
    const uint32_t group = word(base, body + BODY_GROUP);
    set_word(base, body + BODY_STATE, state & ~(uint32_t)STATE_WATCH);
    if (group)
        n->hooks->release_group(n->hooks->context, group);
    const uint32_t callback = word(base, body + BODY_CALLBACK);
    if (callback)
        n->hooks->body_callback(n->hooks->context, callback, word(base, n->world + WORLD_STEP),
                                word(base, body + BODY_ARGUMENT));
}

/* The share of the impulse the bodies take, from the speeds of the pressing
 * contact along the normal. */
typedef struct {
    float first, second;
} Shares;

Shares fo2_narrow_shares(double second_speed, double first_speed, float relative)
{
    Shares s;
    if (second_speed <= 0.0) {
        s.first = 0.0f;
        s.second = 2.0f;
    } else if (first_speed <= 0.0) {
        s.first = 2.0f;
        s.second = 0.0f;
    } else {
        s.first = (float)(2.0 * ((double)(float)second_speed / fabs((double)relative)));
        s.second = (float)(2.0 - (double)s.first);
    }
    return s;
}

/* A vector in the frame of a body: each component is the dot product of the
 * vector with a row of the body's matrix (rows of 16 bytes), summed in the
 * original's order. The two pointers are kept in the frame's scratch slots. */
static void to_body_frame(const Narrow *n, uint32_t body, uint32_t source, uint32_t destination)
{
    unsigned char *base = n->base;
    set_word(base, n->frame + NF_COUNT, destination);
    set_word(base, n->frame + NF_SPIN_SECOND, source);
    const double v0 = real(base, source), v1 = real(base, source + 4), v2 = real(base, source + 8);
    for (uint32_t i = 0; i < 3; ++i) {
        const uint32_t row = body + 16u * i;
        const double sum = (v0 * real(base, row) + v1 * real(base, row + 4)) +
                           v2 * real(base, row + 8);
        set_real(base, destination + 4 * i, (float)sum);
    }
}

/* The record that a body keeps of the pressing contact (0x38 bytes): the point
 * and the normal in the body's frame, the change of velocity, the impulse, the
 * body's share, the body and the other one. The second body sees the normal
 * and the change of velocity reversed. The record goes to the end of the
 * vector at +0x140 of the body (a begin, a cursor and an end). */
static void keep_contact(const Narrow *n, uint32_t body, uint32_t other, uint32_t record,
                         uint32_t local_point, uint32_t share_slot, bool second, uint32_t contact,
                         double ratio)
{
    unsigned char *base = n->base;
    const uint32_t f = n->frame;
    for (uint32_t i = 0; i < 12; i += 4)
        set_real(base, local_point + i, (float)((double)real(base, contact + i) -
                                                (double)real(base, body + BODY_POSITION + i)));
    to_body_frame(n, body, local_point, record);
    to_body_frame(n, body, word(base, f + NF_TEMP), record + 0xC);
    const uint32_t sign = second ? 0x80000000u : 0u;
    for (uint32_t i = 0; i < 12; i += 4) {
        set_word(base, record + 0xC + i, word(base, record + 0xC + i) ^ sign);
        set_word(base, record + 0x18 + i, word(base, f + NF_RELATIVE + i) ^ sign);
    }
    set_real(base, record + 0x24, (float)-(ratio * (double)real(base, f + NF_INDEX)));
    set_word(base, record + 0x28, word(base, f + share_slot));
    set_half(base, record + 0x2C, 0);
    set_word(base, record + 0x30, body);
    set_word(base, record + 0x34, other);
    const uint32_t vector = word(base, body + BODY_CONTACTS);
    const uint32_t end = word(base, vector + 4);
    set_word(base, vector + 4, end + CONTACT_BYTES);
    if (end)
        n->hooks->copy_record(n->hooks->context, end, record);
}

static bool has_room(const unsigned char *base, uint32_t body)
{
    const uint32_t vector = word(base, body + BODY_CONTACTS);
    return word(base, vector + 4) != word(base, vector + 8);
}

/* The contact with the most negative normal speed of a pair is remembered by
 * each body that asks for records (bit 0x100), unless that body is one-sided
 * (bit 0x4000) and the other's tag is not 1000. */
static void keep_pressing_contact(const Narrow *n, uint32_t a, uint32_t b, uint32_t a_state,
                                  uint32_t contact)
{
    unsigned char *base = n->base;
    const uint32_t f = n->frame;
    set_word(base, f + NF_RECORD_END, contact);
    set_word(base, f + NF_TEMP, contact + 0xC);
    for (uint32_t i = 0; i < 12; i += 4)
        set_real(base, f + NF_RELATIVE + i, (float)((double)real(base, contact + 0x18 + i) -
                                                    (double)real(base, contact + 0x24 + i)));
    const double n0 = real(base, contact + 0x0C), n1 = real(base, contact + 0x10),
                 n2 = real(base, contact + 0x14);
    const double speed = ((double)real(base, f + NF_RELATIVE + 8) * n2 +
                          (double)real(base, f + NF_RELATIVE + 4) * n1) +
                         (double)real(base, f + NF_RELATIVE) * n0;
    set_real(base, f + NF_INDEX, (float)speed);
    const double second_speed = ((double)real(base, contact + 0x2C) * n2 +
                                 (double)real(base, contact + 0x28) * n1) +
                                (double)real(base, contact + 0x24) * n0;
    set_real(base, f + NF_BEST, (float)second_speed);
    const double first_speed = -(((double)real(base, contact + 0x20) * n2 +
                                  (double)real(base, contact + 0x1C) * n1) +
                                 n0 * real(base, contact + 0x18));
    const Shares shares = fo2_narrow_shares(second_speed, first_speed, (float)speed);
    set_real(base, f + NF_WEIGHT_FIRST, shares.first);
    set_real(base, f + NF_WEIGHT_SECOND, shares.second);

    const double product = (double)real(base, b + BODY_WEIGHT) * real(base, a + BODY_WEIGHT);
    const double sum = (double)real(base, b + BODY_WEIGHT) + real(base, a + BODY_WEIGHT);
    const double ratio = sum == 0.0 ? product : product / sum;

    if ((a_state & STATE_RECORDS) && has_room(base, a) &&
        (!(a_state & STATE_ONE_SIDED) || word(base, b + BODY_TAG) == ONE_SIDED_TAG))
        keep_contact(n, a, b, f + NF_JOINT_FIRST, f + NF_LOCAL_FIRST, NF_WEIGHT_FIRST, false,
                     contact, ratio);
    const uint32_t b_state = word(base, b + BODY_STATE);
    if ((b_state & STATE_RECORDS) && has_room(base, b) &&
        (!(b_state & STATE_ONE_SIDED) || word(base, a + BODY_TAG) == ONE_SIDED_TAG))
        keep_contact(n, b, a, f + NF_JOINT_SECOND, f + NF_LOCAL_SECOND, NF_WEIGHT_SECOND, true,
                     contact, ratio);
}

/* The kernel for every contact of a pair: the velocities of both bodies at the
 * point, the relative speed along the normal, the watched bodies, then the
 * strongest and the pressing contacts and the joint of the contact. */
static void visit_contacts(const Narrow *n, uint32_t a, uint32_t b, int count)
{
    unsigned char *base = n->base;
    const uint32_t f = n->frame;
    set_word(base, f + NF_SPIN_FIRST, a + BODY_SPIN);
    set_word(base, f + NF_LEVER_FIRST_PTR, f + NF_LEVER_FIRST);
    set_word(base, f + NF_SPIN_SECOND, b + BODY_SPIN);
    set_word(base, f + NF_LEVER_SECOND_PTR, f + NF_LEVER_SECOND);
    set_word(base, f + NF_RECORD_END, word(base, f + NF_CURSOR) + 0x14);
    for (int i = 0; i < count; ++i) {
        const uint32_t contact = f + NF_CONTACTS + CONTACT_BYTES * (uint32_t)i;
        fo2_narrow_point_velocity(base, a, contact, contact + 0x18, f + NF_LEVER_FIRST);
        fo2_narrow_point_velocity(base, b, contact, contact + 0x24, f + NF_LEVER_SECOND);
        const double speed = fo2_narrow_normal_speed(base, contact);
        set_real(base, f + NF_SPEED, (float)speed);
        set_real(base, f + NF_TEMP, (float)fabs(speed));
        const double n0 = real(base, contact + 0x0C), n1 = real(base, contact + 0x10),
                     n2 = real(base, contact + 0x14);

        if (word(base, a + BODY_STATE) & STATE_WATCH) {
            const double along = ((double)real(base, contact + 0x10) * real(base, contact + 0x28) +
                                  (double)real(base, contact + 0x24) * n0) +
                                 (double)real(base, contact + 0x2C) * n2;
            const double value = along * real(base, b + BODY_WEIGHT) * real(base, a + BODY_FACTOR);
            if (value > (double)real(base, a + BODY_THRESHOLD))
                watch_hit(n, a, b);
        }
        if (word(base, b + BODY_STATE) & STATE_WATCH) {
            const double along = ((double)real(base, contact + 0x20) * n2 +
                                  (double)real(base, contact + 0x18) * n0) +
                                 (double)real(base, contact + 0x1C) * n1;
            const double value = -(along * real(base, a + BODY_WEIGHT) * real(base, b + BODY_FACTOR));
            if (value > (double)real(base, b + BODY_THRESHOLD))
                watch_hit(n, b, a);
        }

        const float strength = real(base, f + NF_TEMP);
        if (strength > 0.01f) {
            const float signed_speed = real(base, f + NF_SPEED);
            if (signed_speed < real(base, f + NF_BEST_SPEED)) {
                set_real(base, f + NF_BEST_SPEED, signed_speed);
                set_word(base, f + NF_BEST, (uint32_t)i);
            }
            if (strength > real(base, f + NF_STRONG_VALUE)) {
                for (uint32_t k = 0; k < 12; k += 4) {
                    set_word(base, f + NF_STRONG + k, word(base, contact + 0x18 + k));
                    set_word(base, f + NF_STRONG + 12 + k, word(base, contact + k));
                }
                set_real(base, f + NF_STRONG_VALUE, strength);
            }
            if ((int32_t)word(base, n->world + WORLD_CONTACT_COUNT) < CONTACT_CAPACITY) {
                const uint32_t cursor = word(base, f + NF_CURSOR);
                memcpy(base + cursor, base + contact, CONTACT_BYTES);
                n->hooks->add_joint(n->hooks->context, n->world, a, b, cursor, 0);
                set_word(base, n->world + WORLD_CONTACT_COUNT,
                         word(base, n->world + WORLD_CONTACT_COUNT) + 1);
                set_word(base, f + NF_CURSOR, cursor + CONTACT_BYTES);
                set_word(base, f + NF_RECORD_END, word(base, f + NF_RECORD_END) + CONTACT_BYTES);
            }
        }
        set_word(base, f + NF_INDEX, (uint32_t)i + 1);
    }
}

/* After the contacts of a pair: the bodies that reset their hit count on
 * contact, and the strongest contact for the world's event function when a
 * body has asked for events (bit 0x400). */
static void finish_pair(const Narrow *n, uint32_t a, uint32_t b)
{
    unsigned char *base = n->base;
    const uint32_t f = n->frame;
    if (word(base, a + BODY_STATE) & STATE_CLEAR_HITS)
        set_half(base, b + BODY_HIT_COUNT, 0);
    const uint32_t b_state = word(base, b + BODY_STATE);
    if (b_state & STATE_CLEAR_HITS)
        set_half(base, a + BODY_HIT_COUNT, 0);
    const uint32_t event = word(base, n->world + WORLD_EVENT);
    if (event && real(base, f + NF_STRONG_VALUE) >= real(base, n->world + WORLD_EVENT_LIMIT) &&
        ((word(base, a + BODY_STATE) & STATE_EVENT) || (b_state & STATE_EVENT))) {
        set_half(base, f + NF_STRONG_IDS, half(base, a + BODY_ID));
        set_half(base, f + NF_STRONG_IDS + 2, half(base, b + BODY_ID));
        n->hooks->event(n->hooks->context, event, f + NF_STRONG);
    }
}

static void visit_pair(const Narrow *n, int limit)
{
    unsigned char *base = n->base;
    const uint32_t f = n->frame;
    const uint32_t pair = word(base, word(base, f + NF_PAIR));
    set_word(base, pair + PAIR_HITS, 0);
    const uint32_t a = word(base, (word(base, pair + PAIR_FIRST) & ~1u) + SWEEP_BODY);
    const uint32_t b = word(base, (word(base, pair + PAIR_SECOND) & ~1u) + SWEEP_BODY);
    set_word(base, f + NF_FIRST, a);
    set_word(base, f + NF_SECOND, b);
    set_word(base, f + NF_STRONG_VALUE, 0);
    const int count = n->hooks->collide_pair(n->hooks->context, n->world, a, b, f + NF_CONTACTS,
                                             limit);
    set_word(base, f + NF_COUNT, (uint32_t)count);
    set_word(base, f + NF_BEST, 0xFFFFFFFFu);
    set_real(base, f + NF_BEST_SPEED, -0.01f);
    set_word(base, f + NF_INDEX, 0);
    if (count > 0) {
        visit_contacts(n, a, b, count);
        const int best = (int32_t)word(base, f + NF_BEST);
        const uint32_t a_state = word(base, a + BODY_STATE);
        if (best != -1 && ((a_state | word(base, b + BODY_STATE)) & STATE_RECORDS))
            keep_pressing_contact(n, a, b, a_state, f + NF_CONTACTS + CONTACT_BYTES * (uint32_t)best);
    }
    finish_pair(n, a, b);
}

void fo2_narrowphase(unsigned char *base, uint32_t world, uint32_t frame,
                     const Fo2NarrowHooks *hooks)
{
    const Narrow n = {base, world, frame, hooks};
    const int pairs = (int32_t)(word(base, world + WORLD_PAIRS_END) -
                                word(base, world + WORLD_PAIRS_BEGIN)) >> 2;
    const int limit = fo2_narrow_pair_limit(pairs, base[world + WORLD_REDUCED] & 1);
    set_word(base, frame + NF_LIMIT, (uint32_t)limit);
    set_word(base, frame + NF_CURSOR,
             world + WORLD_CONTACTS + word(base, world + WORLD_CONTACT_COUNT) * CONTACT_BYTES);
    uint32_t pair = word(base, world + WORLD_PAIRS_BEGIN);
    set_word(base, frame + NF_PAIR, pair);
    if (pair == word(base, world + WORLD_PAIRS_END))
        return;
    do {
        visit_pair(&n, limit);
        pair = word(base, frame + NF_PAIR) + 4;
        set_word(base, frame + NF_PAIR, pair);
    } while (pair != word(base, world + WORLD_PAIRS_END));
}
