#include "Flight/Born2FlapFlightPawn.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/BoxComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "Game/Born2FlapGameMode.h"
#include "Game/Born2FlapPoiBeacon.h"
#include "UI/Born2FlapI18n.h"
#include "World/Born2FlapWeather.h"
#include "Kismet/GameplayStatics.h"
#include "InputCoreTypes.h"
#include "CollisionShape.h"

namespace
{
// Ground-observer eye height in cm (1.8 m). Shared by the landing anchor and the
// walker snap so the ground perspective always sits at a human eye line.
constexpr float GroundEyeHeightCm = 180.f;
}

void ABorn2FlapFlightPawn::RememberLanding(FVector Position)
{
    LastLanding=Position;
    bPilotWalked=false;
    // A fresh landing re-faces the pilot toward the bird (and the next walk
    // re-seeds PilotFacingYaw from that).
    bPilotFacingValid=false;
    const FVector Behind=FRotator(0,Body->GetComponentRotation().Yaw,0).Vector();
    GroundAnchor=Position-Behind*160;
    const auto* Mode=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    double Ground=Mode ? Mode->GroundHeight(GroundAnchor.X,GroundAnchor.Y) : 0;
    FHitResult Hit;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(GroundCameraAnchor),false,this);
    if(GetWorld()->LineTraceSingleByChannel(Hit,GroundAnchor+FVector(0,0,150),GroundAnchor-FVector(0,0,5000),ECC_Visibility,Query))
        Ground=Hit.ImpactPoint.Z;
    GroundAnchor.Z=Ground+GroundEyeHeightCm; // Eye-height observer (1.8 m) beside the latest landing.
    bGroundGazeReady=false;
    if(bGroundView)
        if(auto* PC=Cast<APlayerController>(GetController()); PC && PC->PlayerCameraManager)
            PC->PlayerCameraManager->SetGameCameraCutThisFrame();
    UE_LOG(LogTemp,Display,TEXT("FlightCamera landing=%s groundAnchor=%s"),*Position.ToString(),*GroundAnchor.ToString());
}
void ABorn2FlapFlightPawn::MoveWalker(const FVector& Delta)
{
    if (Delta.IsNearlyZero())
        return;
    bPilotWalked=true;
    UWorld* World = GetWorld();
    if (!World)
        return;
    const auto* Mode = Cast<ABorn2FlapGameMode>(World->GetAuthGameMode());
    // Horizontal capsule sweep so the pilot cannot walk through rocks/terrain.
    const FVector From = GroundAnchor;
    FVector To = GroundAnchor + Delta;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(GroundWalker), false, this);
    Query.AddIgnoredActor(this);
    const FCollisionShape Capsule = FCollisionShape::MakeCapsule(30.f, 90.f);
    FHitResult Hit;
    if (World->SweepSingleByChannel(Hit, From, To, FQuat::Identity, ECC_Visibility, Capsule, Query))
        To = From + Delta.GetSafeNormal() * FMath::Max(0.f, Hit.Distance - 1.f);
    // Snap to the terrain surface (mirrors RememberLanding's ground probe).
    double Ground = Mode ? Mode->GroundHeight(To.X, To.Y) : 0.0;
    FHitResult GHit;
    FCollisionQueryParams GQuery(SCENE_QUERY_STAT(GroundWalkerSnap), false, this);
    GQuery.AddIgnoredActor(this);
    if (World->LineTraceSingleByChannel(GHit, To + FVector(0, 0, 400), To - FVector(0, 0, 5000), ECC_Visibility, GQuery))
        // Never let the walker sink below the smooth analytic surface: the coarse
        // 2 m collision mesh dips under the rendered sand at fine-relief bulges and
        // at sand↔concrete / sand↔vegetation / shore seams. Objects ON the terrain
        // (platforms, rocks, plants) still raise the walker via the trace.
        Ground = FMath::Max(Ground, GHit.ImpactPoint.Z);
    To.Z = Ground + GroundEyeHeightCm;   // eye height (1.8 m)
    GroundAnchor = To;
    // The pilot walks alone: the bird stays exactly where it landed so the
    // player can circle and inspect it (e.g. where it came down at the sea).
}
void ABorn2FlapFlightPawn::UpdateLandingCamera(float Dt)
{
    bool Supported=false;
    if(GetSpeed()<1.5f)
    {
        FHitResult Hit;
        const FVector P=Body->GetComponentLocation();
        FCollisionQueryParams Query(SCENE_QUERY_STAT(BirdLandingSupport),false,this);
        Supported=GetWorld()->LineTraceSingleByChannel(Hit,P,P-FVector(0,0,22),ECC_Visibility,Query) && Hit.ImpactNormal.Z>.45;
    }
    GroundSettleTime=Supported ? GroundSettleTime+Dt : 0;
    if(GroundSettleTime>.3)
    {
        // Only a genuine thrown flight re-anchors the observer to the landing
        // spot. A bird that merely settles on the ground (placed at spawn or
        // nudged by wind) must not teleport the pilot around.
        if(bThrown)
        {
            if(!bCameraGrounded || FVector::DistSquared(LastLanding,Body->GetComponentLocation())>10000)
                RememberLanding(Body->GetComponentLocation());
            bThrown=false;   // consumed this throw's landing
        }
        bCameraGrounded=true;
        bFlying=false;
    }
    else if(!Supported) bCameraGrounded=false;
}
void ABorn2FlapFlightPawn::AutoFramePilot()
{
    // Cut to a third-person view of the pilot so the throw wind-up / catch arc
    // is actually visible, whatever view the player had chosen.
    if (bFocusActor && !bFirstPerson)
        return;   // already framing the pilot
    bAutoFramePrevFocus = bFocusActor;
    bAutoFramePrevFirst = bFirstPerson;
    bAutoFramed = true;
    bFocusActor = true;
    bFirstPerson = false;
    bActorZoomFirstPerson = false;
    SyncCameraState();
    if (auto* PC = Cast<APlayerController>(GetController()); PC && PC->PlayerCameraManager)
        PC->PlayerCameraManager->SetGameCameraCutThisFrame();
}
void ABorn2FlapFlightPawn::RestoreAutoFrame()
{
    if (!bAutoFramed)
        return;
    bAutoFramed = false;
    bFocusActor = bAutoFramePrevFocus;
    bFirstPerson = bAutoFramePrevFirst;
    SyncCameraState();
    if (auto* PC = Cast<APlayerController>(GetController()); PC && PC->PlayerCameraManager)
        PC->PlayerCameraManager->SetGameCameraCutThisFrame();
}
void ABorn2FlapFlightPawn::SyncCameraState()
{
    // Two orthogonal axes: focus (bird vs on-foot pilot) and distance
    // (first vs third person) expand into the four exclusive views.
    bFpvAirView       = !bFocusActor && bFirstPerson;   // onboard bird (1st)
    bGroundView       = bFocusActor && bFirstPerson;    // pilot's eyes   (1st)
    bThirdPersonActor = bFocusActor && !bFirstPerson;   // follow pilot   (3rd)
}
void ABorn2FlapFlightPawn::ToggleGroundView()
{
    // F6: switch focus between the bird and the on-foot pilot (actor).
    bAutoFramed = false;   // explicit user choice overrides the auto-frame
    bFocusActor = !bFocusActor;
    bActorZoomFirstPerson = false;
    SyncCameraState();
    bGroundGazeReady=false;
    if(auto* PC=Cast<APlayerController>(GetController())) { PC->SetViewTarget(this); if(PC->PlayerCameraManager) PC->PlayerCameraManager->SetGameCameraCutThisFrame(); }
    if(!bFlightTest && !bDesktopInputTest) SaveFlightPreferences();
}
void ABorn2FlapFlightPawn::ToggleFpvView()
{
    // V: switch between first- and third-person within the current focus.
    bAutoFramed = false;   // explicit user choice overrides the auto-frame
    bFirstPerson = !bFirstPerson;
    bActorZoomFirstPerson = false;
    SyncCameraState();
    if(auto* PC=Cast<APlayerController>(GetController()); PC && PC->PlayerCameraManager) PC->PlayerCameraManager->SetGameCameraCutThisFrame();
    if(!bFlightTest && !bDesktopInputTest) SaveFlightPreferences();
}
void ABorn2FlapFlightPawn::CycleCamera()
{
    // BIRD-3RD → BIRD-1ST → PILOT-3RD → PILOT-1ST. One affordance
    // for the mobile camera button; desktop uses the two toggles (V / F6).
    bAutoFramed = false;   // explicit user choice overrides the auto-frame
    if (!bFocusActor && !bFirstPerson)      { bFirstPerson = true;  }
    else if (!bFocusActor && bFirstPerson)  { bFocusActor = true; bFirstPerson = false; }
    else if (bFocusActor && !bFirstPerson)  { bFirstPerson = true;  }
    else                                    { bFocusActor = false; bFirstPerson = false; }
    SyncCameraState();
    bGroundGazeReady = false;
    if (auto* PC = Cast<APlayerController>(GetController()))
    {
        PC->SetViewTarget(this);
        if (PC->PlayerCameraManager) PC->PlayerCameraManager->SetGameCameraCutThisFrame();
    }
    if (!bFlightTest && !bDesktopInputTest) SaveFlightPreferences();
}
FString ABorn2FlapFlightPawn::GetCameraLabel() const
{
    return bGroundView        ? FString(TEXT("PILOT / 1ST PERSON")) + (bAutoFollowBird ? TEXT("  | FOLLOW") : TEXT("  | FREE"))
         : bFpvAirView        ? TEXT("BIRD / ONBOARD 1ST")
         : bThirdPersonActor  ? FString(TEXT("PILOT / 3RD PERSON")) + (bAutoFollowBird ? TEXT("  | FOLLOW") : TEXT("  | FREE"))
                              : TEXT("BIRD / FOLLOW 3RD");
}

