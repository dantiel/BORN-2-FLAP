#ifndef BORN2FLAP_MATH_H
#define BORN2FLAP_MATH_H

#include <stdint.h>

#if defined(_WIN32)
#  define B2F_API __declspec(dllexport)
#else
#  define B2F_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define B2F_MATH_ABI_VERSION 33u

typedef struct B2F_MathContext B2F_MathContext;

typedef struct B2F_MassProperties {
    double total_mass_kg, fuselage_mass_kg, wing_mass_kg, tail_mass_kg;
    double dry_inertia_kg_m2[3];
} B2F_MassProperties;
B2F_API int32_t b2f_math_get_mass_properties(B2F_MathContext*, double cg_x_m, B2F_MassProperties*);


typedef struct B2F_VehicleInput {
    double delta_time_s;
    double linear_velocity_m_s[3];
    double angular_velocity_rad_s[3];
    double throttle;
    double roll;
    double pitch;
    double yaw;
} B2F_VehicleInput;

typedef struct B2F_VehicleOutput {
    double force_n[3];
    double moment_n_m[3];
    double mechanical_power_w;
    double maximum_separation;
    int32_t first_stalled_element;
    uint32_t flags;
} B2F_VehicleOutput;

B2F_API uint32_t b2f_math_abi_version(void);
B2F_API int32_t b2f_math_runtime_init(void);
B2F_API void b2f_math_runtime_shutdown(void);
B2F_API B2F_MathContext* b2f_math_create_default_vehicle(void);
B2F_API void b2f_math_destroy_vehicle(B2F_MathContext* context);
B2F_API int32_t b2f_math_step_vehicle(
    B2F_MathContext* context,
    const B2F_VehicleInput* input,
    B2F_VehicleOutput* output);

/* ── Firmware-emulation ABI (logical channels, selectable components) ──
 *
 * These functions run the mixer derived from PteronautOS, extended with
 * aerodynamic glide controls and opposite aileron stroke timing:
 * pilot sticks → firmware mixer → servo actuator (struggling against the
 * aerodynamic hinge torque) → wing aerodynamics, all closed-loop. Input is
 * logical channels (not raw CRSF): throttle 0..1, roll/pitch/yaw -1..1.
 */

typedef struct B2F_PilotInput {
    double throttle;      /* 0..1 flap throttle (glide below firmware threshold) */
    double roll;          /* -1..1 aileron */
    double pitch;         /* -1..1 elevator */
    double yaw;           /* -1..1 rudder */
    double speed_mod;     /* 0..1 flapping speed modifier (base frequency) */
    double phase_mod;     /* 0..1 front<->back phase-shift modifier (four-wing; neutral 0.5) */
    double throttle_mode; /* 0 = independent, 1 = coupled */
} B2F_PilotInput;

typedef struct B2F_BodyState {
    double delta_time_s;
    double linear_velocity_m_s[3];
    double angular_velocity_rad_s[3];
    double ground_clearance_m;   /* body-origin height above the surface below [m] (ABI v11) */
    double roll_inertia_kg_m2;  /* positive dry locked-wing host inertia (ABI v12); required */
    double body_up_body_frame[3]; /* world-up unit vector in the BODY frame (ABI v13),
                                   * strip height and gravity/added-air coupling (g=9.81).
                                   * Set all three to zero in a gravity-free world. */
} B2F_BodyState;

typedef struct B2F_FirmwareConfig {
    double servo_no_load_speed_deg_s;  /* 0 = default (857) */
    double servo_stall_torque_nm;      /* 0 = default (2.0) */
    double servo_backdrive_deg_s_nm;   /* 0 = default (20) */
    double battery_voltage;            /* 0 = default (7.4) */
    double battery_resistance_ohm;     /* 0 = default (0.05) */
    double battery_capacity_ah;        /* 0 = default (0.35) */
} B2F_FirmwareConfig;

