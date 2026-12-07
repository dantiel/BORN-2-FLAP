#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Born2FlapSurf.generated.h"
class UProceduralMeshComponent;
class UNiagaraComponent;
class UMaterialInstanceDynamic;
class UTexture2D;
class AShiomoriWaterDirector;

namespace Born2FlapSurf
{
    // Analytic coastline + travelling breaker front. Shared by the CPU spray
    // anchors AND mirrored 1:1 in the M_BreakingSurf WorldPositionOffset HLSL
    // (Tools/finish_weather_assets.py). Do not edit one side without the other.
    inline double Shore(double X)
    {
        return 10000+520*FMath::Sin(X*.00030+1.7)+300*FMath::Sin(X*.00105+4.2)
            +160*FMath::Sin(X*.0024+.6)+85*FMath::Sin(X*.0056+2.3)+45*FMath::Sin(X*.013+5.1);
    }
    inline double Front(double X,double Time,int Wave=0)
    {
        return 6100-FMath::Fmod(Time*640+Wave*2200+160*FMath::Sin(X*.0005),6600.);
    }
    inline float Wash(double X,double Time)
    {
        float Result=0;
        for(int I=0;I<3;++I) Result=FMath::Max(Result,float(FMath::Exp(-FMath::Square((Front(X,Time,I)-650)/950))));
        return Result;
    }
}

// A camera-following breaking-surf strip whose vertices are displaced entirely
// on the GPU (M_BreakingSurf WorldPositionOffset). The mesh is built ONCE as a
// flat grid; the CPU only repositions the actor to the camera column, updates
// the spray anchors, detects rock impacts, and pushes a rock DataTexture once.
// No per-frame mesh rebuild — this removes the 10-20 Hz CPU bottleneck and lets
// the sea render at full frame rate.
UCLASS()
class BORN2FLAP_API ABorn2FlapSurf : public AActor
{
    GENERATED_BODY()
public:
    ABorn2FlapSurf();
    virtual void BeginPlay() override;
    virtual void Tick(float Dt) override;
    bool ValidateGeometry() const;
private:
    void BuildSurfMesh(int32 NX, int32 NY, int32 Waves);
    void BuildRockTexture();

    UPROPERTY() TObjectPtr<UProceduralMeshComponent> Mesh;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SurfMID;
    UPROPERTY() TObjectPtr<UTexture2D> RockTex;
    // Foam-coloured spray: camera-local Niagara bursts riding the breaking
    // crest lip. Nine anchors (camera column ± 88 m at 22 m spacing).
    UPROPERTY() TArray<TObjectPtr<UNiagaraComponent>> SprayFX;
    // Water-coloured spray: teal droplets thrown off the wave face ahead of
    // the lip — the still-liquid part of the wave, not yet foamed.
    UPROPERTY() TArray<TObjectPtr<UNiagaraComponent>> WaterSprayFX;
    // Surf mist: a soft Niagara haze settling over the white-water wash.
    UPROPERTY() TObjectPtr<UNiagaraComponent> MistFX;
    // Surf foam: the secondary aerated-foam layer — a flat white wash ON the
    // water surface at each breaking crest (the fractal Kanagawa white-water
    // trail that persists after the lip collapses).
    UPROPERTY() TArray<TObjectPtr<UNiagaraComponent>> FoamFX;
    // Per-rock crest-passage hysteresis (aligned with the director's rock
    // registry): triggers exactly one rock burst per wave passage.
    TArray<float> RockLastPass;
    // Spray/mist/foam activation gates (9 foam spray + 9 water + 9 foam + 1 mist).
    TArray<bool> FxOn;
    int32 BuiltNX=0, BuiltNY=0, BuiltWaves=0;

    // Cached coast director + fluid-surface presence: the per-frame world-actor
    // iteration (TActorIterator) in AShiomoriWaterDirector::Get and
    // ABorn2FlapFluidWater::HasActiveSurface was the main per-frame CPU cost.
    UPROPERTY() TObjectPtr<AShiomoriWaterDirector> CachedDirector;
    float FluidCheckTimer = 0.0f;
    bool bCachedFluidFoam = false;
    double LastCX = 0.0;
    bool bHasCX = false;
};