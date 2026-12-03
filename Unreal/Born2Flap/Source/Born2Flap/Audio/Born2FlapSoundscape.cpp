#include "Audio/Born2FlapSoundscape.h"
#include "Audio/Born2FlapAudioSynth.h"
#include "Game/Born2FlapGameMode.h"
#include "UI/Born2FlapRadio.h"
#include "UI/Born2FlapUiOps.h"
#include "Water/Born2FlapSurf.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundWave.h"
#include "Kismet/GameplayStatics.h"
#include "Camera/PlayerCameraManager.h"

namespace
{
    born2flap::ui::FValue Num(double V)
    {
        born2flap::ui::FValue F;
        F.kind = born2flap::ui::FValue::Kind::Number;
        F.num = V;
        return F;
    }
}

ABorn2FlapSoundscape::ABorn2FlapSoundscape()
{
    PrimaryActorTick.bCanEverTick=true;
    RootComponent=CreateDefaultSubobject<USceneComponent>(TEXT("SoundscapeRoot"));
    Bed=CreateDefaultSubobject<UAudioComponent>(TEXT("WorldBed"));
    Rain=CreateDefaultSubobject<UAudioComponent>(TEXT("Rainfall"));
    Surf=CreateDefaultSubobject<UAudioComponent>(TEXT("SurfWash"));
    Wildlife=CreateDefaultSubobject<UAudioComponent>(TEXT("Wildlife"));
    AmbientSynth=CreateDefaultSubobject<UBorn2FlapAudioSynth>(TEXT("AmbientSynth"));
    for(auto* C:{Bed.Get(),Rain.Get(),Surf.Get(),Wildlife.Get()})
    {
        C->SetupAttachment(RootComponent);C->bAutoActivate=false;
        C->bAllowSpatialization=false;C->SetVolumeMultiplier(0);
    }
    AmbientSynth->SetupAttachment(RootComponent);
    AmbientSynth->SetAutoActivate(false);
    Wildlife->bAllowSpatialization=true;
    Wildlife->bOverrideAttenuation=true;
    Wildlife->AttenuationOverrides.bAttenuate=true;
    Wildlife->AttenuationOverrides.bSpatialize=true;
    Wildlife->AttenuationOverrides.AttenuationShapeExtents=FVector(2500);
    Wildlife->AttenuationOverrides.FalloffDistance=16000;
}
void ABorn2FlapSoundscape::BeginPlay()
{
    Super::BeginPlay();
    auto* GM=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    if(!GM) return;
    Level=GM->GetLevelId();
    auto Wave=[](const TCHAR* Name){return LoadObject<USoundWave>(nullptr,*(FString(TEXT("/Game/Weather/Audio/"))+Name));};
    Bed->SetSound(Wave(Level==TEXT("Shiomori") ? TEXT("CoastalWind") : (Level==TEXT("Training") ? TEXT("MeadowWind") : TEXT("ForestWind"))));
    Rain->SetSound(Wave(TEXT("Rain")));
    Surf->SetSound(Wave(TEXT("Surf")));
    DayCall=Wave(Level==TEXT("Shiomori") ? TEXT("Seagull") : (Level==TEXT("Training") ? TEXT("Songbird") : TEXT("Raven")));
    NightCall=Wave(TEXT("Crickets"));
    if(Level==TEXT("Yunsha"))Bed->SetSound(LoadObject<USoundWave>(nullptr,TEXT("/Game/Yunsha/Audio/DesertWind")));
    Bed->Play();Rain->Play();
    if(Level==TEXT("Shiomori")) Surf->Play();
    if(AmbientSynth) AmbientSynth->Start();
    bStarted=true;
    UE_LOG(LogTemp, Display, TEXT("Soundscape level=%s bed=%d rain=%d surf=%d day=%d night=%d"),
        *Level, Bed->Sound!=nullptr, Rain->Sound!=nullptr, Surf->Sound!=nullptr,
        DayCall!=nullptr, NightCall!=nullptr);
}
void ABorn2FlapSoundscape::Tick(float Dt)
{
    Super::Tick(Dt);
    auto* GM=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    auto* Camera=UGameplayStatics::GetPlayerCameraManager(this,0);
    if(!GM || !Camera || !bStarted) return;
    const auto C=GM->GetConditions();const auto& W=Born2FlapWeather::Profile(C.Weather);
    const bool Night=Born2FlapWeather::DayTime(C.Time).Night;
    const FVector P=Camera->GetCameraLocation();
    FHitResult Hit;FCollisionQueryParams Query(SCENE_QUERY_STAT(AmbientShelter),false,this);
    Query.AddIgnoredActor(UGameplayStatics::GetPlayerPawn(this,0));
    const bool Covered=GetWorld()->LineTraceSingleByChannel(Hit,P,P+FVector(0,0,20000),ECC_Visibility,Query);
    Shelter=FMath::FInterpTo(Shelter,Covered ? 1.f : 0.f,Dt,3.f);
    // Spectator exposure: height above the surface (terrain, or the water plane
    // over open sea) makes the wind audibly louder and brighter — a listener high
    // on a ridge or far out over the water hears the open air; one low in a
    // valley hears it buffered. This is the positional term on top of the wind
    // field already being sampled at the camera.
    const double Surface=GM->IsWater(P.X,P.Y) ? GM->WaterHeight() : GM->GroundHeight(P.X,P.Y);
    const double Agl=(P.Z-Surface)/100.0;   // metres above the surface
    Exposure=FMath::FInterpTo(Exposure,FMath::Clamp(float(Agl)/90.f,0.f,1.f),Dt,2.f);
    const double Time=GetWorld()->GetTimeSeconds();
    const FVector WindVec=GM->WindAt(P,Time);
    const float Wind=WindVec.Size2D();                     // horizontal base wind
    const float Uplift=FMath::Max(0.f,WindVec.Z);          // thermals + windward lift
    // Sudden veers and gust onsets: the magnitude of dWind/dt. Smoothed so a
    // sharp direction change swells the wind voices and the world bed together.
    const FVector WindDelta=Dt>0.f ? (WindVec-PrevWind)/Dt : FVector::ZeroVector;
    PrevWind=WindVec;
    WindSlew=FMath::FInterpTo(WindSlew,FMath::Clamp(WindDelta.Size()/6.f,0.f,1.f),Dt,5.f);
    // Duck the world bed under the field radio: the album is the only portal
    // (radio-album principle) — wind, rain and surf give way while music plays.
    const auto* Radio=GM->GetRadioStation();
    const float DuckTarget=(Radio && Radio->IsPlaying() && !Radio->IsMuted()) ? .32f : 1.f;
    Duck=FMath::FInterpTo(Duck,DuckTarget,Dt,2.2f);
    const float Uplift01=FMath::Clamp(Uplift/8.f,0.f,1.f);
    // The sampled wind bed now breathes with the field: gust/veer onset raises
    // its pitch, uplift deepens its body, both swell its level — so the wind is
    // heard directly, not only through the wing's aero hiss.
    Bed->SetVolumeMultiplier(Duck*(.5f+Wind*.06f+.22f*WindSlew+.14f*Uplift01)*(.8f+.8f*Exposure)*(1-Shelter*.7f)*(W.Snow ? .7f : 1.f));
    Bed->SetPitchMultiplier(1.f+.05f*WindSlew+.03f*Uplift01);
    Rain->SetVolumeMultiplier(Duck*(W.Rain ? .34f*(1-Shelter*.82f) : 0.f));
    Rain->SetLowPassFilterEnabled(Covered);Rain->SetLowPassFilterFrequency(1800);
    if(Level==TEXT("Shiomori"))
    {
        const double DY=P.Y-Born2FlapSurf::Shore(P.X);
        const double Distance=FMath::Sqrt(DY*DY+P.Z*P.Z);
        const float Near=FMath::Exp(-Distance/16000.);
        const float Wash=Born2FlapSurf::Wash(P.X,Time);
        Surf->SetVolumeMultiplier(Duck*Near*(.22f+.38f*Wash)*(1-Shelter*.7f));
    }
    DriveAmbient(WindVec,Wind,Uplift,Duck,Shelter);
    if(Level==TEXT("Yunsha"))return; // No valley ravens or crickets in the desert.
    NextCall-=Dt;
    if(NextCall<=0 && !Wildlife->IsPlaying())
    {
        NextCall=Random.FRandRange(13,32)*(W.Rain ? 1.6f : 1.f);
        // Snow stays quiet; nocturnal insects replace daytime birds.
        if(!W.Snow && (Night || !W.Rain || Random.FRand()<.35f))
        {
            Wildlife->SetSound(Night ? NightCall.Get() : DayCall.Get());
            Wildlife->SetWorldLocation(P+FVector(Random.FRandRange(-6500,6500),Random.FRandRange(-4000,5000),Night ? -100 : 1600));
            Wildlife->SetVolumeMultiplier((Night ? .18f : .32f)*(1-Shelter*.8f));
            Wildlife->SetPitchMultiplier(Random.FRandRange(.90f,1.12f));Wildlife->Play();
        }
    }
}
void ABorn2FlapSoundscape::DriveAmbient(const FVector& Wind, float WindSpeed, float Uplift, float InDuck, float InShelter)
{
    if(!AmbientSynth || !bStarted) return;
    // Ambient air reaches a sheltered listener less; the synth voices (unlike
    // the wildlife call) are global 2D so they share the bed's shelter model.
    const float Open=(1.f-InShelter*.6f)*InDuck;
    // Altitude exposure swells the open-air voices: the same wind sounds louder
    // and brighter the higher the spectator sits, because more free air is
    // moving around the listener.
    const float Exposed=.8f+.8f*Exposure;

    // amb_wind — the continuous body of the wind: a steady hiss whose level and
    // brightness track the horizontal wind speed, breathing with the field's
    // turbulence. This is the wind heard DIRECTLY, decoupled from the bird's
    // own aero hiss (which stays pure airspeed).
    {
        born2flap::ui::FProps P;
        const float W=FMath::Clamp(WindSpeed/8.f,0.f,1.f);
        P["gain"]=Num((.22f+.85f*W)*Open*Exposed);
        P["brightness"]=Num(.12f+.45f*W+.25f*Exposure);
        P["gust_depth"]=Num(.25f+.45f*WindSlew);
        AmbientSynth->SetVoiceParams("amb_wind",P);
    }
    // amb_gust — sudden veers and gust onsets: a bright, swelling hiss that
    // tracks |dWind/dt| so a change of direction is heard, not just felt.
    {
        born2flap::ui::FProps P;
        P["gain"]=Num(WindSlew*Open*Exposed);
        P["brightness"]=Num(.55f+.35f*WindSlew+.20f*Exposure);
        P["gust_depth"]=Num(.5f+.5f*WindSlew);
        AmbientSynth->SetVoiceParams("amb_gust",P);
    }
    // amb_uplift — thermals and windward lift: a rising-column hiss keyed to
    // the field's updraft so a thermal is audible as a distinct rush.
    {
        born2flap::ui::FProps P;
        const float U=FMath::Clamp(Uplift/8.f,0.f,1.f);
        P["gain"]=Num(U*Open*Exposed);
        P["brightness"]=Num(.30f+.45f*U+.20f*Exposure);
        P["gust_depth"]=Num(.35f+.45f*U);
        AmbientSynth->SetVoiceParams("amb_uplift",P);
    }

    if(Level!=TEXT("Shiomori"))
    {
        // No sea away from the coast: keep the ocean voices silent.
        for(const char* Name:{"sea_murmur","sea_rustle","sea_rush"})
        {
            born2flap::ui::FProps P;P["gain"]=Num(0.0);
            AmbientSynth->SetVoiceParams(Name,P);
        }
        return;
    }

    auto* Camera=UGameplayStatics::GetPlayerCameraManager(this,0);
    if(!Camera) return;
    const FVector CamPos=Camera->GetCameraLocation();
    const double DY=CamPos.Y-Born2FlapSurf::Shore(CamPos.X);
    const double Distance=FMath::Sqrt(DY*DY+CamPos.Z*CamPos.Z);
    const float Near=FMath::Exp(-Distance/16000.);
    const float Wash=Born2FlapSurf::Wash(CamPos.X,GetWorld()->GetTimeSeconds());

    // sea_murmur — the deep, distant body of the sea: a low rumble that never
    // stops, swelling faintly as a set rolls in.
    {
        born2flap::ui::FProps P;
        P["gain"]=Num(.5f*Near*Open);
        P["brightness"]=Num(.05f+.06f*Wash);
        P["gust_depth"]=Num(.2f+.3f*Wash);
        AmbientSynth->SetVoiceParams("sea_murmur",P);
    }
    // sea_rustle — the shoreline foam hiss: band-limited shingle, gated by the
    // wash so it fizzes only where the white water is.
    {
        born2flap::ui::FProps P;
        P["gain"]=Num(Near*(.22f+.34f*Wash)*Open);
        P["turbulence"]=Num(.3f+.6f*Wash);
        AmbientSynth->SetVoiceParams("sea_rustle",P);
    }
    // sea_rush — the swell surge: a mid roar riding each passing wave front,
    // the breath between the crashes (which Surf already carries).
    {
        born2flap::ui::FProps P;
        P["gain"]=Num(Near*(.28f+.55f*Wash)*Open);
        P["brightness"]=Num(.40f+.20f*Wash);
        P["gust_depth"]=Num(.3f+.5f*Wash);
        AmbientSynth->SetVoiceParams("sea_rush",P);
    }
}
bool ABorn2FlapSoundscape::ValidateAudio() const
{
    return bStarted && Bed->Sound && Rain->Sound && Surf->Sound && DayCall && NightCall && Bed->IsPlaying();
}