FString ABorn2FlapFlightPawn::GetCameraToastText() const
{
    if (FollowToastEnd <= 0.0 || !GetWorld())
        return FString();
    if (GetWorld()->GetTimeSeconds() >= FollowToastEnd)
        return FString();
    return bFollowToastAuto ? FString(TEXT("AUTO CAMERA")) : FString(TEXT("STATIC CAMERA"));
}

float ABorn2FlapFlightPawn::GetCameraToastAlpha() const
{
    if (FollowToastEnd <= 0.0 || !GetWorld())
        return 0.f;
    return FMath::Clamp(float(FollowToastEnd - GetWorld()->GetTimeSeconds()) / 0.75f, 0.f, 1.f);
}

FString ABorn2FlapFlightPawn::GetZoomToastText() const
{
    if (ZoomToastEnd <= 0.0 || !GetWorld())
        return FString();
    if (GetWorld()->GetTimeSeconds() >= ZoomToastEnd)
        return FString();
    return ZoomToastText;
}

float ABorn2FlapFlightPawn::GetZoomToastAlpha() const
{
    if (ZoomToastEnd <= 0.0 || !GetWorld())
        return 0.f;
    return FMath::Clamp(float(ZoomToastEnd - GetWorld()->GetTimeSeconds()) / 0.75f, 0.f, 1.f);
}

void ABorn2FlapFlightPawn::AnnounceZoom()
{
    // Corner toast: show the live lens factor for ~3 s (fade in the last
    // 0.75 s) whenever the RMB zoom engages or its factor changes.
    if (!GetWorld())
        return;
    ZoomToastText = FString::Printf(TEXT("ZOOM %.1fx"), RmbZoomFactor);
    ZoomToastEnd = GetWorld()->GetTimeSeconds() + 3.0;
}

FString ABorn2FlapFlightPawn::GetEntryToastText() const
{
    if (EntryToastEnd <= 0.0 || !GetWorld())
        return FString();
    if (GetWorld()->GetTimeSeconds() >= EntryToastEnd)
        return FString();
    return EntryToastText;
}

float ABorn2FlapFlightPawn::GetEntryToastAlpha() const
{
    if (EntryToastEnd <= 0.0 || !GetWorld())
        return 0.f;
    return FMath::Clamp(float(EntryToastEnd - GetWorld()->GetTimeSeconds()) / 0.75f, 0.f, 1.f);
}

