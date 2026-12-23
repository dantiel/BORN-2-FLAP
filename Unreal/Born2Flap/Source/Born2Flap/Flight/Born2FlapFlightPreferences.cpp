#include "Flight/Born2FlapFlightPawn.h"
#include "Debug/DebugDrawService.h"
#include "Avatar/Born2FlapAvatar.h"
#include "Flight/Born2FlapTuning.h"
#include "Game/Born2FlapGameMode.h"
#include "Racing/Born2FlapRacing.h"
#include "Kismet/GameplayStatics.h"
#include "Framework/Application/SlateApplication.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/FileManager.h"

namespace
{
FString PreferencesPath()
{
    FString TestPreferences;
    if (FParse::Param(FCommandLine::Get(), TEXT("B2FUseSavedFlightSettings")) &&
        FParse::Value(FCommandLine::Get(), TEXT("B2FFlightPreferences="), TestPreferences))
        return TestPreferences;
    return FPaths::ProjectSavedDir()/(FParse::Param(FCommandLine::Get(),TEXT("B2FDesktopInputTest"))
        ? TEXT("Automation/FlightPreferences.ini") : TEXT("Config/FlightPreferences.ini"));
}
}

void ABorn2FlapFlightPawn::LoadFlightPreferences()
{
    // Automated channel tests use known gains, independently of personal settings.
    if ((bFlightTest && !FParse::Param(FCommandLine::Get(), TEXT("B2FUseSavedFlightSettings"))) || bDesktopInputTest)
    { MouseGains=FVector(1); return; }
    TGuardValue<bool> LoadingGuard(bLoadingFlightPreferences, true);
    const FString Path=PreferencesPath();
    FConfigFile Config; Config.Read(Path); Config.bCanSaveAllSections=true;
    Config.GetFloat(TEXT("Controls"),TEXT("Expo"),ControlExpo);
    ControlExpo=FMath::IsFinite(ControlExpo) ? FMath::Clamp(ControlExpo,0.f,1.f) : .65f;
    Config.GetBool(TEXT("Flight"),TEXT("FpvAirView"),bFpvAirView);
    Config.GetFloat(TEXT("Flight"),TEXT("FpvCameraAngle"),FpvCameraAngleDeg);
    Config.GetBool(TEXT("Flight"),TEXT("FreeLookInvert"),bFreeLookInvert);
    Config.GetBool(TEXT("Mobile"),TEXT("InvertPitch"),bMobileInvertPitch);
    int32 ThrottleStick = MobileThrottleStick;
    Config.GetInt(TEXT("Mobile"),TEXT("ThrottleStick"),ThrottleStick);
    MobileThrottleStick = (ThrottleStick == 0 || ThrottleStick == 1) ? ThrottleStick : 0;
    int32 RollStick = MobileRollStick;
    Config.GetInt(TEXT("Mobile"),TEXT("RollStick"),RollStick);
    MobileRollStick = (RollStick == 0 || RollStick == 1) ? RollStick : 1;
    bool AvatarEnabled = bAvatarEnabled;
    Config.GetBool(TEXT("Avatar"),TEXT("Enabled"),AvatarEnabled);
    bAvatarEnabled = AvatarEnabled;
    int32 Person = AvatarPerson;
    Config.GetInt(TEXT("Avatar"),TEXT("Person"),Person);
    AvatarPerson = FMath::Clamp(Person, 0, ABorn2FlapAvatar::GetPersonCount() - 1);
    FpvCameraAngleDeg = FMath::IsFinite(FpvCameraAngleDeg) ? FMath::Clamp(FpvCameraAngleDeg,-45.f,45.f) : 0.f;
    Config.GetBool(TEXT("Flight"),TEXT("CoupledThrottle"),bCoupledThrottle);
    Config.GetFloat(TEXT("Flight"),TEXT("BodyMassKg"),BodyMassKg);
    BodyMassKg=FMath::IsFinite(BodyMassKg) ? FMath::Clamp(BodyMassKg,0.01f,2.0f) : 0.45f;
    Config.GetFloat(TEXT("Flight"),TEXT("CgOffsetMm"),CgOffsetMm);
    // Broad sanity bound only; ApplyBodyMass re-clamps to the model's
    // length-derived range once the silhouette is selected.
    CgOffsetMm=FMath::IsFinite(CgOffsetMm) ? FMath::Clamp(CgOffsetMm,-300.f,300.f) : 0.f;
    Config.GetBool(TEXT("Flight"),TEXT("ReplaySpirits"),bReplaySpirits);
    Config.GetBool(TEXT("Flight"),TEXT("TrickToasts"),bShowTrickToasts);
    Config.GetFloat(TEXT("Flight"),TEXT("Safety"),FlightSafety);
    FlightSafety=FMath::IsFinite(FlightSafety) ? FMath::Clamp(FlightSafety,0.f,2.f) : 1.f;
    Config.GetFloat(TEXT("Audio"),TEXT("WingbeatVolume"),WingbeatVolume);
    WingbeatVolume=FMath::IsFinite(WingbeatVolume) ? FMath::Clamp(WingbeatVolume,0.f,4.f) : 1.f;
    Config.GetFloat(TEXT("Audio"),TEXT("FootstepVolume"),FootstepVolume);
    FootstepVolume=FMath::IsFinite(FootstepVolume) ? FMath::Clamp(FootstepVolume,0.f,1.f) : 1.f;
    double SpeedMod = Desktop.speedModifier;
    Config.GetDouble(TEXT("Controls"),TEXT("SpeedModifier"),SpeedMod);
    Desktop.speedModifier = FMath::IsFinite(SpeedMod) ? FMath::Clamp(SpeedMod,0.0,1.0) : 0.5;
    for(int32 Axis=0;Axis<3;++Axis)
    {
        double Gain=MouseGains[Axis];
        Config.GetDouble(TEXT("Mouse"),*FString::Printf(TEXT("Gain%d"),Axis),Gain);
        MouseGains[Axis]=FMath::IsFinite(Gain) ? FMath::Clamp(Gain,-2.,2.) : 1.;
    }
    for(uint8 I=0;I<uint8(ETuningField::Count);++I)
    {
        const ETuningField Field=ETuningField(I);
        if (born2flap::tuning::IsControlField(Field)) continue;
        float Value=GetTuning(Field);
        Config.GetFloat(TEXT("Tuning"),born2flap::tuning::Key(Field),Value);
        SetTuning(Field,Value);
    }
    // Control authority is global (app settings → CONTROL SETTINGS) — shared
    // by every silhouette, so it lives under [Controls], not the per-model
    // tuning.
    for(uint8 I=0;I<uint8(ETuningField::Count);++I)
    {
        const ETuningField Field=ETuningField(I);
        if (!born2flap::tuning::IsControlField(Field)) continue;
        float Value=GetTuning(Field);
        Config.GetFloat(TEXT("Controls"),born2flap::tuning::Key(Field),Value);
        SetTuning(Field,Value);
    }
    // Simulation (solver accuracy vs. cost) — shared with the app settings and
    // mirrored by MenuSettingsLoad; keep the two loaders in lockstep.
    {
        double SolverTol = SolverTolerance;
        Config.GetDouble(TEXT("Simulation"),TEXT("SolverTolerance"),SolverTol);
        SolverTolerance = FMath::IsFinite(SolverTol) ? FMath::Clamp(SolverTol,1e-7,1e-3) : 1e-5;
        int32 SolverIter = SolverMaxIterations;
        Config.GetInt(TEXT("Simulation"),TEXT("SolverMaxIterations"),SolverIter);
        SolverMaxIterations = FMath::Clamp(SolverIter,2,40);
        int32 SolverHz = SolverRateHz;
        Config.GetInt(TEXT("Simulation"),TEXT("SolverRateHz"),SolverHz);
        SolverRateHz = FMath::Clamp(SolverHz, 30, 240);
        double WakeHz = WakeShedHz;
        Config.GetDouble(TEXT("Simulation"),TEXT("WakeShedHz"),WakeHz);
        WakeShedHz = FMath::IsFinite(WakeHz) ? FMath::Clamp(WakeHz,15.0,60.0) : 60.0;
        int32 AeroDet = AeroDetail;
        Config.GetInt(TEXT("Simulation"),TEXT("AeroDetail"),AeroDet);
        AeroDetail = FMath::Clamp(AeroDet, 0, 2);
        int32 WakeMdl = WakeModel;
        Config.GetInt(TEXT("Simulation"),TEXT("WakeModel"),WakeMdl);
        WakeModel = FMath::Clamp(WakeMdl, 0, 2);
        int32 Strips = StripResolution;
        Config.GetInt(TEXT("Simulation"),TEXT("StripResolution"),Strips);
        StripResolution = FMath::Clamp(Strips, 4, 16);
    }
    // Bird silhouette: only an explicit menu choice persists; -1 means "use the
    // level's default silhouette" (BeginPlay falls back on DefaultBirdModel()).
    int32 SavedModel = -1;
    Config.GetInt(TEXT("Flight"),TEXT("BirdModel"),SavedModel);
    BirdModel = (SavedModel >= 0 && SavedModel <= 12) ? SavedModel : -1;
}
void ABorn2FlapFlightPawn::SaveTuningPreference(ETuningField Field)
{
    if (bLoadingFlightPreferences || bFlightTest || !HasActorBegunPlay()) return;
    const FString Path = PreferencesPath();
    FConfigFile Config; Config.Read(Path); Config.bCanSaveAllSections = true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    // Control authority persists globally, not under [Tuning].
    const TCHAR* Section = born2flap::tuning::IsControlField(Field) ? TEXT("Controls") : TEXT("Tuning");
    Config.SetFloat(Section, born2flap::tuning::Key(Field), GetTuning(Field));
    Config.Write(Path);
}

