#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "Math/Born2FlapMathBridge.h"
#include "Flight/Born2FlapPhysicsLoads.h"
#include "Flight/Born2FlapRavenMesh.h"
#include "Input/Born2FlapRcController.h"
#include "born2flap_rc_input.h"
#include "born2flap_desktop_input.h"
#include "Game/Born2FlapPoi.h"
#include "Born2FlapFlightPawn.generated.h"
class UBoxComponent;
class USphereComponent;
class UProceduralMeshComponent;
class UCapsuleComponent;
class UBorn2FlapWingMesh;
class UStaticMeshComponent;
class UInstancedStaticMeshComponent;
class UNiagaraComponent;
class UNiagaraSystem;
class UMaterialInterface;
class USceneComponent;
class USpringArmComponent;
class UCameraComponent;
class UBorn2FlapAudioSynth;
class ABorn2FlapAvatar;
class ABorn2FlapWindLeaves;
class IInputProcessor;
class ABorn2FlapPoiBeacon;
// Live-tuning surface the hangar edits: servo, battery and the exposed
// controller knobs. Legacy entries mirror B2F_TuningConfig; airfoil biases
// use the additive math API so older DLL layouts remain readable.
enum class ETuningField : uint8
{
    ServoSpeed, StallTorque, Backdrive, BatteryVoltage, BatteryResistance, BatteryCapacity,
    BatteryCRating, BatteryBurstCRating,
    FlapBaseFreq, TailElevatorAngle, GlideAngle, StrokeFerocity, AileronScale, ElevatorScale,
    FlapCentre, VerticalMountAngle, ReturnFerocity, YawScale, StrokeSkew, ReturnSkew,
    ShapeMix, ThrottleThrustShapeMix, ThrottleThrustExpo, AileronSkewMix,
    ThrottleSkewRateMix, AileronSkewRateMix, ElevatorFerocityMix,
    LeftWingCamberBias, RightWingCamberBias,
    ShoulderLeverArm, HandWingLeverArm, WristSpringSoftness,
    GearboxFlapAmplitude, GearboxFlapDihedral, GearboxElevonAngle,
    GearboxMotor, GearboxGearRatio,
    TailAileronMix, TailElevatorMix, TailRudderMix,
    PhaseShift, BackStrokeScale, BackCentre, BackAileronScale,
    Count
};
// RC channels drive the native actuators. All forces and moments are aerodynamic.
UCLASS()
class BORN2FLAP_API ABorn2FlapFlightPawn : public APawn
{
    GENERATED_BODY()
  public:
    ABorn2FlapFlightPawn();
    virtual ~ABorn2FlapFlightPawn() override;
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;
    void ToggleGroundView();   // F6: focus toggle — bird vs on-foot pilot
    void ToggleFpvView();      // V: perspective toggle — 1st vs 3rd person
    void SyncCameraState();
    // Cycle the single mobile "perspective" button: BIRD-3RD → BIRD-1ST → PILOT-3RD → PILOT-1ST.
    void CycleCamera();
    // Cinematic framing: cut to the pilot (3rd person) when the throw wind-up or
    // a handcatch begins, then restore the previous focus when the bird launches.
    // Manual camera toggles cancel the pending restore.
    void AutoFramePilot();
    void RestoreAutoFrame();
    bool IsFpvAirView() const { return bFpvAirView; }
    FString GetCameraLabel() const;
    // Corner-toast window for follow switches: the HUD shows "AUTO CAMERA" /
    // "STATIC CAMERA" while the world time is below the end stamp (announced
    // on K toggles, J resets and the smart view-cone release).
    double GetFollowToastEnd() const { return FollowToastEnd; }
    bool IsFollowToastAuto() const { return bFollowToastAuto; }
    // Brain telemetry flavour of the toast: text + fade alpha (0 when silent).
    FString GetCameraToastText() const;
    float GetCameraToastAlpha() const;
    // RMB-zoom amount corner toast: "ZOOM 4.5x" while its announce window is
    // open (RMB press, wheel steps, MMB reset), empty when silent.
    FString GetZoomToastText() const;
    float GetZoomToastAlpha() const;
    double GetZoomToastEnd() const { return ZoomToastEnd; }
    // Marked-respawn corner toast: "RESPAWN POINT SET" while its announce
    // window is open (Alt+R), empty when silent.
    FString GetEntryToastText() const;
    float GetEntryToastAlpha() const;
    void SelectBirdModel(int32 Index);
    int32 GetBirdModel() const { return BirdModel; }
    int32 GetAvatarPerson() const { return AvatarPerson; }
    void SetAvatarPerson(int32 Index);
    bool IsAvatarEnabled() const { return bAvatarEnabled; }
    void SetAvatarEnabled(bool bEnabled);
    float GetTuning(ETuningField Field) const;
    void SetTuning(ETuningField Field, float Value);
    int32 DefaultBirdModel() const;
    // The articulated kestrel (7) flies the common kestrel (2) aerodynamics: the
    // wrist spring is a passive visual/kinematic joint on top of the same model.
    // The Dune ornithopter (10) flies the four-wing dragonfly model (physics id 7),
    // two wing pairs (front + back) on four distinct mount points, no tail.
    int32 PhysicsBirdModel() const { return (BirdModel==5 || BirdModel==7 || BirdModel==8 || BirdModel==9 || BirdModel==12) ? 2 : (BirdModel==10) ? 7 : (BirdModel==11) ? 8 : BirdModel; }
    bool IsPterosaur() const { return BirdModel==5; }
    UFUNCTION(BlueprintCallable, Category="Wing")
    void SetWingPaint(UTexture2D* Texture);
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Wing")
    TObjectPtr<UTexture2D> WingPaint;    FVector GetMouseGains() const { return MouseGains; }
    void SetMouseGain(int32 Axis, float Gain);
    float GetControlExpo() const { return ControlExpo; }
    void SetControlExpo(float Value) { if(FMath::IsFinite(Value)) ControlExpo=FMath::Clamp(Value,0.f,1.f); }
    // Solver accuracy/effort knobs (Newton tolerance, iteration budget, rate).
    // Tolerance is the residual max-abs norm in physical units (1e-7 maximum,
    // 1e-5 balanced, 1e-3 fast). Rate is the implicit-solve step frequency.
    double GetSolverTolerance() const { return SolverTolerance; }
    void SetSolverTolerance(double Value) { if (FMath::IsFinite(Value)) { SolverTolerance = FMath::Clamp(Value, 1e-7, 1e-3); ApplyTuning(); } }
    int32 GetSolverMaxIterations() const { return SolverMaxIterations; }
    void SetSolverMaxIterations(int32 Value) { SolverMaxIterations = FMath::Clamp(Value, 2, 40); ApplyTuning(); }
    int32 GetSolverRateHz() const { return SolverRateHz; }
    void SetSolverRateHz(int32 Value) { SolverRateHz = FMath::Clamp(Value, 30, 240); }
    // Free-wake resolution, decoupled from the main solver rate. ShedHz is the
    // vortex-loop emission rate (60 baseline, 30 coarse, 15 very coarse);
    // Lifespan is the seconds a loop survives before age truncation.
    double GetWakeShedHz() const { return WakeShedHz; }
    void SetWakeShedHz(double Value) { if (FMath::IsFinite(Value)) { WakeShedHz = FMath::Clamp(Value, 15.0, 60.0); ApplyTuning(); } }
    double GetWakeLifespanSeconds() const { return WakeLifespanSeconds; }
    void SetWakeLifespanSeconds(double Value) { if (FMath::IsFinite(Value)) { WakeLifespanSeconds = FMath::Clamp(Value, 0.05, 10.0); ApplyTuning(); } }
    // Unsteady aero fidelity tier (0 steady · 1 unsteady circulation+LEV · 2 full).
    int32 GetAeroDetail() const { return AeroDetail; }
    void SetAeroDetail(int32 Value) { AeroDetail = FMath::Clamp(Value, 0, 2); ApplyTuning(); }
    // Free-wake fidelity tier (0 off · 1 coarse · 2 full).
    int32 GetWakeModel() const { return WakeModel; }
    void SetWakeModel(int32 Value) { WakeModel = FMath::Clamp(Value, 0, 2); ApplyTuning(); }
    // Spanwise aero strip resolution (4..16). Fewer strips cut the dominant
    // per-strip aero cost roughly linearly; inboard strips are kept root→tip.
    int32 GetStripResolution() const { return StripResolution; }
    void SetStripResolution(int32 Value) { StripResolution = FMath::Clamp(Value, 4, 16); ApplyTuning(); }
    // Flight-safety reset amount: 0 = off, 1 = very low (acro-friendly), 2 = normal.
    float GetFlightSafety() const { return FlightSafety; }
    void SetFlightSafety(float Value) { if(FMath::IsFinite(Value)) FlightSafety=FMath::Clamp(Value,0.f,2.f); }
    // Wingbeat-only audio level (0..4, default 1). Scales just the "wing" voice
    // of the aero-audio synth so the flap can cut through wind/surf/music.
    float GetWingbeatVolume() const { return WingbeatVolume; }
    void SetWingbeatVolume(float Value) { if(FMath::IsFinite(Value)) WingbeatVolume=FMath::Clamp(Value,0.f,4.f); }
    float GetFootstepVolume() const { return FootstepVolume; }
    void SetFootstepVolume(float Value);   // propagates to the avatar's footstep player
    // Replay shadow-doppelgängers: show past rounds flying alongside (default on).
    bool GetReplaySpiritsEnabled() const { return bReplaySpirits; }
    void SetReplaySpiritsEnabled(bool bOn);
    // Aerobatic trick toasts ("Handcatch!", "Looping!", ...) shown on the HUD
    // hint banner. One master toggle in settings gates all of them (default on).
    bool GetTrickToastsEnabled() const { return bShowTrickToasts; }
    void SetTrickToastsEnabled(bool bOn) { bShowTrickToasts = bOn; }
    // Delete all saved replay-spirit recordings for the current level.
    void DeleteReplaySpirits();
    // World time of the most recent wing contact (ground/object). The race gates
    // use this to require a clean (no-bump) pass.
    double GetLastWingTouchTime() const { return LastWingTouchTime; }
    void OpenFlightSettings();
    void CloseFlightSettings();
    bool IsFlightSettingsOpen() const { return bBrainSettingsOpen; }
    // Touch hook: the HUD "THROW" overlay button hand-launches a grounded bird.
    // Safe to call while airborne — LaunchFlight() no-ops unless perched/grounded.
    void RequestHandLaunch();
    // In-flight SPACE is the handcatch: pressing it while the bird is flying
    // back to the pilot, inside the reach window, snatches the bird out of the
    // air (catch animation + "Handcatch!" reward). This replaced the old
    // mid-air pickup, which teleported a flying bird into the hand and folded
    // its wings — the "space resets the wing position" behaviour.
    bool TryHandcatch();
    bool IsInHandcatchWindow() const;
    // Reward toast ("Handcatch!"): text shown on the HUD hint banner for
    // Duration seconds. The banner pops in fast and fades out over the last
    // half second of the window — GetRewardAlpha() returns the 0..1 envelope.
    void AnnounceReward(const FString& Text, float Duration);
    FString GetRewardText() const;
    float GetRewardAlpha() const;
    // Optional shortcut: pick the grounded ornithopter up into the pilot's hand
    // (carry while walking/standing), or set it back down. The carried bird turns
    // with the pilot's gaze, which also sets the throw trajectory.
    void PickupOrnithopter();
    // Charged throw: press SPACE to wind up (charge 0..1), release to throw.
    // Longer hold = stronger launch. Start/Finish drive the wind-up and release.
    void StartThrowCharge();
    void FinishThrowCharge();
    // Re-anchors the throw aim to the captured view direction at charge start:
    // the direction selection must begin exactly where the player is looking.
    void AlignThrowAimToLook(const FRotator& Look);
    void GetThrowAim(float& OutYaw, float& OutPitch) const;
    FVector GetThrowOrigin() const;
    bool IsFlying() const { return bFlying; }
    bool IsHealthy() const { return bHealthy; }
    // F7 "remove all UI" toggle: collapses the cockpit/radio overlays.
    bool IsUIHidden() const { return bHideUI; }
    void ToggleUIHidden() { bHideUI = !bHideUI; }
    float GetAltitude() const;
    float GetSpeed() const;
    float GetEffort() const { return Throttle; }
    float GetBattery() const { return BatterySoc; }
    float GetClimbRate() const;
    // Actual flap frequency measured from the servo reversal (Hz; 0 while gliding).
    float GetWingbeatHz() const { return (float)MeasuredWingbeatHz; }
    // Commanded flap cadence from the mixer (Hz; servo-capped, 0 while gliding).
    // This is the SET frequency the pilot controls with throttle + the mouse
    // wheel, so the HUD shows the real setpoint rather than only the measured rate.
    float GetFlapHz() const { return (float)FlapHz; }
    // The atmospheric wind (m/s, Unreal world axes) the bird currently feels —
    // the unsheltered field, so the cockpit reads the true wind even at rest.
    FVector GetWind() const { return CurrentWind; }
    // The bird's world yaw (degrees) — the nose direction the wind compass reads against.
    float GetHeadingDeg() const { return GetActorRotation().Yaw; }
    FVector GetRcSticks() const { return FVector(RollInput, PitchInput, YawInput); }
    // Mouse-only control command (virtual stick), for the F9 stream overlay.
    FVector2D GetMouseControl() const { return FVector2D(float(Desktop.rawMouseX), float(Desktop.rawMouseY)); }
    FVector2D GetWingAngles() const { return FVector2D(LeftFlap, RightFlap); }
    float GetSpeedModifier() const { return float(Desktop.speedModifier); }
    float GetPhaseModifier() const { return float(Desktop.phaseModifier); }
    bool IsThrottleCoupled() const { return bCoupledThrottle; }
    void ToggleThrottleMode() { bCoupledThrottle = !bCoupledThrottle; }
    // BIRD-tab knobs (further bird tuning): direct setters mirroring the
    // existing toggle/getter, so the settings surface can bind sliders/toggles.
    void SetThrottleCoupled(bool bOn) { bCoupledThrottle = bOn; }
    void SetSpeedModifier(float Value) { if (FMath::IsFinite(Value)) Desktop.speedModifier = FMath::Clamp((double)Value, 0.0, 1.0); }
    void SetPhaseModifier(float Value) { if (FMath::IsFinite(Value)) Desktop.phaseModifier = FMath::Clamp((double)Value, 0.0, 1.0); }
    float GetFpvCameraAngle() const { return FpvCameraAngleDeg; }
    void SetFpvCameraAngle(float Deg) { if (FMath::IsFinite(Deg)) FpvCameraAngleDeg = FMath::Clamp(Deg, -45.f, 45.f); }
    // Camera motion-blur amount (0..1); 0 disables the pass. Applied to the
    // flight, chase and FPV cameras with their fixed per-view strength ratios.
    void  SetMotionBlurAmount(float Amount);
    float GetMotionBlurAmount() const { return MotionBlurAmount; }
    bool GetFreeLookInvert() const { return bFreeLookInvert; }
    void SetFreeLookInvert(bool bOn) { bFreeLookInvert = bOn; }
    // Mobile twin-stick layout (see UpdateTouchGestures' virtual-stick block).
    bool  GetMobileInvertPitch() const { return bMobileInvertPitch; }
    void  SetMobileInvertPitch(bool bOn) { bMobileInvertPitch = bOn; }
    bool  GetMobileInvertRoll() const { return bMobileInvertRoll; }
    void  SetMobileInvertRoll(bool bOn) { bMobileInvertRoll = bOn; }
    bool  GetMobileInvertYaw() const { return bMobileInvertYaw; }
    void  SetMobileInvertYaw(bool bOn) { bMobileInvertYaw = bOn; }
    int32 GetMobileThrottleStick() const { return MobileThrottleStick; }
    void  SetMobileThrottleStick(int32 Side) { MobileThrottleStick = (Side == 1) ? 1 : 0; }
    int32 GetMobileRollStick() const { return MobileRollStick; }
    void  SetMobileRollStick(int32 Side) { MobileRollStick = (Side == 1) ? 1 : 0; }
    // Airframe mass (kg) and longitudinal centre-of-gravity offset (mm, + = aft).
    // These are physical body properties, not firmware knobs: weight drives
    // Chaos' body mass, CG shifts the centre of mass fore/aft. The usable CG
    // travel scales with the craft's total length (rounded to whole cm).
    float GetBodyMassKg() const { return BodyMassKg; }
    void SetBodyMassKg(float Kg) { if (FMath::IsFinite(Kg)) { BodyMassKg = FMath::Clamp(Kg, 0.01f, 2.0f); ApplyBodyMass(); } }
    // Total nose-to-tail length of the current silhouette (cm).
    float GetCraftLengthCm() const
    {
        switch (BirdModel)
        {
        case 2:  return 58.3f;   // common kestrel: nose +15.7 -> tail -42.6 (0.55 scale)
        case 4:  return 58.3f;   // kestrel light: same silhouette as the common kestrel
        case 7:  return 58.3f;   // articulated common kestrel: same silhouette as the common kestrel
        case 8:  return 58.3f;   // gearbox kestrel: same silhouette as the common kestrel
        case 9:  return 58.3f;   // gearbox + articulation kestrel: same silhouette
        case 1:  return 144.f;   // prototype: beak +59 -> tail plate -85
        case 5:  return 150.f;  // pterosaur: extended crest and counterweighted bill
        case 3:  return 90.f;    // neon turtle: nose +43 -> hind-fin tip -46
        case 6:  return 95.f;    // aether manta: nose +17 -> tail tip -78 (SVG fuselage+tail membrane)
        case 11: return 210.f;   // arthurdactylus: giant 4.5 m gearbox ornithopter
        case 12: return 918.f;   // ravenstone airframe: man-carrying ~10.8 m span (8.5× source, nose +30 -> tail fan -78)
        default: return 182.f;   // ravencrow: beak +70 -> tail tip -112
        }
    }
    // Half-range of the CG slider in cm — ±10% of the craft length, whole cm.
    // The forward-swept pterosaur (model 11) needs longer travel to reach its
    // neck base (far forward of the wing root) for pitch stability.
    float GetCgRangeCm() const
    {
        const float Frac = (BirdModel == 11) ? 0.22f : 0.10f;
        return FMath::Max(1.f, FMath::RoundToFloat(GetCraftLengthCm() * Frac));
    }
    float GetCgRangeMm() const { return GetCgRangeCm() * 10.f; }
    float GetCgOffsetMm() const { return CgOffsetMm; }
    void SetCgOffsetMm(float Mm) { if (FMath::IsFinite(Mm)) { CgOffsetMm = FMath::Clamp(Mm, -GetCgRangeMm(), GetCgRangeMm()); ApplyBodyMass(); } }
    // Persist the current flight/tuning preferences to Config (called by the
    // integrated FLIGHT DESK page when the menu closes).
    void SaveFlightPreferences();
    FString GetFlightStatus() const;
    const FBorn2FlapRcController *GetRcController() const { return RcController.Get(); }
    // Mutable accessor for the semantic (Brain/umghaml) control panel to drive
    // device selection / calibration / button learning.
    FBorn2FlapRcController *GetRcControllerMutable() { return RcController.Get(); }
    // Points of interest: named reset/launch points supplied by the GameMode.
    // The start point is chosen in the level-select menu (?PoiKey=) and read once
    // at spawn; it is no longer cycled or shown as beacons in the world.
    int32 GetSelectedPoi() const { return SelectedPoi; }
    int32 GetPoiCount() const { return POIs.Num(); }
    const TArray<FBorn2FlapPoi>& GetPOIs() const { return POIs; }
    // Mobile throttle lever (bottom-zero, latched). The HUD lever writes the
    // latched value; Tick reads it as the throttle channel.
    void SetLatchedThrottle(float Value) { LatchedThrottle = Value < 0.f ? 0.f : (Value > 1.f ? 1.f : Value); }
    float GetLatchedThrottle() const { return LatchedThrottle; }
    // Teleport to a point of interest from the F8 overlay (resets flight state).
    void SelectPoi(int32 Index);
    // Re-read the GameMode's authoritative POI list (a scenario switch may have
    // added/removed the scenario launch point) and adopt its resolved start index.
    void RefreshPois();
    // F8 "points of interest" overlay (lightweight in-flight teleport selector).
    void OpenPoiOverlay();
    void ClosePoiOverlay();
    bool IsPoiOverlayOpen() const { return bBrainPoiOpen; }
    // Bird's-eye map overview (opened from the in-game menu). A top-down camera
    // frames the loaded world with each POI marked; clicking the terrain selects
    // a spot (then fly there / set as reset via the Ruby panel), which lists POIs
    // to jump between.
    void OpenMapView();
    void CloseMapView();
    bool IsMapViewOpen() const { return bMapViewOpen; }
    void MapSelectPoi(int32 Index);
    void MapRelocateTo(const FVector& WorldPos);
    // Fly the bird to the map's selected position (and re-enter flight).
    void MapFlyToSelection();
    // Mark the map's selected position as the new reset/respawn entry point.
    void MapSetResetAtSelection();
    bool HasMapSelection() const { return bMapSelectionValid; }
    int32 GetMapFocusPoi() const { return MapFocusPoi; }