typedef struct B2F_FirmwareOutput {
    /* Body axes are X forward, Y right, Z up. Angular rates and moments
     * use the component cross product r x F, as in the host integrator.
     * From level, +Mx raises the right wing, +My lowers the nose, and +Mz
     * turns the nose right. Host-equivalent loads use the configured dry mass/tensor. With a mass
     * frame, subtract cg cross get_external_force() from moment_n_m to obtain
     * the torque at the host CG. Surface diagnostics remain raw aero loads. */
    double force_n[3];
    double moment_n_m[3];
    double mechanical_power_w;
    double maximum_separation;
    double left_flap_deg;    /* actual left wing flap deviation */
    double right_flap_deg;   /* actual right wing flap deviation */
    double back_left_flap_deg;  /* back-left wing flap deviation (four-wing; 0 on a two-wing bird) */
    double back_right_flap_deg; /* back-right wing flap deviation (four-wing; 0 on a two-wing bird) */
    double battery_soc;      /* 0..1 */
    double phase_envelope;   /* ONDAS phase-envelope sup-mean (deg) */
    double phase_coverage;   /* ONDAS phase-bin coverage 0..1 */
    double phase_error;      /* ONDAS phase-lock error δ [rad] (resonance) */
    double k_gain_mod;       /* ONDAS phase-advance demand (1.0 = nominal) */
    double flap_hz;          /* commanded flap cadence [Hz] (servo-capped), 0 in glide */
    uint32_t flags;          /* bit 0 = is_flapping */
} B2F_FirmwareOutput;

B2F_API B2F_MathContext* b2f_math_create_firmware_vehicle(
    const B2F_FirmwareConfig* config);
B2F_API void b2f_math_destroy_firmware_vehicle(B2F_MathContext* context);
B2F_API int32_t b2f_math_step_firmware_vehicle(
    B2F_MathContext* context,
    const B2F_PilotInput* pilot,
    const B2F_BodyState* body,
    B2F_FirmwareOutput* output);

/* ONDAS stabilized-mode controls (ABI v4). Toggle the phase-lock master switch
 * and inject the environmental wind phase noise η [rad/s] the resonance layer
 * is designed to counter. Setters are per-context and take effect next step. */
B2F_API int32_t b2f_math_set_stabilization(B2F_MathContext* context, uint32_t enabled);
B2F_API int32_t b2f_math_set_wind_phase_noise(B2F_MathContext* context, double noise_rad_s);

/* Live tuning profile (ABI v5). The in-game hangar edits servo, battery and
 * the exposed controller knobs; the host sends a complete profile and the
 * MathCore swaps them into the running context in place (loop state kept). */
typedef struct B2F_TuningConfig {
    double servo_no_load_speed_deg_s;
    double servo_stall_torque_nm;
    double servo_backdrive_deg_s_nm;
    double battery_voltage;
    double battery_resistance_ohm;
    double battery_capacity_ah;
    double battery_c_rating;      /* continuous discharge rating (C), e.g. 30 (ABI v14) */
    double battery_burst_c_rating; /* burst discharge rating (C), e.g. 60 = momentarily double (ABI v14) */
    double flap_base_freq_dhz;   /* 10..200 */
    double tail_elevator_angle_deg; /* physical tail mounting incidence, -15..+15 degrees */
    double glide_angle_deg;      /* -15..+15 */
    double stroke_ferocity;      /* 0..100 */
    double aileron_scale;        /* 0..100 */
    double elevator_scale;       /* 0..100 */
    double flap_centre_deg;      /* flap stroke centre trim (dihedral), like tail elevator, -15..+15 (ABI v7, renamed) */
    double body_mass_kg;         /* airframe mass, scales the wing planform (ABI v8) */
    double vertical_mount_angle_deg; /* real wing mount incidence (nose-up +), -15..+15 (ABI v14) */
    double return_ferocity;      /* upstroke/return ferocity, 0..100 (ABI v15) */
    double yaw_scale;            /* rudder amplitude differential (YAW SCALE), 0..100 (ABI v18) */
    double stroke_skew_percent;  /* downstroke centre-skew, -100..+100 (ABI v19) */
    double return_skew_percent;  /* upstroke centre-skew, -100..+100 (ABI v19) */
    /* ── PteronautOS waveform mixer (ABI v20) ─────────────────────────────── */
    double shape_mix_percent;    /* square↔pyramidal stroke transmute, 0..100 */
    double throttle_thrust_shape_mix_percent; /* throttle→dwell+centre-skew reshaping, 0..100 */
    double throttle_thrust_expo_percent;      /* throttle thrust exponential, -100..+100 */
    double aileron_skew_mix_percent;          /* aileron→L/R stroke timing skew, 0..100 */
    double throttle_skew_rate_mix_percent;    /* throttle slew→stroke skew rate feedback, 0..100 */
    double aileron_skew_rate_mix_percent;     /* aileron slew→L/R skew rate feedback, 0..100 */
    double elevator_ferocity_mix_percent;     /* elevator→stroke/return ferocity asymmetry, 0..100 */
    /* ── Four-wing (two wing-pair) mixer knobs (ABI v32) ────────────────── */
    double phase_shift_deg;       /* front↔back wing-beat phase shift [deg], back leads when + */
    double back_stroke_scale;     /* back-pair stroke amplitude as % of front [0..100] */
    double back_centre_deg;       /* back-pair flap centre trim [deg] */
    double back_aileron_scale;    /* back-pair share of aileron differential [0..100] */
} B2F_TuningConfig;

