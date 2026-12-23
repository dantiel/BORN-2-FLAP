#pragma once
// Born2FlapMenuSettings.h — a pawn-independent mirror of the flight/tuning
// preferences the full-screen menu edits.
//
// The FLIGHT DESK / GENERAL SETTINGS / CONTROL SETTINGS pages used to be
// reachable only from inside a level, because they read and wrote a live
// ABorn2FlapFlightPawn. This store lets the menu own the same state without a
// pawn: it persists to the SAME Config/FlightPreferences.ini the pawn loads at
// spawn, so edits made on the home screen are picked up when a world is entered,
// and edits made in-flight are still applied live (the menu keeps both in sync).

#include "CoreMinimal.h"
#include "Math/Born2FlapMathBridge.h"

class ABorn2FlapFlightPawn;
enum class ETuningField : uint8;
namespace born2flap { namespace tuning { struct FGearboxDefaults; } }

namespace born2flap {

// A flight profile is a FULL flight-desk snapshot: the whole firmware tuning
// (B2F_TuningConfig incl. body mass), the CG offset, the gearbox drive knobs,
// the articulated-wing mechanism and the split-elevon mixer. Every value a
// profile can configure lives here, so switching profiles swaps the entire desk
// (weight, tail angle, CG, cadence, servo, battery, gearbox, …) in one shot.
// Control authority (aileron/elevator/yaw scale) stays GLOBAL — it is pilot
// preference, not bird-specific.
struct FProfileSnapshot
{
    B2F_TuningConfig Tuning{};   // full firmware (body_mass_kg is the weight)
    float CgOffsetMm = 0.f;
    // Articulated-kestrel wrist-hinge mechanism.
    float ShoulderLeverArmMm = 0.f;
    float HandWingLeverArmMm = 17.5f;
    float WristSpringSoftness = 50.f;
    float LeftWingCamberBiasPercent = 0.25f;
    float RightWingCamberBiasPercent = 0.25f;
    // Gearbox drive (motor + crank + tail V).
    int32 GearboxMotorIndex = 1;
    float GearboxGearRatioValue = 8.f;
    float GearboxFlapAmplitudeDeg = 30.f;
    float GearboxFlapDihedralDeg = 0.f;
    float GearboxElevonAngleDeg = -32.f;
    // Split-elevon V-tail mixer.
    float TailAileronMixValue = 40.f;
    float TailElevatorMixValue = 55.f;
    float TailRudderMixValue = 100.f;
};

// One model's flight-profile registry: the display names, their flight
// characters, and the currently selected index. Every silhouette owns its OWN
// list (seeded from the four built-ins) — a profile added/renamed/copied on one
// model never appears in another.
struct FModelProfileList
{
    TArray<FString> Names;
    TArray<FProfileSnapshot> Snaps;
    int32 Selected = 0;
};

struct FMenuSettings
{
    B2F_TuningConfig Tuning{};
    float LeftWingCamberBiasPercent = 0.25f;
    float RightWingCamberBiasPercent = 0.25f;
    // Articulated-kestrel wrist-hinge mechanism (model 7 only), mirror of the
    // pawn's flight-desk knobs. Shoulder lever arm = pushrod throw [mm] (0 = the
    // fold engages at the horizontal; + longer = above horizontal, - shorter =
    // below); hand-wing lever arm = wrist crank [mm] (shorter amplifies); spring
    // softness [%].
    float ShoulderLeverArmMm = 0.0f;
    float HandWingLeverArmMm = 17.5f;
    float WristSpringSoftness = 50.0f;
    // Gearbox-kestrel mechanism (model 8 only): fixed flap amplitude [deg],
    // fixed stroke centre/dihedral [deg], and split-elevon V-angle [deg].
    float GearboxFlapAmplitudeDeg = 35.0f;
    float GearboxFlapDihedralDeg = 0.0f;
    float GearboxElevonAngleDeg = 0.0f;
    int32 GearboxMotorIndex = 1;
    float GearboxGearRatioValue = 8.0f;
    // Split-elevon V-tail mixer weights (signed -100..100), mirror of the
    // pawn's flight-desk knobs. Independent of the wing authority scales.
    float TailAileronMixValue = 40.0f;
    float TailElevatorMixValue = 55.0f;
    float TailRudderMixValue = 100.0f;
    FMenuSettings()
    {
        // Defaults mirror ABorn2FlapFlightPawn's constructor (reference kestrel:
        // VOTIK PTK 7465 Plus servo, 2S 8.4 V full-charge, 1.3 Ah, 30C/60C).
        // Loading from FlightPreferences.ini overrides these; they only matter
        // when a key is absent (fresh install), so the menu never shows zeroed
        // tuning.
        Tuning.servo_no_load_speed_deg_s = 857;
        Tuning.servo_stall_torque_nm = 1.332;
        Tuning.servo_backdrive_deg_s_nm = 20;
        Tuning.battery_voltage = 8.4;
        Tuning.battery_resistance_ohm = 0.08;
        Tuning.battery_capacity_ah = 1.3;
        Tuning.battery_c_rating = 30;
        Tuning.battery_burst_c_rating = 60;
        Tuning.flap_base_freq_dhz = 32;
        Tuning.tail_elevator_angle_deg = -2.3;
        Tuning.glide_angle_deg = -4;
        Tuning.stroke_ferocity = 50;
        Tuning.aileron_scale = 40;
        Tuning.elevator_scale = 55;
        Tuning.flap_centre_deg = 0;
        Tuning.vertical_mount_angle_deg = 0;
        Tuning.return_ferocity = 50;
        Tuning.yaw_scale = 100;
        Tuning.stroke_skew_percent = 0;
        Tuning.return_skew_percent = 0;
        Tuning.shape_mix_percent = 0;
        Tuning.throttle_thrust_shape_mix_percent = 0;
        Tuning.throttle_thrust_expo_percent = 0;
        Tuning.aileron_skew_mix_percent = 0;
        Tuning.throttle_skew_rate_mix_percent = 0;
        Tuning.aileron_skew_rate_mix_percent = 0;
        Tuning.elevator_ferocity_mix_percent = 0;
        Tuning.phase_shift_deg = 0;
        Tuning.back_stroke_scale = 100;
        Tuning.back_centre_deg = 0;
        Tuning.back_aileron_scale = 100;
    }
    // -1 = never explicitly chosen → the level's default bird applies.
    int32 BirdModel = -1;
    // Per-model flight-profile registry. ModelProfiles[Model] holds that
    // silhouette's OWN profile list (names + characters) and its selected
    // profile index. Seeded with the four built-in characters; user profiles
    // are added to the CURRENT model only, so they never leak into other
    // silhouettes. Each model also remembers its own selected profile and its
    // own default (the character it falls back to on first visit / reset).
    TArray<FModelProfileList> ModelProfiles;
    // On-foot pilot avatar: Enabled toggles the whole on-foot pilot; AvatarPerson
    // selects which rigged human (0 = Soldier, 1 = Scout).
    bool bAvatarEnabled = true;
    int32 AvatarPerson = 0;
    float BodyMassKg = 0.45f;
    float CgOffsetMm = 0.f;
    bool bCoupledThrottle = true;
    bool bFpvAirView = false;
    float FpvCameraAngleDeg = 0.f;
    bool bFreeLookInvert = false;
    // Mobile twin-stick layout (iOS/Android). ThrottleStick / RollStick select
    // which on-screen stick carries each channel (0 = left, 1 = right). Pitch is
    // always on the non-throttle stick; yaw is always on the non-roll stick.
    bool bMobileInvertPitch = false;
    bool bMobileInvertRoll  = false;
    bool bMobileInvertYaw   = false;
    int32 MobileThrottleStick = 0;   // 0 left ?? 1 right (Mode-2 default)
    int32 MobileRollStick = 1;       // 0 left · 1 right (Mode-2 default)
    FVector MouseGains = FVector(1.f, -1.f, 1.f);
    float ControlExpo = 0.65f;
    float SpeedModifier = 0.5f;
    float PhaseModifier = 0.5f;
    // Solver accuracy/effort (see ABorn2FlapFlightPawn setters). Tolerance is
    // the Newton residual max-abs norm in physical units; rate is the implicit
    // step frequency. These are global app settings, not bird-specific tuning.
    double SolverTolerance = 1e-5;
    int32 SolverMaxIterations = 15;
    int32 SolverRateHz =
#if PLATFORM_ANDROID || PLATFORM_IOS
        60;
#else
        120;
#endif
    double WakeShedHz = 60.0;  // free-wake vortex-loop emission rate [Hz] (15..60)
    int32 AeroDetail = 2;      // unsteady aero fidelity tier (0 steady · 1 unsteady · 2 full)
    int32 WakeModel = 2;       // free-wake fidelity tier (0 off · 1 coarse · 2 full)
    int32 StripResolution = 16; // spanwise aero strips (4..16), full resolution
    bool bReplaySpirits = true;
    // Aerobatic reward toasts ("Handcatch!", "Looping!", ...) on the HUD hint
    // banner. One master toggle gates every trick call-out (default on).
    bool bShowTrickToasts = true;
    float FlightSafety = 1.f;
    float WingbeatVolume = 1.f;
    // On-foot pilot footsteps volume (0..1). Applied to the avatar's procedural
    // footstep player; independent of the wingbeat/servo voice.
    float FootstepVolume = 1.f;
    // UI language code ("en", "de", ...) — matches the locale JSON filenames.
    FString Language = TEXT("en");
    // Global UI scale (mobile "UI scale" setting). 1.0 = design-token default;
    // applied to fonts, spacing, element sizes and corner radius via theme::Scale.
    float UIScale = 1.0f;
    // Display: window mode + resolution. WindowMode 0 = exclusive fullscreen,
    // 1 = borderless windowed (default), 2 = windowed. FollowSystemResolution
    // pins the render size to the desktop's native size; Resolution holds the
    // last explicit pick so toggling follow back off restores it.
    int32 WindowMode = 1;
    bool bFollowSystemResolution = true;
    FIntPoint Resolution = FIntPoint(0, 0);
};

// Load/save the store from Config/FlightPreferences.ini (same keys as the pawn).
void MenuSettingsLoad(FMenuSettings& Out);
void MenuSettingsSave(const FMenuSettings& In);

// Copy a live pawn's state into the store (menu opened in-level).
void MenuSettingsFromPawn(const ABorn2FlapFlightPawn* Pawn, FMenuSettings& Out);
// Push the store's state into a live pawn (applies live flight/tuning changes).
void MenuSettingsToPawn(const FMenuSettings& In, ABorn2FlapFlightPawn* Pawn);

// Tuning-field access against the store's B2F_TuningConfig (mirrors the pawn's
// GetTuning/SetTuning/TuningClamp). Values stay in SI units.
float MenuSettingsGetTuning(const FMenuSettings& S, ETuningField Field);
void  MenuSettingsSetTuning(FMenuSettings& S, ETuningField Field, float Value);
float MenuSettingsTuningClamp(ETuningField Field, float Value);

// Reset a model's active tuning/mass/CG to its factory defaults and clear the
// saved per-model profile so the next load falls back to the defaults.
void MenuSettingsResetTuningForModel(FMenuSettings& S, int32 Model);
// Load one model's saved tuning/mass/CG into the store (factory defaults when
// no profile exists). Used on craft switch so the flight desk reflects the
// newly selected silhouette immediately.
void MenuSettingsLoadModelProfile(FMenuSettings& S, int32 Model);
// INI section that holds a model's saved tuning override (empty if none).
FString MenuSettingsModelTuningSection(int32 Model);

// ── Per-model flight profiles ──────────────────────────────────────────────
// Every silhouette owns its OWN registry (names + characters + selected index).
// ModelProfiles is indexed by model 0..FlightModelCount-1.
constexpr int32 FlightModelCount = 13;

// The per-model profile registry (auto-seeded with the built-ins on first use).
FModelProfileList& MenuSettingsProfiles(FMenuSettings& S, int32 Model);
const FModelProfileList& MenuSettingsProfiles(const FMenuSettings& S, int32 Model);
// Seed one model's registry with the built-in profiles if empty (idempotent).
void MenuSettingsEnsureProfiles(FMenuSettings& S, int32 Model);
// The selected profile index for one model.
int32 MenuSettingsSelectedProfile(const FMenuSettings& S, int32 Model);
void MenuSettingsSelectProfile(FMenuSettings& S, int32 Model, int32 Profile);
// INI section holding one model × one profile's tuned snapshot.
FString MenuSettingsProfileSection(int32 Model, int32 Profile);
// The full flight-desk snapshot for a profile index (built-in or custom).
FProfileSnapshot MenuSettingsProfileSnapshot(const FMenuSettings& S, int32 Model, int32 Profile);
// The model's factory baseline as a full snapshot (its FModelSpec materialized).
FProfileSnapshot MenuSettingsModelBaselineSnapshot(int32 Model);
// Copy a full snapshot into the working desk (Tuning + mass + CG + gearbox +
// mechanism + mixer). This is what "switch profile" does.
void MenuSettingsApplySnapshot(FMenuSettings& S, const FProfileSnapshot& Snap);
// True when the current (model, profile) desk differs from its stored snapshot.
bool MenuSettingsProfileDirty(const FMenuSettings& S, int32 Model);
// Add a new (named) profile seeded from SourceProfile; returns its index.
int32 MenuSettingsAddProfile(FMenuSettings& S, int32 Model, const FString& Name, int32 SourceProfile);
// Rename a profile in-place.
void MenuSettingsRenameProfile(FMenuSettings& S, int32 Model, int32 Profile, const FString& Name);
// Copy one profile's character + this model's snapshot into a new named profile.
int32 MenuSettingsCopyProfile(FMenuSettings& S, int32 Model, int32 FromProfile, const FString& NewName);

// Apply the persisted window mode + resolution to the engine's
// UGameUserSettings. Shared by the Brain-authored menu and the
// Brain-authored menu (Born2FlapGameMode), so both paths honour the same
// [Display] store.
void ApplyDisplaySettings(const FMenuSettings& Settings);

}  // namespace born2flap