#include "Game/Born2FlapAirportBirdControl.h"
#include "Game/Born2FlapGameMode.h"
#include "Flight/Born2FlapFlightPawn.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Components/SkeletalMeshComponent.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Kismet/GameplayStatics.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "InputCoreTypes.h"
#include "HAL/PlatformMisc.h"

using namespace AirportBirdControl;

namespace
{
const TCHAR* KindMaterial(EKind K)
{
    switch (K)
    {
    case EKind::Gull:    return TEXT("/Game/Shiomori/HarvestWatch/M_Feather");
    case EKind::Pigeon:  return TEXT("/Game/Shiomori/HarvestWatch/M_Raven");
    default:             return TEXT("/Game/Shiomori/HarvestWatch/Crow/M_Crow");
    }
}
float KindScale(EKind K)
{
    switch (K)
    {
    case EKind::Gull:     return 1.15f;
    case EKind::Pigeon:   return 0.70f;
    case EKind::Starling: return 0.50f;
    default:              return 1.0f;
    }
}
}

ABorn2FlapAirportBirdControl::ABorn2FlapAirportBirdControl()
{
    PrimaryActorTick.bCanEverTick = true;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("AirportBirdControlRoot"));
}

UInstancedStaticMeshComponent* ABorn2FlapAirportBirdControl::Group(const TCHAR* Mesh, const TCHAR* Material, bool Collision)
{
    auto* C = NewObject<UInstancedStaticMeshComponent>(this);
    C->SetupAttachment(RootComponent);
    C->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, Mesh));
    C->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, Material));
    C->SetCollisionProfileName(Collision ? TEXT("BlockAll") : TEXT("NoCollision"));
    C->SetMobility(EComponentMobility::Movable);
    C->RegisterComponent();
    return C;
}

void ABorn2FlapAirportBirdControl::BuildBeacons()
{
    ZonePoles = Group(TEXT("/Engine/BasicShapes/Cylinder"), TEXT("/Engine/BasicShapes/BasicShapeMaterial"), false);
    if (UMaterialInstanceDynamic* Mat = ZonePoles->CreateAndSetMaterialInstanceDynamic(0))
        Mat->SetVectorParameterValue(TEXT("Color"), FLinearColor(1.f, .62f, .18f));
    for (int32 Z = 0; Z < ZoneCount; ++Z)
    {
        const FVector& C = Zones[Z].Center;
        ZonePoles->AddInstance(FTransform(FRotator::ZeroRotator, C + FVector(0, 0, 700), FVector(.3f, .3f, 14.f)), true);
    }

    AlertBeacon = NewObject<UStaticMeshComponent>(this);
    AlertBeacon->SetupAttachment(RootComponent);
    AlertBeacon->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cone")));
    AlertBeacon->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    AlertBeacon->SetMobility(EComponentMobility::Movable);
    AlertBeacon->RegisterComponent();
    AlertBeaconMat = AlertBeacon->CreateAndSetMaterialInstanceDynamic(0);
    if (AlertBeaconMat)
        AlertBeaconMat->SetVectorParameterValue(TEXT("Color"), FLinearColor(.95f, .15f, .10f));
    AlertBeacon->SetWorldScale3D(FVector(2.4f, 2.4f, 6.f));
}

void ABorn2FlapAirportBirdControl::BeginPlay()
{
    Super::BeginPlay();
    Round.Reset();
    BuildBeacons();

    auto* Mesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Game/Shiomori/HarvestWatch/Crow/SK_Crow"));
    Eat  = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Shiomori/HarvestWatch/Crow/A_Crow_root_Eat"));
    Look = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Shiomori/HarvestWatch/Crow/A_Crow_root_LookAround"));
    Fly  = LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Shiomori/HarvestWatch/Crow/A_Fly"));
    Glide= LoadObject<UAnimSequence>(nullptr, TEXT("/Game/Shiomori/HarvestWatch/Crow/A_Glide"));

    for (int32 I = 0; I < Round.Birds.Num(); ++I)
    {
        const FBird& B = Round.Birds[I];
        auto* C = NewObject<USkeletalMeshComponent>(this);
        C->SetupAttachment(RootComponent);
        C->SetSkeletalMeshAsset(Mesh);
        C->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, KindMaterial(B.Kind)));
        C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        C->SetMobility(EComponentMobility::Movable);
        C->RegisterComponent();
        C->VisibilityBasedAnimTickOption = EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
        C->SetComponentTickEnabled(false);
        BirdMeshes.Add(C);
        BirdScales.Add(KindScale(B.Kind));
    }
    PoseBirds();
    UE_LOG(LogTemp, Display, TEXT("AirportBirdControl READY birds=%d zones=%d"), Round.Birds.Num(), ZoneCount);
}

