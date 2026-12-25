#include "Flight/Born2FlapFlightPawn.h"
#include "Flight/Born2FlapTuning.h"
#include "Flight/Born2FlapWingMesh.h"
#include "Avatar/Born2FlapAvatar.h"
#include "Camera/CameraComponent.h"
#include "Components/BoxComponent.h"
#include "Components/SphereComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Water/Born2FlapWaterDirector.h"
#include "World/Born2FlapMeshPartitionRuntime.h"
#include "Engine/StaticMesh.h"
#include "Engine/OverlapResult.h"
#include "DrawDebugHelpers.h"
#include "Debug/DebugDrawService.h"
#include "Engine/Canvas.h"
#include "CanvasItem.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"
#include "GameFramework/SpringArmComponent.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/Application/IInputProcessor.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UI/Born2FlapI18n.h"
#include "UI/Born2FlapLoading.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "PhysicsEngine/BodyInstance.h"
#include "Physics/PhysicsInterfaceCore.h"
#include "UObject/ConstructorHelpers.h"
#include "Input/Born2FlapRcController.h"
#include "Input/Born2FlapKeybinds.h"
#include "Game/Born2FlapGameMode.h"
#include "ProceduralMeshComponent.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionVertexColor.h"
#include "World/Born2FlapValley.h"
#include "World/Born2FlapWind.h"
#include "World/Born2FlapWindLeaves.h"
#include "Kismet/GameplayStatics.h"
#include "Audio/Born2FlapAudioSynth.h"
#include "Audio/Born2FlapAeroAudio.h"
#include "Rendering/Born2FlapGraphics.h"
namespace
{
// Roll, hinges and elastic modes share one implicit solve. Pitch/yaw feed back
// through this host predictor. The solve is backward-Euler (A-stable), so
// aerodynamic damping stays accurate at a coarser rate; the free wake emits at
// 120 Hz, making 120 Hz the natural step. 240 Hz was ~1.3x over the solver's
// real-time budget (deep flap ~5.6 ms/step) and drove a fixed-step catch-up
// death spiral to single-digit FPS.
constexpr double MathDt = 1.0 / 120.0;
// AetherManta horizontal servo mount: the flap-hinge axis is yawed in the
// horizontal plane (back-sweep positive), so the neutral fin span sweeps aft.
// Matches aetherMantaMountAngleDeg in MathCore/src/Born2Flap/Math/Model.hs.
constexpr float MantaMountSweepDeg = 13.0f;
// Dune four-wing mount geometry (mirrors duneFrontWing / duneBackWing in
// MathCore/src/Born2Flap/Math/Model.hs). The four angles are DECOUPLED: the
// flap HINGE axis (wsMountAngleDeg yaw + wsServoPitchDeg pitch) stays near the
// body-X roll axis with only a small front/back tilt so the two pairs flap in
// slightly DIFFERENT (non-parallel) planes; the net WING SWEEP is
// wsMountAngleDeg + wsArmAngleDeg; the WING INCIDENCE is wsServoPitchDeg +
// wsWingPitchDeg. Net sweep = +4° both pairs (clean X-wing); net incidence =
// +1° front / -3° back (the hind pair trims nose-down as the "tail"). The flap
// stroke rotates about the slightly tilted hinge axis — see DuneShoulderRotation
// below. Mount X positions live in Born2FlapRavenCrow.cpp (BuildDune).
constexpr float DuneFrontMountAngleDeg = 3.0f;    // wsMountAngleDeg (hinge yaw)
constexpr float DuneFrontArmAngleDeg   = 1.0f;    // wsArmAngleDeg (wing yaw on arm)
constexpr float DuneFrontServoPitchDeg = 1.0f;    // wsServoPitchDeg (hinge pitch)
constexpr float DuneFrontWingPitchDeg  = 0.0f;    // wsWingPitchDeg (wing incidence)
constexpr float DuneBackMountAngleDeg  = -3.0f;   // wsMountAngleDeg (hinge yaw)
constexpr float DuneBackArmAngleDeg    = 7.0f;    // wsArmAngleDeg (wing yaw on arm)
constexpr float DuneBackServoPitchDeg  = -1.0f;   // wsServoPitchDeg (hinge pitch)
constexpr float DuneBackWingPitchDeg   = -2.0f;   // wsWingPitchDeg (wing incidence)

// Replicate WingGeometry.sectionFrame for the rigid dune shoulder: the flap is a
// rotation about the tilted servo hinge axis
//   axis = (cos m·cos p,  side·sin m·cos p,  sin p)
// and the wing carries net sweep (mount+arm) plus net incidence
// (servoPitch+wingPitch). FQuat(axis,θ) uses the same Rodrigues formula as the
// solver's rotateAxis, so the shoulder matches the F5 strip view exactly.
// StrokeDeg is side-signed per the existing call convention (left +FlapL, right
// -FlapR); Side flips the hinge-axis yaw.
static FRotator DuneShoulderRotation(float MountDeg, float ArmDeg, float ServoPitchDeg, float WingPitchDeg, float StrokeDeg, float Side)
{
    const float Mount  = FMath::DegreesToRadians(MountDeg);
    const float Servo  = FMath::DegreesToRadians(ServoPitchDeg);
    const float Sweep  = Mount + FMath::DegreesToRadians(ArmDeg);
    const float Angle  = Servo + FMath::DegreesToRadians(WingPitchDeg);
    const float Stroke = FMath::DegreesToRadians(StrokeDeg);

    const FVector Axis(
        FMath::Cos(Mount) * FMath::Cos(Servo),
        Side * FMath::Sin(Mount) * FMath::Cos(Servo),
        FMath::Sin(Servo));
    // The solver applies rotateAxis(side*stroke, axis) in sectionFrame; the call
    // sites here pass a side-signed stroke (left +FlapL, right -FlapR), so negate
    // to reproduce side*stroke. Without this the flap-stroke centre (pitch trim)
    // is mirrored — the wings visibly move OPPOSITE the pitch command while the
    // physics (which uses the correct sign) still flies correctly.
    const FQuat Turn(Axis, -Stroke);

    // Chord0 mirrors on Side (the chord/tip yaw tilts outboard-opposite for the
    // two sides), but Span0 must NOT mirror its Y component: the dune wing mesh
    // is already mirrored across the sagittal plane (P.Y *= Side in BuildDune),
    // so local +Y is INBOARD on the left wing. Feeding the solver's side=-1 span
    // (-Y) here would double-mirror and park the left tip on the RIGHT side.
    // Correct: span Y is always +1 (outboard in the un-mirrored right-wing local
    // frame) and only the sweep X-component mirrors (-Side*sin). The left wing's
    // tip (local -Y) then lands at world -Y via the geometry mirror alone.
    const FVector Chord0(FMath::Cos(Sweep), Side * FMath::Sin(Sweep), 0.0f);
    const FVector Span0(-Side * FMath::Sin(Sweep), FMath::Cos(Sweep), 0.0f);
    const FVector Normal0(0.0f, 0.0f, 1.0f);

    const FVector TurnChord0  = Turn.RotateVector(Chord0);
    const FVector TurnNormal0 = Turn.RotateVector(Normal0);
    const FVector Span = Turn.RotateVector(Span0);

    const float C = FMath::Cos(Angle), S = FMath::Sin(Angle);
    const FVector Chord = C * TurnChord0 + S * TurnNormal0;
    const FVector Normal = C * TurnNormal0 - S * TurnChord0;

    FMatrix M(
        FPlane(Chord.X, Chord.Y, Chord.Z, 0.0f),
        FPlane(Span.X, Span.Y, Span.Z, 0.0f),
        FPlane(Normal.X, Normal.Y, Normal.Z, 0.0f),
        FPlane(0.0f, 0.0f, 0.0f, 1.0f));
    return M.Rotator();
}
bool Finite(const FVector &V)
{
    return FMath::IsFinite(V.X) && FMath::IsFinite(V.Y) && FMath::IsFinite(V.Z);
}
// Raw F8/Esc key capture for the flight-desk panel. While the panel is open the
// game runs in FInputModeGameAndUI, which routes keyboard input away from
// PlayerInput (so WasInputKeyJustPressed reports false for F8/Esc). A Slate
// input pre-processor sees every key-down before that routing, so the panel can
// still be toggled. The toggle is deferred to Tick, because changing the input
// mode during input processing would be unsafe.
class FPanelKeyInputProcessor : public IInputProcessor
{
public:
    virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override {}
    virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
    {
        if (InKeyEvent.IsRepeat()) return false;
        if (InKeyEvent.GetKey() == born2flap::keybinds::Get(TEXT("TogglePoi"))) bF8Pressed = true;
        else if (InKeyEvent.GetKey() == born2flap::keybinds::Get(TEXT("ClosePanel"))) bEscPressed = true;
        return false;
    }
    bool ConsumeF8()  { const bool v = bF8Pressed;  bF8Pressed  = false; return v; }
    bool ConsumeEsc() { const bool v = bEscPressed; bEscPressed = false; return v; }
private:
    bool bF8Pressed = false, bEscPressed = false;
};
} // namespace
ABorn2FlapFlightPawn::ABorn2FlapFlightPawn()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;
#if PLATFORM_ANDROID || PLATFORM_IOS
    // Mobile can't sustain the full free-wake Biot–Savart (O(vortices×strips),
    // ~968 loops/tick) + unsteady aero at interactive rates. Default mobile to
    // the tier-1 levers (coarse wake, unsteady aero) so it's playable out of
    // the box; users can still raise them in the flight desk / app settings.
    // Desktop keeps full fidelity (2/2). A saved preference overrides this on
    // load, so a user's explicit choice always wins.
    AeroDetail = 1;
    WakeModel  = 1;
    // Also drop the wake emission rate + lifespan: at the 60 Hz / 1.0 s
    // desktop defaults the free-wake keeps ~60 vortex loops alive and the
    // O(vortices×strips) Biot–Savart pass saturates the game thread (the
    // flight desk becomes unresponsive while the solver hogs the tick).
    // 30 Hz / 0.5 s keeps ~15 loops — 4× less wake work — while still
    // looking like a live wake. A saved preference overrides these on load.
    WakeShedHz = 30.0;
    WakeLifespanSeconds = 0.5;
#endif
    Body = CreateDefaultSubobject<UBoxComponent>(TEXT("FlightBody"));
    SetRootComponent(Body);
    Body->SetBoxExtent(FVector(21, 1.5, 1.5)); // narrow load-bearing fuselage, cm
    // SetCollisionProfileName("PhysicsActor") and SetSimulatePhysics both resolve
    // the simple physical material via GEngine, which is null during native CDO
    // construction (the cook commandlet builds CDOs before GEngine exists).
    // Guarding them avoids a fatal "GetSimplePhysicalMaterial" error during
    // packaging; spawned instances still apply the physics profile + simulation.
    if (!HasAnyFlags(RF_ClassDefaultObject))
    {
        Body->SetCollisionProfileName(TEXT("PhysicsActor"));
        Body->SetSimulatePhysics(true);
    }
    Body->SetLinearDamping(0);  // Native body/wing drag already removes energy.
    Body->SetAngularDamping(0); // Aerodynamic wing/tail damping only.
    Body->BodyInstance.bUseCCD = true;
    // Chaos scales the mass geometry, not the three diagonal tensor entries.
    // (8,1.5,2) accidentally modelled a several-metre fuselage and ~1.7 kg m2
    // pitch inertia.
    //
    // Dry locked-wing host inertia. MathCore receives the actual Chaos X
    // tensor each step and adds fluid inertia in its coupled roll/joint matrix.
    // This remains an approximate mass distribution; the collision box is not
    // a measured component-inertia model. Do not put added air into this scale
    // too, or it will be counted twice.
    Body->BodyInstance.InertiaTensorScale = FVector::OneVector;
    BuildGeometry();
    CameraBoom = CreateDefaultSubobject<USpringArmComponent>(TEXT("CameraBoom"));
    CameraBoom->SetupAttachment(Body);
    CameraBoom->TargetArmLength = 480;
    CameraBoom->SetRelativeLocation(FVector(0, 0, 100));
    CameraBoom->SetRelativeRotation(FRotator(-12, 0, 0));
    CameraBoom->bInheritPitch = false;
    CameraBoom->bInheritRoll = false;
    CameraBoom->bEnableCameraLag = true;
    CameraBoom->CameraLagSpeed = 5;
    CameraBoom->CameraLagMaxDistance = 80;
    CameraBoom->bEnableCameraRotationLag = true;
    CameraBoom->CameraRotationLagSpeed = 5;
    Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
    Camera->SetupAttachment(CameraBoom);
    Camera->SetFieldOfView(85);
    AudioSynth = CreateDefaultSubobject<UBorn2FlapAudioSynth>(TEXT("AeroAudioSynth"));
    AudioSynth->SetupAttachment(Body);
    AudioSynth->SetAutoActivate(true);
    GroundCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("GroundCamera"));
    GroundCamera->SetupAttachment(Body);
    GroundCamera->SetAbsolute(true,true,true);
    GroundCamera->SetAutoActivate(false);
    FpvCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("FpvCamera"));
    FpvCamera->SetupAttachment(Body);
    FpvCamera->SetRelativeLocation(FVector(76,0,14));
    FpvCamera->SetFieldOfView(120); // wide FOV + barrel PP = fisheye FPV lens
    FpvCamera->SetAutoActivate(false);
    ActorCamera = CreateDefaultSubobject<UCameraComponent>(TEXT("ActorCamera"));
    ActorCamera->SetupAttachment(Body);
    ActorCamera->SetAbsolute(true,true,true);
    ActorCamera->SetAutoActivate(false);
    // Atmospheric parhelion: a huge unlit additive sphere that follows the
    // camera and renders halo/sun-dogs in WORLD space (depth-tested), so
    // terrain and clouds genuinely occlude it — not a screen-space overlay.
    SkyDome = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("SkyParhelionDome"));
    SkyDome->SetupAttachment(Camera);
    SkyDome->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SkyDome->SetCastShadow(false);
    // Wind motes live in WORLD space (absolute transform), anchored around the
    // camera each tick. Attaching to the moving body and marking the component
    // absolute keeps instance transforms == world transforms.
    WindMotes = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("WindMotes"));
    WindMotes->SetupAttachment(Body);
    WindMotes->SetAbsolute(true, true, true);
    WindMotes->SetMobility(EComponentMobility::Movable);
    WindMotes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    WindMotes->SetCastShadow(false);
    // Wingtip water splash: a pool of expanding translucent rings on the water
    // surface plus a short Niagara mist burst. World-space, camera-independent.
    WaterRipples = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("WaterRipples"));
    WaterRipples->SetupAttachment(Body);
    WaterRipples->SetAbsolute(true, true, true);
    WaterRipples->SetMobility(EComponentMobility::Movable);
    WaterRipples->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    WaterRipples->SetCastShadow(false);
    WaterSplashFX = CreateDefaultSubobject<UNiagaraComponent>(TEXT("WaterSplashFX"));
    WaterSplashFX->SetupAttachment(Body);
    WaterSplashFX->SetAutoActivate(false);
    WaterSplashFX->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    WaterSplashFX->SetCastShadow(false);
    WaterDroplets = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("WaterDroplets"));
    WaterDroplets->SetupAttachment(Body);
    WaterDroplets->SetAbsolute(true, true, true);
    WaterDroplets->SetMobility(EComponentMobility::Movable);
    WaterDroplets->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    WaterDroplets->SetCastShadow(false);
    // Negative X scale flips the sphere's winding so the camera (which sits at
    // the sphere's centre, i.e. INSIDE it) sees FRONT faces even if the
    // additive material's two-sided flag is not honoured in the translucency
    // pass. Unlit additive output is winding-agnostic, so this is safe.
    SkyDome->SetRelativeScale3D(FVector(-160, 160, 160)); // sphere r=50 -> 8000
    static ConstructorHelpers::FObjectFinder<UStaticMesh> SphereMesh(
        TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    if (SphereMesh.Succeeded())
    {
        SkyDome->SetStaticMesh(SphereMesh.Object);
    }
    AutoPossessPlayer = EAutoReceiveInput::Player0;
    // Default hangar tuning = the reference kestrel hardware (VOTIK PTK 7465
    // Plus flap servo driven at its 8.4 V HV rating, 2S full-charge pack) plus
    // the simulator's controller base. LoadFlightPreferences may override these
    // before the first ApplyTuning.
    Tuning.servo_no_load_speed_deg_s = 857;
    Tuning.servo_stall_torque_nm = 0.735f;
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
ABorn2FlapFlightPawn::~ABorn2FlapFlightPawn() = default;
namespace
{
float TuningClamp(ETuningField Field, float Value)
{
    switch (Field)
    {
    case ETuningField::ServoSpeed:        return FMath::Clamp(Value, 100.f, 2400.f);
    case ETuningField::StallTorque:       return FMath::Clamp(Value, 0.05f, 20.f);
    case ETuningField::Backdrive:         return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::BatteryVoltage:    return FMath::Clamp(Value, 3.7f, 22.2f);
    case ETuningField::BatteryResistance: return FMath::Clamp(Value, 0.01f, 0.5f);
    case ETuningField::BatteryCapacity:   return FMath::Clamp(Value, 0.1f, 5.f);
    case ETuningField::BatteryCRating:    return FMath::Clamp(Value, 1.f, 200.f);
    case ETuningField::BatteryBurstCRating: return FMath::Clamp(Value, 1.f, 400.f);
    case ETuningField::FlapBaseFreq:      return FMath::Clamp(Value, 10.f, 200.f);
    case ETuningField::TailElevatorAngle:    return FMath::Clamp(Value, -15.f, 15.f);
    case ETuningField::GlideAngle:        return FMath::Clamp(Value, -15.f, 15.f);
    case ETuningField::StrokeFerocity:    return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::AileronScale:      return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::ElevatorScale:     return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::FlapCentre:        return FMath::Clamp(Value, -15.f, 15.f);
    case ETuningField::VerticalMountAngle: return FMath::Clamp(Value, -15.f, 15.f);
    case ETuningField::ReturnFerocity:    return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::YawScale:          return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::StrokeSkew:        return FMath::Clamp(Value, -100.f, 100.f);
    case ETuningField::ReturnSkew:        return FMath::Clamp(Value, -100.f, 100.f);
    case ETuningField::ShapeMix:          return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::ThrottleThrustShapeMix: return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::ThrottleThrustExpo: return FMath::Clamp(Value, -100.f, 100.f);
    case ETuningField::AileronSkewMix:    return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::ThrottleSkewRateMix: return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::AileronSkewRateMix: return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::ElevatorFerocityMix: return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::LeftWingCamberBias:
    case ETuningField::RightWingCamberBias: return FMath::Clamp(Value, -1.f, 1.f);
    case ETuningField::ShoulderLeverArm:    return FMath::Clamp(Value, -20.f, 50.f);
    case ETuningField::HandWingLeverArm:    return FMath::Clamp(Value, 5.f, 50.f);
    case ETuningField::WristSpringSoftness: return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::GearboxFlapAmplitude: return FMath::Clamp(Value, 5.f, 70.f);
    case ETuningField::GearboxFlapDihedral:  return FMath::Clamp(Value, -20.f, 20.f);
    case ETuningField::GearboxElevonAngle:   return FMath::Clamp(Value, -45.f, 45.f);
    case ETuningField::GearboxMotor:         return FMath::Clamp(Value, 0.f, 7.f);
    case ETuningField::GearboxGearRatio:     return FMath::Clamp(Value, 2.f, 150.f);
    case ETuningField::TailAileronMix:       return FMath::Clamp(Value, -100.f, 100.f);
    case ETuningField::TailElevatorMix:      return FMath::Clamp(Value, -100.f, 100.f);
    case ETuningField::TailRudderMix:        return FMath::Clamp(Value, -100.f, 100.f);
    case ETuningField::PhaseShift:           return FMath::Clamp(Value, -180.f, 180.f);
    case ETuningField::BackStrokeScale:      return FMath::Clamp(Value, 0.f, 100.f);
    case ETuningField::BackCentre:           return FMath::Clamp(Value, -40.f, 40.f);
    case ETuningField::BackAileronScale:     return FMath::Clamp(Value, 0.f, 100.f);
    default: return 0.f;
    }
}
} // namespace
float ABorn2FlapFlightPawn::GetTuning(ETuningField Field) const
{
    switch (Field)
    {
    case ETuningField::ServoSpeed:        return float(Tuning.servo_no_load_speed_deg_s);
    case ETuningField::StallTorque:       return float(Tuning.servo_stall_torque_nm);
    case ETuningField::Backdrive:         return float(Tuning.servo_backdrive_deg_s_nm);
    case ETuningField::BatteryVoltage:    return float(Tuning.battery_voltage);
    case ETuningField::BatteryResistance: return float(Tuning.battery_resistance_ohm);
    case ETuningField::BatteryCapacity:   return float(Tuning.battery_capacity_ah);
    case ETuningField::BatteryCRating:    return float(Tuning.battery_c_rating);
    case ETuningField::BatteryBurstCRating: return float(Tuning.battery_burst_c_rating);
    case ETuningField::FlapBaseFreq:      return float(Tuning.flap_base_freq_dhz);
    case ETuningField::TailElevatorAngle:    return float(Tuning.tail_elevator_angle_deg);
    case ETuningField::GlideAngle:        return float(Tuning.glide_angle_deg);
    case ETuningField::StrokeFerocity:    return float(Tuning.stroke_ferocity);
    case ETuningField::AileronScale:      return float(Tuning.aileron_scale);
    case ETuningField::ElevatorScale:     return float(Tuning.elevator_scale);
    case ETuningField::FlapCentre:        return float(Tuning.flap_centre_deg);
    case ETuningField::VerticalMountAngle: return float(Tuning.vertical_mount_angle_deg);
    case ETuningField::ReturnFerocity:    return float(Tuning.return_ferocity);
    case ETuningField::YawScale:          return float(Tuning.yaw_scale);
    case ETuningField::StrokeSkew:        return float(Tuning.stroke_skew_percent);
    case ETuningField::ReturnSkew:        return float(Tuning.return_skew_percent);
    case ETuningField::ShapeMix:          return float(Tuning.shape_mix_percent);
    case ETuningField::ThrottleThrustShapeMix: return float(Tuning.throttle_thrust_shape_mix_percent);
    case ETuningField::ThrottleThrustExpo: return float(Tuning.throttle_thrust_expo_percent);
    case ETuningField::AileronSkewMix:    return float(Tuning.aileron_skew_mix_percent);
    case ETuningField::ThrottleSkewRateMix: return float(Tuning.throttle_skew_rate_mix_percent);
    case ETuningField::AileronSkewRateMix: return float(Tuning.aileron_skew_rate_mix_percent);
    case ETuningField::ElevatorFerocityMix: return float(Tuning.elevator_ferocity_mix_percent);
    case ETuningField::LeftWingCamberBias: return LeftWingCamberBiasPercent;
    case ETuningField::RightWingCamberBias: return RightWingCamberBiasPercent;
    case ETuningField::ShoulderLeverArm:    return ArticulatedShoulderLeverArmMm;
    case ETuningField::HandWingLeverArm:    return ArticulatedHandWingLeverArmMm;
    case ETuningField::WristSpringSoftness: return ArticulatedWristSpringSoftness;
    case ETuningField::GearboxFlapAmplitude: return GearboxFlapAmplitudeDeg;
    case ETuningField::GearboxFlapDihedral:  return GearboxFlapDihedralDeg;
    case ETuningField::GearboxElevonAngle:   return GearboxElevonAngleDeg;
    case ETuningField::GearboxMotor:         return float(GearboxMotorIndex);
    case ETuningField::GearboxGearRatio:     return GearboxGearRatioValue;
    case ETuningField::TailAileronMix:       return TailAileronMixValue;
    case ETuningField::TailElevatorMix:      return TailElevatorMixValue;
    case ETuningField::TailRudderMix:        return TailRudderMixValue;
    case ETuningField::PhaseShift:           return float(Tuning.phase_shift_deg);
    case ETuningField::BackStrokeScale:      return float(Tuning.back_stroke_scale);
    case ETuningField::BackCentre:           return float(Tuning.back_centre_deg);
    case ETuningField::BackAileronScale:     return float(Tuning.back_aileron_scale);
    default: return 0.f;
    }
}
void ABorn2FlapFlightPawn::SetTuning(ETuningField Field, float Value)
{
    if (!FMath::IsFinite(Value)) return;
    Value = TuningClamp(Field, Value);
    switch (Field)
    {
    case ETuningField::ServoSpeed:        Tuning.servo_no_load_speed_deg_s = Value; break;
    case ETuningField::StallTorque:       Tuning.servo_stall_torque_nm = Value; break;
    case ETuningField::Backdrive:         Tuning.servo_backdrive_deg_s_nm = Value; break;
    case ETuningField::BatteryVoltage:    Tuning.battery_voltage = Value; break;
    case ETuningField::BatteryResistance: Tuning.battery_resistance_ohm = Value; break;
    case ETuningField::BatteryCapacity:   Tuning.battery_capacity_ah = Value; break;
    case ETuningField::BatteryCRating:    Tuning.battery_c_rating = Value; break;
    case ETuningField::BatteryBurstCRating: Tuning.battery_burst_c_rating = FMath::Max(Value, Tuning.battery_c_rating); break;
    case ETuningField::FlapBaseFreq:      Tuning.flap_base_freq_dhz = Value; break;
    case ETuningField::TailElevatorAngle:    Tuning.tail_elevator_angle_deg = Value; break;
    case ETuningField::GlideAngle:        Tuning.glide_angle_deg = Value; break;
    case ETuningField::StrokeFerocity:    Tuning.stroke_ferocity = Value; break;
    case ETuningField::AileronScale:      Tuning.aileron_scale = Value; break;
    case ETuningField::ElevatorScale:     Tuning.elevator_scale = Value; break;
    case ETuningField::FlapCentre:        Tuning.flap_centre_deg = Value; break;
    case ETuningField::VerticalMountAngle: Tuning.vertical_mount_angle_deg = Value; break;
    case ETuningField::ReturnFerocity:    Tuning.return_ferocity = Value; break;
    case ETuningField::YawScale:          Tuning.yaw_scale = Value; break;
    case ETuningField::StrokeSkew:        Tuning.stroke_skew_percent = Value; break;
    case ETuningField::ReturnSkew:        Tuning.return_skew_percent = Value; break;
    case ETuningField::ShapeMix:          Tuning.shape_mix_percent = Value; break;
    case ETuningField::ThrottleThrustShapeMix: Tuning.throttle_thrust_shape_mix_percent = Value; break;
    case ETuningField::ThrottleThrustExpo: Tuning.throttle_thrust_expo_percent = Value; break;
    case ETuningField::AileronSkewMix:    Tuning.aileron_skew_mix_percent = Value; break;
    case ETuningField::ThrottleSkewRateMix: Tuning.throttle_skew_rate_mix_percent = Value; break;
    case ETuningField::AileronSkewRateMix: Tuning.aileron_skew_rate_mix_percent = Value; break;
    case ETuningField::ElevatorFerocityMix: Tuning.elevator_ferocity_mix_percent = Value; break;
    case ETuningField::LeftWingCamberBias: LeftWingCamberBiasPercent = Value; break;
    case ETuningField::RightWingCamberBias: RightWingCamberBiasPercent = Value; break;
    case ETuningField::ShoulderLeverArm:    ArticulatedShoulderLeverArmMm = Value; ApplyArticulation(); break;
    case ETuningField::HandWingLeverArm:    ArticulatedHandWingLeverArmMm = Value; ApplyArticulation(); break;
    case ETuningField::WristSpringSoftness: ArticulatedWristSpringSoftness = Value; ApplyArticulation(); break;
    case ETuningField::GearboxFlapAmplitude: GearboxFlapAmplitudeDeg = Value; ApplyPropulsion(); break;
    case ETuningField::GearboxFlapDihedral:  GearboxFlapDihedralDeg = Value; ApplyPropulsion(); break;
    case ETuningField::GearboxElevonAngle:   GearboxElevonAngleDeg = Value; break;
    case ETuningField::GearboxMotor:         GearboxMotorIndex = FMath::RoundToInt(Value); ApplyPropulsion(); break;
    case ETuningField::GearboxGearRatio:     GearboxGearRatioValue = Value; ApplyPropulsion(); break;
    case ETuningField::TailAileronMix:       TailAileronMixValue = Value; ApplyPropulsion(); break;
    case ETuningField::TailElevatorMix:      TailElevatorMixValue = Value; ApplyPropulsion(); break;
    case ETuningField::TailRudderMix:        TailRudderMixValue = Value; ApplyPropulsion(); break;
    case ETuningField::PhaseShift:           Tuning.phase_shift_deg = Value; break;
    case ETuningField::BackStrokeScale:      Tuning.back_stroke_scale = Value; break;
    case ETuningField::BackCentre:           Tuning.back_centre_deg = Value; break;
    case ETuningField::BackAileronScale:     Tuning.back_aileron_scale = Value; break;
    default: return;
    }
    ApplyTuning();
    SaveTuningPreference(Field);
}
void ABorn2FlapFlightPawn::UpdateArthur(float Dt)
{
    if (!ArthurNeckPivot && !ArthurLeftLeg && !ArthurRightLeg)
        return;
    // Neck servo: the head yaws to follow the pilot's yaw command (the
    // "turns left/right" servo), smoothly eased. The flat crest fin on the head
    // makes this yaw act as a front rudder.
    // Neck servo: head yaw. INVERTED — stick-yaw-right now turns the head the
    // same direction as the other birds (the whole response was reversed).
    ArthurHeadYawDeg = FMath::FInterpTo(ArthurHeadYawDeg, YawInput * -40.f, Dt, 8.f);
    if (ArthurNeckPivot) ArthurNeckPivot->SetRelativeRotation(FRotator(0, ArthurHeadYawDeg, 0));
    // Two leg servos now articulate in TWO axes: pitch (both legs raise/lower
    // together = elevator) + aileron (asymmetric = roll) plus YAW (sideways
    // splay/spread) so the legs move outboard/parallel rather than crossing the
    // body. A passive "membrane-follow" term rides the wing root twist so the
    // legs flex with the membrane instead of holding rigid against it.
    const float LegPitch = PitchInput * -40.f;   // up/down (was -30: more range)
    const float LegRoll  = RollInput * 30.f;     // asymmetric (was 24)
    const float LegYaw   = YawInput * -28.f;     // sideways articulation (NEW)
    // Read the aeroelastic shape first so the legs can follow it.
    B2F_WingSection LeftShape[B2F_WING_STATIONS] = {};
    B2F_WingSection RightShape[B2F_WING_STATIONS] = {};
    const bool bHaveShape = MathBridge && MathBridge->ReadWingShape(LeftShape, RightShape);
    // Passive membrane-follow: the leg hinge is glued to the membrane root, so
    // when the membrane twists the leg tips tilt with it (small, damped band).
    const float FollowTwist = bHaveShape
        ? FMath::Clamp(float(RightShape[0].twist_elastic_rad) * 25.f, -18.f, 18.f)
        : 0.f;
    if (ArthurLeftLeg)  ArthurLeftLeg->SetRelativeRotation(FRotator(LegPitch + LegRoll + FollowTwist,  LegYaw, 0));
    if (ArthurRightLeg) ArthurRightLeg->SetRelativeRotation(FRotator(LegPitch - LegRoll + FollowTwist, -LegYaw, 0));
    // The membrane hind edge is ATTACHED to the legs (pterosaur): the full
    // waist->ankle lever arm converts the leg angle into hind-edge Z, same sign.
    const float LegLengthCm = 135.f;
    const float LeftReflex  = -LegLengthCm * FMath::Sin(FMath::DegreesToRadians(LegPitch + LegRoll));
    const float RightReflex = -LegLengthCm * FMath::Sin(FMath::DegreesToRadians(LegPitch - LegRoll));
    // Leg reflex is an INBOARD (root -> waist) hind-edge flap: weight it by the
    // inboard reflex fade (1 at root -> 0 at the 90 cm waist), per solver station.
    auto InboardReflexFrac = [](float SpanFrac)
    {
        const float t = FMath::Clamp(1.0f - SpanFrac / 0.40f, 0.f, 1.f);  // 0.40 = 90/225 waist
        return t * t * (3.f - 2.f * t);
    };
    double LeftReflexM[B2F_WING_STATIONS] = {};
    double RightReflexM[B2F_WING_STATIONS] = {};
    for (int32 I = 0; I < B2F_WING_STATIONS; ++I)
    {
        const float SpanFrac = (float(I) + 0.5f) / float(B2F_WING_STATIONS);
        const float W = InboardReflexFrac(SpanFrac);
        LeftReflexM[I]  = (double(LeftReflex)  / 100.0) * W;
        RightReflexM[I] = (double(RightReflex) / 100.0) * W;
    }
    // 2D point-to-point tension membrane: one smooth chord x span deflection grid
    // per wing, solved in the Haskell core (the "multipoint membrane").
    constexpr int32 MembraneN = B2F_MEMBRANE_CHORD * B2F_WING_STATIONS;
    double LeftGrid[MembraneN] = {};
    double RightGrid[MembraneN] = {};
    const bool bHaveMembrane = MathBridge
        && MathBridge->ReadWingMembrane(LeftGrid, RightGrid, LeftReflexM, RightReflexM);
    const double* LeftMembrane = bHaveMembrane ? LeftGrid : nullptr;
    const double* RightMembrane = bHaveMembrane ? RightGrid : nullptr;
    UpdateArthurWingReflex(ArthurLeftWing,  ArthurLeftWingData,  LeftMembrane,  bHaveShape ? LeftShape  : nullptr);
    UpdateArthurWingReflex(ArthurRightWing, ArthurRightWingData, RightMembrane, bHaveShape ? RightShape : nullptr);
    // The arm foam pads ride the leading-edge spar; they follow the same membrane
    // (their vertices sit at the LE, where the waist-hinged reflex is zero anyway).
    UpdateArthurWingReflex(ArthurLeftArmFoam,  ArthurLeftArmFoamData,  LeftMembrane,  bHaveShape ? LeftShape  : nullptr);
    UpdateArthurWingReflex(ArthurRightArmFoam, ArthurRightArmFoamData, RightMembrane, bHaveShape ? RightShape : nullptr);
}

void ABorn2FlapFlightPawn::UpdateArthurWingReflex(UProceduralMeshComponent* Mesh, FMantaTailMeshData& Data,
                                                  const double* MembraneGrid, const B2F_WingSection* Shape)
{
    if (!Mesh)
        return;
    // Arthurdactylus half-span in mesh cm (must match BuildArthur's ArthurHalfSpanCm).
    const float HalfSpanCm = 225.0f;
    // Per-station field sampler (twist/bend), station = V*16 - 0.5 like ApplyShape.
    auto SampleField = [&](double (B2F_WingSection::*Field), double V) -> double
    {
        const double St = FMath::Clamp(V * double(B2F_WING_STATIONS) - 0.5, 0.0, double(B2F_WING_STATIONS) - 1.0);
        const int32 I1 = FMath::Clamp(FMath::FloorToInt(St), 0, int32(B2F_WING_STATIONS) - 1);
        const double T = FMath::Clamp(St - double(I1), 0.0, 1.0);
        const int32 I0 = FMath::Max(0, I1 - 1);
        const int32 I2 = FMath::Min(int32(B2F_WING_STATIONS) - 1, I1 + 1);
        const int32 I3 = FMath::Min(int32(B2F_WING_STATIONS) - 1, I1 + 2);
        const double P0 = Shape[I0].*Field;
        const double P1 = Shape[I1].*Field;
        const double P2 = Shape[I2].*Field;
        const double P3 = Shape[I3].*Field;
        const double T2 = T * T;
        const double T3 = T2 * T;
        return 0.5 * (2.0 * P1 + (P2 - P0) * T
                    + (2.0 * P0 - 5.0 * P1 + 4.0 * P2 - P3) * T2
                    + (3.0 * P1 - P0 - 3.0 * P2 + P3) * T3);
    };
    // Bilinear sample of the 9 x 16 membrane grid [m], row-major span outer.
    auto SampleMembrane = [](const double* Grid, double SpanFrac, double ChordFrac) -> double
    {
        constexpr int32 NC = B2F_MEMBRANE_CHORD;
        constexpr int32 NS = B2F_WING_STATIONS;
        const double sy = FMath::Clamp(SpanFrac * double(NS - 1), 0.0, double(NS - 1));
        const double sx = FMath::Clamp(ChordFrac * double(NC - 1), 0.0, double(NC - 1));
        const int32 i0 = FMath::FloorToInt(sy), i1 = FMath::Min(i0 + 1, NS - 1);
        const int32 j0 = FMath::FloorToInt(sx), j1 = FMath::Min(j0 + 1, NC - 1);
        const double ty = sy - double(i0), tx = sx - double(j0);
        const double z00 = Grid[i0 * NC + j0], z01 = Grid[i0 * NC + j1];
        const double z10 = Grid[i1 * NC + j0], z11 = Grid[i1 * NC + j1];
        const double z0 = z00 + (z01 - z00) * tx;
        const double z1 = z10 + (z11 - z10) * tx;
        return z0 + (z1 - z0) * ty;
    };
    const double RootGeo = Shape ? Shape[0].twist_geo_rad : 0.0;
    const double RootElastic = Shape ? Shape[0].twist_elastic_rad : 0.0;
    const double RootSpanFrac = Shape ? FMath::Max(Shape[0].span_fraction, 1e-9) : 1e-3;
    TArray<FVector> Positions = Data.Positions;
    for (int32 I = 0; I < Positions.Num(); ++I)
    {
        const FVector P = Data.Positions[I];
        const double V = FMath::Clamp(double(FMath::Abs(P.Y)) / double(HalfSpanCm), 0.0, 1.0);
        double Zcm = 0.0;
        if (MembraneGrid)
        {
            // Local chord (m) at this span normalises the chordwise grid axis so
            // the LE->TE mapping follows the planform (chord varies along span).
            const double LocalChordM = Shape ? SampleField(&B2F_WingSection::chord_m, V) : 0.78;
            const double ChordFrac = LocalChordM > 1e-3
                ? FMath::Clamp(-double(P.X) / (LocalChordM * 100.0), 0.0, 1.0) : 0.0;
            Zcm = SampleMembrane(MembraneGrid, V, ChordFrac) * 100.0;  // m -> cm
        }
        else if (Shape)
        {
            const double Geo  = SampleField(&B2F_WingSection::twist_geo_rad, V) - RootGeo;
            const double Elas = SampleField(&B2F_WingSection::twist_elastic_rad, V) - RootElastic;
            const double Theta = FMath::Clamp(Geo + Elas, -1.2, 1.2);
            const double RootRamp = FMath::Clamp(V / RootSpanFrac, 0.0, 1.0);
            const double BendCm = SampleField(&B2F_WingSection::bend_m, V) * 100.0 * RootRamp;
            const double WaistX = -33.0;
            const double ChordW = FMath::Clamp((-P.X - 33.0) / 33.0, 0.0, 1.0);
            const double Th = Theta * ChordW;
            const double S = FMath::Sin(Th), C = FMath::Cos(Th);
            Positions[I].X = float(WaistX + (P.X - WaistX) * C - P.Z * S);
            Zcm = float((P.X - WaistX) * S + P.Z * C + BendCm);
        }
        Positions[I].Z = float(P.Z + Zcm);
    }

    // Recompute per-triangle normals, preserving each face's front/back sign
    // (the same scheme as the flexible manta tail).
    TArray<FVector> Normals = Data.Normals;
    for (int32 I = 0; I + 2 < Data.Triangles.Num(); I += 3)
    {
        const int32 A = Data.Triangles[I];
        const int32 B = Data.Triangles[I + 1];
        const int32 C = Data.Triangles[I + 2];
        FVector N = FVector::CrossProduct(Positions[C] - Positions[A], Positions[B] - Positions[A]).GetSafeNormal();
        if (N.IsNearlyZero()) N = FVector(0.f, 0.f, 1.f);
        if ((N | Normals[A]) < 0.f) N = -N;
        Normals[A] = N; Normals[B] = N; Normals[C] = N;
    }

    Mesh->UpdateMeshSection_LinearColor(0, Positions, Normals, Data.UV, Data.Colors, {});
}

void ABorn2FlapFlightPawn::UpdateGearboxKestrel(float Dt)
{
    (void)Dt;
    if (BirdModel != 8 && BirdModel != 9) return;
    // The gearbox crank is solved in the MATH core (a real one-motor drive, not a
    // C++ visual hack): both wings flap identically at the fixed amplitude and
    // dihedral set in the flight desk. The flap angles arrive via LeftFlap/RightFlap
    // (identical for a fixed crank). Throttle controls cadence only, through the
    // motor's torque-speed curve. The split elevons hold their flight-desk V-angle
    // (+dihedral / -anhedral) plus the solver's tail-only control.
    const float FlapL = (float)LeftFlap;
    const float FlapR = (float)RightFlap;
    if (GearboxKestrelLeftShoulder)  GearboxKestrelLeftShoulder->SetRelativeRotation(FRotator(0.f, 0.f, FlapL));
    if (GearboxKestrelRightShoulder) GearboxKestrelRightShoulder->SetRelativeRotation(FRotator(0.f, 0.f, -FlapR));
    if (GearboxArticulatedLeftShoulder)  GearboxArticulatedLeftShoulder->SetRelativeRotation(FRotator(0.f, 0.f, FlapL));
    if (GearboxArticulatedRightShoulder) GearboxArticulatedRightShoulder->SetRelativeRotation(FRotator(0.f, 0.f, -FlapR));
    // Split elevons: the tail is an inverted-V ruddervator. The V-angle
    // (dihedral/anhedral) is applied to a shared V-node per side; the elevon
    // hangs below it and pitches about that (now tilted) spanwise hinge, so the
    // surfaces deflect ALONG the set V axis — not the horizontal. Common pitch +
    // roll/yaw differential come from the solver.
    double CommonDeg = 0.0, DiffDeg = 0.0;
    const bool bHaveElevons = MathBridge && MathBridge->GetGearboxElevons(CommonDeg, DiffDeg);
    const float LeftPitch  = bHaveElevons ? (float)(CommonDeg + DiffDeg) : 0.f;
    const float RightPitch = bHaveElevons ? (float)(CommonDeg - DiffDeg) : 0.f;
    if (GearboxKestrelLeftTailV)  GearboxKestrelLeftTailV->SetRelativeRotation(FRotator(0.f, 0.f, GearboxElevonAngleDeg));
    if (GearboxKestrelRightTailV) GearboxKestrelRightTailV->SetRelativeRotation(FRotator(0.f, 0.f, -GearboxElevonAngleDeg));
    if (GearboxKestrelLeftElevon)  GearboxKestrelLeftElevon->SetRelativeRotation(FRotator(LeftPitch, 0.f, 0.f));
    if (GearboxKestrelRightElevon) GearboxKestrelRightElevon->SetRelativeRotation(FRotator(RightPitch, 0.f, 0.f));
    if (GearboxArticulatedLeftTailV)  GearboxArticulatedLeftTailV->SetRelativeRotation(FRotator(0.f, 0.f, GearboxElevonAngleDeg));
    if (GearboxArticulatedRightTailV) GearboxArticulatedRightTailV->SetRelativeRotation(FRotator(0.f, 0.f, -GearboxElevonAngleDeg));
    if (GearboxArticulatedLeftElevon)  GearboxArticulatedLeftElevon->SetRelativeRotation(FRotator(LeftPitch, 0.f, 0.f));
    if (GearboxArticulatedRightElevon) GearboxArticulatedRightElevon->SetRelativeRotation(FRotator(RightPitch, 0.f, 0.f));
}

void ABorn2FlapFlightPawn::ApplyPropulsion()
{
    if (!MathBridge || !MathBridge->IsReady()) return;
    // Model 8 (gearbox kestrel), 9 (gearbox + articulation) and 11
    // (Arthurdactylus — the giant gearbox ornithopter) share one motor crank
    // with fixed amplitude/dihedral, tail-only control. Every other bird keeps
    // the two-servo drive.
    const bool bGearbox = (BirdModel == 8 || BirdModel == 9 || BirdModel == 11);
    if (bGearbox)
    {
        const int32 Idx = FMath::Clamp(GearboxMotorIndex, 0, born2flap::motor::PresetCount - 1);
        const born2flap::motor::FMotorPreset& P = born2flap::motor::Presets[Idx];
        // 6 doubles: [kv_rpm_per_v, stall_torque_nm, stall_current_a,
        //             rotor_inertia, reference_voltage, gear_ratio]
        const double MotorConfig[6] =
        {
            P.Kv,
            P.StallTorqueNm,
            P.StallCurrentA,
            P.RotorInertia,
            P.ReferenceVoltage,
            double(GearboxGearRatioValue),
        };
        MathBridge->SetPropulsion(1u, MotorConfig, GearboxFlapAmplitudeDeg, GearboxFlapDihedralDeg, GearboxElevonAngleDeg);
    }
    else
    {
        MathBridge->SetPropulsion(0u, nullptr, 0.0, 0.0, 0.0);
    }
    // Split-elevon V-tail mixer weights (shared by gearbox and any servo bird
    // carrying a split tail). Kept independent of the wing authority scales.
    MathBridge->SetVtailMix(TailAileronMixValue, TailElevatorMixValue, TailRudderMixValue);
    ApplyArticulation();
}

void ABorn2FlapFlightPawn::ApplyArticulation()
{
    if (!MathBridge || !MathBridge->IsReady()) return;
    // Models 7 (articulated servo kestrel) and 9 (gearbox + articulation) carry
    // the wrist hinge. The fold is solved in the MATH core as a spring-lay
    // equilibrium (spring rest follows the flap, aero load lifts the hand wing
    // back toward straight); this just publishes the spring parameters.
    const bool bArticulated = (BirdModel == 7 || BirdModel == 9);
    if (!bArticulated)
    {
        MathBridge->SetArticulation(0u, 0.15, 35.0, 0.0);
        return;
    }
    const float SL = ArticulatedShoulderLeverArmMm;
    const float HL = ArticulatedHandWingLeverArmMm;
    const float MaxFoldDeg = FMath::Clamp(35.f * (1.f + SL / 20.f) * (17.5f / HL), 0.f, 90.f);
    // Engagement flap angle (negated). Positive shoulder-lever arm shifts the
    // fold engagement ABOVE the horizontal (dihedral/upstroke): 0.4 deg/mm =>
    // +50 mm engages from ~20 deg above horizontal (the whole upstroke),
    // -20 mm engages ~8 deg below horizontal. 0 mm = horizontal.
    const float EngageDeg = -0.4f * SL;
    const double SpringK = FMath::Lerp(0.28, 0.02, double(ArticulatedWristSpringSoftness) * 0.01);
    MathBridge->SetArticulation(1u, SpringK, MaxFoldDeg, double(EngageDeg));
}
void ABorn2FlapFlightPawn::ApplyTuning()
{
    // Mass changes the dry mass properties. Wing size comes from the selected
    // model's visible outline and must not shrink when the mass slider moves.
    Tuning.body_mass_kg = BodyMassKg;
    if (MathBridge && MathBridge->IsReady())
    {
        MathBridge->Reconfigure(Tuning);
        const bool bCamberApplied = MathBridge->SetWingCamberBias(LeftWingCamberBiasPercent * .01, RightWingCamberBiasPercent * .01);
        const bool bSolverApplied = MathBridge->SetSolverQuality(SolverTolerance, SolverMaxIterations);
        const bool bWakeApplied = MathBridge->SetWakeResolution(WakeShedHz, WakeLifespanSeconds);
        const bool bAeroDetailApplied = MathBridge->SetAeroDetail(AeroDetail);
        const bool bWakeModelApplied = MathBridge->SetWakeModel(WakeModel);
        // Strip resolution rebuilds the wing's station/elastic tables + strip
        // memory, so only re-apply on an actual change (avoids resetting the
        // aeroelastic history mid-flight when other tuning knobs call ApplyTuning).
        const bool bStripsApplied =
            MathBridge->GetStripCount() != StripResolution && MathBridge->SetStripResolution(StripResolution);
        UE_LOG(LogTemp, Display, TEXT("FlightSolverQuality tolerance=%.2e maxIter=%d rateHz=%d wakeHz=%.0f wakeLife=%.2f aeroDetail=%d wakeModel=%d strips=%d stripsApplied=%d applied=%d wakeApplied=%d"),
            SolverTolerance, SolverMaxIterations, SolverRateHz, WakeShedHz, WakeLifespanSeconds, AeroDetail, WakeModel, StripResolution, bStripsApplied ? 1 : 0, bSolverApplied ? 1 : 0, bWakeApplied ? 1 : 0);
        UE_LOG(LogTemp, Display, TEXT("FlightAirfoilBias leftPercent=%.4f rightPercent=%.4f applied=%d strokeFerocity=%.3f returnFerocity=%.3f"),
            LeftWingCamberBiasPercent, RightWingCamberBiasPercent, bCamberApplied ? 1 : 0, Tuning.stroke_ferocity, Tuning.return_ferocity);
        B2F_MassProperties Props{};
        if (MathBridge->ReadMassProperties(-double(CgOffsetMm)/1000.0, Props))
        {
            const FVector Tensor(Props.dry_inertia_kg_m2[0], Props.dry_inertia_kg_m2[1], Props.dry_inertia_kg_m2[2]);
            DryRollInertiaKgM2 = Props.dry_inertia_kg_m2[0];
            MathBridge->SetMassFrame(-double(CgOffsetMm)/1000.0, Props.dry_inertia_kg_m2[1], Props.dry_inertia_kg_m2[2]);
            // Defensive guard: a degenerate dry tensor (NaN/Inf or any axis <= 0,
            // e.g. a backend that returned an uninitialised/garbage struct) turns a
            // 0.001 Nm aero torque into ~3000°/s of tumble and re-trips the safety
            // reset every tick. When the tensor is bad, keep Chaos' geometric
            // inertia instead of overwriting it with garbage.
            const bool bTensorOk = !Tensor.ContainsNaN() && Tensor.X > 0.0 && Tensor.Y > 0.0 && Tensor.Z > 0.0;
            if (bTensorOk)
            {
                FPhysicsCommand::ExecuteWrite(Body->GetBodyInstance()->ActorHandle, [&](const FPhysicsActorHandle& Actor)
                {
                    FPhysicsInterface::SetMassSpaceInertiaTensor_AssumesLocked(Actor, Tensor * 10000.0);
                });
            }
            else
            {
                UE_LOG(LogTemp, Warning, TEXT("FlightComponentMass DEGENERATE tensor=%s — keeping Chaos geometric inertia"), *Tensor.ToString());
            }
            UE_LOG(LogTemp, Display, TEXT("FlightComponentMass total=%.4f fuselage=%.4f eachWing=%.4f tail=%.4f dryInertia=%s bodyInertiaKgM2=%s"),
                Props.total_mass_kg, Props.fuselage_mass_kg, Props.wing_mass_kg, Props.tail_mass_kg, *Tensor.ToString(),
                *(Body->GetInertiaTensor() / 10000.0).ToString());
        }

        // Defensive minimum-inertia floor: a degenerate tensor (a bad dry tensor
        // falling through to a thin-shell geometric inertia) turns a 0.001 Nm
        // aero torque into thousands of °/s of tumble and re-trips the safety
        // reset every tick (the Android 15 fps killer). Clamp each axis to a sane
        // floor so the body can never spin faster than the solver can stabilise.
        {
            const FVector CurI = Body->GetInertiaTensor() / 10000.0; // kg·m²
            const double Floor = 1e-4; // kg·m² — below a kestrel's real inertia, above degenerate
            const bool bDegenerate = CurI.ContainsNaN() || CurI.X < Floor || CurI.Y < Floor || CurI.Z < Floor;
            if (bDegenerate)
            {
                const FVector SafeI(FMath::Max(CurI.X, Floor), FMath::Max(CurI.Y, Floor), FMath::Max(CurI.Z, Floor));
                FPhysicsCommand::ExecuteWrite(Body->GetBodyInstance()->ActorHandle, [&](const FPhysicsActorHandle& Actor)
                {
                    FPhysicsInterface::SetMassSpaceInertiaTensor_AssumesLocked(Actor, SafeI * 10000.0);
                });
                UE_LOG(LogTemp, Warning, TEXT("FlightComponentMass inertia floored %s -> %s (kg·m²)"), *CurI.ToString(), *SafeI.ToString());
            }
        }
    }
}
void ABorn2FlapFlightPawn::ApplyBodyMass()
{
    if (!Body)
        return;
    // Re-clamp to the current craft's CG travel (model-dependent) so a length
    // change on model switch never leaves a stale, out-of-range offset.
    CgOffsetMm = FMath::Clamp(CgOffsetMm, -GetCgRangeMm(), GetCgRangeMm());
    Body->SetMassOverrideInKg(NAME_None, BodyMassKg, true);
    // CG is millimetres; Chaos' centre-of-mass offset is centimetres. + = aft in
    // the UI, and the body's +X points forward, so aft is -X.
    Body->SetCenterOfMass(FVector(-CgOffsetMm * 0.1f, 0.f, 0.f));
    ApplyTuning();
}
void ABorn2FlapFlightPawn::BuildGeometry()
{
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Sphere(TEXT("/Engine/BasicShapes/Sphere.Sphere"));
    static ConstructorHelpers::FObjectFinder<UStaticMesh> Cone(TEXT("/Engine/BasicShapes/Cone.Cone"));
    VisualRoot = CreateDefaultSubobject<USceneComponent>(TEXT("Bird"));
    VisualRoot->SetupAttachment(Body);
    PrototypeRoot = CreateDefaultSubobject<USceneComponent>(TEXT("Prototype"));
    PrototypeRoot->SetupAttachment(VisualRoot);
    // Locations are centimetres; the root has unit scale.
    auto Part = [&](FName Name, USceneComponent *Parent, UStaticMesh *Mesh, FVector Loc, FVector Scale, FRotator Rot,
                    const TCHAR *Palette) {
        auto *C = CreateDefaultSubobject<UStaticMeshComponent>(Name);
        C->SetupAttachment(Parent);
        C->SetStaticMesh(Mesh);
        C->SetRelativeLocation(Loc);
        C->SetRelativeScale3D(Scale);
        C->SetRelativeRotation(Rot);
        // SetCollisionEnabled resolves the simple physical material via GEngine,
        // which is null during native CDO construction (the cook commandlet).
        // Skipping it on the template is safe: spawned instances re-run this
        // constructor without the ClassDefaultObject flag and disable collision.
        if (!HasAnyFlags(RF_ClassDefaultObject))
            C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        C->bNeverDistanceCull = true;
        C->ComponentTags.Add(FName(Palette));
        return C;
    };
    Part(TEXT("Fuselage"), PrototypeRoot, Sphere.Object, FVector::ZeroVector, FVector(.95, .27, .29),
         FRotator::ZeroRotator, TEXT("Ivory"));
    Part(TEXT("Head"), PrototypeRoot, Sphere.Object, FVector(40, 0, 12), FVector(.32, .25, .27), FRotator::ZeroRotator,
         TEXT("Teal"));
    Part(TEXT("Beak"), PrototypeRoot, Cone.Object, FVector(59, 0, 10), FVector(.12, .12, .3), FRotator(-90, 0, 0),
         TEXT("Gold"));
    Part(TEXT("TailBoom"), PrototypeRoot, Sphere.Object, FVector(-59, 0, 0), FVector(.65, .07, .07),
         FRotator::ZeroRotator, TEXT("Teal"));
    for (int Side : {-1, 1})
    {
        Part(*FString::Printf(TEXT("Eye%d"), Side), PrototypeRoot, Sphere.Object, FVector(48, Side * 10, 17),
             FVector(.065, .04, .065), FRotator::ZeroRotator, TEXT("Ink"));
        auto *Shoulder = CreateDefaultSubobject<USceneComponent>(*FString::Printf(TEXT("Shoulder%d"), Side));
        Shoulder->SetupAttachment(PrototypeRoot);
        Shoulder->SetRelativeLocation(FVector(3, Side * 12, 10));
        if (Side < 0)
            LeftShoulder = Shoulder;
        else
            RightShoulder = Shoulder;
        Part(*FString::Printf(TEXT("Tail%d"), Side), PrototypeRoot, Sphere.Object, FVector(-85, Side * 14, -3),
             FVector(.36, .42, .025), FRotator(0, 0, Side * 12), TEXT("Teal"));
    }
}
int32 ABorn2FlapFlightPawn::DefaultBirdModel() const
{
    // Every field owns a silhouette: the common kestrel hunts the Shiomori coast,
    // the RavenCrow rules the nature valley, and the Prototype trains in the
    // indoor arena. Loading a map therefore swaps the bird automatically.
    const auto* GameMode = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    if (GameMode && GameMode->IsDesertLevel())
        return 11;                      // Yunsha -> the giant Arthurdactylus
    if (GameMode && GameMode->IsVoidLevel())
        return 3;                       // Neon Abyss -> the neon turtle
    if (GameMode && GameMode->IsCoastLevel())
        return 2;                       // Shiomori Bay -> common kestrel
    if (GameMode && !GameMode->IsNatureLevel())
        return 1;                       // Training -> Prototype
    return 0;                           // Ravenstonefield / nature -> RavenCrow
}
void ABorn2FlapFlightPawn::BeginPlay()
{
    Super::BeginPlay();
    VectorOverlayHandle = UDebugDrawService::Register(TEXT("Game"),
        FDebugDrawDelegate::CreateUObject(this, &ABorn2FlapFlightPawn::DrawVectorOverlay));
    if (AudioSynth)
        AudioSynth->Start();
    PanelKeyProcessor = MakeShared<FPanelKeyInputProcessor>();
    if (FSlateApplication::IsInitialized())
        FSlateApplication::Get().RegisterInputPreProcessor(PanelKeyProcessor);
    ApplyBodyMass();
    MaybeStartTerrainWait();
    // Neon Abyss is a weightless aether: no gravity, dense-medium drag. Neutral
    // buoyancy keeps the turtle suspended; drag makes flap-pulses coast instead
    // of gliding. Set here so ResetFlight teleports never re-enable gravity.
    if (const auto* GM = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
    {
        if (GM->IsVoidLevel())
        {
            Body->SetEnableGravity(false);
            Body->SetLinearDamping(1.6f);
            Body->SetAngularDamping(4.0f);
        }
    }
    UE_LOG(LogTemp, Display, TEXT("FlightBody massKg=%.4f inertiaKgM2=%s"), Body->GetMass(),
           *(Body->GetInertiaTensor() / 10000.0).ToString());
    // Weather owns sky optics and exposure for all cameras in the world.
    Camera->PostProcessSettings.bOverride_AutoExposureMinBrightness = false;
    Camera->PostProcessSettings.bOverride_AutoExposureMaxBrightness = false;
    Camera->PostProcessSettings.bOverride_AutoExposureBias = false;
#if PLATFORM_ANDROID || PLATFORM_IOS
    // SkyAtmosphere is SM5-only and is skipped on mobile -> black sky. Show the
    // camera-following dome with the authored unlit gradient instead.
    if (SkyDome)
    {
        if (auto* SkyMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Birds/M_MobileSky")))
        {
            // M_MobileSky is authored in LDR; under the photometric sun the
            // auto-exposure crushes it to black (same root cause as the foam/surf
            // black). Re-drive the gradient in HDR via a MID so it reads as a
            // bright blue sky instead of a black void.
            if (auto* SkyMID = UMaterialInstanceDynamic::Create(SkyMat, SkyDome))
            {
                SkyMID->SetVectorParameterValue(TEXT("SkyZenith"),  FLinearColor(2000.f, 6800.f, 16400.f));
                SkyMID->SetVectorParameterValue(TEXT("SkyHorizon"), FLinearColor(12400.f, 15600.f, 18800.f));
                SkyDome->SetMaterial(0, SkyMID);
            }
            else
            {
                SkyDome->SetMaterial(0, SkyMat);
            }
        }
        else
        {
            UE_LOG(LogTemp, Warning, TEXT("FlightSky: /Game/Birds/M_MobileSky missing — run fix_kestrel_sky.py, sky stays black"));
        }
        SkyDome->SetVisibility(true);
    }
#else
    if (SkyDome) SkyDome->SetVisibility(false);
#endif
    Camera->PostProcessSettings.AutoExposureBias = 0;
    MotionBlurAmount = Born2FlapGraphics::LoadMotionBlur();
    Camera->PostProcessSettings.bOverride_MotionBlurAmount = true;
    Camera->PostProcessSettings.MotionBlurAmount = MotionBlurAmount;
    GroundCamera->PostProcessSettings = Camera->PostProcessSettings;
    GroundCamera->PostProcessSettings.MotionBlurAmount = MotionBlurAmount * 1.2f;
    GroundCamera->PostProcessSettings.bOverride_MotionBlurMax = true;
    GroundCamera->PostProcessSettings.MotionBlurMax = 5.f;
    GroundCamera->PostProcessSettings.bOverride_MotionBlurTargetFPS = true;
    GroundCamera->PostProcessSettings.MotionBlurTargetFPS = 60;
    FpvCamera->PostProcessSettings = GroundCamera->PostProcessSettings;
    FpvCamera->PostProcessSettings.MotionBlurAmount = MotionBlurAmount * 0.4f;
    ActorCamera->PostProcessSettings = Camera->PostProcessSettings;
    ActorCamera->PostProcessSettings.MotionBlurAmount = MotionBlurAmount * 1.2f;
    // Fisheye barrel-distortion lens for the onboard camera (created by the map
    // generator as /Game/UI/M_FpvFisheye). Absent asset -> fall back to a plain
    // perspective lens without breaking the FPV view.
    if (UMaterialInterface* Fisheye = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/UI/M_FpvFisheye")))
        FpvCamera->PostProcessSettings.AddBlendable(Fisheye, 1.0f);
    auto *Contact = NewObject<UPhysicalMaterial>(this);
    Contact->Friction = .8f;
    Contact->Restitution = 0;
    Contact->bOverrideRestitutionCombineMode = true;
    Contact->RestitutionCombineMode = EFrictionCombineMode::Min;
    Body->SetPhysMaterialOverride(Contact);
    Body->SetNotifyRigidBodyCollision(true);
    Body->OnComponentHit.AddDynamic(this, &ABorn2FlapFlightPawn::OnBodyHit);
    TArray<UStaticMeshComponent *> Parts;
    GetComponents(Parts);
    for (auto *Part : Parts)
        if (!Part->ComponentTags.IsEmpty())
        {
            const FString Path = TEXT("/Game/Training/M_") + Part->ComponentTags[0].ToString();
            if (auto *Material = LoadObject<UMaterialInterface>(nullptr, *Path))
                Part->SetMaterial(0, Material);
        }
    MathBridge = MakeUnique<FBorn2FlapMathBridge>();
    bSoakTest = FParse::Param(FCommandLine::Get(), TEXT("B2FSoakTest"));
    bRavenFlightTest = FParse::Param(FCommandLine::Get(), TEXT("B2FRavenFlightTest"));
    bHandlingTest = FParse::Param(FCommandLine::Get(), TEXT("B2FHandlingTest"));
    bFlightTest = bSoakTest || bRavenFlightTest || bHandlingTest || FParse::Param(FCommandLine::Get(), TEXT("B2FFlightTest"));
    bDesktopInputTest = FParse::Param(FCommandLine::Get(), TEXT("B2FDesktopInputTest"));
    bThrowAnimTest = FParse::Param(FCommandLine::Get(), TEXT("B2FThrowAnimTest"));
    if (!bFlightTest && !bDesktopInputTest)
        RcController = MakeUnique<FBorn2FlapRcController>();
    FParse::Value(FCommandLine::Get(), TEXT("B2FVectorView="), VectorView);
    VectorView = FMath::Clamp(VectorView, 0, 4);
    bVectors = VectorView != 0;
    BuildRavenCrow();
    for (int32 Side : {-1,1})
    {
        auto* Wing=NewObject<UBorn2FlapWingMesh>(this,*FString::Printf(TEXT("PrototypeMembrane%d"),Side));
        AddInstanceComponent(Wing);
        Wing->SetupAttachment(Side<0 ? LeftShoulder.Get() : RightShoulder.Get());
        Wing->RegisterComponent();
        Wing->InitializeWing(Side,1);
    }
    SetWingPaint(WingPaint);
    // Kestrel wing graphics: the authored membrane from the Inkscape SVG, applied
    // to the membrane-wing model (Design 2). The greyed underside is done in the
    // material via TwoSidedSign, so only the top texture is needed here.
    if (auto* Membrane = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Birds/T_KestrelWingTop")))
    {
        TInlineComponentArray<UBorn2FlapWingMesh*> MembraneWings(this);
        for (auto* Wing : MembraneWings)
            if (Wing->GetWingDesign() == 2 || Wing->GetWingDesign() == 7)
                Wing->SetPaintTexture(Membrane);
    }
    LoadFlightPreferences();
    // Dev/test override so the throw-animation test can sweep the roster
    // without touching the saved settings (0 = John ... 9 = Alex). Applied
    // AFTER LoadFlightPreferences, which restores the saved person.
    if (bThrowAnimTest)
    {
        int32 AvatarOverride = -1;
        if (FParse::Value(FCommandLine::Get(), TEXT("B2FAvatar="), AvatarOverride))
            AvatarPerson = FMath::Clamp(AvatarOverride, 0, ABorn2FlapAvatar::GetPersonCount() - 1);
    }
    if (!bFlightTest && !bDesktopInputTest)
        SpawnAvatar();
    if(const auto* Mode=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());Mode && Mode->IsHarvestWatch())
        BirdModel=2;
    if (BirdModel < 0)
        BirdModel = DefaultBirdModel();   // no explicit menu choice yet → level default
    if (bFlightTest)
    {
        int32 TestBirdModel = BirdModel;
        if (FParse::Value(FCommandLine::Get(), TEXT("B2FTestBirdModel="), TestBirdModel))
            BirdModel = FMath::Clamp(TestBirdModel, 0, 12);
    }
    SelectBirdModel(BirdModel);   // applies the loaded mass + CG for this model
    // Sparse wind motes: a few tiny specks advected by the atmospheric field so
    // the invisible current becomes perceivable. World-space instanced spheres,
    // kept as a loose cloud around the camera and recycled as they drift out.
    if (WindMotes)
    {
        if (UStaticMesh* MoteSphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")))
        {
            WindMotes->SetStaticMesh(MoteSphere);
            if (UMaterialInterface* MoteMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Weather/M_Snow")))
            {
                WindMotes->SetMaterial(0, MoteMat);
                constexpr int32 MoteCount = 28;
                MotePositions.SetNum(MoteCount);
                MoteScales.SetNum(MoteCount);
                MoteSpeed.SetNum(MoteCount);
                const FVector Cam = Camera->GetComponentLocation();
                const FVector Fwd = Camera->GetForwardVector();
                for (int32 I = 0; I < MoteCount; ++I)
                {
                    MotePositions[I] = Cam + Fwd * MoteRandom.FRandRange(150.f, 1800.f) +
                        FVector(MoteRandom.FRandRange(-2000.f, 2000.f), MoteRandom.FRandRange(-2000.f, 2000.f),
                                MoteRandom.FRandRange(-400.f, 900.f));
                    MoteScales[I] = MoteRandom.FRandRange(0.012f, 0.028f);
                    MoteSpeed[I] = MoteRandom.FRandRange(0.55f, 1.4f);
                    WindMotes->AddInstance(FTransform(FQuat::Identity, MotePositions[I], FVector(MoteScales[I])));
                }
            }
            else
            {
                UE_LOG(LogTemp, Warning, TEXT("WindMotes: /Game/Weather/M_Snow not found — wind motes disabled"));
            }
        }
    }
    // Wingtip water splash pool: M_RainSplash ring on a world-space plane pool,
    // recycled round-robin as ripples expand and fade.
    if (WaterRipples)
    {
        if (UStaticMesh* RingPlane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")))
        {
            WaterRipples->SetStaticMesh(RingPlane);
            if (UMaterialInterface* RingMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Weather/M_RainSplash")))
            {
                WaterRipples->SetMaterial(0, RingMat);
                constexpr int32 RingCount = 32;
                WaterRipplePos.SetNum(RingCount);
                WaterRippleAge.Init(1.f, RingCount);
                for (int32 I = 0; I < RingCount; ++I)
                    WaterRipples->AddInstance(FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector));
            }
            else
            {
                WaterRipples->SetVisibility(false);
            }
        }
    }
    if (WaterSplashFX)
    {
        if (auto* System = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Weather/NS_SurfSpray")))
            WaterSplashFX->SetAsset(System);
        else
            WaterSplashFX->SetVisibility(false);
    }
    if (WaterDroplets)
    {
        if (UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")))
        {
            WaterDroplets->SetStaticMesh(Plane);
            if (UMaterialInterface* DropMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Weather/M_SurfDroplet")))
            {
                WaterDroplets->SetMaterial(0, DropMat);
                constexpr int32 DropCount = 128;
                WaterDropletPool.SetNum(DropCount);
                for (int32 I = 0; I < DropCount; ++I)
                    WaterDroplets->AddInstance(FTransform(FQuat::Identity, FVector::ZeroVector, FVector::ZeroVector));
            }
            else
                WaterDroplets->SetVisibility(false);
        }
    }
    // Points of interest: the GameMode populated them during its own BeginPlay
    // (before the pawn spawned). Fall back to the origin if none arrived.
    if (auto* Mode = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
    {
        POIs = Mode->GetPOIs();
        SelectedPoi = FMath::Clamp(Mode->GetInitialPoiIndex(), 0, FMath::Max(0, POIs.Num() - 1));
    }
    if (POIs.IsEmpty())
    {
        FBorn2FlapPoi Fallback;
        Fallback.Key = TEXT("poi.start_line");
        Fallback.Position = FVector(0, 0, 80);
        POIs.Add(Fallback);
    }
    ResetFlight();
    if (bDesktopInputTest && FParse::Param(FCommandLine::Get(), TEXT("B2FBirdPreview")))
    {
        CameraBoom->TargetArmLength = 360;
        CameraBoom->SetRelativeLocation(FVector(0,0,24));
        CameraBoom->bInheritYaw = false;
        float PreviewPitch=-52.f, PreviewYaw=135.f;
        FParse::Value(FCommandLine::Get(), TEXT("B2FBirdPreviewPitch="), PreviewPitch);
        FParse::Value(FCommandLine::Get(), TEXT("B2FBirdPreviewYaw="), PreviewYaw);
        CameraBoom->SetRelativeRotation(FRotator(PreviewPitch,PreviewYaw,0));
        Camera->SetFieldOfView(65);
    }
    if (auto *PC = Cast<APlayerController>(GetController()))
    {
        PC->SetInputMode(FInputModeGameOnly());
        PC->bShowMouseCursor = false;
    }
}
void ABorn2FlapFlightPawn::SetWingPaint(UTexture2D* Texture)
{
    WingPaint=Texture;
    TInlineComponentArray<UBorn2FlapWingMesh*> Wings(this);
    for(auto* Wing : Wings) Wing->SetPaintTexture(Texture);
}

void ABorn2FlapFlightPawn::SetMotionBlurAmount(float Amount)
{
    if (!FMath::IsFinite(Amount)) return;
    MotionBlurAmount = FMath::Clamp(Amount, 0.f, 1.f);
    if (Camera)
    {
        Camera->PostProcessSettings.bOverride_MotionBlurAmount = true;
        Camera->PostProcessSettings.MotionBlurAmount = MotionBlurAmount;
    }
    if (GroundCamera)
    {
        GroundCamera->PostProcessSettings.bOverride_MotionBlurAmount = true;
        GroundCamera->PostProcessSettings.MotionBlurAmount = MotionBlurAmount * 1.2f;
    }
    if (FpvCamera)
    {
        FpvCamera->PostProcessSettings.bOverride_MotionBlurAmount = true;
        FpvCamera->PostProcessSettings.MotionBlurAmount = MotionBlurAmount * 0.4f;
    }
}

void ABorn2FlapFlightPawn::ResetFlight(bool bSafety)
{
    // A teleport is not a swept wing movement. Keeping the old ground sample
    // creates a phantom ground impulse at the new airborne position.
    WingSweepPrev.Reset();
    WingWaterDepthPrev.Reset();
    if (bSafety)
        ++SafetyResets;
    // Recreate all firmware/servo/aeroelastic/battery/history state. RTS stays pinned.
    // Surface the backend load on the loading screen (during a level load the
    // loader is active) so the flight-core phase reads there instead of as a
    // stuck "core stopped" status in the HUD once the loader has dropped.
    if (Born2Flap::Loading::State().IsActive())
        Born2Flap::Loading::Report(0.70f, TEXT("LOADING FLIGHT CORE"));
    bHaveMathRotation = false;
    bHealthy = MathBridge && MathBridge->Load();
    if (Born2Flap::Loading::State().IsActive())
        Born2Flap::Loading::Report(0.80f, TEXT("FLIGHT CORE READY"));
    if (bHealthy)
    {
        // A fresh context starts on the kestrel reference; select the bird's
        // own wing planform + carbon-rod inventory before the mass properties
        // and first wing loads are read.
        MathBridge->SetWingModel((uint32_t)PhysicsBirdModel());
        ApplyPropulsion();
        ApplyTuning();
    }
    bFlying = bReturning = false;
    bWaterborne = false;
    const double SavedSpeedModifier = Desktop.speedModifier;
    const double SavedPhaseModifier = Desktop.phaseModifier;
    Desktop = {};
    Desktop.speedModifier = SavedSpeedModifier;
    Desktop.phaseModifier = SavedPhaseModifier;
    Throttle = RollInput = YawInput = PitchInput = LeftFlap = RightFlap = 0;
    LastThrottle = LastRoll = LastPitch = LastYaw = 0;
    bStripStatsValid = false;
    LatchedThrottle = 0.f;
    BatterySoc = 1;
    Accumulator = 0;
    AeroForce = AeroMoment = FVector::ZeroVector;
    // A held bird is attached to the pilot's carry socket with simulation OFF:
    // the teleport and velocity resets below would be silently ignored, and the
    // held-branch servo step would integrate aero loads against a zero-mass body
    // (GetMass()==0), exploding the host velocity and re-tripping the sanity cap
    // right after this reset — the "Flight core stopped" loop R never escaped.
    // Release it first so R genuinely resets from the hold pose too.
    if (bBirdHeld)
        ReleaseBird();
    // Re-place at the Alt+R-marked entry point when one is set, otherwise at
    // the currently selected POI (launch meadow by default) rather than the
    // fixed world origin. The mark survives the reset so repeated attempts
    // start from the same spot.
    FVector Spawn = FVector(0, 0, 80);
    FRotator SpawnRot = FRotator::ZeroRotator;
    if (bMapTeleportPending)
    {
        // Map overview relocation: place the bird exactly where the player
        // clicked (ground + clearance), overriding both the mark and the POI.
        Spawn = MapTeleportPos;
        SpawnRot = MapTeleportRot;
        bMapTeleportPending = false;
    }
    else if (bMarkedRespawnValid)
    {
        Spawn = MarkedRespawnPos;
        SpawnRot = MarkedRespawnRot;
    }
    else if (POIs.IsValidIndex(SelectedPoi))
    {
        Spawn = POIs[SelectedPoi].Position;
        SpawnRot = FRotator(0, POIs[SelectedPoi].Yaw, 0);
    }
    Body->SetWorldLocationAndRotation(Spawn, SpawnRot, false, nullptr,
                                      ETeleportType::TeleportPhysics);
    Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
    Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    Body->WakeAllRigidBodies();
    bCameraGrounded = false;
    bThrown = false;
    GroundSettleTime = 0;
    // Neon Abyss has no ground to launch from: the turtle starts swimming the
    // moment it spawns — throttle pulses it forward, buoyancy holds it up.
    if (const auto* GM = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
        if (GM->IsVoidLevel())
            bFlying = true;
    ChaseOrbitYaw = 0.f; ChaseOrbitPitch = -12.f;
    GroundLookYaw = 0.f; GroundLookPitch = 0.f;
    GroundZoom = 1.f; ChaseArmLength = 480.f;
    RememberLanding(Body->GetComponentLocation());
    MaybeStartTerrainWait();
    UE_LOG(LogTemp, Display, TEXT("FlightReset safety=%d backend=%d"), bSafety, bHealthy);
}

void ABorn2FlapFlightPawn::MaybeStartTerrainWait()
{
    if (bTerrainWait)
        return;
    UWorld* World = GetWorld();
    if (!World)
        return;
    if (bFlightTest || bSoakTest)
        return;
    if (const auto* GM = Cast<ABorn2FlapGameMode>(World->GetAuthGameMode()))
        if (GM->IsVoidLevel())
            return;   // the aether has no ground to cook
    UBorn2FlapMeshPartitionRuntime* Runtime = World->GetSubsystem<UBorn2FlapMeshPartitionRuntime>();
    if (!Runtime || !Runtime->HasMeshPartitionTerrain())
        return;
    if (Runtime->IsTerrainCollisionReadyAt(Body->GetComponentLocation(), this))
        return;
    bTerrainWait = true;
    TerrainWaitElapsed = 0.f;
    UE_LOG(LogTemp, Display, TEXT("FlightTerrainWait: holding until terrain collision is ready"));
}

void ABorn2FlapFlightPawn::TickTerrainWait(float DeltaTime)
{
    TerrainWaitElapsed += DeltaTime;
    Body->SetEnableGravity(false);
    Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
    Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    const UBorn2FlapMeshPartitionRuntime* Runtime = GetWorld()->GetSubsystem<UBorn2FlapMeshPartitionRuntime>();
    const bool bReady = (Runtime && Runtime->IsTerrainCollisionReadyAt(Body->GetComponentLocation(), this)) ||
                        TerrainWaitElapsed > 15.f;
    if (bReady)
    {
        bTerrainWait = false;
        Body->SetEnableGravity(true);
        UE_LOG(LogTemp, Display, TEXT("FlightTerrainWait: released after %.1fs"), TerrainWaitElapsed);
    }
}
float ABorn2FlapFlightPawn::GetAltitude() const
{
    const FVector P = Body->GetComponentLocation();
    const auto *Mode = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());

    const double Ground = Mode ? Mode->GroundHeight(P.X, P.Y) : 0;
    return FMath::Max(0.f, float((P.Z - Ground) / 100.0 - .12));
}
float ABorn2FlapFlightPawn::GetSpeed() const
{
    return Body->GetPhysicsLinearVelocity().Size() / 100.0;
}
float ABorn2FlapFlightPawn::GetClimbRate() const
{
    return Body->GetPhysicsLinearVelocity().Z / 100.0;
}
void ABorn2FlapFlightPawn::OnBodyHit(UPrimitiveComponent *HitComponent, AActor *OtherActor,
                                     UPrimitiveComponent *OtherComponent, FVector NormalImpulse, const FHitResult &Hit)
{
    if (NormalImpulse.Size() > 100 && GetAltitude() > .5)
        UE_LOG(LogTemp, Display, TEXT("FlightImpact other=%s component=%s impulse=%s point=%s"),
               *GetNameSafe(OtherActor), *GetNameSafe(OtherComponent), *NormalImpulse.ToString(),
               *Hit.ImpactPoint.ToString());
}
namespace
{
    // Camera-facing additive ribbon: append a glowing, semi-transparent band
    // along a polyline, billboarded toward CamPos. Colour rides the vertex
    // colour (an additive unlit material), so each segment encodes its own
    // tint/intensity without a per-ribbon material instance.
    void AppendRibbon(TArray<FVector>& Verts, TArray<FLinearColor>& Colors, TArray<int32>& Tris,
        const TArray<FVector>& Pts, const FLinearColor& Col, float Width, const FVector& CamPos)
    {
        if (Pts.Num() < 2) return;
        const int32 First = Verts.Num();
        for (int32 I = 0; I < Pts.Num(); ++I)
        {
            FVector Dir;
            if (I == 0) Dir = Pts[1] - Pts[0];
            else if (I == Pts.Num() - 1) Dir = Pts[I] - Pts[I - 1];
            else Dir = Pts[I + 1] - Pts[I - 1];
            FVector ToCam = CamPos - Pts[I];
            FVector Right = FVector::CrossProduct(Dir, ToCam).GetSafeNormal();
            if (Right.IsNearlyZero()) Right = FVector::CrossProduct(Dir, FVector::UpVector).GetSafeNormal();
            Right *= Width * 0.5f;
            Verts.Add(Pts[I] - Right);
            Verts.Add(Pts[I] + Right);
            Colors.Add(Col);
            Colors.Add(Col);
        }
        for (int32 I = 1; I < Pts.Num(); ++I)
        {
            const int32 A = First + (I - 1) * 2;
            const int32 B = First + I * 2;
            Tris.Add(A);     Tris.Add(A + 1); Tris.Add(B);
            Tris.Add(A + 1); Tris.Add(B + 1); Tris.Add(B);
        }
    }

    // Filled additive quad (two triangles) — the soft "cloud" patch used for
    // each free-wake vortex loop (a closed 4-corner quad read back from the DLL).
    void AppendQuad(TArray<FVector>& Verts, TArray<FLinearColor>& Colors, TArray<int32>& Tris,
        const FVector& A, const FVector& B, const FVector& C, const FVector& D, const FLinearColor& Col)
    {
        const int32 Base = Verts.Num();
        Verts.Add(A); Verts.Add(B); Verts.Add(C); Verts.Add(D);
        Colors.Add(Col); Colors.Add(Col); Colors.Add(Col); Colors.Add(Col);
        Tris.Add(Base);     Tris.Add(Base + 1); Tris.Add(Base + 2);
        Tris.Add(Base);     Tris.Add(Base + 2); Tris.Add(Base + 3);
    }
}

UMaterialInterface* ABorn2FlapFlightPawn::EnsureDebugRibbonMaterial()
{
    if (DebugRibbonMaterial) return DebugRibbonMaterial;
    // Runtime additive unlit material whose EmissiveColour is driven by the
    // procedural mesh's per-vertex colour (speed/tint + intensity). Additive
    // blending gives the glowing, depth-tested-off "holographic" overlay look
    // with no opacity node — vertex-colour intensity IS the transparency.
    UMaterial* Mat = NewObject<UMaterial>(GetTransientPackage(), NAME_None, RF_Transient);
    Mat->BlendMode = BLEND_Additive;
    Mat->SetShadingModel(MSM_Unlit);
    Mat->TwoSided = true;
    Mat->bDisableDepthTest = true;
#if WITH_EDITORONLY_DATA
    UMaterialExpressionVertexColor* VC = NewObject<UMaterialExpressionVertexColor>(Mat);
    Mat->GetExpressionCollection().AddExpression(VC);
    Mat->GetEditorOnlyData()->EmissiveColor.Expression = VC;
#endif
    // No PostEditChange here: this transient runtime material compiles lazily
    // on first render (no editor recompile hook exists for a non-editor path).
    DebugRibbonMaterial = Mat;
    return DebugRibbonMaterial;
}

UProceduralMeshComponent* ABorn2FlapFlightPawn::EnsureDebugRibbonMesh()
{
    if (!DebugRibbonMesh)
    {
        DebugRibbonMesh = NewObject<UProceduralMeshComponent>(this, TEXT("DebugRibbonMesh"));
        DebugRibbonMesh->RegisterComponent();
        DebugRibbonMesh->AttachToComponent(RootComponent, FAttachmentTransformRules::KeepRelativeTransform);
        DebugRibbonMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        DebugRibbonMesh->SetCastShadow(false);
        DebugRibbonMesh->SetVisibility(false);
    }
    if (DebugRibbonMesh->GetMaterial(0) != EnsureDebugRibbonMaterial())
        DebugRibbonMesh->SetMaterial(0, EnsureDebugRibbonMaterial());
    return DebugRibbonMesh;
}

void ABorn2FlapFlightPawn::EmitSandBurst(const FVector& WorldPos, float Strength)
{
    if (!WindLeavesActor.IsValid())
        WindLeavesActor = Cast<ABorn2FlapWindLeaves>(
            UGameplayStatics::GetActorOfClass(GetWorld(), ABorn2FlapWindLeaves::StaticClass()));
    if (ABorn2FlapWindLeaves* WL = WindLeavesActor.Get())
        WL->EmitSandBurst(WorldPos, Strength);
}
void ABorn2FlapFlightPawn::EmitWaterSplash(const FVector& WorldPos, float Strength)
{
    // Ripple ring: recycle the oldest slot so a rapid wing-tip skim leaves a
    // train of expanding circles rather than a single frozen ring.
    if (WaterRipples && WaterRipplePos.Num() > 0)
    {
        WaterRippleCursor = (WaterRippleCursor + 1) % WaterRipplePos.Num();
        WaterRipplePos[WaterRippleCursor] = WorldPos;
        WaterRippleAge[WaterRippleCursor] = 0.f;
        WaterRipples->UpdateInstanceTransform(WaterRippleCursor,
            FTransform(FQuat::Identity, WorldPos, FVector(0.05f, 0.05f, 1.f)), true, false, false);
        WaterRipples->MarkRenderStateDirty();
    }
    // Droplet burst: billboarded M_SurfDroplet sprites thrown ballistically —
    // the water mirror of the sand-burst particle simulation (the ISM path of
    // the sand system, always visible on every quality tier).
    EmitWaterDroplets(WorldPos, Strength);
    // Mist burst: brief NS_SurfSpray activation at the contact point; the
    // countdown in UpdateWaterRipples deactivates it once the burst is thrown.
    if (WaterSplashFX && WaterSplashFX->GetAsset())
    {
        WaterSplashFX->SetWorldLocation(WorldPos);
        WaterSplashFX->Activate(true);
        WaterSplashTimeLeft = 0.4f;
    }
}
void ABorn2FlapFlightPawn::EmitWaterDroplets(const FVector& WorldPos, float Strength)
{
    if (!WaterDroplets || WaterDropletPool.Num() == 0)
        return;
    Strength = FMath::Clamp(Strength, 0.05f, 1.0f);
    const int32 Count = FMath::Clamp(FMath::RoundToInt(Strength * 40.0f), 8, 40);
    FRandomStream R(int32(FMath::Rand()) ^ int32(FPlatformTime::Cycles()));
    for (int32 I = 0; I < Count; ++I)
    {
        const int32 Idx = (WaterDropletCursor + I) % WaterDropletPool.Num();
        FWaterDropletState& D = WaterDropletPool[Idx];
        const double A = R.FRandRange(0.0, 2.0 * PI);
        const double Rad = R.FRandRange(0.0, 160.0 * Strength);
        D.Pos = WorldPos + FVector(FMath::Cos(A) * Rad, FMath::Sin(A) * Rad, R.FRandRange(0.0, 12.0));
        // Fast outward-upward cone: hard droplets, gravity pulls them back down.
        const double Eject = 180.0 + R.FRandRange(0.0, 320.0) * Strength;   // cm/s outward
        D.Vel = FVector(FMath::Cos(A) * Eject, FMath::Sin(A) * Eject, R.FRandRange(220.0, 520.0) * Strength);
        D.Scale = R.FRandRange(0.06f, 0.16f);
        D.LifeMax = D.Life = R.FRandRange(0.45f, 1.1f);
    }
    WaterDropletCursor = (WaterDropletCursor + Count) % WaterDropletPool.Num();
}
void ABorn2FlapFlightPawn::UpdateWaterDroplets(float DeltaSeconds)
{
    if (!WaterDroplets || WaterDropletPool.Num() == 0)
        return;
    FVector Cam = FVector::ZeroVector;
    if (const APlayerCameraManager* PCM = UGameplayStatics::GetPlayerCameraManager(this, 0))
        Cam = PCM->GetCameraLocation();
    for (int32 I = 0; I < WaterDropletPool.Num(); ++I)
    {
        FWaterDropletState& D = WaterDropletPool[I];
        if (D.Life <= 0.f)
        {
            WaterDroplets->UpdateInstanceTransform(I, FTransform(FRotator::ZeroRotator,
                Cam + FVector(0, 0, -50000.0), FVector::ZeroVector), true, false, false);
            continue;
        }
        D.Vel.Z -= 980.0 * DeltaSeconds;
        D.Pos += D.Vel * DeltaSeconds;
        D.Life -= DeltaSeconds;
        const float Fade = FMath::Clamp(D.Life / FMath::Max(D.LifeMax, 0.001f), 0.0f, 1.0f);
        FVector Dir = Cam - D.Pos;
        if (Dir.IsNearlyZero()) Dir = FVector::ForwardVector;
        Dir.Normalize();
        const FRotator Rot = FRotationMatrix::MakeFromZ(Dir).Rotator();
        WaterDroplets->UpdateInstanceTransform(I,
            FTransform(Rot, D.Pos, FVector(D.Scale * Fade)), true, false, false);
    }
    WaterDroplets->MarkRenderStateDirty();
}
void ABorn2FlapFlightPawn::EnterWaterborne()
{
    if (bWaterborne)
        return;
    bWaterborne = true;
    bFlying = false;
    WaterborneTime = 0.f;
    WaterSinkDepth = -12.f;
    WaterSplashAccum = 0.f;
    const FVector P = Body ? Body->GetComponentLocation() : GetActorLocation();
    float WaterZ = (float)P.Z;
    if (const AShiomoriWaterDirector* Water = AShiomoriWaterDirector::Get(GetWorld()))
        WaterZ = Water->GetWaterHeightAt((float)P.X, (float)P.Y);
    // One hard splashdown burst at the body, then the sinking trail.
    EmitWaterSplash(FVector((float)P.X, (float)P.Y, WaterZ + 4.f), 1.f);
    UE_LOG(LogTemp, Display, TEXT("Waterborne: splashdown — control locked, sinking; press R to reset"));
}
void ABorn2FlapFlightPawn::UpdateWaterRipples(float DeltaSeconds)
{
    if (WaterSplashFX && WaterSplashFX->IsActive())
    {
        WaterSplashTimeLeft -= DeltaSeconds;
        if (WaterSplashTimeLeft <= 0.f)
            WaterSplashFX->Deactivate();
    }
    if (WaterRipples && WaterRipplePos.Num() > 0)
    {
        for (int32 I = 0; I < WaterRipplePos.Num(); ++I)
        {
            if (WaterRippleAge[I] >= 1.f)
                continue; // parked ring: zero scale, invisible
            WaterRippleAge[I] = FMath::Min(1.f, WaterRippleAge[I] + DeltaSeconds / 0.9f);
            const float Age = WaterRippleAge[I];
            // Grow from a point, then shrink back out — an expanding, fading circle.
            const float Scale = (0.05f + 1.1f * Age) * (1.f - Age);
            WaterRipples->UpdateInstanceTransform(I,
                FTransform(FQuat::Identity, WaterRipplePos[I], FVector(Scale, Scale, 1.f)), true, false, false);
        }
        WaterRipples->MarkRenderStateDirty();
    }
    UpdateWaterDroplets(DeltaSeconds);
}

void ABorn2FlapFlightPawn::UpdateArticulatedWings(float Dt)
{
    // Only the articulated common kestrel (model 7) and the gearbox+articulation
    // kestrel (model 9) carry the wrist hinge.
    if (BirdModel != 7 && BirdModel != 9)
        return;
    USceneComponent* LeftWrist  = (BirdModel == 9) ? GearboxArticulatedLeftWrist.Get()  : ArticulatedKestrelLeftWrist.Get();
    USceneComponent* RightWrist = (BirdModel == 9) ? GearboxArticulatedRightWrist.Get() : ArticulatedKestrelRightWrist.Get();
    if (!LeftWrist || !RightWrist)
        return;
    (void)Dt;

    // The fold is solved in the MATH core now (spring-lay equilibrium: the hand
    // wing rests on a wrist torsional spring whose rest follows the flap, while
    // the hand-wing aero load lifts it back toward straight). The solver's fold
    // angle already feeds the strip geometry, so the F5 vector arrows and the
    // outer-wing aerodynamics follow the fold exactly. Here we only read the
    // solved angles back for the wrist-hinge rendering.
    double FoldL = 0.0, FoldR = 0.0;
    if (MathBridge)
        MathBridge->GetArticulation(FoldL, FoldR);
    LeftWristArticulationDeg  = FMath::Clamp(float(FoldL), 0.f, 90.f);
    RightWristArticulationDeg = FMath::Clamp(float(FoldR), 0.f, 90.f);

    // Apply. The hinge axis is parallel to the centreline (roll about the forward
    // X axis); ArticulatedWristAxisYawDeg (0 here) is the reserved deviation for
    // future birds. Left droop = negative roll, right = positive roll (mirrors the
    // flap sign convention).
    LeftWrist->SetRelativeRotation(FRotator(0, ArticulatedWristAxisYawDeg, -LeftWristArticulationDeg));
    RightWrist->SetRelativeRotation(FRotator(0, ArticulatedWristAxisYawDeg, +RightWristArticulationDeg));
}

void ABorn2FlapFlightPawn::UpdateMantaTailBend(double Q)
{
    if (!MantaTailMesh || MantaTailMeshData.Positions.Num() == 0)
        return;

    // The first-bend-mode shape is static; read it once from the physics DLL.
    if (!bMantaTailShapeCached && MathBridge)
    {
        double Stations[B2F_TAIL_BEND_STATIONS];
        double Shape[B2F_TAIL_BEND_STATIONS];
        if (MathBridge->ReadTailBendShape(Stations, Shape))
        {
            MantaTailBendStations.Reset(B2F_TAIL_BEND_STATIONS);
            MantaTailBendShape.Reset(B2F_TAIL_BEND_STATIONS);
            MantaTailBendSlope.Reset(B2F_TAIL_BEND_STATIONS);
            MantaTailBendSlope2Int.Reset(B2F_TAIL_BEND_STATIONS);
            MantaTailBendSlope2Int.Add(0.0);
            for (int32 I = 0; I < B2F_TAIL_BEND_STATIONS; ++I)
            {
                MantaTailBendStations.Add(Stations[I]);
                MantaTailBendShape.Add(Shape[I]);
                // Cantilever arc-length conservation: a bending centreline
                // shortens by ½∫(w')² dξ, w' = q·φ'. Accumulate ∫φ'² dξ per
                // station (trapezoid over the mode-slope intervals) once, so
                // the renderer keeps the tail's true length instead of
                // stretching it when it whips. The interval slope is cached
                // too: the cross-section tilts by θ = q·φ' like the F5
                // deflected patches (raised adornment content follows the
                // section instead of shearing against it).
                if (I + 1 < B2F_TAIL_BEND_STATIONS)
                {
                    const double Ds = Stations[I + 1] - Stations[I];
                    const double Slope = (Shape[I + 1] - Shape[I]) / FMath::Max(1.e-12, Ds);
                    MantaTailBendSlope.Add(Slope);
                    MantaTailBendSlope2Int.Add(MantaTailBendSlope2Int[I] + Slope * Slope * Ds);
                }
                else
                    MantaTailBendSlope.Add(MantaTailBendSlope.Num() > 0 ? MantaTailBendSlope.Last() : 0.0);
            }
            bMantaTailShapeCached = true;
        }
    }

    // Linear interpolation over the cached stations, clamped at the ends.
    auto Sample = [this](const TArray<double>& Values, double S) -> double
    {
        const int32 N = MantaTailBendStations.Num();
        if (N == 0 || Values.Num() != N)
            return 0.0;
        if (S <= MantaTailBendStations[0]) return Values[0];
        if (S >= MantaTailBendStations[N - 1]) return Values[N - 1];
        int32 I = 0;
        while (I < N - 2 && MantaTailBendStations[I + 1] < S) ++I;
        const double T = (S - MantaTailBendStations[I]) /
            FMath::Max(1.e-9, MantaTailBendStations[I + 1] - MantaTailBendStations[I]);
        return FMath::Lerp(Values[I], Values[I + 1], T);
    };

    // Deflect each vertex along +Z (local tail normal) by w = q·φ(s) — the
    // exact physics cantilever deflection the F5 tail-field positions show,
    // with no visual gain. The outline is in cm with the root at X=0, so
    // s (metres) = -X/100. The centreline also shortens by ½∫(w')² dξ to
    // conserve arc length (otherwise a bent tail reads as a longer tail),
    // and the cross-section tilts by θ = q·φ'(s) so raised content (the
    // yellow stripe/chevron at Z=0.6) follows the bent section exactly.
    TArray<FVector> Positions = MantaTailMeshData.Positions;
    for (FVector& P : Positions)
    {
        const double S = FMath::Max(0.0, -P.X / 100.0);
        const double W = Q * Sample(MantaTailBendShape, S);            // metres
        const double Theta = Q * Sample(MantaTailBendSlope, S);        // section tilt [rad]
        const double Shorten = 50.0 * Q * Q * Sample(MantaTailBendSlope2Int, S); // ½∫(qφ')² dξ -> cm
        P.X += Shorten - P.Z * FMath::Sin(Theta);
        P.Z += W * 100.0 + P.Z * (FMath::Cos(Theta) - 1.0);
    }

    // Recompute per-triangle normals, preserving each face's front/back sign.
    TArray<FVector> Normals = MantaTailMeshData.Normals;
    for (int32 I = 0; I < MantaTailMeshData.Triangles.Num(); I += 3)
    {
        const int32 A = MantaTailMeshData.Triangles[I];
        const int32 B = MantaTailMeshData.Triangles[I + 1];
        const int32 C = MantaTailMeshData.Triangles[I + 2];
        FVector N = FVector::CrossProduct(Positions[C] - Positions[A], Positions[B] - Positions[A]).GetSafeNormal();
        if ((N | Normals[A]) < 0.0) N = -N;
        Normals[A] = N;
        Normals[B] = N;
        Normals[C] = N;
    }

    MantaTailMesh->UpdateMeshSection_LinearColor(0, Positions, Normals, MantaTailMeshData.UV, MantaTailMeshData.Colors, {});
}

void ABorn2FlapFlightPawn::SweepWingColliders(float Dt)
{
    if (bBirdHeld)
    {
        WingSweepPrev.Reset();
        WingWaterDepthPrev.Reset();
        return;
    }
    // Compute a leading-edge contact capsule for every VISIBLE wing each frame,
    // directly in world space from the wing component's own (already-flapped)
    // transform — no child collision components. The procedural wings are added
    // via AddInstanceComponent, so GetComponents does not reliably enumerate
    // them; the shoulder-child walk below is the same path Tick already uses to
    // apply the wing shape, and therefore always finds them. Detection uses a
    // blocking overlap test because overlap EVENTS never fire against BlockAll
    // world geometry (ground/rocks respond Block, not Overlap); a second sweep
    // catches tunnelling through thin objects during a fast flap or dive. Both
    // stamp LastWingTouchTime so the race gates can require a clean pass.
    UWorld* World = GetWorld();
    if (!World) return;
    FCollisionQueryParams Params;
    Params.AddIgnoredActor(this);

    TArray<USceneComponent*> Wings;
    // Every wing hangs from a flapping shoulder — a UBorn2FlapWingMesh (kestrel,
    // turtle, manta, articulated arm/hand, gearbox) or a plain UProceduralMeshComponent
    // membrane (pterosaur, dune, arthur). Some are nested under a wrist hinge, so
    // descend through non-wing scene nodes (hinges) to reach every visible wing.
    auto CollectWings = [&](USceneComponent* Node)
    {
        TArray<USceneComponent*> Stack; Stack.Push(Node);
        while (Stack.Num())
        {
            USceneComponent* C = Stack.Last(); Stack.Pop();
            if (auto* WM = Cast<UBorn2FlapWingMesh>(C)) { if (WM->IsVisible()) Wings.Add(WM); continue; }
            if (auto* PM = Cast<UProceduralMeshComponent>(C)) { if (PM->IsVisible()) Wings.Add(PM); continue; }
            for (USceneComponent* Child : C->GetAttachChildren()) Stack.Push(Child);
        }
    };
    for (USceneComponent* Shoulder : { LeftShoulder.Get(), RightShoulder.Get(),
            RavenLeftShoulder.Get(), RavenRightShoulder.Get(),
            MembraneLeftShoulder.Get(), MembraneRightShoulder.Get(),
            PterosaurLeftShoulder.Get(), PterosaurRightShoulder.Get(),
            TurtleLeftShoulder.Get(), TurtleRightShoulder.Get(),
            MantaLeftShoulder.Get(), MantaRightShoulder.Get(),
            ArticulatedKestrelLeftShoulder.Get(), ArticulatedKestrelRightShoulder.Get(),
            GearboxKestrelLeftShoulder.Get(), GearboxKestrelRightShoulder.Get(),
            GearboxArticulatedLeftShoulder.Get(), GearboxArticulatedRightShoulder.Get(),
            DuneFrontLeftShoulder.Get(), DuneFrontRightShoulder.Get(),
            DuneBackLeftShoulder.Get(), DuneBackRightShoulder.Get(),
            ArthurLeftShoulder.Get(), ArthurRightShoulder.Get(),
            RavenstoneLeftShoulder.Get(), RavenstoneRightShoulder.Get() })
        if (Shoulder) CollectWings(Shoulder);

    // Root/tip of a wing in its own local space: UBorn2FlapWingMesh reports the
    // deformed membrane endpoints directly; a plain procedural membrane uses the
    // longest axis of its bounding box as the span (dune/arthur/pterosaur wings).
    auto WingSpanLocal = [](USceneComponent* C, FVector& OutRoot, FVector& OutTip) -> bool
    {
        if (auto* WM = Cast<UBorn2FlapWingMesh>(C))
        {
            OutRoot = WM->GetWingRootLocal();
            OutTip  = WM->GetWingTipLocal();
            return true;
        }
        if (auto* PM = Cast<UProceduralMeshComponent>(C))
        {
            const FBoxSphereBounds Bounds = PM->GetLocalBounds();
            const FVector Center = Bounds.Origin;
            const FVector Extent = Bounds.BoxExtent;
            FVector Axis(0.f); float Half = 0.f;
            if (Extent.X >= Extent.Y && Extent.X >= Extent.Z) { Axis = FVector(1,0,0); Half = Extent.X; }
            else if (Extent.Y >= Extent.Z)                    { Axis = FVector(0,1,0); Half = Extent.Y; }
            else                                              { Axis = FVector(0,0,1); Half = Extent.Z; }
            if (Half < 1.f) return false;
            OutRoot = Center - Axis * Half;
            OutTip  = Center + Axis * Half;
            return true;
        }
        return false;
    };

    bool bTouched = false;
    FVector ContactPoint = FVector::ZeroVector;
    FVector ContactNormal = FVector::UpVector;
    for (USceneComponent* Wing : Wings)
    {
        FVector RootLocal, TipLocal;
        if (!WingSpanLocal(Wing, RootLocal, TipLocal)) continue;
        const FTransform T = Wing->GetComponentTransform();
        const FVector Root = T.TransformPosition(RootLocal);
        const FVector Tip  = T.TransformPosition(TipLocal);
        const FVector Dir  = Tip - Root;
        const float   Len  = Dir.Size();
        if (Len < 1.f) continue;
        // Wingtip water contact: the ocean surface is a translucent material (no
        // collision channel), so detect the crossing by comparing the tip against
        // the animated Gerstner height from the water director.
        if (const AShiomoriWaterDirector* Water = AShiomoriWaterDirector::Get(World))
        {
            const float WaterZ = Water->GetWaterHeightAt(Tip.X, Tip.Y);
            const float Depth  = WaterZ - Tip.Z; // > 0 => tip submerged
            float& Prev = WingWaterDepthPrev.FindOrAdd(Wing);
            if (Depth > 2.f && Prev <= 2.f)
                EmitWaterSplash(FVector(Tip.X, Tip.Y, WaterZ + 2.f), 1.f);
            Prev = Depth;
            // Skimming collision: the surface pushes the submerged tip back up
            // with a force proportional to how deep it is — light enough that
            // a low pass can skim over the water instead of resetting.
            if (Depth > 0.f)
            {
                Body->AddForceAtLocation(FVector::UpVector *
                    (FMath::Min(Depth, 120.f) * 1.2f * Body->GetMass()), Tip);
            }
        }
        const FVector Mid = (Root + Tip) * 0.5f;
        const FQuat   Rot = FRotationMatrix::MakeFromZ(Dir / Len).ToQuat();
        const FCollisionShape Shape = FCollisionShape::MakeCapsule(6.f, Len * 0.5f);

        if (World->OverlapBlockingTestByChannel(Mid, Rot, ECC_WorldStatic, Shape, Params))
        {
            bTouched = true;
            LastWingTouchTime = World->GetTimeSeconds();
            ContactPoint = Tip;
            ContactNormal = FVector::UpVector;
            UE_LOG(LogTemp, Display, TEXT("WingTouch ground-contact at %s"), *Mid.ToString());
        }

        const FVector* PrevMid = WingSweepPrev.Find(Wing);
        if (PrevMid && !PrevMid->Equals(Mid, 0.01f))
        {
            FHitResult Hit;
            if (World->SweepSingleByChannel(Hit, *PrevMid, Mid, Rot, ECC_WorldStatic, Shape, Params))
            {
                bTouched = true;
                LastWingTouchTime = World->GetTimeSeconds();
                ContactPoint = Hit.ImpactPoint;
                ContactNormal = Hit.ImpactNormal;
                UE_LOG(LogTemp, Display, TEXT("WingSweepTouch other=%s component=%s point=%s"),
                       *GetNameSafe(Hit.GetActor()), *GetNameSafe(Hit.GetComponent()), *Hit.ImpactPoint.ToString());
            }
        }
        WingSweepPrev.FindOrAdd(Wing) = Mid;
    }

        // Wingtip ground contact is a soft, energy-dissipating plant. The aeroelastic
        // wing flexes and drags — it does not spring back or lever the bird upward.
        // Both responses are applied AT the contact point, so the impulse levers the
        // body around it (the "correct lever arm" that turns forward momentum into
        // pitch and drag instead of a bounce):
        // (1) Normal: fully cancel inward velocity (restitution 0) so the tip settles
        //     onto the surface instead of rebounding.
        // (2) Tangential: ground friction bleeds off forward/sideways energy while the
        //     wing scrapes, SLOWING the bird — the lever-arm brake that replaces the
        //     old downstroke "catapult". No spar-bend model is needed: the rigid lever
        //     between contact point and CoM already produces the pitch/drag.
        if (bTouched && !bWingTouching)
        {
            if (GEngine)
                GEngine->AddOnScreenDebugMessage(42, 0.6f, FColor(255, 92, 64), TEXT("WING HIT"));
            EmitSandBurst(ContactPoint, 0.7f);
        }
        if (bTouched)
        {
            // (1) Plant: SOFT aeroelastic damping of the inward (normal) velocity.
            // The old hard-kill (restitution 0, full cancel up to 40 cm/s) was applied
            // AT the tip, and a grounded bird's tip inward velocity is dominated by
            // body ROLL (ω×r at the ~half-span lever arm) — fully cancelling it every
            // frame reversed the roll and violently threw the opposite wing down.
            // A pure exponential dashpot removes only a fraction (< 1) per frame, so
            // it bleeds approach (and roll) energy out gently, with no bounce and no
            // overshoot, exactly like the flexible aeroelastic wing actually behaves.
            const FVector ContactVel = Body->GetPhysicsLinearVelocityAtPoint(ContactPoint);
            const float   Approach   = FVector::DotProduct(ContactVel, ContactNormal); // - = into surface
            if (Approach < 0.f)
            {
                const float k    = 6.0f;   // soft plant rate (1/s)
                const float Kill = FMath::Min(-Approach * (1.f - FMath::Exp(-k * Dt)), 15.f);
                Body->AddImpulseAtLocation(ContactNormal * (Body->GetMass() * Kill), ContactPoint);
            }
    
            // (2) Friction: while the wing drags on the ground, drain tangential
            // energy — the lever-arm brake that SLOWS the bird instead of catapulting
            // it. Framerate-independent exponential bleed (k ≈ 2/s), capped per frame
            // so a fast scrape reads as drag, not a snap.
            const FVector Tangential = ContactVel - ContactNormal * Approach;
            const float   TangSpeed  = Tangential.Size();
            if (TangSpeed > 1.f)
            {
                const float k     = 2.0f;
                const float Brake = FMath::Min(TangSpeed * (1.f - FMath::Exp(-k * Dt)), 30.f);
                const FVector BrakeDir = Tangential / TangSpeed;
                Body->AddImpulseAtLocation(-BrakeDir * (Body->GetMass() * Brake), ContactPoint);
            }
        }
        bWingTouching = bTouched;
}
void ABorn2FlapFlightPawn::RequestHandLaunch()
{
    // With a visible avatar present, the pilot Holds the bird and plays the
    // throw animation, releasing at the natural moment (30% of the throw).
    // OnThrowRelease is bound to LaunchFlight, which detaches and launches.
    // If the hold can't be set up (no socket, already held, not grounded) we
    // fall straight through to a normal direct launch — never dead-space.
    if (Avatar && bCameraGrounded && !Avatar->IsThrowing() && !Avatar->IsThrowWindup() && HoldBird())
    {
        AutoFramePilot();   // cut to the pilot so the throw is visible
        Avatar->BeginThrow();
        return;
    }
    LaunchFlight();
}

void ABorn2FlapFlightPawn::GetThrowAim(float& OutYaw, float& OutPitch) const
{
    // While the bird is in hand for the throw (charging or mid-throw), the aim
    // is a locked world-space direction steered ONLY by plain mouse. MMB orbits
    // the camera independently, so the aim must NOT be derived from the camera
    // orbit here — that would drag the throw along with a lens swing.
    if (bThrowCharging || (bBirdHeld && !bBirdCarried))
    {
        OutYaw = ThrowAimYaw;
        OutPitch = ThrowAimPitch;
        return;
    }
    // Otherwise the throw follows the pilot's gaze (the camera direction):
    //   - ground 1st: tracking gaze + free-look (body + head when the follow
    //     is off)
    //   - pilot 3rd:  the over-the-shoulder orbit camera (which aims at the
    //     bird while the follow is on)
    //   - bird views: the chase orbit (the player's aim around the bird)
    if (bGroundView)
    {
        OutYaw = float(bAutoFollowBird
            ? GroundGaze.Yaw + GroundLookYaw
            : PilotFacingYaw + GroundLookYaw);
        OutPitch = float(bAutoFollowBird ? GroundGaze.Pitch + GroundLookPitch : GroundLookPitch);
    }
    else if (bThirdPersonActor)
    {
        if (bAutoFollowBird)
        {
            FVector Pos; FRotator Rot;
            ComputePilotOrbit(Pos, Rot);
            OutYaw = Rot.Yaw;
            OutPitch = Rot.Pitch;
        }
        else
        {
            OutYaw = ActorOrbitYaw;
            OutPitch = ActorOrbitPitch;
        }
    }
    else
    {
        OutYaw = float(Body->GetComponentRotation().Yaw + ChaseOrbitYaw);
        OutPitch = float(ChaseOrbitPitch);
    }
}

FVector ABorn2FlapFlightPawn::GetThrowOrigin() const
{
    // Launch from clearly ABOVE the pilot's head (overhead throw), not waist or
    // skull height: 25 cm above the head bone clears the top of the skull.
    if (Avatar)
    {
        const FVector Head = Avatar->GetHeadWorldLocation();
        if (!Head.IsNearlyZero())
            return Head + FVector(0.f, 0.f, 25.f);
    }
    return GroundAnchor;
}

void ABorn2FlapFlightPawn::PickupOrnithopter()
{
    // Optional shortcut: pick the grounded bird up into the pilot's hand (carry
    // while walking/standing) or set it back down. Carrying keeps locomotion live;
    // the carried bird turns with the pilot's gaze, which also sets the trajectory.
    if (!Avatar || !bCameraGrounded)
        return;
    if (!bBirdHeld)
    {
        if (HoldBird())
        {
            bBirdCarried = true;
            CarryBaseYaw = Avatar->GetFacingYaw();
            ActorOrbitYaw = 0.f;   // start the carried gaze from the current facing
            Avatar->SetCarrying(true);
        }
    }
    else if (!Avatar->IsThrowing())
    {
        ReleaseBird();
        bBirdCarried = false;
        Avatar->SetCarrying(false);
    }
}

bool ABorn2FlapFlightPawn::IsInHandcatchWindow() const
{
    if (!bFlying || !Avatar || bBirdHeld || bBirdCarried || Avatar->IsThrowing() ||
        Avatar->IsCatching() || bThrowCharging)
        return false;
    const FVector Head = Avatar->GetHeadWorldLocation();
    if (Head.IsNearlyZero())
        return false;
    const FVector ToBird = Body->GetComponentLocation() - Head;
    const float Horizontal = FVector(ToBird.X, ToBird.Y, 0.f).Size();
    return Horizontal <= HandCatchRadius &&
           FMath::Abs(ToBird.Z) <= HandCatchMaxDeltaZ &&
           GetSpeed() <= HandCatchMaxSpeed;
}

bool ABorn2FlapFlightPawn::TryHandcatch()
{
    // The "right moment": inside the reach window and slow enough to take.
    if (!IsInHandcatchWindow())
        return false;
    const float SpeedAtCatch = GetSpeed();
    // Cancel any half-baked wind-up and snatch the bird into the pilot's hands.
    bThrowCharging = false;
    ThrowCharge = 0.f;
    PendingThrowCharge = 0.f;
    if (!HoldBird())
        return false;
    AutoFramePilot();   // cut to the pilot so the catch arc is visible
    bBirdCarried = false;
    Avatar->SetCarrying(false);
    Avatar->BeginCatch();
    bFlying = false;
    bThrown = false;   // a catch is no landing — the observer stays put
    if (bShowTrickToasts)
        AnnounceReward(Born2Flap::I18n::T("reward.handcatch"), 2.5f);
    UE_LOG(LogTemp, Display, TEXT("FlightHandcatch speed=%.1fm/s pos=%s"), SpeedAtCatch,
           *Body->GetComponentLocation().ToString());
    return true;
}

void ABorn2FlapFlightPawn::AnnounceReward(const FString& Text, float Duration)
{
    RewardText = Text;
    RewardStart = WorldTime;
    RewardUntil = WorldTime + FMath::Max(0.f, Duration);
}

FString ABorn2FlapFlightPawn::GetRewardText() const
{
    return WorldTime < RewardUntil ? RewardText : FString();
}

float ABorn2FlapFlightPawn::GetRewardAlpha() const
{
    if (WorldTime >= RewardUntil || RewardText.IsEmpty())
        return 0.f;
    // Pop in over 0.12 s, hold at full strength, fade out over the last 0.5 s.
    const float FadeIn = FMath::Clamp(float(WorldTime - RewardStart) / 0.12f, 0.f, 1.f);
    const float FadeOut = FMath::Clamp(float(RewardUntil - WorldTime) / 0.5f, 0.f, 1.f);
    return FMath::Min(FadeIn, FadeOut);
}

void ABorn2FlapFlightPawn::TickAerobatics(float Dt)
{
    // The sky only speaks when the bird is truly flying and toasts are wanted.
    if (!bShowTrickToasts || !bFlying || !Body || Dt <= 0.f)
    {
        TrickAccumPitch = TrickAccumRoll = 0.0;
        TrickPitchDwell = TrickRollDwell = 0.0;
        TrickInvertedTimer = TrickSkimTimer = 0.0;
        return;
    }
    // Chaos truth, independent of the math core: the physics pose + world-space
    // angular velocity, rotated into body axes. Forward = +X (roll), right = +Y
    // (pitch); a loop accumulates about +Y, a barrel roll about +X.
    const FTransform Pose = Body->GetBodyInstance()->GetUnrealWorldTransform(false, true);
    const FVector OmegaBody = Pose.GetRotation().UnrotateVector(Body->GetPhysicsAngularVelocityInRadians());
    const float PitchRate = (float)OmegaBody.Y;
    const float RollRate = (float)OmegaBody.X;
    const float Speed = GetSpeed();
    const bool bCool = WorldTime >= TrickCooldownUntil;

    const auto Advance = [](double& Accum, double& Dwell, float Rate, float Dt) -> double
    {
        // A trick is a continuous rotation: stalling (>1.1 s below 0.6 rad/s)
        // or reversing direction invalidates the accumulated arc.
        if (FMath::Abs(Rate) < 0.6f)
        {
            Dwell += Dt;
            if (Dwell > 1.1) Accum = 0.0;
        }
        else
        {
            Dwell = 0.0;
            if (Accum * Rate < 0.0 && FMath::Abs(Rate) > 0.8f)
                Accum = 0.0;   // reversal cancels the manoeuvre
            Accum += Rate * Dt;
        }
        return Accum;
    };

    const double kFullCircle = 2.0 * PI * 0.92;   // ~331°: exits happen a little early
    if (bCool)
    {
        TrickAccumPitch = Advance(TrickAccumPitch, TrickPitchDwell, PitchRate, Dt);
        TrickAccumRoll = Advance(TrickAccumRoll, TrickRollDwell, RollRate, Dt);
        if (FMath::Abs(TrickAccumPitch) >= kFullCircle && Speed > 4.f && GetAltitude() > 1.f)
        {
            AnnounceReward(Born2Flap::I18n::T("reward.looping"), 2.2f);
            TrickAccumPitch = 0.0;
            TrickCooldownUntil = WorldTime + 2.5;
        }
        else if (FMath::Abs(TrickAccumRoll) >= kFullCircle && Speed > 5.f)
        {
            AnnounceReward(Born2Flap::I18n::T("reward.barrelroll"), 2.2f);
            TrickAccumRoll = 0.0;
            TrickCooldownUntil = WorldTime + 2.5;
        }
    }
    else
    {
        TrickAccumPitch = TrickAccumRoll = 0.0;
        TrickPitchDwell = TrickRollDwell = 0.0;
    }
    // Inverted flight: sustained knife-edge past ~110° of bank while airborne.
    const FVector BodyUp = Pose.GetRotation().RotateVector(FVector::UpVector);
    if (BodyUp.Z < -0.35f && Speed > 3.f)
    {
        TrickInvertedTimer += Dt;
        if (TrickInvertedTimer > 1.5 && bCool)
        {
            AnnounceReward(Born2Flap::I18n::T("reward.inverted"), 2.0f);
            TrickCooldownUntil = WorldTime + 2.5;
            TrickInvertedTimer = 0.0;
        }
    }
    else TrickInvertedTimer = FMath::Max(0.0, TrickInvertedTimer - Dt * 2.0);
    // Skim: a fast sustained pass within 60 cm of the surface.
    if (GetAltitude() < 0.6f && Speed > 6.f)
    {
        TrickSkimTimer += Dt;
        if (TrickSkimTimer > 1.2 && bCool)
        {
            AnnounceReward(Born2Flap::I18n::T("reward.skim"), 2.0f);
            TrickCooldownUntil = WorldTime + 2.5;
            TrickSkimTimer = 0.0;
        }
    }
    else TrickSkimTimer = FMath::Max(0.0, TrickSkimTimer - Dt * 2.0);
}

void ABorn2FlapFlightPawn::StartThrowCharge()
{
    bThrowCharging = true;
    ThrowCharge = 0.f;
    // The direction selection must begin exactly where the player is currently
    // looking: capture the live view rotation before the wind-up cut re-frames
    // the camera, then re-anchor the aim to it once the bird is in the hand.
    FRotator StartLook = FRotator::ZeroRotator;
    if (const APlayerController* PC = Cast<APlayerController>(GetController()))
        if (PC->PlayerCameraManager)
            StartLook = PC->PlayerCameraManager->GetCameraRotation();
    // Lock the throw aim to the captured look NOW: while SPACE is held, plain
    // mouse steers this absolute direction and MMB orbits the camera without
    // touching it — the two modes are fully independent from this point on.
    ThrowAimYaw = float(StartLook.Yaw);
    ThrowAimPitch = float(StartLook.Pitch);
    if (!Avatar)
        return;
    // Only pick up a grounded bird for the wind-up. A flying bird never enters
    // the charge (its SPACE press is the handcatch in Tick), so the pickup
    // here is always the grounded wind-up.
    if (!bBirdHeld && bCameraGrounded)
        HoldBird();
    if (bBirdHeld)
    {
        AutoFramePilot();   // cut to the pilot so the wind-up is visible
        bBirdCarried = false;
        Avatar->SetCarrying(false);
        // Raise the hands to the throw's cocked position and hold the bird there
        // while SPACE is held; the release completes the throw on SPACE up.
        Avatar->BeginThrowWindup();
        AlignThrowAimToLook(StartLook);
    }
}

void ABorn2FlapFlightPawn::FinishThrowCharge()
{
    if (!bThrowCharging)
        return;
    bThrowCharging = false;
    PendingThrowCharge = ThrowCharge;
    ThrowCharge = 0.f;
    if (Avatar && bBirdHeld)
    {
        // Play the throw animation; OnThrowRelease → LaunchFlight reads the charge.
        Avatar->SetCarrying(false);
        Avatar->BeginThrow();
        return;
    }
    // No avatar (or not held): direct launch with the charged strength.
    LaunchFlight();
}

void ABorn2FlapFlightPawn::AlignThrowAimToLook(const FRotator& Look)
{
    // The wind-up cut just framed the over-the-shoulder rig (bThirdPersonActor);
    // the camera and the throw aim share the same orbit offsets (GetThrowAim
    // mirrors ComputePilotOrbit), so re-deriving the offsets from the captured
    // view direction makes the selection start exactly where the player was
    // looking — no snap to the avatar facing (follow ON, which HoldBird's
    // zeroing would jump toward) or to world +X (follow OFF, where the orbit
    // offsets ARE the absolute camera angles).
    if (!bThirdPersonActor)
        return;
    if (!bAutoFollowBird)
    {
        ActorOrbitYaw   = float(Look.Yaw);
        ActorOrbitPitch = float(Look.Pitch);
        return;
    }
    ActorOrbitYaw = float(Look.Yaw - ThrowBaseYaw);
    FVector CamPos; FRotator CamRot;
    ComputePilotOrbit(CamPos, CamRot);   // CamYaw now == Look.Yaw
    // Follow ON adds the aim-at-the-bird pitch to the orbit offset; subtract
    // the (hand-held) bird's part so the camera pitch lands on the captured
    // look. Mirror the camera's [-80,80] clamp for the stored offset.
    ActorOrbitPitch = FMath::Clamp(
        float(Look.Pitch - (Body->GetComponentLocation() - CamPos).Rotation().Pitch),
        -80.f, 80.f);
}

// One source of truth for the charged throw's initial velocity: the preview arc
// and the actual launch read the same numbers, so the drawn curve can never
// diverge from where the bird is initially thrown.
static FVector ThrowLaunchVelocity(float Charge, float Yaw, float Pitch)
{
    // The aim pitch steers the WHOLE launch direction: looking up lobs, looking
    // down dives, and the charge only scales the speed along that direction.
    // The old separate upward bias (220 + charge*150) made every throw arc up,
    // so aiming down could never actually throw down.
    const float Speed = 650.f + Charge * 450.f;
    const float P     = FMath::Clamp(Pitch, -80.f, 80.f);
    return FRotator(P, Yaw, 0.f).Vector() * Speed;
}

void ABorn2FlapFlightPawn::DrawThrowPreview(float Charge, const FVector& Origin, float Yaw, float Pitch)
{
    UWorld* World = GetWorld();
    if (!World)
        return;
    const auto* Mode = Cast<ABorn2FlapGameMode>(World->GetAuthGameMode());
    const FVector WindCm = (Mode ? Mode->WindAt(Origin, WorldTime) : FVector::ZeroVector) * 100.f; // m/s → cm/s
    FVector Vel = ThrowLaunchVelocity(Charge, Yaw, Pitch);
    FVector P = Origin;
    FVector Prev = P;
    const float Dt = 0.08f;
    const int32 Steps = 25;   // ~2 s of flight
    for (int32 i = 1; i <= Steps; ++i)
    {
        Vel += FVector(0.f, 0.f, -980.f) * Dt;   // gravity (cm/s^2)
        P += (Vel + WindCm) * Dt;                // wind advects the bird
        DrawDebugLine(World, Prev, P, FColor(120, 220, 255), false, 0.f, 0, 1.6f);
        DrawDebugPoint(World, P, 6.f, FColor(120, 220, 255), false, 0.f);
        Prev = P;
        if (P.Z < Origin.Z - 200.f)
            break;
    }
}

void ABorn2FlapFlightPawn::LaunchFlight()
{
    // A held bird is mid-throw at hand height — never "grounded" — so it must
    // bypass the grounded/altitude gate. Otherwise the throw release is blocked
    // (bCameraGrounded drops false once the bird leaves the ground) and the bird
    // stays stuck in the pilot's hands — "space does nothing".
    const bool bWasHeld = bBirdHeld;
    // A held bird rides the pilot's hand: its reported velocity/altitude are
    // hand motion, not flight state, so ALL free-flight gates must be skipped
    // (a fast wind-up hand peaks above 1 m/s and would block the release).
    if (!bHealthy || (!bWasHeld && ((!bCameraGrounded && GetAltitude() > .4f) || GetSpeed() > 1.f)))
        return;
    // One explicit hand launch supplies initial momentum; it cannot repeat in
    // the air. Every subsequent acceleration comes from aero forces/gravity.
    // If the pilot walked away from the bird (ground walk mode) the throw
    // starts where the pilot stands and heads the way the pilot is looking;
    // otherwise the bird launches from its resting spot and facing.
    const bool bFromPilot = bPilotWalked || bWasHeld;
    const float Charge = FMath::Clamp(PendingThrowCharge, 0.f, 1.f);
    float LaunchYaw = Body->GetComponentRotation().Yaw;
    float LaunchPitch = 0.f;
    FVector LaunchPos = Body->GetComponentLocation() + FVector(0, 0, 140);
    if (bFromPilot)
    {
        // Throw along the pilot's gaze (yaw + pitch), launched from clearly
        // above the head — not waist height. Looking up lobs, looking down
        // dives: the aim pitch steers the whole trajectory.
        // Read the aim BEFORE releasing the hand-held bird: GetThrowAim must
        // still see bBirdHeld so it uses the stable ThrowBaseYaw/CarryBaseYaw
        // path — releasing first would fall back to the degenerate anchor→bird
        // vector and scatter the launch.
        GetThrowAim(LaunchYaw, LaunchPitch);
        LaunchPos = GetThrowOrigin();
    }
    // If the bird was held in the pilot's hands, detach it and resume physics
    // so it launches from the hands instead of its old resting spot.
    if (bWasHeld)
    {
        ReleaseBird();
        RestoreAutoFrame();   // back to the player's chosen view for the flight
    }
    FRotator Heading(0, LaunchYaw, 0);
    ChaseOrbitYaw = 0.f; ChaseOrbitPitch = -12.f;
    GroundLookYaw = 0.f; GroundLookPitch = 0.f;
    GroundZoom = 1.f; ChaseArmLength = 480.f;
    // The throw wind-up borrowed ActorOrbitYaw/Pitch to rotate the over-the-
    // shoulder follow camera toward the aim (ThrowAimYaw - ThrowBaseYaw). Once
    // the bird launches that offset is stale: clear it so the follow camera
    // re-anchors on the bird instead of staying rotated away by the throw
    // direction. Follow OFF keeps its absolute framing (ReCenterOnThrownBird
    // swings it back on its own), so only the follow path is cleared.
    if (bAutoFollowBird)
    {
        ActorOrbitYaw = 0.f;
        ActorOrbitPitch = 0.f;
    }
    WingSweepPrev.Reset();
    WingWaterDepthPrev.Reset();
    Body->SetWorldLocationAndRotation(LaunchPos, Heading, false, nullptr,
                                      ETeleportType::TeleportPhysics);
    // Charged throw: strength scales with the wheel during the SPACE wind-up,
    // and the gaze pitch steers the direction (up AND down). A quick tap with a
    // level gaze ≈ the old 8.5 m/s hand launch.
    const FVector LaunchVel = ThrowLaunchVelocity(Charge, LaunchYaw, LaunchPitch);
    Body->SetPhysicsLinearVelocity(LaunchVel);
    Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    // Fresh aeroelastic/servo/battery history for the throw: the resting bird
    // equilibrates its strips nose-down on the ground (pitch ≈ −85°), and
    // those stale camber/bend/twist states pitched the launch straight into
    // the ground. The pinned RTS stays; only the firmware context is recreated.
    if (MathBridge)
    {
        bHaveMathRotation = false;
        bHealthy = MathBridge->Load();
        if (bHealthy)
        {
            MathBridge->SetWingModel((uint32_t)PhysicsBirdModel());
            ApplyPropulsion();
            ApplyTuning();
        }
    }
    bCameraGrounded = false;
    bThrown = true;   // awaiting a genuine landing for the observer teleport
    GroundSettleTime = 0;
    bFlying = true;
    // Hard-reset the virtual mouse stick at the moment of the throw so a residual
    // look offset never yanks the bird off its launch heading (hard, immediate).
    Desktop.mouseRoll = Desktop.mousePitch = Desktop.mouseYaw = 0;
    Desktop.rawMouseX = Desktop.rawMouseY = 0;
    RememberLanding(Body->GetComponentLocation());
    UE_LOG(LogTemp, Display, TEXT("FlightHandLaunch fromPilot=%d speed=%.1fm/s vertical=%.1fm/s pitch=%.0f charge=%.2f"), bFromPilot, LaunchVel.Size2D() / 100.f, LaunchVel.Z / 100.f, LaunchPitch, Charge);
}
bool ABorn2FlapFlightPawn::HoldBird()
{
    if (!Avatar || !Avatar->GetCarrySocket() || bBirdHeld)
        return false;
    bBirdHeld = true;
    // Capture the aim base the instant the bird lands in the pilot's hand. The
    // over-the-shoulder rig, the avatar facing and the throw all rotate around
    // this base + ActorOrbitYaw, instead of re-anchoring to the hand-held bird
    // (which would chase its own hand). Zeroing the orbit offset makes the aim
    // start cleanly from the current facing, exactly like carrying.
    ThrowBaseYaw = Avatar->GetFacingYaw();
    ActorOrbitYaw = 0.f;
    // A fresh grip always starts the throw aim at the camera. Lock the absolute
    // direction here (RequestHandLaunch / handcatch also enter through HoldBird),
    // so MMB can orbit the lens later without dragging the aim with it.
    if (const APlayerController* PC = Cast<APlayerController>(GetController()))
        if (PC->PlayerCameraManager)
        {
            const FRotator Cam = PC->PlayerCameraManager->GetCameraRotation();
            ThrowAimYaw = float(Cam.Yaw);
            ThrowAimPitch = float(Cam.Pitch);
        }
    Body->SetSimulatePhysics(false);
    Body->AttachToComponent(Avatar->GetCarrySocket(),
        FAttachmentTransformRules::SnapToTargetNotIncludingScale, NAME_None);
    Body->SetRelativeLocationAndRotation(FVector::ZeroVector, FRotator::ZeroRotator);
    Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
    Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    // Snap the wings to a neutral resting pose the moment the bird lands in the
    // hand. The servo keeps running (the player can still flap while held), but
    // this avoids freezing on whatever mid-flap angle the catch happened at.
    if (LeftShoulder)  LeftShoulder->SetRelativeRotation(FRotator::ZeroRotator);
    if (RightShoulder) RightShoulder->SetRelativeRotation(FRotator::ZeroRotator);
    return true;
}
void ABorn2FlapFlightPawn::ReleaseBird()
{
    if (!bBirdHeld)
        return;
    bBirdHeld = false;
    bBirdCarried = false;
    Body->DetachFromComponent(FDetachmentTransformRules::KeepWorldTransform);
    Body->SetSimulatePhysics(true);
    Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
    Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
}
void ABorn2FlapFlightPawn::SpawnAvatar()
{
    if (!bAvatarEnabled)
        return;
    FActorSpawnParameters Params;
    Params.Owner = this;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Avatar = GetWorld()->SpawnActor<ABorn2FlapAvatar>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
    if (!Avatar)
        return;
    Avatar->SetPerson(AvatarPerson);
    Avatar->SetFootstepVolume(FootstepVolume);
    Avatar->OnThrowRelease.BindUObject(this, &ABorn2FlapFlightPawn::LaunchFlight);
    PrevAvatarFeet = GroundAnchor - FVector(0.f, 0.f, 180.f);
    Avatar->SetPlacement(PrevAvatarFeet, 0.f);
}
void ABorn2FlapFlightPawn::SetFootstepVolume(float Value)
{
    if (FMath::IsFinite(Value))
        FootstepVolume = FMath::Clamp(Value, 0.f, 1.f);
    if (Avatar)
        Avatar->SetFootstepVolume(FootstepVolume);
}

void ABorn2FlapFlightPawn::SetAvatarEnabled(bool bEnabled)
{
    bAvatarEnabled = bEnabled;
    if (!bEnabled)
    {
        // Return a held bird to the world before tearing the pilot down.
        if (bBirdHeld)
            ReleaseBird();
        // Hide/destroy the on-foot pilot immediately when disabled from the menu.
        if (Avatar)
        {
            Avatar->Destroy();
            Avatar = nullptr;
        }
        return;
    }
    // (Re)spawn only when already in a live world (menu opened in-level);
    // otherwise the regular BeginPlay spawn picks the flag up.
    if (!Avatar && HasActorBegunPlay() && !bFlightTest && !bDesktopInputTest)
        SpawnAvatar();
}
void ABorn2FlapFlightPawn::SetAvatarPerson(int32 Index)
{
    AvatarPerson = FMath::Clamp(Index, 0, ABorn2FlapAvatar::GetPersonCount() - 1);
    if (Avatar)
        Avatar->SetPerson(AvatarPerson);
    // Persistence is handled by SaveFlightPreferences() on settings close,
    // matching the other live setters (model, camera, mass, …).
}
void ABorn2FlapFlightPawn::UpdateAvatarState(float Dt)
{
    if (!Avatar)
        return;
    // The pilot's feet sit one eye-height below the ground camera anchor.
    const FVector Feet = GroundAnchor - FVector(0.f, 0.f, 180.f);

    // Throw wind-up (bird held, not carried): freeze locomotion while the throw
    // animation plays, but keep the pilot turning to face the aim so view ==
    // throw (yaw follows the gaze; pitch is the over-the-shoulder lens tilt).
    // The carried case below keeps walking live.
    if (bBirdHeld && !bBirdCarried)
    {
        PrevAvatarFeet = Feet;
        Avatar->SetLocalVelocity(FVector::ZeroVector);
        // The avatar faces the locked throw AIM (world-space, steered only by
        // plain mouse), not the camera, so the body/head stay aimed where the
        // bird will go even while the player orbits the lens with MMB.
        Avatar->SetPlacement(Feet, ThrowAimYaw);
        // Height articulation: the same locked aim pitch leans the throw arc
        // back (high lob) or forward (flat throw).
        Avatar->SetThrowAimPitch(ThrowAimPitch);
        Avatar->SetFirstPerson(bGroundView);
        return;
    }

    // Auto-follow (bAutoFollowBird, C key) with a free bird (not held/carried): the
    // pilot ALWAYS turns to face the bird — even mid-walk — and tilts their
    // head-look up/down toward it. Rotating the camera until the bird leaves
    // the view releases the follow (ApplyPilotOrbit) and the avatar falls
    // back to the rules below. While walking the pilot faces their own
    // A/D-turned facing (and keeps it after the walk ends until the next
    // landing). Otherwise they face the bird; when carrying, the bird is in
    // the hand, so the facing captured at pickup is used — re-anchoring to
    // the hand-held bird would chase the pilot's own hand and spin.
    const bool bFollowFreeBird = bAutoFollowBird && !bBirdHeld && !bBirdCarried;
    float FaceYaw;
    if (bFollowFreeBird)
    {
        FVector ToBird = Body->GetComponentLocation() - GroundAnchor;
        ToBird.Z = 0.f;
        FaceYaw = ToBird.IsNearlyZero() ? float(GroundGaze.Yaw) : ToBird.Rotation().Yaw;
    }
    else if (bWalkModeActive || bPilotFacingValid)
    {
        FaceYaw = PilotFacingYaw;
    }
    else if (bBirdCarried)
    {
        FaceYaw = CarryBaseYaw + ActorOrbitYaw;
    }
    else
    {
        FVector ToBird = Body->GetComponentLocation() - GroundAnchor;
        ToBird.Z = 0.f;
        const float BaseFaceYaw = ToBird.IsNearlyZero()
            ? float(GroundGaze.Yaw)
            : ToBird.Rotation().Yaw;
        FaceYaw = BaseFaceYaw;
    }

    // Head-look articulation for the follow mode: gaze pitch toward the bird
    // (smoothed; the avatar renders it as a gentle whole-body tilt because
    // UE 5.8 has no public per-bone pose API). Damped to zero close-up where
    // the direction degenerates.
    float HeadPitchTarget = 0.f;
    if (bFollowFreeBird)
    {
        const FVector ToBird3 = Body->GetComponentLocation() - GroundAnchor;
        if (ToBird3.Size() > 150.f)
            HeadPitchTarget = FMath::Clamp(float(ToBird3.Rotation().Pitch), -45.f, 45.f);
    }
    AvatarHeadPitch = FMath::FInterpTo(AvatarHeadPitch, HeadPitchTarget, Dt, 8.f);
    Avatar->SetHeadLookPitch(AvatarHeadPitch);

    // Decompose the world displacement into forward / strafe components in the
    // avatar's local frame so it picks walk / strafe / backward correctly.
    const FVector MoveDelta = Feet - PrevAvatarFeet;
    PrevAvatarFeet = Feet;
    const FVector FwdDir = FRotator(0.f, FaceYaw, 0.f).Vector();
    const FVector RightDir = FRotator(0.f, FaceYaw + 90.f, 0.f).Vector();
    const float InvDt = Dt > 0.f ? 1.f / Dt : 0.f;
    const float FwdSpeed = FVector::DotProduct(MoveDelta, FwdDir) * InvDt;
    const float StrSpeed = FVector::DotProduct(MoveDelta, RightDir) * InvDt;

    Avatar->SetLocalVelocity(FVector(FwdSpeed, StrSpeed, 0.f));
    Avatar->SetPlacement(Feet, FaceYaw);
    // First-person ground view = the pilot IS the avatar: hide the own body.
    Avatar->SetFirstPerson(bGroundView);
}
FString ABorn2FlapFlightPawn::GetFlightStatus() const
{
    if (!bHealthy)
        return MathBridge && !MathBridge->IsReady() ? MathBridge->GetStatus()
                                                  : Born2Flap::I18n::T("status.core_stopped");
    if (bReturning)
        return Born2Flap::I18n::T("status.field_edge");
    if (!bFlying)
        return Born2Flap::I18n::T("status.hand_launch");
    if (GetSpeed() < 4.5f)
        return Born2Flap::I18n::T("status.low_airspeed");
    if (Throttle < .08f)
        return Born2Flap::I18n::T("status.gliding");
    return Throttle > .85f ? Born2Flap::I18n::T("status.power_strokes") : Born2Flap::I18n::T("status.flapping");
}

bool ABorn2FlapFlightPawn::StepMath(float DeltaSeconds)
{
    SubstepLoads.Reset();
    const double ProfileStart = FPlatformTime::Seconds();
    if (!bHealthy)
        return false;
    // Use the physics pose with the physics velocities. The rendered component
    // suppresses tiny transform updates and can lag a very small physical roll.
    const FTransform PhysicsTransform = Body->GetBodyInstance()->GetUnrealWorldTransform(false, true);
    FQuat Rotation = PhysicsTransform.GetRotation();
    if (bHaveMathRotation)
    {
        FQuat Correction = (Rotation.Inverse() * LastMathRotation).GetNormalized();
        if (Correction.W < 0) Correction = Correction * -1.0;
        FVector Axis;
        double Angle;
        Correction.ToAxisAndAngle(Axis, Angle);
        if (!MathBridge->TransportAirfields(Axis * Angle))
        {
            ++MathFailures;
            bHealthy = false;
            return false;
        }
    }
    // Held/carried bird: simulation is OFF (kinematic attach). Chaos then reads
    // zero mass/inertia and the body telemetry is the socket's — the held-branch
    // servo step integrated aero loads against that zero mass, exploding the host
    // velocity and re-tripping the sanity cap right after R, trapping the player
    // in the "Flight core stopped" loop. Step with a frozen body state instead;
    // the feedback predictor below is skipped for the same reason.
    const bool bSimulating = Body->IsSimulatingPhysics();
    FVector Velocity = bSimulating ? Body->GetPhysicsLinearVelocity() / 100.0 : FVector::ZeroVector;
    FVector Omega = bSimulating ? Body->GetPhysicsAngularVelocityInRadians() : FVector::ZeroVector;
    // Defense in depth: never feed an exploded body state (e.g. a depenetration
    // spike) into the backend — it would compute absurd forces that trip the
    // sanity cap and disarm the core. 500 m/s is unreachable in any real flight.
    if (Velocity.Size() > 500.0)
    {
        FVector Dir = Velocity.GetSafeNormal(1.e-6);
        Velocity = Dir * 500.0;
    }
    const FVector AuditActualOmega = Omega;
    static FVector AuditPreviousPrediction = FVector::ZeroVector;
    static double AuditPreviousRoll = 0;
    const FVector Inertia = Body->GetInertiaTensor() / 10000.0;
    // The atmospheric field: wind enters as air-relative velocity (aerodynamics)
    // and as phase noise (the resonance layer the servo must lock against).
    const FVector BodyPos = PhysicsTransform.GetLocation();
    // No-slip ground shelter: a resting bird is below the free-stream wind.
    // Smoothly recover the atmospheric field over the first two metres.
    const double Shelter=FMath::SmoothStep(0.0,2.0,double(GetAltitude()));
    const auto* WindMode=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    CurrentWind = bFlightTest ? FVector::ZeroVector : (WindMode?WindMode->WindAt(BodyPos,WorldTime):Born2FlapWind::Sample(BodyPos,WorldTime));
    const FVector Wind = CurrentWind * Shelter;
    // Per-strip wind: every wing strip samples the atmospheric field at its own
    // world position, so gusts, thermals and windward lift can hit one wing
    // without the other (the air is never "missing" at a spot). The delta fed
    // to the solver is local-minus-origin wind in body frame; a uniform field
    // yields zero delta and reduces exactly to the Galilean-invariant origin
    // sample. Skipped when the origin wind vanishes (calm or flight test).
    if (!Wind.IsNearlyZero(1.e-3))
    {
        B2F_WingField Fields[2][B2F_WING_STATIONS]{};
        if (MathBridge->ReadWingFields(Fields[0], Fields[1]))
        {
            double LeftDelta[B2F_WING_STATIONS * 3]{};
            double RightDelta[B2F_WING_STATIONS * 3]{};
            const FVector WindB = Rotation.UnrotateVector(Wind);
            for (uint32 I = 0; I < B2F_WING_STATIONS; ++I)
            {
                for (int32 W = 0; W < 2; ++W)
                {
                    const FVector P = BodyPos + Rotation.RotateVector(FVector(
                        Fields[W][I].position_m[0], Fields[W][I].position_m[1], Fields[W][I].position_m[2]) * 100.0);
                    const FVector LocalWind = (WindMode
                        ? WindMode->WindAt(P, WorldTime)
                        : Born2FlapWind::Sample(P, WorldTime)) * Shelter;
                    const FVector Delta = Rotation.UnrotateVector(LocalWind) - WindB;
                    double* Out = (W == 0 ? LeftDelta : RightDelta);
                    Out[I * 3 + 0] = Delta.X;
                    Out[I * 3 + 1] = Delta.Y;
                    Out[I * 3 + 2] = Delta.Z;
                }
            }
            MathBridge->SetStripWind(LeftDelta, RightDelta);
        }
    }
    MathBridge->InjectWindPhaseNoise(bFlightTest ? 0.0 : FMath::Clamp(CurrentWind.Size()*.15+FMath::Abs(CurrentWind.Z)*.25,0.,4.)*Shelter);
    if (bWaterborne)
        Throttle = RollInput = PitchInput = YawInput = 0.f;
    B2F_PilotInput Pilot{};
    Pilot.throttle = Throttle;
    Pilot.roll = RollInput;
    Pilot.pitch = PitchInput;
    Pilot.yaw = YawInput;
    Pilot.speed_mod = Desktop.speedModifier;
    Pilot.phase_mod = Desktop.phaseModifier;
    Pilot.throttle_mode = bCoupledThrottle ? 1.0 : 0.0;
    B2F_BodyState State{};
    State.delta_time_s = MathDt;
    State.roll_inertia_kg_m2 = Inertia.X > 0.0 ? Inertia.X : DryRollInertiaKgM2;
    // Ground effect: body-origin height above the surface below — terrain and
    // building tops on land, the (animated) water surface over open water so
    // the sea, lakes and the moving Gerstner swell all produce ground effect
    // (a swell crest cushions like a hill). The math core normalises this by
    // wingspan and applies per-strip lift/drag/thrust corrections.
    State.ground_clearance_m = FMath::Max(0.0,
        WindMode ? (BodyPos.Z - WindMode->SurfaceHeight(BodyPos.X, BodyPos.Y, WorldTime)) / 100.0 : 1000.0);
    // Share Chaos's simulated time. At 12 fps the old solver advanced wings
    // ~83 ms while the rigid body advanced only 33 ms: the reaction impulse
    // was lost and the bird appeared to move its wings around a pinned body.
    const UPhysicsSettings* PhysicsSettings = UPhysicsSettings::Get();
    const double MaxPhysicsDt = PhysicsSettings->bSubstepping
        ? PhysicsSettings->MaxSubstepDeltaTime * PhysicsSettings->MaxSubsteps
        : PhysicsSettings->MaxPhysicsDeltaTime;
    const double PhysicsDt = MaxPhysicsDt > UE_SMALL_NUMBER
        ? FMath::Min(double(DeltaSeconds), MaxPhysicsDt) : double(DeltaSeconds);
    // Consume exactly this frame's physical time, including fractional steps.
    // Reusing the last force when no fixed step ran applied an impulse without
    // advancing the hinges; averaging a different duration did the converse.
    double TargetMathDt = 1.0 / FMath::Max(1.0, double(SolverRateHz));
    double TestHz = 240;
    if (bFlightTest && FParse::Value(FCommandLine::Get(), TEXT("B2FPhysicsHz="), TestHz) &&
        FMath::IsFinite(TestHz) && TestHz >= 240 && TestHz <= 3840)
        TargetMathDt = 1.0 / TestHz;
    // PhysicsLoads consumes each sample by duration and splits its impulse
    // across Chaos substeps. Size the aerodynamic steps by the selected rate.
    const int32 StepCount = FMath::Max(1, FMath::CeilToInt(PhysicsDt / TargetMathDt - 1.e-6));
    const double StepDt = PhysicsDt / StepCount;
    if (StepDt <= 0) return false;
    State.delta_time_s = StepDt;
    FVector ForceSum = FVector::ZeroVector, MomentSum = FVector::ZeroVector;
    int32 Steps = 0;
    const bool bVoid = WindMode && WindMode->IsVoidLevel();
    const FVector Gravity = bVoid ? FVector::ZeroVector : FVector(0, 0, -9.81);
    const double CgM = double(CgOffsetMm) / 1000.0;
    const FVector CgBody(-CgM, 0, 0);
    while (Steps < StepCount)
    {
        const FVector W = Rotation.UnrotateVector(Omega);
        // Chaos reports COM velocity; the strip positions use the body origin.
        // v_origin = v_COM - omega cross r_COM, so subsequent omega cross
        // position evaluates each surface relative to the actual CG.
        const FVector V = Rotation.UnrotateVector(Velocity - Wind) - FVector::CrossProduct(W, CgBody);
        for (int I = 0; I < 3; ++I)
        {
            State.linear_velocity_m_s[I] = V[I];
            State.angular_velocity_rad_s[I] = W[I];
        }
        // Gravity/ground reference only. Strip force directions come from
        // their deformed geometry, airflow and convected pressure history.
        // A zero reference disables gravity coupling in the gravity-free Void.
        const FVector UpB = Rotation.UnrotateVector(bVoid ? FVector::ZeroVector : FVector(0.0, 0.0, 1.0));
        State.body_up_body_frame[0] = UpB.X;
        State.body_up_body_frame[1] = UpB.Y;
        State.body_up_body_frame[2] = UpB.Z;
        B2F_FirmwareOutput O{};
        bool Valid = MathBridge->Step(Pilot, State, O);
        const bool BackendValid = Valid;
        const FVector F(O.force_n[0], O.force_n[1], O.force_n[2]);
        const FVector M(O.moment_n_m[0], O.moment_n_m[1], O.moment_n_m[2]);
        if (FParse::Param(FCommandLine::Get(), TEXT("B2FRollResponseTest")))
            RollTestMomentSumX += M.X;
        // Convert the backend's host-equivalent moment to the configured CG.
        // The spatial solve already contains joint recoil and added inertia;
        // the ABI retains the origin-to-CG shift using the raw surface force.
        // CG is aft-positive, so r_cg = (-cg, 0, 0) in the body frame.
        double SurfaceComponents[3]{};
        const bool HasSurfaceForce = MathBridge->ReadExternalForce(SurfaceComponents);
        const FVector SurfaceForce = HasSurfaceForce
            ? FVector(SurfaceComponents[0], SurfaceComponents[1], SurfaceComponents[2]) : F;
        // Shift the surface-force moment, not the reduced host force: the
        // latter contains inertial recoil and a gravity correction, which
        // previously created a spurious CG-dependent pitching moment.
        const FVector Mcg = M - FVector::CrossProduct(CgBody, SurfaceForce);
        CgPitchMomentCorrection = Mcg.Y - M.Y;
        if (Steps == 0 && FParse::Param(FCommandLine::Get(), TEXT("B2FTailControlTrace")))
        {
            B2F_TailField Tail[B2F_TAIL_PATCHES];
            B2F_WingField Fields[2][B2F_WING_STATIONS];
            B2F_WingLoads Loads[2][B2F_WING_STATIONS];
            const int32 TailCount = MathBridge->ReadTailFields(Tail);
            if (TailCount > 0 && MathBridge->ReadWingFields(Fields[0], Fields[1]) &&
                MathBridge->ReadWingLoads(Loads[0], Loads[1]))
            {
                auto V3 = [](const double* Values) { return FVector(Values[0], Values[1], Values[2]); };
                FVector TailForce = FVector::ZeroVector, TailMoment = FVector::ZeroVector;
                FVector TailFlow = FVector::ZeroVector, Normal = FVector::ZeroVector, WingMoment = FVector::ZeroVector;
                double Alpha = 0, Lift[2]{}, MeanU[2]{}, Motor[8]{};
                for (int32 I = 0; I < TailCount; ++I)
                {
                    const auto& Patch = Tail[I];
                    const FVector Force = V3(Patch.lift_n) + V3(Patch.pressure_n) + V3(Patch.drag_n);
                    const FVector Flow = V3(Patch.air_velocity_m_s), N = V3(Patch.normal);
                    const double Vn = FVector::DotProduct(Flow, N);
                    TailForce += Force;
                    TailMoment += V3(Patch.moment_nm) - FVector::CrossProduct(CgBody, Force);
                    TailFlow += Flow / TailCount;
                    Alpha += FMath::RadiansToDegrees(FMath::Atan2(-Vn, (Flow - Vn * N).Size())) / TailCount;
                }
                for (int Side = 0; Side < 2; ++Side)
                    for (uint32 I = 0; I < B2F_WING_STATIONS; ++I)
                    {
                        Normal += V3(Fields[Side][I].normal);
                        WingMoment += V3(Loads[Side][I].moment_nm) -
                            FVector::CrossProduct(CgBody, V3(Loads[Side][I].force_n));
                        Lift[Side] += Rotation.RotateVector(V3(Fields[Side][I].lift_n)).Z;
                        MeanU[Side] += Fields[Side][I].air_velocity_m_s[0] / B2F_WING_STATIONS;
                    }
                Normal.X = 0;
                Normal.Normalize();
                const FVector NormalWorld = Rotation.RotateVector(Normal), Accel = Mcg / Inertia;
                const FRotator Pose = Rotation.Rotator();
                double TailIncidence = 0;
                MathBridge->ReadTailIncidence(TailIncidence);
                MathBridge->ReadRollBalance(Motor);
                UE_LOG(LogTemp, Display, TEXT("TailControlTrace t=%.6f dt=%.9f frameDt=%.9f physicsDt=%.9f pilot=(%.6f,%.6f,%.6f,%.6f) pose=(%.6f,%.6f,%.6f) position=(%.6f,%.6f,%.6f) altitude=%.6f velocity=(%.9f,%.9f,%.9f) rates=(%.9f,%.9f,%.9f) shoulders=(%.6f,%.6f) wingNormalWorld=(%.9f,%.9f,%.9f) tailFlow=(%.9f,%.9f,%.9f) tailAlpha=%.6f tailIncidence=%.6f tailForce=(%.9f,%.9f,%.9f) tailMoment=(%.9f,%.9f,%.9f) wingMoment=(%.9f,%.9f,%.9f) tailYawPlane=%.9f wingYawPlane=%.9f hostAcceleration=(%.9f,%.9f,%.9f) liftWorld=(%.9f,%.9f) meanU=(%.9f,%.9f) motor=(%.9f,%.9f) inertia=(%.9f,%.9f,%.9f) cg=%.9f failures=%d"),
                    WorldTime, StepDt, double(DeltaSeconds), PhysicsDt, Pilot.throttle, Pilot.roll, Pilot.pitch, Pilot.yaw,
                    Pose.Roll, Pose.Pitch, Pose.Yaw, BodyPos.X / 100., BodyPos.Y / 100., BodyPos.Z / 100., GetAltitude(),
                    V.X, V.Y, V.Z, W.X, W.Y, W.Z, O.left_flap_deg, O.right_flap_deg,
                    NormalWorld.X, NormalWorld.Y, NormalWorld.Z, TailFlow.X, TailFlow.Y, TailFlow.Z, Alpha, TailIncidence,
                    TailForce.X, TailForce.Y, TailForce.Z, TailMoment.X, TailMoment.Y, TailMoment.Z,
                    WingMoment.X, WingMoment.Y, WingMoment.Z, FVector::DotProduct(TailMoment, Normal),
                    FVector::DotProduct(WingMoment, Normal), Accel.X, Accel.Y, Accel.Z, Lift[0], Lift[1], MeanU[0], MeanU[1],
                    Motor[6], Motor[7], Inertia.X, Inertia.Y, Inertia.Z, CgBody.X, MathFailures);
            }
        }
        if (bFlightTest && FParse::Param(FCommandLine::Get(), TEXT("B2FCgTest")) && TestTime >= 18)
        {
            const int32 CgSampleBit = TestTime < 19.4 ? 1 : 2;
            if (!(CgTestSamples & CgSampleBit))
            {
                const double ExpectedMm = CgSampleBit == 1 ? -20 : 20;
                const FVector ActualCg = Body->GetComponentQuat().UnrotateVector(Body->GetCenterOfMass() - BodyPos) / 100.;
                B2F_MassProperties CgProps{};
                const bool CgPass = HasSurfaceForce && MathBridge->ReadMassProperties(CgBody.X, CgProps) &&
                    FMath::IsNearlyEqual(double(CgOffsetMm), ExpectedMm, 1.e-5) &&
                    (ActualCg - CgBody).Size() < 1.e-5 &&
                    FMath::IsNearlyEqual(Inertia.Y, CgProps.dry_inertia_kg_m2[1], 1.e-6) &&
                    FMath::IsNearlyEqual(CgPitchMomentCorrection, -CgM * SurfaceForce.Z, 1.e-8);
                UE_LOG(LogTemp, Display, TEXT("CgTest %s settingMm=%.1f actualX=%.5f inertiaY=%.7f forceZ=%.5f hostZ=%.5f pitchCorrection=%.6f"),
                    CgPass ? TEXT("PASS") : TEXT("FAIL"), CgOffsetMm, ActualCg.X, Inertia.Y,
                    SurfaceForce.Z, F.Z, CgPitchMomentCorrection);
                CgTestSamples |= CgSampleBit;
                if (!CgPass) FPlatformMisc::RequestExitWithStatus(false, 1);
            }
        }
        // Mass-scaled force/moment ceilings. The math core clamps the host
        // force to 6·m·g and the moment to 3·m·g (FFI clampVecMag). The old
        // fixed 100 N / 50 N·m thresholds were kestrel-sized: a heavy bird
        // (Arthurdactylus = 2.0 kg → 6 g ≈ 117.7 N, 3 g·m ≈ 58.9 N·m) could
        // exceed them on a legitimate hard pull-up and get disarmed —
        // "too strong force → flight core crashes". Scale to the configured
        // mass with a small margin so the exact clamp value is never rejected.
        const double MassKg = FMath::Max(0.001, double(BodyMassKg));
        const double ForceCeiling  = 6.0 * MassKg * 9.81 * 1.05;
        const double MomentCeiling = 3.0 * MassKg * 9.81 * 1.05;
        Valid = Valid && Finite(F) && Finite(M) && Finite(Mcg) && F.Size() < ForceCeiling && M.Size() < MomentCeiling &&
                FMath::IsFinite(O.left_flap_deg) && FMath::IsFinite(O.right_flap_deg) &&
                FMath::Abs(O.left_flap_deg) <= 85 && FMath::Abs(O.right_flap_deg) <= 85;
        if (!Valid)
        {
            ++MathFailures;
            bHealthy = bFlying = false;
            Accumulator = 0;
            AeroForce = AeroMoment = FVector::ZeroVector;
            UE_LOG(LogTemp, Error, TEXT("FlightMathRejected: backend=%d force=%s moment=%s wings=(%.3f,%.3f) velocity=%s rates=%s; disarmed, R recreates firmware context"),
                   BackendValid, *F.ToString(), *M.ToString(), O.left_flap_deg, O.right_flap_deg, *V.ToString(), *W.ToString());
            return false;
        }
        const FVector WorldForce = Rotation.RotateVector(F);
        const FVector WorldMoment = Rotation.RotateVector(Mcg);
        ForceSum += WorldForce;
        MomentSum += WorldMoment;
        SubstepLoads.Add({WorldForce, WorldMoment, StepDt});
        if (FParse::Param(FCommandLine::Get(), TEXT("B2FRollResponseTest")))
        {
            RollTestTorqueSumX += WorldMoment.X;
            ++RollTestMathSteps;
        }
        LeftFlap = O.left_flap_deg;
        RightFlap = O.right_flap_deg;
        BackLeftFlap = O.back_left_flap_deg;    // four-wing back pair (0 on two-wing birds)
        BackRightFlap = O.back_right_flap_deg;
        BatterySoc = O.battery_soc;
        LastMechanicalPower = O.mechanical_power_w;
        LastPhaseError = O.phase_error;
        LastKGainMod = O.k_gain_mod;
        FlapHz = O.flap_hz;
        // Integrate diagnostic averages at physics rate: sampling only the
        // last strip evaluation of a rendered frame can alias the wingbeat.
        if (bVectors)
        {
            B2F_WingField StatsFields[2][B2F_WING_STATIONS];
            B2F_WingLoads StatsLoads[2][B2F_WING_STATIONS];
            if (MathBridge->ReadWingFields(StatsFields[0], StatsFields[1]) &&
                MathBridge->ReadWingLoads(StatsLoads[0], StatsLoads[1]))
            {
                const double Blend = bStripStatsValid ? 1.0 - FMath::Exp(-StepDt / .5) : 1.0;
                for (int Side = 0; Side < 2; ++Side)
                {
                    FVector Stats = FVector::ZeroVector;
                    for (uint32 I = 0; I < B2F_WING_STATIONS; ++I)
                    {
                        const auto& Field = StatsFields[Side][I];
                        Stats.X += Rotation.RotateVector(FVector(Field.lift_n[0], Field.lift_n[1], Field.lift_n[2])).Z;
                        Stats.Y += Field.air_velocity_m_s[0] / B2F_WING_STATIONS;
                        Stats.Z += StatsLoads[Side][I].moment_nm[0];
                    }
                    SmoothedStripStats[Side] += Blend * (Stats - SmoothedStripStats[Side]);
                }
                bStripStatsValid = true;
            }
        }
        else bStripStatsValid = false;
        // Predict BOTH linear and rotational feedback between wing evaluations.
        // Holding angular velocity for a whole 30 Hz frame made aerodynamic
        // roll damping overshoot. Chaos receives these loads in time order and
        // stays authoritative for the actual rigid body and contacts. While the
        // body is held (simulation off) there is no valid mass/inertia to divide
        // by and no Chaos rigid-body state to predict — skip the integration.
        if (bSimulating)
        {
            Velocity += (WorldForce / double(Body->GetMass()) + Gravity) * StepDt;
            Omega += Rotation.RotateVector(Mcg / Inertia) * StepDt;
            const double Rate = Omega.Size();
            if (Rate > UE_SMALL_NUMBER)
                Rotation = (FQuat(Omega / Rate, Rate * StepDt) * Rotation).GetNormalized();
        }
        ++Steps;
    }
    if (Steps)
    {
        AeroForce = ForceSum / Steps;
        AeroMoment = MomentSum / Steps;
    }
    LastMathRotation = Rotation;
    if (bFlightTest && FParse::Param(FCommandLine::Get(), TEXT("B2FWingAirTrace")))
    {
        UE_LOG(LogTemp, Display, TEXT("SpatialHostTrace t=%.9f actual=(%.12f,%.12f,%.12f) previousPredicted=(%.12f,%.12f,%.12f) predicted=(%.12f,%.12f,%.12f)"),
            TestTime, AuditActualOmega.X, AuditActualOmega.Y, AuditActualOmega.Z,
            AuditPreviousPrediction.X, AuditPreviousPrediction.Y, AuditPreviousPrediction.Z, Omega.X, Omega.Y, Omega.Z);
        UE_LOG(LogTemp, Display, TEXT("WingAirIntegration t=%.6f actualWorldX=%.9f previousPredictedWorldX=%.9f predictedWorldX=%.9f appliedWorldX=%.9f dt=%.9f actualRoll=%.9f previousPredictedRoll=%.9f predictedRoll=%.9f"),
            TestTime, AuditActualOmega.X, AuditPreviousPrediction.X, Omega.X, AeroMoment.X, PhysicsDt,
            PhysicsTransform.Rotator().Roll, AuditPreviousRoll, Rotation.Rotator().Roll);
        AuditPreviousPrediction = Omega;
        AuditPreviousRoll = Rotation.Rotator().Roll;
    }
    bHaveMathRotation = true;
    MathProfileSeconds += FPlatformTime::Seconds() - ProfileStart;
    MathProfileSteps += Steps;
    if (++MathProfileFrames >= 120)
    {
        UE_LOG(LogTemp, Display, TEXT("FlightPhysicsTiming frameMs=%.3f stepMs=%.3f steps=%d frameDt=%.6f physicsDt=%.6f massKg=%.4f rollInertia=%.8f"),
            MathProfileSeconds * 1000 / MathProfileFrames,
            MathProfileSeconds * 1000 / FMath::Max(1, MathProfileSteps), Steps,
            DeltaSeconds, PhysicsDt, bSimulating ? double(Body->GetMass()) : double(BodyMassKg), Inertia.X);
        MathProfileSeconds = 0; MathProfileSteps = 0; MathProfileFrames = 0;
    }
    return true;
}

void ABorn2FlapFlightPawn::UpdateAeroAudio(float Dt)
{
    if (!AudioSynth || !bHealthy)
        return;

    const FVector P = Body->GetComponentLocation();
    const FVector V = Body->GetPhysicsLinearVelocity() / 100.0;
    const auto* WeatherMode=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    const FVector Wind = (WeatherMode ? WeatherMode->WindAt(P,WorldTime) : Born2FlapWind::Sample(P,WorldTime))*FMath::SmoothStep(0.0,2.0,double(GetAltitude()));
    const FVector AirVel = V - Wind;
    // The wing's aero hiss ("wind" voice) is pure AIRSPEED: |V - Wind| rises and
    // falls as the field veers or gusts, but it is NOT artificially pumped by the
    // field's own gust slew. That slew lives in the ambient wind layer
    // (ABorn2FlapSoundscape) instead, so the airfield and the wind no longer
    // amplify and echo each other through the wing.

    born2flap::aeroaudio::FTelemetry Tel;
    Tel.airspeed = AirVel.Size();
    Tel.altitude = GetAltitude();
    Tel.thermal_strength = FMath::Clamp((double)Wind.Z / 6.0, 0.0, 1.0);
    const double Load = FMath::Clamp(LastMechanicalPower / 50.0, 0.0, 1.0);
    // Gearbox birds (8, 9, 11) drive a single motor + two gear stages, NOT a
    // servo pair. Feed the motor voice from the crank cadence (rotor RPM = crank
    // Hz × gear ratio × 60) and the mechanical load, and silence the servo
    // voices. Servo birds keep the servo whine and leave the motor silent.
    const bool bGearbox = (BirdModel == 8 || BirdModel == 9 || BirdModel == 11);
    if (bGearbox)
    {
        const double CrankHz = FMath::Max(FlapHz, MeasuredWingbeatHz);
        Tel.motor_rpm = CrankHz * 60.0 * double(GearboxGearRatioValue);
        Tel.motor_load = Load;
        Tel.servo_load_l = 0.0;
        Tel.servo_load_r = 0.0;
    }
    else
    {
        Tel.servo_load_l = Load;
        Tel.servo_load_r = Load;
    }
    const float FlapDelta = LeftFlap - PrevLeftFlap;                     // deg this tick; + = wing rising
    Tel.sweep_rate = Dt > 0.f ? FMath::Abs((double)FlapDelta) / Dt : 0.0;
    // Lock the audio beat to the REAL stroke instead of a 2+5·throttle guess
    // (which drifted from the servo-driven flap and sounded laggy/desynced).
    // Detect the top of the stroke where the flap velocity flips rising→falling
    // and measure the period. Falls back to the throttle estimate while gliding.
    const bool bFlapRisingNow = FlapDelta > 0.f;
    if (bFlapRising && !bFlapRisingNow)
    {
        const double Now = WorldTime;
        if (LastStrokeTopTime >= 0.0)
        {
            const double Period = Now - LastStrokeTopTime;
            if (Period > 0.03 && Period < 2.0)               // 0.5..33 Hz sanity window
                MeasuredWingbeatHz = 1.0 / Period;
        }
        LastStrokeTopTime = Now;
    }
    bFlapRising = bFlapRisingNow;
    // No stroke top for a while means the wings have stopped flapping: drop the
    // measured rate so the throttle estimate takes over again.
    if (LastStrokeTopTime >= 0.0 && (WorldTime - LastStrokeTopTime) > 1.5)
        MeasuredWingbeatHz = 0.0;
    // Amplitude must be quantified by the flap rate itself. The old "+2.0" floor
    // kept the wing voice "flapping" at 2 Hz even on a perched/gliding bird (no
    // measured stroke), which the synth read as a rhythmic thump at rest. No
    // measured flap → 0 Hz, so the wing voice goes silent at rest and the throttle
    // estimate (0..5 Hz) only ramps in while actually throttling up.
    Tel.wingbeat_hz = MeasuredWingbeatHz > 0.5 ? MeasuredWingbeatHz : (5.0 * Throttle);
    // Wing audio is FORCE-DRIVEN, not wingbeat-driven. Read the per-strip
    // aerodynamic force the physics computed last step and derive two signals:
    //   wing_force   → total |force| (steady stream + the natural flap transient)
    //   wing_flutter → |force − low-pass(force)| (the high-frequency separation)
    // There is no synthetic wingbeat clock, so a glide is a constant stream and
    // a flap is the real force transient.
    double WingStripForces[B2F_WING_STATIONS * 2];
    double ForceTotal = 0.0;
    if (MathBridge && MathBridge->ReadWingForces(&WingStripForces[0], &WingStripForces[B2F_WING_STATIONS]))
    {
        for (int32 I = 0; I < B2F_WING_STATIONS * 2; ++I)
            ForceTotal += FMath::Abs(WingStripForces[I]);
    }
    // Reference: ~2.5 g of body weight — the peak aero force a hard downstroke
    // reaches. Normalizing by weight keeps the flap pulse sized to the bird.
    const double WeightN = double(Body->IsSimulatingPhysics() ? Body->GetMass() : BodyMassKg) * 9.81;
    const double WingForceRef = FMath::Max(2.0, WeightN * 2.5);
    const double ForceSmooth = FMath::Clamp(Dt * 6.0, 0.0, 1.0);   // ~0.17 s low-pass
    WingForceLp += (ForceTotal - WingForceLp) * ForceSmooth;
    Tel.wing_force = FMath::Clamp(ForceTotal / WingForceRef, 0.0, 1.0);
    Tel.wing_flutter = FMath::Clamp(FMath::Abs(ForceTotal - WingForceLp) / (WingForceRef * 0.5), 0.0, 1.0);
    Tel.phase_error_rad = LastPhaseError;
    Tel.k_gain_mod = LastKGainMod;
    Tel.stall_margin = FMath::Clamp((Tel.airspeed - 3.5) / 6.0, 0.0, 1.0);

    // Listener-relative perspective from the camera.
    const UCameraComponent* Listener = bGroundView ? GroundCamera : (bFpvAirView ? FpvCamera : Camera);
    const FVector CamLoc = Listener->GetComponentLocation();
    const FVector ToBird = P - CamLoc;
    const double DistCm = ToBird.Size();
    Tel.listener_distance = FMath::Max(DistCm / 100.0, 0.5);
    const FVector ToBirdN = DistCm > 1.0 ? ToBird / DistCm : Listener->GetForwardVector();
    const FVector CamFwd = Listener->GetForwardVector();
    Tel.listener_bearing = FMath::Atan2(FVector::DotProduct(Listener->GetRightVector(), ToBirdN), FVector::DotProduct(CamFwd, ToBirdN));
    Tel.approach_speed = bGroundView ? -FVector::DotProduct(V, ToBirdN) : 0.0;

    born2flap::ui::FProps Voices[6];
    born2flap::aeroaudio::Mix(Tel, Voices);
    const char* const* Names = born2flap::aeroaudio::VoiceNames();
    // Headroom before the synth sums/clamps voices, especially at onboard distance.
    const double CameraGain=bGroundView ? 1.0 : (bFpvAirView ? .40 : .50);
    for (int32 I = 0; I < 6; ++I)
    {
        double Gain=born2flap::aeroaudio::GetNum(Voices[I],"gain");
        // Voice 1 is "wing" — the wingbeat, voices 2/3 are the servo whine
        // ("servo_l"/"servo_r"), and voice 5 is the gearbox "motor". The servos
        // and motor are the mechanical partner of the flap, so they ride the
        // SAME WINGBEAT VOLUME slider as the wing (servos at 80%), and are
        // exempt from the onboard headroom cut (CameraGain) for the same reason:
        // that cut was what buried the flap and its mechanical texture in FPV.
        if (I == 1)            Gain *= WingbeatVolume;
        else if (I == 2 || I == 3) Gain *= WingbeatVolume * 0.80;
        else if (I == 5)       Gain *= WingbeatVolume;
        else                   Gain *= CameraGain;
        born2flap::aeroaudio::SetNum(Voices[I],"gain",Gain);
        AudioSynth->SetVoiceParams(Names[I], Voices[I]);
    }

    PrevLeftFlap = LeftFlap;
}

void ABorn2FlapFlightPawn::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (bTerrainWait)
        TickTerrainWait(DeltaSeconds);
    // Deferred-spawn safety: if the POI list never arrived from the GameMode at
    // spawn time (the one-time copy in BeginPlay ran before the auth GameMode was
    // reachable — seen on mobile), the lone "START LINE" fallback is all we have.
    // Re-sync from the GameMode's authoritative list the moment it is available
    // so the F8 / map overlay show the real level POIs instead of one stale entry.
    if (POIs.IsEmpty() || (POIs.Num() == 1 && POIs[0].Key == TEXT("poi.start_line")))
    {
        if (const ABorn2FlapGameMode* Mode = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
        {
            if (!Mode->GetPOIs().IsEmpty())
            {
                POIs = Mode->GetPOIs();
                SelectedPoi = FMath::Clamp(Mode->GetInitialPoiIndex(), 0, POIs.Num() - 1);
            }
        }
    }
    // Ease the map overview blend every frame (both in and out) so the camera
    // transitions smoothly between the normal view and the top-down map.
    MapBlend = FMath::FInterpTo(MapBlend, MapBlendTarget, FMath::Clamp(DeltaSeconds, 0.f, .1f), 3.5f);
    // F8/Esc are owned here, in one place. The panel is NOT a paused menu any
    // more (no SetPause), so this tick runs while it is open and simply freezes
    // the simulation below. The keys are captured by a Slate input pre-processor
    // (registered in BeginPlay): while the panel is open FInputModeGameAndUI
    // keeps the mouse on the UMG tree but diverts keyboard away from PlayerInput,
    // so PlayerInput-level queries silently return false for F8/Esc. The
    // pre-processor sees every key-down before that routing and defers the
    // toggle to this tick.
    bool bF8Pressed = false, bEscPressed = false;
    if (const auto Proc = StaticCastSharedPtr<FPanelKeyInputProcessor>(PanelKeyProcessor))
    {
        bF8Pressed = Proc->ConsumeF8();
        bEscPressed = Proc->ConsumeEsc();
    }
    // Belt-and-braces fallback: in some input-mode sessions FInputModeGameAndUI
    // leaves keyboard on PlayerInput while the pre-processor never sees F8/Esc.
    // Query PlayerInput directly too, so the panel can never become un-closable.
    if (APlayerController* PanelPC = Cast<APlayerController>(GetController()))
    {
        bF8Pressed = bF8Pressed || PanelPC->WasInputKeyJustPressed(born2flap::keybinds::Get(TEXT("TogglePoi")));
        bEscPressed = bEscPressed || PanelPC->WasInputKeyJustPressed(born2flap::keybinds::Get(TEXT("ClosePanel")));
    }
    // The main menu (F10) is modal and owned by the GameMode. While it is open,
    // F8/Esc must not open or close the settings panel / POI overlay here.
    const bool bMenuOpen = [&]()
    {
        const ABorn2FlapGameMode* GM = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
        return GM && GM->IsMenuOpen();
    }();
    // Bird's-eye map overview: modal to flight. While open, the map camera is
    // blended in and the flight simulation freezes; Esc closes it back to the
    // previous (first/third-person) view.
    if (bMapViewOpen)
    {
        if (bEscPressed && !bMenuOpen)
            CloseMapView();
        else
            TickMapView(FMath::Clamp(DeltaSeconds, 0.f, .1f));
        return;
    }
    if (bF8Pressed && !bMenuOpen)
    {
        // F8 toggles the POI overlay (settings are reached from the F10 menu now).
        if (IsFlightSettingsOpen()) { /* F8 is inert while settings are open */ }
        else if (IsPoiOverlayOpen()) ClosePoiOverlay();
        else OpenPoiOverlay();
        return;
    }
    if (IsFlightSettingsOpen())
    {
        if (bEscPressed && !bMenuOpen) CloseFlightSettings();
        return;
    }
    if (IsPoiOverlayOpen())
    {
        if (bEscPressed && !bMenuOpen) ClosePoiOverlay();
        return;
    }
    const float Dt = FMath::Clamp(DeltaSeconds, 0.f, .1f);
    WorldTime += Dt;
    if(FParse::Param(FCommandLine::Get(),TEXT("B2FAudioTest")))
    {
        if(WorldTime>3 && WorldTime<3+Dt) LaunchFlight();
        if(WorldTime>15) {
            const bool Pass=AudioSynth && AudioSynth->CheckRenderedAudio();
            FPlatformMisc::RequestExitWithStatus(false,Pass ? 0 : 1);
        }
    }
    float Effort = 0, Steer = 0, Pitch = 0, Roll = 0;
    float MouseX = 0, MouseY = 0, Wheel = 0;
    bool WDown = false, MuteMouseYaw = false, MuteMouseRoll = false, MmbDown = false;
    bool MmbPressed = false, MmbReleased = false;
    bool RmbDown = false, RmbPressed = false, RmbReleased = false;
    bool ResetMouse = false;
    bool Launch = false, Reset = false;
    bool bThrowPressed = false, bThrowReleased = false;
    if (auto *PC = Cast<APlayerController>(GetController()))
    {
        using namespace born2flap::keybinds;
        if (PC->WasInputKeyJustPressed(Get(TEXT("GroundView")))) ToggleGroundView();
        if (PC->WasInputKeyJustPressed(Get(TEXT("FpvView")))) ToggleFpvView();
        // J resets the view orientation to the default follow framing; C toggles
        // the pilot-centric auto-follow of the bird.
        if (PC->WasInputKeyJustPressed(Get(TEXT("ResetView")))) ResetCameraView();
        if (PC->WasInputKeyJustPressed(Get(TEXT("FollowToggle")))) ToggleAutoFollow();
        if (bFpvAirView)
        {
            if (PC->WasInputKeyJustPressed(Get(TEXT("FpvAngleDown")))) FpvCameraAngleDeg = FMath::Clamp(FpvCameraAngleDeg - 5.f, -45.f, 45.f);
            if (PC->WasInputKeyJustPressed(Get(TEXT("FpvAngleUp")))) FpvCameraAngleDeg = FMath::Clamp(FpvCameraAngleDeg + 5.f, -45.f, 45.f);
        }
        if (RcController)
            RcController->Tick(PC, Dt);
        WDown = PC->IsInputKeyDown(Get(TEXT("Throttle")));
        MmbDown = PC->IsInputKeyDown(Get(TEXT("FreeCamera")));
        MmbPressed = PC->WasInputKeyJustPressed(Get(TEXT("FreeCamera")));
        MmbReleased = PC->WasInputKeyJustReleased(Get(TEXT("FreeCamera")));
        Effort = born2flap::DesktopInput::KeyboardThrottle(
            WDown, PC->IsInputKeyDown(EKeys::LeftControl) || PC->IsInputKeyDown(EKeys::RightControl),
            PC->IsInputKeyDown(EKeys::LeftShift) || PC->IsInputKeyDown(EKeys::RightShift));
        // Signed device deltas, before legacy axis curves/FOV scaling. The desktop
        // transmitter owns sensitivity and keeps the negative half of every channel.
        if (PC->PlayerInput)
        {
            MouseX = PC->PlayerInput->GetRawKeyValue(EKeys::MouseX);
            MouseY = PC->PlayerInput->GetRawKeyValue(EKeys::MouseY);
        }
        Wheel = PC->GetInputAnalogKeyState(EKeys::MouseWheelAxis);
        MuteMouseYaw = PC->IsInputKeyDown(EKeys::LeftMouseButton);
        RmbDown = PC->IsInputKeyDown(EKeys::RightMouseButton);
        // FPV keeps RMB as the flight roll-mute; in every other view the RMB
        // owns the zoom and the mouse keeps steering the roll stick.
        MuteMouseRoll = bFpvAirView && RmbDown;
        RmbPressed = PC->WasInputKeyJustPressed(EKeys::RightMouseButton);
        RmbReleased = PC->WasInputKeyJustReleased(EKeys::RightMouseButton);
        // LMB/Space centre the mouse stick on a fresh press; RMB must NOT — it
        // owns the zoom, and zeroing the stick would snap the bird back to
        // level mid-manoeuvre.
        ResetMouse = PC->WasInputKeyJustPressed(EKeys::LeftMouseButton) ||
                      PC->WasInputKeyJustPressed(EKeys::SpaceBar);
        // RMB temporary zoom+aim: hold to snap the camera to the bird and zoom
        // in, release to restore the chosen view. FPV keeps RMB as the flight
        // roll-mute only (there is no aim to snap to on the bird's own nose).
        // Release is handled first so a same-frame release+press (automated
        // input rigs) ends the frame re-activated, never stuck off.
        if (bRmbZoom && RmbReleased)
        {
            RestoreViewSnapshot();
            bRmbZoom = false;
        }
        if (RmbPressed && !bRmbZoom && !bFpvAirView && !bMenuOpen &&
            !IsFlightSettingsOpen() && !IsPoiOverlayOpen())
        {
            SaveViewSnapshot();
            bRmbZoom = true;
            AnnounceZoom();   // show the zoom amount the moment it engages
        }
        // While the RMB zoom is held, the wheel tunes the zoom factor (2..20)
        // instead of the flapping speed modifier; a middle click resets the
        // factor to the default zoom.
        if (bRmbZoom)
        {
            const float PrevZoomFactor = RmbZoomFactor;
            if (MmbPressed) RmbZoomFactor = RmbZoomDefault;
            if (!FMath::IsNearlyZero(Wheel))
                RmbZoomFactor = FMath::Clamp(RmbZoomFactor + Wheel * 1.f, 2.f, 20.f);
            Wheel = 0.f; // consumed — no speed-modifier scroll while zooming
            // Corner toast: re-announce the live zoom amount whenever the lens
            // factor moves (wheel steps, MMB reset).
            if (!FMath::IsNearlyEqual(PrevZoomFactor, RmbZoomFactor))
                AnnounceZoom();
        }
        // Z/X rotate, T/G tilt the camera in every mode (position-based keys —
        // on German keyboards the physical Y/X keys; Unreal's Windows virtual
        // keys are scan-position based, so no layout translation is needed).
        const float CamRot = (PC->IsInputKeyDown(Get(TEXT("CameraRotRight"))) ? 1.f : 0.f) -
                             (PC->IsInputKeyDown(Get(TEXT("CameraRotLeft"))) ? 1.f : 0.f);
        const float CamPitch = (PC->IsInputKeyDown(Get(TEXT("CameraPitchUp"))) ? 1.f : 0.f) -
                               (PC->IsInputKeyDown(Get(TEXT("CameraPitchDown"))) ? 1.f : 0.f);
        if (!FMath::IsNearlyZero(CamRot) && !bMenuOpen && !bRmbZoom)
        {
            const float CamDelta = CamRot * 90.f * Dt;
            if (bFpvAirView) FpvCameraYawDeg = FMath::Clamp(FpvCameraYawDeg + CamDelta, -120.f, 120.f);
            else if (bGroundView || bThirdPersonActor) ApplyPilotOrbit(CamDelta, 0.f);
            else ChaseOrbitYaw += CamDelta;
        }
        if (!FMath::IsNearlyZero(CamPitch) && !bMenuOpen && !bRmbZoom)
        {
            const float CamDelta = CamPitch * 90.f * Dt;
            if (bFpvAirView) FpvCameraAngleDeg = FMath::Clamp(FpvCameraAngleDeg + CamDelta, -45.f, 45.f);
            else if (bGroundView || bThirdPersonActor) ApplyPilotOrbit(0.f, CamDelta);
            else ChaseOrbitPitch = FMath::Clamp(ChaseOrbitPitch + CamDelta, -80.f, 10.f);
        }
        // Page Up/Down translate the chase lens vertically (height, not angle).
        // FPV is the bird's own eye so it has no height offset to translate.
        const float CamHeight = (PC->IsInputKeyDown(Get(TEXT("CameraRaise"))) ? 1.f : 0.f) -
                                (PC->IsInputKeyDown(Get(TEXT("CameraLower"))) ? 1.f : 0.f);
        if (!FMath::IsNearlyZero(CamHeight) && !bMenuOpen && !bRmbZoom && !bFpvAirView)
            CameraHeightOffset = FMath::Clamp(CameraHeightOffset + CamHeight * 140.f * Dt, -150.f, 450.f);
        if (RcController && RcController->IsPanelOpen())
        {
            MouseX = MouseY = Wheel = 0;
            MuteMouseYaw = MuteMouseRoll = true;
        }
        // A drag (any mouse move or scroll while MMB is held) marks the press as
        // an orbit gesture; a clean click (no move/scroll) resets on release.
        if (MmbPressed) bMmbOrbitDragged = false;
        if (MmbDown && (!FMath::IsNearlyZero(MouseX) || !FMath::IsNearlyZero(MouseY) || !FMath::IsNearlyZero(Wheel)))
            bMmbOrbitDragged = true;
        Steer = (PC->IsInputKeyDown(Get(TEXT("YawRight"))) ? 1.f : 0.f) - (PC->IsInputKeyDown(Get(TEXT("YawLeft"))) ? 1.f : 0.f);
        Roll = (PC->IsInputKeyDown(Get(TEXT("RollRight"))) ? 1.f : 0.f) - (PC->IsInputKeyDown(Get(TEXT("RollLeft"))) ? 1.f : 0.f);
        Pitch = (PC->IsInputKeyDown(Get(TEXT("PitchUp"))) ? 1.f : 0.f) -
                (PC->IsInputKeyDown(Get(TEXT("PitchDown"))) || PC->IsInputKeyDown(Get(TEXT("PitchDownAlt"))) ? 1.f : 0.f);
#if PLATFORM_IOS || PLATFORM_ANDROID
        // Mobile touch: the engine's DefaultVirtualJoysticks twin-stick overlay
        // injects Gamepad_LeftX/Y + Gamepad_RightX/Y analog axes (SVirtualJoystick
        // -> SceneViewport -> PlayerInput::InputKey). Drive the virtual Mode-2
        // transmitter exactly like the RC/keyboard path:
        //   left stick  = throttle (Y, push up) + yaw (X)
        //   right stick = pitch (Y, push up)  + roll (X)
        if (PC->PlayerInput)
        {
            const float LX = PC->PlayerInput->GetRawKeyValue(EKeys::Gamepad_LeftX);
            const float LY = PC->PlayerInput->GetRawKeyValue(EKeys::Gamepad_LeftY);
            const float RX = PC->PlayerInput->GetRawKeyValue(EKeys::Gamepad_RightX);
            const float RY = PC->PlayerInput->GetRawKeyValue(EKeys::Gamepad_RightY);
            const float Dead = 0.06f;
            const float LeftX  = FMath::Abs(LX) < Dead ? 0.f : LX;
            const float LeftY  = FMath::Abs(LY) < Dead ? 0.f : LY;
            const float RightX = FMath::Abs(RX) < Dead ? 0.f : RX;
            const float RightY = FMath::Abs(RY) < Dead ? 0.f : RY;
            // SceneViewport negates Gamepad_RightY before it reaches PlayerInput,
            // so a positive RightY means thumb down (LeftY stays thumb-up). Rebuild
            // both sticks as "up-positive" Y so the chosen throttle/pitch sticks
            // behave identically regardless of which physical stick they live on.
            const float LeftUpY  = LeftY;
            const float RightUpY = -RightY;

            // Configurable twin-stick layout (throttle stick, roll stick). Pitch
            // always lives on the non-throttle stick; yaw on the non-roll stick.
            const bool bThrottleRight = (MobileThrottleStick == 1);
            const bool bRollRight     = (MobileRollStick == 1);
            const float PitchY    = bThrottleRight ? LeftUpY   : RightUpY;
            const float RollX     = bRollRight     ? RightX    : LeftX;
            const float YawX      = bRollRight     ? LeftX     : RightX;

            // Throttle is a LATCHED lever — it holds its value on release. The
            // dedicated bottom lever (Born2FlapTouchControls -> SetLatchedThrottle)
            // and the virtual throttle stick write the SAME latched value. The
            // stick is an ABSOLUTE source (push up = full, centre = half, push
            // down = zero) so the channel tracks the stick while touched and
            // parks where it was when released. The engine thumb still recenters
            // visually on lift (an SVirtualJoystick limitation), but the latched
            // value — mirrored by the bottom lever — does not.
            if (FMath::Abs(LeftUpY) > 0.12f)
                LatchedThrottle = FMath::Clamp((LeftUpY + 1.f) * 0.5f, 0.f, 1.f);
            const float TouchThrottle = LatchedThrottle;
            Effort = TouchThrottle;
            WDown  = TouchThrottle > 0.05f;
            // Touch sticks share the desktop per-axis gains (axis.roll/axis.pitch/
            // axis.yaw sliders -> MouseGains.X/Y/Z). A negative gain inverts the
            // channel, so no separate invert toggle is needed.
            Steer  = YawX  * (float)MouseGains.Z;
            Roll   = RollX * (float)MouseGains.X;
            Pitch  = PitchY * (float)MouseGains.Y;
            // Hand-launch on throttle-up while grounded (there is no Space bar).
            if (TouchThrottle < 0.25f)
                bTouchLaunchPrimed = true;
            else if (bTouchLaunchPrimed && !bFlying)
            {
                bTouchLaunchPrimed = false;
                Launch = true;
            }
            // No desktop pointer on touch; keep the mouse stick neutral so a
            // stale desktop delta can never bleed into the flight channels.
            MouseX = MouseY = Wheel = 0.f;
            MuteMouseYaw = MuteMouseRoll = true;
        }
#endif
        // Desktop throw is charged: SPACE press winds up, release throws (hold
        // longer = stronger). RC/mobile keep the instant Launch path below.
        bThrowPressed  = PC->WasInputKeyJustPressed(Get(TEXT("Launch")));
        bThrowReleased = PC->WasInputKeyJustReleased(Get(TEXT("Launch")));
        Reset = PC->WasInputKeyJustPressed(Get(TEXT("Reset")));
        // Alt+R (per binding) marks the current pose as the reset entry point
        // instead of resetting — checked while the R edge is still fresh so a
        // later Alt release cannot flip a genuine reset into a mark.
        if (Reset && born2flap::keybinds::IsDown(TEXT("SetRespawn"), PC))
        {
            MarkResetEntryPoint();
            Reset = false;
        }
        if (RcController)
        {
            Launch = (Launch || RcController->LaunchPressed()) && !RcController->IsPanelOpen();
            Reset |= RcController->ResetPressed();
        }
        // Always hard-reset the virtual mouse stick on a throw (rebound-safe), so
        // no residual look offset spoils the launch.
        if (Launch || bThrowPressed)
            ResetMouse = true;
        // Optional pickup shortcut: pick the grounded bird up into the pilot's
        // hand (carry while walking) or set it back down. In flight the pickup
        // key is a second handcatch trigger (same rule as SPACE): grabbing the
        // air near the pilot catches the bird instead of teleporting it.
        if (PC->WasInputKeyJustPressed(Get(TEXT("Pickup"))))
        {
            if (bFlying)
                TryHandcatch();
            else
                PickupOrnithopter();
        }
        if (PC->WasInputKeyJustPressed(Get(TEXT("ToggleVectors"))))
        {
            VectorView = (VectorView + 1) % 5;
            bVectors = VectorView != 0;
        }
        if (PC->WasInputKeyJustPressed(Get(TEXT("ToggleUi"))))
            ToggleUIHidden();
        if (PC->WasInputKeyJustPressed(Get(TEXT("ThrottleMode"))))
            ToggleThrottleMode();
    }
    // Ground interaction: holding the middle mouse button (or the ALT walk
    // modifier) puts the player in walk/look mode. W/S + arrows walk the
    // ground observer (the pilot), G/E
    // strafe, A/D turn the pilot, and the mouse orbits the camera — around the
    // PILOT in the pilot views (the pilot no longer turns with it), around the
    // bird in chase view. Releasing MMB returns to flight inputs, where W flaps
    // the wings to creep the bird into position for the next throw.
    // Walk/look mode also works in flight (cinematic ground-level shots while
    // the bird is still airborne). The bird is never carried along — it stays
    // put and only the pilot (ground observer) walks.
    // Holding the walk-mode key (ALT by default, rebindable on the settings
    // page) also enters walk/look mode — same rules as MMB. Suppressed while
    // the settings panel is open so modifier capture there never walks.
    bool bWalkModDown = false;
    if (auto* PC = Cast<APlayerController>(GetController()))
        bWalkModDown = born2flap::keybinds::IsDown(TEXT("WalkModifier"), PC);
    const bool bGroundWalk = (MmbDown || (bWalkModDown && !IsFlightSettingsOpen()))
                             && !bMenuOpen && !bThrowCharging;
    bWalkModeActive = bGroundWalk;
    if (bGroundWalk)
    {
        if (auto* PC = Cast<APlayerController>(GetController()))
        {
            using namespace born2flap::keybinds;
            const float WalkFwd = FMath::Clamp(
                (PC->IsInputKeyDown(Get(TEXT("Throttle"))) ? 1.f : 0.f) - (PC->IsInputKeyDown(Get(TEXT("PitchDown"))) ? 1.f : 0.f) +
                (PC->IsInputKeyDown(Get(TEXT("PitchUp"))) ? 1.f : 0.f) - (PC->IsInputKeyDown(Get(TEXT("PitchDownAlt"))) ? 1.f : 0.f),
                -1.f, 1.f);
            // Strafe lives on G/E (the arrows keep working as alternates);
            // A/D now TURN the pilot instead of strafing.
            const float WalkStr = FMath::Clamp(
                (PC->IsInputKeyDown(Get(TEXT("StrafeRight"))) ? 1.f : 0.f) - (PC->IsInputKeyDown(Get(TEXT("StrafeLeft"))) ? 1.f : 0.f) +
                (PC->IsInputKeyDown(Get(TEXT("RollRight"))) ? 1.f : 0.f) - (PC->IsInputKeyDown(Get(TEXT("RollLeft"))) ? 1.f : 0.f),
                -1.f, 1.f);
            const float Turn = (PC->IsInputKeyDown(Get(TEXT("YawRight"))) ? 1.f : 0.f) -
                               (PC->IsInputKeyDown(Get(TEXT("YawLeft"))) ? 1.f : 0.f);
            const float LookSens = 0.22f;   // degrees per raw mouse count
            const float TurnRate = 240.f;   // degrees per second (A/D)
            // Walk vs run: holding Shift (sprint) roughly doubles the ground
            // observer's pace so the pilot can cover ground when scouting.
            const bool bRun = born2flap::keybinds::IsDown(TEXT("SprintModifier"), PC);
            // Per-character pace: each pilot walks/runs at their own speed
            // (falls back to the shared 220/440 cm/s when no avatar is up).
            const float WalkSpeed = bRun
                ? (Avatar ? Avatar->GetRunSpeedCm() : 440.f)
                : (Avatar ? Avatar->GetWalkSpeedCm() : 220.f);
            // Seed the pilot's own facing on the first walk step: toward the
            // bird (or the carry/throw base when the bird is in the hand).
            if (!bPilotFacingValid)
            {
                FVector ToBird = Body->GetComponentLocation() - GroundAnchor;
                ToBird.Z = 0.f;
                PilotFacingYaw = bBirdCarried ? CarryBaseYaw
                    : bBirdHeld ? ThrowBaseYaw
                    : (ToBird.IsNearlyZero() ? float(GroundGaze.Yaw) : ToBird.Rotation().Yaw);
                bPilotFacingValid = true;
            }
            if (!FMath::IsNearlyZero(Turn))
                PilotFacingYaw += Turn * TurnRate * Dt;
            // Walk basis: in actor first-person view (bGroundView) W/S/Q/E move
            // relative to the VIEWPORT (camera forward), so the pilot walks where
            // they look regardless of the bird or their A/D-turned facing.
            // Otherwise bird-follow mode moves relative to the bird's position
            // (W toward the bird, S away, Q/E sideways); the free pilot walks
            // along their own A/D-turned facing.
            if (!bFpvAirView)
            {
                float WalkBasisYaw = PilotFacingYaw;
                if (bGroundView && GroundCamera)
                {
                    FVector CamFwd = GroundCamera->GetForwardVector();
                    CamFwd.Z = 0.f;
                    if (!CamFwd.IsNearlyZero())
                        WalkBasisYaw = CamFwd.Rotation().Yaw;
                }
                else if (bAutoFollowBird && !bBirdHeld && !bBirdCarried)
                {
                    FVector ToBird = Body->GetComponentLocation() - GroundAnchor;
                    ToBird.Z = 0.f;
                    if (!ToBird.IsNearlyZero())
                        WalkBasisYaw = ToBird.Rotation().Yaw;
                }
                const FVector Dir = FRotator(0.f, WalkBasisYaw, 0.f).Vector() * WalkFwd +
                                    FRotator(0.f, WalkBasisYaw + 90.f, 0.f).Vector() * WalkStr;
                if (!Dir.IsNearlyZero())
                    MoveWalker(Dir.GetSafeNormal() * (WalkSpeed * Dt));
            }
            // Mouse orbit — the camera turns around the pilot (pilot views) or
            // around the bird (chase). Suppressed while RMB temporarily zooms.
            if (!bRmbZoom)
            {
                if (bGroundView)
                {
                    // Ground perspective: free-look (can turn away from the bird).
                    // The invert flag mirrors the existing chase-orbit convention so
                    // a single option can flip this free-look without touching flight.
                    const float Inv = bFreeLookInvert ? -1.f : 1.f;
                    ApplyPilotOrbit(-Inv * MouseX * LookSens, -Inv * MouseY * LookSens);
                }
                else if (bThirdPersonActor)
                {
                    // Actor-follow: MMB-drag orbits the camera around the pilot;
                    // A/D turns the pilot underneath it.
                    ApplyPilotOrbit(-MouseX * LookSens, -MouseY * LookSens);
                }
                else if (!bFpvAirView)
                {
                    // Third-bird (chase) perspective: orbit the camera around the bird.
                    ChaseOrbitYaw -= MouseX * LookSens;
                    ChaseOrbitPitch -= MouseY * LookSens;
                    ChaseOrbitPitch = FMath::Clamp(ChaseOrbitPitch, -80.f, 10.f);
                }
            }
            // Scroll-wheel zoom (MMB held). Ground view: lens zoom to keep a far
            // bird readable or inspect it up close. Chase view: dolly the spring
            // arm — zooming in far enough switches to the onboard FPV lens, and
            // scrolling out leaves it again. Suppressed while RMB temporarily
            // zooms (the RMB hold owns the view until release).
            if (!FMath::IsNearlyZero(Wheel) && !bRmbZoom)
            {
                const float Scroll = FMath::Clamp(Wheel, -1.f, 1.f);
                if (bGroundView)
                {
                    if (bActorZoomFirstPerson)
                    {
                        // Entered first-person by wheel-zoom: scrolling out returns
                        // to third person once the shoulder arm passes the switch
                        // point (continuous, matching the chase dolly convention).
                        ActorArmLength = FMath::Clamp(ActorArmLength - Scroll * 40.f, 60.f, 1000.f);
                        if (ActorArmLength > 120.f)
                        {
                            bActorZoomFirstPerson = false;
                            bFirstPerson = false;
                            SyncCameraState();
                            if (PC->PlayerCameraManager) PC->PlayerCameraManager->SetGameCameraCutThisFrame();
                        }
                    }
                    else
                    {
                        GroundZoom = FMath::Clamp(GroundZoom - Scroll * 0.12f, 0.3f, 3.5f);
                    }
                }
                else if (bFpvAirView)
                {
                    // FPV sits at the innermost end of the chase arm. Keep the wheel
                    // consistent with the chase dolly: wheel-down zooms back out and
                    // leaves FPV only once the arm has passed the switch point —
                    // continuous, not a reversed binary jump. Wheel-up stays fully
                    // zoomed in.
                    if (Scroll < 0.f)
                    {
                        ChaseArmLength = FMath::Clamp(ChaseArmLength - Scroll * 60.f, 60.f, 2000.f);
                        if (ChaseArmLength > 90.f)
                        {
                            bFpvAirView = false;
                            if (PC->PlayerCameraManager) PC->PlayerCameraManager->SetGameCameraCutThisFrame();
                        }
                    }
                }
                else if (bThirdPersonActor)
                {
                    // Actor-follow: wheel dollies the over-the-shoulder camera.
                    // Zoomed close enough it becomes the pilot's first-person eyes.
                    ActorArmLength = FMath::Clamp(ActorArmLength - Scroll * 40.f, 60.f, 1000.f);
                    if (ActorArmLength <= 90.f)
                    {
                        ActorArmLength = 90.f;
                        bFirstPerson = true;
                        bActorZoomFirstPerson = true;
                        SyncCameraState();
                        if (PC->PlayerCameraManager) PC->PlayerCameraManager->SetGameCameraCutThisFrame();
                    }
                }
                else
                {
                    ChaseArmLength = FMath::Clamp(ChaseArmLength - Scroll * 60.f, 60.f, 2000.f);
                    if (ChaseArmLength <= 90.f)
                    {
                        ChaseArmLength = 90.f;
                        bFpvAirView = true;
                        if (PC->PlayerCameraManager) PC->PlayerCameraManager->SetGameCameraCutThisFrame();
                    }
                }
            }
        }
        // Neutralise the bird's steering surfaces while the pilot is walking on
        // the ground. The throttle (wing flap) stays live on the ground and while
        // the bird is held/carried, so the wings can always be moved and flapped;
        // only roll/pitch/yaw and the throw/reset are suppressed. In flight the
        // bird keeps its throttle + sticks so orbiting the chase camera never
        // stops the wings — only the mouse is diverted to orbit.
        MouseX = MouseY = Wheel = 0.f;
        if (!bFlying)
        {
            Roll = Pitch = Steer = 0.f;
            WDown = false;
            // Keep Reset live on the ground: R must re-create the firmware
            // context even when the bird is stopped (core-stopped recovery).
            // Only the launch/throw is suppressed while walking.
            Launch = false;
        }
    }
    // A clean middle-mouse click (press + release with no drag/scroll) snaps the
    // chase orbit + zoom back to their default follow position (J does the same
    // plus the FPV angle and the follow lock).
    if (MmbReleased && !bMmbOrbitDragged && !bMenuOpen)
    {
        ChaseOrbitYaw = 0.f; ChaseOrbitPitch = -12.f;
        ChaseArmLength = 480.f;
        GroundZoom = 1.f;
        GroundLookYaw = 0.f; GroundLookPitch = 0.f;
        ActorOrbitYaw = 0.f;
        ActorOrbitPitch = 0.f;
        ActorArmLength = 240.f;
        bActorZoomFirstPerson = false;
        bAutoFollowBird = true;
        bGroundGazeReady = false;
        if (bFpvAirView)
        {
            bFpvAirView = false;
            if (auto* PC = Cast<APlayerController>(GetController()); PC && PC->PlayerCameraManager)
                PC->PlayerCameraManager->SetGameCameraCutThisFrame();
        }
    }
#if PLATFORM_IOS || PLATFORM_ANDROID
    // Mobile multi-touch: a single-finger drag (or a parallel two-finger pan)
    // rotates the view — chase orbit in the air, free-look on the ground — while
    // pinch + pivot walk the ground observer. Mirrors the desktop MMB orbit/walk.
    if (!bMenuOpen && !IsFlightSettingsOpen() && !IsPoiOverlayOpen() && !IsMapViewOpen() && !bFlightTest && !bDesktopInputTest)
    {
        UpdateTouchGestures(DeltaSeconds, Cast<APlayerController>(GetController()));
        if (!FMath::IsNearlyZero(GestureViewYaw) || !FMath::IsNearlyZero(GestureViewPitch))
        {
            if (bGroundView)
            {
                const float Inv = bFreeLookInvert ? -1.f : 1.f;
                GroundLookYaw -= Inv * GestureViewYaw;
                GroundLookPitch -= Inv * GestureViewPitch;
                GroundLookPitch = FMath::Clamp(GroundLookPitch, -80.f, 89.f);
            }
            else if (!bFpvAirView)
            {
                ChaseOrbitYaw -= GestureViewYaw;
                ChaseOrbitPitch -= GestureViewPitch;
                ChaseOrbitPitch = FMath::Clamp(ChaseOrbitPitch, -80.f, 10.f);
            }
        }
        // Pinch → camera zoom (in the air; the ground observer keeps the walk
        // mapping above and zooms its own lens below).
        if (!bGroundView && !FMath::IsNearlyZero(GesturePinchZoom))
        {
            if (!bFpvAirView && !bThirdPersonActor)
            {
                const float ZoomF = FMath::Clamp(1.f - GesturePinchZoom * 3.f, 0.5f, 2.f);
                ChaseArmLength = FMath::Clamp(ChaseArmLength * ZoomF, 60.f, 2000.f);
            }
        }
        if (bGroundView)
        {
            // Latch the walk: a pan/zoom/pinch/pivot gesture sets a direction and
            // a speed from the drag length, and the pilot KEEPS walking in that
            // direction after the fingers lift (coasting gently to a stop). A long
            // drag runs, a short drag walks.
            const bool bGestureWalking = !FMath::IsNearlyZero(GestureWalkForward) ||
                                         !FMath::IsNearlyZero(GestureWalkStrafe);
            if (bGestureWalking)
            {
                const float FwdYaw = float(GroundGaze.Yaw + GroundLookYaw);
                const FVector Dir = FRotator(0.f, FwdYaw, 0.f).Vector() * GestureWalkForward +
                                    FRotator(0.f, FwdYaw + 90.f, 0.f).Vector() * GestureWalkStrafe;
                if (!Dir.IsNearlyZero())
                {
                    GestureWalkLatchedDir = Dir.GetSafeNormal();
                    // Drag length (this frame's displacement) -> walk/run speed.
                    GestureWalkLatchedSpeed = FMath::Clamp(
                        Dir.Size() / FMath::Max(DeltaSeconds, 1e-3f), 120.f, 460.f);
                }
            }
            if (GestureWalkLatchedSpeed > 1.f)
            {
                MoveWalker(GestureWalkLatchedDir * GestureWalkLatchedSpeed * DeltaSeconds);
                if (!bGestureWalking)
                    GestureWalkLatchedSpeed = FMath::Max(0.f, GestureWalkLatchedSpeed - 300.f * DeltaSeconds);
            }
            else
            {
                GestureWalkLatchedSpeed = 0.f;
                GestureWalkLatchedDir = FVector::ZeroVector;
            }
        }
    }
#endif
    // Desktop charged throw: press winds up (may pick the bird up), release
    // throws. Must run BEFORE the held-bird early return below, otherwise the
    // release would never be seen while the bird is in the pilot's hand.
    // Desktop SPACE while flying is the handcatch — never the wind-up, which
    // used to pick a flying bird out of the air and fold its wings ("space
    // resets the wing position"). On the ground SPACE keeps its charged throw.
    if (bThrowPressed && !bMenuOpen)
    {
        if (bFlying)
            TryHandcatch();
        else
            StartThrowCharge();
    }
    if (bThrowReleased && !bMenuOpen)
        FinishThrowCharge();
    // While SPACE is held the mouse re-aims the throw and the wheel sets the
    // strength; the wind-aware preview arc follows both live so the player can
    // plan in difficult wind. The deltas are consumed here so they never leak
    // into the flight stick on the non-held (avatar-less) charge path.
    if (bThrowCharging)
    {
        const float AimSens = 0.22f;   // degrees per raw mouse count
        if (MmbDown)
        {
            // MMB held: orbit the CAMERA (around the pilot/bird) only — the
            // locked throw aim stays exactly where it was.
            if (bGroundView)
            {
                const float Inv = bFreeLookInvert ? -1.f : 1.f;
                GroundLookYaw   -= Inv * MouseX * AimSens;
                GroundLookPitch -= Inv * MouseY * AimSens;
                GroundLookPitch  = FMath::Clamp(GroundLookPitch, -80.f, 89.f);
            }
            else if (bThirdPersonActor)
            {
                ActorOrbitYaw   -= MouseX * AimSens;
                ActorOrbitPitch -= MouseY * AimSens;
                ActorOrbitPitch  = FMath::Clamp(ActorOrbitPitch, -80.f, 80.f);
            }
            else
            {
                ChaseOrbitYaw   -= MouseX * AimSens;
                ChaseOrbitPitch -= MouseY * AimSens;
                ChaseOrbitPitch  = FMath::Clamp(ChaseOrbitPitch, -80.f, 10.f);
            }
        }
        else
        {
            // Plain mouse: steer the locked throw aim directly (the trajectory).
            // Follow OFF keeps this fully independent of the lens; Follow ON
            // (below) re-aims the over-the-shoulder camera to match, so the
            // player always looks along the launch direction instead of throwing
            // the bird off-screen.
            ThrowAimYaw   -= MouseX * AimSens;
            ThrowAimPitch -= MouseY * AimSens;
            ThrowAimPitch  = FMath::Clamp(ThrowAimPitch, -80.f, 80.f);
            if (bAutoFollowBird && bThirdPersonActor)
                ActorOrbitYaw = ThrowAimYaw - ThrowBaseYaw;
        }
        ThrowCharge = FMath::Clamp(ThrowCharge + Wheel * 0.15f, 0.f, 1.f);
        // Strength-shaped wind-up: the avatar's cock pose follows the charge
        // live, so more strength = a deeper reach-back and the throw starts
        // from that more wound-up position on release.
        if (Avatar)
            Avatar->SetThrowCharge(ThrowCharge);
        MouseX = MouseY = Wheel = 0.f;
        float PreviewYaw, PreviewPitch;
        GetThrowAim(PreviewYaw, PreviewPitch);
        DrawThrowPreview(ThrowCharge, GetThrowOrigin(), PreviewYaw, PreviewPitch);
    }
    UpdateAvatarState(DeltaSeconds);
    // Must run BEFORE the held-bird early return below: the held phase is exactly
    // what the throw-anim test samples (hand travel while the clip plays).
    if (bThrowAnimTest)
        CheckThrowAnimTest(DeltaSeconds);
    // Held bird = passive prop for the BODY (physics is off, so no aero force,
    // ground creep, water or throw/catch logic can move it), but the wings keep
    // a live servo so the player can move them fully and flap while holding or
    // carrying. Step the solver for the flap angles only, apply the wing visuals
    // and return before the body-physics path below.
    if (bBirdHeld)
    {
        Desktop.Step(DeltaSeconds, Effort, WDown, Roll, Pitch, Steer, MouseX, MouseY, Wheel, MuteMouseYaw, MuteMouseRoll, ResetMouse, MouseGains.X, MouseGains.Y, MouseGains.Z, ControlExpo);
        Throttle = Desktop.throttle;
        RollInput = PitchInput = YawInput = 0.f;
        if (RcController && RcController->IsEnabled() && RcController->IsConnected())
            Throttle = RcController->GetChannels()[0];
        if (StepMath(Dt))
        {
            // Wing flap visual only — mirror the tail end of Tick so the wings
            // move fully while held/carried without touching the body.
            VisualRoot->SetRelativeRotation(FRotator::ZeroRotator);
            const float MountPitch = float(Tuning.vertical_mount_angle_deg);
            const float FlapL = LeftFlap, FlapR = RightFlap;   // visual follows the physics stroke exactly
            if (RavenLeftShoulder) RavenLeftShoulder->SetRelativeRotation(FRotator(MountPitch, 0, FlapL));
            if (RavenRightShoulder) RavenRightShoulder->SetRelativeRotation(FRotator(MountPitch, 0, -FlapR));
            LeftShoulder->SetRelativeRotation(FRotator(MountPitch, 0, FlapL));
            RightShoulder->SetRelativeRotation(FRotator(MountPitch, 0, -FlapR));
            if(MembraneLeftShoulder) MembraneLeftShoulder->SetRelativeRotation(FRotator(0,0,FlapL));
            if(MembraneRightShoulder) MembraneRightShoulder->SetRelativeRotation(FRotator(0,0,-FlapR));
            if(RavenstoneLeftShoulder) RavenstoneLeftShoulder->SetRelativeRotation(FRotator(0,0,FlapL));
            if(RavenstoneRightShoulder) RavenstoneRightShoulder->SetRelativeRotation(FRotator(0,0,-FlapR));
            if(ArticulatedKestrelLeftShoulder) ArticulatedKestrelLeftShoulder->SetRelativeRotation(FRotator(0,0,FlapL));
            if(ArticulatedKestrelRightShoulder) ArticulatedKestrelRightShoulder->SetRelativeRotation(FRotator(0,0,-FlapR));
            if(PterosaurLeftShoulder) PterosaurLeftShoulder->SetRelativeRotation(LeftShoulder->GetRelativeRotation());
            if(PterosaurRightShoulder) PterosaurRightShoulder->SetRelativeRotation(RightShoulder->GetRelativeRotation());
            if(TurtleLeftShoulder) TurtleLeftShoulder->SetRelativeRotation(LeftShoulder->GetRelativeRotation());
            if(TurtleRightShoulder) TurtleRightShoulder->SetRelativeRotation(RightShoulder->GetRelativeRotation());
            if(MantaLeftShoulder) MantaLeftShoulder->SetRelativeRotation(FRotator(0, -MantaMountSweepDeg, FlapL));
            if(MantaRightShoulder) MantaRightShoulder->SetRelativeRotation(FRotator(0, +MantaMountSweepDeg, -FlapR));
            if(DuneFrontLeftShoulder)  DuneFrontLeftShoulder->SetRelativeRotation(DuneShoulderRotation(DuneFrontMountAngleDeg, DuneFrontArmAngleDeg, DuneFrontServoPitchDeg, DuneFrontWingPitchDeg, FlapL, -1.0f));
            if(DuneFrontRightShoulder) DuneFrontRightShoulder->SetRelativeRotation(DuneShoulderRotation(DuneFrontMountAngleDeg, DuneFrontArmAngleDeg, DuneFrontServoPitchDeg, DuneFrontWingPitchDeg, -FlapR, 1.0f));
            if(DuneBackLeftShoulder)   DuneBackLeftShoulder->SetRelativeRotation(DuneShoulderRotation(DuneBackMountAngleDeg, DuneBackArmAngleDeg, DuneBackServoPitchDeg, DuneBackWingPitchDeg, BackLeftFlap, -1.0f));
            if(DuneBackRightShoulder)  DuneBackRightShoulder->SetRelativeRotation(DuneShoulderRotation(DuneBackMountAngleDeg, DuneBackArmAngleDeg, DuneBackServoPitchDeg, DuneBackWingPitchDeg, -BackRightFlap, 1.0f));
            if(ArthurLeftShoulder) ArthurLeftShoulder->SetRelativeRotation(FRotator(0,0,FlapL));
            if(ArthurRightShoulder) ArthurRightShoulder->SetRelativeRotation(FRotator(0,0,-FlapR));
            UpdateArthur(Dt);
            UpdateArticulatedWings(Dt);
        }
        return;
    }
    if (bFlightTest)
    {
        MouseX = MouseY = Wheel = 0;
        WDown = false;
        const double Previous = TestTime;
        TestTime += DeltaSeconds;
        Launch = (Previous < 3 && TestTime >= 3) || (Previous < 98 && TestTime >= 98);
        Effort = TestTime >= 3 && TestTime < 12                          ? .72f
                 : (TestTime >= 15 && TestTime < 40) || (TestTime >= 98) ? 1.f
                                                                         : 0.f;
        Steer = TestTime >= 32 && TestTime < 36 ? .6f : 0;
        Roll = TestTime >= 36 && TestTime < 36.5 ? .5f : 0;
        Pitch = TestTime >= 26 && TestTime < 28 ? .75f : 0;
        if (TestTime >= 12.8 && TestTime < 13.2)
        {
            Steer = .25f;
            Roll = -.25f;
            Pitch = .15f;
        }
        Reset = TestTime >= 96 && !bTestResetSent;
        if (Reset)
            bTestResetSent = true;
        if (bSoakTest || bHandlingTest)
        {
            Effort = TestTime >= 3 ? .78f : 0;
            Steer = 0;
            Roll = 0;
            Pitch = 0;
            Reset = false;
            Launch = Previous < 3 && TestTime >= 3;
        }
        if (bHandlingTest && ((Previous < 15 && TestTime >= 15) || (Previous < 35 && TestTime >= 35)))
        {
            FRotator Attitude = Body->GetComponentRotation();
            Attitude.Roll = TestTime < 25 ? 20 : -20;
            Body->SetWorldRotation(Attitude, false, nullptr, ETeleportType::TeleportPhysics);
            Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
            UE_LOG(LogTemp, Display, TEXT("HandlingTest bank perturbation %.1f degrees; sticks neutral"), Attitude.Roll);
        }
        if (FParse::Param(FCommandLine::Get(), TEXT("B2FPitchBalanceTest")))
        {
            double TestThrottle=.72, TestPitch=0;
            FParse::Value(FCommandLine::Get(), TEXT("B2FPitchTestThrottle="), TestThrottle);
            FParse::Value(FCommandLine::Get(), TEXT("B2FPitchTestInput="), TestPitch);
            Effort = TestTime >= 3 ? FMath::Clamp(float(TestThrottle),0.f,1.f) : 0;
            Roll = Pitch = Steer = 0;
            if (TestTime >= 3) Pitch=FMath::Clamp(float(TestPitch),-1.f,1.f);
            Launch = Reset = false;
            double WheelSetting = .5;
            FParse::Value(FCommandLine::Get(), TEXT("B2FTestWheel="), WheelSetting);
            Desktop.speedModifier = FMath::Clamp(WheelSetting, 0., 1.);
            if (Previous < 3 && TestTime >= 3)
            {
                if (FParse::Param(FCommandLine::Get(), TEXT("B2FCgSliderTest")))
                {
                    // The CG knob lives in the Brain-authored flight desk; the
                    // action path (HandleBrainAction "bird.cg") is the only
                    // surface — the deprecated native panel is gone.
                    bool BrainPass = true;
                    if (auto* Mode = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
                        for (float Mm : {-50.f,0.f,50.f})
                        {
                            Mode->HandleBrainAction(TEXT("bird.cg"), Mm, TEXT(""));
                            BrainPass &= FMath::IsNearlyEqual(GetCgOffsetMm(), Mm, .001f);
                        }
                    else BrainPass = false;
                    UE_LOG(LogTemp, Display, TEXT("CgActionTest %s brain=%d"),
                        BrainPass ? TEXT("PASS") : TEXT("FAIL"), BrainPass);
                    if (!BrainPass) FPlatformMisc::RequestExitWithStatus(false, 1);
                }
                ResetFlight();
                double TestCg = 0;
                FParse::Value(FCommandLine::Get(), TEXT("B2FPitchTestCg="), TestCg);
                SetCgOffsetMm(TestCg);
                Body->SetWorldLocationAndRotation(FVector(0, 0, 10000), FRotator::ZeroRotator,
                    false, nullptr, ETeleportType::TeleportPhysics);
                Body->SetPhysicsLinearVelocity(FParse::Param(FCommandLine::Get(), TEXT("B2FPitchTestLaunch"))
                    ? FVector(850, 0, 220) : FVector(500, 0, 0));
                Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
                bFlying = true;
            }
            if (TestTime >= 3)
            {
                const double Angle = Body->GetComponentRotation().Pitch;
                PitchTestPeak = FMath::Max(PitchTestPeak, FMath::Abs(Angle));
                if (TestTime >= 9)
                {
                    PitchTestIntegral += Angle * DeltaSeconds;
                    PitchTestDuration += DeltaSeconds;
                }
            }
            if (TestTime >= 15 && !bTestFinished)
            {
                bTestFinished = true;
                bool GeometryPass = true;
                if (FParse::Param(FCommandLine::Get(), TEXT("B2FCgSliderTest")))
                {
                    int32 Tested = 0;
                    for (auto* Shoulder : {MembraneLeftShoulder.Get(), MembraneRightShoulder.Get()})
                        if (Shoulder)
                            for (USceneComponent* Child : Shoulder->GetAttachChildren())
                                if (auto* Wing = Cast<UBorn2FlapWingMesh>(Child))
                                {
                                    GeometryPass &= Wing->HasValidDeformation();
                                    ++Tested;
                                }
                    GeometryPass &= Tested == 2;
                    UE_LOG(LogTemp, Display, TEXT("WingGeometryTest %s wings=%d"), GeometryPass ? TEXT("PASS") : TEXT("FAIL"), Tested);
                }
                const bool Pass = GeometryPass && bHealthy && MathFailures == 0 && SafetyResets == 0 &&
                    PitchTestPeak < 60 && GetAltitude() > 20;
                UE_LOG(LogTemp, Display, TEXT("PitchBalanceTest %s cgMm=%.1f wheel=%.2f peakPitch=%.3f meanPitch=%.3f altitude=%.3f speed=%.3f mathFailures=%d"),
                    Pass ? TEXT("PASS") : TEXT("FAIL"), CgOffsetMm, Desktop.speedModifier,
                    PitchTestPeak, PitchTestIntegral/FMath::Max(.001,PitchTestDuration), GetAltitude(), GetSpeed(), MathFailures);
                FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 1);
            }
        }
        double YawTestDirection = 0;
        if (FParse::Value(FCommandLine::Get(), TEXT("B2FYawBankTest="), YawTestDirection))
        {
            YawTestDirection = YawTestDirection < 0 ? -1 : 1;
            Effort = TestTime >= 3 ? .72f : 0;
            Steer = TestTime >= 18 && TestTime < 22 ? .3f * YawTestDirection : 0;
            double YawRampSeconds = 0;
            FParse::Value(FCommandLine::Get(), TEXT("B2FYawTestRamp="), YawRampSeconds);
            if (YawRampSeconds > 0) Steer *= FMath::Clamp((TestTime - 18) / YawRampSeconds, 0., 1.);
            if (TestTime >= 18 && FParse::Param(FCommandLine::Get(), TEXT("B2FYawTestGlide"))) Effort = 0;
            Roll = Pitch = 0;
            Reset = false;
            Launch = Previous < 3 && TestTime >= 3;
            // Isolate an airborne turn: ground contacts before the command
            // otherwise supply uncontrolled roll/yaw impulses to this test.
            if (Launch)
            {
                ResetFlight();
                Body->SetWorldLocationAndRotation(FVector(0, 0, 10000), FRotator::ZeroRotator,
                    false, nullptr, ETeleportType::TeleportPhysics);
                Body->SetPhysicsLinearVelocity(FVector(500, 0, 0));
                Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
                bFlying = true;
                Launch = false;
            }
            if (Previous < 18 && TestTime >= 18)
            {
                YawTestStartHeading = Body->GetComponentRotation().Yaw;
                YawTestStartBank = Body->GetComponentRotation().Roll;
            }
            if (Previous < 18.25 && TestTime >= 18.25)
                YawTestEarlyBank = FMath::FindDeltaAngleDegrees(YawTestStartBank, Body->GetComponentRotation().Roll);
            if (TestTime >= 19 && TestTime < 22)
            {
                YawTestBankIntegral += FMath::FindDeltaAngleDegrees(YawTestStartBank, Body->GetComponentRotation().Roll) * DeltaSeconds;
                YawTestDuration += DeltaSeconds;
            }
            if (TestTime >= 22 && !bTestFinished)
            {
                bTestFinished = true;
                const double MeanBank = YawTestBankIntegral / FMath::Max(.001, YawTestDuration);
                const double HeadingChange = FMath::FindDeltaAngleDegrees(YawTestStartHeading, Body->GetComponentRotation().Yaw);
                const bool Pass = bHealthy && bFlying && MathFailures == 0 && SafetyResets == 0 &&
                    YawTestDirection * HeadingChange > 5 && YawTestDirection * MeanBank > 1;
                UE_LOG(LogTemp, Display, TEXT("YawBankTest %s direction=%.0f heading=%.3f meanBank=%.3f earlyBank=%.3f startBank=%.3f altitude=%.3f speed=%.3f safety=%d mathFailures=%d"),
                    Pass ? TEXT("PASS") : TEXT("FAIL"), YawTestDirection, HeadingChange, MeanBank, YawTestEarlyBank, YawTestStartBank, GetAltitude(), GetSpeed(), SafetyResets, MathFailures);
                FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 1);
            }
        }
        if (Previous < 18 && TestTime >= 18 && FParse::Param(FCommandLine::Get(), TEXT("B2FCapture")))
            FScreenshotRequest::RequestScreenshot(TEXT("AerodynamicFlight.png"), true, false);
        if (Previous < 60 && TestTime >= 60 && FParse::Param(FCommandLine::Get(), TEXT("B2FCapture")))
            FScreenshotRequest::RequestScreenshot(TEXT("MurexApproach.png"), true, false);
        if (FParse::Param(FCommandLine::Get(), TEXT("B2FVectorCapture")))
        {
            if (FParse::Param(FCommandLine::Get(), TEXT("B2FCgTest")))
            {
                if (Previous < 18 && TestTime >= 18) SetCgOffsetMm(-20);
                if (Previous < 19.4 && TestTime >= 19.4) SetCgOffsetMm(20);
            }
            if (FParse::Param(FCommandLine::Get(), TEXT("B2FTailAngleTest")))
            {
                if (Previous < 18 && TestTime >= 18) SetTuning(ETuningField::TailElevatorAngle, -8);
                if (Previous < 19.4 && TestTime >= 19.4) SetTuning(ETuningField::TailElevatorAngle, 8);
            }
            VectorView = TestTime < 18.6 ? 1 : 2;
            bVectors = true;
            if (Previous < 18 && TestTime >= 18)
                FScreenshotRequest::RequestScreenshot(TEXT("StripForces.png"), true, false);
            if (Previous < 19.4 && TestTime >= 19.4)
                FScreenshotRequest::RequestScreenshot(TEXT("StripAirflow.png"), true, false);
            if (TestTime >= 20 && !bTestFinished)
            {
                bTestFinished = true;
                UE_LOG(LogTemp, Display, TEXT("F5_CAPTURE_COMPLETE views=2 strips=32; visual inspection required"));
                FPlatformMisc::RequestExitWithStatus(false, 0);
            }
        }
        const bool bGlideTurnTest = FParse::Param(FCommandLine::Get(), TEXT("B2FGlideTurnTest"));
        const bool bPoweredTurnTest = FParse::Param(FCommandLine::Get(), TEXT("B2FPoweredTurnTest"));
        const bool bTurnTest = bGlideTurnTest || bPoweredTurnTest;
        if (bTurnTest || FParse::Param(FCommandLine::Get(), TEXT("B2FRollResponseTest")))
        {
            // Loaded tow fixture: constrain forward speed, pitch and yaw while
            // Chaos integrates heave, lateral motion and roll. Measure the actual
            // bent surfaces as well as body/tail; unloaded shoulder angles alone
            // cannot establish pressure-supported roll.
            Effort = Steer = Pitch = 0; Launch = Reset = false;
            double AuditRamp = bTurnTest ? .25 : 8.0, AuditSpeed = 8.0, AuditThrottle = bPoweredTurnTest ? .55 : 0.0;
            double AuditRoll = bTurnTest ? .12 : .25;
            FParse::Value(FCommandLine::Get(), TEXT("B2FAuditRamp="), AuditRamp);
            FParse::Value(FCommandLine::Get(), TEXT("B2FAuditSpeed="), AuditSpeed);
            FParse::Value(FCommandLine::Get(), TEXT("B2FAuditThrottle="), AuditThrottle);
            FParse::Value(FCommandLine::Get(), TEXT("B2FAuditRoll="), AuditRoll);
            double AuditPitch = 0, AuditYaw = 0, AuditInputDuration = 1000;
            FParse::Value(FCommandLine::Get(), TEXT("B2FAuditPitch="), AuditPitch);
            FParse::Value(FCommandLine::Get(), TEXT("B2FAuditYaw="), AuditYaw);
            FParse::Value(FCommandLine::Get(), TEXT("B2FAuditInputDuration="), AuditInputDuration);
            double YawStart = 0, YawDuration = AuditInputDuration;
            FParse::Value(FCommandLine::Get(), TEXT("B2FAuditYawStart="), YawStart);
            FParse::Value(FCommandLine::Get(), TEXT("B2FAuditYawDuration="), YawDuration);
            AuditRamp = FMath::Max(0.05, AuditRamp);
            double InitialBank = 0, InitialSink = 0;
            const bool AuditRelease = FParse::Value(FCommandLine::Get(), TEXT("B2FAuditInitialBank="), InitialBank);
            FParse::Value(FCommandLine::Get(), TEXT("B2FAuditInitialSink="), InitialSink);
            if (bTurnTest)
            {
                if (bGlideTurnTest) AuditThrottle = 0;
                InitialBank = 0;
                InitialSink = 0.55;
            }
            const bool AuditFree = FParse::Param(FCommandLine::Get(), TEXT("B2FAuditFree")) || ((AuditRelease || bTurnTest) && TestTime >= 3);
            const bool AuditYawFree = FParse::Param(FCommandLine::Get(), TEXT("B2FAuditYawFree"));
            Effort = FMath::Clamp(AuditThrottle, 0.0, 1.0);
            const auto InputBlend = [&](double Start, double Duration)
            {
                const double Elapsed = TestTime - (3.0 + Start);
                return Elapsed < Duration ? FMath::Clamp(Elapsed / AuditRamp, 0.0, 1.0) : 0.;
            };
            const double AuditBlend = InputBlend(0, AuditInputDuration);
            Roll = FMath::Clamp(AuditRoll, -1.0, 1.0) * AuditBlend;
            Pitch = FMath::Clamp(AuditPitch, -1.0, 1.0) * AuditBlend;
            Steer = FMath::Clamp(AuditYaw, -1.0, 1.0) * InputBlend(YawStart, YawDuration);
            FString CapturePrefix;
            if (FParse::Value(FCommandLine::Get(), TEXT("B2FAuditCapturePrefix="), CapturePrefix))
            {
                if (Previous < 3 && TestTime >= 3)
                    FScreenshotRequest::RequestScreenshot(CapturePrefix + TEXT("-start.png"), false, false);
                if (Previous < 3 + AuditRamp && TestTime >= 3 + AuditRamp)
                    FScreenshotRequest::RequestScreenshot(CapturePrefix + TEXT("-end.png"), false, false);
            }
            if (Previous < 1 && TestTime >= 1)
            {
                ResetFlight();
                Body->SetWorldLocationAndRotation(FVector(0,0,3000), FRotator::ZeroRotator, false, nullptr, ETeleportType::TeleportPhysics);
                Body->SetPhysicsLinearVelocity(FVector(AuditSpeed * 100,0,0));
                bFlying = true; bCameraGrounded = false;
                RollTestPeakRate = 0;
                RollTestTorqueSumX = 0;
                RollTestMomentSumX = 0;
                RollTestMathSteps = 0;
            }
            if (TestTime >= 1 && !AuditFree)
            {
                // Loaded tow: hold pitch/yaw near zero WITHOUT a per-frame pose
                // teleport — a teleport re-asserts the body rotation every frame
                // and fights the accumulated roll impulse (it attenuated the
                // measured slow-roll grip ~10x against free flight). Re-orient
                // only when the attitude genuinely drifts.
                FRotator Attitude = Body->GetComponentRotation();
                if (FMath::Abs(Attitude.Pitch) > 2 || (!AuditYawFree && FMath::Abs(Attitude.Yaw) > 2))
                {
                    Attitude.Pitch = 0;
                    if (!AuditYawFree) Attitude.Yaw = 0;
                    Body->SetWorldRotation(Attitude, false, nullptr, ETeleportType::TeleportPhysics);
                }
                FVector Velocity = Body->GetPhysicsLinearVelocity();
                Velocity.X = AuditSpeed * 100;
                Body->SetPhysicsLinearVelocity(Velocity);
                FVector Rates = Body->GetPhysicsAngularVelocityInRadians();
                Rates.Y = 0;
                if (!AuditYawFree) Rates.Z = 0;
                Body->SetPhysicsAngularVelocityInRadians(Rates);
            }
            if ((AuditRelease || bTurnTest) && Previous < 3 && TestTime >= 3)
            {
                // Initial-condition fixture only: settle the articulated wings,
                // then release all axes into the specified bank and descent.
                Body->SetWorldLocationAndRotation(FVector(0,0,3000), FRotator(0,0,InitialBank), false, nullptr, ETeleportType::TeleportPhysics);
                Body->SetPhysicsLinearVelocity(FVector(AuditSpeed*100,0,-InitialSink*100));
                Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
            }
            if (TestTime >= 3) RollTestPeakRate = FMath::Max(RollTestPeakRate,
                FMath::Abs(Body->GetComponentQuat().UnrotateVector(Body->GetPhysicsAngularVelocityInRadians()).X));
            B2F_WingField FieldsL[B2F_WING_STATIONS], FieldsR[B2F_WING_STATIONS];
            const bool HaveFields = MathBridge && MathBridge->ReadWingFields(FieldsL, FieldsR);
            auto SurfaceBank = [&](const B2F_WingField* Fields)
            {
                double NormalY = 0, NormalZ = 0;
                for (uint32 I = 0; I < B2F_WING_STATIONS; ++I)
                {
                    const auto& N = Fields[I].normal;
                    const FVector WorldNormal = Body->GetComponentQuat().RotateVector(FVector(N[0], N[1], N[2]));
                    NormalY += WorldNormal.Y;
                    NormalZ += WorldNormal.Z;
                }
                return FMath::RadiansToDegrees(FMath::Atan2(-NormalY, NormalZ));
            };
            if (Previous < 3 && TestTime >= 3 && HaveFields)
                RollTestBaseline = FVector(Body->GetComponentRotation().Roll, SurfaceBank(FieldsL), SurfaceBank(FieldsR));
            if (HaveFields && FParse::Param(FCommandLine::Get(), TEXT("B2FWingAirTrace")))
            {
                FVector AuditTailMomentWorld = FVector::ZeroVector;
                B2F_TailField TailFields[B2F_TAIL_PATCHES];
                const int32 TailCount = MathBridge->ReadTailFields(TailFields);
                if (TailCount > 0)
                {
                    FVector TailForce = FVector::ZeroVector, TailMoment = FVector::ZeroVector;
                    FVector LiftMoment = FVector::ZeroVector, PressureMoment = FVector::ZeroVector;
                    FVector DragMoment = FVector::ZeroVector;
                    double TailAlpha = 0;
                    const FQuat PhysicalRotation = Body->GetBodyInstance()->GetUnrealWorldTransform(false, true).GetRotation();
                    for (int32 I = 0; I < TailCount; ++I)
                    {
                        const auto& Field = TailFields[I];
                        auto V3 = [](const double* V) { return FVector(V[0], V[1], V[2]); };
                        const FVector R = V3(Field.position_m) - FVector(-CgOffsetMm * .001, 0, 0);
                        const FVector L = V3(Field.lift_n), P = V3(Field.pressure_n), D = V3(Field.drag_n);
                        TailForce += L + P + D;
                        LiftMoment += FVector::CrossProduct(R, L);
                        PressureMoment += FVector::CrossProduct(R, P);
                        DragMoment += FVector::CrossProduct(R, D);
                        TailAlpha += FMath::RadiansToDegrees(FMath::Atan2(-Field.normal[0], Field.normal[2]) +
                            FMath::Atan2(-Field.air_velocity_m_s[2], Field.air_velocity_m_s[0])) / TailCount;
                    }
                    TailMoment = PhysicalRotation.RotateVector(LiftMoment + PressureMoment + DragMoment);
                    AuditTailMomentWorld = TailMoment;
                    const FRotator Pose = PhysicalRotation.Rotator();
                    const FVector Rates = Body->GetPhysicsAngularVelocityInRadians();
                    UE_LOG(LogTemp, Display, TEXT("TailAirTrace t=%.6f attitude=(%.9f,%.9f,%.9f) rates=(%.9f,%.9f,%.9f) forceBody=(%.9f,%.9f,%.9f) momentWorld=(%.9f,%.9f,%.9f) yawParts=(%.9f,%.9f,%.9f) alpha=%.9f failures=%d"),
                        TestTime, Pose.Roll, Pose.Pitch, Pose.Yaw, Rates.X, Rates.Y, Rates.Z,
                        TailForce.X, TailForce.Y, TailForce.Z, TailMoment.X, TailMoment.Y, TailMoment.Z,
                        PhysicalRotation.RotateVector(LiftMoment).Z, PhysicalRotation.RotateVector(PressureMoment).Z,
                        PhysicalRotation.RotateVector(DragMoment).Z, TailAlpha, MathFailures);
                }
                double Balance[8]{};
                if (MathBridge->ReadRollBalance(Balance))
                    UE_LOG(LogTemp, Display, TEXT("WingAirBalance t=%.6f external=%.9f gravity=%.9f bias=%.9f body=%.9f hinges=%.9f other=%.9f driveL=%.9f driveR=%.9f"),
                        TestTime, Balance[0], Balance[1], Balance[2], Balance[3], Balance[4], Balance[5], Balance[6], Balance[7]);
                FVector Lift[2]{}, Pressure[2]{}, Tips[2]{};
                double Hinge[2]{};
                B2F_WingLoads Loads[2][B2F_WING_STATIONS];
                const bool HaveLoads = MathBridge->ReadWingLoads(Loads[0], Loads[1]);
                for (int Side = 0; Side < 2; ++Side)
                {
                    const auto* Fields = Side == 0 ? FieldsL : FieldsR;
                    for (uint32 I = 0; I < B2F_WING_STATIONS; ++I)
                    {
                        Lift[Side] += FVector(Fields[I].lift_n[0], Fields[I].lift_n[1], Fields[I].lift_n[2]);
                        Pressure[Side] += FVector(Fields[I].pressure_n[0], Fields[I].pressure_n[1], Fields[I].pressure_n[2]);
                        // Kestrel's parallel shoulder axis, including section couples.
                        if (HaveLoads) Hinge[Side] += (Side == 0 ? -1 : 1) *
                            (Loads[Side][I].moment_nm[0] + .04 * Loads[Side][I].force_n[1]);
                    }
                    const auto& P = Fields[B2F_WING_STATIONS-1].position_m;
                    Tips[Side] = Body->GetComponentTransform().TransformPosition(FVector(P[0], P[1], P[2]) * 100) / 100;
                }
                UE_LOG(LogTemp, Display, TEXT("WingAirTrace t=%.3f free=%d speed=%.6f bodyRoll=%.6f p=%.9f flap=(%.6f,%.6f) bank=(%.6f,%.6f) lift=(%s;%s) pressure=(%s;%s) hinge=(%.9f,%.9f) hostMomentWorld=(%.9f,%.9f,%.9f) inertia=%.9f tips=(%s;%s) failures=%d"),
                    TestTime, AuditFree, GetSpeed(), Body->GetComponentRotation().Roll,
                    Body->GetComponentQuat().UnrotateVector(Body->GetPhysicsAngularVelocityInRadians()).X,
                    LeftFlap, RightFlap, SurfaceBank(FieldsL), SurfaceBank(FieldsR),
                    *Lift[0].ToString(), *Lift[1].ToString(), *Pressure[0].ToString(), *Pressure[1].ToString(),
                    Hinge[0], Hinge[1], AeroMoment.X, AeroMoment.Y, AeroMoment.Z, Body->GetInertiaTensor().X / 10000.,
                    *Tips[0].ToString(), *Tips[1].ToString(), MathFailures);
                FVector NormalBody = FVector::ZeroVector, WingMomentBody = FVector::ZeroVector;
                double MeanU[2]{};
                for (int Side=0; Side<2; ++Side)
                    for (uint32 I=0; I<B2F_WING_STATIONS; ++I)
                    {
                        const auto& F = Side == 0 ? FieldsL[I] : FieldsR[I];
                        NormalBody += FVector(F.normal[0],F.normal[1],F.normal[2]);
                        MeanU[Side] += F.air_velocity_m_s[0]/B2F_WING_STATIONS;
                        if (HaveLoads) WingMomentBody += FVector(Loads[Side][I].moment_nm[0],Loads[Side][I].moment_nm[1],Loads[Side][I].moment_nm[2]) -
                            FVector::CrossProduct(FVector(-CgOffsetMm*.001,0,0),FVector(Loads[Side][I].force_n[0],Loads[Side][I].force_n[1],Loads[Side][I].force_n[2]));
                    }
                NormalBody.X = 0;
                NormalBody.Normalize();
                const FVector NormalWorld = Body->GetComponentQuat().RotateVector(NormalBody);
                UE_LOG(LogTemp, Display, TEXT("TurnAirTrace t=%.6f normalWorld=(%.9f,%.9f,%.9f) tailYawPlane=%.9f wingYawPlane=%.9f wingRoll=%.9f meanU=(%.9f,%.9f) liftPlane=(%.9f,%.9f)"),
                    TestTime,NormalWorld.X,NormalWorld.Y,NormalWorld.Z,FVector::DotProduct(AuditTailMomentWorld,NormalWorld),
                    FVector::DotProduct(WingMomentBody,NormalBody),WingMomentBody.X,MeanU[0],MeanU[1],
                    FVector::DotProduct(Lift[0],NormalBody),FVector::DotProduct(Lift[1],NormalBody));
            }
            const double TurnTestEnd = bPoweredTurnTest ? 8. : 10.;
            if (bTurnTest && TestTime >= 3)
            {
                const double Yaw = Body->GetComponentRotation().Yaw;
                TurnTestHeading += FMath::FindDeltaAngleDegrees(TurnTestPreviousYaw, Yaw);
                TurnTestPreviousYaw = Yaw;
                if (Previous < 6 && TestTime >= 6)
                    TurnTestEarlyTravelM = Body->GetComponentLocation().Y / 100.;
            }
            if (bTurnTest && TestTime >= 5 && TestTime < TurnTestEnd)
            {
                YawTestBankIntegral += Body->GetComponentRotation().Roll * DeltaSeconds;
                YawTestDuration += DeltaSeconds;
            }
            if (bTurnTest && TestTime >= TurnTestEnd && !bTestFinished)
            {
                bTestFinished = true;
                const double Direction = FMath::Sign(FMath::IsNearlyZero(AuditRoll) ? AuditYaw : AuditRoll);
                const double MeanBank = YawTestBankIntegral / FMath::Max(.001, YawTestDuration);
                const double Heading = TurnTestHeading;
                const bool Pass = bHealthy && MathFailures == 0 && SafetyResets == 0 &&
                    GetAltitude() > 3 && Direction * MeanBank > 2 &&
                    Direction * Heading > 15 && Direction * TurnTestEarlyTravelM > 1;
                UE_LOG(LogTemp, Display, TEXT("%sTurnTest %s roll=%.3f yaw=%.3f meanBank=%.2f heading=%.2f travelAt3sM=%.2f altitude=%.2f failures=%d"),
                    bPoweredTurnTest ? TEXT("Powered") : TEXT("Glide"), Pass ? TEXT("PASS") : TEXT("FAIL"), AuditRoll, AuditYaw, MeanBank, Heading, TurnTestEarlyTravelM, GetAltitude(), MathFailures);
                FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 1);
            }
            if (TestTime >= 13.0 && !bTestFinished)
            {
                bTestFinished = true;
                const double BodyRoll = FMath::FindDeltaAngleDegrees(RollTestBaseline.X, Body->GetComponentRotation().Roll);
                const double LeftWorld = HaveFields ? FMath::FindDeltaAngleDegrees(RollTestBaseline.Y, SurfaceBank(FieldsL)) : 999;
                const double RightWorld = HaveFields ? FMath::FindDeltaAngleDegrees(RollTestBaseline.Z, SurfaceBank(FieldsR)) : 999;
                const double TailRoll = MembraneTailPivot->GetComponentRotation().Roll;
                bool TailAligned = FMath::Abs(FMath::FindDeltaAngleDegrees(Body->GetComponentRotation().Roll, TailRoll)) < 1;
                if (BirdModel == 2 || BirdModel == 7)
                {
                    FVector FanNormal;
                    const auto* Fan = BirdModel == 2 ? MembraneTailPivot.Get() : ArticulatedKestrelTailPivot.Get();
                    TailAligned = Fan && MathBridge && MathBridge->ReadFanNormal(FanNormal) &&
                        FVector::DotProduct(Fan->GetRelativeRotation().RotateVector(FVector::UpVector), FanNormal) >
                            FMath::Cos(FMath::DegreesToRadians(1.));
                }
                // UE Euler roll has the opposite sign to the span-normal bank
                // used above. Test relative joint response, not a world horizon.
                // Subtract on the circle before averaging: either wing can
                // cross +/-180 degrees without the hinge moving by 360.
                const double RelativeRoll = .5 *
                    (FMath::UnwindDegrees(-BodyRoll - LeftWorld) +
                     FMath::UnwindDegrees(-BodyRoll - RightWorld));
                // -B2FLegacyLevelSupport relaxes the grip/level gates for
                // comparing against an old math DLL; the default test enforces
                // them.
                const bool LegacyLevelSupport = FParse::Param(FCommandLine::Get(), TEXT("B2FLegacyLevelSupport"));
                // The wings must not sweep apart in the world while the body
                // counter-rotates. The baseline at t=3 catches the elastic
                // bend/twist mid-settling (the 8 m/s tow loads the wings over
                // seconds), so both wings share a common-mode world-bank drift;
                // the GLUE check is therefore the DIFFERENTIAL world motion.
                const bool LevelGate = LegacyLevelSupport ||
                    (FMath::Abs(LeftWorld - RightWorld) < 3 && RollTestPeakRate < 1);
                // Grip contract: the held differential must counter-rotate the
                // BODY by a substantial share of the commanded differential even
                // though the 8 s ramp is SLOW. The commanded differential is the
                // same mixer path the pawn uses: Expo(Roll) * AileronScale% *
                // steerMaxDeg(60) per wing — pure control authority, no aero gain.
                const double Stick = born2flap::DesktopInput::Expo(Roll, ControlExpo);
                const double CommandedDifferential = 2 * Stick * Tuning.aileron_scale * .01 * 60;
                const bool GripGate = LegacyLevelSupport ||
                    (FMath::Abs(BodyRoll) >= 0.3 * CommandedDifferential);
                const bool Pass = bHealthy && HaveFields && MathFailures == 0 && RelativeRoll < -3 &&
                    LevelGate && GripGate &&
                    TailAligned;
                UE_LOG(LogTemp, Display, TEXT("RollResponseTest %s body=%.3f leftSurfaceWorld=%.3f rightSurfaceWorld=%.3f relative=%.3f tail=%.3f peakRate=%.3f mass=%.4f commandedDiff=%.2f legacyLevelGate=%d torqueSumX=%.5f momentSumX=%.5f mathSteps=%d"),
                    Pass ? TEXT("PASS") : TEXT("FAIL"), BodyRoll, LeftWorld, RightWorld, RelativeRoll, TailRoll, RollTestPeakRate, Body->GetMass(), CommandedDifferential, LegacyLevelSupport, RollTestTorqueSumX, RollTestMomentSumX, RollTestMathSteps);
                FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 1);
            }
            if (Previous < 11.5 && TestTime >= 11.5 && FParse::Param(FCommandLine::Get(), TEXT("B2FCapture")))
                FScreenshotRequest::RequestScreenshot(TEXT("RollResponse.png"), true, false);
        }
    }
    if (Reset)
        ResetFlight();
    if (Launch)
    {
        if (bFlying)
            TryHandcatch();   // RC/mobile instant-launch key: handcatch in flight
        else
            RequestHandLaunch();
    }
    const FVector P = Body->GetComponentLocation(), V = Body->GetPhysicsLinearVelocity() / 100.0;
    const FVector Omega = Body->GetPhysicsAngularVelocityInRadians();
    const auto *Mode = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    if (bWaterborne)
    {
        // Waterlogged: floats at the surface for a beat, then the buoyancy
        // equilibrium sinks ~9 cm/s — a slow, visible descent. Heavy drag kills
        // leftover airspeed and levels the body. NO auto-reset: R recovers.
        WaterborneTime += Dt;
        float WaterZ = (float)P.Z;
        if (const AShiomoriWaterDirector* Water = AShiomoriWaterDirector::Get(GetWorld()))
            WaterZ = Water->GetWaterHeightAt((float)P.X, (float)P.Y);
        const float Subm = WaterZ - (float)P.Z;
        WaterSinkDepth = -12.f + FMath::Min(WaterborneTime * 9.f, 190.f);
        Body->AddForce(FVector(0.f, 0.f, (Subm - WaterSinkDepth) * 26.f * Body->GetMass()));
        Body->AddForce(-Body->GetPhysicsLinearVelocity() * 1.6f * Body->GetMass());
        Body->AddTorqueInRadians(-Body->GetPhysicsAngularVelocityInRadians() * 9000.0);
        if (Subm > 5.f)
        {
            WaterSplashAccum += Dt;
            if (WaterSplashAccum > 0.45f)
            {
                WaterSplashAccum = 0.f;
                EmitWaterSplash(FVector((float)P.X, (float)P.Y, WaterZ + 2.f), 0.35f);
            }
        }
    }
    // Ground-rest hold. The fuselage collision body is a thin blade resting on a
    // complex-as-simple triangle-collision mesh. That mesh SAMPLES the shore's
    // smooth analytic sand at a coarse grid, so it sits up to ~12 cm BELOW the
    // rendered surface wherever the fine Perlin relief bulges between vertices;
    // on those bulges the blade settles deep under the visible sand (the "bird
    // sinks into the sand / gets stuck" bug) and wedges into the triangle seams.
    // Hold the body centre at the analytic surface + the visual belly offset
    // (12 cm, matching GetAltitude's -0.12 m) whenever grounded, so the bird sits
    // ON the rendered sand, looks right and can't get stuck. Skipped in flight
    // (bFlying), over water, and anywhere the analytic surface is absent.
    if (!bWaterborne && !bFlying && Mode && !Mode->IsWater(P.X, P.Y))
    {
        constexpr double RestOffsetCm = 12.0;
        const double Sand = Mode->GroundHeight(P.X, P.Y);
        const double Rest = Sand + RestOffsetCm;
        const double Sink = Rest - P.Z;   // > 0 => body centre below rest height
        if (Sink > 0.5)
        {
            FVector Lift = P;
            Lift.Z = float(Rest);
            Body->SetWorldLocation(Lift, false, nullptr, ETeleportType::TeleportPhysics);
            FVector LV = Body->GetPhysicsLinearVelocity();
            if (LV.Z < 0.0) LV.Z = 0.0;
            Body->SetPhysicsLinearVelocity(LV);
            if (Sink > 6.0)
                UE_LOG(LogTemp, Warning, TEXT("SandRestHold: lifted %.1f cm at %s"), float(Sink), *P.ToString());
        }
    }
    if(Mode && Mode->IsCoastLevel() && P.Y>-3000 && P.X>90000)
    {
        if(P.X>96000)
        {
            UE_LOG(LogTemp,Display,TEXT("EasternNoFlyBoundary: returning to launch"));
            ResetFlight();return;
        }
    }
    // Flight-safety reset. FlightSafety == 0 disables the WHOLE reset — no
    // velocity/angular caps, no NaN/Inf glitch guard and no hard world bounds —
    // the bird is left exactly where the physics puts it. This is the intended
    // escape hatch while tuning mass/inertia: a tumbling bird would otherwise
    // re-trip this guard every ~1s, and each ResetFlight()→Load() re-initialises
    // the whole firmware backend (the "backend ready ×100" FPS killer). At 1 and
    // 2 the caps are active and the NaN/Inf + world-bound guards stay as genuine
    // glitch protection (1 = very low / acro-friendly, 2 = normal).
    const int32 Safety = FMath::Clamp(FMath::RoundToInt(FlightSafety), 0, 2);
    if (Safety > 0)
    {
        double SafetySpeed = 120.0, SafetyOmega = 40.0;  // normal
        if (Safety == 1) { SafetySpeed = 180.0; SafetyOmega = 55.0; }  // very low (more acro)
        const bool bSpeedReset = (V.Size() > SafetySpeed || Omega.Size() > SafetyOmega);
        const bool bVoid = Mode && Mode->IsVoidLevel();
        const double FloorZ = bVoid ? -4500.0 : (Mode ? Mode->GroundHeight(P.X, P.Y) : 0.0) - 300.0;
        const double CeilZ = bVoid ? 15000.0 : 300000.0;
        const double BoundR = bVoid ? 40000.0 : 480000.0;
        if (!Finite(P) || !Finite(V) || !Finite(Omega) || bSpeedReset ||
            (P.Z < FloorZ && !bTerrainWait && !bWaterborne) || P.Z > CeilZ || P.Size2D() > BoundR)
        {
            UE_LOG(LogTemp, Warning, TEXT("FlightSafetyReset pos=%s vel=%s omega=%s"), *P.ToString(), *V.ToString(),
                   *Omega.ToString());
            ResetFlight(true);
            return;
        }
    }
    if (Mode && Mode->IsWater(P.X, P.Y) &&
        P.Z < Mode->WaterHeight() + 10 && !bWaterborne)
    {
        // Splashdown: no instant reset. The bird settles on the surface,
        // control locks and it slowly sinks until the player presses R.
        EnterWaterborne();
    }
    if (GetAltitude() < .3f && GetSpeed() < 1.f)
    {
        if (bFlying)   // was airborne → touchdown sand puff
            EmitSandBurst(P, 1.0f);
        bFlying = false;
    }
    else if (GetAltitude() > .5f && GetSpeed() > 1.f)
        bFlying = true;
    UpdateLandingCamera(Dt);
    const double FieldRadius = Mode && Mode->IsDesertLevel() ? 185000. : Mode && Mode->IsVoidLevel() ? 20000. : (Mode && Mode->IsNatureLevel() ? 190000. : 30000.);
    if (bFlying && !bReturning && P.Size2D() > FieldRadius)
    {
        bReturning = true;
        ++BoundaryReturns;
        UE_LOG(LogTemp, Display, TEXT("FlightFieldEdge count=%d"), BoundaryReturns);
    }
    if (P.Size2D() < FieldRadius * .6 || !bFlying)
        bReturning = false;
    // Throttle commands the motor on the ground too, like an armed RC model.
    // Flying state is telemetry, never a hidden override of transmitter input.
    Desktop.Step(DeltaSeconds, Effort, WDown, Roll, Pitch, Steer, MouseX, MouseY, Wheel, MuteMouseYaw, MuteMouseRoll, ResetMouse, MouseGains.X, MouseGains.Y, MouseGains.Z, ControlExpo);
    Throttle = Desktop.throttle;
    RollInput = Desktop.roll;
    PitchInput = Desktop.pitch;
    YawInput = Desktop.yaw;
    // Only the RC owns the sticks while a transmitter is actually connected.
    // When RC mode is enabled but the radio is off/disconnected, the gate emits
    // all-zero channels and this override would silently pin throttle to 0 —
    // which is why the keyboard throttle looked dead after RC selection was
    // persisted. Falling back to the keyboard in that state fixes it.
    const bool bRcOwnsSticks = RcController && RcController->IsEnabled() && RcController->IsConnected();
    if (bRcOwnsSticks)
    {
        const auto &Channels = RcController->GetChannels();
        Throttle = Channels[0];
        RollInput = Channels[1];
        PitchInput = Channels[2];
        YawInput = Channels[3];
        Desktop.speedModifier = FMath::Clamp(double(Channels[4]) * 0.5 + 0.5, 0.0, 1.0);
        Desktop.phaseModifier = FMath::Clamp(double(Channels[5]) * 0.5 + 0.5, 0.0, 1.0);
        Desktop.keyboard = {};
        Desktop.mouseRoll = Desktop.mousePitch = Desktop.mouseYaw = 0;
        Desktop.rawMouseX = Desktop.rawMouseY = 0;
    }
    // Walking (MMB/ALT) latches the bird to its last channel inputs so it keeps
    // its throttle + stick attitude while the player walks the ground observer,
    // instead of snapping to neutral. An RC transmitter bypasses the latch —
    // live sticks always win while the radio is connected.
    if (bWalkModeActive && !bRcOwnsSticks)
    {
        Throttle = LastThrottle;
        RollInput = LastRoll;
        PitchInput = LastPitch;
        YawInput = LastYaw;
    }
    else
    {
        LastThrottle = Throttle;
        LastRoll = RollInput;
        LastPitch = PitchInput;
        LastYaw = YawInput;
    }
    // Mirror the final flight controls into the 6-channel RC abstraction so the
    // F3 panel's GAS/ROLL/PITCH/YAW meters show the touch/desktop inputs even
    // without a physical transmitter (virtual channels are only read while the
    // radio is disconnected; a live transmitter always wins).
    if (RcController)
        RcController->SetVirtualChannels(Throttle, RollInput, PitchInput, YawInput, Desktop.speedModifier, Desktop.phaseModifier);
    if(FParse::Param(FCommandLine::Get(),TEXT("B2FAudioTest"))) Throttle=WorldTime<3 ? 0.f : .72f;
    if (StepMath(Dt))
    {
        // Diagnostic only: an isolated, known SI torque tests Chaos itself,
        // independently of aerodynamic and articulated-body equations.
        if (bFlightTest && FParse::Param(FCommandLine::Get(), TEXT("B2FInertiaAudit")))
        {
            static double PulseSeconds = 0;
            Body->SetEnableGravity(false);
            AeroForce = AeroMoment = FVector::ZeroVector;
            if (TestTime >= 1 && TestTime < 2)
            {
                AeroMoment.X = 0.0001;
                PulseSeconds += Dt;
            }
            else if (TestTime >= 2 && !bTestFinished)
            {
                bTestFinished = true;
                const double I = Body->GetInertiaTensor().X / 10000.;
                const double Expected = 0.0001 * PulseSeconds / I;
                const double Observed = Body->GetPhysicsAngularVelocityInRadians().X;
                const bool Pass = FMath::Abs(Observed - Expected) < .03 * Expected;
                UE_LOG(LogTemp, Display, TEXT("InertiaAudit %s inertia=%.12f pulseSeconds=%.9f expectedRate=%.9f observedRate=%.9f ratio=%.9f"),
                    Pass ? TEXT("PASS") : TEXT("FAIL"), I, PulseSeconds, Expected, Observed, Observed / Expected);
                FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 1);
            }
        }
        // There is deliberately no target speed/altitude, lift offset, or
        // compensation of these forces. Gravity is applied by Chaos.
        const bool bLegacyLoadAverage = bFlightTest &&
            (FParse::Param(FCommandLine::Get(), TEXT("B2FAuditAverageLoads")) ||
             FParse::Param(FCommandLine::Get(), TEXT("B2FInertiaAudit")));
        if (bFlightTest && FParse::Param(FCommandLine::Get(), TEXT("B2FChronologyAudit")))
        {
            // Independent of Haskell: equal accelerate/brake torque pulses have
            // zero net impulse but a finite, analytically known displacement.
            static double ExpectedAngle = 0;
            const double FrameDt = SubstepLoads.Num() ? SubstepLoads[0].Duration * SubstepLoads.Num() : Dt;
            const double I = Body->GetInertiaTensor().X / 10000.;
            Body->SetEnableGravity(false);
            Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
            AeroForce = AeroMoment = FVector::ZeroVector;
            SubstepLoads.Reset();
            if (TestTime >= 1 && TestTime < 2)
            {
                constexpr double Torque = .001;
                SubstepLoads.Add({FVector::ZeroVector, FVector(Torque,0,0), FrameDt/2});
                SubstepLoads.Add({FVector::ZeroVector, FVector(-Torque,0,0), FrameDt/2});
                ExpectedAngle += Torque / I * FrameDt * FrameDt / 4;
            }
            else if (TestTime >= 2 && !bTestFinished)
            {
                bTestFinished = true;
                const double PhysicsRoll = Body->GetBodyInstance()->GetUnrealWorldTransform(false, true).Rotator().Roll;
                const double Observed = -FMath::DegreesToRadians(PhysicsRoll);
                const double Rate = Body->GetPhysicsAngularVelocityInRadians().X;
                const bool Pass = FMath::Abs(Observed - ExpectedAngle) < 1.e-6 && FMath::Abs(Rate) < 1.e-6;
                UE_LOG(LogTemp, Display, TEXT("ChronologyAudit %s average=%d expectedAngleRad=%.12f actualAngleRad=%.12f renderedAngleRad=%.12f finalMomentum=%.12f finalEnergy=%.12f"),
                    Pass ? TEXT("PASS") : TEXT("FAIL"), bLegacyLoadAverage, ExpectedAngle, Observed,
                    -FMath::DegreesToRadians(Body->GetComponentRotation().Roll), I*Rate, .5*I*Rate*Rate);
                FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 1);
            }
            else SubstepLoads.Add({FVector::ZeroVector, FVector::ZeroVector, FrameDt});
        }
        if (bLegacyLoadAverage)
        {
            Body->AddForce(AeroForce * 100.0);
            Body->AddTorqueInRadians(AeroMoment * 10000.0);
        }
        else
        {
            if (!PhysicsLoads) PhysicsLoads = MakeUnique<FBorn2FlapPhysicsLoads>(GetWorld()->GetPhysicsScene());
            // Match AddForce's wake semantics before Chaos builds its active
            // particle view. Waking inside PreIntegrate can miss the first pulse.
            if (SubstepLoads.ContainsByPredicate([](const FBorn2FlapPhysicsLoad& Load) {
                    return !Load.Force.IsNearlyZero(1.e-12) || !Load.Moment.IsNearlyZero(1.e-12); }))
                Body->WakeRigidBody();
            if (!PhysicsLoads->Submit(Body->GetBodyInstance()->GetPhysicsActor(), SubstepLoads))
            {
                ++MathFailures;
                bHealthy = bFlying = false;
                UE_LOG(LogTemp, Error, TEXT("FlightMathRejected: could not submit chronological Chaos loads"));
            }
        }
        // Aether buoyancy: a gentle spring toward the ring plane holds the turtle
        // in the volume (neutrally buoyant, not anchored). No preferred "up" is
        // imposed — the pilot still swims and rolls freely in 3D.
        if (Mode && Mode->IsVoidLevel())
        {
            const float DepthM = float(P.Z - 600.0) / 100.f;   // 600 cm = sacred-tree mid-ring
            Body->AddForce(FVector(0.f, 0.f, -DepthM * 0.4f * Body->GetMass()));
        }
    }
    TickAerobatics(Dt);
    // Ground repositioning: a deliberate downstroke shoves the grounded bird
    // forward along its heading so the wings can creep it into place for the
    // next throw (complementing the wing-tip lever in SweepWingColliders).
    if (!bFlying && Throttle > 0.05f)
    {
        const float FlapDelta = LeftFlap - PrevLeftFlap;   // deg this frame, + = rising
        const float DownRate = Dt > 0.f ? FMath::Max(0.f, -FlapDelta) / Dt : 0.f;
        if (DownRate > 8.f)
        {
            const FVector Heading = FRotator(0.f, float(Body->GetComponentRotation().Yaw), 0.f).Vector();
            const float Push = FMath::Clamp(DownRate * 0.06f, 0.f, 45.f);
            Body->AddImpulse(Heading * (Body->GetMass() * Push));
        }
    }
    VisualRoot->SetRelativeRotation(FRotator::ZeroRotator);
    // Two independent mount trims:
    //   * flap_centre_deg  → FLAP-STROKE-CENTRE (dihedral) trim. It shifts the
    //     servo stroke centre and is ALREADY visible in LeftFlap/RightFlap (the
    //     Roll slot below). No extra pitch here.
    //   * vertical_mount_angle_deg → REAL wing incidence (nose-up +). Applied as
    //     a shoulder PITCH (rotation about the span axis) so the wing visibly
    //     tilts leading-edge-up when positive. This is the knob the solver feeds
    //     into the strip's geometric twist, so visual and physics now share one
    //     axis and sign.
    const float MountPitch = float(Tuning.vertical_mount_angle_deg);
    // The rendered stroke follows the physics flap angle exactly in every state
    // (grounded, held, flying) — no visual clamp, so what F5 shows is what you see.
    const float FlapL = LeftFlap, FlapR = RightFlap;
    if (RavenLeftShoulder) RavenLeftShoulder->SetRelativeRotation(FRotator(MountPitch, 0, FlapL));
    if (RavenRightShoulder) RavenRightShoulder->SetRelativeRotation(FRotator(MountPitch, 0, -FlapR));
    LeftShoulder->SetRelativeRotation(FRotator(MountPitch, 0, FlapL));
    RightShoulder->SetRelativeRotation(FRotator(MountPitch, 0, -FlapR));
    // The membrane solver pitches each section about its local LE/span axis.
    // A parent Euler pitch would also rotate the swept LE and apply mount
    // incidence in the wrong order relative to flap/bending.
    if(MembraneLeftShoulder) MembraneLeftShoulder->SetRelativeRotation(FRotator(0,0,FlapL));
    if(MembraneRightShoulder) MembraneRightShoulder->SetRelativeRotation(FRotator(0,0,-FlapR));
    // Articulated kestrel: same membrane-wing flap convention (mount incidence
    // is baked into ApplyShape, not the shoulder).
    if(ArticulatedKestrelLeftShoulder) ArticulatedKestrelLeftShoulder->SetRelativeRotation(FRotator(0,0,FlapL));
    if(ArticulatedKestrelRightShoulder) ArticulatedKestrelRightShoulder->SetRelativeRotation(FRotator(0,0,-FlapR));
    if(PterosaurLeftShoulder) PterosaurLeftShoulder->SetRelativeRotation(LeftShoulder->GetRelativeRotation());
    if(PterosaurRightShoulder) PterosaurRightShoulder->SetRelativeRotation(RightShoulder->GetRelativeRotation());
    if(TurtleLeftShoulder) TurtleLeftShoulder->SetRelativeRotation(LeftShoulder->GetRelativeRotation());
    if(TurtleRightShoulder) TurtleRightShoulder->SetRelativeRotation(RightShoulder->GetRelativeRotation());
    // The manta is a membrane wing: flap-only shoulder rotation (no vertical
    // mount pitch), but the flap hinge IS yawed by the horizontal servo mount
    // (aetherMantaMountAngleDeg = 13°, back-sweep positive) so the neutral fin
    // span sweeps aft instead of lying straight outboard.
    if(MantaLeftShoulder) MantaLeftShoulder->SetRelativeRotation(FRotator(0, -MantaMountSweepDeg, FlapL));
    if(MantaRightShoulder) MantaRightShoulder->SetRelativeRotation(FRotator(0, +MantaMountSweepDeg, -FlapR));
    // Dune four-wing: front pair flaps with the front stroke, the back pair
    // follows the phase-shifted back stroke (BackLeftFlap / BackRightFlap from
    // the quad-wing firmware). The flap is about the TILTED servo hinge axis
    // (see DuneShoulderRotation), matching the solver's F5 section frames.
    if(DuneFrontLeftShoulder)  DuneFrontLeftShoulder->SetRelativeRotation(DuneShoulderRotation(DuneFrontMountAngleDeg, DuneFrontArmAngleDeg, DuneFrontServoPitchDeg, DuneFrontWingPitchDeg, FlapL, -1.0f));
    if(DuneFrontRightShoulder) DuneFrontRightShoulder->SetRelativeRotation(DuneShoulderRotation(DuneFrontMountAngleDeg, DuneFrontArmAngleDeg, DuneFrontServoPitchDeg, DuneFrontWingPitchDeg, -FlapR, 1.0f));
    if(DuneBackLeftShoulder)   DuneBackLeftShoulder->SetRelativeRotation(DuneShoulderRotation(DuneBackMountAngleDeg, DuneBackArmAngleDeg, DuneBackServoPitchDeg, DuneBackWingPitchDeg, BackLeftFlap, -1.0f));
    if(DuneBackRightShoulder)  DuneBackRightShoulder->SetRelativeRotation(DuneShoulderRotation(DuneBackMountAngleDeg, DuneBackArmAngleDeg, DuneBackServoPitchDeg, DuneBackWingPitchDeg, -BackRightFlap, 1.0f));
    if(ArthurLeftShoulder) ArthurLeftShoulder->SetRelativeRotation(FRotator(0,0,FlapL));
    if(ArthurRightShoulder) ArthurRightShoulder->SetRelativeRotation(FRotator(0,0,-FlapR));
    if(RavenstoneLeftShoulder) RavenstoneLeftShoulder->SetRelativeRotation(FRotator(0,0,FlapL));
    if(RavenstoneRightShoulder) RavenstoneRightShoulder->SetRelativeRotation(FRotator(0,0,-FlapR));
    UpdateArthur(DeltaSeconds);
    // Gearbox kestrel: wings flap on a fixed crank, elevons hold their V-angle.
    UpdateGearboxKestrel(DeltaSeconds);
    // Read the physics tail incidence. The tail is FIXED to the fuselage and
    // rotates with it: mounting trim + the elevator stick's tail-servo command.
    double TailPitch = 0;
    if (MathBridge) MathBridge->ReadTailIncidence(TailPitch);
    if (RavenTailPivot) RavenTailPivot->SetRelativeRotation(FRotator(TailPitch, 0, 0));
    if (PterosaurTailPivot) PterosaurTailPivot->SetRelativeRotation(FRotator(TailPitch, 0, 0));
    if (RavenstoneTailPivot) RavenstoneTailPivot->SetRelativeRotation(FRotator(TailPitch, 0, 0));
    if (BirdModel == 2 || BirdModel == 7)
    {
        USceneComponent* Fan = BirdModel == 2 ? MembraneTailPivot.Get() : ArticulatedKestrelTailPivot.Get();
        FVector FanNormal;
        if (Fan && MathBridge && MathBridge->ReadFanNormal(FanNormal))
        {
            const double RollRad = FMath::Atan2(-FanNormal.Y, FanNormal.Z);
            Fan->SetRelativeRotation(FQuat(FVector::ForwardVector, RollRad) * FRotator(TailPitch, 0, 0).Quaternion());
        }
    }
    if (TurtleTailPivot) TurtleTailPivot->SetRelativeRotation(FRotator(TailPitch, 0, 0));
    if (MantaTailPivot) MantaTailPivot->SetRelativeRotation(FRotator(TailPitch, 0, 0));
    // The manta tail is a physically flexible cantilever: the pivot carries the
    // elevator pitch, and the membrane bends along the first mode by q·φ(s).
    double TailBendQ = 0, TailBendV = 0;
    const bool bHasTailBend = MathBridge && MathBridge->ReadTailBend(TailBendQ, TailBendV);
    static int32 MantaBendLogSkip = 0;
    if ((++MantaBendLogSkip & 63) == 0)
        UE_LOG(LogTemp, Display, TEXT("MantaTailBend read=%d q=%.4f m v=%.4f m/s mesh=%d verts=%d"),
            bHasTailBend ? 1 : 0, TailBendQ, TailBendV,
            MantaTailMesh ? 1 : 0, MantaTailMeshData.Positions.Num());
    UpdateMantaTailBend(TailBendQ);
    if (bFlightTest && FParse::Param(FCommandLine::Get(), TEXT("B2FTailAngleTest")) && TestTime >= 18)
    {
        const int32 SampleBit = TestTime < 19.4 ? 1 : 2;
        if (!(TailAngleTestSamples & SampleBit))
        {
            const double Expected = SampleBit == 1 ? -8 : 8;
            const double Visible = MembraneTailPivot ? MembraneTailPivot->GetRelativeRotation().Pitch : 999;
            const bool Pass = FMath::Abs(TailPitch - Expected) < 1.e-5 && FMath::Abs(Visible - Expected) < 1.e-5;
            UE_LOG(LogTemp, Display, TEXT("TailAngleTest %s setting=%.1f solver=%.3f visible=%.3f"),
                Pass ? TEXT("PASS") : TEXT("FAIL"), Expected, TailPitch, Visible);
            TailAngleTestSamples |= SampleBit;
            if (!Pass) FPlatformMisc::RequestExitWithStatus(false, 1);
        }
    }
    // Zero-init so any solver station beyond the live strip count reads 0, not
    // stale garbage (the GPU skinner reads NumStations entries, never 16 hard).
    B2F_WingSection LeftShape[B2F_WING_STATIONS] = {};
    B2F_WingSection RightShape[B2F_WING_STATIONS] = {};
    if(MathBridge && MathBridge->ReadWingShape(LeftShape,RightShape))
    {
        // The shape read returns one station per configured strip (4..16). Thread
        // that live count into the GPU skinner so the shader never samples beyond
        // the valid spanwise stations.
        const int32 ShapeStrips = FMath::Clamp(MathBridge->GetStripCount(), 4, (int32)B2F_WING_STATIONS);
        for(USceneComponent* Shoulder : {LeftShoulder.Get(),RightShoulder.Get(),RavenLeftShoulder.Get(),RavenRightShoulder.Get(),MembraneLeftShoulder.Get(),MembraneRightShoulder.Get(),TurtleLeftShoulder.Get(),TurtleRightShoulder.Get(),MantaLeftShoulder.Get(),MantaRightShoulder.Get(),ArticulatedKestrelLeftShoulder.Get(),ArticulatedKestrelRightShoulder.Get(),GearboxKestrelLeftShoulder.Get(),GearboxKestrelRightShoulder.Get(),GearboxArticulatedLeftShoulder.Get(),GearboxArticulatedRightShoulder.Get()})
            if(Shoulder)
                for(USceneComponent* Child : Shoulder->GetAttachChildren())
                    if(auto* Wing=Cast<UBorn2FlapWingMesh>(Child))
                        Wing->ApplyShape((Shoulder==LeftShoulder || Shoulder==RavenLeftShoulder || Shoulder==MembraneLeftShoulder || Shoulder==TurtleLeftShoulder || Shoulder==MantaLeftShoulder || Shoulder==ArticulatedKestrelLeftShoulder || Shoulder==GearboxKestrelLeftShoulder || Shoulder==GearboxArticulatedLeftShoulder) ? LeftShape : RightShape,
                            (Wing->GetWingDesign()==2 || Wing->GetWingDesign()==6 || Wing->GetWingDesign()==7) ? FMath::DegreesToRadians(double(MountPitch)) : 0., ShapeStrips);
        // Articulated kestrel OUTER hand wings hang from the wrist hinges (not the
        // shoulders), each carrying its own spanwise twist.
        for(USceneComponent* Wrist : {ArticulatedKestrelLeftWrist.Get(), ArticulatedKestrelRightWrist.Get(), GearboxArticulatedLeftWrist.Get(), GearboxArticulatedRightWrist.Get()})
            if(Wrist)
                for(USceneComponent* Child : Wrist->GetAttachChildren())
                    if(auto* Wing=Cast<UBorn2FlapWingMesh>(Child))
                        Wing->ApplyShape((Wrist==ArticulatedKestrelLeftWrist.Get() || Wrist==GearboxArticulatedLeftWrist.Get()) ? LeftShape : RightShape,
                            FMath::DegreesToRadians(double(MountPitch)), ShapeStrips);
    }
    UpdateArticulatedWings(Dt);
    SweepWingColliders(Dt);
    UpdateAeroAudio(Dt);
    UpdateWindMotes(Dt);
    UpdateWaterRipples(Dt);
    // Wake Niagara lives only in the free-wake debug view; kill it the moment
    // the user leaves F5 view 3 (or turns vectors off entirely).
    if (WakeNiagaraComp && WakeNiagaraComp->IsActive() && !(bVectors && VectorView == 3))
        WakeNiagaraComp->Deactivate();
    // The GPU ribbon overlay (wind field + free wake) is visible only in the
    // two F5 views that rebuild it; hide it the moment the user leaves them.
    if (DebugRibbonMesh && DebugRibbonMesh->IsVisible() && !(bVectors && (VectorView == 3 || VectorView == 4)))
        DebugRibbonMesh->SetVisibility(false);
    if (bVectors && VectorView <= 2)
    {
        // Force arrows begin at the actual deformed strip, never at a common
        // wing centroid. All force arrows share one linear scale (cm / N).
        const FQuat Q = Body->GetComponentQuat();
        const FVector Origin = Body->GetComponentLocation();
        const FVector Fwd = Q.RotateVector(FVector::ForwardVector);
        const auto WorldVector = [&Q](const double* V) { return Q.RotateVector(FVector(V[0], V[1], V[2])); };
        constexpr float ForceScale = 800.f;
        const FColor LiftColor(70, 145, 255), ThrustColor(80, 255, 100);
        const FColor PressureColor(50, 235, 240), DragColor(255, 155, 45);
        const FColor FlowColor(255, 230, 70), MomentColor(235, 90, 235);
        const auto Arrow = [this](const FVector& StripOrigin, const FVector& V, FColor Color, float Scale, float Thickness)
        {
            if (!V.IsNearlyZero(1.e-8))
                DrawDebugDirectionalArrow(GetWorld(), StripOrigin, StripOrigin + V * Scale,
                    FMath::Clamp(float(V.Size() * Scale * .18), .08f, 5.f), Color, false, 0, 1, Thickness);
        };
        B2F_WingField Fields[2][B2F_WING_STATIONS]{};
        B2F_WingLoads Loads[2][B2F_WING_STATIONS]{};
        if (MathBridge && MathBridge->ReadWingFields(Fields[0], Fields[1]) &&
            MathBridge->ReadWingLoads(Loads[0], Loads[1]))
        {
            FVector WingLift[2]{}, WingForce[2]{}, WingMoment[2]{};
            const FVector CgLocal=Q.UnrotateVector((Body->GetCenterOfMass()-Origin)/100.);
            double ForwardPitch=0, VerticalPitch=0, SectionPitch=0;
            for (int32 W = 0; W < 2; ++W)
                for (uint32 I = 0; I < B2F_WING_STATIONS; ++I)
                {
                    const auto& Strip = Fields[W][I];
                    const auto& Load = Loads[W][I];
                    const FVector StripOrigin = Origin + WorldVector(Strip.position_m) * 100.0;
                    const FVector Lift = WorldVector(Strip.lift_n);
                    const FVector Force = WorldVector(Load.force_n);
                    WingLift[W] += FVector(Strip.lift_n[0], Strip.lift_n[1], Strip.lift_n[2]);
                    WingForce[W] += FVector(Load.force_n[0], Load.force_n[1], Load.force_n[2]);
                    WingMoment[W] += FVector(Load.moment_nm[0], Load.moment_nm[1], Load.moment_nm[2]);
                    ForwardPitch+=(Strip.position_m[2]-CgLocal.Z)*Load.force_n[0];
                    VerticalPitch-=(Strip.position_m[0]-CgLocal.X)*Load.force_n[2];
                    SectionPitch+=Load.moment_nm[1]-(Strip.position_m[2]*Load.force_n[0]-Strip.position_m[0]*Load.force_n[2]);
                    DrawDebugPoint(GetWorld(), StripOrigin, 3.f, FColor::White, false, 0, 1);
                    if (VectorView == 1)
                    {
                        Arrow(StripOrigin, Force, FColor::White, ForceScale, .7f);
                        Arrow(StripOrigin, Lift, LiftColor, ForceScale, 1.6f);
                        // Forward projection of the resultant: green can point
                        // backwards in glide. It is not an extra thrust source.
                        Arrow(StripOrigin, Fwd * Load.force_n[0], ThrustColor, ForceScale, 1.3f);
                    }
                    else
                    {
                        Arrow(StripOrigin, WorldVector(Strip.pressure_n), PressureColor, ForceScale, 1.4f);
                        Arrow(StripOrigin, WorldVector(Load.drag_n), DragColor, ForceScale, 1.4f);
                        // Air moving relative to the strip is opposite the
                        // solver's surface-through-air velocity. Keep its own scale.
                        Arrow(StripOrigin, -WorldVector(Strip.air_velocity_m_s), FlowColor, 2.f, .7f);
                        // Left-side torque arrows are inverted for visual
                        // verification (W == 0 is the left wing).
                        Arrow(StripOrigin, WorldVector(Load.moment_nm) * (W == 0 ? -1.0 : 1.0), MomentColor, 2500.f, .9f);
                        DrawDebugLine(GetWorld(), StripOrigin, StripOrigin + WorldVector(Strip.normal) * 6.f,
                            FColor::White, false, 0, 1, .5f);
                    }
                }
            // Four-wing (dune) back pair: read the back strips' own solver memory
            // and draw them in teal so all FOUR wings are visible under F5. The
            // front pair uses the existing blue/cyan arrows above.
            if (PhysicsBirdModel() == 7)
            {
                B2F_WingField BackFields[2][B2F_WING_STATIONS]{};
                if (MathBridge && MathBridge->ReadBackWingFields(BackFields[0], BackFields[1]))
                {
                    for (int32 W = 0; W < 2; ++W)
                        for (uint32 I = 0; I < B2F_WING_STATIONS; ++I)
                        {
                            const auto& Strip = BackFields[W][I];
                            const FVector BackOrigin = Origin + WorldVector(Strip.position_m) * 100.0;
                            DrawDebugPoint(GetWorld(), BackOrigin, 2.5f, FColor(0, 210, 180), false, 0, 1);
                            if (VectorView == 1)
                                Arrow(BackOrigin, WorldVector(Strip.lift_n), FColor(0, 210, 180), ForceScale, 1.4f);
                            else
                                Arrow(BackOrigin, WorldVector(Strip.pressure_n), FColor(0, 210, 180), ForceScale, 1.2f);
                        }
                }
            }
            // Aggregate arrows begin at the centre of gravity (not a floating
            // hub), so F5 shows where the CG sits on the bird and how the net
            // fuselage force and gravity act through it. The orange sphere +
            // body-axis crosshair mark the CG position unambiguously.
            const FVector CgWorld = Body->GetCenterOfMass();
            const FVector Right = Q.RotateVector(FVector::RightVector);
            const FVector Up = Q.RotateVector(FVector::UpVector);
            DrawDebugSphere(GetWorld(), CgWorld, 3.f, 12, FColor::Orange, false, 0, 0, 1.5f);
            DrawDebugLine(GetWorld(), CgWorld - Fwd * 10.f, CgWorld + Fwd * 10.f, FColor::Orange, false, 0, 0, 1.f);
            DrawDebugLine(GetWorld(), CgWorld - Right * 10.f, CgWorld + Right * 10.f, FColor::Orange, false, 0, 0, 1.f);
            DrawDebugLine(GetWorld(), CgWorld - Up * 10.f, CgWorld + Up * 10.f, FColor::Orange, false, 0, 0, 1.f);
            Arrow(CgWorld, AeroForce, FColor::White, 100.f, 2.f);
            Arrow(CgWorld, FVector(0, 0, -Body->GetMass() * 9.81), FColor::Red, 100.f, 2.f);
            VectorLegend = VectorView == 1
                ? TEXT("F5 1/3 | WING + BODY + TAIL PATCHES | Blue: wing lift   Gold: body lift   Green: forward force   White: resultant | 800 cm/N | Orange sphere+axis = CG")
                : TEXT("F5 2/3 | Cyan: pressure   Orange: drag (800 cm/N)   White: surface normal | Orange sphere+axis = CG");
            VectorDetail = VectorView == 1
                ? TEXT("Lift follows local airflow; forward force can point backwards. Thrust is a component, not an extra force.")
                : TEXT("Yellow: relative airflow (2 cm per m/s)   Magenta: torque axis about body origin (2500 cm/Nm)");
            VectorTotals = FString::Printf(TEXT("Instantaneous L/R  |  Lift magnitude %.3f / %.3f N   Forward %+.3f / %+.3f N   Roll torque %+.4f / %+.4f Nm"),
                WingLift[0].Size(), WingLift[1].Size(), WingForce[0].X, WingForce[1].X, WingMoment[0].X, WingMoment[1].X);
            VectorAverage = FString::Printf(TEXT("Smoothed 0.5 s L/R | Vertical lift %+.3f / %+.3f N   Wing roll moment %+.4f / %+.4f Nm"),
                SmoothedStripStats[0].X, SmoothedStripStats[1].X, SmoothedStripStats[0].Z, SmoothedStripStats[1].Z);
            const double YawRate = Q.UnrotateVector(Body->GetPhysicsAngularVelocityInRadians()).Z;
            const TCHAR* Outside = YawRate > .02 ? TEXT("LEFT") : YawRate < -.02 ? TEXT("RIGHT") : TEXT("no turn");
            VectorFlow = FString::Printf(TEXT("Smoothed forward airspeed L/R %.2f / %.2f m/s | Outside wing: %s | Upright: +roll moment raises RIGHT"),
                SmoothedStripStats[0].Y, SmoothedStripStats[1].Y, Outside);
            B2F_TailField TailFields[B2F_TAIL_PATCHES]{};
            VectorTail = TEXT("Tail patch diagnostics unavailable for this model/backend.");
            VectorBody = TEXT("Body patch diagnostics unavailable for this model/backend.");
            VectorPitch = FString::Printf(TEXT("Pitch about CG (+nose-down), Nm | Wing forward force %+.4f | Vertical force %+.4f | Section %+.4f"),
                ForwardPitch,VerticalPitch,SectionPitch);
            const int32 TailCount = MathBridge->ReadTailFields(TailFields);
            if (TailCount > 0)
            {
                FVector TailForceWorld = FVector::ZeroVector, TailMomentWorld = FVector::ZeroVector;
                const double TailIncidence = FMath::DegreesToRadians(TailPitch);
                const FVector TailChord(FMath::Cos(TailIncidence),0,FMath::Sin(TailIncidence));
                const FVector CgArmWorld = (Body->GetCenterOfMass()-Origin)/100.;
                double AlphaSin=0, AlphaCos=0, NormalForce=0;
                for (int32 I = 0; I < TailCount; ++I)
                {
                    const auto& Patch = TailFields[I];
                    const FVector PatchOrigin = Origin + WorldVector(Patch.position_m) * 100.0;
                    const FVector PatchLift = WorldVector(Patch.lift_n);
                    const FVector PatchPressure = WorldVector(Patch.pressure_n);
                    const FVector PatchDrag = WorldVector(Patch.drag_n);
                    const FVector PatchForce = PatchLift + PatchPressure + PatchDrag;
                    TailForceWorld += PatchForce;
                    TailMomentWorld += WorldVector(Patch.moment_nm)-FVector::CrossProduct(CgArmWorld,PatchForce);
                    const FVector LocalFlow(Patch.air_velocity_m_s[0],Patch.air_velocity_m_s[1],Patch.air_velocity_m_s[2]);
                    const FVector LocalNormal(Patch.normal[0],Patch.normal[1],Patch.normal[2]);
                    FVector LocalChord = TailChord;
                    if (BirdModel == 8 || BirdModel == 9)
                    {
                        const double Cant = FMath::DegreesToRadians(double(GearboxElevonAngleDeg));
                        const FVector Span(0, FMath::Cos(Cant), FMath::Sign(Patch.position_m[1]) * FMath::Sin(Cant));
                        LocalChord = FVector::CrossProduct(Span, LocalNormal);
                    }
                    const double Alpha=FMath::Atan2(-FVector::DotProduct(LocalFlow,LocalNormal),FVector::DotProduct(LocalFlow,LocalChord));
                    AlphaSin+=FMath::Sin(Alpha); AlphaCos+=FMath::Cos(Alpha);
                    NormalForce+=FVector::DotProduct(PatchForce,WorldVector(Patch.normal));
                    DrawDebugPoint(GetWorld(), PatchOrigin, 3.f, FColor::White, false, 0, 1);
                    if (VectorView == 1)
                    {
                        Arrow(PatchOrigin, PatchForce, FColor::White, ForceScale, .7f);
                        Arrow(PatchOrigin, PatchLift, LiftColor, ForceScale, 1.6f);
                    }
                    else
                    {
                        Arrow(PatchOrigin, PatchLift, LiftColor, ForceScale, 1.6f);
                        Arrow(PatchOrigin, PatchPressure, PressureColor, ForceScale, 1.4f);
                        Arrow(PatchOrigin, PatchDrag, DragColor, ForceScale, 1.4f);
                        Arrow(PatchOrigin, -WorldVector(Patch.air_velocity_m_s), FlowColor, 2.f, .7f);
                    }
                }
                VectorTail = FString::Printf(TEXT("Tail mount %+.1f deg | Airflow AoA %+.1f deg | Normal force %+.3f N | Yaw about CG %+.4f Nm"),
                    TailPitch, FMath::RadiansToDegrees(FMath::Atan2(AlphaSin,AlphaCos)), NormalForce, TailMomentWorld.Z);
                VectorPitch+=FString::Printf(TEXT(" | Tail %+.4f"),Q.UnrotateVector(TailMomentWorld).Y);
            }
            // Lifting-body (manta fuselage membrane) patches — the same
            // per-patch force decomposition as the tail, drawn in gold so the
            // body's own contribution is separable from the wings and tail.
            B2F_TailField BodyFields[B2F_BODY_PATCHES]{};
            const int32 BodyCount = MathBridge->ReadBodyFields(BodyFields);
            if (BodyCount > 0)
            {
                FVector BodyForceWorld = FVector::ZeroVector, BodyMomentWorld = FVector::ZeroVector;
                const FVector CgArmWorldBody = (Body->GetCenterOfMass()-Origin)/100.;
                double BodyNormalForce = 0;
                for (int32 I = 0; I < BodyCount; ++I)
                {
                    const auto& Patch = BodyFields[I];
                    const FVector PatchOrigin = Origin + WorldVector(Patch.position_m) * 100.0;
                    const FVector PatchLift = WorldVector(Patch.lift_n);
                    const FVector PatchPressure = WorldVector(Patch.pressure_n);
                    const FVector PatchDrag = WorldVector(Patch.drag_n);
                    const FVector PatchForce = PatchLift + PatchPressure + PatchDrag;
                    BodyForceWorld += PatchForce;
                    BodyMomentWorld += WorldVector(Patch.moment_nm)-FVector::CrossProduct(CgArmWorldBody,PatchForce);
                    BodyNormalForce += FVector::DotProduct(PatchForce,WorldVector(Patch.normal));
                    DrawDebugPoint(GetWorld(), PatchOrigin, 3.f, FColor(255,220,140), false, 0, 1);
                    if (VectorView == 1)
                    {
                        Arrow(PatchOrigin, PatchForce, FColor::White, ForceScale, .7f);
                        Arrow(PatchOrigin, PatchLift, FColor(255,210,90), ForceScale, 1.6f);
                    }
                    else
                    {
                        Arrow(PatchOrigin, PatchLift, FColor(255,210,90), ForceScale, 1.6f);
                        Arrow(PatchOrigin, PatchPressure, PressureColor, ForceScale, 1.4f);
                        Arrow(PatchOrigin, PatchDrag, DragColor, ForceScale, 1.4f);
                        Arrow(PatchOrigin, -WorldVector(Patch.air_velocity_m_s), FlowColor, 2.f, .7f);
                    }
                }
                VectorBody = FString::Printf(TEXT("Lifting body lift %+.3f N | Normal force %+.3f N | Pitch about CG %+.4f Nm"),
                    BodyForceWorld.Z, BodyNormalForce, Q.UnrotateVector(BodyMomentWorld).Y);
                VectorPitch+=FString::Printf(TEXT(" | Body %+.4f"),Q.UnrotateVector(BodyMomentWorld).Y);
            }
        }
        else
        {
            VectorLegend = TEXT("F5 strip diagnostics unavailable: restart with the updated physics backend.");
            VectorDetail.Empty(); VectorTotals.Empty(); VectorAverage.Empty(); VectorFlow.Empty(); VectorTail.Empty(); VectorBody.Empty(); VectorPitch.Empty();
        }
    }
    if (bVectors && VectorView == 3)
    {
        const FQuat Q = Body->GetComponentQuat();
        const FVector Origin = Body->GetComponentLocation();
        const auto WorldVector = [&Q](const double* V) { return Q.RotateVector(FVector(V[0], V[1], V[2])); };

        // Vortex loop "cloud": shed circulation. Each loop is a closed 4-corner
        // quad in body frame, rendered as a filled additive patch (soft glowing
        // cloud) through the GPU ribbon mesh — one batched draw call instead of
        // per-line DrawDebugLine. Colour rides the vertex colour (Γ sign),
        // intensity fades with loop age.
        constexpr uint32 MaxLoops = 4096;
        static double LoopData[MaxLoops * B2F_WAKE_LOOP_DOUBLES];
        const int32 LoopCount = MathBridge ? MathBridge->ReadWakeLoops(LoopData, MaxLoops) : 0;
        {
            TArray<FVector> Verts; TArray<FLinearColor> Colors; TArray<int32> Tris;
            if (LoopCount > 0)
            {
                Verts.Reserve(LoopCount * 4); Colors.Reserve(LoopCount * 4); Tris.Reserve(LoopCount * 6);
                for (int32 L = 0; L < LoopCount; ++L)
                {
                    const double* Loop = LoopData + size_t(L) * B2F_WAKE_LOOP_DOUBLES;
                    FVector Corners[4];
                    for (int32 C = 0; C < 4; ++C)
                        Corners[C] = Origin + WorldVector(Loop + C * 3) * 100.0;
                    const double Gamma = Loop[12];
                    const double Age = Loop[13];
                    const float Fade = FMath::Clamp(1.f - float(Age) / 1.5f, 0.f, 1.f);
                    const FLinearColor LoopCol = (Gamma >= 0.0
                        ? FLinearColor(1.0f, 0.27f, 0.27f) : FLinearColor(0.27f, 0.47f, 1.0f)) * (0.34f * Fade + 0.06f);
                    AppendQuad(Verts, Colors, Tris, Corners[0], Corners[1], Corners[2], Corners[3], LoopCol);
                }
            }
            if (UProceduralMeshComponent* Ribbon = EnsureDebugRibbonMesh())
            {
                Ribbon->CreateMeshSection_LinearColor(0, Verts, Tris, TArray<FVector>(), TArray<FVector2D>(), Colors, TArray<FProcMeshTangent>(), false);
                Ribbon->SetVisibility(LoopCount > 0);
            }
        }

        // GPU Niagara wake (F5 free-wake view). The system asset (NS_Wake) is
        // built programmatically by the Born2FlapNiagaraBuilder commandlet
        // (BuildSystem + UPackage::SavePackage), like NS_Rain/NS_Sand — NOT
        // hand-authored in-editor. We hand it the live loop count + wake origin
        // as named variables; the full per-loop corner stream needs a Niagara
        // Data Channel or a custom Data Interface (this engine dropped
        // SetNiagaraArrayVector), both buildable in code.
        if (WakeNiagaraSystem)
        {
            if (!WakeNiagaraComp)
            {
                WakeNiagaraComp = NewObject<UNiagaraComponent>(this, TEXT("WakeNiagara"));
                WakeNiagaraComp->SetAutoActivate(false);
                WakeNiagaraComp->RegisterComponent();
                WakeNiagaraComp->AttachToComponent(RootComponent, FAttachmentTransformRules::KeepRelativeTransform);
            }
            if (WakeNiagaraComp->GetAsset() != WakeNiagaraSystem)
                WakeNiagaraComp->SetAsset(WakeNiagaraSystem);
            WakeNiagaraComp->SetVariableInt(TEXT("WakeLoopCount"), LoopCount);
            WakeNiagaraComp->SetVariableVec3(TEXT("WakeOrigin"), Origin);
            // Feed the ambient wind (cm/s) so NS_Wake's User.Wind-linked
            // AddVelocity advects the wake downwind exactly like the real
            // vortex loops — the wake bends with the air, not trailing rigidly.
            if (const auto* WindMode = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
                WakeNiagaraComp->SetVariableVec3(TEXT("Wind"), WindMode->WindAt(Origin, WorldTime) * 100.0f);
            WakeNiagaraComp->SetVisibility(true);
            WakeNiagaraComp->Activate();
        }

        // Induced velocity field: grid of arrows behind/below the bird.
        constexpr uint32 Nx = 12, Ny = 8, Nz = 6;
        constexpr uint32 ProbeCount = Nx * Ny * Nz;
        static double FieldData[ProbeCount * 3];
        const double FieldOrigin[3] = { -3.0, -1.5, 0.5 };
        const double FieldSpacing[3] = { 5.0 / (Nx - 1), 3.0 / (Ny - 1), -3.0 / (Nz - 1) };
        const int32 FieldCount = MathBridge ? MathBridge->ReadWakeField(FieldData, Nx, Ny, Nz, FieldOrigin, FieldSpacing) : 0;
        double MaxSpeed = 1e-6;
        if (FieldCount == int32(ProbeCount))
            for (uint32 I = 0; I < ProbeCount; ++I)
                MaxSpeed = FMath::Max(MaxSpeed, FVector(FieldData[I * 3], FieldData[I * 3 + 1], FieldData[I * 3 + 2]).Size());
        if (FieldCount == int32(ProbeCount))
        {
            uint32 Idx = 0;
            for (uint32 K = 0; K < Nz; ++K)
                for (uint32 J = 0; J < Ny; ++J)
                    for (uint32 I = 0; I < Nx; ++I, ++Idx)
                    {
                        const FVector GridPos(
                            FieldOrigin[0] + FieldSpacing[0] * I,
                            FieldOrigin[1] + FieldSpacing[1] * J,
                            FieldOrigin[2] + FieldSpacing[2] * K);
                        const FVector ProbePos = Origin + Q.RotateVector(GridPos) * 100.0;
                        const FVector Vel(FieldData[Idx * 3], FieldData[Idx * 3 + 1], FieldData[Idx * 3 + 2]);
                        const double Speed = Vel.Size();
                        const float T = float(MaxSpeed > 1e-6 ? Speed / MaxSpeed : 0.0);
                        uint8 R = 0, G = 0, B = 0;
                        if (T < 0.5f) { B = 255; G = uint8(T * 2.f * 200.f); }
                        else { G = 255; R = uint8((T - 0.5f) * 2.f * 255.f); B = uint8((1.f - (T - 0.5f) * 2.f) * 200.f); }
                        const FColor SpeedColor(R, G, B);
                        const FVector ArrowVec = Q.RotateVector(Vel) * 200.f; // cm per m/s
                        if (ArrowVec.SizeSquared() > 1.f)
                            DrawDebugDirectionalArrow(GetWorld(), ProbePos, ProbePos + ArrowVec, 4.f, SpeedColor, false, 0.f, 0, 1.2f);
                        else
                            DrawDebugPoint(GetWorld(), ProbePos, 2.f, SpeedColor, false, 0.f, 0);
                    }
        }

        VectorLegend = FString::Printf(TEXT("F5 3/3 | FREE WAKE | Red = +Γ loop  Blue = -Γ loop  Grid arrows = induced velocity (blue→yellow = speed) | %d loops"), LoopCount);
        VectorDetail = TEXT("Loops shed only on bound-circulation change (dΓ/dt); they survive stroke reversal and drift in the air frame.");
        VectorTotals = FString::Printf(TEXT("Live vortex loops %d | Age fade 0→1.5 s | Far-field cutoff 10× loop radius"), LoopCount);
        VectorAverage = TEXT("Shielding is emergent: the inside wing samples the disturbed wake field, never a bank-angle boost.");
        VectorFlow = TEXT("Field grid 12×8×6 = 576 probes | x -3..+2 m, y ±1.5 m, z +0.5..-2.5 m (body frame) | 200 cm per m/s");
        VectorTail.Empty(); VectorBody.Empty(); VectorPitch.Empty();
    }
    if (bVectors && VectorView == 4)
    {
        // Ambient wind-field streamlines: trace the full analytic wind (mean +
        // gusts + thermals + edge/wave vortices + downbursts + ground reflection)
        // through world space so F5 shows the field the bird actually flies
        // through — the same Born2FlapWeather::Wind the flight solver, foliage
        // and insects sample, NOT the (unconsumed) GPU volume. Each seed is
        // advected along the field direction for a fixed arc length; colour
        // encodes speed (blue → yellow) and the lines curl/bunch around
        // obstacles, thermal columns and the Kármán streets.
        const auto* WindMode = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
        const FVector C = Body->GetComponentLocation();
        const double T = WorldTime;
        const int32 SeedX = 6, SeedY = 4, SeedZ = 2;
        const double SpanX = 3600.0, SpanY = 2400.0, SpanZ = 700.0; // cm
        const int32 Steps = 30;
        const double StepLen = 45.0; // cm per integration step
        // The analytic wind is expensive (curl-noise octaves + Kármán streets
        // + thermals + downburst + ground reflection): 48 seeds × 30 steps =
        // 1440 samples per frame collapses the game thread to a crawl. Re-trace
        // the streamline set at a low rate and let the polylines persist until
        // the next recompute, amortising the cost from 60 Hz to ~4 Hz.
        static double LastWindTrace = -1e9;
        const double TraceInterval = 0.25; // s between recomputes
        if (T - LastWindTrace >= TraceInterval)
        {
            LastWindTrace = T;
            const auto SampleWind = [&](const FVector& Pos) -> FVector
            {
                return WindMode ? WindMode->WindAt(Pos, T) : Born2FlapWind::Sample(Pos, T); // m/s
            };
            // GPU ribbons: each streamline is a camera-facing additive band
            // (semi-transparent 3D ribbon) batched into ONE procedural-mesh draw
            // call — replacing the per-segment DrawDebugLine immediate-mode path.
            // Colour encodes mean speed (blue→yellow), intensity is the additive
            // alpha; the bands curl/bunch around thermals and Kármán streets.
            TArray<FVector> Verts; TArray<FLinearColor> Colors; TArray<int32> Tris;
            Verts.Reserve(SeedX * SeedY * SeedZ * (Steps + 1) * 2);
            const FVector CamPos = Camera ? Camera->GetComponentLocation() : C;
            for (int32 sz = 0; sz < SeedZ; ++sz)
            for (int32 sx = 0; sx < SeedX; ++sx)
            for (int32 sy = 0; sy < SeedY; ++sy)
            {
                TArray<FVector> Pts;
                Pts.Reserve(Steps + 1);
                FVector TracePos(
                    C.X - SpanX * 0.5 + SpanX * sx / FMath::Max(1, SeedX - 1),
                    C.Y - SpanY * 0.5 + SpanY * sy / FMath::Max(1, SeedY - 1),
                    C.Z - SpanZ * 0.5 + SpanZ * sz / FMath::Max(1, SeedZ - 1));
                Pts.Add(TracePos);
                double SumSpeed = 0.0;
                int32 Samples = 0;
                for (int32 s = 0; s < Steps; ++s)
                {
                    const FVector WindVec = SampleWind(TracePos);
                    const double Speed = WindVec.Size();
                    if (Speed < 0.02) break;
                    TracePos += (WindVec / Speed) * StepLen;
                    Pts.Add(TracePos);
                    SumSpeed += Speed;
                    ++Samples;
                }
                if (Pts.Num() < 2) continue;
                const float Norm = Samples > 0 ? FMath::Clamp(float(SumSpeed / Samples) / 8.0, 0.f, 1.f) : 0.f;
                const FLinearColor Base(
                    (60.f + Norm * 175.f) / 255.f,
                    (140.f + Norm * 80.f) / 255.f,
                    (255.f - Norm * 170.f) / 255.f);
                AppendRibbon(Verts, Colors, Tris, Pts, Base * 0.55f, 22.0f, CamPos);
            }
            if (UProceduralMeshComponent* Ribbon = EnsureDebugRibbonMesh())
            {
                Ribbon->CreateMeshSection_LinearColor(0, Verts, Tris, TArray<FVector>(), TArray<FVector2D>(), Colors, TArray<FProcMeshTangent>(), false);
                Ribbon->SetVisibility(Verts.Num() > 0);
            }
        }
        VectorLegend = TEXT("F5 4/4 | WIND FIELD | Streamlines = ambient wind (mean + gusts + thermals + edge/wave vortices + downburst + ground reflection)");
        VectorDetail = TEXT("Traced through Born2FlapWeather::Wind — the field the flight solver, foliage and insects sample (not the unused GPU volume).");
        VectorTotals = FString::Printf(TEXT("Seeds %d×%d×%d = %d | %d steps × %.0f cm | colour = speed (blue→yellow, 0→8 m/s)"),
            SeedX, SeedY, SeedZ, SeedX * SeedY * SeedZ, Steps, StepLen);
        VectorAverage = TEXT("Lee/windward asymmetry, thermal columns and Kármán streets appear as the lines curl, bunch and separate.");
        VectorFlow = TEXT("Re-traced at 4 Hz so the game thread stays responsive; raise SeedZ/SpanZ here for a fuller 3D volume.");
        VectorTail.Empty(); VectorBody.Empty(); VectorPitch.Empty();
    }
    LogTime += DeltaSeconds;
    if (LogTime >= 1)
    {
        LogTime = 0;
        UE_LOG(LogTemp, Display,
               TEXT("FlightTelemetry mode=aerodynamic flying=%d healthy=%d altitude=%.3fm speed=%.3fm/s climb=%.3fm/s "
                    "pitch=%.2f roll=%.2f yaw=%.1f throttle=%.3f soc=%.3f aeroN=%s torqueNm=%s rc=(%.3f,%.3f,%.3f) "
                    "flap=(%.1f,%.1f) visM=(%.1f,%.1f) visR=(%.1f,%.1f) throttleSource=%s speedMod=%.3f coupled=%d"),
               bFlying, bHealthy, GetAltitude(), GetSpeed(), GetClimbRate(), Body->GetComponentRotation().Pitch,
               Body->GetComponentRotation().Roll, Body->GetComponentRotation().Yaw, Throttle, BatterySoc,
               *AeroForce.ToString(), *AeroMoment.ToString(), RollInput, PitchInput, YawInput, LeftFlap, RightFlap,
               MembraneLeftShoulder ? float(MembraneLeftShoulder->GetRelativeRotation().Roll) : -999.f,
               MembraneRightShoulder ? float(MembraneRightShoulder->GetRelativeRotation().Roll) : -999.f,
               RavenLeftShoulder ? float(RavenLeftShoulder->GetRelativeRotation().Roll) : -999.f,
               RavenRightShoulder ? float(RavenRightShoulder->GetRelativeRotation().Roll) : -999.f,
               RcController && RcController->IsEnabled() ? TEXT("RC") : TEXT("keys"), Desktop.speedModifier,
               bCoupledThrottle ? 1 : 0);
    }
    if (bFlightTest)
        CheckFlightTest();
    if (bDesktopInputTest)
        CheckDesktopInputTest(DeltaSeconds);
}

#if PLATFORM_IOS || PLATFORM_ANDROID
// Mobile multi-touch gesture recogniser (polled each tick via GetInputTouchState,
// so it never fights the virtual joysticks for touch ownership). Positions are
// normalized viewport coordinates (0..1). Recognises:
//   • single-finger drag                → view rotation
//   • two-finger same-direction drag    → walk sideways (strafe)
//   • two-finger symmetric pinch        → walk forward/back  (spread = zoom-in = closer)
//   • two-finger pivot (1 still)        → walk in the moving finger's direction
void ABorn2FlapFlightPawn::UpdateTouchGestures(float Dt, APlayerController* PC)
{
    GestureViewYaw = GestureViewPitch = GestureWalkForward = GestureWalkStrafe = GesturePinchZoom = 0.f;
    if (!PC)
        return;

    // Free-look zone: the middle band of the screen, clear of the twin virtual
    // joysticks (bottom corners) and the HUD readout/action bar (top edge).
    const float ZoneTop = 0.18f, ZoneBottom = 0.78f;

    float X[2] = { 0.f, 0.f }, Y[2] = { 0.f, 0.f };
    bool Down[2] = { false, false };
    PC->GetInputTouchState(ETouchIndex::Touch1, X[0], Y[0], Down[0]);
    PC->GetInputTouchState(ETouchIndex::Touch2, X[1], Y[1], Down[1]);

    // GetInputTouchState returns viewport-relative PIXEL coordinates (0..width,
    // 0..height), NOT normalized 0..1 — normalize before the zone test and the
    // 220°/150° full-drag gains, otherwise the zone never matches and the look
    // deltas are astronomically large. Without this the gestures are dead.
    int32 VW = 0, VH = 0;
    PC->GetViewportSize(VW, VH);
    if (VW <= 0 || VH <= 0)
        return;
    const float InvW = 1.f / VW, InvH = 1.f / VH;

    FVector2D Delta[2] = { FVector2D::ZeroVector, FVector2D::ZeroVector };
    bool Moved[2] = { false, false };

    for (int32 I = 0; I < 2; ++I)
    {
        X[I] *= InvW;
        Y[I] *= InvH;
        const bool bInZone = Down[I] && Y[I] > ZoneTop && Y[I] < ZoneBottom;
        const FVector2D Cur(X[I], Y[I]);
        if (bInZone && !GestureTracked[I])
        {
            GestureTracked[I] = true;
            GesturePrev[I] = Cur;   // entering the zone: no delta this frame
        }
        else if (!bInZone && GestureTracked[I])
        {
            GestureTracked[I] = false;   // lifted / left the zone
        }
        else if (bInZone && GestureTracked[I])
        {
            const FVector2D D = Cur - GesturePrev[I];
            GesturePrev[I] = Cur;
            if (D.SizeSquared() > 1e-8f)
            {
                Delta[I] = D;
                Moved[I] = true;
            }
        }
    }

    const int32 ActiveCount = (GestureTracked[0] ? 1 : 0) + (GestureTracked[1] ? 1 : 0);
    if (ActiveCount < 2)
    {
        // Single-finger drag → look. (Normalized → degrees: full screen ≈ 220°.)
        const FVector2D D = Moved[0] ? Delta[0] : (Moved[1] ? Delta[1] : FVector2D::ZeroVector);
        GestureViewYaw = D.X * 220.f;
        GestureViewPitch = D.Y * 150.f;
        return;
    }

    const FVector2D D0 = Moved[0] ? Delta[0] : FVector2D::ZeroVector;
    const FVector2D D1 = Moved[1] ? Delta[1] : FVector2D::ZeroVector;
    const bool bBothMoved = Moved[0] && Moved[1];
    const bool bOneMoved = Moved[0] != Moved[1];

    if (bOneMoved)
    {
        // Pivot: the moving finger's travel, decomposed against the line to the
        // still finger — radial = forward/back, tangential = strafe.
        const FVector2D D = Moved[0] ? D0 : D1;
        const FVector2D Anchor = Moved[0] ? GesturePrev[1] : GesturePrev[0];
        const FVector2D Moving = Moved[0] ? GesturePrev[0] : GesturePrev[1];
        FVector2D Line = Anchor - Moving;
        const float Len = Line.Size();
        if (Len > 1e-4f)
        {
            Line /= Len;
            const FVector2D Perp(-Line.Y, Line.X);
            const float Radial = FVector2D::DotProduct(D, Line);   // toward still = forward
            const float Tangent = FVector2D::DotProduct(D, Perp);
            GestureWalkForward += Radial * 600.f;    // cm
            GestureWalkStrafe  += Tangent * 600.f;   // cm
        }
    }
    else if (bBothMoved)
    {
        const float Dot = FVector2D::DotProduct(D0.GetSafeNormal(), D1.GetSafeNormal());
        if (Dot > 0.35f)
        {
            // Two fingers dragging the SAME direction → walk sideways (strafe).
            // The horizontal component of the shared motion picks left vs right.
            const FVector2D Pan = (D0 + D1) * 0.5f;
            GestureWalkStrafe += Pan.X * 900.f;   // cm
        }
        else
        {
            // Symmetric pinch → walk forward/back (speed ∝ the zoom amount).
            // Spread (zoom-in) walks closer; pinch-together (zoom-out) walks back.
            const FVector2D CurA(X[0], Y[0]), CurB(X[1], Y[1]);
            const FVector2D PrevA = CurA - D0, PrevB = CurB - D1;
            const float NewDist = (CurA - CurB).Size();
            const float OldDist = (PrevA - PrevB).Size();
            const float Pinch = NewDist - OldDist;   // + = spread (zoom-in)
            GestureWalkForward += Pinch * 800.f;     // cm (zoom-in → closer)
            GesturePinchZoom   += Pinch;             // camera zoom (air)
        }
    }
}
#endif

void ABorn2FlapFlightPawn::UpdateWindMotes(float DeltaSeconds)
{
    if (!WindMotes || MotePositions.Num() == 0)
        return;
    const auto* Mode = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    const FVector Cam = Camera ? Camera->GetComponentLocation() : Body->GetComponentLocation();
    const FVector Fwd = Camera ? Camera->GetForwardVector() : FVector::ForwardVector;
    for (int32 I = 0; I < MotePositions.Num(); ++I)
    {
        FVector P = MotePositions[I];
        FVector Wind = Mode ? Mode->WindAt(P, WorldTime) : Born2FlapWind::Sample(P, WorldTime);
        Wind.Z = 0.0; // motes ride the horizontal stream, not thermals/lift
        P += Wind * 100.0 * MoteSpeed[I] * DeltaSeconds;
        // Recycle strays: keep a loose cloud around the camera so the stream is
        // continuous without ever clumping in one spot.
        if (!Finite(P) || FVector(P - Cam).Size() > 2600.0)
        {
            P = Cam + Fwd * MoteRandom.FRandRange(150.f, 1900.f) +
                FVector(MoteRandom.FRandRange(-2100.f, 2100.f), MoteRandom.FRandRange(-2100.f, 2100.f),
                        MoteRandom.FRandRange(-500.f, 1000.f));
            MoteScales[I] = MoteRandom.FRandRange(0.012f, 0.028f);
        }
        MotePositions[I] = P;
        WindMotes->UpdateInstanceTransform(I, FTransform(FQuat::Identity, P, FVector(MoteScales[I])), false, false, false);
    }
    WindMotes->MarkRenderStateDirty();
}

void ABorn2FlapFlightPawn::DrawVectorOverlay(UCanvas* Canvas, APlayerController* DebugController)
{
    if (!bVectors || !Canvas || !GEngine || (DebugController && DebugController->GetPawn() != this)) return;
    // A dedicated lower panel avoids the instrument readouts at the top left.
    const TArray<FString> Lines{VectorLegend, VectorDetail, VectorTotals, VectorAverage, VectorFlow, VectorTail, VectorBody, VectorPitch,
        FString::Printf(TEXT("CG %+.1f cm (orange marker; +aft) | CG pitch-moment correction %+.4f Nm (+nose-down)"),
            CgOffsetMm / 10., CgPitchMomentCorrection),
        TEXT("Body arrows: white = host force, red = gravity (100 cm/N). F5: forces > airflow/torque > free wake > wind field > off.")};
    UFont* Font = GEngine->GetSmallFont();
    float MaxWidth = 1.f, TextHeight = 0.f;
    for (const FString& Line : Lines)
    {
        float Width = 0.f;
        Canvas->StrLen(Font, Line, Width, TextHeight);
        MaxWidth = FMath::Max(MaxWidth, Width);
    }
    const float Scale = FMath::Min(1.f, (Canvas->SizeX - 48.f) / MaxWidth);
    const float Row = FMath::Max(16.f, TextHeight * Scale + 3.f);
    const float Top = Canvas->SizeY - Row * Lines.Num() - 24.f;
    FCanvasTileItem Backdrop(FVector2D(12.f, Top - 8.f),
        FVector2D(FMath::Min(MaxWidth * Scale + 24.f, Canvas->SizeX - 24.f), Row * Lines.Num() + 16.f),
        FLinearColor(.012f, .018f, .025f, .88f));
    Backdrop.BlendMode = SE_BLEND_Translucent;
    Canvas->DrawItem(Backdrop);
    for (int32 I = 0; I < Lines.Num(); ++I)
    {
        FCanvasTextItem Text(FVector2D(24.f, Top + I * Row), FText::FromString(Lines[I]), Font, FLinearColor::White);
        Text.Scale = FVector2D(Scale, Scale);
        Text.EnableShadow(FLinearColor::Black);
        Canvas->DrawItem(Text);
    }
}

void ABorn2FlapFlightPawn::CheckFlightTest()
{
    if (bHandlingTest)
    {
        const double Bank = FMath::Abs(Body->GetComponentRotation().Roll);
        if (TestTime >= 23 && TestTime < 25) TestLeftRecovery = FMath::Max(TestLeftRecovery, Bank);
        if (TestTime >= 43 && TestTime < 45) TestRightRecovery = FMath::Max(TestRightRecovery, Bank);
        if (TestTime >= 45 && !bTestFinished)
        {
            bTestFinished = true;
            const bool Pass = bHealthy && bFlying && GetAltitude() > 2 && MathFailures == 0 && SafetyResets == 0 &&
                              TestLeftRecovery < 12 && TestRightRecovery < 12;
            UE_LOG(LogTemp, Display, TEXT("HandlingTest %s recoveredBank=(%.2f,%.2f) altitude=%.2f speed=%.2f safety=%d mathFailures=%d"),
                   Pass ? TEXT("PASS") : TEXT("FAIL"), TestLeftRecovery, TestRightRecovery, GetAltitude(), GetSpeed(), SafetyResets, MathFailures);
            FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 1);
        }
        return;
    }
    if (bRavenFlightTest)
    {
        if (TestTime > 2 && TestTime < 3)
            bTestIdle = bHealthy && !bFlying && GetAltitude() < .2 && GetSpeed() < .2;
        if (TestTime > 4)
        {
            TestFlapMin = FMath::Min(TestFlapMin, double(LeftFlap));
            TestFlapMax = FMath::Max(TestFlapMax, double(LeftFlap));
        }
        if (TestTime >= 10 && !bTestFinished)
        {
            bTestFinished = true;
            const auto* Mode = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
            const bool Pass = Mode && Mode->IsNatureLevel() && bHealthy && bTestIdle && bFlying &&
                              GetAltitude() > 1 && GetSpeed() > 5 && TestFlapMax - TestFlapMin > 30 &&
                              SafetyResets == 0 && MathFailures == 0;
            UE_LOG(LogTemp, Display,
                   TEXT("RavenFlightTest %s healthy=%d idle=%d flying=%d altitude=%.2f speed=%.2f flapTravel=%.2f safety=%d mathFailures=%d"),
                   Pass ? TEXT("PASS") : TEXT("FAIL"), bHealthy, bTestIdle, bFlying, GetAltitude(), GetSpeed(),
                   TestFlapMax - TestFlapMin, SafetyResets, MathFailures);
            FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 1);
        }
        return;
    }
    TestPeakSpeed = FMath::Max(TestPeakSpeed, double(GetSpeed()));
    TestPeakAltitude = FMath::Max(TestPeakAltitude, double(GetAltitude()));
    if (TestTime > 2 && TestTime < 3)
        bTestIdle = !bFlying && GetAltitude() < .2 && GetSpeed() < .2;
    if (TestTime > 11.8 && TestTime < 12)
        TestPoweredAltitude = GetAltitude();
    if (TestTime > 14.8 && TestTime < 15)
        TestGlideAltitude = GetAltitude();
    if (TestTime > 13 && TestTime < 14)
        TestGlideWingDiff = FMath::Max(TestGlideWingDiff, double(FMath::Abs(LeftFlap - RightFlap)));
    if (TestTime > 36.3 && TestTime < 37)
        TestRollWingDiff = FMath::Max(TestRollWingDiff, double(FMath::Abs(LeftFlap - RightFlap)));
    if (TestTime > 29.8 && TestTime < 30)
        TestBoostAltitude = GetAltitude();
    if (TestTime > 25.8 && TestTime < 26)
    {
        TestBeforePullSpeed = GetSpeed();
        TestBeforePullHeight = GetAltitude();
    }
    if (TestTime > 27.8 && TestTime < 28)
    {
        TestPullSpeed = GetSpeed();
        TestPullHeight = GetAltitude();
    }
    if (TestTime > 20 && TestTime < 30)
    {
        TestFlapMin = FMath::Min(TestFlapMin, double(LeftFlap));
        TestFlapMax = FMath::Max(TestFlapMax, double(LeftFlap));
    }
    if (TestTime > 31.8 && TestTime < 32)
        TestBeforeTurnYaw = Body->GetComponentRotation().Yaw;
    if (TestTime >= 32 && TestTime < 38)
    {
        const double Yaw = Body->GetComponentRotation().Yaw;
        TestTurnTravel += FMath::FindDeltaAngleDegrees(TestBeforeTurnYaw,Yaw);
        TestBeforeTurnYaw = Yaw;
    }
    if (TestTime > 37 && TestTime < 38)
        bTestTurn = TestTurnTravel > 20;
    // Stronger powered climb needs a longer unpowered descent before landing.
    if (TestTime > 94 && TestTime < 95)
        bTestLand = !bFlying && GetAltitude() < .3 && GetSpeed() < .3;
    if (TestTime > 97 && TestTime < 98)
    {
        // ResetFlight returns to the selected launch point, which is far from
        // world origin on authored maps such as Murex's runway head.
        const FVector ExpectedSpawn = POIs.IsValidIndex(SelectedPoi)
            ? POIs[SelectedPoi].Position : FVector::ZeroVector;
        bTestReset = !bFlying && (Body->GetComponentLocation() - ExpectedSpawn).Size2D() < 100 && GetAltitude() < .3;
    }
    if (TestTime > 108 && TestTime < 109)
        bTestSecondFlight = bFlying && GetAltitude() > 1 && GetSpeed() > 5;
    if (bSoakTest && TestTime >= 180 && !bTestFinished)
    {
        bTestFinished = true;
        const bool Pass = bHealthy && bFlying && SafetyResets == 0 && MathFailures == 0 && GetAltitude() > 2 &&
                          TestPeakSpeed < 25 && TestPeakAltitude < 250 && TestFlapMax - TestFlapMin > 30;
        UE_LOG(LogTemp, Display,
               TEXT("FlightSoakTest %s seconds=%.2f altitude=%.2f speed=%.2f peakAltitude=%.2f peakSpeed=%.2f "
                    "safety=%d mathFailures=%d"),
               Pass ? TEXT("PASS") : TEXT("FAIL"), TestTime, GetAltitude(), GetSpeed(), TestPeakAltitude, TestPeakSpeed,
               SafetyResets, MathFailures);
        FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 1);
    }
    if (!bSoakTest && TestTime >= 110 && !bTestFinished)
    {
        bTestFinished = true;
        const bool Pass = bHealthy && SafetyResets == 0 && MathFailures == 0 && bTestIdle && bTestTurn && bTestLand &&
                          bTestReset && bTestSecondFlight && TestPoweredAltitude > 2 &&
                          TestGlideAltitude < TestPoweredAltitude - .5 && TestBoostAltitude > TestGlideAltitude + 2 &&
                          TestFlapMax - TestFlapMin > 30 && TestPeakSpeed < 25 &&
                          TestPullSpeed < TestBeforePullSpeed - .3 && TestPullHeight > TestBeforePullHeight + .5 &&
                          TestGlideWingDiff > .5 && TestRollWingDiff > 3;
        UE_LOG(
            LogTemp, Display,
            TEXT("FlightTest %s seconds=%.2f idle=%d turn=%d land=%d reset=%d relaunch=%d poweredAlt=%.3f "
                 "coastAlt=%.3f boostAlt=%.3f flapTravel=%.2f peakSpeed=%.3f peakAltitude=%.3f safety=%d "
                 "mathFailures=%d pullSpeed=(%.2f,%.2f) pullHeight=(%.2f,%.2f) glideWingDiff=%.2f rollWingDiff=%.2f"),
            Pass ? TEXT("PASS") : TEXT("FAIL"), TestTime, bTestIdle, bTestTurn, bTestLand, bTestReset,
            bTestSecondFlight, TestPoweredAltitude, TestGlideAltitude, TestBoostAltitude, TestFlapMax - TestFlapMin,
            TestPeakSpeed, TestPeakAltitude, SafetyResets, MathFailures, TestBeforePullSpeed, TestPullSpeed,
            TestBeforePullHeight, TestPullHeight, TestGlideWingDiff, TestRollWingDiff);
        FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 1);
    }
}
