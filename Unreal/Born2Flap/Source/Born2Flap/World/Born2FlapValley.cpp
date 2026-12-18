#include "World/Born2FlapValley.h"
#include "ProceduralMeshComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Components/AudioComponent.h"
#include "Components/PostProcessComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Sound/SoundWave.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "UnrealClient.h"
#include "Game/Born2FlapGameMode.h"
#include "Flight/Born2FlapFlightPawn.h"

namespace
{
double Noise(double X,double Y) { return FMath::PerlinNoise2D(FVector2D(X,Y)); }
double Hill(double X,double Y,double Cx,double Cy,double Rx,double Ry)
{ return FMath::Exp(-FMath::Square((X-Cx)/Rx)-FMath::Square((Y-Cy)/Ry)); }
constexpr double InnerExtent=192000., InnerStep=600., OuterStep=9600.;
constexpr int32 CurrentWorldVersion=8;
}

ABorn2FlapValley::ABorn2FlapValley()
{
    RootComponent=CreateDefaultSubobject<USceneComponent>(TEXT("RAVENSTONEFIELD"));
    RootComponent->SetMobility(EComponentMobility::Static);
    PrimaryActorTick.bCanEverTick=true;
}
double ABorn2FlapValley::RiverCentre(double X)
{ return 55+60*FMath::Sin(X*.0025)+15*FMath::Sin(X*.006); }
double ABorn2FlapValley::RiverWidth(double X)
{ return 7.5+3.5*FMath::Square(FMath::Sin(X*.003))+15*Hill(X,0,325,0,130,1); }
double ABorn2FlapValley::Height(double X,double Y)
{
    // Metres internally. Low Central European hills, with a broad flight meadow.
    double Z=3.0+2.2*Noise(X*.006,Y*.006)+.38*Noise(X*.04,Y*.04);
    const double Shoulder=FMath::Clamp((FMath::Abs(Y)-190)/650.,0.,1.);
    Z+=Shoulder*(24+28*Noise(X*.0018,Y*.0018)+10*Noise(X*.006,Y*.006));
    Z+=45*Hill(X,Y,-710,-590,340,245)+39*Hill(X,Y,-590,610,350,310);
    Z+=18*Hill(X,Y,290,205,75,65)+28*Hill(X,Y,1550,770,480,260);
    Z*=1-FMath::Exp(-FMath::Pow((X-80)/300.,4.)-FMath::Pow((Y+32)/47.,4.));
    // Preserve the original launch plane and reset point for flight physics.
    Z*=1-FMath::Exp(-FMath::Pow(X/95.,4.)-FMath::Pow(Y/23.,4.));
    const double Dist=(Y-RiverCentre(X))/RiverWidth(X);
    Z=FMath::Lerp(Z,-4.4+.3*Noise(X*.03,Y*.03),FMath::Exp(-FMath::Pow(FMath::Abs(Dist),4.)));
    const double LakeR=FMath::Sqrt(FMath::Square((X-965)/670.)+FMath::Square((Y-245)/405.));
    const double Edge=LakeR+.022*Noise(X*.022,Y*.022)+.013*FMath::Sin(X*.023);
    Z=FMath::Lerp(Z,-9.5+2.5*LakeR*LakeR,1-FMath::SmoothStep(.87,1.045,Edge));
    // Unequal, eroded delta islands are actual dry collision terrain.
    Z+=12.5*FMath::Pow(Hill(X,Y,520,190,68,43),.8);
    Z+=10.7*FMath::Pow(Hill(X,Y,670,95,38,24),.8);
    return Z*100;
}
double ABorn2FlapValley::GroundHeight(double X,double Y)
{
    const double Step=FMath::Max(FMath::Abs(X),FMath::Abs(Y))<=InnerExtent?InnerStep:OuterStep;
    const double X0=FMath::FloorToDouble(X/Step)*Step,Y0=FMath::FloorToDouble(Y/Step)*Step;
    const double U=(X-X0)/Step,V=(Y-Y0)/Step;
    auto H=[](double A,double B){return Height(A/100,B/100);};
    if(U+V<=1) return H(X0,Y0)*(1-U-V)+H(X0+Step,Y0)*U+H(X0,Y0+Step)*V;
    return H(X0+Step,Y0+Step)*(U+V-1)+H(X0+Step,Y0)*(1-V)+H(X0,Y0+Step)*(1-U);
}
bool ABorn2FlapValley::IsWater(double X,double Y) { return GroundHeight(X,Y)<WaterHeight; }
FString ABorn2FlapValley::PlaceName(double X,double Y)
{
    if(FVector2D(X-29000,Y-20500).Size()<6500) return TEXT("THE RAVEN WATCH");
    if(FVector2D(X-52000,Y-19000).Size()<8500) return TEXT("CROW'S ACRE");
    if(FVector2D(X-67000,Y-9500).Size()<6000) return TEXT("LAST SCRAP");
    if(X>33000 && IsWater(X,Y)) return TEXT("RAVEN LAKE");
    if(FMath::Abs(X-18500)<4500) return TEXT("THE UNDERPASS");
    if(FVector2D(X+15000,Y+15000).Size()<5200) return TEXT("RAVENSTONE ORNITHOPTER WORKS");
    if(X< -10000 && Y< -7000) return TEXT("THE OLD BARNS");
    if(FMath::Abs(Y)<6000 && X>-14000 && X<30000) return TEXT("LONG MEADOW / FLIGHT FIELD");
    return TEXT("RAVENSTONEFIELD");
}
double ABorn2FlapValley::TopHeight(double X,double Y)
{
    const double G=GroundHeight(X,Y);
    double H=G;
    // Forest canopy: the fir/oak stands read as a ~20 m high obstacle so wind
    // piles against the treeline. Mirrors PlantForest's density field (same
    // noise threshold and dry-land gating — G>=70 already excludes water since
    // WaterHeight is -120) plus the explicit flyable band between the meadow
    // and the panel housing; the windward edge is where lift lives. The flight
    // meadow stays cleared so the launch field stays calm.
    const bool Cleared = X>-20000 && X<38500 && Y>-14000 && Y<RiverCentre(X/100.)*100.+1000.;
    const bool Banded = X>-47000 && X<-20500 && Y>-46000 && Y<18000;
    // Smooth canopy: the stand ramps 0..1 across the noise threshold so the
    // treeline has a real, graded edge (and the wind field can read a forest
    // edge gradient for leading-edge lift instead of a binary step). The
    // flyable band stays fully wooded.
    if(!Cleared && G>=70)
    {
        const double ForestField=Noise(X*.000047,Y*.000047);
        const double Density=Banded ? 1.0 : FMath::SmoothStep(-0.18, 0.02, ForestField);
        if(Density>0.0) H+=2000.0*Density;
    }
    // Key structures read as tall obstacles for windward upwash. Positions and
    // rough tops mirror Born2FlapRavenLandmarks (barns, panel housing, the
    // ornithopter works, Raven Watch) — keep them in step together.
    const auto Bump=[&](double Cx,double Cy,double Rx,double Ry,double Top)
    { H=FMath::Max(H,G+Top*FMath::Exp(-FMath::Square((X-Cx)/Rx)-FMath::Square((Y-Cy)/Ry))); };
    for(const FVector2D& S:{FVector2D(-27000,-19000),FVector2D(-8500,-21000),
        FVector2D(27000,-15500),FVector2D(32000,-13500),FVector2D(34000,-20000)})
        Bump(S.X,S.Y,1400.,900.,800.);
    for(int Block=0;Block<4;++Block)
        Bump(-46000.+Block*5500.,-37000.-(Block%2)*5200.,2200.,700.,1500.+(Block%2)*300.);
    Bump(-16000.,-15500.,3500.,2500.,1000.);   // Ravenstone Ornithopter Works
    Bump(29000.,20500.,3200.,3200.,1650.);     // Raven Watch gatehouse
    return H;
}
void ABorn2FlapValley::BuildWorld()
{
    TArray<UActorComponent*> Previous; GetComponents(Previous);
    for(auto* C:Previous) if(C->ComponentHasTag(TEXT("RavenGenerated"))) C->DestroyComponent();
    Groups.Empty();
    BuildGround(InnerExtent,InnerStep,false); BuildGround(480000,OuterStep,true);
    BuildRiver(); BuildLandmarks(); BuildRiverWalk(); BuildFieldDetails(); PlantForest(); BuildAtmosphere();
    for(auto& Pair:Groups) Pair.Value->BuildTreeIfOutdated(false,true);
    WorldVersion=CurrentWorldVersion;
    UE_LOG(LogTemp,Display,TEXT("RAVENSTONEFIELD ready: river, lake, 2 islands, bridge, barns, village, watchtower, meadow, relics"));
}
void ABorn2FlapValley::BeginPlay()
{
    Super::BeginPlay();
    if(WorldVersion!=CurrentWorldVersion) BuildWorld();
    // The radio is owned by the GameMode (unified across levels).
    // Validate after the GameMode has initialized the shared radio station.
}
void ABorn2FlapValley::BuildGround(double Extent,double Step,bool Outer)
{
    auto* Ground=NewObject<UProceduralMeshComponent>(this,NAME_None,RF_Transactional);
    Ground->ComponentTags.Add(TEXT("RavenGenerated")); Ground->ComponentTags.Add(TEXT("RavenTerrain"));
    Ground->SetupAttachment(RootComponent); Ground->SetMobility(EComponentMobility::Static);
    Ground->bUseComplexAsSimpleCollision=true; Ground->SetCollisionProfileName(TEXT("BlockAll"));
    AddInstanceComponent(Ground); Ground->RegisterComponent();
    const int32 N=FMath::RoundToInt(Extent*2/Step);
    TArray<FVector> V,Normals; TArray<FVector2D> UV; TArray<FLinearColor> Colors;
    TArray<FProcMeshTangent> Tangents; TArray<int32> T;
    V.Reserve((N+1)*(N+1)); Normals.Reserve((N+1)*(N+1)); T.Reserve(N*N*6);
    for(int32 Y=0;Y<=N;++Y) for(int32 X=0;X<=N;++X)
    {
        const double Px=(-Extent+X*Step)/100,Py=(-Extent+Y*Step)/100,Z=Height(Px,Py);
        const FVector Normal=FVector(Height(Px-1,Py)-Height(Px+1,Py),Height(Px,Py-1)-Height(Px,Py+1),200).GetSafeNormal();
        V.Add(FVector(Px*100,Py*100,Z)); Normals.Add(Normal); UV.Add(FVector2D(Px/6.,Py/6.));
        const double Bank=1-FMath::SmoothStep(-2.,2.8,Z/100);
        Colors.Add(FLinearColor(Bank,FMath::Clamp((1-Normal.Z)*3.6,0.,1.),.78+.18*Noise(Px*.03,Py*.03),1));
        Tangents.Add(FProcMeshTangent(FVector(1,0,-Normal.X/FMath::Max(Normal.Z,.01)),false));
    }
    for(int32 Y=0;Y<N;++Y) for(int32 X=0;X<N;++X)
    {
        const double Px=-Extent+(X+.5)*Step,Py=-Extent+(Y+.5)*Step;
        if(Outer && FMath::Abs(Px)<InnerExtent && FMath::Abs(Py)<InnerExtent) continue;
        const int32 A=Y*(N+1)+X,B=A+1,C=A+N+1,D=C+1; T.Append({A,C,B,B,C,D});
    }
    Ground->CreateMeshSection_LinearColor(0,V,T,Normals,UV,Colors,Tangents,true);
    Ground->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Ravenstonefield/Materials/M_Meadow")));
}
void ABorn2FlapValley::BuildRiver()
{
    auto* Water=NewObject<UProceduralMeshComponent>(this,NAME_None,RF_Transactional);
    Water->ComponentTags.Add(TEXT("RavenGenerated")); Water->ComponentTags.Add(TEXT("RavenWater"));
    Water->SetupAttachment(RootComponent); Water->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Water->SetCastShadow(false); AddInstanceComponent(Water); Water->RegisterComponent();
    TArray<FVector> V,N; TArray<FVector2D> UV; TArray<FLinearColor> Colors; TArray<int32> T;
    // A common surface prevents overlap where the delta joins the lake.
    constexpr int32 Count=640; constexpr double Step=600,Extent=192000;
    for(int32 Y=0;Y<Count;++Y) for(int32 X=0;X<Count;++X)
    {
        const double Px=-Extent+X*Step,Py=-Extent+Y*Step;
        const FVector2D P[]={FVector2D(Px,Py),FVector2D(Px+Step,Py),FVector2D(Px,Py+Step),FVector2D(Px+Step,Py+Step)};
        double H[4]; bool Wet=false;
        for(int32 I=0;I<4;++I){H[I]=Height(P[I].X/100,P[I].Y/100);Wet|=H[I]<WaterHeight+100;}
        if(!Wet) continue;
        const int32 A=V.Num();
        for(int32 I=0;I<4;++I)
        {
            V.Add(FVector(P[I].X,P[I].Y,WaterHeight));N.Add(FVector::UpVector);UV.Add(P[I]/800);
            Colors.Add(FLinearColor(FMath::Clamp(1-(WaterHeight-H[I])/650.,0.,1.),0,0,1));
        }
        T.Append({A,A+2,A+1,A+1,A+2,A+3});
    }
    Water->CreateMeshSection_LinearColor(0,V,T,N,UV,Colors,{},false);
    Water->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Ravenstonefield/Materials/M_LakeWater")));
}
UHierarchicalInstancedStaticMeshComponent* ABorn2FlapValley::Group(const FString& Mesh,const FString& Material,bool Collision,int32 Cull)
{
    const FString Key=Mesh+Material+(Collision?TEXT("solid"):TEXT("detail"));
    if(auto** Found=Groups.Find(Key)) return *Found;
    auto* C=NewObject<UHierarchicalInstancedStaticMeshComponent>(this,NAME_None,RF_Transactional);
    C->ComponentTags.Add(TEXT("RavenGenerated")); C->bAutoRebuildTreeOnInstanceChanges=false;
    C->SetupAttachment(RootComponent); C->SetMobility(EComponentMobility::Static);
    C->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,*Mesh));
    if(!Material.IsEmpty()) C->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,*Material));
    C->SetCollisionProfileName(Collision?TEXT("BlockAll"):TEXT("NoCollision"));
    if(Cull) C->SetCullDistances(Cull*.82,Cull);
    AddInstanceComponent(C); C->RegisterComponent(); Groups.Add(Key,C); return C;
}
void ABorn2FlapValley::PlantForest()
{
    TArray<UHierarchicalInstancedStaticMeshComponent*> Trees,Rocks,Grass;
    for(int32 I=0;I<3;++I)
    {
        Trees.Add(Group(FString::Printf(TEXT("/Game/Nature/SM_Fir%d"),I),TEXT(""),false,200000));
        Grass.Add(Group(FString::Printf(TEXT("/Game/Nature/SM_Grass%d"),I),TEXT("/Game/Ravenstonefield/Materials/M_DryGrass"),false,16000));
        Grass.Last()->bDisallowNanite=true;
    }
    auto* Autumn=Group(TEXT("/Game/Ravenstonefield/Meshes/SM_AutumnTree"),TEXT(""),false,200000);
    auto* Dead=Group(TEXT("/Game/Ravenstonefield/Meshes/SM_Deadwood"),TEXT(""),false,110000);
    for(int32 I=0;I<4;++I) Rocks.Add(Group(FString::Printf(TEXT("/Game/Nature/SM_Rock%d"),I),TEXT(""),false,110000));
    // Undergrowth species: fern, broadleaf tuft and conifer sapling fill the
    // forest floor between the big trees; all ride the shared wind-WPO sway.
    auto* Fern=Group(TEXT("/Game/Nature/SM_Fern0"),TEXT(""),false,14000);
    auto* Tuft=Group(TEXT("/Game/Nature/SM_Grass1"),TEXT("/Game/Nature/M_grass_medium_01_Foliage"),false,16000);
    auto* Sapling=Group(TEXT("/Game/Nature/SM_Fir0"),TEXT(""),false,200000);
    // Fallen leaves: two broadleaf species, laid flat as forest-floor and
    // park-ground litter. Both foliage materials carry the wind WPO, so the
    // litter shivers in gusts instead of lying frozen.
    TArray<UHierarchicalInstancedStaticMeshComponent*> Litter;
    Litter.Add(Group(TEXT("/Game/Nature/SM_Leaf0"),TEXT("/Game/Nature/M_calathea_orbifolia_01_Foliage"),false,9000));
    Litter.Add(Group(TEXT("/Game/Nature/SM_Leaf1"),TEXT("/Game/Nature/M_anthurium_botany_01_Foliage"),false,9000));
    auto* Periwinkle=Group(TEXT("/Game/Nature/periwinkle_plant/periwinkle_plant/StaticMeshes/periwinkle_plant_01_LOD0"),TEXT("/Game/Nature/M_CampusPeriwinkle"),false,12000);
    auto Place=[](UHierarchicalInstancedStaticMeshComponent* G,FVector P,FRotator R,double HeightCm)
    {
        if(!G->GetStaticMesh()) return;
        const FBoxSphereBounds B=G->GetStaticMesh()->GetBounds();const double S=HeightCm/FMath::Max(B.BoxExtent.Z*2,1.);
        const FVector Offset(-B.Origin.X,-B.Origin.Y,-B.Origin.Z+B.BoxExtent.Z);
        G->AddInstance(FTransform(R,P+R.RotateVector(Offset*S),FVector(S)));
    };
    auto Protected=[](double X,double Y)
    {
        if(FVector2D(X+14300,Y+14400).Size()<4800) return true;
        if(X>-20000 && X<38500 && Y>-14000 && Y<RiverCentre(X/100)*100+1000) return true;
        if(Y>-30000&&Y<16000&&FMath::Abs(X-FootpathX(Y))<1200)return true;
        if(FMath::Abs(X-18500)<3300 && Y>-33000 && Y<51000) return true;
        if(FVector2D(X-22000.,Y-(RiverCentre(220.)*100.+RiverWidth(220.)*100.+800.)).Size()<3200.) return true;
        if(FVector2D(X-25300.,Y-18700.).Size()<1800.) return true;  // Raven Monument plinth
        if(X>-62000 && X<47000 && FMath::Abs(Y-RiverWalkY(X))<260) return true;
        for(const FVector2D& Site:{FVector2D(-16000,-15500),FVector2D(-27000,-19000),FVector2D(-8500,-21000),
                                  FVector2D(27000,-15500),FVector2D(32000,-13500),FVector2D(29000,20500)})
            if(FVector2D(X-Site.X,Y-Site.Y).Size()<3200) return true;
        if(X>-49200 && X<-26000 && Y>-44300 && Y<-34800) return true;
        return false;
    };
    FRandomStream R(260926); int32 Count=0;
    for(int32 I=0;I<9000;++I)
    {
        const double X=I<1400?R.FRandRange(-18000,48000):R.FRandRange(-155000,165000);
        const double Y=I<1400?R.FRandRange(-33000,44000):R.FRandRange(-110000,110000);
        if(Protected(X,Y)||IsWater(X,Y)||GroundHeight(X,Y)<70) continue;
        if(FMath::Abs(Y/100-RiverCentre(X/100))<RiverWidth(X/100)+5) continue;
        if(Noise(X*.000047,Y*.000047)<-.18) continue;
        const double Z=GroundHeight(X,Y),H=R.FRandRange(900,2200);
        Place(I%5==0?Trees[I%3]:Autumn,FVector(X,Y,Z-12),FRotator(0,R.FRandRange(0,360),0),H);++Count;
        if(FVector2D(X,Y).Size()<115000)
        {
            auto* Trunk=NewObject<UCapsuleComponent>(this,NAME_None,RF_Transactional);
            Trunk->ComponentTags.Add(TEXT("RavenGenerated"));Trunk->SetupAttachment(RootComponent);
            Trunk->SetCapsuleSize(FMath::Max(14.,H*.012),H*.3);Trunk->SetRelativeLocation(FVector(X,Y,Z+H*.3));
            Trunk->SetCollisionProfileName(TEXT("BlockAll"));Trunk->SetMobility(EComponentMobility::Static);
            AddInstanceComponent(Trunk);Trunk->RegisterComponent();
        }
    }
    // Flyable forest band between the flight meadow and the distant panel
    // housing: jittered-grid giants with guaranteed trunk gaps, so a bird can
    // weave through the 20 m canopy instead of being locked out of the woods.
    FRandomStream F(260930); int32 BandCount=0; TArray<FVector2D> Trunks;
    auto PlantTree=[&](UHierarchicalInstancedStaticMeshComponent* G,double X,double Y,double Z,double H)
    {
        Place(G,FVector(X,Y,Z-12),FRotator(0,F.FRandRange(0,360),0),H);
        auto* Trunk=NewObject<UCapsuleComponent>(this,NAME_None,RF_Transactional);
        Trunk->ComponentTags.Add(TEXT("RavenGenerated"));Trunk->SetupAttachment(RootComponent);
        Trunk->SetCapsuleSize(FMath::Max(14.,H*.012),H*.3);Trunk->SetRelativeLocation(FVector(X,Y,Z+H*.3));
        Trunk->SetCollisionProfileName(TEXT("BlockAll"));Trunk->SetMobility(EComponentMobility::Static);
        AddInstanceComponent(Trunk);Trunk->RegisterComponent();
    };
    for(double X=-47000;X<-20500;X+=2000) for(double Y=-46000;Y<18000;Y+=2000)
    {
        const double PX=X+F.FRandRange(-750,750),PY=Y+F.FRandRange(-750,750);
        if(Protected(PX,PY)||IsWater(PX,PY)||GroundHeight(PX,PY)<70) continue;
        if(FMath::Abs(PY/100-RiverCentre(PX/100))<RiverWidth(PX/100)+6) continue;
        if(Noise(PX*.000047,PY*.000047)<-.16) continue;
        bool Clear=true;
        for(const FVector2D& T:Trunks) if((T-FVector2D(PX,PY)).Size()<1300){Clear=false;break;}
        if(Clear)
        {
            PlantTree(F.RandHelper(4)==0?Autumn:Trees[F.RandHelper(3)],PX,PY,GroundHeight(PX,PY),F.FRandRange(1900,2400));
            Trunks.Add(FVector2D(PX,PY));++BandCount;
        }
        // Companion mid-storey tree rides the gaps between neighbouring
        // giants; the offset range pushes it out of its parent cell so the
        // trunk spacing stays flyable instead of clustering.
        if(F.FRand()<.6)
        {
            const double QX=PX+(F.RandHelper(2)?-1:1)*F.FRandRange(1200,2200);
            const double QY=PY+(F.RandHelper(2)?-1:1)*F.FRandRange(1200,2200);
            if(Protected(QX,QY)||IsWater(QX,QY)||GroundHeight(QX,QY)<70) continue;
            if(FMath::Abs(QY/100-RiverCentre(QX/100))<RiverWidth(QX/100)+6) continue;
            bool Clear2=true;
            for(const FVector2D& T:Trunks) if((T-FVector2D(QX,QY)).Size()<1200){Clear2=false;break;}
            if(Clear2)
            {
                PlantTree(F.RandHelper(3)==0?Autumn:Trees[F.RandHelper(3)],QX,QY,GroundHeight(QX,QY),F.FRandRange(900,1600));
                Trunks.Add(FVector2D(QX,QY));++BandCount;
            }
        }
    }
    UE_LOG(LogTemp,Display,TEXT("RavenForestBand trees=%d; flyable 19-24m giants between meadow and panel housing"),BandCount);
    // Lone specimen trees on the meadow fringe: the flight field itself stays
    // open, framed by a handful of beautiful autumn crowns.
    FRandomStream Spec(260931); int32 Specimens=0; TArray<FVector2D> Crowns;
    for(int32 I=0;I<240 && Specimens<7;++I)
    {
        const int32 Zone=Spec.RandHelper(3);
        const double X=Zone==0?Spec.FRandRange(-17800,-16500):(Zone==1?Spec.FRandRange(30000,36800):Spec.FRandRange(-16000,36000));
        const double Y=Zone==0?Spec.FRandRange(-12800,14500):(Zone==1?Spec.FRandRange(3000,13000):Spec.FRandRange(-11900,-10600));
        if(IsWater(X,Y)||(X>-1700&&X<14200&&FMath::Abs(Y)<750)) continue;
        if(FMath::Abs(X-18500)<3400||FMath::Abs(X-FootpathX(Y))<500) continue;
        if(FMath::Abs(Y-RiverWalkY(X))<500) continue;
        if(FVector2D(X+14300,Y+14400).Size()<5000) continue;
        bool Far=true;
        for(const FVector2D& C:Crowns) if((C-FVector2D(X,Y)).Size()<6500){Far=false;break;}
        if(!Far) continue;
        Crowns.Add(FVector2D(X,Y));
        PlantTree(Autumn,X,Y,GroundHeight(X,Y),Spec.FRandRange(1300,1700));
        ++Specimens;
    }
    // Bushes: low shrubs dress the meadow fringe, the riverside walk and the
    // woodland edge; autumn crowns scaled down to hedge height.
    FRandomStream Bush(260932); int32 BushCount=0;
    for(int32 I=0;I<5200;++I)
    {
        const int32 Zone=Bush.RandHelper(3);
        const double X=Zone==0?Bush.FRandRange(-17500,36500):(Zone==1?Bush.FRandRange(-60000,42000):Bush.FRandRange(-48000,-19500));
        const double Y=Zone==0?Bush.FRandRange(-12000,16000):(Zone==1?RiverWalkY(X)+Bush.FRandRange(-700,900):Bush.FRandRange(-45000,19000));
        if(Zone==0&&!(FMath::Abs(Y)>9200||X<-16000||X>34000)) continue;
        if(Zone==2&&Protected(X,Y)) continue;
        if(IsWater(X,Y)||(X>-1700&&X<14200&&FMath::Abs(Y)<750)) continue;
        if(FMath::Abs(X-18500)<3400||FMath::Abs(X-FootpathX(Y))<200) continue;
        if(X>-62000&&X<47000&&FMath::Abs(Y-RiverWalkY(X))<180) continue;
        if(FVector2D(X+14300,Y+14400).Size()<5000) continue;
        const double Z=GroundHeight(X,Y);
        if(Bush.RandHelper(5)==0)
            Place(Periwinkle,FVector(X,Y,Z-2),FRotator(0,Bush.FRandRange(0,360),0),Bush.FRandRange(60,150));
        else
            Place(Autumn,FVector(X,Y,Z-6),FRotator(0,Bush.FRandRange(0,360),0),Bush.FRandRange(140,380));
        ++BushCount;
    }
    UE_LOG(LogTemp,Display,TEXT("RavenBushes bushes=%d, meadow specimens=%d"),BushCount,Specimens);
    for(int32 I=0;I<1300;++I)
    {
        const double X=R.FRandRange(-115000,150000);
        const double Y=I<700?(RiverCentre(X/100)+(I%2?1:-1)*(RiverWidth(X/100)+R.FRandRange(0,7)))*100:R.FRandRange(-70000,85000);
        if(Protected(X,Y)||IsWater(X,Y)) continue;
        if(X>-62000&&X<47000&&FMath::Abs(Y-RiverWalkY(X))<300) continue;
        Place(I%13==0?Dead:Rocks[I%4],FVector(X,Y,GroundHeight(X,Y)-12),FRotator(0,R.FRandRange(0,360),0),R.FRandRange(40,I%13==0?420:190));
    }
    for(int32 I=0;I<42000;++I)
    {
        const double X=I<30000?R.FRandRange(-9000,37000):R.FRandRange(-55000,115000);
        const double Y=I<30000?R.FRandRange(-8500,18000):R.FRandRange(-50000,85000);
        if(IsWater(X,Y)||FVector2D(X,Y).Size()<350 || (FMath::Abs(X-18500)<1200 && Y>-28000 && Y<34000)) continue;
        if(X>-18000&&X<36500&&Y>-12000&&Y<16000) continue; // Dedicated meadow below.
        if(Y>-30000&&Y<16000&&FMath::Abs(X-FootpathX(Y))<150)continue;
        if(X>-62000&&X<47000&&FMath::Abs(Y-RiverWalkY(X))<200) continue;
        if(FVector2D(X+14300,Y+14400).Size()<4800) continue;
        Place(Grass[I%3],FVector(X,Y,GroundHeight(X,Y)-2),FRotator(0,R.FRandRange(0,360),0),R.FRandRange(20,55));
    }
    // Undergrowth scatter: same density field as the canopy, so the floor
    // fills where trees stand and thins where the forest opens.
    FRandomStream U(260927); int32 UnderCount=0;
    for(int32 I=0;I<15000;++I)
    {
        const double X=U.FRandRange(-155000,165000);
        const double Y=U.FRandRange(-110000,110000);
        if(Protected(X,Y)||IsWater(X,Y)||GroundHeight(X,Y)<70) continue;
        if(FMath::Abs(Y/100-RiverCentre(X/100))<RiverWidth(X/100)+5) continue;
        if(Noise(X*.000047,Y*.000047)<-.14) continue;
        const double Z=GroundHeight(X,Y);
        const int32 K=U.RandHelper(10);
        if(K<4)      Place(Fern,FVector(X,Y,Z-1),FRotator(0,U.FRandRange(0,360),0),U.FRandRange(35,95));
        else if(K<7) Place(Tuft,FVector(X,Y,Z-1),FRotator(0,U.FRandRange(0,360),0),U.FRandRange(22,48));
        else         Place(Sapling,FVector(X,Y,Z-6),FRotator(0,U.FRandRange(0,360),0),U.FRandRange(90,260));
        ++UnderCount;
    }
    // Leaf litter: the forest floor and the park grounds around the managed
    // meadow. Laid flat with random roll, sunk into the turf, patchy like a
    // real autumn.
    FRandomStream L(260928); int32 LitterCount=0;
    for(int32 I=0;I<43000;++I)
    {
        const bool Park=I<10000;
        const double X=Park?L.FRandRange(-17500,36000):L.FRandRange(-140000,155000);
        const double Y=Park?L.FRandRange(-11500,15000):L.FRandRange(-100000,95000);
        if(IsWater(X,Y)) continue;
        if(Park)
        {
            if(FMath::Abs(X-18500)<2800||FVector2D(X+14300,Y+14400).Size()<4400) continue;
            if(X>-1700&&X<14200&&FMath::Abs(Y)<750) continue;
            if(FMath::Abs(X-FootpathX(Y))<160) continue;
            if(X>-62000&&X<47000&&FMath::Abs(Y-RiverWalkY(X))<200) continue;
            if(Y>RiverCentre(X/100)*100-RiverWidth(X/100)*100-220) continue;
            if(L.FRand()>.45f+.55f*Noise(X*.0012,Y*.0012)) continue;
        }
        else
        {
            if(Protected(X,Y)||GroundHeight(X,Y)<70) continue;
            if(FMath::Abs(Y/100-RiverCentre(X/100))<RiverWidth(X/100)+5) continue;
            if(Noise(X*.000047,Y*.000047)<-.12) continue;
        }
        Place(Litter[I%2],FVector(X,Y,GroundHeight(X,Y)-.5),FRotator(L.FRandRange(74,90),L.FRandRange(0,360),L.FRandRange(0,360)),L.FRandRange(7,18));
        ++LitterCount;
    }
    // Park ground cover: periwinkle cushions along the meadow-edge trees.
    FRandomStream P(260929); int32 PeriCount=0;
    for(int32 I=0;I<5000;++I)
    {
        const double X=P.FRandRange(-17500,36000),Y=P.FRandRange(-11500,15000);
        if(IsWater(X,Y)) continue;
        if(FMath::Abs(X-18500)<2800||FVector2D(X+14300,Y+14400).Size()<4400) continue;
        if(X>-1700&&X<14200&&FMath::Abs(Y)<750) continue;
        if(FMath::Abs(X-FootpathX(Y))<160) continue;
        if(X>-62000&&X<47000&&FMath::Abs(Y-RiverWalkY(X))<200) continue;
        if(Y>RiverCentre(X/100)*100-RiverWidth(X/100)*100-220) continue;
        if(P.FRand()>(.5f+.5f*Noise(X*.0012,Y*.0012))*.5f) continue;
        Place(Periwinkle,FVector(X,Y,GroundHeight(X,Y)-.5),FRotator(0,P.FRandRange(0,360),0),P.FRandRange(8,18));
        ++PeriCount;
    }
    // Fettwiese sward: dry grasses dominate, broadleaf tufts and ferns fill
    // the tall mid strata, periwinkle creeps through the open patches — a
    // nutrient-rich flower meadow, not a lawn. A second clump per cell in
    // the richest patches closes the sward into a near-continuous stand.
    TArray<UHierarchicalInstancedStaticMeshComponent*> Sward;
    for(int I=0;I<3;++I)
    {
        Sward.Add(Group(FString::Printf(TEXT("/Game/Nature/SM_Grass%d"),I),TEXT("/Game/Ravenstonefield/Materials/M_ManagedGrass"),false,14000));
        // Conventional instancing suits these tiny masked clumps and avoids
        // the Nanite masked-foliage GPU fault seen during the rendered audit.
        Sward.Last()->bDisallowNanite=true;
    }
    auto* SwardTuft=Group(TEXT("/Game/Nature/SM_Grass1"),TEXT("/Game/Nature/M_grass_medium_01_Foliage"),false,14000);
    auto* SwardFern=Group(TEXT("/Game/Nature/SM_Fern0"),TEXT("/Game/Nature/M_fern_02_Foliage"),false,14000);
    auto* SwardCreep=Group(TEXT("/Game/Nature/periwinkle_plant/periwinkle_plant/StaticMeshes/periwinkle_plant_01_LOD0"),TEXT("/Game/Nature/M_CampusPeriwinkle"),false,14000);
    auto* SwardTall=Group(TEXT("/Game/Nature/grass_medium_01/StaticMeshes/grass_medium_01_tall_a_LOD0"),TEXT("/Game/Nature/M_grass_medium_01_Foliage"),false,14000);
    auto* SwardWheat=Group(TEXT("/Game/Ravenstonefield/Meshes/SM_Wheat"),TEXT("/Game/Ravenstonefield/Materials/M_Wheat"),false,14000);
    auto* SwardNettle=Group(TEXT("/Game/Ravenstonefield/Meshes/SM_Nettle"),TEXT("/Game/Ravenstonefield/Materials/M_Nettle"),false,14000);
    int32 MeadowCount=0;
    auto PlantSward=[&](double X,double Y,double HeightCm,int32 Species,FRandomStream& RS)
    {
        UHierarchicalInstancedStaticMeshComponent* C=Species==3?SwardTuft:(Species==4?SwardFern:(Species==5?SwardCreep:(Species==6?SwardWheat:(Species==7?SwardNettle:(Species==8?SwardTall:Sward[Species])))));
        if(!C||!C->GetStaticMesh()) return;
        const FBoxSphereBounds B=C->GetStaticMesh()->GetBounds();
        const double S=HeightCm/FMath::Max(B.BoxExtent.Z*2,1.);
        const FVector Scale(S*1.9,S*1.9,S);
        const FRotator Rz(0,RS.FRandRange(0,360),0);
        const FVector Offset=FVector(-B.Origin.X,-B.Origin.Y,-B.Origin.Z+B.BoxExtent.Z)*Scale;
        C->AddInstance(FTransform(Rz,FVector(X,Y,GroundHeight(X,Y)-1)+Rz.RotateVector(Offset),Scale));
        ++MeadowCount;
    };
    // Jittered cells prevent both empty random gaps and visible plantation rows.
    // Productive grass dominates; seed-bearing margins remain taller than the mown runway.
    for(double X=-18000;X<36500;X+=60)for(double Y=-12000;Y<16000;Y+=60)
    {
        const double PX=X+R.FRandRange(0,60),PY=Y+R.FRandRange(0,60);
        if(IsWater(PX,PY)||FMath::Abs(PX-18500)<3000||FVector2D(PX+700,PY+520).Size()<250||FVector2D(PX+550,PY+950).Size()<130||FMath::Abs(PX-FootpathX(PY))<150||(PX>-62000&&PX<47000&&FMath::Abs(PY-RiverWalkY(PX))<160)) continue;
        if(FVector2D(PX+14300,PY+14400).Size()<4300)continue;
        if(PY>RiverCentre(PX/100)*100-RiverWidth(PX/100)*100-220) continue;
        const bool Mown=PX>-1500&&PX<14000&&FMath::Abs(PY)<550;
        const double Patch=.5+.5*Noise(PX*.0012,PY*.0012);
        if(Mown)
        {
            PlantSward(PX,PY,R.FRandRange(6,10),R.RandHelper(3),R);
        }
        else
        {
            // The sward shares the meadow-face field with BuildFieldDetails:
            // nettle country grows serrated colonies, wheat country golden
            // stands, and everywhere ferns are thinned to the damp corners.
            const double Face=.5+.5*Noise(PX*.00021+37,PY*.00021-19);
            const int32 K=R.RandHelper(10);
            int32 Species;
            if(Face>.66)      Species=K<5?R.RandHelper(3):(K<8?(R.RandHelper(10)<7?7:3):(R.RandHelper(2)?4:5));
            else if(Face<.34) Species=K<5?R.RandHelper(3):(K<8?(R.RandHelper(10)<7?6:8):5);
            else              Species=K<5?R.RandHelper(3):(K<8?(R.RandHelper(4)?3:4):5);
            const double HeightCm=Species==5?R.FRandRange(9,18):Species==4?R.FRandRange(38,88):Species==3?R.FRandRange(22,52):Species==6?R.FRandRange(55,95):Species==7?R.FRandRange(45,85):Species==8?R.FRandRange(48,80):R.FRandRange(36,65)+Patch*25;
            PlantSward(PX,PY,HeightCm,Species,R);
            if(Patch>.45&&R.FRand()<.85)
                PlantSward(PX+R.FRandRange(-32,32),PY+R.FRandRange(-32,32),HeightCm*R.FRandRange(.8,1.1),R.RandHelper(10)<7?R.RandHelper(3):Species,R);
        }
    }
    UE_LOG(LogTemp,Display,TEXT("RavenManagedMeadow clumps=%d; 6-10cm mown launch strip, six-species Fettwiese sward, no collision"),MeadowCount);
    UE_LOG(LogTemp,Display,TEXT("RavenVegetation trees=%d; undergrowth=%d litter=%d periwinkle=%d; autumn broadleaf, fir, dry grass, deadwood"),Count,UnderCount,LitterCount,PeriCount);
}
bool ABorn2FlapValley::HasRadioTrack() const
{
    // The unified radio lives on the GameMode; the valley only reports it for
    // the Ravenstonefield world validation (B2FRavenTest).
    if (auto* Mode = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
        return Mode->HasRadioTrack();
    return false;
}
void ABorn2FlapValley::SetPhotoView(int32 Index)
{
    auto* PC=UGameplayStatics::GetPlayerController(this,0);if(!PC)return;
    PhotoIndex=Index;if(Index<0){PC->SetViewTargetWithBlend(PC->GetPawn(),.8);return;}
    const FVector Positions[]={FVector(-8500,-17000,5900),FVector(32000,-11000,12000),FVector(26100,16800,GroundHeight(29000,20500)+1800),FVector(13400,4800,200),FVector(-18500,-19300,650),FVector(-21500,2000,5200),FVector(5000,3500,500)};
    const FVector Targets[]={FVector(65000,23000,600),FVector(97000,26000,-100),FVector(29300,20500,GroundHeight(29000,20500)+700),FVector(20500,9800,100),FVector(-15200,-15000,450),FVector(-42000,-26000,1800),FVector(-30000,4200,350)};
    const int32 I=Index%7;if(!PhotoCamera)PhotoCamera=GetWorld()->SpawnActor<ACameraActor>();
    FVector Position=Positions[I],Target=Targets[I];
    if(FParse::Param(FCommandLine::Get(),TEXT("B2FRavenWorkshopCapture")))
    {
        if(auto* Bird=Cast<ABorn2FlapFlightPawn>(PC->GetPawn());Bird&&!Bird->IsUIHidden())Bird->ToggleUIHidden();
        const FRotator R(0,18,0);const FVector C(-16000,-15500,GroundHeight(-16000,-15500)+150);
        const FVector Views[]={FVector(6200,6700,3200),FVector(1350,550,300),FVector(3600,1900,230),FVector(-1050,-650,580),FVector(5000,5500,8500)};
        const FVector Aims[]={FVector(700,400,550),FVector(0,-200,560),FVector(3050,1100,210),FVector(650,-300,480),FVector(1100,500,100)};
        Position=C+R.RotateVector(Views[I]);Target=C+R.RotateVector(Aims[I]);
        if(Index==5){Position=FVector(-2200,-1600,GroundHeight(-2200,-1600)+145);Target=FVector(7000,0,GroundHeight(7000,0)+80);}
        if(Index==6){Position=FVector(FootpathX(-7000)-200,-7000,GroundHeight(FootpathX(-7000),-7000)+165);Target=FVector(FootpathX(1000),1000,GroundHeight(FootpathX(1000),1000)+80);}
        if(Index==7){Position=FVector(-18000,-13000,18000);Target=FVector(3000,2000,100);}
        if(Index==8){Position=FVector(23500,-7000,5000);Target=FVector(18500,12000,1200);}
        TInlineComponentArray<UPostProcessComponent*> Volumes(this);
        for(auto* V:Volumes)if(V->Priority>100)UE_LOG(LogTemp,Display,TEXT("WorkshopExposure view=%d inside=%d"),Index,V->EncompassesPoint(Position,0,nullptr));
    }
    PhotoCamera->SetActorLocationAndRotation(Position,(Target-Position).Rotation());
    auto* C=PhotoCamera->GetCameraComponent();C->SetFieldOfView(I==0?70:65);C->bConstrainAspectRatio=false;
    PC->SetViewTargetWithBlend(PhotoCamera,.7);
}
void ABorn2FlapValley::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    AnimateRavenMonument(DeltaSeconds);
    CaptureTime+=DeltaSeconds;
    if(FParse::Param(FCommandLine::Get(),TEXT("B2FRavenTest"))&&CaptureStage==0&&CaptureTime>1)
    {ValidateWorld();CaptureStage=1;}
    if(FParse::Param(FCommandLine::Get(),TEXT("B2FRavenCapture"))||FParse::Param(FCommandLine::Get(),TEXT("B2FRavenWorkshopCapture")))
    {
        if(CaptureStage==0){SetPhotoView(0);CaptureStage=1;CaptureTime=0;}
        if(CaptureTime>14&&CaptureStage%2==1)
        {FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("RAVENSTONEFIELD_%d.png"),PhotoIndex),false,false);++CaptureStage;CaptureTime=0;}
        else if(CaptureTime>3&&CaptureStage%2==0)
        {const int Last=FParse::Param(FCommandLine::Get(),TEXT("B2FRavenWorkshopCapture"))?8:6;if(PhotoIndex>=Last){FPlatformMisc::RequestExit(false);return;}SetPhotoView(PhotoIndex+1);++CaptureStage;CaptureTime=0;}
    }
    if(FParse::Param(FCommandLine::Get(),TEXT("B2FRavenTest"))&&CaptureTime>3)FPlatformMisc::RequestExit(false);
}
void ABorn2FlapValley::ValidateWorld()
{
    bool Pass=HasRadioTrack()&&!IsWater(0,0)&&IsWater(96500,24500)&&!IsWater(52000,19000)&&!IsWater(67000,9500);
    // Compare actual ground collision with the flight controller's sampler.
    FCollisionQueryParams Query;
    Query.AddIgnoredActor(UGameplayStatics::GetPlayerPawn(this,0));
    for(const FVector2D& P:{FVector2D(0,0),FVector2D(8000,-3000),FVector2D(53500,19000),FVector2D(95000,24500)})
    {
        FHitResult Hit;
        const bool Found=GetWorld()->LineTraceSingleByChannel(Hit,FVector(P.X,P.Y,20000),FVector(P.X,P.Y,-2000),ECC_Visibility,Query);
        Pass&=Found&&FMath::Abs(Hit.ImpactPoint.Z-GroundHeight(P.X,P.Y))<5;
    }
    const FRotator WorkshopRotation(0,18,0);
    FVector Workshop(-16000,-15500,0);
    double WorkshopFloor=GroundHeight(Workshop.X,Workshop.Y);
    for(double X:{-1750.,1750.})for(double Y:{-1000.,1000.})
    {const FVector Q=Workshop+WorkshopRotation.RotateVector(FVector(X,Y,0));WorkshopFloor=FMath::Max(WorkshopFloor,GroundHeight(Q.X,Q.Y));}
    Workshop.Z=WorkshopFloor+65;
    auto WP=[&](FVector V){return Workshop+WorkshopRotation.RotateVector(V);};
    FHitResult Gallery,Door;
    const bool GalleryHit=GetWorld()->LineTraceSingleByChannel(Gallery,WP(FVector(0,-500,550)),WP(FVector(0,-500,350)),ECC_Visibility,Query);
    const bool GalleryOK=GalleryHit&&FMath::Abs(Gallery.ImpactPoint.Z-(Workshop.Z+416))<3;
    const bool DoorBlocked=GetWorld()->SweepSingleByChannel(Door,WP(FVector(2100,0,300)),WP(FVector(1000,0,300)),WorkshopRotation.Quaternion(),ECC_Visibility,FCollisionShape::MakeBox(FVector(150,300,120)),Query);
    Pass&=GalleryOK&&!DoorBlocked;
    bool RoadOK=true;double MinRoadClearance=1.e9;
    const double BridgeY=RiverCentre(185)*100;
    for(int End:{-1,1})for(double D=7375;D<39000;D+=250)
    {
        const double EndZ=GroundHeight(18500,BridgeY+End*39000)+20,T=(D-7250)/31750;
        const double Z=FMath::Lerp(1496.,EndZ,T*T*(3-2*T)),Y=BridgeY+End*D;
        MinRoadClearance=FMath::Min(MinRoadClearance,Z-GroundHeight(18500,Y));
        FHitResult Surface;const bool Found=GetWorld()->LineTraceSingleByChannel(Surface,FVector(18500,Y,Z+100),FVector(18500,Y,Z-100),ECC_Visibility,Query);
        const bool SampleOK=Found&&FMath::Abs(Surface.ImpactPoint.Z-Z)<4;
        if(!SampleOK)UE_LOG(LogTemp,Warning,TEXT("RavenRoadSample end=%d distance=%.0f found=%d expected=%.1f actual=%.1f"),End,D,Found,Z,Surface.ImpactPoint.Z);
        RoadOK&=SampleOK;
    }
    Pass&=RoadOK&&MinRoadClearance>=0;
    UE_LOG(LogTemp,Display,TEXT("RavenRoadTest %s: continuous collision, minimum terrain clearance %.1fcm"),RoadOK&&MinRoadClearance>=0?TEXT("PASS"):TEXT("FAIL"),MinRoadClearance);
    UE_LOG(LogTemp,Display,TEXT("RavenWorkshopTest %s: gallery floor=%s; 6m aircraft door envelope=%s"),(GalleryOK&&!DoorBlocked)?TEXT("PASS"):TEXT("FAIL"),GalleryOK?TEXT("PASS"):TEXT("FAIL"),DoorBlocked?TEXT("BLOCKED"):TEXT("CLEAR"));
    UE_LOG(LogTemp,Display,TEXT("RavenWorldTest %s: dry launch, lake water, 2 dry islands, collision samples, TURBORAVEN"),Pass?TEXT("PASS"):TEXT("FAIL"));
}