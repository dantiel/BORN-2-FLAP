// Born2FlapPoiBeacon.h — a map marker: a flat highlight "circle" (disc) plus a
// floating label, replacing the old glowing point-light blob. Brightens when it
// is the currently-selected reset point. Used for POIs, the live bird ("the
// pilot in game") and the map selection preview — all via the same class.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Born2FlapPoiBeacon.generated.h"

class UStaticMeshComponent;
class UTextRenderComponent;
class UMaterialInstanceDynamic;

UCLASS()
class BORN2FLAP_API ABorn2FlapPoiBeacon : public AActor
{
    GENERATED_BODY()
  public:
    ABorn2FlapPoiBeacon();
    void Initialize(const FString& InLabel, const FVector& InPosition);
    // The selected reset point reads brighter/warmer so the player can see it.
    void SetSelected(bool bSelected);
    // Marker colour (bird = cyan, selection = white, POI = cinnabar).
    void SetMarkerColor(const FLinearColor& InColor);
    // Flat-disc radius in cm (the highlight circle's size).
    void SetMarkerRadius(float RadiusCm);

  private:
    UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> Root;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Disc;
    UPROPERTY(VisibleAnywhere) TObjectPtr<UTextRenderComponent> Label;
    UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> DiscMaterial;
    FLinearColor BaseColor{1.f, 0.62f, 0.24f}; // cinnabar
};
