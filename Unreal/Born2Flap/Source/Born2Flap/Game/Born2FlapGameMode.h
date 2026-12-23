#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "Born2FlapPoi.h"
#include "World/Born2FlapWeather.h"
#include "UI/Born2FlapMenuSettings.h"
#include "Input/Born2FlapRcController.h"
#include "Born2FlapGameMode.generated.h"

class UBorn2FlapRadioStation;
class ABorn2FlapSplash;
class ABorn2FlapUIBridge;
class AStaticMeshActor;
class UMaterialInstanceDynamic;
class UTexture2D;
class IInputProcessor;
class FJsonObject;
class UBorn2FlapDLCSubsystem;

UCLASS()
class BORN2FLAP_API ABorn2FlapGameMode : public AGameModeBase
{
    GENERATED_BODY()
  public:
    ABorn2FlapGameMode();
    virtual void InitGame(const FString &MapName, const FString &Options, FString &ErrorMessage) override;
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void RestartPlayerAtPlayerStart(AController* NewPlayer, AActor* StartSpot) override;
    virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
    int32 GetGatesPassed() const { return GatesPassed; }
    int32 GetGateCount() const { return Gates.Num(); }
    bool IsNatureLevel() const { return bNatureLevel; }
    // Gate-race telemetry (Training course). RaceTime runs while the bird is
    // airborne; a completed lap stops it and records the best time.
    double GetRaceTime() const { return RaceTime; }
    double GetBestLapTime() const { return BestLapTime; }
    bool IsRaceComplete() const { return Gates.Num() > 0 && GatesPassed >= Gates.Num(); }
    bool IsCoastLevel() const { return bCoastLevel; }
    bool IsHarvestWatch() const { return bHarvestWatch; }
    bool IsAirportBirdControl() const { return bAirportBirdControl; }
    bool IsDesertLevel() const { return bDesertLevel; }
    bool IsVoidLevel() const { return bVoidLevel; }
    bool IsAirportLevel() const { return bAirportLevel; }
    bool IsMenuOpen() const { return bMenuOpen; }
    bool IsMenuMode() const { return bMenuMode; }
    bool IsWater(double X,double Y) const;
    double WaterHeight() const;
    FVector WindAt(const FVector& P,double Time) const;
    // Cheap wind for foliage/insects (base field + gust only). See
    // Born2FlapWeather::WindLite — no obstacle/wave/occlusion terms.
    FVector WindAtLite(const FVector& P,double Time) const;
    FString GetLevelId() const { return bAirportLevel ? TEXT("Murex") : bDesertLevel ? TEXT("Yunsha") : bVoidLevel ? TEXT("NeonAbyss") : (bCoastLevel ? TEXT("Shiomori") : (bNatureLevel ? TEXT("Ravenstonefield") : TEXT("Training"))); }
    const FBorn2FlapConditions& GetConditions() const { return Conditions; }
    // Live weather desk: push new conditions into the running world. Every
    // weather-sensitive system reads GetConditions() per frame (wind field,
    // soundscape, insects, foliage, desert optics), so one assignment re-tunes
    // them all; the weather actor re-dresses the sky/light/fog/precipitation
    // stage art on its next tick. Persisting callers (menu) Save() first; the
    // console desk stays transient.
    void ApplyConditionsLive(const FBorn2FlapConditions& NewConditions);
    double GroundHeight(double X, double Y) const;
    // Flight surface for ground effect: the height of whatever lies directly
    // below a point — terrain/building tops on land, the (animated) water
    // surface over open water. Waves read through the ocean director's live
    // Gerstner sampler, so a swell crest produces ground effect like a hill.
    double SurfaceHeight(double X, double Y, double Time) const;
    bool HasRadioTrack() const;
    // Radio station (owned here) — the menu reads/writes its user volume.
    UBorn2FlapRadioStation* GetRadioStation() const { return RadioStation; }
    // Points of interest: named reset/launch points per level. The start point
    // is chosen in the level-select menu (?PoiKey=/?PoiNum=) and resolved here.
    const TArray<FBorn2FlapPoi>& GetPOIs() const { return POIs; }
    int32 GetInitialPoiIndex() const;
    // In-level scenario switch (menu SCENARIOS tab): 0 = free flight, 1+ = this
    // world's scenario list index. Tears down the active scenario actor, flips the
    // mode flags, re-spawns the new scenario (if any), refreshes the launch-point
    // list and re-places the bird. No level travel — the switch is immediate.
    void SetScenario(int32 ScenarioIndex);