B2F_API int32_t b2f_math_reconfigure_firmware_vehicle(
    B2F_MathContext* context,
    const B2F_TuningConfig* config);
/* Select the bird's physical model (wing outline + carbon-rod spar inventory)
 * by id. This is the per-model configuration hook: a second bird is a new model
 * id registered in the math core, not a code change. Model 0 is the kestrel
 * (0.55 m half-span); unknown ids fall back to the kestrel. Additive ABI v13
 * extension — older hosts simply never call it. */
B2F_API int32_t b2f_math_set_wing_model(B2F_MathContext* context, uint32_t model_id);
/* Dry mass of a model by id [kg]. The host reads this to set its Chaos body
 * mass, so per-model mass lives in the math core's model config, never as a
 * host-side constant. Additive ABI v13 extension. */
B2F_API double b2f_math_get_model_mass_kg(uint32_t model_id);
/* ── Model-format ABI (additive v20) ───────────────────────────────────────
 * A Born2Flap model is data, not code. b2f_math_load_model() parses a
 * .b2f-model manifest (JSON text) and registers the bird in the runtime
 * catalog by its `name`; b2f_math_set_wing_model_by_name() then selects it.
 * The count/name pair enumerates the catalog (built-ins + loaded). These are
 * the exchange/custom-model entry points; the id-based dispatch above remains
 * for backward compatibility. Older hosts simply never call these. */
B2F_API int32_t b2f_math_load_model(const char* manifest_json);
B2F_API int32_t b2f_math_set_wing_model_by_name(B2F_MathContext* context, const char* name);
B2F_API uint32_t b2f_math_get_model_count(void);
/* Writes the NUL-terminated name of catalog model `index` into `buffer`
 * (capacity `buffer_size` bytes). Returns 1 on success, 0 on out-of-range or
 * an undersized buffer. */
B2F_API int32_t b2f_math_get_model_name(uint32_t index, char* buffer, uint32_t buffer_size);
/* ── Propulsion ABI (additive v23) ───────────────────────────────────────
 * A gearbox is a DISTINCT propulsion drive, not a servo rename: one motor
 * crank flaps both wings at a fixed amplitude/dihedral with tail-only control.
 * b2f_math_set_propulsion() swaps the drive type on the running context.
 *   propulsion_type: 0 = servo pair, 1 = gearbox.
 *   motor_config: 6 doubles [no_load_rotor_deg_s, stall_torque_nm,
 *                 stall_current_a, rotor_inertia, reference_voltage,
 *                 gear_ratio]; 0 = use the default motor. May be NULL for
 *                 defaults. The gear ratio maps rotor -> crank space
 *                 (crank = rotor / ratio; torque and inertia reflect through
 *                 ratio and ratio² respectively).
 *   gearbox_amplitude_deg / gearbox_dihedral_deg: fixed stroke geometry.
 *   gearbox_elevon_v_deg: split-elevon V-angle (dihedral +, anhedral -),
 *     the tail cant used by tail-only control (gearbox only).
 * Returns 1 on success. */
