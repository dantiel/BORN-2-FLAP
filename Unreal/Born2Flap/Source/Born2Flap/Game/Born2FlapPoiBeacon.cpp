// Born2FlapPoiBeacon.cpp — implementation. See the header for the design note.

#include "Game/Born2FlapPoiBeacon.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

ABorn2FlapPoiBeacon::ABorn2FlapPoiBeacon()
{
    PrimaryActorTick.bCanEverTick = false;

    Root = CreateDefaultSubobject<USceneComponent>(TEXT("PoiRoot"));
    SetRootComponent(Root);

    // A flat highlight circle (disc) marks the spot from above — no glowing
    // blob, no external mesh/material, so it survives a clean cook and every
    // level. The engine's basic cylinder scaled paper-thin reads as a circle.
    Disc = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("PoiDisc"));
    Disc->SetupAttachment(Root);
    Disc->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Disc->SetCastShadow(false);
    if (UStaticMesh* Cyl = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder")))
    {
        Disc->SetStaticMesh(Cyl);
    }
    // Cylinder radius is 50 cm; scale X/Y to the desired radius, Z thin.
    Disc->SetRelativeScale3D(FVector(16.f, 16.f, 0.02f)); // radius 800 cm
    if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial")))
    {
        DiscMaterial = UMaterialInstanceDynamic::Create(Base, this);
        Disc->SetMaterial(0, DiscMaterial);
        DiscMaterial->SetVectorParameterValue(TEXT("Color"), BaseColor);
    }

    // The floating name. Text render needs no material and matches the existing
    // generated signage (Sign() in Born2FlapRavenLandmarks.cpp).
    Label = CreateDefaultSubobject<UTextRenderComponent>(TEXT("PoiLabel"));
    Label->SetupAttachment(Root);
    Label->SetRelativeLocation(FVector(0, 0, 900));
    Label->SetWorldSize(140.f);
    Label->SetHorizontalAlignment(EHTA_Center);
    Label->SetVerticalAlignment(EVRTA_TextCenter);
    Label->SetTextRenderColor(FColor(212, 202, 169));
    Label->SetCastShadow(false);
    Label->SetMobility(EComponentMobility::Movable);
    Label->bAlwaysRenderAsText = true;
}

void ABorn2FlapPoiBeacon::Initialize(const FString& InLabel, const FVector& InPosition)
{
    SetActorLocation(InPosition);
    Label->SetText(FText::FromString(InLabel));
    SetSelected(false);
}

void ABorn2FlapPoiBeacon::SetSelected(bool bSelected)
{
    // The active reset point reads white-hot; inactive points stay cinnabar.
    Label->SetTextRenderColor(bSelected ? FColor(255, 244, 214) : FColor(212, 202, 169));
    const FLinearColor C = bSelected ? FLinearColor(1.f, 0.95f, 0.75f) : BaseColor;
    if (DiscMaterial)
        DiscMaterial->SetVectorParameterValue(TEXT("Color"), C);
}

void ABorn2FlapPoiBeacon::SetMarkerColor(const FLinearColor& InColor)
{
    BaseColor = InColor;
    if (DiscMaterial)
        DiscMaterial->SetVectorParameterValue(TEXT("Color"), InColor);
}

void ABorn2FlapPoiBeacon::SetMarkerRadius(float RadiusCm)
{
    const float S = FMath::Max(RadiusCm / 50.f, 0.1f);
    Disc->SetRelativeScale3D(FVector(S, S, 0.02f));
}