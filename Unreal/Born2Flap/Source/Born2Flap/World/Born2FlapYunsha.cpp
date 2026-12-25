#include "World/Born2FlapYunsha.h"
#include "Game/Born2FlapGameMode.h"
#include "Rendering/Born2FlapGraphics.h"
#include "Rendering/Born2FlapWindField.h"
#include "Flight/Born2FlapFlightPawn.h"
#include "Components/AudioComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/BoxComponent.h"
#include "Components/PostProcessComponent.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/DirectionalLight.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Sound/SoundWave.h"
#include "Kismet/GameplayStatics.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/HUD.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UnrealClient.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#endif

namespace {
double Smooth(double A,double B,double V){const double T=FMath::Clamp((V-A)/(B-A),0.,1.);return T*T*(3-2*T);}
const FVector ThermalCentres[]={FVector(-12000,-42000,0),FVector(13000,55000,0),FVector(-16000,204800,0),FVector(30400,269600,0),FVector(-9600,339800,0)};
// Per-core updraft gain. Core #1 is the Narrows (canyon-mouth) assist: a slot
// canyon should be threaded, not catapulted over, so it is tamed from the full
// 8.5 m/s to a gentle ~1 m/s. The oasis and sky-temple cores keep full lift
// (the temple summits are flight-only and depend on it).
const double ThermalGain[]={1.,.12,1.,1.,1.};
// Sky-temple cloud-forest summits (create_yunsha_map.py peaks, post-transform):
// the pillar-top fir/oak canopy is a porous windbreak for the soaring field.
const FVector CloudPeaks[]={FVector(-25600,210200,23000),FVector(27200,246200,32000),FVector(-30400,285800,41000),FVector(22400,327200,50000),FVector(-10400,366800,61000)};
const double CloudCanopyRadius[]={4300,4600,5000,4500,5800};
}
ABorn2FlapYunsha::ABorn2FlapYunsha()
{
    PrimaryActorTick.bCanEverTick=true;
    RootComponent=CreateDefaultSubobject<USceneComponent>(TEXT("YunshaRoot"));
    LiftMotes=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("LiftMotes"));
    LiftMotes->SetupAttachment(RootComponent);LiftMotes->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    LiftMotes->SetCastShadow(false);LiftMotes->SetMobility(EComponentMobility::Movable);
    Harp=CreateDefaultSubobject<UAudioComponent>(TEXT("WindHarp"));
    Bell=CreateDefaultSubobject<UAudioComponent>(TEXT("SummitBell"));
    for(auto* Audio:{Harp.Get(),Bell.Get()}){Audio->SetupAttachment(RootComponent);Audio->bAutoActivate=false;Audio->bAllowSpatialization=false;}
}
double ABorn2FlapYunsha::CanyonCentre(double Y){return 6000*FMath::Sin(Y*.000025);}
double ABorn2FlapYunsha::CanyonWidth(double Y){return 36000-29000*FMath::Exp(-FMath::Square((Y-74000)/13000));}
bool ABorn2FlapYunsha::SpringContains(double X,double Y)
{
    const double A=FMath::Square(X/15600)+FMath::Square((Y+52000)/9600);
    const double B=FMath::Square((X-5200)/13600)+FMath::Square((Y+50400)/8400);
    return A<1 && B>1;
}
double ABorn2FlapYunsha::GroundHeight(double X,double Y)
{
    // Superimposed barchanoid dune sea sculpted by the level's prevailing wind
    // (35 deg -- the SAME heading the GPU wind field, flight physics and foliage
    // sway use), so the sand is shaped by the wind you actually fly through.
    // Several octaves of wind-aligned dunes overlap like real erg "surf":
    // mega-barchans carry large dunes on their stoss slopes, those carry medium,
    // those small, those micro-ridges -- every scale from ~9 m ripples to ~420 m
    // compound barchans is present, so small ornithopters can ride the small
    // ridges' updraft instead of only the giant crests. Each dune has a gentle
    // windward (stoss) ramp and a steep lee slip face (repose angle) with
    // trailing horns on the larger dunes. The old broad Perlin "hills" are gone:
    // the base is a low, wind-planed plain, so dunes read as dunes, not hills.
    const double WHdg=FMath::DegreesToRadians(35.0);
    const double WDX=FMath::Cos(WHdg),WDY=FMath::Sin(WHdg);
    const double Along =X*WDX+Y*WDY;    // downwind distance (the wind's own axis)
    const double Across=-X*WDY+Y*WDX;   // crosswind distance (perpendicular)
    const double WX=X+9000*FMath::PerlinNoise2D(FVector2D(X/38000.+11,Y/38000.-7));
    const double WY=Y+9000*FMath::PerlinNoise2D(FVector2D(X/38000.-19,Y/38000.+13));
    double Height=400
        +200*FMath::PerlinNoise2D(FVector2D(WX/56000.,WY/56000.))
        +60*FMath::PerlinNoise2D(FVector2D(WX/21000.+41,WY/21000.-23));
    // Octave = (lattice spacing, stoss run, crosswidth, crest height, horn bow
    // strength, hash salt). Spacing ~1.3x the stoss run so consecutive dunes'
    // stoss and lee faces overlap into a continuous sea. Geometric ratio ~2.6.
    static const struct { double Cell,L,W,H,Bow,Salt; } O[5]={
        { 54000., 42000., 30000., 2400., 0.85, 0.0}, // mega-barchan ~420m, ~24m
        { 21000., 16000., 11500.,  800., 0.65, 7.3}, // large dune   ~160m, ~8m
        {  8000.,  6200.,  4500.,  300., 0.50, 3.1}, // medium dune   ~62m, ~3m
        {  3100.,  2400.,  1700.,  115., 0.30, 9.7}, // small dune    ~24m, ~1.2m
        {  1250.,   950.,   720.,   42., 0.15, 5.5}, // micro-ridge    ~9m, ~0.4m
    };
    for(const auto& D:O)
    {
        const int32 Ci=(int32)FMath::Floor(Along/D.Cell);
        const int32 Cj=(int32)FMath::Floor(Across/D.Cell);
        for(int32 di=-1;di<=1;++di)
        for(int32 dj=-1;dj<=1;++dj)
        {
            const int32 i=Ci+di,j=Cj+dj;
            // Cheap aperiodic jitter so the dune sea never repeats; the salt
            // decorrelates octaves (the old logistic-map orbit is dropped).
            const double h1=FMath::Frac(FMath::Sin((double)i*127.1+(double)j*311.7+D.Salt)*43758.5453);
            const double h2=FMath::Frac(FMath::Sin((double)i*269.5+(double)j*183.3+D.Salt*2.1)*24634.6345);
            const double ca=(i+.5+.6*(h1-.5))*D.Cell;  // jittered centre, along-wind
            const double cb=(j+.5+.6*(h2-.5))*D.Cell;  // jittered centre, crosswind
            const double da=Along-ca, db=Across-cb;
            const double u=db/D.W;                      // crosswind, ~-1..1 at toe
            const double bow=D.Bow*D.W*(u*u-.30);       // crest bows downwind -> horns trail
            const double g=da-bow;                      // cm from crest (+ = downwind/lee)
            const double up=D.L;                        // stoss (windward) run
            const double lee=FMath::Max(120.,D.H*1.5);  // slip-face run (~34 deg repose)
            const double prof=g<0. ? FMath::Exp(-(g*g)/(up*up)) : 1.0-Smooth(0.,lee,g);
            const double lat=FMath::Exp(-FMath::Pow(FMath::Abs(u),4.0)*2.2);
            Height+=D.H*prof*lat;
        }
    }
    const double Oasis=1-Smooth(1.,2.3,FMath::Sqrt(FMath::Square((X-4000)/23000)+FMath::Square((Y+50000)/19500)));
    Height=FMath::Lerp(Height,140.,Oasis);
    // The crescent is excavated in the same sampler used by generation.
    const double Outer=FMath::Square(X/15600)+FMath::Square((Y+52000)/9600);
    const double Inner=FMath::Square((X-5200)/13600)+FMath::Square((Y+50400)/8400);
    const double Basin=(1-Smooth(.90,1.04,Outer))*Smooth(.93,1.04,Inner);
    Height=FMath::Lerp(Height,-220.,Basin);
    // The Bone Archive occupies a dry fossil field east of the pilgrimage
    // floor. Its excavation is terrain, not a pit mesh covering intact ground.
    X-=100000; // Bone Archive moved one kilometre east; local pit dimensions retained.
    const double Field=FMath::Sqrt(FMath::Square((X-47000)/23000)+FMath::Square((Y+11000)/16500));
    Height=FMath::Lerp(Height,100.,1-Smooth(.83,1.12,Field));
    const double DX=(X-47000)/13500,DY=(Y+11000)/9500;
    const double Angle=FMath::Atan2(DY,DX);
    const double R=FMath::Pow(FMath::Pow(FMath::Abs(DX),4)+FMath::Pow(FMath::Abs(DY),4),.25)
        +.045*FMath::Sin(Angle*3)+.025*FMath::Sin(Angle*7+.5);
    const double Cut=500*(1-Smooth(.92,1.,R))+650*(1-Smooth(.65,.73,R))+650*(1-Smooth(.36,.44,R));
    // A broad access ramp replaces the eastern bench faces, retaining the
    // full depth at its foot. Other faces expose the sediment sequence.
    const double Ramp=1-Smooth(.08,.23,FMath::Abs(Angle));
    const double RampCut=1800*(1-Smooth(.20,1.,R));
    Height-=FMath::Lerp(Cut,RampCut,Ramp);
    // A separate shallow exploratory trench preserves a rib of untouched rock.
    const double Trench=FMath::Max(FMath::Abs((X-30000)/3600),FMath::Abs((Y+15000)/6000));
    Height-=600*(1-Smooth(.82,1.,Trench));
    // Rectangular survey trenches on the southern apron; their floors and
    // sediment walls are shared by rendering, collision and flight queries.
    for(const FVector4 Pit:{FVector4(55000,-22000,1800,1200),FVector4(50000,-25000,1400,1000),FVector4(59000,-18000,1000,800)})
    {
        const double Rect=FMath::Max(FMath::Abs((X-Pit.X)/Pit.Z),FMath::Abs((Y-Pit.Y)/Pit.W));
        Height-=(Pit.Z*.2)*(1-Smooth(.80,1.,Rect));
    }

    return Height;
}
TArray<FLinearColor> ABorn2FlapYunsha::BakeSurfaceWind(int32 Resolution,int32 TimeSamples,float TimeStep,float Speed,float Gust,float HeadingDeg)
{
    // The whole 6 km map, Z band centred on the dune field so the bake captures
    // the surface-level wind. The generator averages several frames here and
    // writes the result to a texture the sand material samples.
    const FVector Origin(-300000.0,-180000.0,-8000.0);
    const FVector Extent(600000.0,600000.0,16000.0);
    // Bake the terrain heightfield so the GPU wind field RECOGNISES the dunes
    // (the GPU analogue of the CPU potential-flow solve): the shader drafts,
    // shears and deflects off the actual GroundHeight and the bake samples AT
    // the sand surface, so the desert surface structure is authored from the
    // wind the dunes actually feel — not a uniform 35-deg free stream.
    Resolution=FMath::Min(Resolution,128);
    TArray<float> HeightField;
    HeightField.SetNum(Resolution*Resolution);
    const double CX=(double)Extent.X/(double)Resolution;
    const double CY=(double)Extent.Y/(double)Resolution;
    for(int32 Y=0;Y<Resolution;++Y)
        for(int32 X=0;X<Resolution;++X)
            HeightField[Y*Resolution+X]=(float)GroundHeight(Origin.X+(X+0.5)*CX,Origin.Y+(Y+0.5)*CY);
    return Born2FlapWindField::BakeSurfaceWind(Origin,Extent,Resolution,TimeSamples,TimeStep,Speed,Gust,FMath::DegreesToRadians(HeadingDeg),&HeightField);
}
FVector ABorn2FlapYunsha::SoaringWind(const FVector& P,double Time,const FBorn2FlapConditions& C,FVector Ambient)
{
    const double Thermal=C.WindThermal>=0?C.WindThermal:1.;
    const double Season=C.Season==TEXT("cool")?.40:C.Season==TEXT("monsoon")?.65:1.;
    const double Sun=C.Time==TEXT("night")?.025:C.Time==TEXT("noon")?1.:.65;
    const double Alt=FMath::Max(0.,P.Z-GroundHeight(P.X,P.Y));
    int32 Ti=0;
    for(const FVector& Centre:ThermalCentres)
    {
        const double Radius=2600+Alt*.075;
        const double R2=FVector2D(P.X-Centre.X,P.Y-Centre.Y).SizeSquared()/(Radius*Radius);
        const double Core=FMath::Exp(-R2);
        const double Ring=.16*FMath::Exp(-FMath::Square((FMath::Sqrt(R2)-1.7)/.65));
        Ambient.Z+=8.5*ThermalGain[Ti++]*(Core-Ring)*Season*Sun*Thermal*(1-Smooth(65000,85000,Alt))*(.92+.08*FMath::Sin(Time*.09));
    }
    // Terrain upwash/downdraft now lives in the shared WindwardLift/LeeDraft
    // machinery (Born2FlapWeather::Wind, fed by GroundHeight). Here we add the
    // cloud-forest canopy: a porous windbreak that mostly damps horizontal wind
    // and sheds a gentle crown upwind over the sky-temple summits.
    double Damp=0.0;
    for(int I=0;I<5;++I)
    {
        const double R=CloudCanopyRadius[I]*0.75;
        const double D2=FMath::Square(P.X-CloudPeaks[I].X)+FMath::Square(P.Y-CloudPeaks[I].Y);
        const double Vert=FMath::Exp(-FMath::Square((P.Z-CloudPeaks[I].Z)/2500.));
        Damp=FMath::Max(Damp,FMath::Exp(-D2/(R*R))*Vert);
    }
    Ambient.X*=1.0-0.5*Damp;
    Ambient.Y*=1.0-0.5*Damp;
    Ambient.Z+=0.8*Damp;
    // Constriction accelerates the existing wind (zero wind remains zero).
    const double Slot=FMath::Exp(-FMath::Square((P.Y-74000)/11000))*FMath::Exp(-FMath::Square((P.X-CanyonCentre(P.Y))/9000));
    Ambient.X*=1+1.8*Slot;Ambient.Y*=1+1.8*Slot;
    return Ambient;
}
void ABorn2FlapYunsha::BeginPlay()
{
    Super::BeginPlay();
    auto* GM=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());if(!GM)return;
    const auto C=GM->GetConditions();
    bTest=FParse::Param(FCommandLine::Get(),TEXT("B2FYunshaTest"));
    TArray<Born2FlapWind::FWindOccluder> Occluders;
    for(TActorIterator<AStaticMeshActor> It(GetWorld());It;++It)
    {
        if(It->ActorHasTag(TEXT("YunshaMural")))
            if(auto* Mat=It->GetStaticMeshComponent()->CreateDynamicMaterialInstance(0))Pigments.Add(Mat);
        if(It->ActorHasTag(TEXT("YunshaMirror")))It->SetActorHiddenInGame(C.Season!=TEXT("monsoon"));
        if(It->ActorHasTag(TEXT("YunshaPalaceHall")))
        {
            // The desert uses fixed daylight exposure. Let the eye adapt within
            // the enclosed hall, blending back to daylight across its doorways.
            FVector Origin,Extent;It->GetActorBounds(false,Origin,Extent);
            const double H=Extent.Z*2,Base=Origin.Z-Extent.Z;
            // Wind occlusion: the hall is enclosed. The ambient field enters
            // only through the main door (the wall facing the canyon-mouth
            // approach) and the high windows — everything else is sheltered.
            {
                Born2FlapWind::FWindOccluder Oc;
                Oc.Min = Origin - Extent;
                Oc.Max = Origin + Extent;
                const double Cx = 0.5*(Oc.Min.X+Oc.Max.X), Cy = 0.5*(Oc.Min.Y+Oc.Max.Y), Cz = 0.5*(Oc.Min.Z+Oc.Max.Z);
                const double Wx = Oc.Max.X - Oc.Min.X, Wy = Oc.Max.Y - Oc.Min.Y;
                const FVector FaceCentre[4] = { FVector(Oc.Min.X,Cy,Cz), FVector(Oc.Max.X,Cy,Cz), FVector(Cx,Oc.Min.Y,Cz), FVector(Cx,Oc.Max.Y,Cz) };
                const FVector Outward[4]   = { FVector(-1,0,0),      FVector(1,0,0),       FVector(0,-1,0),      FVector(0,1,0) };
                const double  FaceWidth[4] = { Wy, Wy, Wx, Wx };
                // The door is the wall face nearest the canyon-mouth approach.
                const FVector Approach(-12000.0, -42000.0, Cz);
                int32 Door = 0; double Best = 1e18;
                for (int32 I = 0; I < 4; ++I) { const double D = FVector::DistSquared2D(FaceCentre[I], Approach); if (D < Best) { Best = D; Door = I; } }
                const FVector DoorNormal = -Outward[Door];
                Born2FlapWind::FWindPortal DoorPortal;
                DoorPortal.Position = FaceCentre[Door] + DoorNormal*200.0;
                DoorPortal.Normal   = DoorNormal;
                DoorPortal.Radius   = FaceWidth[Door]*0.5;
                DoorPortal.Flow     = 1.0;
                Oc.Portals.Add(DoorPortal);
                for (int32 I = 0; I < 4; ++I)
                {
                    if (I == Door) continue;
                    const FVector Nrm = -Outward[I];
                    Born2FlapWind::FWindPortal Win;
                    Win.Position = FaceCentre[I] + Nrm*200.0;
                    Win.Normal   = Nrm;
                    Win.Radius   = FaceWidth[I]*0.22;
                    Win.Flow     = 0.28;
                    Oc.Portals.Add(Win);
                }
                Occluders.Add(Oc);
            }
            auto* Bounds=NewObject<UBoxComponent>(this);AddInstanceComponent(Bounds);
            Bounds->SetupAttachment(RootComponent);Bounds->SetBoxExtent(FVector(H*.33,H*.33,H*.27));
            Bounds->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Bounds->SetCollisionResponseToAllChannels(ECR_Ignore);Bounds->SetGenerateOverlapEvents(false);
            Bounds->RegisterComponent();
            Bounds->SetWorldLocation(FVector(Origin.X,Origin.Y,Base+H*.29));
            auto* Interior=NewObject<UPostProcessComponent>(this);AddInstanceComponent(Interior);
            Interior->SetupAttachment(Bounds);Interior->bUnbound=false;Interior->Priority=110;
            Interior->BlendRadius=600;Interior->BlendWeight=1;
            Interior->Settings.bOverride_AutoExposureBias=true;Interior->Settings.AutoExposureBias=2.5;
            Interior->RegisterComponent();
            if(bTest)
            {
                float Distance=0;
                const bool Inside=Interior->EncompassesPoint(Bounds->GetComponentLocation(),0,&Distance);
                const bool OK=Inside && Interior->GetProperties().bIsEnabled;
                bPassed &= OK;
                UE_LOG(LogTemp,Display,TEXT("YunshaCheck palace-interior-exposure-volume %s centre=%s distance=%.1f"),
                    OK?TEXT("PASS"):TEXT("FAIL"),*Bounds->GetComponentLocation().ToString(),Distance);
            }
        }
    }
    if(Occluders.Num()) Born2FlapWind::RegisterOccluders(MoveTemp(Occluders));
    LiftMotes->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,TEXT("/Engine/BasicShapes/Sphere")));
    LiftMotes->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Yunsha/Materials/M_LiftMote")));
    for(int32 I=0;I<300;++I)LiftMotes->AddInstance(FTransform());
    Harp->SetSound(LoadObject<USoundWave>(nullptr,TEXT("/Game/Yunsha/Audio/WindHarp")));Harp->Play();
    Bell->SetSound(LoadObject<USoundWave>(nullptr,TEXT("/Game/Yunsha/Audio/TempleBell")));
    if(bTest)
    {
#if WITH_EDITOR
        // First-load shaders and imported mesh builds must finish before a
        // capture can be meaningful; otherwise early views show checkerboards.
        FAssetCompilingManager::Get().FinishAllCompilation();
#endif
        ValidateWorld();TestCamera=GetWorld()->SpawnActor<ACameraActor>();
        if(auto* PC=GetWorld()->GetFirstPlayerController())
        {PC->SetViewTarget(TestCamera);if(PC->GetHUD())PC->GetHUD()->bShowHUD=false;}
    }
}
void ABorn2FlapYunsha::ValidateWorld()
{
    auto Check=[&](bool OK,const TCHAR* What){bPassed&=OK;UE_LOG(LogTemp,Display,TEXT("YunshaCheck %s %s"),What,OK?TEXT("PASS"):TEXT("FAIL"));};
    auto* GM=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    Check(GM && GM->GetLevelId()==TEXT("Yunsha"),TEXT("level-routing"));
    Check(Pigments.Num()>50,TEXT("wind-harp-murals"));
    Check(Harp->Sound && Bell->Sound,TEXT("generated-audio"));
    if(GM && GM->GetConditions().Time!=TEXT("night"))
    {
        TActorIterator<ADirectionalLight> It(GetWorld());
        if(It)
        {
            const FVector P(-14000,-52000,300);
            FHitResult Hit;FCollisionQueryParams Q(SCENE_QUERY_STAT(YunshaDaylight),true);
            Check(!GetWorld()->LineTraceSingleByObjectType(Hit,P,P-It->GetActorForwardVector()*400000,
                FCollisionObjectQueryParams(ECC_WorldStatic),Q),TEXT("oasis-open-sunlight"));
        }
    }
    for(const FVector P:{FVector(-6000,-59000,0),FVector(0,-22000,0),FVector(4500,14000,0),FVector(45000,60000,0),FVector(180000,170000,0),FVector(-220000,-130000,0),FVector(80000,360000,0)})
    {
        FHitResult Hit;FCollisionQueryParams Q(SCENE_QUERY_STAT(YunshaFloor),true);
        const bool Found=GetWorld()->LineTraceSingleByObjectType(Hit,P+FVector(0,0,90000),P-FVector(0,0,1000),FCollisionObjectQueryParams(ECC_WorldStatic),Q);
        Check(Found && FMath::Abs(Hit.ImpactPoint.Z-GroundHeight(P.X,P.Y))<120,TEXT("ground-collision"));
    }
    Check(GroundHeight(147000,-11000)<-1600 && GroundHeight(165000,-11000)>0,TEXT("excavation-depth"));
    Check(!SpringContains(147000,-11000),TEXT("excavation-dry-below-sea-level"));
    TArray<AActor*> Fossils;UGameplayStatics::GetAllActorsWithTag(this,TEXT("YunshaFossil"),Fossils);
    Check(Fossils.Num()==28,TEXT("excavation-fossils"));
    TArray<AActor*> EggBeds;UGameplayStatics::GetAllActorsWithTag(this,TEXT("YunshaPterosaurEggReconstruction"),EggBeds);
    Check(EggBeds.Num()==3,TEXT("pterosaur-egg-exposures"));
    TArray<AActor*> Tents;UGameplayStatics::GetAllActorsWithTag(this,TEXT("YunshaFieldTent"),Tents);
    Check(Tents.Num()==3,TEXT("excavation-field-camp"));
    TArray<AActor*> Fences;UGameplayStatics::GetAllActorsWithTag(this,TEXT("YunshaDigFence"),Fences);
    Check(Fences.Num()==4,TEXT("excavation-open-fence-sections"));

    for(const FVector Local:{FVector(48000,-10000,0),FVector(37000,-13000,0),FVector(30000,-14000,0),FVector(65000,-11000,0),FVector(55000,-22000,0),FVector(50000,-25000,0),FVector(59000,-18000,0)})
    {
        const FVector P=Local+FVector(100000,0,0);
        FHitResult Hit;FCollisionQueryParams Q(SCENE_QUERY_STAT(YunshaDigFloor),true);
        const bool Found=GetWorld()->LineTraceSingleByObjectType(Hit,P+FVector(0,0,6000),P-FVector(0,0,3000),FCollisionObjectQueryParams(ECC_WorldStatic),Q);
        Check(Found && FMath::Abs(Hit.ImpactPoint.Z-GroundHeight(P.X,P.Y))<45,TEXT("excavation-floor-collision"));
    }
    // Probe an actual grotto: open mouth, deep rear wall, usable floor.
    {
        FCollisionQueryParams Q(SCENE_QUERY_STAT(YunshaGrotto),true);FHitResult Hit;
        const FVector Mouth(-122000,-54400,6500),Inside(-125000,-54400,6500);
        Check(!GetWorld()->LineTraceSingleByObjectType(Hit,Mouth,Inside,FCollisionObjectQueryParams(ECC_WorldStatic),Q),TEXT("grotto-open-mouth"));
        Check(GetWorld()->LineTraceSingleByObjectType(Hit,Inside,FVector(-128000,-54400,6500),FCollisionObjectQueryParams(ECC_WorldStatic),Q),TEXT("grotto-rear-wall"));
        Check(GetWorld()->LineTraceSingleByObjectType(Hit,Inside,Inside-FVector(0,0,1600),FCollisionObjectQueryParams(ECC_WorldStatic),Q),TEXT("grotto-floor"));
    }
    Check(SpringContains(-12000,-52000) && !SpringContains(0,-52000),TEXT("crescent-water-mask"));
    // Each marker pair spans the visible imported doorway and the full room.
    // Three overlapping 2m-diameter sweeps cover a 4.4m-wide flight corridor.
    int32 HallPassages=0,GatePassages=0,PavilionPassages=0;
    for(TActorIterator<AActor> It(GetWorld());It;++It)if(It->ActorHasTag(TEXT("YunshaPassageStart")))
    {
        AActor* End=nullptr;
        for(TActorIterator<AActor> Other(GetWorld());Other;++Other)
            if(Other->ActorHasTag(TEXT("YunshaPassageEnd")) && Other->Tags.Contains(It->Tags[1])){End=*Other;break;}
        Check(End!=nullptr,TEXT("palace-passage-pair"));if(!End)continue;
        const FVector P=It->GetActorLocation(),R=End->GetActorLocation();
        FCollisionQueryParams Q(SCENE_QUERY_STAT(YunshaPalace),true);FHitResult Hit;
        for(double Offset:{-120.,0.,120.})
        {
            const FVector Side(Offset,0,0);
            const bool Blocked=GetWorld()->SweepSingleByObjectType(Hit,P+Side,R+Side,FQuat::Identity,
                FCollisionObjectQueryParams(ECC_WorldStatic),FCollisionShape::MakeSphere(100),Q);
            if(Blocked)UE_LOG(LogTemp,Warning,TEXT("Palace blockage %s offset %.0f actor %s at %s"),
                *It->Tags[1].ToString(),Offset,*GetNameSafe(Hit.GetActor()),*Hit.ImpactPoint.ToString());
            Check(!Blocked,TEXT("palace-flight-clearance"));
        }
        if(It->ActorHasTag(TEXT("YunshaHallPassage")))
        {
            ++HallPassages;const FVector Centre=(P+R)*.5;
            const bool Floor=GetWorld()->LineTraceSingleByObjectType(Hit,Centre,Centre-FVector(0,0,2000),FCollisionObjectQueryParams(ECC_WorldStatic),Q);
            Check(Floor && Hit.GetActor() && Hit.GetActor()->ActorHasTag(TEXT("YunshaHallFloor")),TEXT("palace-real-floor"));
            Check(GetWorld()->LineTraceSingleByObjectType(Hit,Centre,Centre+FVector(0,0,FVector::Distance(P,R)),FCollisionObjectQueryParams(ECC_WorldStatic),Q),TEXT("palace-real-ceiling"));
        }
        else if(It->ActorHasTag(TEXT("YunshaGatePassage")))++GatePassages;
        else if(It->ActorHasTag(TEXT("YunshaPavilionPassage")))++PavilionPassages;
    }
    Check(HallPassages==1 && GatePassages==1 && PavilionPassages==1,TEXT("open-jade-palace-pavilion-paifang"));
    auto C=Born2FlapWeather::Defaults(TEXT("Yunsha"));C.Time=TEXT("noon");
    const FVector Core=SoaringWind(FVector(-12000,-42000,4000),0,C,FVector(0,2,0));
    const FVector Outside=SoaringWind(FVector(-22000,-42000,4000),0,C,FVector(0,2,0));
    Check(Core.Z>5 && Core.Z>Outside.Z+3,TEXT("thermal-core"));
    C.WindThermal=0;
    Check(FMath::Abs(SoaringWind(FVector(-12000,-42000,4000),0,C,FVector::ZeroVector).Z)<.001,TEXT("thermal-off"));
    Check(SoaringWind(FVector(CanyonCentre(74000),74000,3000),0,C,FVector(0,2,0)).Y>4,TEXT("venturi"));
    int32 Perches=0;
    for(TActorIterator<AActor> It(GetWorld());It;++It)if(It->ActorHasTag(TEXT("YunshaPerch")))
    {
        ++Perches;const auto P=It->GetActorLocation();FHitResult Hit;FCollisionQueryParams Q(SCENE_QUERY_STAT(YunshaPerch),true);
        Check(GetWorld()->LineTraceSingleByObjectType(Hit,P+FVector(0,0,500),P-FVector(0,0,800),FCollisionObjectQueryParams(ECC_WorldStatic),Q),TEXT("summit-perch"));
        Check(P.Z-GroundHeight(P.X,P.Y)>12000,TEXT("flight-only-height"));
    }
    Check(Perches>=5,TEXT("five-sky-temples"));
}
void ABorn2FlapYunsha::Tick(float Dt)
{
    Super::Tick(Dt);Elapsed+=Dt;BellCooldown-=Dt;
    auto* GM=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());if(!GM)return;
    const auto C=GM->GetConditions();const bool Warm=C.Time==TEXT("dawn")||C.Time==TEXT("sunset");
    for(auto Mat:Pigments){Mat->SetScalarParameterValue(TEXT("Reveal"),Warm?1.f:.06f);Mat->SetScalarParameterValue(TEXT("Afterglow"),C.Time==TEXT("sunset")?2.f:C.Time==TEXT("night")?.20f:0.f);}
    const float Activity=C.WindThermal==0 || C.Time==TEXT("night")?0.f:1.f;
    LiftMotes->SetVisibility(Activity>0);
    for(int32 I=0;I<300 && Activity>0;++I)
    {
        const auto Centre=ThermalCentres[I/60];const double PhaseRad=I*2.39996+Elapsed*.08;
        const double Z=FMath::Fmod(I*219.+Elapsed*(C.Season==TEXT("cool")?90.:240.),14000.);
        const double R=500+Z*.075;
        const FVector P(Centre.X+R*FMath::Cos(PhaseRad),Centre.Y+R*FMath::Sin(PhaseRad),GroundHeight(Centre.X,Centre.Y)+Z);
        LiftMotes->UpdateInstanceTransform(I,FTransform(FRotator::ZeroRotator,P,FVector(.10,.10,.24)),false,I==299,true);
    }
    if(auto* Pawn=UGameplayStatics::GetPlayerPawn(this,0))
    {
        const FVector P=Pawn->GetActorLocation();const double CliffDistance=FMath::Abs(P.X+43000);
        const double Near=FMath::Exp(-CliffDistance/6500)*FMath::Exp(-FMath::Square((P.Y+10000)/80000));
        Harp->SetVolumeMultiplier(Near*.42);Harp->SetPitchMultiplier(.7+FMath::Clamp(Pawn->GetVelocity().Size()/3000.,0.,.8));
        if(P.Z>22000 && BellCooldown<=0){Bell->SetVolumeMultiplier(.25);Bell->Play();BellCooldown=75;}
    }
    if(bTest && bCapturePending)
    {
        // Camera jumps need actual rendered frames for streaming and temporal
        // history, especially centimetre-scale fossils viewed at close range.
        if(++CaptureFrames>=12 && Elapsed>=CaptureReadyAt)
        {
            FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("YUNSHA_%s_%s_%d.png"),*C.Time,*C.Season,CaptureStage),false,false);
            ++CaptureStage;bCapturePending=false;
        }
        return; // Never move to another view on the screenshot request frame.
    }
    if(bTest && Elapsed>4+CaptureStage*5)
    {
        if(CaptureStage==0)
        {
            auto Check=[&](bool OK,const TCHAR* What){bPassed&=OK;UE_LOG(LogTemp,Display,TEXT("YunshaCheck %s %s"),What,OK?TEXT("PASS"):TEXT("FAIL"));};
            int32 Mirrors=0;bool VisibilityOK=true;
            for(TActorIterator<AActor> It(GetWorld());It;++It)if(It->ActorHasTag(TEXT("YunshaMirror")))
            {++Mirrors;VisibilityOK &= It->IsHidden()==(C.Season!=TEXT("monsoon"));}
            Check(Mirrors==5 && VisibilityOK,TEXT("seasonal-mirrors"));
            Check(Pigments.Num()==60 && FMath::IsNearlyEqual(Pigments[0]->K2_GetScalarParameterValue(TEXT("Reveal")),Warm?1.f:.06f),TEXT("sun-glass-time-response"));
            if(auto* Bird=Cast<ABorn2FlapFlightPawn>(UGameplayStatics::GetPlayerPawn(this,0)))
            {
                const int32 Previous=Bird->GetBirdModel();Bird->SelectBirdModel(5);
                Check(Bird->IsPterosaur() && Bird->PhysicsBirdModel()==2,TEXT("pterosaur-selection"));
                Bird->SelectBirdModel(Previous);
            }
            else Check(false,TEXT("pterosaur-selection"));
        }
        TArray<AActor*> Views;UGameplayStatics::GetAllActorsWithTag(this,*FString::Printf(TEXT("YunshaView%d"),CaptureStage),Views);
        if(Views.Num())
        {
            TestCamera->SetActorTransform(Views[0]->GetActorTransform());TestCamera->GetCameraComponent()->SetFieldOfView(65);
            auto& PP=TestCamera->GetCameraComponent()->PostProcessSettings;
            PP.bOverride_MotionBlurAmount=true;PP.MotionBlurAmount=0;
            CaptureReadyAt=Elapsed+2.5f;CaptureFrames=0;bCapturePending=true;
        }
        else {UE_LOG(LogTemp,Display,TEXT("YunshaTest %s"),bPassed?TEXT("PASS"):TEXT("FAIL"));FPlatformMisc::RequestExitWithStatus(false,bPassed?0:1);bTest=false;}
    }
}

ABorn2FlapYunshaBatch::ABorn2FlapYunshaBatch()
{
    PrimaryActorTick.bCanEverTick=false;
    Instances=CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Instances"));
    RootComponent=Instances;Instances->SetMobility(EComponentMobility::Static);
}

void ABorn2FlapYunshaBatch::BeginPlay()
{
    Super::BeginPlay();
    // Dense decoration batches degrade with the graphics tier: on LOW the
    // distant flora is culled early (a thinner, cheaper field), EPIC holds
    // every plant to the far edge. Sparse collision landmarks (palms, rocks,
    // masonry) keep full draw distance — they are silhouettes, not density.
    if (!Instances || Instances->GetCollisionProfileName() == TEXT("BlockAll"))
        return;
    const int32 Q = Born2FlapGraphics::LoadQuality();
    int32 Cull = 6000;                                                   // LOW
    if (Q >= (int32)Born2FlapGraphics::EQuality::Epic)      Cull = 60000;
    else if (Q >= (int32)Born2FlapGraphics::EQuality::High) Cull = 40000;
    else if (Q >= (int32)Born2FlapGraphics::EQuality::Medium) Cull = 18000;
    Instances->SetCullDistances(Cull, Cull + Cull / 2);
}