B2F_API int32_t b2f_math_set_propulsion(
    B2F_MathContext* context,
    uint32_t propulsion_type,
    const double* motor_config,
    double gearbox_amplitude_deg,
    double gearbox_dihedral_deg,
    double gearbox_elevon_v_deg);
/* Gearbox split-elevon deflection (additive ABI v24). Writes two doubles
 * [common_incidence_deg, differential_deg] — the tail-only control the solver
 * derived from pitch/roll/yaw stick. Returns 1 on success, 0 on failure. */
B2F_API int32_t b2f_math_get_gearbox_elevons(B2F_MathContext* context, double* out2);
/* Split-elevon V-tail mix weights (additive ABI v34). Each signed weight
 * [-100..100] scales how much of its stick channel feeds the inverted-V
 * ruddervator: aileron (roll) and rudder (yaw) feed the differential, elevator
 * (pitch) feeds the common incidence. Returns 1 on success. */
B2F_API int32_t b2f_math_set_vtail_mix(
    B2F_MathContext* context,
    double aileron_mix,
    double elevator_mix,
    double rudder_mix);
/* Articulated wrist fold (additive ABI v26). b2f_math_set_articulation enables
 * the fold DOF and sets its wrist torsional spring stiffness [N·m/rad], max
 * fold clamp [deg], and engagement flap angle [deg] (negated: fold begins at
 * flapDeg = -engageDeg). b2f_math_get_articulation reads the solved fold angles
 * [left_deg, right_deg] (droop positive) for the host to render the wrist. */
B2F_API int32_t b2f_math_set_articulation(
    B2F_MathContext* context, uint32_t enabled, double spring_k, double max_fold_deg, double engage_deg);
B2F_API int32_t b2f_math_get_articulation(B2F_MathContext* context, double* out2);
/* Solver addon list of catalog model `index` (comma-joined, NUL-terminated),
 * written into `buffer` (capacity `buffer_size` bytes). The host reads this to
 * decide which flight-desk tabs/features apply (e.g. "gearbox" swaps the servo
 * tab for a motor tab). Returns 1 on success, 0 on out-of-range/undersized. */
B2F_API int32_t b2f_math_get_model_solvers(uint32_t index, char* buffer, uint32_t buffer_size);
/* Optional, read-only ABI v4 extension. No changes to existing output layouts.
 * Root-to-tip strip midpoints, left then right in separate caller-owned arrays.
 * Returns station count, or 0 for invalid arguments/insufficient capacity or an
 * unsupported backend. Does not advance or mutate the simulation. */
#define B2F_WING_STATIONS 16u
typedef struct B2F_WingSection {
    double span_fraction;
    double chord_m;
    double bend_m;            /* displacement along the undeformed flap normal */
    double twist_geo_rad;     /* geometric incidence (washout), nose-up + */
    double twist_elastic_rad; /* load-driven aeroelastic torsion, nose-up + */
    double camber;            /* signed membrane height / local chord */
} B2F_WingSection;
B2F_API int32_t b2f_math_get_wing_shape(B2F_MathContext* context,
    uint32_t capacity, B2F_WingSection* left, B2F_WingSection* right);

/* 2D point-to-point tension membrane: chordwise x spanwise deflection grid.
 * Grid is row-major (span outer, chord inner): index = span*B2F_MEMBRANE_CHORD
 * + chord, length B2F_MEMBRANE_CHORD * strip_count per wing, in metres.
 * reflex_m is the leg-driven trailing-edge reflex per station (nullable = 0). */
