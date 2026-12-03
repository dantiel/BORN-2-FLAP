#pragma once
#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "Born2FlapHUD.generated.h"
class FBorn2FlapRcController;
class ABorn2FlapFlightPawn;
class ABorn2FlapRacingManager;
UCLASS()
class BORN2FLAP_API ABorn2FlapHUD : public AHUD
{
    GENERATED_BODY()
  public:
    virtual void BeginPlay() override;
    virtual void DrawHUD() override;

  private:
    // F9 toggles the whole control-input overlay on/off. What the overlay draws
    // is governed by the App Visual Settings, not a key cycle: RC STICKS
    // (ALWAYS ON / AUTO, default ALWAYS ON) and MOUSE INDICATOR (AUTO / OFF,
    // default AUTO). Both may show at once.
    bool bShowInputOverlay = true;
    bool bShowChannels = true;
    bool bShowFps = true;
    float SmoothedFps = 60.f;
    // Frame-rate independent display damping for the channel bars (THR/PIT/
    // YAW/ROLL) so the F2 window reads steadily instead of vibrating.
    float ChannelDisplay[4] = { 0.f, 0.f, 0.f, 0.f };
    // Mouse-indicator AUTO fade: world time of the last observed mouse-stick
    // change, plus the last sample used for delta detection.
    float LastMouseMoveTime = -1e6f;
    FVector2D LastMouseControl = FVector2D::ZeroVector;
    bool bMouseTrackInit = false;
    void DrawChannels(const ABorn2FlapFlightPawn& Bird);
    void DrawMouseIndicator(const ABorn2FlapFlightPawn& Bird, float FadeAlpha);
    void DrawInputSticks(const ABorn2FlapFlightPawn& Bird);
    void DrawRcPanel(const FBorn2FlapRcController &Rc);
    TWeakObjectPtr<ABorn2FlapRacingManager> CachedRacing;
};