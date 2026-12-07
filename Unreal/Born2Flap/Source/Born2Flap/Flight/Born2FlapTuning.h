#pragma once
// Born2FlapTuning.h — shared tuning metadata for the live-tuning surface.
//
// The hangar edits twelve firmware knobs (servo, battery, controller scales).
// This header is the single source of truth for:
//   * the config-key string each field persists under (Key),
//   * the editor row metadata (label / unit / min / max / decimals).
//
// Consumed by both the preferences persistence (Flight/Born2FlapFlightSettings.cpp)
// and the semantic settings panel (UI/Born2FlapFlightSettings.cpp) so the two can
// never drift apart.

#include "Flight/Born2FlapFlightPawn.h"

namespace born2flap::tuning {

FORCEINLINE const TCHAR* Key(ETuningField Field)
{
    switch (Field)
    {
    case ETuningField::ServoSpeed:         return TEXT("ServoSpeed");
    case ETuningField::StallTorque:        return TEXT("StallTorque");
    case ETuningField::Backdrive:          return TEXT("Backdrive");
    case ETuningField::BatteryVoltage:     return TEXT("BatteryVoltage");
    case ETuningField::BatteryResistance:  return TEXT("BatteryResistance");
    case ETuningField::BatteryCapacity:    return TEXT("BatteryCapacity");
    case ETuningField::BatteryCRating:     return TEXT("BatteryCRating");
    case ETuningField::BatteryBurstCRating: return TEXT("BatteryBurstCRating");
    case ETuningField::FlapBaseFreq:       return TEXT("FlapBaseFreq");
    case ETuningField::TailElevatorAngle:       return TEXT("TailElevatorAngle");
    case ETuningField::GlideAngle:         return TEXT("GlideAngle");
    case ETuningField::StrokeFerocity:     return TEXT("StrokeFerocity");
    case ETuningField::AileronScale:       return TEXT("AileronScale");
    case ETuningField::ElevatorScale:      return TEXT("ElevatorScale");
    case ETuningField::FlapCentre:         return TEXT("FlapCentre");
    case ETuningField::VerticalMountAngle: return TEXT("VerticalMountAngle");
    case ETuningField::ReturnFerocity:    return TEXT("ReturnFerocity");
    case ETuningField::YawScale:          return TEXT("YawScale");
    case ETuningField::StrokeSkew:        return TEXT("StrokeSkew");
    case ETuningField::ReturnSkew:        return TEXT("ReturnSkew");
    case ETuningField::ShapeMix:          return TEXT("ShapeMix");
    case ETuningField::ThrottleThrustShapeMix: return TEXT("ThrottleThrustShapeMix");
    case ETuningField::ThrottleThrustExpo: return TEXT("ThrottleThrustExpo");
    case ETuningField::AileronSkewMix:    return TEXT("AileronSkewMix");
    case ETuningField::ThrottleSkewRateMix: return TEXT("ThrottleSkewRateMix");
    case ETuningField::AileronSkewRateMix: return TEXT("AileronSkewRateMix");
    case ETuningField::ElevatorFerocityMix: return TEXT("ElevatorFerocityMix");
    case ETuningField::LeftWingCamberBias: return TEXT("LeftWingCamberBias");
    case ETuningField::RightWingCamberBias: return TEXT("RightWingCamberBias");
    case ETuningField::ShoulderLeverArm:    return TEXT("ShoulderLeverArm");
    case ETuningField::HandWingLeverArm:    return TEXT("HandWingLeverArm");
    case ETuningField::WristSpringSoftness: return TEXT("WristSpringSoftness");
    case ETuningField::GearboxFlapAmplitude: return TEXT("GearboxFlapAmplitude");
    case ETuningField::GearboxFlapDihedral:  return TEXT("GearboxFlapDihedral");
    case ETuningField::GearboxElevonAngle:   return TEXT("GearboxElevonAngle");
    case ETuningField::GearboxMotor:         return TEXT("GearboxMotor");
    case ETuningField::GearboxGearRatio:     return TEXT("GearboxGearRatio");
    case ETuningField::PhaseShift:           return TEXT("PhaseShift");
    case ETuningField::BackStrokeScale:      return TEXT("BackStrokeScale");
    case ETuningField::BackCentre:           return TEXT("BackCentre");
    case ETuningField::BackAileronScale:     return TEXT("BackAileronScale");
    default:                               return TEXT("");
    }
}

FORCEINLINE ETuningField FromKey(const FString& KeyString)
{
    for (uint8 I = 0; I < (uint8)ETuningField::Count; ++I)
    {
        const ETuningField Field = (ETuningField)I;
        if (KeyString == Key(Field))
            return Field;
    }
    return ETuningField::Count;
}

// Control-authority fields are GLOBAL (app settings → CONTROL SETTINGS), not
// bird-specific: they are excluded from per-model persistence, from the flight
// profiles, and from the flight desk's FIRMWARE panel.
FORCEINLINE bool IsControlField(ETuningField Field)
{
    return Field == ETuningField::AileronScale || Field == ETuningField::ElevatorScale ||
           Field == ETuningField::YawScale || Field == ETuningField::AileronSkewMix ||
           Field == ETuningField::AileronSkewRateMix || Field == ETuningField::ElevatorFerocityMix;
}

// Actuator + pack fields shown on the flight desk's SERVO & BATTERY panel.
FORCEINLINE bool IsServoBatteryField(ETuningField Field)
{
    return Field == ETuningField::ServoSpeed || Field == ETuningField::StallTorque ||
           Field == ETuningField::Backdrive || Field == ETuningField::BatteryVoltage ||
           Field == ETuningField::BatteryResistance || Field == ETuningField::BatteryCapacity ||
           Field == ETuningField::BatteryCRating || Field == ETuningField::BatteryBurstCRating;
}

// Mount geometry belongs to the bird's body (BIRD panel), not the firmware.
FORCEINLINE bool IsMountField(ETuningField Field)
{
    return Field == ETuningField::FlapCentre || Field == ETuningField::VerticalMountAngle ||
           Field == ETuningField::LeftWingCamberBias || Field == ETuningField::RightWingCamberBias;
}

struct FRow
{
    ETuningField Field;
    const TCHAR* Label;
    const TCHAR* Unit;
    float Min, Max;
    int32 Decimals;
    const TCHAR* Help;
};

// Display-unit conversion. The physics/tuning state stays in SI units (servo
// no-load speed in °/s, stall torque in N·m); the editor exposes the hobbyist
// units pilots actually spec servos with:
//   * speed  -> seconds per 60° (reciprocal of °/s)
//   * torque -> kg·cm  (1 kg·cm = 0.0980665 N·m)
FORCEINLINE float ToDisplayValue(ETuningField Field, float Internal)
{
    switch (Field)
    {
    case ETuningField::ServoSpeed:  return Internal > 1e-3f ? 60.f / Internal : 0.f;
    case ETuningField::StallTorque: return Internal / 0.0980665f;
    default:                        return Internal;
    }
}
FORCEINLINE float FromDisplayValue(ETuningField Field, float Display)
{
    switch (Field)
    {
    case ETuningField::ServoSpeed:  return Display > 1e-3f ? 60.f / Display : 0.f;
    case ETuningField::StallTorque: return Display * 0.0980665f;
    default:                        return Display;
    }
}

static const FRow Rows[] =
{
    { ETuningField::LeftWingCamberBias, TEXT("LEFT AIRFOIL BIAS"), TEXT("% chord"), -1.f, 1.f, 2, TEXT("Extra built-in camber on the left wing. Positive adds lift at the same airflow and changes the airfoil pitching moment. Zero keeps the model's original airfoil.") },
    { ETuningField::RightWingCamberBias, TEXT("RIGHT AIRFOIL BIAS"), TEXT("% chord"), -1.f, 1.f, 2, TEXT("Extra built-in camber on the right wing. Equal values keep the wings symmetric; unequal values provide physical airfoil trim.") },
    { ETuningField::ServoSpeed,         TEXT("SERVO SPEED"),           TEXT("s/60°"),       0.025f,  0.6f, 3, TEXT("Seconds per 60° stroke. Low = faster/more agile; high = slower and gentler on the servo.") },
    { ETuningField::StallTorque,        TEXT("STALL TORQUE"),          TEXT("kg·cm"),         0.5f,  40.f, 1, TEXT("How hard the servo can push before stalling. Low = weak micro servo; high = very strong metal-gear. Too low and the wing stalls mid-stroke.") },
    { ETuningField::Backdrive,          TEXT("BACKDRIVE"),             TEXT("°/s per N·m"),   0.f,  100.f, 0, TEXT("How easily the wing pushes the servo backwards when aero load exceeds torque. Low = stiff/holds shape; high = soft/backdrivable.") },
    { ETuningField::BatteryVoltage,     TEXT("BATTERY VOLTAGE"),       TEXT("V"),             3.7f,  22.2f, 1, TEXT("Pack voltage. Low (1S) = light but weak; high (6S) = heavy with far more servo headroom and speed.") },
    { ETuningField::BatteryResistance,  TEXT("BATTERY RESISTANCE"),    TEXT("Ω"),             0.01f,  0.5f, 2, TEXT("Pack internal resistance. Low = punchy, holds voltage; high = sags under load and the servo slows.") },
    { ETuningField::BatteryCapacity,    TEXT("BATTERY CAPACITY"),      TEXT("Ah"),            0.1f,   5.f, 2, TEXT("Pack capacity. High = long flight but heavy; low = short, light sprints.") },
    { ETuningField::BatteryCRating,     TEXT("BATTERY C RATING"),      TEXT("C"),              5.f,  120.f, 0, TEXT("Continuous discharge rating. Low = sags under load; high = holds voltage through a hard downstroke.") },
    { ETuningField::BatteryBurstCRating,TEXT("BATTERY BURST C"),       TEXT("C"),              5.f,  240.f, 0, TEXT("Momentary burst rating (e.g. 60C = double continuous). A higher burst lets the LiPo punch harder for a split second, recharging between strokes.") },
    { ETuningField::FlapBaseFreq,       TEXT("FLAP FREQ CEILING"),     TEXT("dHz"),          10.f,  200.f, 0, TEXT("Ceiling of the flapping frequency. Low = slow, lazy wingbeat; high = fast, humming stroke (needs a fast servo).") },
    { ETuningField::TailElevatorAngle,     TEXT("TAIL ELEVATOR ANGLE"),      TEXT("°"),           -15.f,   15.f, 1, TEXT("Physical tail mounting angle. Negative incidence usually produces tail downforce and a nose-up moment in forward flight. The Kestrel tail remains fixed to the fuselage at this angle. Flap Centre adjusts the wings separately.") },
    { ETuningField::GlideAngle,         TEXT("GLIDE ANGLE"),           TEXT("°"),           -15.f,   15.f, 0, TEXT("Glide incidence trim. Negative = steeper nose-down glide; positive = shallower with more float.") },
    { ETuningField::StrokeFerocity,     TEXT("STROKE FEROCITY"),       TEXT("%"),             0.f,  100.f, 0, TEXT("How aggressively the stroke accelerates through centre. Low = soft/round; high = crisp snap; very high = violent.") },
    { ETuningField::AileronScale,       TEXT("AILERON SCALE"),         TEXT("%"),             0.f,  100.f, 0, TEXT("Aileron servo travel (control authority only — no aerodynamic gain). How much stick input moves the dihedral servo; the roll then comes implicitly from the tilted wing geometry.") },
    { ETuningField::ElevatorScale,      TEXT("ELEVATOR SCALE"),        TEXT("%"),             0.f,  100.f, 0, TEXT("Pitch control travel (control authority only). How much stick input shifts the WINGS' common flap-stroke centre (dihedral/anhedral wing position); the pitch then comes implicitly from the wings' own force geometry. The tail stays fixed to the fuselage — no tail servo.") },
    { ETuningField::FlapCentre,         TEXT("FLAP CENTRE"),          TEXT("°"),           -15.f,   15.f, 0, TEXT("Powered stroke-centre trim. Negative raises both wings (dihedral); positive lowers them (anhedral). Changes sideslip stability through actual wing geometry. It is not wing incidence.") },
    { ETuningField::VerticalMountAngle, TEXT("VERTICAL MOUNT ANGLE"), TEXT("°"),           -15.f,   15.f, 0, TEXT("Real wing mount incidence (nose-up +). Tilts the wing about its span axis; feeds the strip's geometric twist. Negative = nose-down; positive = nose-up.") },
    { ETuningField::ReturnFerocity,    TEXT("RETURN FEROCITY"),      TEXT("%"),             0.f,  100.f, 0, TEXT("How aggressively the upstroke/return accelerates through centre, independently of the downstroke. Low = soft return; high = crisp snap.") },
    { ETuningField::YawScale,          TEXT("YAW SCALE"),            TEXT("%"),             0.f,  100.f, 0, TEXT("Maximum differential wing amplitude in a yaw turn. Low = symmetric stroke; high = one wing beats far deeper than the other for a strong visual + proverse-yaw swing.") },
    { ETuningField::StrokeSkew,        TEXT("STROKE SKEW"),          TEXT("%"),          -100.f,  100.f, 0, TEXT("Downstroke centre-skew. Positive front-loads thrust (peak earlier); negative delays it. Mirrors PteronautOS strokeSkewPercent.") },
    { ETuningField::ReturnSkew,        TEXT("RETURN SKEW"),          TEXT("%"),          -100.f,  100.f, 0, TEXT("Upstroke centre-skew. Positive front-loads the return; negative delays it. Mirrors PteronautOS returnSkewPercent.") },
    { ETuningField::ShapeMix,          TEXT("SHAPE MIX"),            TEXT("%"),             0.f,  100.f, 0, TEXT("Square↔pyramidal stroke transmute. 0 = square dwell wave (crisp plateau, PteronautOS default); 100 = pointed pyramidal wave; in between the half-stroke blends continuously. Mirrors PteronautOS ferocityShapeMix.") },
    { ETuningField::ThrottleThrustShapeMix, TEXT("THRUST SHAPE MIX"), TEXT("%"),          0.f,  100.f, 0, TEXT("How strongly throttle reshapes the stroke waveform: dwell boost + centre-skew added to both half-strokes. 0 = waveform untouched by throttle; 100 = full throttle fully reshapes it.") },
    { ETuningField::ThrottleThrustExpo, TEXT("THRUST EXPO"),         TEXT("%"),          -100.f,  100.f, 0, TEXT("Exponential throttle-thrust mapping. Positive = soft low end, hard top (gentle takeoffs); negative = aggressive low end, soft top.") },
    { ETuningField::AileronSkewMix,    TEXT("AILERON SKEW MIX"),     TEXT("%"),             0.f,  100.f, 0, TEXT("How strongly aileron input skews down/upstroke timing in opposite directions on the two wings — roll authority through stroke asymmetry, not just amplitude.") },
    { ETuningField::ThrottleSkewRateMix, TEXT("THROTTLE SKEW RATE"), TEXT("%"),           0.f,  100.f, 0, TEXT("How strongly a throttle slew (fast stick movement) skews both strokes. Rate feedback: braking the throttle shifts the stroke peak; zero disables it.") },
    { ETuningField::AileronSkewRateMix, TEXT("AILERON SKEW RATE"),  TEXT("%"),             0.f,  100.f, 0, TEXT("How strongly an aileron-rate slew skews the strokes — roll damping through rate feedback on the L/R timing shift.") },
    { ETuningField::ElevatorFerocityMix, TEXT("ELEVATOR FEROCITY MIX"), TEXT("%"),         0.f,  100.f, 0, TEXT("How much elevator input mixes into stroke/return ferocity asymmetry: pitch via stroke aggression, not just travel. Up = crisper stroke; down = crisper return.") },
    { ETuningField::ShoulderLeverArm,    TEXT("SHOULDER LEVER ARM"),   TEXT("mm"),        -20.f,   50.f, 1, TEXT("Articulated kestrel: the shoulder lever-arm length (pushrod throw). 0 mm = the wrist engages exactly at the horizontal; + longer = engages ABOVE horizontal and folds the hand wing deeper; - shorter = engages below horizontal. 0 mm is the reference 35° fold.") },
    { ETuningField::HandWingLeverArm,    TEXT("HAND-WING LEVER ARM"),  TEXT("mm"),          5.f,   50.f, 1, TEXT("Articulated kestrel: the hand-wing lever-arm length (wrist crank radius). Shorter = amplifies the outer wing's articulation amplitude more (inverse lever). 17.5 mm = the reference 35° fold.") },
    { ETuningField::WristSpringSoftness, TEXT("WRIST SPRING SOFTNESS"),TEXT("%"),           0.f,  100.f, 0, TEXT("Articulated kestrel: how soft the wrist return spring is. Soft = the aero load easily pushes the hand wing back straight; stiff = the fold holds against the airflow. Also scales the push/pull bias — softer pushing (deeper fold) and harder pulling (snappier return).") },
    { ETuningField::GearboxFlapAmplitude, TEXT("GEARBOX FLAP AMPLITUDE"), TEXT("deg"),       5.f,   70.f, 1, TEXT("Gearbox kestrel: the fixed flap-stroke amplitude set by the gearbox crank. This cannot change in flight — only in the flight desk.") },
    { ETuningField::GearboxFlapDihedral,  TEXT("GEARBOX FLAP DIHEDRAL"),  TEXT("deg"),      -20.f,  20.f, 1, TEXT("Gearbox kestrel: the fixed flap-stroke centre (dihedral/anhedral) set by the gearbox. This cannot change in flight — only in the flight desk.") },
    { ETuningField::GearboxElevonAngle,   TEXT("SPLIT-ELEVON V-ANGLE"),   TEXT("deg"),      -45.f,  45.f, 0, TEXT("Gearbox kestrel split tail: the V-angle of the two long elevons. +45° = dihedral tail (roll opposes yaw); -45° = anhedral tail (proverse roll-yaw coupling, better pitch authority).") },
    { ETuningField::GearboxMotor,         TEXT("GEARBOX MOTOR"),          TEXT(""),          0.f,    3.f, 0, TEXT("Gearbox kestrel outrunner preset. 0 = 1806 micro (fast, light), 1 = 2204, 2 = 2206, 3 = 2306 heavy (torque, high flywheel inertia). Determines rotor speed, torque and the flywheel spring that resonates with the flap cadence.") },
    { ETuningField::GearboxGearRatio,     TEXT("GEARBOX RATIO"),          TEXT(":1"),        2.f,   20.f, 1, TEXT("Reduction ratio (crank = rotor / ratio). Taller ratio = more crank torque and a heavier reflected flywheel (smoother, more resonant stroke), at the cost of cadence.") },
    { ETuningField::PhaseShift,           TEXT("FRONT/BACK PHASE SHIFT"), TEXT("deg"),      -180.f, 180.f, 0, TEXT("Four-wing ornithopters only: the wing-beat phase offset between the front and back wing pairs. 0 = both pairs beat together; 180 = exactly opposite (counter-beat, the dragonfly's signature).") },
    { ETuningField::BackStrokeScale,      TEXT("BACK STROKE SCALE"),      TEXT("%"),          0.f,  100.f, 0, TEXT("Four-wing ornithopters only: the back pair's stroke amplitude as a percentage of the front pair. 100 = equal; 0 = the back wings hold still.") },
    { ETuningField::BackCentre,           TEXT("BACK CENTRE TRIM"),       TEXT("deg"),       -40.f,   40.f, 1, TEXT("Four-wing ornithopters only: the back pair's flap-centre trim offset, added to the common pitch trim. Biases the back wings' mean incidence independently of the front.") },
    { ETuningField::BackAileronScale,     TEXT("BACK AILERON SCALE"),     TEXT("%"),          0.f,  100.f, 0, TEXT("Four-wing ornithopters only: how much of the aileron differential the back pair carries. 50 = front and back roll together; 100 = all roll authority on the back pair.") },
};

FORCEINLINE const FRow& Row(ETuningField Field)
{
    for (const FRow& R : Rows)
        if (R.Field == Field)
            return R;
    return Rows[0];
}

// ── Per-model factory defaults ────────────────────────────────────────────
// Each silhouette has its own reset target for the whole tuning profile (servo,
// battery, geometry, ferocity, authority, waveform) plus body mass + CG. These
// are the values a per-model profile falls back to before any user override is
// stored under [Tuning.Model<N>] in FlightPreferences.ini.

FORCEINLINE B2F_TuningConfig DefaultTuningForModel(int32 Model)
{
    B2F_TuningConfig T{};
    // Shared reference defaults (VOTIK PTK 7465 Plus servo, 2S 8.4 V full-charge
    // 1.3 Ah 30C/60C pack — the HV servo is driven at its 8.4 V rating).
    T.servo_no_load_speed_deg_s = 857;
    T.servo_stall_torque_nm = 1.332;
    T.servo_backdrive_deg_s_nm = 20;
    T.battery_voltage = 8.4;
    T.battery_resistance_ohm = 0.08;
    T.battery_capacity_ah = 1.3;
    T.battery_c_rating = 30;
    T.battery_burst_c_rating = 60;
    T.flap_base_freq_dhz = 32;
    T.tail_elevator_angle_deg = -2.3;
    T.glide_angle_deg = -4;
    T.stroke_ferocity = 50;
    T.aileron_scale = 40;
    T.elevator_scale = 55;
    T.flap_centre_deg = 0;
    T.body_mass_kg = 0.050;
    // Positive mount incidence (nose-up about the span axis) puts the INBOARD
    // wing at a positive effective alpha in level flight, where its large area
    // actually produces lift and the stroke's amplitude differential drives a
    // real thrust asymmetry. At 0 the inner half of the wing flies at negative
    // alphaEff during the climb phase of the body bob and the downstroke lift
    // collapses (see YawProbe RUDDER scenarios).
    T.vertical_mount_angle_deg = 4;   // owner: exactly 4°
    T.return_ferocity = 50;
    T.yaw_scale = 100;
    T.stroke_skew_percent = 0;
    T.return_skew_percent = 0;
    T.shape_mix_percent = 0;
    T.throttle_thrust_shape_mix_percent = 0;
    T.throttle_thrust_expo_percent = 0;
    T.aileron_skew_mix_percent = 0;
    T.throttle_skew_rate_mix_percent = 0;
    T.aileron_skew_rate_mix_percent = 0;
    T.elevator_ferocity_mix_percent = 0;
    T.phase_shift_deg = 0;
    T.back_stroke_scale = 100;
    T.back_centre_deg = 0;
    T.back_aileron_scale = 100;
   
    switch (Model)
    {
    case 0:  // RAVENCROW — big night hunter: stronger servo, heavier.
        T.servo_stall_torque_nm = 1.8;
        T.body_mass_kg = 0.086;
        break;
    case 1:  // PROTOTYPE — training workhorse: gentle stroke, light.
        T.stroke_ferocity = 45;
        T.body_mass_kg = 0.036;
        break;
    case 2:  // COMMON KESTREL — reference bird.
        break;
    case 3:  // NEON TURTLE — weightless aether swimmer.
        break;
    case 4:  // KESTREL LIGHT — halved rods + weight: fast micro servo.
        T.servo_no_load_speed_deg_s = 1200;
        T.servo_stall_torque_nm = 0.5;
        T.body_mass_kg = 0.025;
        break;
    case 5:  // PTEROSAUR — kestrel physics, desert glider skin.
        break;
    case 6:  // AETHER MANTA — 29 g broad-fin flyer, Blue Arrow AF D43S-6.0-MG.
        T.servo_no_load_speed_deg_s = 1200;
        T.servo_stall_torque_nm = 0.5;
        T.body_mass_kg = 0.029;
        break;
    case 7:  // ARTICULATED COMMON KESTREL — kestrel physics, articulated wings.
        break;
    case 8:  // GEARBOX KESTREL — kestrel physics, fixed gearbox flap + split elevon tail.
        break;
    case 10: // DUNE — four-wing helicopter-dragonfly (two wing pairs, no tail).
        T.body_mass_kg = 0.100;      // duneModel mass (front pair; back pair carries the rest)
        T.tail_elevator_angle_deg = 0;   // no tail fan to trim
        T.phase_shift_deg = 180;     // counter-rotating: back pair opposite the front pair
        break;
    default:
        break;
    }
    return T;
}

FORCEINLINE float DefaultBodyMassForModel(int32 Model)
{
    return float(DefaultTuningForModel(Model).body_mass_kg);
}

FORCEINLINE float DefaultCgOffsetForModel(int32 Model)
{
    (void)Model;
    return 0.f;   // neutral CG for every silhouette by default
}

// ── Flight profiles ────────────────────────────────────────────────────────
// Four semantic flight characters (CRUISE / THERMAL / AEROBATIC / CALM). A
// profile overrides the per-model factory defaults for the flight-character
// knobs (CG, cadence, ferocity, glide trim, battery endurance) but NEVER the
// servo (speed / stall torque / backdrive) or the servo's operating voltage —
// so the actuator is invariant across profiles, and the battery voltage stays
// tied to the selected servo (8.4 V for the PTK 7465 Plus). Control authority
// (aileron/elevator/yaw scales) is global CONTROL SETTINGS state, not a
// per-profile knob, so profiles leave it untouched as well.
//
// These live here (not in MenuSettings) so both the menu and the in-level
// flight desk share one source of truth.

constexpr int32 FlightProfileCount = 4;

FORCEINLINE const TCHAR* FlightProfileLabel(int32 Profile)
{
    switch (Profile)
    {
    case 0: return TEXT("CRUISE");
    case 1: return TEXT("THERMAL");
    case 2: return TEXT("AEROBATIC");
    case 3: return TEXT("CALM");
    default: return TEXT("CRUISE");
    }
}

// INI key stored per model so each silhouette remembers its own profile.
FORCEINLINE const TCHAR* FlightProfileKey()
{
    return TEXT("FlightProfile");
}

struct FProfilePreset
{
    float CgOffsetMm;
    float FlapBaseFreqDhz;
    float StrokeFerocity;
    float ReturnFerocity;
    float GlideAngleDeg;
    float FlapCentreDeg;
    float TailElevatorAngleDeg;
    float BatteryCapacityAh;
    float BatteryCRating;
    float BatteryBurstCRating;
};

FORCEINLINE FProfilePreset ProfilePreset(int32 Profile)
{
    switch (Profile)
    {
    case 1:  // THERMAL — slow soar: forward CG, low cadence, gentle glide.
        return { -15.f, 26.f, 42.f, 45.f,  2.f,  2.f, -2.3f, 1.8f, 30.f, 60.f };
    case 2:  // AEROBATIC — fast + aggressive: aft CG, high cadence/ferocity.
        return {  12.f, 40.f, 65.f, 60.f, -6.f, 0.f, -2.3f, 1.3f, 45.f, 90.f };
    case 3:  // CALM — gentle beginner: forward CG, soft stroke, much elevator.
        return { -20.f, 24.f, 40.f, 45.f,  1.f,  3.f, 11.f, 1.3f, 30.f, 60.f };
    default: // CRUISE — balanced reference.
        return {   0.f, 32.f, 50.f, 50.f, -4.f, 0.f, -2.3f, 1.3f, 30.f, 60.f };
    }
}

// Apply a profile's flight-character defaults on top of a model's factory
// tuning. Servo speed / torque / backdrive, battery voltage AND control
// authority are left untouched (servo + control rates are global invariants).
FORCEINLINE void ApplyFlightProfile(B2F_TuningConfig& T, float& CgOffsetMm, int32 Profile)
{
    const FProfilePreset P = ProfilePreset(Profile);
    T.flap_base_freq_dhz = P.FlapBaseFreqDhz;
    T.stroke_ferocity = P.StrokeFerocity;
    T.return_ferocity = P.ReturnFerocity;
    T.glide_angle_deg = P.GlideAngleDeg;
    T.flap_centre_deg = P.FlapCentreDeg;
    T.tail_elevator_angle_deg = P.TailElevatorAngleDeg;
    T.battery_capacity_ah = P.BatteryCapacityAh;
    T.battery_c_rating = P.BatteryCRating;
    T.battery_burst_c_rating = P.BatteryBurstCRating;
    CgOffsetMm = P.CgOffsetMm;
}

}  // namespace born2flap::tuning