#define B2F_MEMBRANE_CHORD 9u
B2F_API int32_t b2f_math_get_wing_membrane(B2F_MathContext* context,
    uint32_t capacity, double* left, double* right,
    const double* left_reflex_m, const double* right_reflex_m);
/* Built-in camber additions as fractions of chord, each in [-0.01,0.01].
 * Default +0.0025 per wing. Affects lift, pitching moment and physical shape.
 * Additive API: B2F_TuningConfig and ABI-21 struct layouts are unchanged. */
B2F_API int32_t b2f_math_set_wing_camber_bias(B2F_MathContext* context,
    double left_fraction, double right_fraction);
/* Per-strip aerodynamic force magnitude [N], left then right in separate
 * caller-owned arrays (ABI v9). Root-to-tip midpoints. Returns station count,
 * or 0 on invalid arguments/insufficient capacity. Read-only; does not advance
 * or mutate the simulation. This is the audio flutter/whoosh drive: the sound
 * of a flapping wing is the force each strip exerts on the air, not a clock. */
B2F_API int32_t b2f_math_get_wing_forces(B2F_MathContext* context,
    uint32_t capacity, double* left, double* right);
/* Additive ABI-16 extension. SI/body coordinates. The first five vectors are
 * from the last force evaluation; diagnostic direction uses the next body basis.
 * field_displacement_m is reserved and zero: no positional support spring.
 * No world-up/attitude target exists. */
typedef struct B2F_WingField {
    double position_m[3];
    double normal[3];
    double lift_n[3];
    double pressure_n[3];
    double air_velocity_m_s[3];
    double field_displacement_m[3];
    double field_direction[3];
} B2F_WingField;
B2F_API int32_t b2f_math_get_wing_fields(B2F_MathContext* context,
    uint32_t capacity, B2F_WingField* left, B2F_WingField* right);
/* Back wing pair (four-wing ornithopters) strip fields, identical layout to
 * b2f_math_get_wing_fields. Read-only; the host gates this on the dune model.
 * Additive: no struct-layout change. */
B2F_API int32_t b2f_math_get_back_wing_fields(B2F_MathContext* context,
    uint32_t capacity, B2F_WingField* left, B2F_WingField* right);
/* Additive diagnostic API; preserves the existing field layout. Last solved
 * aerodynamic loads, SI/body frame. Moment is about the body origin and includes
 * r cross force plus section pitching couple, before internal inertial recoil.
 * Thrust is the signed body-forward component of force, not an extra force. */
typedef struct B2F_WingLoads {
    double force_n[3];
    double drag_n[3];
    double moment_nm[3];
} B2F_WingLoads;
/* Read-only last substep roll equation ledger, eight doubles in N m:
 * external, gravity, bias, body inertia, hinge inertia, other inertia,
 * left motor torque, right motor torque. No effect on dynamics. */
B2F_API int32_t b2f_math_get_roll_balance(B2F_MathContext* context, double* eight_values);
B2F_API int32_t b2f_math_get_wing_loads(B2F_MathContext* context,
    uint32_t capacity, B2F_WingLoads* left, B2F_WingLoads* right);
/* Actual common tail incidence, degrees nose-up. Read-only ABI-16 extension. */
B2F_API int32_t b2f_math_get_tail_incidence(B2F_MathContext* context, double* degrees);
/* Fuselage shoulder-hinge pendulum: [0] hang angle (fuselage roll RELATIVE to
 * the wing plane) [rad], [1] its rate [rad/s]. The fuselage is always hung
 * from the wing plane, so the host renders the fuselage/tail mesh rotated by
 * about the body X axis. Additive ABI-20-compatible extension; returns 1,
 * or 0 without writes on invalid input. */
B2F_API int32_t b2f_math_get_hang_state(B2F_MathContext* context, double* angle_rate);

