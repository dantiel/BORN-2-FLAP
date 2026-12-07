// BORN 2 FLAP — desktop-only Niagara Fluids water (real Shallow-Water sim).
#include "Water/Born2FlapFluidWater.h"
#include "Water/Born2FlapWaterDirector.h"
#include "Rendering/Born2FlapGraphics.h"

#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraFunctionLibrary.h"
#include "Kismet/GameplayStatics.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "Water/Born2FlapSurf.h"
#include "EngineUtils.h"
#include "Camera/CameraActor.h"
#include "GameFramework/PlayerController.h"
#include "HighResScreenshot.h"
#include "Misc/Paths.h"
#include "NiagaraSystemInstanceController.h"
#include "NiagaraSystemInstance.h"
#include "NiagaraEmitterInstance.h"
#include "NiagaraDataInterfaceRenderTarget2D.h"
#include "UObject/UObjectIterator.h"
#include "Misc/FileHelper.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/Material.h"
#include "Components/MeshComponent.h"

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
    // Only airborne secondary sprites render here. Draw after the curl (-10),
    // before bird membranes (0); sharing the curl priority buried the spray.
    FluidComponent->TranslucencySortPriority = -5;

    FluidSystem = TSoftObjectPtr<UNiagaraSystem>(
        FSoftObjectPath(TEXT("/Game/Shiomori/Fluid/NS_ShiomoriFluidWater.NS_ShiomoriFluidWater")));
}

bool ABorn2FlapFluidWater::IsFluidWaterEnabled()
{
    // The master WaveSim checkbox gates the whole wave simulation; when it is
    // off we disable the Niagara Fluids shallow-water sim as well as the WPO
    // surf strip (see Born2FlapGraphics::GetWaveSim).
    if (!Born2FlapGraphics::GetWaveSim())
        return false;
#if PLATFORM_DESKTOP
    return CVarB2FNiagaraFluidWater.GetValueOnAnyThread() != 0;
#else
    return false;
#endif
}

