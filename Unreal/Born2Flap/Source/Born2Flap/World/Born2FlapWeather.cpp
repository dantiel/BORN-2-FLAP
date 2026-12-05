#include "World/Born2FlapWeather.h"
#include "World/Born2FlapBayTerrain.h"
#include "Game/Born2FlapGameMode.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/LocalFogVolumeComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/ExponentialHeightFog.h"
#include "EngineUtils.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/IConsoleManager.h"
#include "UnrealClient.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "Rendering/Born2FlapWindField.h"
#include "Rendering/Born2FlapGraphics.h"
#include "Water/Born2FlapSurf.h"
#include "Water/Born2FlapWaterDirector.h"
#include "Audio/Born2FlapSoundscape.h"
#include "AudioMixerBlueprintLibrary.h"
#include "Misc/Paths.h"
#include "Misc/App.h"
#include "Flight/Born2FlapFlightPawn.h"

ABorn2FlapWeather::ABorn2FlapWeather()
{
    PrimaryActorTick.bCanEverTick=true;
    RootComponent=CreateDefaultSubobject<USceneComponent>(TEXT("WeatherRoot"));
    Precipitation=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Precipitation"));
    Precipitation->SetupAttachment(RootComponent);
    Precipitation->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Precipitation->SetCastShadow(false);
    PrecipitationFX=CreateDefaultSubobject<UNiagaraComponent>(TEXT("PrecipitationFX"));
    PrecipitationFX->SetupAttachment(RootComponent);
    PrecipitationFX->SetAutoActivate(false);
    PrecipitationFX->SetVisibility(false);
    for(int32 I=0;I<5;++I)
    {
        auto* Bank=CreateDefaultSubobject<UNiagaraComponent>(*FString::Printf(TEXT("MorningMist%d"),I));
        Bank->SetupAttachment(RootComponent);
        Bank->SetAutoActivate(false);
        Bank->SetVisibility(false);
        MistBanks.Add(Bank);
    }
    Splashes=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("RainSplashes"));
    Splashes->SetupAttachment(RootComponent);
    Splashes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Splashes->SetCastShadow(false);
    Clouds=CreateDefaultSubobject<UVolumetricCloudComponent>(TEXT("WeatherClouds"));
    Clouds->SetupAttachment(RootComponent);
    Clouds->SetVisibility(false);
    Clouds->SetMaterial(LoadObject<UMaterialInterface>(nullptr,TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst")));
    PostProcess=CreateDefaultSubobject<UPostProcessComponent>(TEXT("WeatherExposure"));
    PostProcess->SetupAttachment(RootComponent);
    PostProcess->bUnbound=true;
    PostProcess->Priority=100.f;
}
void ABorn2FlapWeather::Configure(const FString& InLevel,const FBorn2FlapConditions& InConditions)
{
    Level=InLevel;
    Conditions=Born2FlapWeather::Validate(Level,InConditions);
    bApplied=false;
}
void ABorn2FlapWeather::Apply()
{
    const auto& W=Born2FlapWeather::Profile(Conditions.Weather);
    const auto& D=Born2FlapWeather::DayTime(Conditions.Time);
    // The season bends the whole sky, not just the sun disc: the daily arc
    // shifts, the spectrum cools or warms, and the air thins or hazes. This is
    // stage art — one hidden number set re-derives every visible facet.
    const auto& Ssn=Born2FlapWeather::Season(Conditions.Season);
    // Yunsha's open eastern sky lights the western grotto face. Its northern
    // summits must not throw kilometre-long morning shadows over the oasis.
    const float WorldAzimuth=Level==TEXT("Yunsha") ? 270.f : 0.f;
    const FRotator SunRotation(-(D.Elevation+Ssn.SunElevation),D.Yaw+Ssn.SunAzimuth+WorldAzimuth,0);
    const FVector SunDirection=-SunRotation.Vector();
    SunDirectionWS=SunDirection;
    // Winter twilight is frosty (pale pink/violet) rather than the warm amber of
    // spring/summer/autumn; winter daylight is a crisp cool blue-white. This is
    // the spectral signature that reads as "winter light".
    const bool bWinter = Conditions.Season == TEXT("winter");
    const FLinearColor BaseLight=D.Night ? FLinearColor(.52f,.67f,1.f) :
        ((D.Id==TEXT("dawn") || D.Id==TEXT("sunset")) ? (bWinter ? FLinearColor(.82f,.68f,.92f) : FLinearColor(1.f,.64f,.36f)) : (bWinter ? FLinearColor(.88f,.94f,1.f) : FLinearColor(1.f,.94f,.84f)));
    const FLinearColor LightColor(BaseLight.R*Ssn.LightTint.R,BaseLight.G*Ssn.LightTint.G,BaseLight.B*Ssn.LightTint.B);
    // Hard direct shadows must never swallow sheltered ground — on any level.
    // The sun is photometric (70-100 klux) while the skylight is a small
    // multiplier; a 30000:1 direct:ambient ratio turns every shadow into pure
    // black once auto-exposure listens to the bright sky. Lift the ambient
    // (skylight) floor hard, widen the sun penumbra, and more still as the
    // sun sinks, so shadowed areas stay readable even under canopy.
    const float SunElevation=D.Elevation+Ssn.SunElevation;
    const float LowSun=FMath::Clamp(1.f-SunElevation/32.f,0.f,1.f);
    const float AmbientFill=3.2f+1.5f*LowSun;
    const float SoftAngle=FMath::Lerp(2.2f,4.2f,LowSun);
    bool bFogFound=false;
    int32 SunCount=0;
    for(TActorIterator<AActor> It(GetWorld());It;++It)
    {
        TInlineComponentArray<UDirectionalLightComponent*> Suns(*It);
        for(auto* Sun:Suns)
        {
            if(!Sun->bAtmosphereSunLight)
            {
                // TEMP DIAGNOSTIC (black-water): the map's authored sun must
                // carry the atmosphere flag, otherwise the weather silently
                // skips it and the bay renders with the authored light.
                UE_LOG(LogTemp, Warning, TEXT("WEATHERDBG sun-skip %s atm=%d int=%.1f"),
                    *Sun->GetOwner()->GetName(), Sun->bAtmosphereSunLight ? 1 : 0,
                    Sun->Intensity);
                continue;
            }
            Sun->SetMobility(EComponentMobility::Movable);
            Sun->SetWorldRotation(SunRotation);
            Sun->SetIntensity(D.Lux*W.Sunlight*Ssn.SunLux);
            Sun->SetLightColor(LightColor);
            Sun->SetLightSourceSoftAngle(SoftAngle);
            ++SunCount;
            UE_LOG(LogTemp, Warning, TEXT("WEATHERDBG sun-set %s rot=%s int=%.1f"),
                *Sun->GetOwner()->GetName(), *SunRotation.ToString(),
                D.Lux*W.Sunlight*Ssn.SunLux);
        }
        TInlineComponentArray<USkyLightComponent*> Skies(*It);
        for(auto* Sky:Skies)
        {
            Sky->SetMobility(EComponentMobility::Movable);
            Sky->SetRealTimeCapture(true);
            Sky->SetIntensity((D.Night ? 1.f : AmbientFill)*Ssn.SkyIntensity);
        }
        TInlineComponentArray<UExponentialHeightFogComponent*> Fogs(*It);
        for(auto* Fog:Fogs)
        {
            bFogFound=true;
            Fog->SetFogDensity(FMath::Max(0.f,W.Fog+Ssn.FogBias));
            Fog->SetFogHeightFalloff(W.Id==TEXT("mist") ? .08f : .25f);
            Fog->SetFogInscatteringColor(D.Night ? FLinearColor(.08f,.12f,.23f) : (Level==TEXT("Yunsha") && Conditions.Season==TEXT("dry") ? FLinearColor(.67f,.49f,.30f) : FLinearColor(.57f,.66f,.73f)));
            Fog->SetVolumetricFog(true);
        }
        // The authored cloud props must not survive a clear-weather selection.
        if(It->GetName().Contains(TEXT("Cloud")) && *It!=this)
            It->SetActorHiddenInGame(true);
    }
    if(!bFogFound)
    {
        auto* Fog=GetWorld()->SpawnActor<AExponentialHeightFog>();
        Fog->GetComponent()->SetFogDensity(W.Fog);
    }
    // Yunsha's standing cloud (the perpetual gorge mist, 空迷殿 the Source) thins in
    // the dry season and thickens under monsoon/mist. The map authored it as
    // LocalFogVolumes tagged YunshaCloud; re-tune their density to weather+season.
    if(Level==TEXT("Yunsha"))
    {
        float StandingMist=W.Id==TEXT("mist") ? .9f : (W.Rain ? .6f : (W.Id==TEXT("cloudy") ? .45f : .28f));
        StandingMist*=Conditions.Season==TEXT("monsoon") ? 1.4f : (Conditions.Season==TEXT("cool") ? .8f : .6f);
        StandingMist=FMath::Clamp(StandingMist,.08f,1.f);
        for(TActorIterator<AActor> It(GetWorld());It;++It)
        {
            if(!It->ActorHasTag(TEXT("YunshaCloud"))) continue;
            TInlineComponentArray<ULocalFogVolumeComponent*> Vols(*It);
            for(auto* Vol:Vols) Vol->SetRadialFogExtinction(.018f*StandingMist);
        }
    }
    auto& S=PostProcess->Settings;
    const auto* Range=IConsoleManager::Get().FindConsoleVariable(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"));
    const float EV=Born2FlapWeather::Exposure(Conditions)-(Level==TEXT("Yunsha") && !D.Night ? .3f : 0.f);
    // A hard min=max pin turns any light deficit into straight underexposure:
    // the staged monsoon morning rendered ~3 stops dark, and a rainy sunset
    // (sun near the horizon, rain clouds) can sit 4-5 stops below its table
    // EV. Give auto-exposure a wide bounded window instead — the floor sits
    // far below the nominal EV so dim dusk/rain scenes adapt up, the ceiling
    // caps blowout. Night uses the same scheme; its mood comes from the
    // light colours and sky, not from an exposure pin.
    S.bOverride_AutoExposureMinBrightness=S.bOverride_AutoExposureMaxBrightness=S.bOverride_AutoExposureBias=true;
    // Bias the exposure histogram toward the ground: ignore the top 30% of
    // brightness (sky, sun disc, clouds, sea-glitter) and measure the mid-tones
    // (ground, bird, water body) so a bright sky above a dark lagoon no longer
    // drags the adaptation down into black shadows. The wide EV window still
    // bounds the result.
    S.bOverride_AutoExposureLowPercent=S.bOverride_AutoExposureHighPercent=true;
    S.AutoExposureLowPercent=40.f;
    S.AutoExposureHighPercent=70.f;
    if(D.Night)
    {
        // Night keeps the histogram (the dark sky no longer drags the
        // adaptation) inside a wide window — moonlit moods still adapt.
        S.AutoExposureBias=0.f;
        const float EVMin=EV-5.f;
        const float EVMax=EV+1.f;
        S.AutoExposureMinBrightness=Range && Range->GetInt() ? EVMin : FMath::Pow(2.f,EVMin);
        S.AutoExposureMaxBrightness=Range && Range->GetInt() ? EVMax : FMath::Pow(2.f,EVMax);
    }
    else
    {
        // THE SHIOMORI BAY LESSON (black water / black foam): the HDR sky and
        // the bay's sea-glitter used to dominate the histogram band and drive
        // the exposure down to a ~2e-5 scale — lit teal water read near-black
        // and no material emissive floor (2.0-2.4 HDR) could lift it. The
        // histogram band is now measured on the mid-tones (see LowPercent/
        // HighPercent above), which keeps the adaptation on the ground/water
        // instead of the sky. A small sun-scaled bias remains for noon's
        // residual glitter, but the mid-tone band does the heavy lifting.
        const float EVMin=EV-6.f;
        const float EVMax=EV+0.5f;
        S.AutoExposureMinBrightness=Range && Range->GetInt() ? EVMin : FMath::Pow(2.f,EVMin);
        S.AutoExposureMaxBrightness=Range && Range->GetInt() ? EVMax : FMath::Pow(2.f,EVMax);
        S.AutoExposureBias=0.75f*FMath::Clamp(SunElevation/30.f,0.f,1.f);
    }
    // TEMP DIAGNOSTIC (black-water): expose the adaptation window so the
    // live game log reveals where the histogram actually lands.
    UE_LOG(LogTemp, Warning, TEXT("WEATHERDBG exposure ev=%.2f night=%d bias=%.2f suns=%d"),
        EV, D.Night ? 1 : 0, S.AutoExposureBias, SunCount);
    // Global ambient floor: multiply the Lumen GI contribution on every level
    // so direct sun shadowing never blacks out the ground under canopies.
    // Night keeps a smaller lift to preserve its mood within the exposure
    // window.
    S.bOverride_IndirectLightingIntensity=true;
    S.IndirectLightingIntensity=D.Night?1.4f:1.8f;
    S.WeightedBlendables.Array.Reset();
    if(W.Parhelion && !D.Night)
    {
        if(auto* Material=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Shiomori/Materials/M_SunParhelion")))
        {
            HaloMaterial=UMaterialInstanceDynamic::Create(Material,this);
            HaloMaterial->SetVectorParameterValue(TEXT("SunDirection"),FLinearColor(SunDirection));
            S.AddBlendable(HaloMaterial,1.f);
        }
    }
    // Yunsha's desert sky optics: a broad warm dust aureole + dust sun-pillar +
    // horizon mirage + night star field (M_YunshaSky). The gorge's analogue of
    // Shiomori's ice halo, driven by the same weather/day/season/wind knobs.
    if(Level==TEXT("Yunsha"))
    {
        if(auto* Material=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Yunsha/Materials/M_YunshaSky")))
        {
            YunshaSkyMaterial=UMaterialInstanceDynamic::Create(Material,this);
            YunshaSkyMaterial->SetVectorParameterValue(TEXT("SunDirection"),FLinearColor(SunDirection));
            // Dust haze: strongest in the dry season's clear sun, cleared by
            // monsoon rain. Mirage: dry clear air only (the desert Fata Morgana).
            float Dust=.4f;
            if(Conditions.Season==TEXT("dry"))       Dust=.85f;
            else if(Conditions.Season==TEXT("cool")) Dust=.50f;
            else if(Conditions.Season==TEXT("monsoon")) Dust=.22f;
            if(Conditions.Weather==TEXT("rain"))     Dust*=.15f;
            else if(Conditions.Weather==TEXT("cloudy")) Dust*=.45f;
            else if(Conditions.Weather==TEXT("mist"))   Dust*=.70f;
            const bool bClearDay=!D.Night && (Conditions.Weather==TEXT("sunny")||Conditions.Weather==TEXT("cloudy"));
            const float Mirage=bClearDay && Conditions.Season==TEXT("dry") ? (Conditions.Weather==TEXT("sunny") ? .7f : .35f) : 0.f;
            YunshaSkyMaterial->SetScalarParameterValue(TEXT("Dust"),FMath::Clamp(Dust,0.f,1.f));
            YunshaSkyMaterial->SetScalarParameterValue(TEXT("Mirage"),Mirage);
            YunshaSkyMaterial->SetScalarParameterValue(TEXT("Night"),D.Night?1.f:0.f);
            S.AddBlendable(YunshaSkyMaterial,1.f);
        }
    }
    if(auto* Material=LoadObject<UMaterialInterface>(nullptr,TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst")))
    {
        CloudMaterial=UMaterialInstanceDynamic::Create(Material,this);
        // Engine material coverage is a noise bias (default -.2), density is
        // extinction per unit distance (default .008), not normalized opacity.
        CloudMaterial->SetScalarParameterValue(TEXT("Cloud_GlobalCoverage"),FMath::Lerp(-.6f,.05f,W.Cloud));
        CloudMaterial->SetScalarParameterValue(TEXT("Cloud_GlobalDensity"),.003f+.009f*W.Cloud);
        CloudMaterial->SetScalarParameterValue(TEXT("StormClouds"),0.f);
        CloudMaterial->SetVectorParameterValue(TEXT("Cloud_AlbedoColor"),FLinearColor(.98f,.98f,.98f,.5f));
        Clouds->SetMaterial(CloudMaterial);
        Clouds->SetLayerBottomAltitude(W.Rain || W.Snow ? .6f : 1.5f);
        Clouds->SetLayerHeight(W.Rain || W.Snow ? 2.5f : 1.5f);
        Clouds->SetVisibility(W.Cloud>.2f);
    }
    Precipitation->ClearInstances();
    // HIGH/EPIC: GPU-Niagara drives rain/snow. LOW/MEDIUM (or a missing system
    // asset) falls back to the instanced-mesh path below.
    bNiagara=Born2FlapGraphics::SupportsNiagara() && (W.Rain || W.Snow);
    if(PrecipitationFX)
    {
        if(bNiagara)
        {
            PrecipitationFX->SetAsset(LoadObject<UNiagaraSystem>(nullptr,W.Snow ? TEXT("/Game/Weather/NS_Snow") : TEXT("/Game/Weather/NS_Rain")));
            // An empty (emitter-less) system renders nothing — treat it as
            // "not ready" and fall back to the ISM path rather than blanking rain.
            if(PrecipitationFX->GetAsset() && PrecipitationFX->GetAsset()->GetEmitterHandles().Num()>0)
            {
                PrecipitationFX->SetVisibility(true);
                PrecipitationFX->Activate(true);
            }
            else bNiagara=false;
        }
        else
        {
            PrecipitationFX->SetVisibility(false);
            PrecipitationFX->Deactivate();
        }
    }
    if(auto* MistSystem=LoadObject<UNiagaraSystem>(nullptr,TEXT("/Game/Weather/NS_MorningMist")))
        for(auto& Entry:MistBanks) if(UNiagaraComponent* Bank=Entry.Get()) Bank->SetAsset(MistSystem);
    SurfaceCollection=LoadObject<UMaterialParameterCollection>(nullptr,TEXT("/Game/Weather/MPC_Weather"));
    Wetness=W.Rain ? .45f : 0;
    // Winter snow settles deeper and lingers; summer/spring snow is a light dust.
    SnowCoverage=W.Snow ? (.30f+.25f*Ssn.SnowBias) : 0;
    Splashes->ClearInstances();SplashPositions.Init(FVector::ZeroVector,96);SplashAges.Init(1.f,96);
    Splashes->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Plane")));
    Splashes->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Weather/M_RainSplash")));
    for(int I=0;I<96;++I) Splashes->AddInstance(FTransform(FQuat::Identity,FVector::ZeroVector,FVector::ZeroVector));
    Positions.Reset(); Floors.Reset();
    const int32 Count=W.Rain ? 480 : (W.Snow ? 300 : 0);
    if(Count && !bNiagara)
    {
        Precipitation->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,W.Snow ? TEXT("/Engine/BasicShapes/Sphere") : TEXT("/Engine/BasicShapes/Cube")));
        Precipitation->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,W.Snow ? TEXT("/Game/Weather/M_Snow") : TEXT("/Game/Weather/M_Rain")));
        Positions.SetNum(Count); Floors.SetNum(Count);
        auto* Camera=UGameplayStatics::GetPlayerCameraManager(this,0);
        const FVector Center=Camera ? Camera->GetCameraLocation() : FVector(0,0,500);
        for(int32 I=0;I<Count;++I)
        {
            Respawn(I,Center);
            Positions[I].Z=FMath::Lerp(FMath::Max(double(Floors[I]+10),Center.Z-1000),Positions[I].Z,Random.FRand());
            Precipitation->AddInstance(FTransform(FQuat::Identity,Positions[I],FVector(.01)));
        }
    }
    bApplied=true;
    EnsureMobileSky();
    UE_LOG(LogTemp,Display,TEXT("WeatherApplied level=%s weather=%s time=%s wind=%.2fm/s gust=%.2f particles=%d EV=%.2f"),
        *Level,*Conditions.Weather,*Conditions.Time,W.WindSpeed,W.Gust,Count,EV);
}

// SkyAtmosphere is SM5-only, so the mobile renderer draws a black background
// where the desktop atmosphere would be. Spawn a sky-sphere dome on mobile that
// follows the camera and re-centres each tick — an unlit gradient sky that
// renders on the forward renderer without SkyAtmosphere.
void ABorn2FlapWeather::EnsureMobileSky()
{
#if PLATFORM_IOS || PLATFORM_ANDROID
    if (bMobileSkySpawned || !GetWorld())
        return;
    bMobileSkySpawned = true;

    MobileSkyMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/EngineSky/SM_SkySphere.SM_SkySphere"));
    MobileSkyMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineSky/M_Sky_Panning_Clouds2_Inst.M_Sky_Panning_Clouds2_Inst"));
    if (!MobileSkyMesh || !MobileSkyMaterial)
    {
        UE_LOG(LogTemp, Warning, TEXT("MobileSky: assets missing (mesh=%d material=%d)"),
               MobileSkyMesh != nullptr, MobileSkyMaterial != nullptr);
        return;
    }

    FActorSpawnParameters Params;
    Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    MobileSkyDome = GetWorld()->SpawnActor<AActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
    if (!MobileSkyDome)
        return;

    UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(MobileSkyDome, TEXT("MobileSkyDome"));
    MobileSkyDome->SetRootComponent(Comp);
    Comp->SetStaticMesh(MobileSkyMesh);
    Comp->SetMaterial(0, MobileSkyMaterial);
    Comp->SetMobility(EComponentMobility::Movable);
    Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Comp->SetCastShadow(false);
    Comp->bCastDynamicShadow = false;

    // Scale to a fixed 900 m radius so the dome sits at the far edge of every
    // level, beyond all playable geometry, and re-centres on the camera in Tick.
    const float NativeRadius = FMath::Max(1.f, MobileSkyMesh->GetBounds().SphereRadius);
    const float SkyScale = 90000.f / NativeRadius;  // 900 m in Unreal units (cm)
    Comp->SetRelativeScale3D(FVector(SkyScale));
    Comp->RegisterComponent();
    UE_LOG(LogTemp, Display, TEXT("MobileSky: dome spawned nativeRadius=%.0f scale=%.1f"), NativeRadius, SkyScale);
#endif
}

void ABorn2FlapWeather::Respawn(int32 Index,const FVector& Camera)
{
    Positions[Index]=Camera+FVector(Random.FRandRange(-1200,1200),Random.FRandRange(-1200,1200),Random.FRandRange(800,1800));
    Floors[Index]=SurfaceHeight(Positions[Index]);
    Positions[Index].Z=FMath::Max(Positions[Index].Z,double(Floors[Index]+300));
}
float ABorn2FlapWeather::SurfaceHeight(const FVector& P) const
{
    FHitResult Hit;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(WeatherShelter),false,this);
    if(auto* Pawn=UGameplayStatics::GetPlayerPawn(this,0)) Query.AddIgnoredActor(Pawn);
    // Trace from the sky, not from below a roof. Refresh after horizontal drift.
    float Height=-100000;
    if(GetWorld()->LineTraceSingleByChannel(Hit,P+FVector(0,0,20000),P-FVector(0,0,30000),ECC_Visibility,Query))
        Height=Hit.ImpactPoint.Z;
    if(auto* GM=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
        Height=FMath::Max(double(Height),FMath::Max(GM->GroundHeight(P.X,P.Y),GM->IsWater(P.X,P.Y) ? GM->WaterHeight() : -100000.));
    return Height;
}
void ABorn2FlapWeather::UpdateSurfaces(float Dt)
{
    const auto& W=Born2FlapWeather::Profile(Conditions.Weather);
    Wetness=FMath::FInterpConstantTo(Wetness,W.Rain ? 1.f : 0.f,Dt,W.Rain ? .025f : .006f);
    SnowCoverage=FMath::FInterpConstantTo(SnowCoverage,W.Snow ? 1.f : 0.f,Dt,W.Snow ? .008f : .004f);
    // SunAmount — the foam/surf glow knob (0..1). Day x cloud-shade x weather
    // sunlight, smoothed: full sun gleams, overcast dims, night is flat.
    const auto& D=Born2FlapWeather::DayTime(Conditions.Time);
    const float TargetSun=D.Night?0.f:FMath::Clamp((1.f-W.Cloud*0.85f)*W.Sunlight,0.f,1.f);
    SunAmount=FMath::FInterpTo(SunAmount,TargetSun,Dt,0.6f);
    if(SurfaceCollection)
    {
        auto* MPC=GetWorld()->GetParameterCollectionInstance(SurfaceCollection);
        // The player's wetness-intensity preference scales the material
        // response here (single write point => ground, rocks AND grass blades
        // all obey the visual settings slider without per-material graphs).
        MPC->SetScalarParameterValue(TEXT("Wetness"),Wetness*Born2FlapGraphics::GetWetnessIntensity());
        MPC->SetScalarParameterValue(TEXT("SnowCoverage"),SnowCoverage);
        MPC->SetScalarParameterValue(TEXT("RainAmount"),W.Rain ? 1.f : 0.f);
        MPC->SetScalarParameterValue(TEXT("SunAmount"),SunAmount);
        MPC->SetVectorParameterValue(TEXT("SunDirection"),FLinearColor(SunDirectionWS.X,SunDirectionWS.Y,SunDirectionWS.Z,1.f));
    }
    for(int I=0;I<SplashAges.Num();++I)
    {
        SplashAges[I]+=Dt;
        const float Age=SplashAges[I];
        const float Scale=Age<.5f ? (.04f+.48f*Age)*(1-Age*2) : 0.f;
        Splashes->UpdateInstanceTransform(I,FTransform(FQuat::Identity,SplashPositions[I],FVector(Scale,Scale,1)),true,false,false);
    }
    Splashes->MarkRenderStateDirty();
}
void ABorn2FlapWeather::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if(Level.IsEmpty()) return;
    if(!bApplied) Apply();
    Elapsed+=DeltaSeconds;
    UpdateSurfaces(DeltaSeconds);
    ++SurfaceFrame;
    const double Time=GetWorld()->GetTimeSeconds();
    const auto& W=Born2FlapWeather::Profile(Conditions.Weather);
    const FVector Flow=Born2FlapWeather::Wind(Level,Conditions,GetActorLocation(),Time);
    if(CloudMaterial) CloudMaterial->SetVectorParameterValue(TEXT("Layout_WindControls"),FLinearColor(Flow.X*.1,Flow.Y*.1,.5f,.333f));
    // Yunsha's dust/mirage/stars drift and shimmer with the same live wind the
    // flight physics and foliage sway already sample. SkyWind.w carries time.
    if(YunshaSkyMaterial) YunshaSkyMaterial->SetVectorParameterValue(TEXT("SkyWind"),FLinearColor(Flow.X,Flow.Y,Flow.Z,(float)Time));
    // Foliage sway: expose the live atmospheric wind (m/s, world axes) to every
    // tree/grass/bark material's World Position Offset via MPC_Weather.Wind.
    // This is the SAME field the flight physics and aero-audio sample, so the
    // trees bend with the wind the bird actually feels and hears. The sway
    // strength is scaled by the player's visual settings (0 = rigid foliage);
    // flight physics and aero-audio keep the unscaled field.
    if(SurfaceCollection)
    {
        auto* MPC=GetWorld()->GetParameterCollectionInstance(SurfaceCollection);
        const float Sway=Born2FlapGraphics::GetWindSwayIntensity();
        MPC->SetVectorParameterValue(TEXT("Wind"),FLinearColor(Flow.X*Sway,Flow.Y*Sway,Flow.Z*Sway,1.f));
    }
    if(auto* Camera=UGameplayStatics::GetPlayerCameraManager(this,0))
    {
        const FVector Center=Camera->GetCameraLocation();
        UpdateMist(Center,DeltaSeconds);
        // Live GPU wind field: bake the SAME atmospheric wind the flight
        // physics + foliage sway sample into a divergence-free curl-noise
        // volume. Consumer/visual layer only — no physics readback; the CPU
        // flight authority (Born2FlapWind::Sample) stays untouched.
        {
            Born2FlapWindField::FParams WF;
            WF.Origin = Center;
            WF.Extent = FVector(20000.0);
            WF.Size = FIntVector(64);
            WF.Time = float(Time);
            WF.Speed = float(Flow.Size());
            WF.Gust = W.Gust;
            WF.BaseDir = Flow.IsNearlyZero(1.e-6) ? FVector(1.0, 0.0, 0.0) : Flow.GetSafeNormal();
            // Ocean-wave coupling: hand the GPU the SAME Gerstner spectrum the
            // visible sea uses, so the wind drafts + shears off the real waves.
            if (AShiomoriWaterDirector* Dir = AShiomoriWaterDirector::Get(GetWorld()))
            {
                const FOceanParameters O = Dir->GetParameters();
                WF.bWaveCoupling = true;
                WF.OceanLevel = O.OceanLevel;
                WF.SwellAmplitude = O.SwellAmplitude;
                WF.SwellLength = O.SwellLength;
                WF.SwellSpeed = O.SwellSpeed;
                WF.PrimaryWaveDirection = O.PrimaryWaveDirection;
                WF.SeaState = O.SeaState;
            }
            WindFieldTarget = Born2FlapWindField::EnsureTarget(WindFieldTarget.Get(), WF.Size);
            Born2FlapWindField::Update(WindFieldTarget.Get(), WF);
        }
#if PLATFORM_IOS || PLATFORM_ANDROID
        if (MobileSkyDome)
            MobileSkyDome->SetActorLocation(Center);
#endif
        if(bNiagara && PrecipitationFX && PrecipitationFX->GetAsset())
        {
            // Local-space system follows the camera; wind in cm/s to match the
            // ISM path's Velocity=Wind(...)*100 convention.
            PrecipitationFX->SetWorldLocation(Center);
            PrecipitationFX->SetVectorParameter(TEXT("Wind"),Flow*100);
        }
        for(int32 I=0;I<Positions.Num();++I)
        {
            FVector Velocity=Born2FlapWeather::Wind(Level,Conditions,Positions[I],Time)*100;
            Velocity.Z=W.Snow ? -100 : -850;
            if(W.Snow) Velocity.X+=35*FMath::Sin(Time*1.8+I);
            Positions[I]+=Velocity*FMath::Min(DeltaSeconds,.1f);
            if((I+SurfaceFrame)%8==0) Floors[I]=SurfaceHeight(Positions[I]);
            if(W.Rain && Positions[I].Z<Floors[I]+5 && Positions[I].Z>Floors[I]-120)
            {
                SplashPositions[NextSplash]=FVector(Positions[I].X,Positions[I].Y,Floors[I]+2);
                SplashAges[NextSplash]=0;
                NextSplash=(NextSplash+1)%SplashAges.Num();
            }
            if(Positions[I].Z<Floors[I]+5 || Positions[I].Z<Center.Z-1200 || FVector2D(Positions[I]-Center).Size()>1800)
                Respawn(I,Center);
            const FVector Scale=W.Snow ? FVector(.035+.025*(I%7)/6.) : FVector(.004,.004,.30);
            Precipitation->UpdateInstanceTransform(I,FTransform(FRotationMatrix::MakeFromZ(Velocity).ToQuat(),Positions[I],Scale),true,false,false);
        }
        if(Positions.Num()) Precipitation->MarkRenderStateDirty();
    }
    if(FParse::Param(FCommandLine::Get(),TEXT("B2FWeatherTest"))) CheckTest();
    if(FParse::Param(FCommandLine::Get(),TEXT("B2FWeatherExperienceTest"))) CheckExperienceTest();
}
float ABorn2FlapWeather::MorningMistAmount() const
{
    const auto& D=Born2FlapWeather::DayTime(Conditions.Time);
    const auto& Ssn=Born2FlapWeather::Season(Conditions.Season);
    const auto& W=Born2FlapWeather::Profile(Conditions.Weather);
    float TimeGate=0.f;
    if(D.Id==TEXT("dawn")) TimeGate=.95f;
    else if(D.Id==TEXT("morning")) TimeGate=.65f;
    else if(D.Id==TEXT("sunset")) TimeGate=.30f;
    else if(D.Id==TEXT("night")) TimeGate=.20f;
    else TimeGate=.05f; // noon: burnt off
    const float WeatherGate=(W.Id==TEXT("mist"))?1.f:(W.Id==TEXT("rain"))?.55f:(W.Id==TEXT("cloudy"))?.35f:.15f;
    return FMath::Clamp(TimeGate*Ssn.MorningMist*(.35f+.65f*WeatherGate),0.f,1.f);
}
void ABorn2FlapWeather::CollectMistAnchors(const FVector& Camera,TArray<FVector>& Out,int32 MaxCount)
{
    auto* GM=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    if(!GM) return;
    struct FCandidate{FVector Pos;float Score;};
    TArray<FCandidate> Cand;
    const float Extent=14000.f,Step=2800.f;
    for(float X=-Extent;X<=Extent;X+=Step)
    for(float Y=-Extent;Y<=Extent;Y+=Step)
    {
        const double PX=Camera.X+X,PY=Camera.Y+Y;
        const double G=GM->GroundHeight(PX,PY);
        float Score=0.f;
        if(GM->IsWater(PX,PY)) Score=1000.f;
        else
        {
            const double N=GM->GroundHeight(PX+Step,PY);
            const double S=GM->GroundHeight(PX-Step,PY);
            const double E=GM->GroundHeight(PX,PY+Step);
            const double W=GM->GroundHeight(PX,PY-Step);
            const double Drop=.25*(N+S+E+W)-G;
            if(Drop>250.0) Score=(float)Drop;
        }
        if(Score>0.f) Cand.Add({FVector((float)PX,(float)PY,(float)G),Score});
    }
    Cand.Sort([](const FCandidate& A,const FCandidate& B){return A.Score>B.Score;});
    for(const FCandidate& C:Cand)
    {
        if(Out.Num()>=MaxCount) break;
        bool bClose=false;
        for(const FVector& A:Out) if(FVector2D(A-C.Pos).Size()<2500.f){bClose=true;break;}
        if(!bClose) Out.Add(C.Pos);
    }
}
void ABorn2FlapWeather::UpdateMist(const FVector& Camera,float DeltaSeconds)
{
    const bool bMistLevel=Level==TEXT("Shiomori")||Level==TEXT("Ravenstonefield")||Level==TEXT("Yunsha");
    const float Mist=bMistLevel?MorningMistAmount():0.f;
    if(SurfaceCollection)
    {
        auto* MPC=GetWorld()->GetParameterCollectionInstance(SurfaceCollection);
        MPC->SetScalarParameterValue(TEXT("MistAmount"),Mist);
    }
    const bool bOn=Mist>0.03f;
    for(auto& Entry:MistBanks)
    {
        UNiagaraComponent* Bank=Entry.Get();
        if(!Bank) continue;
        if(!bOn){Bank->SetVisibility(false);Bank->Deactivate();continue;}
        Bank->SetVisibility(true);Bank->Activate(true);
    }
    if(!bOn) return;
    MistAnchorRefresh-=DeltaSeconds;
    if(MistAnchorRefresh<=0.f)
    {
        MistAnchorRefresh=.5f;
        MistAnchors.Reset();
        CollectMistAnchors(Camera,MistAnchors,MistBanks.Num());
    }
    for(int32 I=0;I<MistBanks.Num();++I)
    {
        UNiagaraComponent* Bank=MistBanks[I].Get();
        if(!Bank) continue;
        if(MistAnchors.Num()==0){Bank->SetVisibility(false);continue;}
        const FVector& A=MistAnchors[I%MistAnchors.Num()];
        const float JitterX=(I%3-1)*500.f,JitterY=((I*7)%5-2)*400.f;
        Bank->SetWorldLocation(FVector(A.X+JitterX,A.Y+JitterY,A.Z+80.f));
    }
}
void ABorn2FlapWeather::CheckExperienceTest()
{
    const bool Campus=FParse::Param(FCommandLine::Get(),TEXT("B2FCampusTest"));
    const bool Cliffs=FParse::Param(FCommandLine::Get(),TEXT("B2FCliffTest"));
    const bool EastShore=FParse::Param(FCommandLine::Get(),TEXT("B2FEastShoreTest"));
    const int32 CaptureCount=Campus?7:(Cliffs||EastShore)?4:FParse::Param(FCommandLine::Get(),TEXT("B2FVolcanicTest"))?5:3;
    if(Elapsed>1 && !ExperienceCamera)
    {
        // Offscreen windows never gain focus. Keep the test mix audible rather
        // than recording the application's intentional background mute.
        FApp::SetUnfocusedVolumeMultiplier(1.f);
        FApp::SetVolumeMultiplier(1.f);
        auto* View=GetWorld()->SpawnActor<ACameraActor>();ExperienceCamera=View;
        const FVector P=Level==TEXT("Shiomori") ? FVector(0,7500,450) : FVector(0,0,500);
        View->SetActorLocation(P);View->SetActorRotation(FRotator(-8,Level==TEXT("Shiomori") ? 90 : 20,0));
        if(FParse::Param(FCommandLine::Get(),TEXT("B2FBirdWaterTest")))
        {
            if(auto* Bird=Cast<ABorn2FlapFlightPawn>(UGameplayStatics::GetPlayerPawn(this,0)))
            {
                Bird->SelectBirdModel(2);Bird->SetActorTickEnabled(false);
                if(auto* Body=Cast<UPrimitiveComponent>(Bird->GetRootComponent())) Body->SetSimulatePhysics(false);
                const FVector Position(0,11800,220);
                Bird->SetActorLocation(Position);
                View->SetActorLocation(Position+FVector(-190,-190,240));
                View->SetActorRotation((Position-View->GetActorLocation()).Rotation());
                View->GetCameraComponent()->SetFieldOfView(55);
            }
        }
        if(Campus || Cliffs || EastShore)
            if(auto* Bird=Cast<ABorn2FlapFlightPawn>(UGameplayStatics::GetPlayerPawn(this,0)))
                if(!Bird->IsUIHidden()) Bird->ToggleUIHidden();
        UGameplayStatics::GetPlayerController(this,0)->SetViewTarget(View);
        UAudioMixerBlueprintLibrary::StartRecordingOutput(this,18);
    }
    // Let temporal history settle after the close-up camera move before capture.
    if(ExperienceCamera && FParse::Param(FCommandLine::Get(),TEXT("B2FVolcanicTest")))
    {
        const int32 View=Elapsed<6 ? 0 : Elapsed<10 ? 1 : Elapsed<14 ? 2 : Elapsed<18 ? 3 : 4;
        const FVector RockViews[]={FVector(-20500,11000,4700),FVector(-32500,19300,350),FVector(26700,6800,1300),FVector(16000,-10500,4800),FVector(0,-13000,21000)};
        const FVector Targets[]={FVector(-38200,26700,650),FVector(-36600,21000,100),FVector(36500,16500,450),FVector(12000,-36000,1800),FVector(0,22000,0)};
        ExperienceCamera->SetActorLocation(RockViews[View]);
        ExperienceCamera->SetActorRotation((Targets[View]-RockViews[View]).Rotation());
    }
    if(ExperienceCamera && Campus)
    {
        const int32 Index=FMath::Clamp(int32((Elapsed-2)/4),0,6);
        const FName CameraTag(*FString::Printf(TEXT("CampusAnchor_View%d"),Index));
        for(TActorIterator<AActor> It(GetWorld());It;++It)if(It->ActorHasTag(CameraTag))
        {ExperienceCamera->SetActorLocationAndRotation(It->GetActorLocation(),It->GetActorRotation());break;}
        CastChecked<ACameraActor>(ExperienceCamera)->GetCameraComponent()->SetFieldOfView(Index==0?70:Index==4?65:75);
    }
    if(ExperienceCamera && Cliffs)
    {
        const int32 Index=FMath::Clamp(int32((Elapsed-2)/4),0,3);
        const FVector GroundEye(-72500,46000,Born2FlapBay::Height(-72500,46000)+170);
        const FVector Eyes[]={FVector(-70000,55500,3000),FVector(-71000,45900,2750),FVector(-56000,39000,9000),GroundEye};
        const FVector Targets[]={FVector(-73000,47500,1150),FVector(-69000,50500,1100),FVector(-73500,41500,1100),GroundEye+FVector(3000,900,-150)};
        ExperienceCamera->SetActorLocationAndRotation(Eyes[Index],(Targets[Index]-Eyes[Index]).Rotation());
        CastChecked<ACameraActor>(ExperienceCamera)->GetCameraComponent()->SetFieldOfView(70);

    }
    if(ExperienceCamera && EastShore)
    {
        const int32 Index=FMath::Clamp(int32((Elapsed-2)/4),0,3);
        const double Y=Born2FlapBay::EastShoreEdge(73500)-2200;
        const FVector Close(73500,Y,Born2FlapBay::Height(73500,Y)+170);
        const FVector Wood(66000,27000,Born2FlapBay::Height(66000,27000)+190);
        const FVector Eyes[]={FVector(76000,57000,1500),Close,FVector(45000,43000,9000),Wood};
        const FVector Targets[]={FVector(73000,48500,150),Close+FVector(3200,1100,-130),FVector(73000,35000,300),Wood+FVector(-1800,-3500,0)};
        ExperienceCamera->SetActorLocationAndRotation(Eyes[Index],(Targets[Index]-Eyes[Index]).Rotation());
        CastChecked<ACameraActor>(ExperienceCamera)->GetCameraComponent()->SetFieldOfView(70);
        if(FParse::Param(FCommandLine::Get(),TEXT("B2FEasternStationTest")))
        {
            const FVector StationEyes[]={FVector(50500,17000,Born2FlapBay::Height(50500,17000)+180),FVector(76900,39900,Born2FlapBay::Height(76900,39900)+180),FVector(86500,57000,1100),FVector(74000,47000,6500)};
            const FVector StationTargets[]={FVector(80800,42800,1500),FVector(80800,43100,1100),FVector(83500,44500,0),FVector(81200,42600,900)};
            ExperienceCamera->SetActorLocationAndRotation(StationEyes[Index],(StationTargets[Index]-StationEyes[Index]).Rotation());
        }
        if(FParse::Param(FCommandLine::Get(),TEXT("B2FEastStrandTest")))
        {
            // Inspect both ends of the old coarse-sand patch and the woodland toe.
            const FVector StrandEyes[]={FVector(40500,6500,260),FVector(46000,8500,420),FVector(42000,16000,3600),FVector(49500,16000,1100)};
            const FVector StrandTargets[]={FVector(47000,7000,100),FVector(41000,7500,50),FVector(47500,7000,150),FVector(45000,9000,100)};
            ExperienceCamera->SetActorLocationAndRotation(StrandEyes[Index],(StrandTargets[Index]-StrandEyes[Index]).Rotation());
        }
    }
    if(ExperienceCamera && FParse::Param(FCommandLine::Get(),TEXT("B2FSandDetailTest")))
    {
        const int32 Index=FMath::Clamp(int32((Elapsed-2)/4),0,3);
        const FVector Eyes[]={FVector(0,3000,95),FVector(-5000,4000,190),FVector(0,3000,800),FVector(0,6500,160)};
        const FVector Targets[]={FVector(120,3200,20),FVector(-4200,4500,35),FVector(0,3800,0),FVector(700,9000,-30)};
        ExperienceCamera->SetActorLocationAndRotation(Eyes[Index],(Targets[Index]-Eyes[Index]).Rotation());
    }
    if(FParse::Param(FCommandLine::Get(),TEXT("B2FBirdWaterTest")) && ExperienceCapture==2 && Elapsed>12)
    {
        const FVector Position=UGameplayStatics::GetPlayerPawn(this,0)->GetActorLocation();
        ExperienceCamera->SetActorLocation(Position+FVector(-150,20,160));
        ExperienceCamera->SetActorRotation((Position+FVector(-40,0,0)-ExperienceCamera->GetActorLocation()).Rotation());
    }
    if(ExperienceCapture<CaptureCount && Elapsed>5+ExperienceCapture*4)
    {
        const bool BirdView=FParse::Param(FCommandLine::Get(),TEXT("B2FBirdWaterTest"));
        const bool Volcanic=FParse::Param(FCommandLine::Get(),TEXT("B2FVolcanicTest"));
        FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("%s_%s_%s_%d.png"),EastShore ? TEXT("EAST_SHORE") : Campus ? TEXT("CAMPUS") : Volcanic ? TEXT("VOLCANIC") : BirdView ? TEXT("BIRD_WATER") : TEXT("EXPERIENCE"),*Level,*Conditions.Weather,ExperienceCapture),false,false);
        ++ExperienceCapture;
    }
    if(Elapsed>15 && !bTestDone)
    {
        bool Pass=SurfaceCollection!=nullptr;
        for(TActorIterator<ABorn2FlapSoundscape> It(GetWorld());It;++It) Pass &= It->ValidateAudio();
        if(Level==TEXT("Shiomori"))
        {
            int Count=0;
            for(TActorIterator<ABorn2FlapSurf> It(GetWorld());It;++It){++Count;Pass &= It->ValidateGeometry();}
            Pass &= Count==1;
        }
        const auto& W=Born2FlapWeather::Profile(Conditions.Weather);
        Pass &= !W.Rain || Wetness>.7f;
        Pass &= !W.Snow || SnowCoverage>.4f;
        // Actual roof collision probe, including a start below the roof.
        if(W.Rain || W.Snow)
        {
            auto* Roof=GetWorld()->SpawnActor<AActor>();
            auto* Box=NewObject<UBoxComponent>(Roof);
            Roof->SetRootComponent(Box);Box->SetBoxExtent(FVector(400,400,20));
            Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);Box->SetCollisionResponseToAllChannels(ECR_Block);
            Box->RegisterComponent();Roof->SetActorLocation(FVector(0,0,8000));
            Pass &= SurfaceHeight(FVector(0,0,7500))>=8019;
            Roof->Destroy();
        }
        UAudioMixerBlueprintLibrary::StopRecordingOutput(this,EAudioRecordingExportType::WavFile,
            FString::Printf(TEXT("EXPERIENCE_%s_%s"),*Level,*Conditions.Weather),FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()/TEXT("BouncedWavFiles")));
        if(Campus)
        {
            auto Probe=[&](const TCHAR* Name,const FVector& A,const FVector& B,bool ExpectedHit)
            {
                FHitResult Hit; FCollisionQueryParams Query(SCENE_QUERY_STAT(CampusVerification),true);
                const bool Found=GetWorld()->LineTraceSingleByChannel(Hit,A,B,ECC_WorldStatic,Query);
                const bool Correct=Found==ExpectedHit;
                UE_LOG(LogTemp,Display,TEXT("CampusProbe %s %s hit=%d actor=%s z=%.1f"),Name,Correct?TEXT("PASS"):TEXT("FAIL"),Found,*GetNameSafe(Hit.GetActor()),Hit.ImpactPoint.Z);
                return Correct;
            };
            auto Anchor=[&](const TCHAR* Name)
            {
                const FName Tag(*(FString(TEXT("CampusAnchor_"))+Name));
                for(TActorIterator<AActor> It(GetWorld());It;++It)if(It->ActorHasTag(Tag))return It->GetActorLocation();
                Pass=false;return FVector::ZeroVector;
            };
            const FVector Hangar=Anchor(TEXT("Hangar"));
            Pass &= Probe(TEXT("hangar open central handling aisle"),Hangar+FVector(0,2400,0),Hangar+FVector(0,-300,0),false);
            Pass &= Probe(TEXT("hangar roof"),Hangar+FVector(0,0,1350),Hangar+FVector(0,0,50),true);
            for(const TCHAR* Name:{TEXT("Forecourt"),TEXT("Field"),TEXT("Path"),TEXT("Shrine"),TEXT("Terrace")})
            {const FVector P=Anchor(Name);Pass &= Probe(Name,P+FVector(0,0,1800),P+FVector(0,0,100),true);}
            FHitResult ClearanceHit;
            FCollisionQueryParams ClearanceQuery(SCENE_QUERY_STAT(CampusAircraftClearance),true);
            const bool Obstructed=GetWorld()->SweepSingleByChannel(ClearanceHit,Hangar+FVector(0,2400,0),Hangar+FVector(0,-300,0),
                FQuat::Identity,ECC_WorldStatic,FCollisionShape::MakeBox(FVector(300,180,120)),ClearanceQuery);
            Pass &= !Obstructed;
            UE_LOG(LogTemp,Display,TEXT("CampusProbe 6m aircraft handling envelope %s actor=%s"),Obstructed?TEXT("FAIL"):TEXT("PASS"),*GetNameSafe(ClearanceHit.GetActor()));
            UE_LOG(LogTemp,Display,TEXT("CampusTest %s"),Pass?TEXT("PASS"):TEXT("FAIL"));
        }
        UE_LOG(LogTemp,Display,TEXT("WeatherExperienceTest %s: surf geometry, sound playback, surface response, roof shelter; wet=%.2f snow=%.2f"),Pass ? TEXT("PASS") : TEXT("FAIL"),Wetness,SnowCoverage);
        bTestDone=true;
    }
    if(Elapsed>(Campus?33:FParse::Param(FCommandLine::Get(),TEXT("B2FVolcanicTest"))?25:18)) FPlatformMisc::RequestExit(false);
}
void ABorn2FlapWeather::CheckTest()
{
    if(Elapsed>2 && !bCaptured)
    {
        auto* PC=UGameplayStatics::GetPlayerController(this,0);
        auto* View=GetWorld()->SpawnActor<ACameraActor>();
        const FVector Location=Level==TEXT("Shiomori") ? FVector(0,-6000,550) : FVector(0,0,1800);
        View->SetActorLocation(Location);
        View->SetActorRotation(FRotator(12,Level==TEXT("Shiomori") ? 90 : 20,0));
        PC->SetViewTarget(View);
        bCaptured=true;
    }
    if(Elapsed>5 && !bTestDone)
    {
        FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("WEATHER_%s_%s_%s.png"),*Level,*Conditions.Weather,*Conditions.Time),false,false);
        bool Pass=bApplied;
        for(const FString& L:{FString(TEXT("Ravenstonefield")),FString(TEXT("Shiomori")),FString(TEXT("Training"))})
            for(const FString& W:Born2FlapWeather::WeatherOptions(L))
                for(const FString& T:Born2FlapWeather::TimeOptions(L,W))
                {
                    const FBorn2FlapConditions C{W,T};
                    const FString Options=Born2FlapWeather::TravelOptions(L,C);
                    Pass &= UGameplayStatics::ParseOption(TEXT("?")+Options,TEXT("Weather"))==W;
                    Pass &= UGameplayStatics::ParseOption(TEXT("?")+Options,TEXT("DayTime"))==T;
                    for(int32 I=0;I<12;++I)
                    {
                        const FVector P(I*320.,I*-640.,I*350.);
                        const FVector Wind=Born2FlapWeather::Wind(L,C,P,I*17.);
                        Pass &= !Wind.ContainsNaN() && Wind.Size()<20.;
                        Pass &= Wind.Equals(Born2FlapWeather::Wind(L,C,P,I*17.),1e-8);
                    }
                }
        const auto Invalid=Born2FlapWeather::Validate(TEXT("Training"),{TEXT("snow"),TEXT("night")});
        Pass &= Invalid.Weather==TEXT("sunny") && Invalid.Time==TEXT("noon");
        Pass &= Positions.Num()==(Born2FlapWeather::Profile(Conditions.Weather).Rain ? 480 : (Born2FlapWeather::Profile(Conditions.Weather).Snow ? 300 : 0));
        UE_LOG(LogTemp,Display,TEXT("WeatherTest %s: profile restrictions, travel options, finite deterministic wind and precipitation"),Pass ? TEXT("PASS") : TEXT("FAIL"));
        bTestDone=true;
    }
    if(Elapsed>7) FPlatformMisc::RequestExit(false);
}