/* Flexible manta tail (bird model 6) first-bend-mode shape. Static per model —
 * the host may read it once and cache it. `stations_m[i]` is the spanwise
 * distance from the tail root [m] and `shape[i]` the normalized mode φ there
 * (0 at the root, 1 at the tip). The membrane deflects w(s) = q · φ(s) along
 * the +Z local normal (q from b2f_math_get_tail_bend). Both arrays receive
 * B2F_TAIL_BEND_STATIONS doubles. */
#define B2F_TAIL_BEND_STATIONS 33
B2F_API int32_t b2f_math_get_tail_bend_shape(B2F_MathContext* context,
    double* stations_m, double* shape);
/* Flexible manta tail tip deflection q [m] and rate v [m/s]. Read-only. */
B2F_API int32_t b2f_math_get_tail_bend(B2F_MathContext* context, double* q_v);

/* Maximum number of solved tail-membrane patches returned by
 * b2f_math_get_tail_fields. The actual count varies per model: the kestrel fan
 * has 18 patches, the aether-manta tail membrane 108. The function writes at
 * most `capacity` patches and returns the count actually written (0 on fail). */
#define B2F_TAIL_PATCHES 128
/* Last solved sum of surface forces, body frame, N; three doubles.
 * Use this when shifting the aerodynamic moment to the CG, not the host force
 * which also includes added-mass, gravity correction and inertial recoil.
 * Read-only ABI-17 extension; returns 1, or 0 without writes on invalid input. */
B2F_API int32_t b2f_math_get_external_force(B2F_MathContext* context, double* force_n);
/* Enable coupled translation/rotation/hinges with CG x [m] and dry inertias [kg m2].
 * Roll inertia remains supplied in BodyState. Linear velocity is at the body
 * origin; this hook accounts for the CG while evaluating all trial velocities.
 * Without it the legacy prescribed-motion fixture path remains available.
 * Returns 0 without mutation for nonfinite/invalid values; 1 on success. */
B2F_API int32_t b2f_math_set_mass_frame(B2F_MathContext* context, double cg_x_m,
    double pitch_inertia_kg_m2, double yaw_inertia_kg_m2);
/* Tune the coupled Newton solve's accuracy/effort trade-off (ABI v28).
 * `tolerance` is the residual max-abs norm threshold in physical units
 * (e.g. 1e-7 maximum accuracy, 1e-5 balanced, 1e-4 fast) and `max_iterations`
 * the Newton iteration budget (default 20). Invalidates the cached tangent so
 * the new accuracy applies on the next step. Returns 0 for invalid values. */
B2F_API int32_t b2f_math_set_solver_quality(B2F_MathContext* context,
    double tolerance, int32_t max_iterations);
/* Set the free-wake resolution (ABI v29). `shed_hz` is the vortex-loop
 * emission rate (60 = baseline, 15-20 = mobile/coarse, 120 = fine) and
 * `lifespan` the seconds a loop survives before age truncation (1.0 =
 * baseline, 0.5 = coarse). Lowering either coarsens the near wake: it is
 * a physically-motivated resolution lever (the near wake dominates the
 * induced field), decoupled from the solver rate. Returns 0 for invalid
 * values (shed_hz outside [1,480] or lifespan outside [0.05,10]). */
B2F_API int32_t b2f_math_set_wake_resolution(B2F_MathContext* context,
    double shed_hz, double lifespan);
/* Set the active spanwise strip resolution (ABI v30). `n` is the number of
 * solver strips per wing (4..16; 16 = full). Lower n cuts the dominant
 * per-strip aero cost roughly linearly (16->8 ~ -50% Newton cost); inboard
 * strips are kept (root->tip) so the spanwise distribution stays
 * representative. Rebuilds the wing's station + elastic tables and re-inits
 * strip memory. Returns 0 for invalid values (n outside [4,16]). */
B2F_API int32_t b2f_math_set_strip_resolution(B2F_MathContext* context,
    int32_t n);