bool ABorn2FlapFluidWater::HasActiveSurface(UWorld* World)
{
    if (!World || !IsFluidWaterEnabled()) return false;
    for (TActorIterator<ABorn2FlapFluidWater> It(World); It; ++It)
        if (It->bPositioned && It->FluidComponent && It->FluidComponent->IsActive()
            && It->FluidComponent->GetAsset() && It->FluidComponent->GetAsset()->IsReadyToRun()) return true;
    return false;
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
    SurfRenderTarget=NewObject<UTextureRenderTarget2D>(this);
    SurfRenderTarget->RenderTargetFormat=RTF_RGBA16f;
    SurfRenderTarget->bCanCreateUAV=true;
    SurfRenderTarget->InitAutoFormat(384,192);
    SurfRenderTarget->UpdateResourceImmediate(true);
    FluidComponent->SetVariableTextureRenderTarget(TEXT("User.SurfRenderTarget"),SurfRenderTarget);
    FluidComponent->SetVariableVec2(TEXT("User.WorldGridSize"), FVector2D(24000,12000));
    FluidComponent->SetVariableInt(TEXT("User.ResolutionMaxAxis"), 384);
    FluidComponent->SetVariableFloat(TEXT("User.BottomDepth"), -420.f);
    // The fluid sim surface must sit at the SAME world height as the analytic
    // ocean (OceanLevel = -50) and the breaking-surf strip (M_BreakingSurf WPO
    // LiquidZ = OceanLevel + ...). The old "ocean at Z=0" hardcode left the
    // heightfield 50 cm above the Gerstner crests, burying the surf mesh, foam
    // and spray INSIDE the transparent fluid — which read as "no foam/spray".
    float OceanZ = -50.0f;
    if (const AShiomoriWaterDirector* Dir = AShiomoriWaterDirector::Get(GetWorld()))
        OceanZ = Dir->GetOceanLevel();
    FVector Origin = GetActorLocation();
    Origin.Z = OceanZ;
    FluidComponent->SetWorldLocation(Origin);
    // Tick places the patch at the shoreline before any particles are spawned.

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

void ABorn2FlapFluidWater::BindFoamSurface()
{
    const auto Origin=FluidComponent->GetComponentLocation();
    const bool bEnabled=IsFluidWaterEnabled() && bPositioned;
    FoamSurfaceMaterials.RemoveAll([](const auto& M){return !M.IsValid();});
    // The RT changes contents on the GPU, not its object identity. Discover
    // the two surfaces once; don't walk every world actor four times a second.
    const int32 PreviouslyBound=FoamSurfaceMaterials.Num();
    bool bHasOcean=false,bHasCurl=false;
    for(const auto& Weak:FoamSurfaceMaterials)
        if(const auto* M=Weak.Get())
        {
            bHasOcean|=M->GetMaterial()->GetName()==TEXT("M_Water");
            bHasCurl|=M->GetMaterial()->GetName()==TEXT("M_BreakingSurf");
        }
    if(!bHasOcean || !bHasCurl)
    {
    for(TActorIterator<AActor> It(GetWorld());It;++It)
    {
        TInlineComponentArray<UMeshComponent*> Components(*It);
        for(auto* Component:Components)
            for(int Slot=0;Slot<Component->GetNumMaterials();++Slot)
                if(auto* Material=Component->GetMaterial(Slot))
                {
                    const FString Path=Material->GetMaterial()->GetPathName();
                    if(Path!=TEXT("/Game/Shiomori/Materials/M_Water.M_Water") && Path!=TEXT("/Game/Weather/M_BreakingSurf.M_BreakingSurf")) continue;
                    auto* MID=Cast<UMaterialInstanceDynamic>(Material);
                    if(!MID) MID=Component->CreateDynamicMaterialInstance(Slot);
                    if(!MID) continue;
                    FoamSurfaceMaterials.AddUnique(MID);
                }
    }
    }
    if(PreviouslyBound==FoamSurfaceMaterials.Num() && FoamBoundOrigin.Equals(Origin) && bFoamBoundEnabled==bEnabled) return;
    for(auto& WeakMaterial:FoamSurfaceMaterials)
        if(auto* MID=WeakMaterial.Get())
        {
            MID->SetTextureParameterValue(TEXT("SurfFoamGrid"),SurfRenderTarget);
            MID->SetVectorParameterValue(TEXT("SurfFoamOrigin"),FLinearColor(Origin.X,Origin.Y,Origin.Z,0));
            MID->SetVectorParameterValue(TEXT("SurfFoamSize"),FLinearColor(24000,12000,0,0));
            MID->SetScalarParameterValue(TEXT("SurfFoamEnabled"),bEnabled?1.f:0.f);
        }
    FoamBoundOrigin=Origin;
    bFoamBoundEnabled=bEnabled;
}

void ABorn2FlapFluidWater::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);

    if (!FluidComponent)
        return;

    FluidComponent->SetVariableFloat(TEXT("User.SurfTime"),GetWorld()->GetTimeSeconds());
    FluidComponent->SetVariableFloat(TEXT("User.SurfDelta"),FMath::Clamp(DeltaSeconds,0.001f,0.5f));
    FoamBindTimer-=DeltaSeconds;
    if(FoamBindTimer<=0) { BindFoamSurface(); FoamBindTimer=.25f; }

    // Master WaveSim checkbox: deactivate the fluid sim while off so the sea
    // flattens entirely (the WPO surf strip is silenced the same way in
    // ABorn2FlapSurf::Tick), then resume when the toggle comes back on.
    if (!IsFluidWaterEnabled() || !FluidComponent->GetAsset())
    {
        if (FluidComponent->IsActive())
            FluidComponent->Deactivate();
        return;
    }
    if (!bFollowCamera)
        return;

    if (FParse::Param(FCommandLine::Get(),TEXT("B2FFluidReview")))
    {
        const bool bResetMotion=FParse::Param(FCommandLine::Get(),TEXT("B2FResetMotion"));
        const bool bSeaMotion=bResetMotion || FParse::Param(FCommandLine::Get(),TEXT("B2FSeaMotion"));
        ReviewTime += DeltaSeconds;
        if (!ReviewCamera)
        {
            const FVector Location=bSeaMotion?(bResetMotion?FVector(0,18000,5500):FVector(0,24000,3000)):FVector(0,12500,1400), Target=bSeaMotion?(bResetMotion?FVector(0,13000,-50):FVector(0,29000,-50)):FVector(0,10500,0);
            ReviewCamera=GetWorld()->SpawnActor<ACameraActor>(Location,(Target-Location).Rotation());
            if(auto* PC=UGameplayStatics::GetPlayerController(this,0)) { PC->SetViewTarget(ReviewCamera); PC->ConsoleCommand(TEXT("showhud")); PC->ConsoleCommand(TEXT("r.MotionBlurQuality 0")); }
        }
        if(ReviewTime>(bSeaMotion?8.f+ReviewShot*.15f:(ReviewShot<3?15.f+ReviewShot*10.f:37.f)) && ReviewShot<(bSeaMotion?16:4))
        {
            // FString::Printf's format string is consteval-checked: a runtime
            // ternary of two literals is not a constant expression, so pick the
            // format first and Printf in each branch.
            const FString ShotFile = bSeaMotion
                ? FString::Printf(TEXT("SeaMotion_%02d.png"), ReviewShot)
                : FString::Printf(TEXT("FluidReview_%d.png"), ReviewShot);
            const FString ShotPath=FPaths::ProjectDir()/TEXT("Saved")/ShotFile;
            FScreenshotRequest::RequestScreenshot(ShotPath,false,false);
            if(bSeaMotion) UE_LOG(LogTemp,Display,TEXT("SEA_MOTION shot=%d world=%.6f path=%s"),ReviewShot,GetWorld()->GetTimeSeconds(),*ShotPath);
            if(!bSeaMotion) if(auto Controller=FluidComponent->GetSystemInstanceController())
                if(auto* Instance=Controller->GetSystemInstance_Unsafe())
                {
                    for(const auto& E:Instance->GetEmitters())
                        UE_LOG(LogTemp,Display,TEXT("FLUID_REVIEW particles=%d"),E->GetNumParticles());
                    for(TObjectIterator<UNiagaraDataInterfaceRenderTarget2D> It;It;++It)
                        if(auto* Data=static_cast<FRenderTarget2DRWInstanceData_GameThread*>(Instance->FindDataInterfaceInstanceData(*It));Data && Data->TargetTexture)
                        {
                            TArray<FFloat16Color> Pixels;
                            if(Data->TargetTexture->GameThread_GetRenderTargetResource()->ReadFloat16Pixels(Pixels))
                            {
                                FVector4f Lo(FLT_MAX),Hi(-FLT_MAX);
                                for(const auto& P:Pixels) for(int C=0;C<4;++C)
                                {const float V=P.GetFloats().Component(C); Lo[C]=FMath::Min(Lo[C],V);Hi[C]=FMath::Max(Hi[C],V);}
                                UE_LOG(LogTemp,Display,TEXT("FLUID_GRID %s %dx%d min=%s max=%s"),*It->GetName(),Data->TargetTexture->SizeX,Data->TargetTexture->SizeY,*Lo.ToString(),*Hi.ToString());
                                FString Csv=TEXT("y,r,g,b,a\n");
                                const int W=Data->TargetTexture->SizeX;
                                for(int Y=0;Y<Data->TargetTexture->SizeY;++Y)
                                {const auto P=Pixels[Y*W+W/2].GetFloats();Csv+=FString::Printf(TEXT("%d,%g,%g,%g,%g\n"),Y,P.R,P.G,P.B,P.A);}
                                FFileHelper::SaveStringToFile(Csv,*(FPaths::ProjectSavedDir()/FString::Printf(TEXT("FluidGrid_%s_%d.csv"),*It->GetName(),ReviewShot)));
                            }
                        }
                }
            if(ReviewShot==2 && FParse::Param(FCommandLine::Get(),TEXT("B2FProfileGPU")))
                if(auto* PC=UGameplayStatics::GetPlayerController(this,0))
                {
                    PC->ConsoleCommand(TEXT("r.ProfileGPU.ShowUI 0"));
                    PC->ConsoleCommand(TEXT("profilegpu"));
                }
            ++ReviewShot;
            if(ReviewShot==1 && !bSeaMotion)
            {
                const FVector Location(0,18000,5500),Target(0,13000,-50);
                ReviewCamera->SetActorLocationAndRotation(Location,(Target-Location).Rotation());
            }
            if(ReviewShot==2 && !bSeaMotion)
            {
                const FVector Location(1000,13000,1000),Target(0,11200,-50);
                ReviewCamera->SetActorLocationAndRotation(Location,(Target-Location).Rotation());
            }
        }
        if(ReviewTime>(bSeaMotion?12.f:58.f)) { UE_LOG(LogTemp,Display,TEXT("FLUID_REVIEW_DONE")); FGenericPlatformMisc::RequestExit(false); }
    }

    if (APlayerCameraManager* Cam = UGameplayStatics::GetPlayerCameraManager(this, 0))
    {
        const FVector CamLoc = Cam->GetCameraLocation();
        // Move only between overlapping fixed patches. Moving a live grid each
        // frame teleports its fluid and particles; a patch change resets both.
        if (!bPositioned || FMath::Abs(CamLoc.X-LastCameraLocation.X)>7000.f)
        {
            LastCameraLocation = FVector(FMath::GridSnap(CamLoc.X,4000.0),0,0);
            // Keep the sim grid centred on the camera's ground column, pinned to
            // the analytic ocean level so the fluid surface lines up with the
            // breaking-surf strip and the foam/spray anchors.
            float OceanZ = -50.0f;
            if (const AShiomoriWaterDirector* Dir = AShiomoriWaterDirector::Get(GetWorld()))
                OceanZ = Dir->GetOceanLevel();
            const FVector Origin(LastCameraLocation.X,Born2FlapSurf::Shore(LastCameraLocation.X)+3000,OceanZ);
            FluidComponent->SetWorldLocation(Origin);
            FluidComponent->SetVariableVec3(TEXT("User.SurfOrigin"),Origin);
            FluidComponent->ReinitializeSystem();
            bPositioned=true;
            UE_LOG(LogTemp,Display,TEXT("[FluidWater] coast patch origin=%s size=24000x12000 resolution=384"),*Origin.ToString());
        }
        if(const auto* Dir=AShiomoriWaterDirector::Get(GetWorld()))
            FluidComponent->SetVariableFloat(TEXT("User.BreakStrength"),Dir->GetParameters().ShoreBreakIntensity);
        if(!FluidComponent->IsActive()) FluidComponent->Activate(true);
    }
}