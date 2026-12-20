/* Included once per address representation. SweepLink is either a native
 * pointer or a 32-bit address. sweep_node resolves a nonzero link. */
typedef struct {
    SweepLink node, neighbor;
} SweepSearch;

/* 0x0056E480. Stop when we reach the target, cross it or run out of
 * neighbors. Keep the last neighbor examined for the caller. */
static SweepSearch sweep_find(SweepLink head, SweepLink hint, int32_t position)
{
    if (!head)
        return (SweepSearch){0};
    SweepLink node = hint ? hint : head;
    const bool backwards = sweep_node(node)->position > position;
    for (;;) {
        SweepLink neighbor = backwards ? sweep_node(node)->prev : sweep_node(node)->next;
        const int32_t current = sweep_node(node)->position;
        if (!neighbor || (backwards ? current <= position : current >= position))
            return (SweepSearch){node, neighbor};
        node = neighbor;
    }
}

/* 0x0056EFB0. Equal coordinates insert before the existing node.
 * Return the two neighbors in search order. */
static SweepSearch sweep_insert(SweepLink *head, SweepLink hint, SweepLink node)
{
    const int32_t position = sweep_node(node)->position;
    SweepLink found = sweep_find(*head, hint, position).node;
    const bool after = found && sweep_node(found)->position < position;
    SweepLink other = found ? (after ? sweep_node(found)->next : sweep_node(found)->prev) : 0;
    SweepLink prev = after ? found : other;
    SweepLink next = after ? other : found;
    sweep_node(node)->prev = prev;
    sweep_node(node)->next = next;
    if (prev)
        sweep_node(prev)->next = node;
    else
        *head = node;
    if (next)
        sweep_node(next)->prev = node;
    return (SweepSearch){found, other};
}

/* 0x0056F060. The endpoint must be linked into the specified axis. */
static void sweep_remove(SweepLink *head, SweepLink node)
{
    SweepLink prev = sweep_node(node)->prev;
    SweepLink next = sweep_node(node)->next;
    if (prev)
        sweep_node(prev)->next = next;
    else
        *head = next;
    if (next)
        sweep_node(next)->prev = prev;
    sweep_node(node)->prev = sweep_node(node)->next = 0;
}

typedef struct {
    uint32_t count;
    SweepLink last, candidate;
    bool candidate_hit;
} SweepHits;

/* Only upper endpoints in the X list can produce a hit. */
static SweepHits sweep_collect(SweepLink node, const Fo2SweepRegion *region,
                               uint32_t *handles, uint32_t capacity)
{
    SweepHits hits = {0};
    for (; node; node = sweep_node(node)->next) {
        hits.last = node;
        if (sweep_node(node)->position > region->end)
            break;
        Fo2SweepBox box;
        if (!sweep_candidate(node, &box))
            continue;
        hits.candidate = node;
        hits.candidate_hit = fo2_sweep_overlaps(region, &box);
        if (hits.candidate_hit) {
            handles[hits.count++] = box.handle;
            if (hits.count >= capacity)
                break;
        }
    }
    return hits;
}
