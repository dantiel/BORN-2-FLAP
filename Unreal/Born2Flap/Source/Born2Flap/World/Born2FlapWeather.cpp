#include "World/Born2FlapWeather.h"
#include "World/Born2FlapBayTerrain.h"
#include "Game/Born2FlapGameMode.h"
#include "Rendering/Born2FlapGraphics.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Components/PostProcessComponent.h"
#include "Components/LocalFogVolumeComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyAtmosphereComponent.h"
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
#include "Engine/TextureRenderTarget2D.h"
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
    if (Level.IsEmpty())
    {
        AtmosphereRandom.GenerateNewSeed();
        SkyPhase = AtmosphereRandom.FRandRange(0.f, 1000.f);
    }
    Level=InLevel;
    Conditions=Born2FlapWeather::Validate(Level,InConditions);
    bApplied=false;
}
void ABorn2FlapWeather::SetMapMode(bool bInMapMode)
{
    bMapMode=bInMapMode;
    RefreshCloudAndFog();
}
void ABorn2FlapWeather::RefreshCloudAndFog()
{
    if(!GetWorld()) return;
    const auto& W=Born2FlapWeather::Profile(Conditions.Weather);
    const auto& Ssn=Born2FlapWeather::Season(Conditions.Season);
    // Volumetric clouds: hidden entirely while the map is open, otherwise the
    // normal weather rule (mirrors Apply()).
    Clouds->SetVisibility(!bMapMode && W.Cloud>.04f);
    // Exponential height fog: near-zero density in map mode so the ground stays
    // readable; otherwise the weather+season density (mirrors Apply()).
    const float FogDensity=bMapMode ? .0001f : FMath::Max(0.f,W.Fog+Ssn.FogBias);
    for(TActorIterator<AActor> It(GetWorld());It;++It)
    {
        TInlineComponentArray<UExponentialHeightFogComponent*> Fogs(*It);
        for(auto* Fog:Fogs) Fog->SetFogDensity(FogDensity);
    }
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
    // Balance direct sun against ambient so shadows read as shaded ground, not
    // black cut-outs — but keep the fill in check: the original over-correction
    // (skylight floor 32, 5x GI, bright fog inscatter) white-washed distance and
    // washed the shadows out to grey. The fill now sits lower (harder shadow
    // edges, more modelling contrast) while the penumbra still widens as the sun
    // sinks so low-angle light never turns into hard black silhouettes.
    const float SunElevation=D.Elevation+Ssn.SunElevation;
    const float LowSun=FMath::Clamp(1.f-SunElevation/32.f,0.f,1.f);
    // Overcast sky = diffuse light. A broad cloud deck scatters the sun disc
    // into a wide soft source (large penumbra) and its own light fills the
    // shadow side, so shadows read as half-shadow — never hard black cut-outs.
    // Thick cloud/rain/snow push this almost to a flat, shadowless light.
    const float Cloudy=FMath::Clamp(W.Cloud,0.f,1.f);
    // Ambient fill sits a touch lower still: the GI flood (IndirectLightingIntensity
    // + skylight leaking) was driving the ground so bright that auto-exposure had
    // to clamp down hard — which darkened the sky and left the fog to white-out the
    // distance on its own. A lower fill keeps the ground readable without forcing
    // the adaptation to fight it.
    const float AmbientFill=12.0f+6.0f*LowSun+6.0f*Cloudy;
    const float SunScale=0.13f;
    const float SunIntensity=D.Lux*W.Sunlight*Ssn.SunLux*SunScale;
    // Wider base penumbra (softer edges in full sun) + a cloud-scaled spread.
    const float SoftAngle=FMath::Lerp(10.0f,18.0f,LowSun)+10.0f*Cloudy;
    // Desert canyon (Yunsha) needs extra ambient: bright sand bounces a lot of
    // light back into the gorge, yet its clear low-humidity sky scatters little,
    // so the raw sky capture reads dim next to the blinding sun. A per-level
    // lift keeps the gorge floor out of pitch black without flattening the rest.
    const float LevelAmbient=Level==TEXT("Yunsha") ? 1.15f : 1.0f;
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
            Sun->SetIntensity(SunIntensity);
            // The authored sun may be in blackbody temperature mode, which
            // overrides LightColor with a ~6500K white and is why the warm
            // season tint never showed (the "colourless light" complaint).
            // Force explicit colour so the desert gold actually lands.
            Sun->SetUseTemperature(false);
            Sun->SetLightColor(LightColor);
            Sun->SetLightSourceSoftAngle(SoftAngle);
            ++SunCount;
            UE_LOG(LogTemp, Warning, TEXT("WEATHERDBG sun-set %s rot=%s int=%.1f"),
                *Sun->GetOwner()->GetName(), *SunRotation.ToString(),
                SunIntensity);
        }
        TInlineComponentArray<USkyLightComponent*> Skies(*It);
        for(auto* Sky:Skies)
        {
            Sky->SetMobility(EComponentMobility::Movable);
            Sky->SetRealTimeCapture(true);
            // The lower hemisphere defaults to solid black (the "ground blocks the
            // sky" planet model), so sheltered ground reads pitch-dark even under a
            // bright sky. Disable it: the lower hemisphere then approximates the
            // sky's own bounce -- the "reflected from clouds and everything" fill
            // that softens every shadow instead of cutting it to black.
            Sky->bLowerHemisphereIsBlack=false;
            Sky->MarkRenderStateDirty();
            const float SkyI=(D.Night ? 1.f : AmbientFill*LevelAmbient)*Ssn.SkyIntensity;
            Sky->SetIntensity(SkyI);
            // Lumen routes the skylight's GI (indirect) contribution through the
            // surface cache; a separate multiplier lifts that path so the sky's
            // own light + cloud/everything bounce actually reach shadowed ground.
            Sky->SetIndirectLightingIntensity(D.Night ? 1.f : (Level==TEXT("Yunsha") ? 1.3f : 1.2f));
            UE_LOG(LogTemp, Warning, TEXT("WEATHERDBG skylight-set %s int=%.1f"),
                *Sky->GetOwner()->GetName(), SkyI);
        }
        TInlineComponentArray<UExponentialHeightFogComponent*> Fogs(*It);
        for(auto* Fog:Fogs)
        {
            bFogFound=true;
            Fog->SetFogDensity(FMath::Max(0.f,W.Fog+Ssn.FogBias)*0.6f);
            Fog->SetFogHeightFalloff(W.Id==TEXT("mist") ? .08f : .25f);
            // Inscattering colour is the tint distant geometry fades TOWARD, so it
            // must read as dim atmospheric blue — never a bright near-white. The
            // old .45/.52/.60 haze was still luminous enough that a distant temple
            // or ridge converged on a washed-out sheet. A darker blue-grey keeps
            // distance modelled (cooler, receding) instead of bleached.
            Fog->SetFogInscatteringColor(D.Night ? FLinearColor(.05f,.08f,.15f) : (Level==TEXT("Yunsha") ? FLinearColor(.10f,.085f,.065f) : FLinearColor(.07f,.10f,.16f)));
            Fog->SetVolumetricFog(true);
            // No FogMaxOpacity cap: a cap freezes the fade at one opacity and reads
            // as a hard "threshold" band beyond which everything stays uniformly
            // hazed. Let the exponential falloff run to full opacity toward the dim
            // blue-grey above so the near->far fade stays smooth (transient) rather
            // than stepping to a bright plateau.
        }
        // The photometric sun (~17k lux) over-drives the SkyAtmosphere's aerial
        // perspective — the wavelength-flat Mie in-scatter that white-washes the
        // distance and draws a bright "threshold" band at the horizon. Pull Mie
        // down (less white haze) and lift Rayleigh (brighter blue sky) so distance
        // recedes cool instead of bleaching, and the overhead sky stops reading
        // dark against the sun-lit ground.
        TInlineComponentArray<USkyAtmosphereComponent*> Airs(*It);
        for(auto* Air:Airs)
        {
            if(Air->ComponentHasTag(TEXT("B2FAtmosScaled"))) continue;
            Air->ComponentTags.Add(TEXT("B2FAtmosScaled"));
            // Yunsha keeps more Mie (warm horizon glow) and more Rayleigh
            // (brighter blue overhead) than the coastal levels: the desert sky
            // needs its golden rim, and the earlier 0.30 Mie cut left it dark
            // and colourless. Other levels keep the proven de-hazed balance.
            Air->RayleighScattering=Air->RayleighScattering*(Level==TEXT("Yunsha")?1.5f:1.5f);
            Air->MieScattering=Air->MieScattering*(Level==TEXT("Yunsha")?0.36f:0.28f);
            // The remaining "distance too bright / washed out" is the aerial-
            // perspective in-scatter: the photometric sun (~17k lux) pumps a huge
            // amount of wavelength-flat Mie light along the view ray, so distant
            // ridges/temples converge on a bright white sheet even when the sky
            // and near-field are correct. Cutting MieScattering further would
            // starve the sky's warm horizon glow, so instead absorb the in-scatter
            // (raise MieAbsorption): far geometry recedes darker/hazier without
            // touching the sky or the close-up light.
            Air->MieAbsorption=Air->MieAbsorption*(Level==TEXT("Yunsha")?6.0f:4.0f);
        }
        // The authored cloud props must not survive a clear-weather selection.
        if(It->GetName().Contains(TEXT("Cloud")) && *It!=this && !It->ActorHasTag(TEXT("YunshaCloud")))
            It->SetActorHiddenInGame(true);
    }
    if(!bFogFound)
    {
        auto* Fog=GetWorld()->SpawnActor<AExponentialHeightFog>();
        Fog->GetComponent()->SetFogDensity(W.Fog);
        Fog->GetComponent()->SetVolumetricFog(true);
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
            for(auto* Vol:Vols) Vol->SetRadialFogExtinction(.65f*StandingMist);
        }
    }
    auto& S=PostProcess->Settings;
    const auto* Range=IConsoleManager::Get().FindConsoleVariable(TEXT("r.DefaultFeature.AutoExposure.ExtendDefaultLuminanceRange"));
    const float EV=Born2FlapWeather::Exposure(Conditions)-(Level==TEXT("Yunsha") && !D.Night ? .1f : 0.f);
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
    S.AutoExposureLowPercent=20.f;
    S.AutoExposureHighPercent=65.f;
    if(D.Night)
    {
        // Night keeps the histogram (the dark sky no longer drags the
        // adaptation) inside a wide window — moonlit moods still adapt.
        S.AutoExposureBias=0.f;
        const float EVMin=EV-3.f;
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
        // instead of the sky. A constant mild bias keeps the ground lifted
        // without a sun-elevation swing that intermittently darkens the sky
        // and washes out noon. The mid-tone band still does the heavy lifting.
        const float EVMin=EV-3.f;
        const float EVMax=EV+1.0f;
        S.AutoExposureMinBrightness=Range && Range->GetInt() ? EVMin : FMath::Pow(2.f,EVMin);
        S.AutoExposureMaxBrightness=Range && Range->GetInt() ? EVMax : FMath::Pow(2.f,EVMax);
        // A small lift restores the sky: the GI floor is now pulled down (so the
        // bright ground no longer forces auto-exposure to clamp the whole frame
        // dark) and the fog inscatter is darkened (so this lift no longer washes
        // the distance white). The mid-tone band still does the bulk of the work.
        S.AutoExposureBias=(Level==TEXT("Yunsha")?0.6f:0.5f);
    }
    // TEMP DIAGNOSTIC (black-water): expose the adaptation window so the
    // live game log reveals where the histogram actually lands.
    UE_LOG(LogTemp, Warning, TEXT("WEATHERDBG exposure ev=%.2f night=%d bias=%.2f suns=%d"),
        EV, D.Night ? 1 : 0, S.AutoExposureBias, SunCount);
    // Global ambient floor: multiply the Lumen GI contribution on every level
    // so sky + cloud bounce and everything-reflected light fill out the direct
    // sun's shadows instead of leaving black cut-outs under canopies. The
    // multiplier was pulled back from 5x to ~3.5x so distance reads as modelled
    // air, not a flat white sheet, and shadows keep their edge. Night needs the
    // largest lift (its exposure window sits 8+ stops below noon).
    S.bOverride_IndirectLightingIntensity=true;
    // Pulled back further: the 3.5-4x multiplier flooded interiors (the Jade
    // Palace reads over-lit) and, more subtly, drove the ground so bright that
    // auto-exposure had to darken the whole frame — which is why the sky looked
    // too dark while the distance still blew out. A lower floor keeps the sky
    // bright and the temple interior balanced.
    S.IndirectLightingIntensity=D.Night?3.4f:(Level==TEXT("Yunsha")?1.3f:1.2f);
    // Lumen skylight leaking is a POST-PROCESS setting, not the r.Lumen.SkylightLeaking
    // CVar (that CVar does not exist — the graphics ladder writes a no-op). It is the
    // "sky light seeps into every occluded pocket" ambient floor: canyon walls, rock
    // creases and under-pillar shade stop reading as pitch black once the sky is allowed
    // to leak through the surface cache. Yunsha's gorge gets the largest leak; night
    // keeps a small one so moonlit moods stay dark.
    S.bOverride_LumenSkylightLeaking=true;
    S.LumenSkylightLeaking=D.Night?0.005f:(Level==TEXT("Yunsha")?0.010f:0.009f);
    // Restore the colour the over-bright ambient fill was bleaching out of the
    // ground: a gentle saturation lift (plus a whisper of contrast) puts the
    // copper/autumn and coastal tones back into the sunlit scene without
    // re-brightening it, so the sky stays bright and the ground stays modelled.
    S.bOverride_ColorSaturation=true;
    S.ColorSaturation=FVector4(1.15f,1.15f,1.15f,1.f);
    S.bOverride_ColorContrast=true;
    S.ColorContrast=FVector4(1.04f,1.04f,1.04f,1.f);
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
    // Volumetric clouds. UE 5.8's m_SimpleVolumetricCloud exposes Layout_*
    // parameters — the legacy Cloud_GlobalCoverage/Cloud_GlobalDensity names the
    // old code set are gone, so weather had silently stopped driving the sky.
    // (MI_YunshaVolumetricCloud does not exist yet, so every level falls back
    // to the engine instance; density/coverage are authored here instead.)
    UMaterialInterface* CloudParent=nullptr;
    if(Level==TEXT("Yunsha"))
        CloudParent=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Yunsha/Materials/MI_YunshaVolumetricCloud"));
    if(!CloudParent)
        CloudParent=LoadObject<UMaterialInterface>(nullptr,TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst"));
    if(CloudParent)
    {
        CloudMaterial=UMaterialInstanceDynamic::Create(CloudParent,this);
        // Cloud_GlobalCoverage: positive adds cloud, negative removes. W.Cloud
        // is 0..1 (sunny .08, cloudy .72, rain .92, mist .35, snow .85). UE 5.8
        // kept the legacy name -- there is NO "Layout_GlobalCoverage" parameter,
        // so the old Layout_* guess was a silent no-op that left the sky bare.
        CloudMaterial->SetScalarParameterValue(TEXT("Cloud_GlobalCoverage"),FMath::Lerp(-.2f,1.15f,W.Cloud));
        CloudMaterial->SetScalarParameterValue(TEXT("Cloud_GlobalDensity"),1.05f+2.35f*W.Cloud);
        // Finer cloud field: Layout_CloudGlobalScale is the world-space tile size
        // (km) of the global cloud pattern — the engine samples uv = world/scale.
        // The engine default (~100 km) reads as a few huge, coarse blobs; 6 km
        // matches the Yunsha gorge's sky-temple scale and tiles the pattern tight
        // enough for a dense, pebbled deck the summits poke through.
        CloudMaterial->SetScalarParameterValue(TEXT("Layout_CloudGlobalScale"),6.f + 2.f*FMath::Sin(SkyPhase) + 2.f*W.Cloud);
        // Cloud types: R=stratocumulus, G=altostratus, B=cirrostratus, A=nimbostratus.
        // A dense stratocumulus deck + thin altostratus; heavy cloud/rain/snow
        // thickens into nimbostratus. Albedo stays bright so the deck reads as a
        // solid sea from above rather than a faint nebula.
        const float Sc=FMath::Clamp(.6f+W.Cloud*.6f,0.f,1.f);
        const float As=FMath::Clamp(W.Cloud*.55f,0.f,1.f);
        const float Ci=FMath::Clamp(.18f+W.Cloud*.22f+.16f*FMath::Sin(SkyPhase)+.18f*(1.f-Ssn.SkyIntensity),0.f,1.f);
        const float Nb=(W.Rain||W.Snow)?FMath::Clamp(W.Cloud,0.f,1.f):FMath::Clamp((W.Cloud-.55f)*2.f,0.f,1.f);
        CloudMaterial->SetVectorParameterValue(TEXT("Layout_CloudType"),FLinearColor(Sc,As,Ci,Nb));
        CloudMaterial->SetVectorParameterValue(TEXT("Cloud_AlbedoColor"),FLinearColor(1.f,1.f,1.f,1.f));
        // Wind drift along the level's prevailing heading, scaled by weather wind.
        const float Hdg=FMath::DegreesToRadians(Born2FlapWeather::DefaultWindDirection(Level));
        const float Drift=W.WindSpeed*.03f;
        CloudMaterial->SetVectorParameterValue(TEXT("Layout_WindControls"),
            FLinearColor(FMath::Cos(Hdg)*Drift,FMath::Sin(Hdg)*Drift,0.f,1.f));
        Clouds->SetSkyLightCloudBottomOcclusion(.08f+.16f*W.Cloud);
        Clouds->SetMaterial(CloudMaterial);
        // Per-ray sample scales follow the user's cloud-quality tier (base 96
        // view rays, base 10 shadow rays). The resolution/reconstruction mode is
        // driven separately by Born2FlapGraphics::ApplyCloudQuality
        // (r.VolumetricRenderTarget.Mode) — that is the lever that removes the
        // blocky/pixelated look; these scales add ray-march fidelity on top.
        const int32 CloudQ = Born2FlapGraphics::GetCloudQuality();
        Clouds->SetViewSampleCountScale(1.0f + static_cast<float>(CloudQ));         // 96..384 rays
        Clouds->SetShadowViewSampleCountScale(1.0f + 0.5f * static_cast<float>(CloudQ)); // 10..25 rays
        Clouds->SetbUsePerSampleAtmosphericLightTransmittance(true);
        if(Level==TEXT("Yunsha"))
        {
            // The gorge's cloud sea hugs the sky-temple summits (230-610 m): a
            // low, thick deck the tallest pillars poke through, so the largest
            // POI looks DOWN onto a dense cloud sea from above. Rain lowers it.
            Clouds->SetLayerBottomAltitude(W.Rain ? .15f : Conditions.Season==TEXT("dry") ? .32f : .19f);
            Clouds->SetLayerHeight(W.Rain ? .45f : .40f);
        }
        else
        {
            Clouds->SetLayerBottomAltitude(W.Rain || W.Snow ? .6f : 1.5f);
            Clouds->SetLayerHeight(W.Rain || W.Snow ? 2.5f : 2.2f);
        }
        // Sunny still shows a few orographic wisps (the Yunsha mask), so show
        // whenever any cloud is present rather than past a hard threshold.
        Clouds->SetVisibility(!bMapMode && W.Cloud>.04f);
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
    const auto& D=Born2FlapWeather::DayTime(Conditions.Time);
    const auto& S=Born2FlapWeather::Season(Conditions.Season);
    // GPU wind-field parameters — the field is now the single wind authority, so
    // it is parameterised directly from the weather conditions (heading/strength/
    // wander/thermal), NOT fed from the CPU-layered Flow vector below.
    const double SpeedScale   = Conditions.WindSpeed>=0.   ? (double)Conditions.WindSpeed   : 1.;
    const double GustScale    = Conditions.WindGust>=0.    ? (double)Conditions.WindGust    : 1.;
    const double RandomScale  = Conditions.WindRandom>=0.  ? (double)Conditions.WindRandom  : 1.;
    const double ThermalScale = Conditions.WindThermal>=0. ? (double)Conditions.WindThermal : 1.;
    const double Strength = W.WindSpeed*S.WindSpeedScale*(Level==TEXT("Training") ? .5 : 1.)*(D.Night ? .65 : 1.)*SpeedScale;
    const double HeadingDeg = (Conditions.WindDir>=0. ? (double)Conditions.WindDir : (double)Born2FlapWeather::DefaultWindDirection(Level)) + (double)S.WindDirBias;
    const double Heading = FMath::DegreesToRadians(HeadingDeg);
    const double Wander = S.WindRandom*RandomScale;
    const double GustMag = W.Gust*S.WindGustScale*GustScale;
    const double GustLevel = FMath::Clamp(GustMag/4.0, 0.0, 1.0);
    // Thermals: only the valley vents buoyant columns (Shiomori rides wave wind,
    // Yunsha the desert soaring wind, Training is calm).
    const double ThermalFactor = (Level==TEXT("Valley"))
        ? W.Thermals*S.WindThermalScale*ThermalScale*(D.Night ? .02 : (D.Id==TEXT("noon") ? 1. : .45))
        : 0.0;
    const FVector Flow=Born2FlapWeather::Wind(Level,Conditions,GetActorLocation(),Time);
    if (CloudMaterial)
    {
        // The layout shader multiplies velocity by absolute time. Feeding instant
        // gusts into it makes old skies jump. Advect with the prevailing wind
        // and let a slowly evolving pressure field change cover independently.
        const float Travel = float(Time * (.0008 + Strength * .00018));
        const float Front = FMath::PerlinNoise1D(SkyPhase + Travel);
        const float Cover = FMath::Clamp(W.Cloud + .23f*Front + S.FogBias*2.f, .025f, 1.f);
        CloudMaterial->SetScalarParameterValue(TEXT("Cloud_GlobalCoverage"),FMath::Lerp(-.2f,1.15f,Cover));
        CloudMaterial->SetVectorParameterValue(TEXT("Layout_WindControls"),
            FLinearColor(FMath::Cos(Heading)*Strength*.035,FMath::Sin(Heading)*Strength*.035,.6f,.5f));
    }
    // Yunsha's dust/mirage/stars drift and shimmer with the same live wind the
    // flight physics and foliage sway already sample. SkyWind.w carries time.
    if(YunshaSkyMaterial) YunshaSkyMaterial->SetVectorParameterValue(TEXT("SkyWind"),FLinearColor(Flow.X,Flow.Y,Flow.Z,(float)Time));
    if(auto* Camera=UGameplayStatics::GetPlayerCameraManager(this,0))
    {
        const FVector Center=Camera->GetCameraLocation();
        UpdateMist(Center,DeltaSeconds);
        // Live GPU wind field — the SINGLE wind authority. Bake the full field
        // (base wind + wander, curl turbulence, thermals, wave/obstacle drafts)
        // into the volume, centred on the camera so the flight readback always
        // covers the bird. It is parameterised from the weather conditions, not
        // the CPU Flow vector.
        {
            Born2FlapWindField::FParams WF;
            WF.Origin = Center - FVector(10000.0);
            WF.Extent = FVector(20000.0);
            WF.Size = FIntVector(64);
            WF.Time = float(Time);
            WF.Speed = float(Strength);
            WF.Gust = float(GustMag);
            WF.BaseDir = FVector(FMath::Cos(Heading), FMath::Sin(Heading), 0.0);
            WF.Heading = float(Heading);
            WF.Wander = float(Wander);
            WF.ThermalScale = float(ThermalFactor);
            WF.GustLevel = float(GustLevel);
            // Wave/obstacle coupling is DISABLED for now: those effects are still
            // owned by the CPU terrain samplers (Born2FlapWind::WaveDraft /
            // WaveVortices / WindwardLift / LeeDraft) layered on top of the GPU
            // base in Born2FlapWeather::Wind. The shader already implements the
            // Gerstner + volcanic-mound drafts; re-enabling them here is the
            // follow-up phase that deletes the CPU duplicates.
            (void)AShiomoriWaterDirector::Get(GetWorld());
            WindFieldTarget = Born2FlapWindField::EnsureTarget(WindFieldTarget.Get(), WF.Size);
            WindFieldReadbackTarget = Born2FlapWindField::EnsureReadbackTarget(WindFieldReadbackTarget.Get(), WF.Size);
            Born2FlapWindField::Update(WindFieldTarget.Get(), WindFieldReadbackTarget.Get(), WF);
        }
        Born2FlapWindField::PollReadback();
        UpdateGroundVolumes(Center, DeltaSeconds);
        // Foliage sway: materials now CONSUME the GPU field — a per-frame vector
        // trilinearly sampled from the volume at the camera, scaled by the sway
        // preference. This is what makes the GPU wind visible in the world.
        if(SurfaceCollection)
        {
            auto* MPC=GetWorld()->GetParameterCollectionInstance(SurfaceCollection);
            const float Sway=Born2FlapGraphics::GetWindSwayIntensity();
            const FVector FieldWind=Born2FlapWindField::SampleWorld(Center);
            MPC->SetVectorParameterValue(TEXT("Wind"),FLinearColor(FieldWind.X*Sway,FieldWind.Y*Sway,FieldWind.Z*Sway,1.f));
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
            // Foliage wind slider scales the precipitation drift too: at 0 the
            // rain/snow falls straight, at 1 it drifts at full wind strength.
            PrecipitationFX->SetVectorParameter(TEXT("Wind"),Flow*100*Born2FlapGraphics::GetWindSwayIntensity());
        }
        for(int32 I=0;I<Positions.Num();++I)
        {
            FVector Velocity=Born2FlapWeather::Wind(Level,Conditions,Positions[I],Time)*100*Born2FlapGraphics::GetWindSwayIntensity();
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
    const bool bOn=!bMapMode && Mist>0.03f;
    for(auto& Entry:MistBanks)
    {
        UNiagaraComponent* Bank=Entry.Get();
        if(!Bank) continue;
        if(!bOn){Bank->SetVisibility(false);Bank->Deactivate();continue;}
        Bank->SetVisibility(true);if(!Bank->IsActive()) Bank->Activate();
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
void ABorn2FlapWeather::UpdateGroundVolumes(const FVector& Camera, float Dt)
{
    VolumeTime += Dt;
    if (VolumeTime < .10f) return;
    const float Step = FMath::Min(VolumeTime, .35f);
    VolumeTime = 0.f;
    auto* GM = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    if (!GM) return;
    const auto& Profile = Born2FlapWeather::Profile(Conditions.Weather);
    const bool Sandy = Level == TEXT("Yunsha") && !Profile.Rain && !Profile.Snow && Conditions.Weather != TEXT("mist");
    const float Mist = Conditions.Weather == TEXT("mist") ? .85f : MorningMistAmount();
    if (bMapMode || (!Sandy && Mist < .09f))
    {
        for (const auto& Bank : GroundBanks) Bank->SetVisibility(false);
        for (const auto& Core : SandCores) Core->SetVisibility(false);
        for (float& Age : GroundAges) Age = 0.f;
        return;
    }
    constexpr int32 Groups = 6, Lobes = 4;
    if (GroundBanks.IsEmpty())
    {
        for (int32 I=0; I<Groups*Lobes; ++I)
        {
            auto* Bank = NewObject<ULocalFogVolumeComponent>(this);
            Bank->SetupAttachment(RootComponent);
            Bank->SetVisibility(false);
            Bank->SetFogStartDistance(0.f);
            Bank->SetHeightFogExtinction(0.f);
            Bank->RegisterComponent();
            GroundBanks.Add(Bank);
        }
        auto* Sand = LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Weather/Materials/M_WindblownSandVolume"));
        auto* Sphere = LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere.Sphere"));
        if (Sand && Sphere)
        {
            for (int32 I=0; I<Groups; ++I)
            {
                auto* Core = NewObject<UStaticMeshComponent>(this);
                Core->SetupAttachment(RootComponent);
                Core->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Core->SetCastShadow(false);
                Core->SetStaticMesh(Sphere);
                Core->SetVisibility(false);
                SandFilms.Add(Core->CreateDynamicMaterialInstance(0,Sand));
                Core->RegisterComponent();
                SandCores.Add(Core);
            }
        }
        GroundAges.Init(0.f, Groups);
        GroundCenters.SetNum(Groups);
    }
    for (int32 I=0; I<Groups; ++I)
    {
        FVector& P = GroundCenters[I];
        float& Age = GroundAges[I];
        if (Age<=0 || FVector::DistSquared2D(P,Camera)>FMath::Square(24000.))
        {
            const float Angle = AtmosphereRandom.FRandRange(-PI,PI);
            const float Range = AtmosphereRandom.FRandRange(3500.f,13500.f);
            P = Camera + FVector(FMath::Cos(Angle)*Range,FMath::Sin(Angle)*Range,0);
            if (!Sandy && MistAnchors.IsValidIndex(I)) P = MistAnchors[I];
            Age = AtmosphereRandom.FRandRange(10.f,24.f);
        }
        P.Z = GM->GroundHeight(P.X,P.Y)+240.;
        const FVector Wind = Born2FlapWindField::SampleWorld(P);
        const float Speed = Wind.Size2D();
        P += FVector(Wind.X,Wind.Y,0)*Step*(Sandy ? 90.f : 22.f);
        Age -= Step;
        const FVector Along = Wind.GetSafeNormal2D();
        const FVector Across(-Along.Y,Along.X,0);
        const float Noise = FMath::PerlinNoise2D(FVector2D(P.X,P.Y)*.00014+FVector2D(SkyPhase,Elapsed*.05f));
        const float Lift = Sandy ? FMath::Clamp((Speed-1.f)*.21f+Noise*.35f,0.f,1.f)*(1.f-Wetness) : Mist;
        for (int32 J=0; J<Lobes; ++J)
        {
            auto* Bank = GroundBanks[I*Lobes+J].Get();
            FVector Q = P + Along*(J*680.) + Across*(440.*FMath::Sin(I*3.f+J+Elapsed*.19f));
            const float Radius = (Sandy ? 900.f : 1450.f)*(1.f+.17f*J+.25f*Noise);
            const bool Water = GM->IsWater(Q.X,Q.Y);
            Q.Z = (Water ? GM->WaterHeight() : GM->GroundHeight(Q.X,Q.Y)) - Radius*.34f;
            Bank->SetWorldLocation(Q);
            Bank->SetWorldScale3D(FVector(Radius/500.f));
            Bank->SetFogAlbedo(Sandy ? FLinearColor(.74f,.46f,.23f) : FLinearColor(.76f,.81f,.86f));
            Bank->SetRadialFogExtinction(Lift*(.72f+.08f*J)*FMath::Clamp(Age*.5f,0.f,1.f));
            Bank->SetVisibility(Lift>.015f && (!Sandy || !Water));
            if (J==1 && SandCores.IsValidIndex(I))
            {
                const float CoreRadius = Radius*(1.15f+.9f*Lift);
                SandCores[I]->SetWorldLocation(Q);
                SandCores[I]->SetWorldScale3D(FVector(CoreRadius/50.f));
                SandCores[I]->SetVisibility(Sandy && !Water && Lift>.015f);
                SandFilms[I]->SetScalarParameterValue(TEXT("Radius"),CoreRadius);
                SandFilms[I]->SetScalarParameterValue(TEXT("Density"),Lift*FMath::Clamp(Age*.5f,0.f,1.f));
                const float Light=Born2FlapWeather::DayTime(Conditions.Time).Night ? .04f : Profile.Sunlight;
                SandFilms[I]->SetVectorParameterValue(TEXT("Inscatter"), FLinearColor(1.1f,.85f,.55f)*Light);
            }
        }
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
        FVector Location=Level==TEXT("Shiomori") ? FVector(0,-6000,550) : FVector(0,0,1800);
        if (Level==TEXT("Yunsha")) Location.Z=SurfaceHeight(Location)+900.;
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