void ABorn2FlapFlightPawn::MarkResetEntryPoint()
{
    if (!Body)
        return;
    MarkedRespawnPos = Body->GetComponentLocation();
    MarkedRespawnRot = FRotator(0.f, Body->GetComponentRotation().Yaw, 0.f);
    bMarkedRespawnValid = true;
    // Surface the mark as a selectable "last reset location" POI at the top of
    // the F8/map list (the reset entry point becomes an ordinary POI choice).
    UpsertRespawnPoi();
    EntryToastText = TEXT("RESPAWN POINT SET");
    if (GetWorld())
        EntryToastEnd = GetWorld()->GetTimeSeconds() + 3.0;
    UE_LOG(LogTemp, Display, TEXT("RespawnEntryMarked %s yaw=%.1f"),
           *MarkedRespawnPos.ToString(), MarkedRespawnRot.Yaw);
}
void ABorn2FlapFlightPawn::CalcCamera(float Dt,FMinimalViewInfo& Out)
{
    auto* PC=Cast<APlayerController>(GetController());
    if(!PC || !PC->IsPaused()) CameraTime+=Dt;
    // RMB zoom is animated: the lens blend chases 1 while the RMB zoom is held
    // and eases back to 0 on release. Duration ~0.5 s at the default factor,
    // scaled by the chosen zoom level (deeper lenses ride a touch longer).
    const float RmbZoomBlendTarget = bRmbZoom ? 1.f : 0.f;
    const float RmbZoomBlendSeconds = 0.5f * FMath::Clamp(RmbZoomFactor / RmbZoomDefault, 0.5f, 2.f);
    RmbZoomBlend = FMath::FInterpConstantTo(RmbZoomBlend, RmbZoomBlendTarget, Dt, 1.f / FMath::Max(RmbZoomBlendSeconds, 0.05f));
    ReCenterOnThrownBird(Dt);
    if(bGroundView)
    {
        const FVector BirdPosition=Body->GetComponentLocation();
        // A held/carried bird sits in (or right by) the pilot's hand, so the
        // anchor→bird vector is a tiny hand-local vector that swings with the
        // avatar's own facing. Auto-aiming GroundGaze at it chases the pilot's
        // hand → the view spins and the throw launches in a random direction.
        // Freeze GroundGaze at its last stable aim while held/carried; the mouse
        // still re-aims via GroundLookYaw/Pitch during the throw wind-up.
        if(!bBirdHeld && !bBirdCarried)
        {
            if(bAutoFollowBird)
            {
                const FRotator Aim=(BirdPosition-GroundAnchor).Rotation();
                GroundGaze=bGroundGazeReady ? FMath::RInterpTo(GroundGaze,Aim,Dt,18.f) : Aim;
                bGroundGazeReady=true;
            }
            else if(!bGroundGazeReady)
            {
                // Follow was disabled before the gaze ever seeded: seed it from
                // the current aim so the frozen base is sane.
                GroundGaze=(BirdPosition-GroundAnchor).Rotation();
                bGroundGazeReady=true;
            }
            // Follow off: the gaze is frozen and the GroundLook offsets are
            // body-relative — an effectively free first-person camera.
        }
        else if(!bGroundGazeReady)
        {
            // First-person entered while already holding/carrying: seed the gaze
            // from the stable aim base so the view isn't stale/zero.
            const float SeedYaw = bBirdHeld ? ThrowBaseYaw : CarryBaseYaw;
            GroundGaze = FRotator(0.f, SeedYaw, 0.f);
            bGroundGazeReady = true;
        }
        auto Noise=[this](float Rate,float Seed) { return FMath::PerlinNoise1D(float(CameraTime)*Rate+Seed); };
        const FVector Drift(Noise(.8f,31)*1.1,Noise(.6f,93)*1.1,Noise(1.3f,17)*.5);
        const FRotator Tremor(Noise(2.2f,51)*.22,Noise(1.8f,12)*.28,Noise(.7f,85)*.15);
        // Follow ON: tracking gaze + free-look offsets. Follow OFF: the view
        // rides the pilot's own facing + head offsets (A/D turns the pilot).
        FRotator Gaze = bAutoFollowBird
            ? GroundGaze + FRotator(GroundLookPitch,GroundLookYaw,0)
            : FRotator(GroundLookPitch, PilotFacingYaw + GroundLookYaw, 0);
        // RMB held: temporarily aim straight at the bird and zoom the lens by
        // the wheel-tunable RMB factor; the snapshot restores the chosen view
        // on release. The aim + lens ride the animated RmbZoomBlend, so the
        // press/release transition is a quick ease instead of a hard snap.
        const FRotator RmbGaze = (BirdPosition - GroundAnchor).Rotation();
        const float RmbZoomLens = 1.f / FMath::Max(RmbZoomFactor, 1.f);
        Gaze = FMath::Lerp(Gaze, RmbGaze, RmbZoomBlend);
        const float Zoom = FMath::Lerp(GroundZoom, RmbZoomLens, RmbZoomBlend);
        GroundCamera->SetWorldLocationAndRotation(GroundAnchor+Drift,Gaze+Tremor);
        const float Distance=FVector::Distance(BirdPosition,GroundAnchor);
        const float Fov=FMath::Clamp(75.f/(1.f+Distance/5000.f),28.f,75.f) * Zoom;
        // While the RMB blend animates (in or out) the lens follows it exactly;
        // wheel steps land instantly once the zoom is fully engaged. The slow
        // interp keeps easing only the passive distance auto-FOV.
        if (RmbZoomBlend > 0.005f)
            GroundCamera->SetFieldOfView(FMath::Clamp(Fov,1.2f,120.f));
        else
            GroundCamera->SetFieldOfView(FMath::FInterpTo(GroundCamera->FieldOfView,FMath::Clamp(Fov,6.f,120.f),Dt,2.f));
        GroundCamera->GetCameraView(Dt,Out);
    }
    else if(bFpvAirView)
    {
        // Mounted to the rigid body: all real banking and pitching reaches the lens.
        FpvCamera->SetRelativeLocation(FVector(76,0,14+(LeftFlap+RightFlap)*.006));
        // Fixed camera angle (FpvCameraAngleDeg) tilts the whole lens; the Z/X
        // head-turn yaw pans it sideways; the small flap-coupled terms are only
        // a subtle hand-held wobble on top.
        FpvCamera->SetRelativeRotation(FRotator(FpvCameraAngleDeg + (LeftFlap+RightFlap)*.004, FpvCameraYawDeg, (LeftFlap-RightFlap)*.005));
        FpvCamera->GetCameraView(Dt,Out);
    }
    else if(bThirdPersonActor)
    {
        // RMB held: snap the rig behind the pilot toward the bird, dolly in
        // and let the lens carry the rest. The old pure dolly saturated once
        // the arm hit its floor — the wheel read dead above ~6x in the pilot
        // view. With the FOV term the full 2..20 wheel range always shows.
        // Press/release ride the animated RmbZoomBlend instead of snapping.
        const FVector BirdPos = Body->GetComponentLocation();
        const float AimYaw = float((BirdPos - GroundAnchor).Rotation().Yaw);
        const FVector ZoomPos = GroundAnchor - FRotator(0.f, AimYaw, 0.f).Vector() * FMath::Max(ActorArmLength / RmbZoomFactor, 60.f) + FVector(0.f, 0.f, 70.f);
        FRotator ZoomLook = (BirdPos - ZoomPos).Rotation();
        ZoomLook.Pitch = FMath::Clamp(ZoomLook.Pitch, -80.f, 80.f);
        ZoomLook.Roll = 0.f;
        const float ZoomFov = FMath::Clamp(90.f / RmbZoomFactor, 4.f, 90.f);
        FVector CamPos; FRotator Look;
        ComputePilotOrbit(CamPos, Look);
        if (RmbZoomBlend > 0.005f)
        {
            CamPos = FMath::Lerp(CamPos, ZoomPos, RmbZoomBlend);
            Look = FMath::Lerp(Look, ZoomLook, RmbZoomBlend);
            ActorCamera->SetWorldLocationAndRotation(CamPos, Look);
            ActorCamera->SetFieldOfView(FMath::Lerp(90.f, ZoomFov, RmbZoomBlend));
        }
        else
        {
            ActorCamera->SetWorldLocationAndRotation(CamPos, Look);
            ActorCamera->SetFieldOfView(90.f);
        }
        ActorCamera->GetCameraView(Dt, Out);
    }
    else
    {
        // Chase (follower) view: the orbit offsets rotate the spring arm around
        // the bird (the yaw
        // rides on the body heading via bInheritYaw) and persist across MMB
        // release. Applied unconditionally — the desktop input test asserts
        // exactly this coupling. Without it MMB-drag, Z/X and touch gestures
        // would update ChaseOrbit but never move the actual chase camera.
        CameraBoom->SetRelativeRotation(FRotator(ChaseOrbitPitch, ChaseOrbitYaw, 0));
        // Page Up/Down raise/lower the chase lens without changing its angle:
        // the boom's Z is its height above the bird (base 100 cm + offset).
        CameraBoom->SetRelativeLocation(FVector(0.f, 0.f, 100.f + CameraHeightOffset));
        if (!bFlightTest && !bDesktopInputTest)
        {
            // The chase arm honours the persisted arm length, so zooming with
            // MMB stays put after release (the defaults 0/-12/480 are the
            // neutral follow; a clean MMB click resets them in the pawn Tick).
            // RMB held temporarily dollies in toward the bird (temporary zoom),
            // scaled by the wheel-tunable RMB factor.
            CameraBoom->TargetArmLength = FMath::Lerp(ChaseArmLength, FMath::Max(ChaseArmLength / RmbZoomFactor, 24.f), RmbZoomBlend);
        }
        Camera->GetCameraView(Dt,Out);
    }

    // Bird's-eye map overview: blend the normal view toward the top-down map
    // camera. When fully blended (MapBlend == 1) the map is the whole view;
    // returning to flight eases the same blend back to the prior perspective.
    if (bMapViewOpen || MapBlend > 0.0001f)
    {
        FMinimalViewInfo MapView;
        ComputeMapView(Dt, MapView);
        const float A = FMath::Clamp(MapBlend, 0.f, 1.f);
        Out.Location = FMath::Lerp(Out.Location, MapView.Location, A);
        Out.Rotation = FQuat::Slerp(Out.Rotation.Quaternion(), MapView.Rotation.Quaternion(), A).Rotator();
        Out.FOV = FMath::Lerp(Out.FOV, MapView.FOV, A);
    }
}