    // Main menu / level selector. On a plain boot (no explicit level) it shows
    // after the splash; from inside a level the player re-opens it with F10.
    void ShowMainMenu(bool bInLevel);
    void CloseMainMenu();

    // --- Ruby Brain / UMGHAML (the live UI authoring path) ------------------
    // True once the Ruby Brain process is running and the C++ bridge is the
    // single UMG host: native panels (cockpit/menu/poi/radio/splash) stay
    // dormant and the Brain authors them from BuildBrainTelemetry().
    bool IsBrainActive() const;
    // Handle a semantic action emitted by the Brain-authored UMG tree (the
    // renderer into game logic). Includes the POI
    // overlay handler so the Ruby path and the native path share one behaviour.
    void HandleBrainAction(const FString& Action, float Value, const FString& Text);
    // Route an imperative command (the Ruby Brain's outbound channel) into game
    // logic. Non-time-critical flow control only; the per-tick simulation stays
    // in C++. Extend this dispatch table to expose new hooks for Ruby modding.
    void HandleBrainCommand(const FString& Name, const TSharedPtr<FJsonObject>& Payload);
    // Full JSON telemetry for the Brain: panel visibility + menu catalog + POI
    // list + radio + RC + splash + flight readouts (single source of truth).
    FString BuildBrainTelemetry() const;
    // Menu world-select state (authored by the Brain).
    int32 GetMenuWorldIndex() const { return MenuWorldIndex; }
    const TMap<FString, FBorn2FlapConditions>& GetMenuLevelConditions() const { return MenuLevelConditions; }

  private:
    born2flap::FMenuSettings BrainPreferences;
    TUniquePtr<FBorn2FlapRcController> BrainRc;
    void PopulatePOIs();
    void AddPoi(const FString& Key, double X, double Y, float Clearance = 80.f);
    void AddPoi(const FString& Key, const FVector& Position, float Yaw = 0.f);

  private:
    void UpdateGateColors();
    UBorn2FlapDLCSubsystem* GetDLC() const;

    TArray<FVector> Gates;
    UPROPERTY(Transient)
    TArray<TObjectPtr<AStaticMeshActor>> GateActors;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UMaterialInstanceDynamic>> GateMaterials;
    // Keep inactive artwork alive across garbage collection and flight resets.
    // TObjectPtr alone is not a GC root without a reflected property.
    UPROPERTY(Transient)
    TArray<TObjectPtr<UTexture2D>> GateRedTextures;    // active-gate artwork (4 variants)
    UPROPERTY(Transient)
    TArray<TObjectPtr<UTexture2D>> GateGreenTextures;  // passed-gate artwork (3 variants)
    UPROPERTY(Transient)
    TArray<TObjectPtr<UTexture2D>> GateQuasiTextures;  // ahead/ghost artwork (4 distance tiers)
    TArray<int32> GateRedVariant;     // per-gate random red pick
    TArray<int32> GateGreenVariant;   // per-gate random green pick
    int32 GatesPassed = 0;
    TArray<FBorn2FlapPoi> POIs;
    FString InitialPoiKey;    // ?PoiKey= travel token from the level-select menu
    int32 InitialPoiNumber = 0; // ?PoiNum= (gates), 0 = none
    bool bNatureLevel = true;
    bool bCoastLevel = false;
    bool bHarvestWatch = false;
    bool bVoidLevel = false;
    bool bDesertLevel = false;
    bool bAirportLevel = false;
    bool bAirportBirdControl = false;
    FBorn2FlapConditions Conditions;
    UPROPERTY() TObjectPtr<ABorn2FlapWeather> WeatherActor;
    float CoastTestTime=0;
    int32 CoastCaptureStage=0;
    UPROPERTY(Transient)
    TObjectPtr<UBorn2FlapRadioStation> RadioStation;