/* Set the unsteady aerodynamic fidelity tier (ABI v30, tiered in v31):
 *   0 = steady — Wagner circulation memory off, LEV/separation/camber snap;
 *   1 = unsteady circulation + LEV relaxation, steady separation + camber;
 *   2 = full (default) — Wagner + LEV + stall hysteresis + membrane camber lag.
 * Higher tiers are progressively more expensive (more exp() lag evaluations
 * per strip); tier 0 is the cheap "reduce realism" lever for weak devices. */
B2F_API int32_t b2f_math_set_aero_detail(B2F_MathContext* context,
    int32_t detail);
/* Set the free-wake fidelity tier (ABI v31): 0 = off (no shedding, closed-form
 * induced field), 1 = coarse (shed + visualize loops, skip the Biot-Savart
 * induced-velocity injection), 2 = full (default — inject the near-wake field).
 * Coarse cuts the dominant O(vortices x strips) kernel entirely while keeping
 * the F5 loop visual alive; off additionally drops loop bookkeeping. Returns 0
 * for values outside [0,2]. */
B2F_API int32_t b2f_math_set_wake_model(B2F_MathContext* context,
    int32_t model);
/* Query the active spanwise strip resolution (ABI v30), 4..16. The host uses
 * this to size per-strip telemetry/input buffers after a resolution change. */
B2F_API int32_t b2f_math_get_strip_count(B2F_MathContext* context);
typedef struct B2F_TailField {
    /* Area reference point and its local surface velocity. Circulation acts
     * at the streamwise quarter chord, pressure/skin at the area point.
     * moment_nm includes the offset-force couple: use it directly, rather
     * than reconstructing the moment as position cross summed force. */
    double position_m[3], normal[3], air_velocity_m_s[3];
    double lift_n[3], pressure_n[3], drag_n[3], moment_nm[3];
} B2F_TailField;
/* Read-only solved fan patches; zero on unsupported model or insufficient capacity. */
B2F_API int32_t b2f_math_get_tail_fields(B2F_MathContext* context, uint32_t capacity, B2F_TailField* output);
/* Read-only lifting-body (aether-manta fuselage membrane) patches. Same
 * B2F_TailField layout: position, normal, flow, lift, pressure, drag, moment.
 * The body outline fan-triangulates to 22 patches; zero on unsupported model
 * or insufficient capacity. Additive ABI extension. */
#define B2F_BODY_PATCHES 64
B2F_API int32_t b2f_math_get_body_fields(B2F_MathContext* context, uint32_t capacity, B2F_TailField* output);
/* Axis-angle vector mapping the predicted body basis to the actual host
 * basis, radians. Rotates air-field memory without changing wing coordinates. */
B2F_API int32_t b2f_math_transport_airfields(B2F_MathContext* context, const double rotation[3]);
/* 16 xyz increments per wing: local wind minus body-origin wind, body frame.
 * Returns 1, or 0 without mutation. */
B2F_API int32_t b2f_math_set_strip_wind(B2F_MathContext* context,
    uint32_t count, const double* left_xyz, const double* right_xyz);
/* ── Free-wake visualization (additive ABI v27) ────────────────────────────
 * b2f_math_get_wake_loops: writes up to `capacity` vortex loops from the live
 * unsteady near-wake. Each loop is B2F_WAKE_LOOP_DOUBLES doubles: four corners
 * (x,y,z) in body frame, circulation Γ [m²/s], age [s]. Returns the loop count
 * written (0 on failure). Read-only; does not advance the simulation.
 * b2f_math_get_wake_field: samples the wake-induced velocity (body frame, m/s)
 * on an nx×ny×nz grid starting at `origin` with `spacing`, x-major. Writes
 * 3 doubles (vx,vy,vz) per probe. Returns the probe count written (0 on fail). */
#define B2F_WAKE_LOOP_DOUBLES 14u
B2F_API int32_t b2f_math_get_wake_loops(B2F_MathContext* context,
    uint32_t capacity, double* loops);
B2F_API int32_t b2f_math_get_wake_field(B2F_MathContext* context,
    uint32_t nx, uint32_t ny, uint32_t nz,
    const double* origin, const double* spacing, double* field);
#ifdef __cplusplus
}
#endif

#endif