void ABorn2FlapFlightPawn::ComputePilotOrbit(FVector& OutPos, FRotator& OutRot) const
{
    // Over-the-shoulder rig behind the pilot. Follow ON: the camera yaw rides
    // the pilot→bird base plus the orbit offset, and the pitch aims at the
    // bird (up/down tracking) plus the pitch offset. Follow OFF: the orbit
    // offsets are the absolute camera yaw/pitch. While carrying the base is
    // the pilot's own facing — the bird sits in the hand, so the anchor→bird
    // direction is degenerate.
    FVector ToBird = Body->GetComponentLocation() - GroundAnchor;
    ToBird.Z = 0.f;
    const float BaseYaw = bBirdHeld
        ? ThrowBaseYaw
        : bBirdCarried
            ? (bPilotFacingValid ? PilotFacingYaw : CarryBaseYaw)
            : (ToBird.IsNearlyZero() ? float(GroundGaze.Yaw) : ToBird.Rotation().Yaw);
    const FVector CamBase = GroundAnchor + FVector(0.f, 0.f, 70.f);
    const float CamYaw = bAutoFollowBird ? BaseYaw + ActorOrbitYaw : ActorOrbitYaw;
    const FVector CamPos = CamBase - FRotator(0.f, CamYaw, 0.f).Vector() * ActorArmLength;
    float Pitch;
    if (bAutoFollowBird)
        Pitch = float((Body->GetComponentLocation() - CamPos).Rotation().Pitch) + ActorOrbitPitch;
    else
        Pitch = ActorOrbitPitch;
    OutPos = CamPos;
    OutRot = FRotator(FMath::Clamp(Pitch, -80.f, 80.f), CamYaw, 0.f);
}

bool ABorn2FlapFlightPawn::IsBirdOutOfView(const FRotator& CamRotation, const FVector& CamPosition) const
{
    const FVector ToBird = (Body->GetComponentLocation() - CamPosition).GetSafeNormal();
    if (ToBird.IsNearlyZero())
        return false;
    // 60° cone: once the bird leaves this comfortable view wedge while the
    // camera is being rotated, the auto-follow releases (the smart switch-off).
    return FVector::DotProduct(CamRotation.Vector(), ToBird) < 0.5f;
}

void ABorn2FlapFlightPawn::ReCenterOnThrownBird(float Dt)
{
    // Static (non-follow) pilot cameras: once the thrown bird leaves the view
    // cone, gently swing the lens back onto it so the player never loses the
    // flight. Follow ON already tracks, and the chase/FPV rigs are attached to
    // the bird, so this only touches the two pilot-anchored free cameras.
    if (bAutoFollowBird || !bFlying || !Body)
        return;
    // A quick constant-rate swing (~360°/s) reads as a helpful re-frame, not a
    // teleport, and never fights the player's static framing while the bird is
    // still comfortably inside the cone.
    const float Turn = 360.f * Dt;
    const FVector BirdPos = Body->GetComponentLocation();
    if (bGroundView)
    {
        const FRotator CamRot(GroundLookPitch, float(PilotFacingYaw + GroundLookYaw), 0.f);
        if (!IsBirdOutOfView(CamRot, GroundAnchor))
            return;
        const FRotator Aim = (BirdPos - GroundAnchor).Rotation();
        GroundLookYaw   = FMath::FixedTurn(GroundLookYaw, float(Aim.Yaw - PilotFacingYaw), Turn);
        GroundLookPitch = FMath::Clamp(FMath::FixedTurn(GroundLookPitch, float(Aim.Pitch), Turn), -80.f, 89.f);
    }
    else if (bThirdPersonActor)
    {
        const FVector CamBase = GroundAnchor + FVector(0.f, 0.f, 70.f);
        const FVector CamPos = CamBase - FRotator(0.f, ActorOrbitYaw, 0.f).Vector() * ActorArmLength;
        const FRotator CamRot(ActorOrbitPitch, ActorOrbitYaw, 0.f);
        if (!IsBirdOutOfView(CamRot, CamPos))
            return;
        const FRotator Aim = (BirdPos - CamBase).Rotation();
        ActorOrbitYaw   = FMath::FixedTurn(ActorOrbitYaw, float(Aim.Yaw), Turn);
        ActorOrbitPitch = FMath::Clamp(FMath::FixedTurn(ActorOrbitPitch, float(Aim.Pitch), Turn), -80.f, 80.f);
    }
}

void ABorn2FlapFlightPawn::ApplyPilotOrbit(float DeltaYaw, float DeltaPitch)
{
    if (bGroundView)
    {
        GroundLookYaw += DeltaYaw;
        GroundLookPitch = FMath::Clamp(GroundLookPitch + DeltaPitch, -80.f, 89.f);
        if (bAutoFollowBird && !bBirdHeld && !bBirdCarried)
        {
            const float CamYaw = float(GroundGaze.Yaw + GroundLookYaw);
            const float CamPitch = float(GroundGaze.Pitch + GroundLookPitch);
            if (IsBirdOutOfView(FRotator(CamPitch, CamYaw, 0.f), GroundAnchor))
            {
                // Smart release: stop tracking, keep the camera where it is —
                // expressed body-relative so A/D keeps swinging the view.
                bAutoFollowBird = false;
                GroundLookYaw = CamYaw - PilotFacingYaw;
                GroundLookPitch = CamPitch;
                FollowToastEnd = GetWorld()->GetTimeSeconds() + 3.0;
                bFollowToastAuto = false;
            }
        }
    }
    else if (bThirdPersonActor)
    {
        if (bAutoFollowBird)
        {
            ActorOrbitYaw += DeltaYaw;
            ActorOrbitPitch = FMath::Clamp(ActorOrbitPitch + DeltaPitch, -160.f, 160.f);
            FVector Pos; FRotator Rot;
            ComputePilotOrbit(Pos, Rot);
            if (IsBirdOutOfView(Rot, Pos))
            {
                // Smart release: convert the offsets to the current absolute
                // pose so the camera does not jump.
                bAutoFollowBird = false;
                ActorOrbitYaw = Rot.Yaw;
                ActorOrbitPitch = Rot.Pitch;
                FollowToastEnd = GetWorld()->GetTimeSeconds() + 3.0;
                bFollowToastAuto = false;
            }
        }
        else
        {
            ActorOrbitYaw += DeltaYaw;
            ActorOrbitPitch = FMath::Clamp(ActorOrbitPitch + DeltaPitch, -80.f, 80.f);
        }
    }
}