void ABorn2FlapAirportBirdControl::PoseBirds()
{
    for (int32 I = 0; I < Round.Birds.Num() && I < BirdMeshes.Num(); ++I)
    {
        const FBird& B = Round.Birds[I];
        const bool Air = Airborne(B.State);
        auto* C = BirdMeshes[I].Get();
        if (!C) continue;
        const bool bGlide = B.State == EState::Circling && FMath::Sin(AnimationTime * .8 + B.Phase) > .5;
        UAnimSequence* Clip = Air ? (bGlide ? Glide.Get() : Fly.Get())
                                  : (B.State == EState::Feeding ? Eat.Get() : Look.Get());
        if (!Clip) continue;
        if (!C->GetSingleNodeInstance() || C->GetSingleNodeInstance()->GetCurrentAsset() != Clip)
        {
            C->PlayAnimation(Clip, true);
            C->GetSingleNodeInstance()->SetPlaying(false);
        }
        const float Length = (!Air && B.State != EState::Feeding) ? .8f : Clip->GetPlayLength();
        const float Rate = Air ? 1.65f + B.Boldness * .3f : .8f + B.Boldness * .25f;
        float Time = FMath::Fmod(AnimationTime * Rate + B.Phase, Length);
        if (!Air && B.State != EState::Feeding)
            Time = (.5f + .5f * FMath::Sin(AnimationTime * .9f + B.Phase)) * Length;
        C->SetPosition(Time, false);
        const FQuat Flight = FRotator(Air ? FMath::Clamp(B.Velocity.Z * .012, -15., 15.) : 0, B.Yaw, B.Bank).Quaternion();
        const float S = I < BirdScales.Num() ? BirdScales[I] : 1.0f;
        C->SetWorldTransform(FTransform(Flight * FRotator(0, -90, 0).Quaternion(), B.Position, FVector(S)));
        C->RefreshBoneTransforms();
    }
    if (AlertBeacon && Round.Birds.Num() > 0)
        AlertBeacon->SetWorldLocation(Zones[Round.AlertZone()].Center + FVector(0, 0, 1500));
}

FString ABorn2FlapAirportBirdControl::Status() const
{
    if (Round.Finished)
        return FString::Printf(TEXT("AIRPORT PATROL | %s | %.0f / 1000 clear | ENTER: new shift"),
            Round.Score > 500 ? TEXT("AIRSPACE CLEAR") : TEXT("AIRSPACE COMPROMISED"), Round.Score);
    if (!Round.Running)
        return TEXT("AIRPORT PATROL | Take off to begin a 4-minute shift");
    return FString::Printf(TEXT("AIRPORT PATROL | %02d:%02d | %.0f clear | %d inside | %d inbound"),
        FMath::CeilToInt32(Round.Remaining) / 60, FMath::CeilToInt32(Round.Remaining) % 60,
        Round.Score, Round.BirdsInside(), Round.FlocksInbound());
}

FString ABorn2FlapAirportBirdControl::SectorStatus() const
{
    return FString::Printf(TEXT("NEXT: %s   -   driven off %d | intercepted %d | landed %d"),
        Zones[Round.AlertZone()].Name, Round.Cleared, Round.Intercepted, Round.Landed);
}

void ABorn2FlapAirportBirdControl::Tick(float Dt)
{
    Super::Tick(Dt);
    auto* GM = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    auto* Bird = Cast<ABorn2FlapFlightPawn>(UGameplayStatics::GetPlayerPawn(this, 0));
    if (!GM || !Bird || GM->IsMenuOpen() || Bird->IsFlightSettingsOpen() || Bird->IsPoiOverlayOpen())
        return;

    if (!bValidated && FParse::Param(FCommandLine::Get(), TEXT("B2FAirportTest")))
    {
        bValidated = true;
        Validate();
        return;
    }

    const bool Active = GM->IsAirportBirdControl();
    // Any airborne, moving ornithopter is a deterrent — no model restriction.
    const bool Threat = Bird->GetSpeed() > 3 && Bird->GetAltitude() > .6;
    if (Active && !Round.Running && !Round.Finished && Threat)
        Round.Running = true;
    if (Active && Round.Finished)
        if (auto* PC = Cast<APlayerController>(Bird->GetController()); PC && PC->WasInputKeyJustPressed(EKeys::Enter))
        {
            Round.Reset();
            Bird->SelectPoi(0);
        }

    AnimationTime += Dt;
    Accumulator += Dt;
    while (Accumulator >= .05f)
    {
        Round.Step(.05f, Bird->GetActorLocation(), Threat, Bird->GetVelocity());
        Accumulator -= .05f;
    }
    PoseBirds();
}

void ABorn2FlapAirportBirdControl::Validate()
{
    bool Pass = BirdMeshes.Num() == Round.Birds.Num() && Eat && Look && Fly && Glide;
    for (const auto& C : BirdMeshes)
        Pass &= C && C->GetSkeletalMeshAsset() && C->GetMaterial(0);
    const auto* GM = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    Pass &= GM && GM->IsAirportBirdControl();
    // A landed bird sits inside the fence; an inbound flock flies in from beyond.
    Pass &= Round.BirdsInside() > 0 && Round.FlocksInbound() > 0;
    UE_LOG(LogTemp, Display, TEXT("AirportBirdControlTest %s: birds=%d zones=%d inside=%d inbound=%d"),
        Pass ? TEXT("PASS") : TEXT("FAIL"), Round.Birds.Num(), ZoneCount,
        Round.BirdsInside(), Round.FlocksInbound());
    FPlatformMisc::RequestExitWithStatus(false, Pass ? 0 : 1);
}