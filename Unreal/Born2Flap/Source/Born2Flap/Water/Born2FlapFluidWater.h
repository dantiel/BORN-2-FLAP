#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Born2FlapFluidWater.generated.h"

class UNiagaraComponent;
class UNiagaraSystem;

// Desktop-only REAL fluid water: a Niagara Fluids Shallow-Water (heightfield)
// simulation that replaces the analytic Gerstner/WPO approximation with actual
// fluid dynamics (height + velocity advection, wave propagation, shore run-up,
// breaking, foam). The simulation runs in a Niagara Grid2D collection and is
// driven by the system duplicated from the engine's ShallowWater template into
// /Game/Shiomori/Fluid/NS_ShiomoriFluidWater.
//
// NOT available on mobile: Niagara Fluids needs Grid2D/Grid3D collections and
// data channels (compute-heavy, SM5), which mobile Niagara does not support.
// On mobile the legacy ABorn2FlapSurf GPU-WPO strip remains the fallback.
//
// Gated at compile time (PLATFORM_DESKTOP) AND at runtime via the console
// variable r.B2F.NiagaraFluidWater — so a single desktop build can A/B the
// fluid sim against the WPO fallback.
UCLASS()
class BORN2FLAP_API ABorn2FlapFluidWater : public AActor
{
    GENERATED_BODY()
public:
    ABorn2FlapFluidWater();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;

    // True when the fluid-sim path is active on this platform/build.
    static bool IsFluidWaterEnabled();

    // Convenience: spawn a fluid-water actor into World if the platform/branch
    // supports it. Returns null on mobile or when the toggle is off.
    static ABorn2FlapFluidWater* SpawnIfSupported(UWorld* World, FVector Location);

private:
    void SpawnFluidSim();
    void LogExposedParameters() const;

    // The duplicated ShallowWater system (project-owned, cookable).
    UPROPERTY(EditAnywhere, Category = "FluidWater")
    TSoftObjectPtr<UNiagaraSystem> FluidSystem;

    // Live Niagara component running the Grid2D fluid sim.
    UPROPERTY()
    TObjectPtr<UNiagaraComponent> FluidComponent;

    // Reposition the sim grid to track the camera's XY each frame (cheap
    // follow; full moving-window shifting needs Grid2D_SW_MovingWindow wiring
    // inside the system and is a follow-up).
    UPROPERTY(EditAnywhere, Category = "FluidWater")
    bool bFollowCamera = false;

    // Half-extent (cm) of the simulated surf zone around the sim origin.
    UPROPERTY(EditAnywhere, Category = "FluidWater", meta = (EditCondition = "!bFollowCamera"))
    FVector2D SimHalfExtent = FVector2D(6000.0f, 6000.0f);

    FVector LastCameraLocation = FVector::ZeroVector;
};