void ABorn2FlapFlightPawn::ToggleAutoFollow()
{
    if (bAutoFollowBird)
    {
        // Freeze the camera exactly where it is and stop tracking.
        if (bThirdPersonActor)
        {
            FVector Pos; FRotator Rot;
            ComputePilotOrbit(Pos, Rot);
            ActorOrbitYaw = Rot.Yaw;
            ActorOrbitPitch = Rot.Pitch;
        }
        else if (bGroundView)
        {
            const float CamYaw = float(GroundGaze.Yaw + GroundLookYaw);
            const float CamPitch = float(GroundGaze.Pitch + GroundLookPitch);
            GroundLookYaw = CamYaw - PilotFacingYaw;
            GroundLookPitch = CamPitch;
        }
        bAutoFollowBird = false;
    }
    else
    {
        bAutoFollowBird = true;
        GroundLookYaw = 0.f; GroundLookPitch = 0.f;
        ActorOrbitYaw = 0.f; ActorOrbitPitch = 0.f;
        bGroundGazeReady = false;   // re-seed the gaze at the bird
    }
    // Corner toast: announce the new mode for a few seconds so the hotkey
    // always gives visible feedback, even while the bird sits in the hand.
    FollowToastEnd = GetWorld()->GetTimeSeconds() + 3.0;
    bFollowToastAuto = bAutoFollowBird;
    if (auto* PC = Cast<APlayerController>(GetController()); PC && PC->PlayerCameraManager)
        PC->PlayerCameraManager->SetGameCameraCutThisFrame();
}

void ABorn2FlapFlightPawn::ResetCameraView()
{
    ChaseOrbitYaw = 0.f; ChaseOrbitPitch = -12.f; ChaseArmLength = 480.f;
    CameraHeightOffset = 0.f;
    GroundZoom = 1.f; GroundLookYaw = 0.f; GroundLookPitch = 0.f;
    ActorOrbitYaw = 0.f; ActorOrbitPitch = 0.f; ActorArmLength = 240.f;
    FpvCameraAngleDeg = 0.f; FpvCameraYawDeg = 0.f;
    bActorZoomFirstPerson = false;
    bRmbZoom = false;
    RmbZoomFactor = RmbZoomDefault;
    RmbZoomBlend = 0.f;
    // J only re-centers the view — it must NOT re-enable auto-follow. The user
    // may want a steady static camera and use J purely to reset it. K and the
    // smart view-cone release are the only owners of the follow state.
    bGroundGazeReady = false;
    if (auto* PC = Cast<APlayerController>(GetController()); PC && PC->PlayerCameraManager)
        PC->PlayerCameraManager->SetGameCameraCutThisFrame();
}

void ABorn2FlapFlightPawn::SaveViewSnapshot()
{
    RmbViewSnapshot.ChaseOrbitYaw = ChaseOrbitYaw;
    RmbViewSnapshot.ChaseOrbitPitch = ChaseOrbitPitch;
    RmbViewSnapshot.ChaseArmLength = ChaseArmLength;
    RmbViewSnapshot.GroundZoom = GroundZoom;
    RmbViewSnapshot.GroundLookYaw = GroundLookYaw;
    RmbViewSnapshot.GroundLookPitch = GroundLookPitch;
    RmbViewSnapshot.ActorOrbitYaw = ActorOrbitYaw;
    RmbViewSnapshot.ActorOrbitPitch = ActorOrbitPitch;
    RmbViewSnapshot.ActorArmLength = ActorArmLength;
    RmbViewSnapshot.bAutoFollowBird = bAutoFollowBird;
    RmbViewSnapshot.bActorZoomFirstPerson = bActorZoomFirstPerson;
}

void ABorn2FlapFlightPawn::RestoreViewSnapshot()
{
    ChaseOrbitYaw = RmbViewSnapshot.ChaseOrbitYaw;
    ChaseOrbitPitch = RmbViewSnapshot.ChaseOrbitPitch;
    ChaseArmLength = RmbViewSnapshot.ChaseArmLength;
    GroundZoom = RmbViewSnapshot.GroundZoom;
    GroundLookYaw = RmbViewSnapshot.GroundLookYaw;
    GroundLookPitch = RmbViewSnapshot.GroundLookPitch;
    ActorOrbitYaw = RmbViewSnapshot.ActorOrbitYaw;
    ActorOrbitPitch = RmbViewSnapshot.ActorOrbitPitch;
    ActorArmLength = RmbViewSnapshot.ActorArmLength;
    bAutoFollowBird = RmbViewSnapshot.bAutoFollowBird;
    bActorZoomFirstPerson = RmbViewSnapshot.bActorZoomFirstPerson;
}

bool ABorn2FlapFlightPawn::CheckFlightCameras()
{
    // Exercise actual transforms, ground support, landing and hand-launch paths.
    // Own the follow state: a K-toggle earlier in the session (desktop input
    // stages) must not fail the gaze-tracking assertions below.
    bAutoFollowBird = true;
    bGroundGazeReady = false;
    const auto* Mode=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    RememberLanding(FVector(2500,0,Mode ? Mode->GroundHeight(2500,0)+12 : 12));
    const FVector Anchor=GroundAnchor;
    Body->SetWorldLocation(FVector(8000,1000,5000),false,nullptr,ETeleportType::TeleportPhysics);
    bGroundView=true;
    FMinimalViewInfo View;
    CalcCamera(1.f/60,View);
    bool Pass=FVector::Distance(View.Location,Anchor)<2 &&
        FVector::DotProduct(View.Rotation.Vector(),(Body->GetComponentLocation()-View.Location).GetSafeNormal())>.99 &&
        View.PostProcessSettings.MotionBlurAmount>.4;
    Body->SetWorldLocation(FVector(10000,-2000,6000),false,nullptr,ETeleportType::TeleportPhysics);
    for(int I=0;I<30;++I) CalcCamera(1.f/60,View);
    Pass &= FVector::Distance(View.Location,Anchor)<2 &&
        FVector::DotProduct(View.Rotation.Vector(),(Body->GetComponentLocation()-View.Location).GetSafeNormal())>.99;
    bGroundView=false; bFpvAirView=true;
    Body->SetWorldRotation(FRotator(17,45,33),false,nullptr,ETeleportType::TeleportPhysics);
    CalcCamera(1.f/60,View);
    Pass &= FVector::DotProduct(View.Rotation.Vector(),Body->GetForwardVector())>.999 &&
            FMath::Abs(FMath::FindDeltaAngleDegrees(View.Rotation.Roll,33.))<1;
    const FVector Land(3500,500,Mode ? Mode->GroundHeight(3500,500)+12 : 12);
    Body->SetWorldLocationAndRotation(Land,FRotator(0,45,0),false,nullptr,ETeleportType::TeleportPhysics);
    Body->SetPhysicsLinearVelocity(FVector::ZeroVector);
    Body->SetPhysicsAngularVelocityInRadians(FVector::ZeroVector);
    bCameraGrounded=false;
    bThrown=true;   // simulate a thrown flight so the landing teleport fires
    UpdateLandingCamera(.2f); UpdateLandingCamera(.2f);
    Pass &= bCameraGrounded && FVector::Distance(LastLanding,Land)<1;
    const FVector NewAnchor=GroundAnchor;
    LaunchFlight();
    Pass &= bFlying && FVector::Dist2D(Body->GetComponentLocation(),Land)<1 &&
            FVector::Distance(NewAnchor,GroundAnchor)<1 && Body->GetComponentLocation().Z>Land.Z+100;
    bGroundView=bFpvAirView=false;
    ResetFlight();
    UE_LOG(LogTemp,Display,TEXT("FlightCameraTest %s: fixed last-landing anchor, gaze tracking, motion blur, body-mounted FPV and launch at new landing"),Pass ? TEXT("PASS") : TEXT("FAIL"));
    return Pass;
}

