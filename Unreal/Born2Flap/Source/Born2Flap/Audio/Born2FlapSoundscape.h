#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Born2FlapSoundscape.generated.h"
class UAudioComponent;
class USoundWave;
class UBorn2FlapAudioSynth;
UCLASS()
class BORN2FLAP_API ABorn2FlapSoundscape : public AActor
{
    GENERATED_BODY()
public:
    ABorn2FlapSoundscape();
    virtual void BeginPlay() override;
    virtual void Tick(float Dt) override;
    bool ValidateAudio() const;
private:
    void DriveAmbient(const FVector& Wind, float WindSpeed, float Uplift, float InDuck, float InShelter);
    UPROPERTY() TObjectPtr<UAudioComponent> Bed;
    UPROPERTY() TObjectPtr<UAudioComponent> Rain;
    UPROPERTY() TObjectPtr<UAudioComponent> Surf;
    UPROPERTY() TObjectPtr<UAudioComponent> Wildlife;
    UPROPERTY() TObjectPtr<UBorn2FlapAudioSynth> AmbientSynth;
    UPROPERTY() TObjectPtr<USoundWave> DayCall;
    UPROPERTY() TObjectPtr<USoundWave> NightCall;
    FString Level;
    FRandomStream Random{68051};
    float NextCall=5, Shelter=0, Duck=1.f;
    FVector PrevWind=FVector::ZeroVector;
    float WindSlew=0.f;   // smoothed |dWind/dt| — gust/veer onset (0..1)
    float Exposure=0.f;   // spectator altitude above surface, smoothed (0..1)
    bool bStarted=false;
};