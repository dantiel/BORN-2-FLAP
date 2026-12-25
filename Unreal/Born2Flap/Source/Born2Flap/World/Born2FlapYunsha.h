#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Born2FlapWeather.h"
#include "Born2FlapYunsha.generated.h"

class UMaterialInstanceDynamic;
class UAudioComponent;
class ACameraActor;

// The map owns persistent scenery. This actor directs the living air, pigment,
// seasonal mirror-wadis and wind-harp. All positions are in Unreal centimetres.
UCLASS()
class BORN2FLAP_API ABorn2FlapYunsha : public AActor
{
    GENERATED_BODY()
public:
    ABorn2FlapYunsha();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    UFUNCTION(BlueprintCallable, Category="Yunsha") static double GroundHeight(double X, double Y);
    UFUNCTION(BlueprintCallable, Category="Yunsha") static bool SpringContains(double X, double Y);
    // Generation-time GPU wind bake: run the GPU wind field over the whole
    // 6 km map at several time instants and return the time-averaged surface
    // wind as a flat Resolution*Resolution array (R/G = wind m/s, B = magnitude).
    UFUNCTION(BlueprintCallable, Category="Yunsha") static TArray<FLinearColor> BakeSurfaceWind(int32 Resolution=256, int32 TimeSamples=8, float TimeStep=2.0, float Speed=2.5, float Gust=2.0, float HeadingDeg=35.0);
    static FVector SoaringWind(const FVector& P, double Time, const FBorn2FlapConditions& Conditions, FVector Ambient);
    static double CanyonCentre(double Y);
    static double CanyonWidth(double Y);
private:
    UPROPERTY() TArray<TObjectPtr<UMaterialInstanceDynamic>> Pigments;
    UPROPERTY() TObjectPtr<class UInstancedStaticMeshComponent> LiftMotes;
    UPROPERTY() TObjectPtr<UAudioComponent> Harp;
    UPROPERTY() TObjectPtr<UAudioComponent> Bell;
    UPROPERTY() TObjectPtr<ACameraActor> TestCamera;
    float Elapsed=0, BellCooldown=0;
    int32 CaptureStage=0, CaptureFrames=0;
    float CaptureReadyAt=0;
    bool bTest=false, bPassed=true, bCapturePending=false;
    void ValidateWorld();
};

UCLASS()
class BORN2FLAP_API ABorn2FlapYunshaBatch : public AActor
{
    GENERATED_BODY()
public:
    ABorn2FlapYunshaBatch();
    virtual void BeginPlay() override;
    UPROPERTY(VisibleAnywhere, BlueprintReadOnly) TObjectPtr<class UInstancedStaticMeshComponent> Instances;
};