void ABorn2FlapFlightPawn::OpenMapView()
{
    if (bMapViewOpen || !Body)
        return;
    // Close any in-flight overlay so the map is the sole modal surface.
    ClosePoiOverlay();

    // Frame the whole level: the POI spread plus the bird's current position.
    const FVector BirdLoc = Body->GetComponentLocation();
    FVector2D Min(float(BirdLoc.X), float(BirdLoc.Y));
    FVector2D Max = Min;
    for (const FBorn2FlapPoi& P : POIs)
    {
        Min.X = FMath::Min(Min.X, float(P.Position.X));
        Min.Y = FMath::Min(Min.Y, float(P.Position.Y));
        Max.X = FMath::Max(Max.X, float(P.Position.X));
        Max.Y = FMath::Max(Max.Y, float(P.Position.Y));
    }
    const FVector2D Center = (Min + Max) * 0.5f;
    const FVector2D Size = Max - Min;
    MapCenter = FVector(Center.X, Center.Y, 0.f);
    // Height so the wider map axis fits the lens; clamp to a sane range.
    MapHeight = FMath::Clamp(FMath::Max(Size.X, Size.Y) * 1.15f, 8000.f, 500000.f);
    MapYaw = 0.f;
    MapPitch = -90.f;
    MapFocusPoi = -1;
    bMapViewOpen = true;
    MapBlendTarget = 1.f;
    // Fresh map session: no selection yet, and the desktop drag state is clean.
    bMapSelectionValid = false;
    bMapMouseDown = bMapRightMouseDown = false;
    bMapMouseDragged = false;
    // Clear any stale flight-gesture tracking so the first map touch reads clean
    // (the map shares GestureTracked/GesturePrev with UpdateTouchGestures, which
    // is gated off while the map is open).
    GestureTracked[0] = GestureTracked[1] = false;
    MapTouchDragged[0] = MapTouchDragged[1] = false;

    SpawnMapBeacons();
    SpawnMapMarkers();
    // Readable ground: hide volumetric clouds and flatten fog while the map is up.
    if (ABorn2FlapWeather* Weather = Cast<ABorn2FlapWeather>(UGameplayStatics::GetActorOfClass(GetWorld(), ABorn2FlapWeather::StaticClass())))
        Weather->SetMapMode(true);

    if (APlayerController* PC = Cast<APlayerController>(GetController()))
    {
        PC->bShowMouseCursor = true;
        FInputModeGameAndUI Mode;
        Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
        Mode.SetHideCursorDuringCapture(false);
        PC->SetInputMode(Mode);
        PC->FlushPressedKeys();
    }
}

void ABorn2FlapFlightPawn::CloseMapView()
{
    if (!bMapViewOpen)
        return;
    bMapViewOpen = false;
    MapBlendTarget = 0.f;
    GestureTracked[0] = GestureTracked[1] = false;
    MapTouchDragged[0] = MapTouchDragged[1] = false;
    ClearMapBeacons();
    ClearMapMarkers();
    // Restore the weather profile (clouds + fog) now that the map is gone.
    if (ABorn2FlapWeather* Weather = Cast<ABorn2FlapWeather>(UGameplayStatics::GetActorOfClass(GetWorld(), ABorn2FlapWeather::StaticClass())))
        Weather->SetMapMode(false);
    if (APlayerController* PC = Cast<APlayerController>(GetController()))
    {
        PC->bShowMouseCursor = false;
        PC->SetInputMode(FInputModeGameOnly());
        PC->FlushPressedKeys();
    }
}

void ABorn2FlapFlightPawn::MapSelectPoi(int32 Index)
{
    if (!bMapViewOpen || POIs.IsEmpty())
        return;
    Index = FMath::Clamp(Index, 0, POIs.Num() - 1);
    MapFocusPoi = Index;
    MapCenter = POIs[Index].Position;
    // Brighten the focused POI beacon so the jump is visible from above.
    for (int32 I = 0; I < MapBeacons.Num(); ++I)
        if (MapBeacons[I].IsValid())
            MapBeacons[I]->SetSelected(I == Index);
}