    // Active scenario actor (airport bird control only — the coast harvest-watch
    // flock is ambient and stays spawned). Destroyed/re-spawned on in-level
    // scenario switches.
    UPROPERTY(Transient)
    TObjectPtr<AActor> ScenarioActor;

    // Ruby Brain bridge — when active it is the single UMG host (native panels
    // are suppressed and the Brain authors the full dashboard).
    UPROPERTY(Transient)
    TObjectPtr<ABorn2FlapUIBridge> BrainBridge;

    // Menu world-select state (authored by the Brain).
    int32 MenuWorldIndex = 0;
    int32 MenuPage = 0;
    int32 SettingsPage = 0;
    int32 PrefsPage = 0;
    int32 RcPage = 0;
    // Servo-desk UI state for the Brain-authored tuning editor: the selected
    // servo preset (born2flap::servo::Presets index) or -1 = CUSTOM/manual.
    // Runtime-only; editing any servo/battery knob by hand flips it back to -1.
    int32 BrainServoPreset = -1;
    // Menu view persistence: F10 re-opens on the page (and FLIGHT DESK
    // sub-tab) the player last had open. The Brain-authored tree is rebuilt
    // on close, so NavPage / SettingsPage survive here across open/close.
    int32 MenuNavPage = 0;
        TMap<FString, FBorn2FlapConditions> MenuLevelConditions;
        TMap<FString, int32> MenuSelectedPoi;
        // Open-worlds flow: 0 = all-maps picker, 1 = selected world's overview
        // (tabs + FLY). Scenario choice per world (0 = free flight, 1+ = the
        // world's scenario list index) — picked on the SCENARIOS tab.
        int32 MenuWorldStage = 0;
        TMap<FString, int32> MenuSelectedScenario;
    // DLC delete confirmation: the world id armed by menu.delete.<id>, awaiting
    // menu.confirm_delete.<id>. Empty = no confirmation pending. The Brain turns
    // this into an inline "DELETE? CONFIRM / CANCEL" row on the world's card.
    FString PendingDeleteWorld;
    bool bMenuInLevel = false;

    // Startup splash (image + loading bar), shown on real launches only.
    UPROPERTY(Transient)
    TObjectPtr<ABorn2FlapSplash> SplashWidget;
    float SplashElapsed = -1.f;


    // Main menu / level selector state, opened once the splash fades on a
    // plain boot (no ?Level=, no ?SkipMenu=1). Selecting a level re-opens with
    // SkipMenu. F10 re-opens it from inside a level. The visible surface is
    // ALWAYS authored by the Ruby Brain (UMGHAML); there is no native menu.
    bool bSkipMenu = false;
    bool bMenuOpen = false;
    // APP SETTINGS subview (Brain path): opened from the menu without closing
    // it; the Ruby dashboard renders Preferences while this flag is set.
    bool bBrainPrefsOpen = false;

    // True when a plain interactive boot lands on the minimal Entry map (the
    // home screen). No world geometry or bird is built — a real level only
    // loads when the player selects a world and clicks FLY (OpenLevel).
    bool bMenuMode = false;

    // Slate pre-processor: captures F10 while the menu is open (UIOnly input
    // mode routes the key away from PlayerInput). Registered in BeginPlay.
    TSharedPtr<IInputProcessor> MenuKeyProcessor;

    // Gate-race state (Training course).
    bool bRaceRunning = false;
    double RaceTime = 0;
    double BestLapTime = 0;
};