  private:
    UPROPERTY(VisibleAnywhere) TObjectPtr<UBoxComponent> Body;
    UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> VisualRoot;
    UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> LeftShoulder;
    UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> RightShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> PrototypeRoot;
    UPROPERTY() TObjectPtr<USceneComponent> RavenRoot;
    UPROPERTY() TObjectPtr<USceneComponent> MembraneRoot;
    UPROPERTY() TObjectPtr<USceneComponent> MembraneLeftShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> MembraneRightShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> RavenLeftShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> RavenRightShoulder;
    // Tail fans pivot here so the tail-elevator trim is visible in the bird.
    UPROPERTY() TObjectPtr<USceneComponent> RavenTailPivot;
    UPROPERTY() TObjectPtr<USceneComponent> MembraneTailPivot;
    UPROPERTY() TObjectPtr<USceneComponent> PterosaurRoot;
    UPROPERTY() TObjectPtr<USceneComponent> PterosaurLeftShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> PterosaurRightShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> PterosaurTailPivot;
    UPROPERTY() TObjectPtr<USceneComponent> TurtleRoot;
    UPROPERTY() TObjectPtr<USceneComponent> TurtleLeftShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> TurtleRightShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> TurtleTailPivot;
    UPROPERTY() TObjectPtr<USceneComponent> MantaRoot;
    UPROPERTY() TObjectPtr<USceneComponent> MantaLeftShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> MantaRightShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> MantaTailPivot;
    // Articulated common kestrel (model 7): a kestrel silhouette whose wing is
    // split at the wrist into an inner arm wing + outer hand wing, hinged on a
    // spring-loaded joint. The wrist hinges are children of the flap shoulders.
    UPROPERTY() TObjectPtr<USceneComponent> ArticulatedKestrelRoot;
    UPROPERTY() TObjectPtr<USceneComponent> ArticulatedKestrelLeftShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> ArticulatedKestrelRightShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> ArticulatedKestrelTailPivot;
    UPROPERTY() TObjectPtr<USceneComponent> ArticulatedKestrelLeftWrist;
    UPROPERTY() TObjectPtr<USceneComponent> ArticulatedKestrelRightWrist;
    // Gearbox kestrel (model 8): a kestrel silhouette whose one-piece wing is
    // driven by a simple gearbox — fixed flap amplitude + fixed stroke centre
    // (dihedral), set only in the flight desk — and whose tail is split into two
    // long elevons on micro servos (±45° dihedral / anhedral).
    UPROPERTY() TObjectPtr<USceneComponent> GearboxKestrelRoot;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxKestrelLeftShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxKestrelRightShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxKestrelTailPivot;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxKestrelLeftTailV;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxKestrelRightTailV;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxKestrelLeftElevon;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxKestrelRightElevon;
    // Gearbox + articulation kestrel (model 9): the gearbox kestrel's fuselage +
    // split-elevon tail, but each wing is split at the wrist into an inner arm
    // wing + a spring-folded outer hand wing (the model-7 articulated hinge on
    // the model-8 one-motor drive).
    UPROPERTY() TObjectPtr<USceneComponent> GearboxArticulatedRoot;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxArticulatedLeftShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxArticulatedRightShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxArticulatedTailPivot;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxArticulatedLeftTailV;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxArticulatedRightTailV;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxArticulatedLeftWrist;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxArticulatedRightWrist;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxArticulatedLeftElevon;
    UPROPERTY() TObjectPtr<USceneComponent> GearboxArticulatedRightElevon;
    // Dune ornithopter (model 10): a four-wing helicopter-dragonfly — two wing
    // pairs (front + back) on four distinct mount points, no tail, each wing a
    // long narrow tapered membrane. The front pair mounts forward (+x) back-
    // swept; the back pair mounts aft (-x) forward-swept, counter-rotating.
    UPROPERTY() TObjectPtr<USceneComponent> DuneRoot;
    UPROPERTY() TObjectPtr<USceneComponent> DuneFrontLeftShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> DuneFrontRightShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> DuneBackLeftShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> DuneBackRightShoulder;
    // Arthurdactylus (model 11): a giant 4.5 m forward-swept gearbox ornithopter.
    // Two flapping shoulders drive the broad forward-swept wings; a servo-yawed
    // neck turns the head; two servo legs provide weight-shift pitch/roll.
    UPROPERTY() TObjectPtr<USceneComponent> ArthurRoot;
    UPROPERTY() TObjectPtr<USceneComponent> ArthurLeftShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> ArthurRightShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> ArthurNeckPivot;
    UPROPERTY() TObjectPtr<USceneComponent> ArthurLeftLeg;
    UPROPERTY() TObjectPtr<USceneComponent> ArthurRightLeg;
    // The Arthur wing membrane's procedural mesh + its undeformed geometry, bent
    // every frame by the leg-driven reflex (inboard trailing edge). This is the
    // reflex "tail" — not a separate flap surface. (Raw pointers, like MantaTailMesh,
    // so BuildArthur can receive UProceduralMeshComponent** out-params.)
    UPROPERTY() UProceduralMeshComponent* ArthurLeftWing = nullptr;
    UPROPERTY() UProceduralMeshComponent* ArthurRightWing = nullptr;
    FMantaTailMeshData ArthurLeftWingData;
    FMantaTailMeshData ArthurRightWingData;
    TArray<float> ArthurLeftWingWeight;   // per-vertex reflex weight (matches Data.Positions)
    TArray<float> ArthurRightWingWeight;
    // Arm foam pads (leading-edge spar) — procedural meshes + undeformed geometry,
    // bent/twisted each frame with the wing membrane's aeroelastic shape (no leg
    // reflex term, since the arm foam rides the leading edge the legs don't move).
    UPROPERTY() UProceduralMeshComponent* ArthurLeftArmFoam = nullptr;
    UPROPERTY() UProceduralMeshComponent* ArthurRightArmFoam = nullptr;
    FMantaTailMeshData ArthurLeftArmFoamData;
    FMantaTailMeshData ArthurRightArmFoamData;
    float ArthurReflexLiftCm = 18.f;      // static inboard TE rise baked into the base geometry
    // Ravenstone experimental airframe (model 12): the ribbed membrane ornithopter
    // from the Ravenstone works hangar — a wooden-spar fuselage, one pair of
    // cambered/swept membrane wings on flapping shoulders, and a ruddervator tail.
    UPROPERTY() TObjectPtr<USceneComponent> RavenstoneRoot;
    UPROPERTY() TObjectPtr<USceneComponent> RavenstoneLeftShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> RavenstoneRightShoulder;
    UPROPERTY() TObjectPtr<USceneComponent> RavenstoneTailPivot;
    // Chained whip segments of the manta tail (root -> tip), driven per-frame.
    UPROPERTY() TArray<TObjectPtr<USceneComponent>> MantaTailSegments;
    // Flexible tail: the procedural membrane mesh plus its undeformed geometry,
    // bent every frame by the physics first-bend-mode state (q + mode shape).
    UPROPERTY() UProceduralMeshComponent* MantaTailMesh = nullptr;
    FMantaTailMeshData MantaTailMeshData;
    TArray<double> MantaTailBendStations;
    TArray<double> MantaTailBendShape;
    TArray<double> MantaTailBendSlope;     // dφ/dξ per station (section tilt = q·φ')
    TArray<double> MantaTailBendSlope2Int; // cumulative ∫₀ˢ φ'² dξ per station (arc-length shortening)
    bool bMantaTailShapeCached = false;
    UPROPERTY(VisibleAnywhere) TObjectPtr<USpringArmComponent> CameraBoom;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UCameraComponent> Camera;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> SkyDome;
    // Sparse wind motes: a few tiny particles advected by the atmospheric wind so
    // the invisible current becomes perceivable as drifting specks in the air.
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> WindMotes;
    TArray<FVector> MotePositions;
    TArray<float> MoteScales;
    TArray<float> MoteSpeed;
    FRandomStream MoteRandom{13011};
    // Wingtip water-touch splash: expanding translucent rings on the surface
    // (M_RainSplash on a world-space plane pool) + a brief Niagara mist burst
    // (NS_SurfSpray). Detected in SweepWingColliders by crossing the animated
    // water height from AShiomoriWaterDirector.
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> WaterRipples;
    TArray<FVector> WaterRipplePos;
    TArray<float> WaterRippleAge;
    int32 WaterRippleCursor = 0;
    UPROPERTY() TObjectPtr<UNiagaraComponent> WaterSplashFX;
    float WaterSplashTimeLeft = 0.f;
    TMap<USceneComponent*, float> WingWaterDepthPrev;
    // Splash droplet pool: billboarded plane sprites with M_SurfDroplet — the
    // water mirror of the sand-burst simulation (ballistic grains, gravity,
    // fade-out). Fired on every wing-touch and on the splashdown.
    struct FWaterDropletState
    {
        FVector Pos = FVector::ZeroVector, Vel = FVector::ZeroVector;
        float Life = 0.f, LifeMax = 1.f, Scale = 1.f;
    };
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> WaterDroplets;
    TArray<FWaterDropletState> WaterDropletPool;
    int32 WaterDropletCursor = 0;
    // Waterborne: a full splashdown on the ocean. Control locks, the bird bobs
    // at the surface and then slowly sinks; no auto-reset — R recovers.
    bool bWaterborne = false;
    float WaterborneTime = 0.f;
    float WaterSinkDepth = 0.f;
    float WaterSplashAccum = 0.f;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UBorn2FlapAudioSynth> AudioSynth;
    UPROPERTY() TObjectPtr<UCameraComponent> GroundCamera;
    UPROPERTY() TObjectPtr<UCameraComponent> FpvCamera;
    UPROPERTY() TObjectPtr<UCameraComponent> ActorCamera;
    FVector GroundAnchor = FVector::ZeroVector, LastLanding = FVector::ZeroVector;
    FRotator GroundGaze = FRotator::ZeroRotator;
    bool bGroundView = false, bFpvAirView = false, bCameraGrounded = false, bGroundGazeReady = false;
    // Canonical camera axes: focus (bird vs pilot) and distance (1st vs 3rd).
    // bGroundView / bFpvAirView / bThirdPersonActor are derived in SyncCameraState().
    bool bFocusActor = false, bFirstPerson = false, bThirdPersonActor = false;
    // Bird's-eye map overview: a dedicated top-down view blended over the normal
    // camera. MapBlend animates the transition (0 = normal, 1 = top-down).
    bool bMapViewOpen = false;
    float MapBlend = 0.f;
    float MapBlendTarget = 0.f;
    FVector MapCenter = FVector::ZeroVector;   // world XY the map camera orbits around
    float MapHeight = 60000.f;                 // orbit distance (cm) from pivot to camera
    float MapYaw = 0.f;                        // yaw around the orbit pivot
    float MapPitch = -90.f;                    // elevation: -90 = top-down, -12 = shallow
    int32 MapFocusPoi = -1;                    // POI the map centres on, -1 = bird/free
    FVector MapTeleportPos = FVector::ZeroVector;
    FRotator MapTeleportRot = FRotator::ZeroRotator;
    bool bMapTeleportPending = false;
    TArray<TWeakObjectPtr<ABorn2FlapPoiBeacon>> MapBeacons;
    // Click-to-select state: the map places a highlight marker (the "pilot" is
    // the live bird below, marked by MapBirdMarker) and waits for an action.
    FVector MapSelectedPos = FVector::ZeroVector;
    bool bMapSelectionValid = false;
    TWeakObjectPtr<ABorn2FlapPoiBeacon> MapBirdMarker;
    TWeakObjectPtr<ABorn2FlapPoiBeacon> MapSelectionMarker;
    // Desktop mouse navigation: left-drag pans, wheel zooms, right-drag
    // spins (yaw), middle-drag orbits like first-person mouse-look.
    bool bMapMouseDown = false;
    bool bMapMouseDragged = false;
    FVector2D MapMousePrev = FVector2D::ZeroVector;
    bool bMapRightMouseDown = false;
    FVector2D MapRightMousePrev = FVector2D::ZeroVector;
    bool bMapMiddleMouseDown = false;
    FVector2D MapMiddleMousePrev = FVector2D::ZeroVector;
    void ComputeMapView(float Dt, FMinimalViewInfo& Out);
    void TickMapView(float Dt);
    void SpawnMapBeacons();
    void ClearMapBeacons();
    void SpawnMapMarkers();
    void ClearMapMarkers();
    void MapSelectPosition(const FVector& WorldPos);
    void UpdateMapMouseNavigation(float Dt, APlayerController* PC);
    // AutoFramePilot() remembers the pre-throw focus so RestoreAutoFrame() can
    // return the camera to the player's chosen view once the bird launches.
    bool bAutoFramed = false;
    bool bAutoFramePrevFocus = false, bAutoFramePrevFirst = false;
    // The visible on-foot pilot. Spawned once; follows the ground anchor, walks
    // with the observer, hides in first-person ground view, and throws the bird.
    UPROPERTY() TObjectPtr<ABorn2FlapAvatar> Avatar;
    int32 AvatarPerson = 0;
    bool bAvatarEnabled = true;
    bool bBirdHeld = false;
    // Bird picked up and carried in one hand while walking/standing. Carrying
    // keeps locomotion live (unlike the throw wind-up, which freezes the pilot);
    // the carried bird rotates with the pilot's gaze, which sets the trajectory.
    bool bBirdCarried = false;
    // Facing captured when the bird is picked up. While carried the pilot keeps
    // this base + the actor-orbit offset (MMB-drag), instead of re-anchoring to
    // the hand-held bird (which would chase its own hand and spin).
    float CarryBaseYaw = 0.f;
    // Facing captured when the throw wind-up starts (or the bird is picked up).
    // During the wind-up the pilot keeps aiming around this base + ActorOrbitYaw,
    // since the hand-held bird makes the anchor→bird direction degenerate.
    float ThrowBaseYaw = 0.f;
    // Charged throw state: hold SPACE to wind up (ThrowCharge 0..1), release to
    // throw. PendingThrowCharge is what LaunchFlight actually reads at release.
    float ThrowCharge = 0.f;
    float PendingThrowCharge = 0.f;
    bool bThrowCharging = false;
    // Absolute throw direction (degrees, world space), locked while the bird is
    // in hand for the throw. While SPACE is held, plain mouse (no MMB) steers
    // this direction and MMB orbits the camera WITHOUT touching it — the two
    // modes are fully independent.
    float ThrowAimYaw = 0.f;
    float ThrowAimPitch = 0.f;
    // Handcatch window (cm / cm / m/s): the bird must be this close to the
    // pilot's head, within this vertical band, and flying no faster than this
    // for SPACE to catch it out of the air.
    float HandCatchRadius = 320.f;
    float HandCatchMaxDeltaZ = 150.f;
    float HandCatchMaxSpeed = 12.f;
    // Reward toast: text + start/expiry (WorldTime) driven by the HUD hint
    // banner. The HUD fades the banner via GetRewardAlpha() over the last
    // 0.5 s of the window; the text itself clears at expiry.
    FString RewardText;
    double RewardStart = 0.0;
    double RewardUntil = 0.0;
    // Aerobatics registry: accumulated rotation about the body's lateral axis
    // (loop) and forward axis (barrel roll), plus dwell timers that reset the
    // accumulators when the rotation stalls or reverses. One shared cooldown
    // spaces the toasts so a combo reads as separate calls.
    double TrickAccumPitch = 0.0;
    double TrickAccumRoll = 0.0;
    double TrickPitchDwell = 0.0;
    double TrickRollDwell = 0.0;
    double TrickCooldownUntil = 0.0;
    double TrickInvertedTimer = 0.0;
    double TrickSkimTimer = 0.0;
    void TickAerobatics(float Dt);
    FVector PrevAvatarFeet = FVector::ZeroVector;
    double CameraTime = 0, GroundSettleTime = 0;
    // True once the pilot has walked away from the auto-anchor beside the bird:
    // a later throw then launches from the pilot's position and gaze instead of
    // the bird's resting spot. Cleared when the bird lands (RememberLanding).
    bool bPilotWalked = false;
    // True while the bird is in a thrown flight awaiting its landing: only then
    // does the observer teleport to the landing spot (UpdateLandingCamera). A
    // bird that merely settles on the ground (placed at spawn or nudged by wind)
    // must not trigger that teleport.
    bool bThrown = false;
    // Ground interaction (pilot walk + look), active while the middle mouse
    // button is held and the bird is grounded. Chase-orbit offsets rotate the
    // spring arm around the bird; ground free-look offsets detach the ground
    // camera from its auto-aim so the pilot can look away from the bird.
    float ChaseOrbitYaw = 0.f, ChaseOrbitPitch = -12.f;
    // Vertical offset of the chase spring arm above the bird (Page Up/Down),
    // in cm, applied on top of the base boom height. Raises/lowers the lens
    // without changing its pitch/angle.
    float CameraHeightOffset = 0.f;
    float GroundLookYaw = 0.f, GroundLookPitch = 0.f;
    // In the actor-follow (3rd person pilot) view MMB-drag ORBITS the camera
    // around the pilot (the pilot no longer rotates with it — A/D turns the
    // pilot). While bAutoFollowBird is on, the offsets are relative to the
    // aim at the bird (yaw AND pitch); when the follow is off they are the
    // absolute orbit yaw/pitch. The wheel only dollies the arm (zoom) — close
    // enough switches to first person, scrolling out returns to third.
    float ActorOrbitYaw = 0.f;
    float ActorOrbitPitch = 0.f;
    float ActorArmLength = 240.f;
    // Pilot-centric auto-follow: the default pilot camera tracks the bird in
    // yaw AND pitch. K toggles it off (free camera), J resets it on, and
    // rotating the camera so the bird leaves the view cone disables it
    // automatically (the "smart" release).
    bool bAutoFollowBird = true;
    // Corner toast announce window (world seconds) and the announced state.
    double FollowToastEnd = 0.0;
    bool bFollowToastAuto = true;
    // RMB-zoom corner toast: announce window (world seconds) + rendered text.
    double ZoomToastEnd = 0.0;
    FString ZoomToastText;
    // Marked-respawn corner toast (Alt+R feedback).
    double EntryToastEnd = 0.0;
    FString EntryToastText;
    // Alt+R marks the bird's current pose as the reset entry point; while
    // valid, ResetFlight teleports back here instead of the selected POI.
    // The mark survives resets (repeat attempts from the same spot) until
    // re-marked or the level changes.
    FVector MarkedRespawnPos = FVector::ZeroVector;
    FRotator MarkedRespawnRot = FRotator::ZeroRotator;
    bool bMarkedRespawnValid = false;
    void MarkResetEntryPoint();
    // Prepend/refresh the selectable "last reset location" POI (the Alt+R mark)
    // at the top of the POI list so the F8/map lists surface the marked spot.
    void UpsertRespawnPoi();
    // The on-foot pilot's own facing, turned by A/D while walking. Kept
    // separate from the camera so MMB orbits the camera around the pilot
    // instead of reorienting the pilot. Invalidated on every landing so the
    // pilot re-faces the bird; seeded on the first walk step.
    float PilotFacingYaw = 0.f;
    bool bPilotFacingValid = false;
    // Smoothed head-look pitch (degrees, up positive) fed to the avatar by the
    // K-follow mode; decays to zero when the follow is off.
    float AvatarHeadPitch = 0.f;
    // True while the walk/look mode (MMB held) is active this tick — mirrored
    // for UpdateAvatarState so the avatar faces PilotFacingYaw while walking.
    bool bWalkModeActive = false;
    // RMB temporary zoom + aim: holding the right mouse button snaps the
    // camera to the bird and zooms in; releasing restores the saved view.
    struct FB2FViewSnapshot
    {
        float ChaseOrbitYaw = 0.f, ChaseOrbitPitch = -12.f, ChaseArmLength = 480.f;
        float GroundZoom = 1.f, GroundLookYaw = 0.f, GroundLookPitch = 0.f;
        float ActorOrbitYaw = 0.f, ActorOrbitPitch = 0.f, ActorArmLength = 240.f;
        bool bAutoFollowBird = true;
        bool bActorZoomFirstPerson = false;
    };
    FB2FViewSnapshot RmbViewSnapshot;
    bool bRmbZoom = false;
    // RMB zoom lens factor: scroll-wheel adjustable in 2..10 while the RMB is
    // held; a middle click resets it to RmbZoomDefault.
    static constexpr float RmbZoomDefault = 4.f;
    float RmbZoomFactor = RmbZoomDefault;
    // Animated RMB lens blend: 0 = unzoomed view, 1 = fully zoomed. Rises on
    // RMB press and falls on release over ~0.5 s scaled by the chosen factor.
    float RmbZoomBlend = 0.f;
    // FPV head-turn yaw (Z/X keys). Volatile — J resets it, it is not persisted.
    float FpvCameraYawDeg = 0.f;
    void SaveViewSnapshot();
    void RestoreViewSnapshot();
    // Open the RMB-zoom corner toast with the current lens factor (3 s window).
    void AnnounceZoom();
    // J: restore the current view's orientation/zoom to its default follow.
    void ResetCameraView();
    // K: toggle the pilot-centric auto-follow of the bird.
    void ToggleAutoFollow();
    // Rotate the pilot-centric camera (ground free-look / actor orbit) by the
    // given deltas, turning auto-follow off when the bird leaves the view.
    void ApplyPilotOrbit(float DeltaYaw, float DeltaPitch);
    // Over-the-shoulder pilot rig pose (position + look rotation) for the
    // current orbit offsets / follow state.
    void ComputePilotOrbit(FVector& OutPos, FRotator& OutRot) const;
    bool IsBirdOutOfView(const FRotator& CamRotation, const FVector& CamPosition) const;
    // Non-follow pilot cameras: once the thrown bird leaves the view cone,
    // gently swing the lens back onto it (user-friendly static framing).
    void ReCenterOnThrownBird(float Dt);
    // True when the actor's first-person was entered by wheel-zoom (so the next
    // wheel-out returns to third person instead of doing the ground lens zoom).
    bool bActorZoomFirstPerson = false;
    // Scroll-wheel zoom (MMB held). GroundZoom scales the ground lens FOV;
    // ChaseArmLength dollies the chase spring arm (auto-FPV when close enough).
    float GroundZoom = 1.f;
    float ChaseArmLength = 480.f;
    // Click-vs-drag latch for the middle mouse button: a clean click (press +
    // release with no mouse move or scroll) snaps the chase orbit + zoom back
    // to default, while a drag leaves the orbit/zoom where the player parked it.
    bool bMmbOrbitDragged = false;
    // Invert the ground free-look mouse (an accessibility/comfort option in the
    // GENERAL SETTINGS). Only the detached ground-perspective free-look honours
    // it — chase orbit and flight controls keep their own conventions.
    bool bFreeLookInvert = false;
    // Mobile twin-stick layout: which stick is throttle / roll (0 left · 1
    // right), and whether touch pitch is inverted. Pitch lives on the non-
    // throttle stick, yaw on the non-roll stick (see the virtual-stick block).
    bool bMobileInvertPitch = false;
    bool bMobileInvertRoll  = false;
    bool bMobileInvertYaw   = false;
    int32 MobileThrottleStick = 0;   // Mode-2 default: throttle + yaw on left
    int32 MobileRollStick = 1;       // Mode-2 default: pitch + roll on right
    float LatchedThrottle = 0.f;     // bottom-zero throttle lever (holds on release)
    // Fixed FPV camera angle (degrees, pitch offset from the body). Adjustable
    // in flight (Q/E) and persisted; the FPV lens stays at this fixed tilt.
    float FpvCameraAngleDeg = 0.f;
    // Motion-blur amount (0..1) applied to all cameras at spawn. Persisted via
    // [Graphics] MotionBlur; the settings menu drives SetMotionBlurAmount live.
    float MotionBlurAmount = 0.5f;
    void RememberLanding(FVector Position);
    void UpdateLandingCamera(float Dt);
    // Move the ground observer (pilot) across the terrain, blocked by geometry.
    void MoveWalker(const FVector& Delta);
    bool CheckFlightCameras();
    void SpawnAvatar();
    void UpdateAvatarState(float Dt);
    // When the avatar is enabled, the throw is shown as "holding the bird":
    // attach the bird to the pilot's hands during the wind-up, then release and
    // launch at the natural throw moment. Disabled avatar -> instant launch.
    bool HoldBird();
    void ReleaseBird();
    // Preview the charged throw's ballistic arc (wind-aware) while the player
    // holds SPACE — a lightweight "simulate before you throw" aiming aid.
    void DrawThrowPreview(float Charge, const FVector& Origin, float Yaw, float Pitch);
    TUniquePtr<FBorn2FlapMathBridge> MathBridge;
    TUniquePtr<FBorn2FlapRcController> RcController;
    double Accumulator = 0, LogTime = 0, WorldTime = 0;
    double LastMechanicalPower = 0, LastPhaseError = 0, LastKGainMod = 1;
    float PrevLeftFlap = 0;
    bool bFlapRising = false;        // flap velocity sign for top-of-stroke detection
    double LastStrokeTopTime = -1.0; // world-time of last flap top (period measurement)
    double MeasuredWingbeatHz = 0.0; // actual flap frequency measured from the servo
    double FlapHz = 0.0;             // commanded flap cadence from the mixer (servo-capped)
    double WingForceLp = 0.0;        // low-passed total |strip force| for force-driven audio
    born2flap::DesktopInput Desktop;
    float ControlExpo=.65f;
    double SolverTolerance = 1e-5;   // Newton residual norm threshold (physical units)
    int32 SolverMaxIterations = 15;  // Newton iteration budget
    int32 SolverRateHz =
#if PLATFORM_ANDROID || PLATFORM_IOS
        60;                          // mobile default: keep the coupled solve cheap
#else
        120;                         // desktop default: refined flight feel
#endif
    double WakeShedHz = 60.0;        // vortex-loop emission rate [Hz]
    double WakeLifespanSeconds = 1.0; // seconds a loop survives before age truncation
    int32 AeroDetail = 2;   // unsteady aero fidelity tier (0 steady · 1 unsteady · 2 full)
    int32 WakeModel = 2;    // free-wake fidelity tier (0 off · 1 coarse · 2 full)
    int32 StripResolution = 16; // spanwise aero strips (4..16), full resolution
    float WingbeatVolume=1.0f;   // wingbeat-only voice volume (0..4)
    float FootstepVolume=1.0f;   // on-foot pilot footsteps volume (0..1)
    float FlightSafety=1.0f;  // 0 off · 1 very low (acro) · 2 normal
    bool bReplaySpirits = true;   // show replay shadow-doppelgängers
    bool bShowTrickToasts = true; // aerobatic reward toasts (settings-gated)
    bool bCoupledThrottle = true;
    FVector MouseGains = FVector(1, -1, 1);
    int32 BirdModel = 0;
    float BodyMassKg = 0.065f;
    float CgOffsetMm = 0.f;
    double CgPitchMomentCorrection = 0;
    B2F_TuningConfig Tuning{};
    float LeftWingCamberBiasPercent = 0.25f;
    float RightWingCamberBiasPercent = 0.25f;
    void ApplyTuning();
    void ApplyBodyMass();
    // Brain (UMGHAML) path: when the Ruby Brain is the live authoring host the
    // native panel actors are not spawned — these flags stand in for their open
    // state so IsPoiOverlayOpen/IsFlightSettingsOpen still read correctly for
    // telemetry and the F8/Esc toggle handlers.
    bool bBrainPoiOpen = false;
    bool bBrainSettingsOpen = false;
    void BuildRavenCrow();
    // Articulated common kestrel wrist-spring solver: computes the passive
    // downward articulation of each outer hand wing from the flap (servo) position
    // and the aerodynamic load on the outer wing, then applies it to the wrist
    // hinges. Only runs for model 7; a no-op for every other silhouette.
    void UpdateArticulatedWings(float Dt);
    void UpdateMantaTailBend(double Q);
    void SweepWingColliders(float Dt);
    // Fire a one-shot sand/dust burst through the wind-leaves system (landing,
    // wing-touch). Lazily caches the world actor on first use.
    void EmitSandBurst(const FVector& WorldPos, float Strength);
    // Wingtip water contact: expanding ripple rings + droplet burst + a short
    // Niagara mist burst.
    void EmitWaterSplash(const FVector& WorldPos, float Strength);
    void UpdateWaterRipples(float DeltaSeconds);
    void EmitWaterDroplets(const FVector& WorldPos, float Strength);
    void UpdateWaterDroplets(float DeltaSeconds);
    void EnterWaterborne();
    TWeakObjectPtr<ABorn2FlapWindLeaves> WindLeavesActor;
    // F5 GPU ribbon overlay helpers (see DrawVectorOverlay view 3/4): lazily
    // build the additive unlit vertex-colour material + the procedural mesh
    // component they render through.
    UMaterialInterface* EnsureDebugRibbonMaterial();
    UProceduralMeshComponent* EnsureDebugRibbonMesh();
    TMap<USceneComponent*, FVector> WingSweepPrev;
    double LastWingTouchTime = -1e30;
    bool bWingTouching = false;
    bool bLoadingFlightPreferences = false;
    void SaveTuningPreference(ETuningField Field);
    void LoadFlightPreferences();
    float Throttle = 0, RollInput = 0, YawInput = 0, PitchInput = 0, LeftFlap = 0, RightFlap = 0, BatterySoc = 1;
    float ArthurHeadYawDeg = 0.f;   // smoothed head-yaw (neck servo) target/state
    float BackLeftFlap = 0, BackRightFlap = 0;   // Dune back-pair flap (phase-shifted by the quad-wing firmware)
    // Articulated common kestrel wrist-spring state (model 7 only). The hinge
    // axis is parallel to the centreline (roll about the forward X axis); the
    // reserved yaw is the hook for future birds with a deviating axis.
    static constexpr float ArticulatedWristAxisYawDeg = 0.0f;      // 0 = parallel to centreline
    static constexpr float ArticulatedFlapAmplitudeDeg = 40.0f;    // reference stroke for the spring linkage
    // Wrist-hinge mechanism knobs (flight-desk tunable, articulated kestrel
    // model 7 only). Shoulder lever arm = pushrod throw at the shoulder; 0 = the
    // fold engages exactly at the horizontal, + longer = engages ABOVE horizontal
    // and folds deeper, - shorter = engages below horizontal. Hand-wing lever arm
    // = wrist crank radius (shorter amplifies the fold, inverse); spring softness
    // = how easily the aero load pushes the hand wing back toward straight (also
    // scales the push/pull bias).
    float ArticulatedShoulderLeverArmMm = 0.0f;    // shoulder lever [mm], -20..+50; 0 = engage at horizontal
    float ArticulatedHandWingLeverArmMm = 17.5f;   // hand-wing lever [mm], 5..50; shorter = deeper fold
    float ArticulatedWristSpringSoftness = 50.0f;  // spring softness [%], 50 → 0.15 N·m/rad
    float LeftWristArticulationDeg = 0.f;    // live per-wing articulation (0 = straight, + = drooped)
    float RightWristArticulationDeg = 0.f;
    float PrevArticulatedFlapL = 0.f;        // last flap for the spring push/pull bias
    float PrevArticulatedFlapR = 0.f;
    // Gearbox kestrel (model 8) mechanism knobs (flight-desk tunable). The
    // gearbox drives both wings at a FIXED amplitude and FIXED stroke centre
    // (dihedral) — neither changes in flight, only in the flight desk. The split
    // elevon tail V-angle is also a flight-desk setting (+45° dihedral tail,
    // roll opposes yaw; -45° anhedral tail, proverse roll-yaw coupling).
    float GearboxFlapAmplitudeDeg = 35.0f;   // gearbox stroke amplitude [deg], 5..70
    float GearboxFlapDihedralDeg = 0.0f;     // gearbox stroke centre (dihedral) [deg], -20..+20
    float GearboxElevonAngleDeg = 0.0f;      // split-elevon V-angle [deg], -45..+45 (+dihedral/-anhedral)
    int32 GearboxMotorIndex = 1;             // outrunner preset index (see GMotorPresets in cpp)
    float GearboxGearRatioValue = 8.0f;      // reduction ratio (crank = rotor / ratio), 2..20
    // Split-elevon V-tail mixer weights (signed -100..100). Aileron (roll) and
    // rudder (yaw) feed the elevon differential, elevator (pitch) the common
    // incidence. Independent of the wing authority scales.
    float TailAileronMixValue = 40.0f;
    float TailElevatorMixValue = 55.0f;
    float TailRudderMixValue = 100.0f;
    double GearboxFlapPhase = 0.0;           // local gearbox oscillator phase [rad]
    void UpdateGearboxKestrel(float Dt);     // fixed-amplitude/dihedral flap + elevon drive (models 8, 9)
    void UpdateArthur(float Dt);             // head-yaw neck servo + leg weight-shift (model 11)
    // Deform the Arthur wing membrane's reflex (inboard trailing edge) by a total
    // reflex Z [cm] — the leg servos drive this each frame so the hind edge
    // follows leg pitch (common) and roll (differential). Rebuilds the section
    // positions/normals in place via UpdateMeshSection_LinearColor.
    void UpdateArthurWingReflex(UProceduralMeshComponent* Mesh, FMantaTailMeshData& Data,
                                const TArray<float>* Weight, float TotalReflexCm,
                                const B2F_WingSection* Shape);
    void ApplyPropulsion();                  // swap servo pair <-> gearbox crank on the math context
    void ApplyArticulation();                // enable the wrist fold + set its spring on the math context
    // Last flight-channel values, held while walking (MMB/ALT) so the bird
    // keeps its last throttle + stick attitude instead of snapping to neutral.
    // Not applied while an RC transmitter owns the sticks (live channels win).
    float LastThrottle = 0, LastRoll = 0, LastPitch = 0, LastYaw = 0;
    void DrawVectorOverlay(class UCanvas* Canvas, APlayerController* DebugController);
    FDelegateHandle VectorOverlayHandle;
    FString VectorLegend, VectorDetail, VectorTotals, VectorAverage, VectorFlow, VectorTail, VectorBody, VectorPitch;
    FVector SmoothedStripStats[2]{}; // world vertical lift, forward airflow, body roll moment
    bool bStripStatsValid = false;
    double YawTestBankIntegral = 0, YawTestDuration = 0, YawTestStartHeading = 0;
    double TurnTestPreviousYaw = 0, TurnTestHeading = 0, TurnTestEarlyTravelM = 0;
    double YawTestStartBank = 0, YawTestEarlyBank = 0;
    int32 VectorView = 0; // F5: off, forces, airflow/torque, free wake (loops + induced velocity)
    bool bFlying = false, bHealthy = false, bVectors = false, bReturning = false;
    // GPU Niagara wake (F5 free-wake view). The system asset is assigned in the
    // editor (a .uasset cannot be created from code). When set, the component
    // activates in view 3 and receives the live loop count + wake origin; the
    // full per-loop corner stream needs a Niagara Data Channel (.uasset) or the
    // (absent from this engine) array function library — the remaining editor step.
    UPROPERTY(EditAnywhere, Category = "Debug") TObjectPtr<UNiagaraSystem> WakeNiagaraSystem;
    UPROPERTY(Transient) TObjectPtr<UNiagaraComponent> WakeNiagaraComp;
    // F5 GPU ribbon overlay: translucent additive vertex-coloured procedural
    // mesh replacing the per-line DrawDebugLine immediate-mode path for the
    // wind-field (view 4) and free-wake (view 3) views. One batched draw call
    // renders semi-transparent 3D bands/quads instead of hundreds of debug
    // lines — the "better shader, GPU-accelerated" visualisation.
    UPROPERTY(Transient) TObjectPtr<UProceduralMeshComponent> DebugRibbonMesh;
    UPROPERTY(Transient) TObjectPtr<UMaterialInterface> DebugRibbonMaterial;
    // Mesh Partition terrain cooks its collision bodies asynchronously at
    // runtime; until a blocking surface exists below the spawn the bird is
    // held (gravity off, velocities zeroed) so it cannot fall through the
    // world during the first seconds of a level.
    bool bTerrainWait = false;
    float TerrainWaitElapsed = 0.f;
    void MaybeStartTerrainWait();
    void TickTerrainWait(float DeltaTime);
    bool bHideUI = false;
    // Touch hand-launch gate: re-arms when the throttle stick returns near
    // centre so a grounded bird can be thrown by pushing the left stick up.
    bool bTouchLaunchPrimed = true;
    // Mobile multi-touch gestures (see UpdateTouchGestures). Single-finger drag
    // rotates the view; a two-finger same-direction drag strafes, a symmetric
    // pinch walks forward/back (spread = closer), and a pivot (one finger still,
    // one moving) walks in the moving finger's direction. Positions are
    // normalized viewport coordinates (0..1).
    bool GestureTracked[2] = { false, false };
    FVector2D GesturePrev[2];
    float GestureViewYaw = 0.f, GestureViewPitch = 0.f;
    float GestureWalkForward = 0.f, GestureWalkStrafe = 0.f;
    float GesturePinchZoom = 0.f;   // two-finger pinch → camera zoom (normalized)
    // Latched walk: after a pan/zoom/pinch/pivot walk gesture the pilot keeps
    // walking in the commanded direction; the drag length sets walk-vs-run speed.
    FVector GestureWalkLatchedDir = FVector::ZeroVector;   // horizontal unit dir
    float   GestureWalkLatchedSpeed = 0.f;                 // cm/s
    void UpdateTouchGestures(float Dt, class APlayerController* PC);
    // Map-mode touch: pan (one-finger or two-finger drag), pinch zoom, and tap
    // to relocate. Reuses GestureTracked/GesturePrev while the map view is open
    // (the flight gesture handler is gated off there).
    FVector2D MapTouchStart[2];
    bool MapTouchDragged[2] = { false, false };
    void UpdateMapTouch(float Dt, class APlayerController* PC);
    // Raw F8/Esc capture. An input pre-processor (registered in BeginPlay) sees
    // every key-down before FInputModeGameAndUI routes keyboard away from
    // PlayerInput while the flight-desk panel is open; Tick consumes its flags.
    TSharedPtr<IInputProcessor> PanelKeyProcessor;
    TArray<FBorn2FlapPoi> POIs;
    int32 SelectedPoi = 0;
    FVector AeroForce = FVector::ZeroVector, AeroMoment = FVector::ZeroVector;
    TUniquePtr<FBorn2FlapPhysicsLoads> PhysicsLoads;
    TArray<FBorn2FlapPhysicsLoad> SubstepLoads;
    FVector CurrentWind = FVector::ZeroVector;
    int32 SafetyResets = 0, MathFailures = 0, BoundaryReturns = 0;
    // Dry roll inertia (kg·m²) cached from the backend so a carried bird —
    // whose Chaos inertia tensor reads zero with simulation off — still
    // presents a valid positive value to the firmware step.
    double DryRollInertiaKgM2 = 0.001;
    // The integration test uses the actual pawn/controller/Chaos path.
    bool bFlightTest = false, bSoakTest = false, bRavenFlightTest = false, bTestResetSent = false, bTestFinished = false;
    double TestTime = 0, TestPeakSpeed = 0, TestPeakAltitude = 0;
    int32 TailAngleTestSamples = 0;
    int32 CgTestSamples = 0;
    double PitchTestPeak = 0, PitchTestIntegral = 0, PitchTestDuration = 0;
    FQuat LastMathRotation = FQuat::Identity;
    bool bHaveMathRotation = false;
    double MathProfileSeconds = 0;
    int32 MathProfileSteps = 0, MathProfileFrames = 0;
    FVector RollTestBaseline = FVector::ZeroVector;
    double RollTestPeakRate = 0;
    double RollTestTorqueSumX = 0;
    double RollTestMomentSumX = 0;
    int32 RollTestMathSteps = 0;
    double TestPoweredAltitude = 0, TestGlideAltitude = 0, TestBoostAltitude = 0;
    double TestBeforePullSpeed = 0, TestPullSpeed = 0, TestBeforePullHeight = 0, TestPullHeight = 0;
    double TestFlapMin = 80, TestFlapMax = -80;
    double TestGlideWingDiff = 0, TestRollWingDiff = 0;
    double TestBeforeTurnYaw = 0;
    double TestTurnTravel = 0;
    bool bTestIdle = false, bTestTurn = false, bTestLand = false, bTestReset = false, bTestSecondFlight = false;
    void BuildGeometry();
    void ResetFlight(bool bSafety = false);
    void LaunchFlight();
    UFUNCTION()
    void OnBodyHit(UPrimitiveComponent *HitComponent, AActor *OtherActor, UPrimitiveComponent *OtherComponent,
                   FVector NormalImpulse, const FHitResult &Hit);
    bool StepMath(float DeltaSeconds);
    void UpdateAeroAudio(float DeltaSeconds);
    void UpdateWindMotes(float DeltaSeconds);
    void CheckFlightTest();
    bool bHandlingTest = false;
    double TestLeftRecovery = 0, TestRightRecovery = 0;
    bool bDesktopInputTest = false, bDesktopTestPass = true;
    double DesktopTestTime = 0;
    int32 DesktopTestStage = -1;
    void CheckDesktopInputTest(float DeltaSeconds);

    // -B2FThrowAnimTest: simulates a grounded SPACE press/release and verifies
    // the pilot's throw animation actually plays (held bird rides the animated
    // hands through the wind-up before the release at 30% of the clip).
    bool bThrowAnimTest = false;
    double ThrowAnimTestTime = 0;
    void CheckThrowAnimTest(float DeltaSeconds);
    bool bSawHeld = false, bSawThrowing = false, bSawWindup = false;
    FVector ThrowAnimStartPos = FVector::ZeroVector;
    FVector WindupStartPos = FVector::ZeroVector;
    double ThrowAnimStartTime = 0;
    float MaxHandTravel = 0.f, ReleaseDelay = -1.f, ThrowEndTime = -1.f;
    TSet<FName> SeenAnimNames;
};