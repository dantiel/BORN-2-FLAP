// BORN 2 FLAP — desktop-only Niagara Fluids water (real Shallow-Water sim).
#include "Water/Born2FlapFluidWater.h"

#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraFunctionLibrary.h"
#include "Kismet/GameplayStatics.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"

// Console toggle so a desktop build can A/B the fluid sim against the legacy
// WPO surf strip without a rebuild. Default on for desktop, off elsewhere.
static TAutoConsoleVariable<int32> CVarB2FNiagaraFluidWater(
    TEXT("r.B2F.NiagaraFluidWater"),
#if PLATFORM_DESKTOP
    1,
#else
    0,
#endif
    TEXT("1 = Niagara Fluids Shallow-Water surface (desktop only); 0 = legacy GPU-WPO surf strip."),
    ECVF_Default);

ABorn2FlapFluidWater::ABorn2FlapFluidWater()
{
    PrimaryActorTick.bCanEverTick = true;
    PrimaryActorTick.TickGroup = TG_PrePhysics;

    FluidComponent = CreateDefaultSubobject<UNiagaraComponent>(TEXT("ShallowWaterSim"));
    RootComponent = FluidComponent;
    FluidComponent->SetAutoActivate(false);
    FluidComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    FluidComponent->SetCastShadow(false);
    // Water precedes translucent bird membranes; must not paint over them.
    FluidComponent->TranslucencySortPriority = -10;

    FluidSystem = TSoftObjectPtr<UNiagaraSystem>(
        FSoftObjectPath(TEXT("/Game/Shiomori/Fluid/NS_ShiomoriFluidWater.NS_ShiomoriFluidWater")));
}

bool ABorn2FlapFluidWater::IsFluidWaterEnabled()
{
#if PLATFORM_DESKTOP
    return CVarB2FNiagaraFluidWater.GetValueOnAnyThread() != 0;
#else
    return false;
#endif
}

ABorn2FlapFluidWater* ABorn2FlapFluidWater::SpawnIfSupported(UWorld* World, FVector Location)
{
    if (!World || !IsFluidWaterEnabled())
        return nullptr;

    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    return World->SpawnActor<ABorn2FlapFluidWater>(Location, FRotator::ZeroRotator, Params);
}

void ABorn2FlapFluidWater::BeginPlay()
{
    Super::BeginPlay();

    // Belt-and-braces: even on desktop, honour the runtime toggle (allows live
    // fallback without restarting the map). On mobile the class is inert.
    if (!IsFluidWaterEnabled())
    {
        SetActorTickEnabled(false);
        return;
    }

    SpawnFluidSim();
}

void ABorn2FlapFluidWater::SpawnFluidSim()
{
    UNiagaraSystem* System = FluidSystem.LoadSynchronous();
    if (!System)
    {
        UE_LOG(LogTemp, Warning, TEXT("[FluidWater] NS_ShiomoriFluidWater missing — keeping the legacy WPO surf strip as fallback."));
        SetActorTickEnabled(false);
        return;
    }

    FluidComponent->SetAsset(System);
    FluidComponent->SetWorldLocation(GetActorLocation());
    FluidComponent->Activate(true);

    LogExposedParameters();
    UE_LOG(LogTemp, Display, TEXT("[FluidWater] Niagara Fluids Shallow-Water sim active (%s)."), *System->GetName());
}

void ABorn2FlapFluidWater::LogExposedParameters() const
{
#if PLATFORM_DESKTOP
    if (!FluidComponent)
        return;
    if (UNiagaraSystem* System = FluidComponent->GetAsset())
    {
        const FNiagaraUserRedirectionParameterStore& Store = System->GetExposedParameters();
        TArray<FNiagaraVariable> Vars;
        Store.GetParameters(Vars);
        FString Names;
        for (const FNiagaraVariable& V : Vars)
            Names += V.GetName().ToString() + TEXT(", ");
        UE_LOG(LogTemp, Display, TEXT("[FluidWater] Exposed user parameters: %s"), *Names);
    }
#endif
}

void ABorn2FlapFluidWater::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);

    if (!FluidComponent || !bFollowCamera)
        return;

    if (APlayerCameraManager* Cam = UGameplayStatics::GetPlayerCameraManager(this, 0))
    {
        const FVector CamLoc = Cam->GetCameraLocation();
        if (!LastCameraLocation.Equals(CamLoc, 1.0f))
        {
            LastCameraLocation = CamLoc;
            // Keep the sim grid centred on the camera's ground column (ocean at Z=0).
            FluidComponent->SetWorldLocation(FVector(CamLoc.X, CamLoc.Y, 0.0f));
        }
    }
}