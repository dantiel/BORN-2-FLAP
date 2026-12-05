#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Born2FlapFluidWater.generated.h"

class UNiagaraComponent;
class UNiagaraSystem;

// Desktop Niagara shallow-water grid transports secondary foam and spray.
// The original Gerstner ocean and curling surf mesh provide the visible water;
// the grid surface renderer stays hidden to avoid overlapping water surfaces.
// Mobile retains the analytic surf and legacy particle fallback.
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
    static bool HasActiveSurface(UWorld* World);

    // Convenience: spawn a fluid-water actor into World if the platform/branch
    // supports it. Returns null on mobile or when the toggle is off.
    static ABorn2FlapFluidWater* SpawnIfSupported(UWorld* World, FVector Location);

private:
    void SpawnFluidSim();
    void LogExposedParameters() const;
    void BindFoamSurface();
    float FoamBindTimer=0;
    TArray<TWeakObjectPtr<class UMaterialInstanceDynamic>> FoamSurfaceMaterials;
    FVector FoamBoundOrigin=FVector(1.e20);
    bool bFoamBoundEnabled=false;
    UPROPERTY() TObjectPtr<class UTextureRenderTarget2D> SurfRenderTarget;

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
    bool bFollowCamera = true;

    // Half-extent (cm) of the simulated surf zone around the sim origin.
    UPROPERTY(EditAnywhere, Category = "FluidWater", meta = (EditCondition = "!bFollowCamera"))
    FVector2D SimHalfExtent = FVector2D(6000.0f, 6000.0f);

    FVector LastCameraLocation = FVector::ZeroVector;
    bool bPositioned = false;
    float ReviewTime = 0;
    int32 ReviewShot = 0;
    UPROPERTY() TObjectPtr<class ACameraActor> ReviewCamera;
};
