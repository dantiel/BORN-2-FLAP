#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Game/AirportBirdControlSimulation.h"
#include "Born2FlapAirportBirdControl.generated.h"

class USkeletalMeshComponent;
class UAnimSequence;
class UInstancedStaticMeshComponent;
class UStaticMeshComponent;
class UMaterialInstanceDynamic;

// The Murex aerodrome bird-strike scenario actor. Drives the AirportBirdControl
// simulation (header-only), spawns the bird flock (crow skeleton re-skinned and
// scaled into crows/gulls/pigeons/starlings) and the watch-sector beacons, and
// reports its HUD strings. Mirrors ABorn2FlapHarvestWatch.
UCLASS()
class BORN2FLAP_API ABorn2FlapAirportBirdControl : public AActor
{
    GENERATED_BODY()
public:
    ABorn2FlapAirportBirdControl();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    FString Status() const;
    FString SectorStatus() const;

private:
    void BuildBeacons();
    void PoseBirds();
    void Validate();
    UInstancedStaticMeshComponent* Group(const TCHAR* Mesh, const TCHAR* Material, bool Collision = false);

    UPROPERTY() TArray<TObjectPtr<USkeletalMeshComponent>> BirdMeshes;
    UPROPERTY() TArray<float> BirdScales;
    UPROPERTY() TObjectPtr<UAnimSequence> Eat;
    UPROPERTY() TObjectPtr<UAnimSequence> Look;
    UPROPERTY() TObjectPtr<UAnimSequence> Fly;
    UPROPERTY() TObjectPtr<UAnimSequence> Glide;
    UPROPERTY() TObjectPtr<UInstancedStaticMeshComponent> ZonePoles;
    UPROPERTY() TObjectPtr<UStaticMeshComponent> AlertBeacon;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> AlertBeaconMat;

    AirportBirdControl::FRound Round;
    float AnimationTime = 0.f, Accumulator = 0.f;
    bool bValidated = false;
};