void ABorn2FlapFlightPawn::SaveFlightPreferences()
{
    if (bFlightTest) return; // Saved-settings diagnostics are read-only.
    const FString Path=PreferencesPath();
    FConfigFile Config; Config.Read(Path); Config.bCanSaveAllSections=true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path),true);
    Config.SetFloat(TEXT("Controls"),TEXT("Expo"),ControlExpo);
    Config.SetBool(TEXT("Flight"),TEXT("FpvAirView"),bFpvAirView);
    Config.SetFloat(TEXT("Flight"),TEXT("FpvCameraAngle"),FpvCameraAngleDeg);
    Config.SetBool(TEXT("Flight"),TEXT("FreeLookInvert"),bFreeLookInvert);
    Config.SetBool(TEXT("Mobile"),TEXT("InvertPitch"),bMobileInvertPitch);
    Config.SetInt64(TEXT("Mobile"),TEXT("ThrottleStick"),MobileThrottleStick);
    Config.SetInt64(TEXT("Mobile"),TEXT("RollStick"),MobileRollStick);
    Config.SetBool(TEXT("Avatar"),TEXT("Enabled"),bAvatarEnabled);
    Config.SetInt64(TEXT("Avatar"),TEXT("Person"),AvatarPerson);
    Config.SetBool(TEXT("Flight"),TEXT("CoupledThrottle"),bCoupledThrottle);
    Config.SetFloat(TEXT("Flight"),TEXT("BodyMassKg"),BodyMassKg);
    Config.SetFloat(TEXT("Flight"),TEXT("CgOffsetMm"),CgOffsetMm);
    Config.SetInt64(TEXT("Flight"),TEXT("BirdModel"),BirdModel);
    Config.SetBool(TEXT("Flight"),TEXT("ReplaySpirits"),bReplaySpirits);
    Config.SetBool(TEXT("Flight"),TEXT("TrickToasts"),bShowTrickToasts);
    Config.SetFloat(TEXT("Flight"),TEXT("Safety"),FlightSafety);
    Config.SetFloat(TEXT("Audio"),TEXT("WingbeatVolume"),WingbeatVolume);
    Config.SetFloat(TEXT("Audio"),TEXT("FootstepVolume"),FootstepVolume);
    Config.SetDouble(TEXT("Controls"),TEXT("SpeedModifier"),Desktop.speedModifier);
    Config.SetDouble(TEXT("Simulation"),TEXT("SolverTolerance"),SolverTolerance);
    Config.SetInt64(TEXT("Simulation"),TEXT("SolverMaxIterations"),SolverMaxIterations);
    Config.SetInt64(TEXT("Simulation"),TEXT("SolverRateHz"),SolverRateHz);
    Config.SetDouble(TEXT("Simulation"),TEXT("WakeShedHz"),WakeShedHz);
    Config.SetInt64(TEXT("Simulation"),TEXT("AeroDetail"),AeroDetail);
    Config.SetInt64(TEXT("Simulation"),TEXT("WakeModel"),WakeModel);
    Config.SetInt64(TEXT("Simulation"),TEXT("StripResolution"),StripResolution);
    for(int32 Axis=0;Axis<3;++Axis)
        Config.SetDouble(TEXT("Mouse"),*FString::Printf(TEXT("Gain%d"),Axis),MouseGains[Axis]);
    for(uint8 I=0;I<uint8(ETuningField::Count);++I)
    {
        const ETuningField Field=ETuningField(I);
        if (born2flap::tuning::IsControlField(Field)) continue;
        Config.SetFloat(TEXT("Tuning"),born2flap::tuning::Key(Field),GetTuning(Field));
    }
    for(uint8 I=0;I<uint8(ETuningField::Count);++I)
    {
        const ETuningField Field=ETuningField(I);
        if (born2flap::tuning::IsControlField(Field))
            Config.SetFloat(TEXT("Controls"),born2flap::tuning::Key(Field),GetTuning(Field));
    }
    Config.Write(Path);
}
void ABorn2FlapFlightPawn::SetMouseGain(int32 Axis,float Gain)
{
    if(Axis>=0 && Axis<3 && FMath::IsFinite(Gain)) MouseGains[Axis]=FMath::Clamp(Gain,-2.f,2.f);
    Desktop.mouseRoll=Desktop.mousePitch=Desktop.mouseYaw=0;
}
void ABorn2FlapFlightPawn::OpenFlightSettings()
{
    if(bBrainSettingsOpen || !GEngine || !GEngine->GameViewport) return;
    auto* PC=Cast<APlayerController>(GetController());
    if(!PC || (RcController && RcController->IsPanelOpen())) return;
    Desktop.mouseRoll=Desktop.mousePitch=Desktop.mouseYaw=0;

    // Brain path: the settings panel is authored by the Ruby Brain; just flag it
    // open and hand the mouse to UMG (no native actor to spawn).
    if (ABorn2FlapGameMode* GM = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
    {
        if (GM->IsBrainActive())
        {
            bBrainSettingsOpen = true;
            PC->bShowMouseCursor = true;
            FInputModeUIOnly Mode;
            Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
            PC->SetInputMode(Mode);
            PC->FlushPressedKeys();
            return;
        }
    }

    // BRAIN-REQUIRED: the F8 flight desk is authored by the Ruby Brain — there
    // is no native panel to spawn. If the Brain is missing, surface the error
    // and leave the minimal engine console as the only fallback surface.
    UE_LOG(LogTemp, Error,
        TEXT("OpenFlightSettings: Ruby Brain NOT attached — the flight desk cannot render. Press ~ for the minimal recovery console."));
    if (GEngine)
        GEngine->AddOnScreenDebugMessage(uint64(0xB2F0F8), 10.f, FColor::Red,
            TEXT("BRAIN OFFLINE — F8 flight desk unavailable. Press ~ for the minimal recovery console."));
}
void ABorn2FlapFlightPawn::CloseFlightSettings()
{
    if (bBrainSettingsOpen)
    {
        bBrainSettingsOpen = false;
        SaveFlightPreferences();
        if (auto* PC = Cast<APlayerController>(GetController()))
        { PC->bShowMouseCursor = false; PC->SetInputMode(FInputModeGameOnly()); PC->FlushPressedKeys(); }
        return;
    }
    if(!bBrainSettingsOpen) return;
    SaveFlightPreferences();
    if(auto* PC=Cast<APlayerController>(GetController()))
    { PC->bShowMouseCursor=false; PC->SetInputMode(FInputModeGameOnly()); PC->FlushPressedKeys(); }
    Desktop.mouseRoll=Desktop.mousePitch=Desktop.mouseYaw=0;
}
void ABorn2FlapFlightPawn::OpenPoiOverlay()
{
    if(bBrainPoiOpen || !GEngine || !GEngine->GameViewport) return;
    auto* PC=Cast<APlayerController>(GetController());
    if(!PC) return;
    Desktop.mouseRoll=Desktop.mousePitch=Desktop.mouseYaw=0;

    // Brain path: the POI overlay is authored by the Ruby Brain (F8 flag); no
    // native actor to spawn.
    if (ABorn2FlapGameMode* GM = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
    {
        if (GM->IsBrainActive())
        {
            bBrainPoiOpen = true;
            PC->bShowMouseCursor = true;
            FInputModeUIOnly Mode;
            Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
            PC->SetInputMode(Mode);
            PC->FlushPressedKeys();
            return;
        }
    }

    // BRAIN-REQUIRED: the POI overlay is authored by the Ruby Brain — there is
    // no native overlay actor to spawn. The minimal engine console stays the
    // only fallback surface when the Brain is missing.
    UE_LOG(LogTemp, Error,
        TEXT("OpenPoiOverlay: Ruby Brain NOT attached — the POI overlay cannot render. Press ~ for the minimal recovery console."));
}
void ABorn2FlapFlightPawn::ClosePoiOverlay()
{
    if (bBrainPoiOpen)
    {
        bBrainPoiOpen = false;
        if (auto* PC = Cast<APlayerController>(GetController()))
        { PC->bShowMouseCursor = false; PC->SetInputMode(FInputModeGameOnly()); PC->FlushPressedKeys(); }
        return;
    }
    if(auto* PC=Cast<APlayerController>(GetController()))
    { PC->bShowMouseCursor=false; PC->SetInputMode(FInputModeGameOnly()); PC->FlushPressedKeys(); }
    Desktop.mouseRoll=Desktop.mousePitch=Desktop.mouseYaw=0;
}
void ABorn2FlapFlightPawn::RefreshPois()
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

void ABorn2FlapFlightPawn::SelectPoi(int32 Index)
{
    if(POIs.IsEmpty()) return;
    SelectedPoi=FMath::Clamp(Index,0,POIs.Num()-1);
    // An explicit POI choice supersedes the Alt+R respawn mark, so subsequent
    // R resets return to the chosen point instead of the stale mark.
    bMarkedRespawnValid = false;
    ResetFlight();
}

void ABorn2FlapFlightPawn::UpsertRespawnPoi()
{
    if (!bMarkedRespawnValid)
        return;
    FBorn2FlapPoi P;
    P.Key = TEXT("poi.last_reset");
    P.Position = MarkedRespawnPos;
    P.Yaw = float(MarkedRespawnRot.Yaw);
    // The dynamic "last reset location" entry is always the first list item; a
    // re-mark updates it in place rather than stacking duplicate entries.
    if (POIs.IsValidIndex(0) && POIs[0].Key == TEXT("poi.last_reset"))
    {
        POIs[0] = P;
    }
    else
    {
        POIs.Insert(P, 0);
    }
    SelectedPoi = 0;
}
void ABorn2FlapFlightPawn::SetReplaySpiritsEnabled(bool bOn)
{
    bReplaySpirits = bOn;
    SaveFlightPreferences();
    if (auto* Racing = Cast<ABorn2FlapRacingManager>(
            UGameplayStatics::GetActorOfClass(GetWorld(), ABorn2FlapRacingManager::StaticClass())))
    {
        Racing->SetSpiritsEnabled(bOn);
    }
}
void ABorn2FlapFlightPawn::DeleteReplaySpirits()
{
    if (auto* Racing = Cast<ABorn2FlapRacingManager>(
            UGameplayStatics::GetActorOfClass(GetWorld(), ABorn2FlapRacingManager::StaticClass())))
    {
        Racing->DeleteAllSpirits();
    }
}
void ABorn2FlapFlightPawn::EndPlay(const EEndPlayReason::Type Reason)
{
    PhysicsLoads.Reset();
    UDebugDrawService::Unregister(VectorOverlayHandle);
    CloseFlightSettings();
    ClosePoiOverlay();
    if (PanelKeyProcessor.IsValid() && FSlateApplication::IsInitialized())
        FSlateApplication::Get().UnregisterInputPreProcessor(PanelKeyProcessor);
    PanelKeyProcessor.Reset();
    Super::EndPlay(Reason);
}