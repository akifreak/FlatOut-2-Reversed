#ifndef FO2_VEHICLE_HANDLING_H
#define FO2_VEHICLE_HANDLING_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Property names follow the lookups in Car_ReadHandling (0x00454C60).
 * A range stores the two tuning endpoints in file order. They can decrease.
 * The four-component properties hold two pairs, one at each endpoint. */
typedef struct { float from, to; } Fo2Range;
typedef struct { float from[2], to[2]; } Fo2PairRange;

/* One factor per group, in the order read from the tuning record. */
typedef struct {
    float rpm_limit, nitro_acceleration, nitro_storage, turbo_acceleration;
    float engine, peak_torque, engine_inertia_and_friction;
    float durability, mass, slide_control, brakes, steering;
    float suspension, rollbar, suspension_balance, transmission;
    float aerodynamics, speed_limit, subjective_handling;
} Fo2Tuning;

typedef struct {
    Fo2PairRange steer_balance_factor, steer_balance_rate;
    Fo2Range brake_power, suspension_balance;
    Fo2Range slide_balance, slide_front_reduction, slide_rear_reduction, anti_spin_reduction;
    uint32_t unknown_50;
    Fo2Range aero_drag;
    float aero_drag_location[3];
    Fo2Range downforce;
    float turn_angle_in, turn_angle_out;
    Fo2Range brake_balance, brake_torque, handbrake_torque;
    uint32_t front_traction, rear_traction;
} Fo2ChassisRanges;

typedef struct {
    float steer_balance_factor[2], steer_balance_rate[2];
    float brake_power, suspension_balance;
    float slide_balance, slide_front_reduction, slide_rear_reduction, anti_spin_reduction;
    float aero_drag, aero_drag_location[3], downforce;
    uint32_t unknown_3c;
    float turn_angle_in, turn_angle_out;
    float brake_balance, brake_torque, handbrake_torque;
    uint32_t front_traction, rear_traction;
} Fo2Chassis;

typedef struct {
    Fo2PairRange gear[7];  /* Reverse, then forward gears 1 through 6. */
    int32_t gear_count;
    Fo2Range end_ratio, clutch_engage_time, clutch_release_time, clutch_torque;
} Fo2TransmissionRanges;

typedef struct {
    float gear[7][2];
    int32_t gear_count;
    float end_ratio, clutch_engage_time, clutch_release_time, clutch_torque;
} Fo2Transmission;

typedef struct {
    uint32_t independent;
    Fo2Range min_length, max_length, rest_length, default_compression;
    Fo2Range bump_damp, rebound_damp, bumper_length, bumper_constant, bumper_restitution;
    Fo2Range rollbar_stiffness, camber_angle;
    Fo2Range camber_change_up, camber_change_down, camber_change_in, camber_change_out;
} Fo2SuspensionRanges;

typedef struct {
    uint32_t independent;
    float min_length, max_length, rest_length, default_compression;
    float bump_damp, rebound_damp, bumper_length, bumper_constant, bumper_restitution;
    float rollbar_stiffness, camber_angle;
    float camber_change_up, camber_change_down, camber_change_in, camber_change_out;
} Fo2Suspension;

typedef struct {
    Fo2Range peak_power_rpm, peak_power_kw, peak_torque_rpm, peak_torque;
    Fo2Range redline_rpm, rpm_limit, zero_power_rpm, idle_rpm;
    Fo2Range nitro_storage, nitro_acceleration, turbo_acceleration, inertia, friction;
} Fo2EngineRanges;

enum { FO2_TORQUE_SAMPLES = 128 };
typedef struct {
    float peak_power_rpm, peak_power_w, peak_torque_rpm, peak_torque;
    float redline_rpm, rpm_limit, zero_power_rpm, idle_rpm;
    float nitro_storage, nitro_acceleration, turbo_acceleration, inertia, friction;
    float relative_torque[FO2_TORQUE_SAMPLES];  /* Steps of 100 RPM, starting at zero. */
} Fo2Engine;

/* The guest stores the ranges and the results in several global buffers.
 * Keep them per car here so callers can tune multiple cars independently. */
typedef struct {
    Fo2Range mass, durability, speed_limit, subjective_handling;
    Fo2ChassisRanges chassis;
    Fo2TransmissionRanges transmission;
    Fo2EngineRanges engine;
    Fo2SuspensionRanges suspension[2];  /* Front, rear. */
} Fo2HandlingRanges;

typedef struct {
    float mass, durability, speed_limit, subjective_handling;
    Fo2Chassis chassis;
    Fo2Transmission transmission;
    Fo2Engine engine;
    Fo2Suspension suspension[2];
} Fo2Handling;

/* Interpolate the loaded properties. Factors outside [0,1] extrapolate.
 * The torque table requires nonzero peak torque and peak torque RPM,
 * with zero-power RPM below peak torque RPM. */
void fo2_tune_handling(Fo2Handling *out, const Fo2HandlingRanges *ranges, const Fo2Tuning *tuning);
void fo2_tune_chassis(Fo2Chassis *out, const Fo2ChassisRanges *ranges, const Fo2Tuning *tuning);
void fo2_tune_transmission(Fo2Transmission *out, const Fo2TransmissionRanges *ranges, float factor);
void fo2_tune_suspension(Fo2Suspension out[2], const Fo2SuspensionRanges ranges[2],
                         const Fo2Tuning *tuning);
void fo2_tune_engine(Fo2Engine *out, const Fo2EngineRanges *ranges, const Fo2Tuning *tuning);

#ifdef __cplusplus
}
#endif

#endif
