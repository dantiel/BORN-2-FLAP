// BORN 2 FLAP — Shiomori Bay coastal water system.
//
// AShiomoriWaterDirector is the central coordinator for the coastal water.
// It OWNS the global ocean parameters and the Material Parameter Collection
// binding, and pushes the single source of truth every frame. It does not
// simulate anything expensive — subsystems (breakers, foam, spray, local sims)
// read from it instead of duplicating global logic.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Water/Born2FlapWater.h"
#include "Born2FlapWaterDirector.generated.h"

class UMaterialParameterCollection;
class UMaterialParameterCollectionInstance;
class AWaterBodyOcean;
class UGerstnerWaterWaves;
class UNiagaraComponent;
class UNiagaraSystem;

UCLASS(BlueprintType)
class BORN2FLAP_API AShiomoriWaterDirector : public AActor
{
    GENERATED_BODY()

public:
    AShiomoriWaterDirector();

    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;

    // Shared water-surface query used by gameplay systems (flight pawn, foam
    // emitters). Returns world Z (cm) of the animated surface at (X,Y).
    UFUNCTION(BlueprintCallable, Category = "Water")
    float GetWaterHeightAt(float X, float Y) const;

    UFUNCTION(BlueprintPure, Category = "Water")
    float GetOceanLevel() const { return Parameters.OceanLevel; }

    UFUNCTION(BlueprintPure, Category = "Water")
    FOceanParameters GetParameters() const { return Parameters; }

    // Static snapshot of the live ocean parameters, published every Tick so
    // world-less consumers (the analytic wind field) can sample the SAME
    // Gerstner surface the visible sea uses. Null-safe: returns still-water
    // height (OceanLevel) when no director has ever ticked.
    static double SampleWaveHeightStatic(double X, double Y, double Time);
    static FOceanParameters CachedOcean;

    // Central accessor (spawned once by ABorn2FlapGameMode on coast levels).
    static AShiomoriWaterDirector* Get(const UWorld* World);

    // --- Volcanic rock registry -------------------------------------------
    // Gathered once at BeginPlay from actors tagged "ShiomoriVolcanic" (the
    // shiomori_volcanic.py outcrops, islet stacks, beach rocks, shoal ledges).
    // The surf strip samples these for wave-rock shatter; the director detects
    // open-water crest passages over piercing rocks and throws a pooled
    // Niagara rock-burst (teal water column + white foam cloud).
    struct FRockInfo
    {
        double X = 0.0, Y = 0.0;              // world XY (cm)
        float TopZ = 0.0f;                    // highest point (cm)
        float Radius = 100.0f;                // horizontal half-footprint (cm)
        float ShoreDist = 0.0f;               // Y - Shore(X): distance into the wave field
    };
    const TArray<FRockInfo>& GetRocks() const { return Rocks; }

    // Throw a one-shot rock spray burst (NS_SurfRockSpray) at rock RockIndex.
    // Pooled: up to 12 recycled Niagara components, self-deactivating.
    void BurstRockSpray(int32 RockIndex);

protected:
    void ApplyParameters();      // push the full parameter set into the MPC
    void PushDynamic(float Time); // per-frame time / LOD / quality updates
    void SpawnNativeOcean();     // native UE5 Water system ocean + Gerstner waves
    void HideLegacyOceanMesh();  // hide the old flat translucent SM_OceanGrid
    void GatherRocks();          // collect tagged volcanic rock actors once
    void UpdateRockBreaks(float Dt); // open-water wave-over-rock burst detection

    // --- Rock spray state --------------------------------------------------
    TArray<FRockInfo> Rocks;
    TArray<float> RockPrevCoverage;
    TArray<float> RockCooldown;
    float RockUpdateAccum = 0.0f;
    // Per-pool-slot age since activation: force-deactivates stragglers so the
    // burst pool recycles even if an emitter's loop behavior idles it forever.
    TArray<float> RockBurstAge;
    UPROPERTY(Transient)
    TObjectPtr<UNiagaraSystem> RockBurstSystem;
    UPROPERTY(Transient)
    TArray<TObjectPtr<UNiagaraComponent>> RockBurstPool;

    // Authorable global ocean parameters. If ParametersAsset is set and loads,
    // its values override these inline defaults.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Water")
    FOceanParameters Parameters;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Water")
    TSoftObjectPtr<UOceanParametersAsset> ParametersAsset;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Water")
    TSoftObjectPtr<UMaterialParameterCollection> OceanMPC;

    // Strong reference to the loaded MPC. A soft reference + the world's weak
    // MPC-instance reference are NOT enough to keep the collection alive — GC
    // can collect it between BeginPlay and Tick, tripping
    // `check(Collection.IsValid())` in SetScalarParameterValue.
    UPROPERTY(Transient)
    TObjectPtr<UMaterialParameterCollection> LoadedMPC;

    UPROPERTY(Transient)
    TObjectPtr<UMaterialParameterCollectionInstance> MPCInstance;

    // Native UE5 Water ocean (AWaterBodyOcean + Single Layer Water). DISABLED:
    // on Shiomori (no Landscape, only procedural meshes) the spawned ocean
    // rendered invisible in the game build and its engine-foam band rendered
    // black, so the legacy translucent Gerstner grid is the visible surface.
    // The spawn path stays for a future heightfield-based re-enable.
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Water")
    bool bUseNativeOcean = false;

    // Native UE5 Water system: a real, tessellated Gerstner ocean body plus its
    // spectrum-based waves asset, replacing the flat translucent ocean grid.
    UPROPERTY(Transient)
    TObjectPtr<AWaterBodyOcean> OceanBody;

    UPROPERTY(Transient)
    TObjectPtr<UGerstnerWaterWaves> OceanWaves;

    // Dynamic instance of MI_OceanNative (engine Water_Material_Ocean with the
    // ocean-foam switch enabled). Wind drives absorption/foam/roughness live.
    UPROPERTY(Transient)
    TObjectPtr<UMaterialInstanceDynamic> OceanMID;

    void PushOceanVisuals(); // wind-driven ocean MID updates

    float WindUpdateAccum = 0.0f;
    float ParamPushAccum = 0.0f;
    float TimeSeconds = 0.0f;

    // Cached wind sample for the wind→ocean coupling. Sampled at a 0.25 s
    // cadence (the easing time constant is 1.5 s), eased every frame.
    FVector CachedWind = FVector::ZeroVector;
    float WindSampleAccum = 0.0f;
};