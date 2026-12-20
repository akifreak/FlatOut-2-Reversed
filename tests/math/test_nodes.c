#include "vehicle/nodes.h"

#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static void place_wheel(Fo2Vehicle *car, int k, float x, float y)
{
    float *m = car->wheels[k].transform;
    memset(m, 0, 16 * sizeof *m);
    m[0] = m[5] = m[10] = m[15] = 1;
    m[12] = x;
    m[13] = y;
}

int main(void)
{
    Fo2Vehicle *car = calloc(1, sizeof *car);
    Fo2SceneNode wheel[4], axle[2], arm, link, center, spinner;
    memset(wheel, 0, sizeof wheel);
    const float anchor[3] = {1, 2, 3};
    float *world = car->body.transform;
    memset(world, 0, sizeof car->body.transform);
    world[0] = world[5] = world[10] = world[15] = 1;
    world[12] = 10;
    place_wheel(car, 0, -1, 0.25f);
    place_wheel(car, 1, 1, 0.25f);
    place_wheel(car, 2, 1, 0.5f);
    place_wheel(car, 3, -1, 0.0f);
    memset(&link, 0, sizeof link);
    link.transform[13] = 1.0f;
    car->link_ratios[0].offset = 0.25f;
    car->link_ratios[0].divisor = 0.5f;
    memset(&arm, 0, sizeof arm);
    arm.transform[13] = -0.25f;
    arm.unknown_14 = 2;
    memset(&center, 0, sizeof center);
    center.unknown_14 = 0.5f;
    memset(&spinner, 0x55, sizeof spinner);

    const Fo2VehicleNodes nodes = {
        .wheel = {&wheel[0], &wheel[1], &wheel[2], &wheel[3]},
        .axle_center = &center, .axle = {&axle[0], &axle[1]},
        .arm = {&arm}, .link = {&link}, .spinner = &spinner, .center_of_mass = anchor};
    const Fo2VehicleNodeTerms terms = fo2_vehicle_update_nodes(car, &nodes, 0x100);

    /* The center of mass moves with the car; wheel nodes copy their wheel. */
    assert(car->center_of_mass_ready && car->center_of_mass[0] == 11 && car->center_of_mass[1] == 2 &&
           car->center_of_mass[2] == 3);
    for (int k = 0; k < 4; ++k)
        assert(!memcmp(wheel[k].transform, car->wheels[k].transform, sizeof wheel[k].transform));
    /* (1 - 0.25 - 0.25) / 0.5 and (0.25 + 0.25) / 2 */
    assert(car->link_ratios[0].value == 1);
    assert(car->arm_ratios[0].value == 0.25f);
    /* Both front wheels at the same height: a level axle. */
    assert(terms.axle_dx[0] == 2);
    assert(axle[0].transform[0] == 1 && axle[0].transform[1] == 0 && axle[0].transform[13] == 0.25f);
    assert(axle[0].transform[4] == 0 && axle[0].transform[5] == 1 && axle[0].transform[10] == 1);
    /* Rear: from wheel 3 (-1, 0) to wheel 2 (1, 0.5), tilted up to the right. */
    const float c = 2 / sqrtf(4.25f), s = 0.5f / sqrtf(4.25f);
    assert(fabsf(axle[1].transform[0] - c) < 1e-6f && fabsf(axle[1].transform[1] - s) < 1e-6f);
    assert(fabsf(axle[1].transform[4] + s) < 1e-6f && fabsf(axle[1].transform[5] - c) < 1e-6f);
    assert(axle[1].transform[13] == 0.25f);
    /* The rear axle's centre at 0.25 above a node at 0, over 0.5. */
    assert(car->axle_center_ratio.value == 0.5f);
    /* timer & 0xFF == 0: the spinner is at rest, its translation untouched. */
    assert(spinner.transform[0] == 1 && spinner.transform[1] == 0 && spinner.transform[5] == 1);
    assert(spinner.transform[10] == 1 && spinner.transform[11] == 0);
    float untouched;
    memset(&untouched, 0x55, sizeof untouched);
    assert(!memcmp(&spinner.transform[12], &untouched, sizeof untouched));
    free(car);
    return 0;
}
