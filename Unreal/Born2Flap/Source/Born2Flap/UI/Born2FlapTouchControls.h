#pragma once
// Born2FlapTouchControls.h — the mobile action bar + throttle lever overlay.
//
// Restores the top-right THROW/POI/CAM/MENU/HIDE icon bar and the bottom
// latched throttle lever that the legacy native cockpit (Born2FlapFlightHUD,
// now under Deprecated/) owned before the Ruby Brain took over cockpit
// authoring. The Brain authors the cockpit/radio/rc/poi panels; this actor
// only owns the two touch affordances that were never ported to UMGHAML.
// Spawned by ABorn2FlapGameMode::BeginPlay on mobile platforms.

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Born2FlapTouchControls.generated.h"

class UBorn2FlapUIRenderer;
class ABorn2FlapFlightPawn;

UCLASS()
class BORN2FLAP_API ABorn2FlapTouchControls : public AActor
{
    GENERATED_BODY()

public:
    ABorn2FlapTouchControls();

    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;

private:
    UFUNCTION()
    void HandleComponentAction(const FString& Action, float Value, const FString& Text);
    void BuildButtons();
    void BuildThrottle();
    void SyncButtons(bool bUIHidden);
    void SyncMenuVisibility(bool bMenuUp);

    // Action buttons float above the virtual joysticks (z-order 10 > 0) at the
    // top-right, clear of the bottom-corner sticks and the top-left readout.
    UPROPERTY() TObjectPtr<UBorn2FlapUIRenderer> ButtonRenderer;
    // Bottom-zero latched throttle lever, above the sticks at the throttle
    // stick's corner (its Y replaces the self-centring stick axis).
    UPROPERTY() TObjectPtr<UBorn2FlapUIRenderer> ThrottleRenderer;

    ABorn2FlapFlightPawn* CachedBird = nullptr;
    // Last throttle value the slider emitted, to sync an external reset back.
    float LastThrottleSlider = -1.f;
    bool bButtonsHidden = false;
    bool bMenuHidden = false;
    // Tracks the engine virtual-joystick visibility so we only toggle it on a
    // modal-surface change (menu / POI / map / settings), not every frame.
    bool bJoysticksVisible = true;
};