void ABorn2FlapFlightPawn::MapRelocateTo(const FVector& WorldPos)
{
    if (!bMapViewOpen)
        return;
    MapFocusPoi = -1;
    MapCenter = WorldPos; // keep the map centred on the relocated bird
    // Snap to ground + clearance so the bird rests where the player clicked.
    FVector Spawn = WorldPos;
    if (const ABorn2FlapGameMode* GM = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
    {
        const double G = GM->GroundHeight(WorldPos.X, WorldPos.Y);
        Spawn.Z = float(G + 80.0);
    }
    else
    {
        Spawn.Z += 80.0;
    }
    MapTeleportPos = Spawn;
    MapTeleportRot = FRotator(0.f, Body ? float(Body->GetComponentRotation().Yaw) : 0.f, 0.f);
    bMapTeleportPending = true;
    ResetFlight();
}

void ABorn2FlapFlightPawn::MapSelectPosition(const FVector& WorldPos)
{
    if (!bMapViewOpen)
        return;
    MapFocusPoi = -1;
    bMapSelectionValid = true;
    MapSelectedPos = WorldPos;
    // Move (or spawn) the highlight marker to the selected spot.
    if (MapSelectionMarker.IsValid())
    {
        MapSelectionMarker->SetActorLocation(WorldPos);
    }
    else
    {
        SpawnMapMarkers();
    }
}

void ABorn2FlapFlightPawn::MapFlyToSelection()
{
    if (!bMapViewOpen || !bMapSelectionValid)
        return;
    MapRelocateTo(MapSelectedPos);
    CloseMapView();
}

void ABorn2FlapFlightPawn::MapSetResetAtSelection()
{
    if (!bMapViewOpen || !bMapSelectionValid)
        return;
    MarkedRespawnPos = MapSelectedPos;
    if (const ABorn2FlapGameMode* GM = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
        MarkedRespawnPos.Z = float(GM->GroundHeight(MapSelectedPos.X, MapSelectedPos.Y) + 80.0);
    MarkedRespawnRot = FRotator(0.f, Body ? float(Body->GetComponentRotation().Yaw) : 0.f, 0.f);
    bMarkedRespawnValid = true;
    UpsertRespawnPoi();
    EntryToastText = TEXT("RESPAWN POINT SET");
    if (GetWorld())
        EntryToastEnd = GetWorld()->GetTimeSeconds() + 3.0;
}

void ABorn2FlapFlightPawn::SpawnMapMarkers()
{
    UWorld* World = GetWorld();
    if (!World || !Body)
        return;
    // Live bird ("the pilot in game"): a cyan highlight circle under the bird so
    // it stays findable from altitude — no glowing blob, just the actual bird.
    if (!MapBirdMarker.IsValid())
    {
        if (ABorn2FlapPoiBeacon* M = World->SpawnActor<ABorn2FlapPoiBeacon>(
                ABorn2FlapPoiBeacon::StaticClass(), Body->GetComponentLocation(), FRotator::ZeroRotator))
        {
            M->Initialize(TEXT(""), Body->GetComponentLocation());
            M->SetMarkerColor(FLinearColor(0.35f, 0.95f, 1.f)); // cyan
            M->SetMarkerRadius(1000.f);
            MapBirdMarker = M;
        }
    }
    // Selection preview marker.
    if (!MapSelectionMarker.IsValid() && bMapSelectionValid)
    {
        if (ABorn2FlapPoiBeacon* M = World->SpawnActor<ABorn2FlapPoiBeacon>(
                ABorn2FlapPoiBeacon::StaticClass(), MapSelectedPos, FRotator::ZeroRotator))
        {
            M->Initialize(TEXT(""), MapSelectedPos);
            M->SetMarkerColor(FLinearColor(1.f, 0.95f, 0.4f)); // warm highlight
            M->SetMarkerRadius(1200.f);
            MapSelectionMarker = M;
        }
    }
}

void ABorn2FlapFlightPawn::ClearMapMarkers()
{
    if (MapBirdMarker.IsValid())
        MapBirdMarker->Destroy();
    if (MapSelectionMarker.IsValid())
        MapSelectionMarker->Destroy();
    MapBirdMarker.Reset();
    MapSelectionMarker.Reset();
}

void ABorn2FlapFlightPawn::ComputeMapView(float Dt, FMinimalViewInfo& Out)
{
    // Drift the map centre toward the focused POI (static when free, -1).
    FVector Target = MapCenter;
    if (MapFocusPoi >= 0 && POIs.IsValidIndex(MapFocusPoi))
        Target = POIs[MapFocusPoi].Position;
    MapCenter = FMath::VInterpTo(MapCenter, Target, Dt, 8.f);
    MapCenter.Z = 0.f;

    // Orbit camera: pivot on the ground plane, camera out at MapHeight along
    // the view ray. Pitch -90 looks straight down (classic top-down); tilting
    // toward the horizon lets you look across the landscape.
    const FRotator CamRot(MapPitch, MapYaw, 0.f);
    Out.Location = MapCenter - CamRot.Vector() * MapHeight;
    Out.Rotation = CamRot;
    Out.FOV = 70.f;
}

void ABorn2FlapFlightPawn::TickMapView(float Dt)
{
    if (!bMapViewOpen)
        return;
    APlayerController* PC = Cast<APlayerController>(GetController());
    if (!PC)
        return;
    // The highlight circle tracks the live bird (the "pilot") while the map is up.
    if (MapBirdMarker.IsValid() && Body)
        MapBirdMarker->SetActorLocation(Body->GetComponentLocation());
    // Mobile: pan / pinch-zoom / tap-to-select via raw touch. Desktop navigation
    // (drag / wheel / right-drag / click) lives in UpdateMapMouseNavigation —
    // GetInputTouchState is a no-op on desktop, so both paths never double-fire.
    UpdateMapTouch(Dt, PC);
    UpdateMapMouseNavigation(Dt, PC);
}

// Mobile map navigation: one-finger drag pans, a two-finger symmetric pinch
// zooms, a two-finger shared drag pans, and a clean tap selects the touched
// terrain. Reuses GestureTracked/GesturePrev for finger tracking while the map
// is open (the flight gesture handler is gated off there).
void ABorn2FlapFlightPawn::UpdateMapTouch(float Dt, APlayerController* PC)
{
    (void)Dt;
    if (!PC)
        return;

    float X[2] = { 0.f, 0.f }, Y[2] = { 0.f, 0.f };
    bool Down[2] = { false, false };
    PC->GetInputTouchState(ETouchIndex::Touch1, X[0], Y[0], Down[0]);
    PC->GetInputTouchState(ETouchIndex::Touch2, X[1], Y[1], Down[1]);

    int32 VW = 0, VH = 0;
    PC->GetViewportSize(VW, VH);
    if (VW <= 0 || VH <= 0)
        return;
    const float InvW = 1.f / VW, InvH = 1.f / VH;

    FVector2D Cur[2];
    FVector2D Delta[2] = { FVector2D::ZeroVector, FVector2D::ZeroVector };
    bool Moved[2] = { false, false };

    for (int32 I = 0; I < 2; ++I)
    {
        X[I] *= InvW;
        Y[I] *= InvH;
        Cur[I] = FVector2D(X[I], Y[I]);
        if (Down[I] && !GestureTracked[I])
        {
            GestureTracked[I] = true;
            GesturePrev[I] = Cur[I];
            MapTouchStart[I] = Cur[I];
            MapTouchDragged[I] = false;
        }
        else if (!Down[I] && GestureTracked[I])
        {
            GestureTracked[I] = false;
            // Clean tap (no meaningful drag) → select the touched terrain.
            if (!MapTouchDragged[I])
            {
                FVector WorldOrigin, WorldDir;
                if (PC->DeprojectScreenPositionToWorld(X[I] * VW, Y[I] * VH, WorldOrigin, WorldDir))
                {
                    FCollisionQueryParams Query(SCENE_QUERY_STAT(MapClick), true, this);
                    FHitResult Hit;
                    if (GetWorld()->LineTraceSingleByChannel(Hit, WorldOrigin, WorldOrigin + WorldDir * 2000000.f, ECC_Visibility, Query))
                        MapSelectPosition(Hit.Location);
                }
            }
        }
        else if (Down[I] && GestureTracked[I])
        {
            Delta[I] = Cur[I] - GesturePrev[I];
            if (Delta[I].SizeSquared() > 1e-7f)
            {
                Moved[I] = true;
                MapTouchDragged[I] = true;
            }
            GesturePrev[I] = Cur[I];
        }
    }

    const int32 ActiveCount = (GestureTracked[0] ? 1 : 0) + (GestureTracked[1] ? 1 : 0);

    FVector2D Pan = FVector2D::ZeroVector;
    if (ActiveCount == 1)
    {
        Pan = Moved[0] ? Delta[0] : (Moved[1] ? Delta[1] : FVector2D::ZeroVector);
    }
    else if (ActiveCount == 2)
    {
        if (Moved[0] && Moved[1])
        {
            // Symmetric pinch zooms; the shared mid-point motion pans.
            const float NewDist = (Cur[0] - Cur[1]).Size();
            const float OldDist = ((Cur[0] - Delta[0]) - (Cur[1] - Delta[1])).Size();
            const float Pinch = NewDist - OldDist;   // + = spread (zoom in)
            MapHeight = FMath::Clamp(MapHeight * (1.f - Pinch * 3.f), 4000.f, 600000.f);
            Pan = (Delta[0] + Delta[1]) * 0.5f;
        }
        else if (Moved[0] || Moved[1])
        {
            Pan = Moved[0] ? Delta[0] : Delta[1];
        }
    }

    if (!Pan.IsNearlyZero())
    {
        // Grab-and-pull: the world under the finger follows it, so MapCenter
        // translates opposite the drag. World span of the lens at FOV 70°
        // scales with MapHeight (the orbit distance) and the aspect ratio.
        const float VFovRad = FMath::DegreesToRadians(70.f);
        const float VSpan = 2.f * MapHeight * FMath::Tan(VFovRad * 0.5f);
        const float HSpan = VSpan * (float(VW) / float(VH));
        const FRotator CamRot(MapPitch, MapYaw, 0.f);
        const FVector GroundRight = FVector(CamRot.RotateVector(FVector::RightVector).X,
                                             CamRot.RotateVector(FVector::RightVector).Y, 0.f).GetSafeNormal();
        const FVector GroundUp    = FVector(CamRot.RotateVector(FVector::UpVector).X,
                                             CamRot.RotateVector(FVector::UpVector).Y, 0.f).GetSafeNormal();
        const FVector WorldDelta = -GroundRight * (Pan.X * HSpan) + GroundUp * (Pan.Y * VSpan);
        MapCenter.X += WorldDelta.X;
        MapCenter.Y += WorldDelta.Y;
        MapCenter.Z = 0.f;
    }
}

// Desktop map navigation: left-drag pans, mouse wheel zooms, right-drag rotates,
// and a clean left-click selects the terrain (mirrors the mobile gestures).
void ABorn2FlapFlightPawn::UpdateMapMouseNavigation(float Dt, APlayerController* PC)
{
    (void)Dt;
    if (!PC)
        return;

    int32 VW = 0, VH = 0;
    PC->GetViewportSize(VW, VH);
    if (VW <= 0 || VH <= 0)
        return;

    float MX = 0.f, MY = 0.f;
    PC->GetMousePosition(MX, MY);
    const FVector2D Cur(MX, MY);

    // Normalized pan: translate MapCenter by the on-screen delta, scaled to the
    // world span of the top-down lens (same maths as UpdateMapTouch).
    auto PanBy = [&](const FVector2D& PanNorm)
    {
        const float VFovRad = FMath::DegreesToRadians(70.f);
        const float VSpan = 2.f * MapHeight * FMath::Tan(VFovRad * 0.5f);
        const float HSpan = VSpan * (float(VW) / float(VH));
        const FRotator CamRot(MapPitch, MapYaw, 0.f);
        const FVector GroundRight = FVector(CamRot.RotateVector(FVector::RightVector).X,
                                             CamRot.RotateVector(FVector::RightVector).Y, 0.f).GetSafeNormal();
        const FVector GroundUp    = FVector(CamRot.RotateVector(FVector::UpVector).X,
                                             CamRot.RotateVector(FVector::UpVector).Y, 0.f).GetSafeNormal();
        const FVector WorldDelta = -GroundRight * (PanNorm.X * HSpan) + GroundUp * (PanNorm.Y * VSpan);
        MapCenter.X += WorldDelta.X;
        MapCenter.Y += WorldDelta.Y;
        MapCenter.Z = 0.f;
    };

    const bool bLmbDown = PC->IsInputKeyDown(EKeys::LeftMouseButton);
    const bool bRmbDown = PC->IsInputKeyDown(EKeys::RightMouseButton);

    // Left-drag pans; a clean left-click selects (no drag).
    if (bLmbDown && !bMapMouseDown)
    {
        bMapMouseDown = true;
        bMapMouseDragged = false;
        MapMousePrev = Cur;
    }
    else if (bLmbDown && bMapMouseDown)
    {
        const FVector2D Delta = Cur - MapMousePrev;
        if (Delta.SizeSquared() > 25.f) // a few px of slop before it is a drag
            bMapMouseDragged = true;
        if (bMapMouseDragged)
            PanBy(FVector2D(Delta.X / VW, Delta.Y / VH));
        MapMousePrev = Cur;
    }
    else if (!bLmbDown && bMapMouseDown)
    {
        bMapMouseDown = false;
        if (!bMapMouseDragged)
        {
            FVector WorldOrigin, WorldDir;
            if (PC->DeprojectScreenPositionToWorld(MX, MY, WorldOrigin, WorldDir))
            {
                FCollisionQueryParams Query(SCENE_QUERY_STAT(MapClick), true, this);
                FHitResult Hit;
                if (GetWorld()->LineTraceSingleByChannel(Hit, WorldOrigin, WorldOrigin + WorldDir * 2000000.f, ECC_Visibility, Query))
                    MapSelectPosition(Hit.Location);
            }
        }
        bMapMouseDragged = false;
    }

    // Right-drag spins the view around the vertical axis (yaw only).
    if (bRmbDown && !bMapRightMouseDown)
    {
        bMapRightMouseDown = true;
        MapRightMousePrev = Cur;
    }
    else if (bRmbDown && bMapRightMouseDown)
    {
        MapYaw += (Cur - MapRightMousePrev).X * 0.25f;
        MapRightMousePrev = Cur;
    }
    else if (!bRmbDown && bMapRightMouseDown)
    {
        bMapRightMouseDown = false;
    }

    // Middle-drag orbits like first-person mouse-look, centred on the ground
    // pivot: horizontal drag spins (yaw), vertical drag tilts the camera
    // between top-down (-90°) and a shallow angle looking across the terrain.
    const bool bMmbDown = PC->IsInputKeyDown(EKeys::MiddleMouseButton);
    if (bMmbDown && !bMapMiddleMouseDown)
    {
        bMapMiddleMouseDown = true;
        MapMiddleMousePrev = Cur;
    }
    else if (bMmbDown && bMapMiddleMouseDown)
    {
        const FVector2D Delta = Cur - MapMiddleMousePrev;
        MapYaw += Delta.X * 0.25f;
        MapPitch = FMath::Clamp(MapPitch - Delta.Y * 0.25f, -90.f, -12.f);
        MapMiddleMousePrev = Cur;
    }
    else if (!bMmbDown && bMapMiddleMouseDown)
    {
        bMapMiddleMouseDown = false;
    }

    // Mouse wheel zooms in/out.
    if (PC->WasInputKeyJustPressed(EKeys::MouseScrollUp))
        MapHeight = FMath::Clamp(MapHeight * 0.85f, 4000.f, 600000.f);
    if (PC->WasInputKeyJustPressed(EKeys::MouseScrollDown))
        MapHeight = FMath::Clamp(MapHeight / 0.85f, 4000.f, 600000.f);
}

void ABorn2FlapFlightPawn::SpawnMapBeacons()
{
    ClearMapBeacons();
    UWorld* World = GetWorld();
    if (!World)
        return;
    for (int32 I = 0; I < POIs.Num(); ++I)
    {
        FString Label = Born2Flap::I18n::T(POIs[I].Key);
        if (POIs[I].Number > 0)
            Label += TEXT(" ") + FString::FromInt(POIs[I].Number);
        ABorn2FlapPoiBeacon* Beacon = World->SpawnActor<ABorn2FlapPoiBeacon>(
            ABorn2FlapPoiBeacon::StaticClass(), POIs[I].Position, FRotator::ZeroRotator);
        if (Beacon)
        {
            Beacon->Initialize(Label, POIs[I].Position);
            Beacon->SetSelected(I == SelectedPoi);
            MapBeacons.Add(Beacon);
        }
    }
}

void ABorn2FlapFlightPawn::ClearMapBeacons()
{
    for (TWeakObjectPtr<ABorn2FlapPoiBeacon>& B : MapBeacons)
        if (B.IsValid())
            B->Destroy();
    MapBeacons.Reset();
}