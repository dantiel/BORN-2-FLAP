#include "World/Born2FlapBayTerrain.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"

namespace Born2FlapBay
{
double CliffMask(double X)
{
    return FMath::SmoothStep(-98000.,-87500.,X)*(1-FMath::SmoothStep(-61000.,-53000.,X));
}
double CliffEdge(double X)
{
    // Broad coves and unequal headlands follow the underlying coast.
    return 48500+900*FMath::Sin((X+74000)*.00028)+410*FMath::Sin(X*.00081+1.7)
        +130*FMath::Sin(X*.0033);
}
double CliffHeight(double X,double Y,double Original)
{
    const double Mask=CliffMask(X)*FMath::SmoothStep(31500.,40000.,Y);
    if(Mask<=0) return Original;
    const double D=Y-CliffEdge(X);
    const double Top=2150+260*FMath::Sin(X*.00047)+130*FMath::Sin(X*.0013+2);
    const double Back=FMath::SmoothStep(32000.,CliffEdge(X)-1700,Y);
    const double Plateau=FMath::Lerp(Original,Top,Back);
    auto Noise=[](double A,double B){return double(FMath::PerlinNoise2D(FVector2D(A,B)));};
    // An eroded continuous escarpment: broad buttresses, gullies and offset
    // sediment ledges. These are actual terrain/collision, not scattered rocks.
    const double Gully=Noise(X*.0021,7.3)*180+Noise(X*.0064,3.1)*55;
    const double Warped=D+Gully+Noise(X*.003,Y*.003)*105;
    const double Width=1.+Noise(X*.0008,11.7)*.28;
    const double Upper=Noise(X*.0012,21.3)*260;
    const double Lower=Noise(X*.0017,33.4)*220;
    const double Terraced=.28*FMath::SmoothStep((-820.+Upper)*Width,(-460.+Upper)*Width,Warped)
        +.39*FMath::SmoothStep((-390.+Lower)*Width,(-90.+Lower)*Width,Warped)
        +.33*FMath::SmoothStep(-10.*Width,320.*Width,Warped);
    const double Ledges=FMath::Clamp(.48+Noise(X*.0007,6.8)*1.4,0.,1.);
    const double Face=FMath::Lerp(FMath::SmoothStep(-800.*Width,320.*Width,Warped),Terraced,Ledges);
    const double Pocket=FMath::Exp(-FMath::Square((X+72000)/2100.));
    const double Toe=FMath::Lerp(-100.,38.,Pocket);
    const double Shore=FMath::Lerp(Toe,-620.,FMath::SmoothStep(350.+Pocket*450,4300.,D));
    const double FaceDetail=4*Face*(1-Face)*(Noise(X*.007,Y*.008)*165
        +Noise(X*.018,Y*.022)*45);
    const double Turf=Noise(X*.002,Y*.002)*38*(1-Face)*Back;
    return FMath::Lerp(Original,FMath::Lerp(Plateau,Shore,Face)+FaceDetail+Turf,Mask);
}
double CliffLift(const FVector& P,const FVector& Wind)
{
    const double Mask=CliffMask(P.X);
    if(Mask<=0) return 0;
    const double Edge=CliffEdge(P.X),Top=Height(P.X,Edge-1100);
    const double Slope=(CliffEdge(P.X+100)-CliffEdge(P.X-100))/200;
    const FVector Inland=FVector(Slope,-1,0).GetSafeNormal();
    const double Incoming=FMath::Max(0.,FVector::DotProduct(Wind,Inland));
    // Metres/second. Lift follows the cliff crest and decays above it/offshore.
    // No lift below the solid terrain, in calm air, or with offshore wind.
    if(P.Z<Height(P.X,P.Y)+10) return 0;
    return Incoming*.95*Mask*FMath::Exp(-FMath::Square((P.Y-Edge-450)/2500.))
        *FMath::Exp(-FMath::Square((P.Z-Top-350)/2600.))
        *FMath::SmoothStep(0.,Top*.75,P.Z);
}
}

void ABorn2FlapBayTerrain::BuildCliffDetails()
{
    TArray<UHierarchicalInstancedStaticMeshComponent*> Groups;
    auto Instances=[&](const TCHAR* Path,bool Collision)
    {
        auto* C=NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        C->bAutoRebuildTreeOnInstanceChanges=false;Groups.Add(C);
        C->SetupAttachment(RootComponent);C->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,Path));
        C->SetCollisionProfileName(Collision?TEXT("BlockAll"):TEXT("NoCollision"));C->RegisterComponent();return C;
    };
    auto* Pine=Instances(TEXT("/Game/Nature/SM_Fir1"),false);
    auto* Broadleaf=Instances(TEXT("/Game/Nature/SM_Tree1"),false);
    auto Place=[&](UInstancedStaticMeshComponent* C,FVector P,double Height,FRotator R)
    {
        if(!C->GetStaticMesh())return;
        const auto B=C->GetStaticMesh()->GetBounds();const double S=Height/FMath::Max(1.,double(2*B.BoxExtent.Z));
        const FQuat Q=R.Quaternion();
        const FVector Pivot=Q.RotateVector((B.Origin-FVector(0,0,B.BoxExtent.Z))*S);
        C->AddInstance(FTransform(Q,P-Pivot,FVector(S)),true);
    };
    FRandomStream R(131026);int32 Trees=0;
    // Open launch strip along the crest; woodland sits behind it, between
    // exposed high ground and the existing shrine garden (Y about 30000).
    for(int I=0;I<360;++I)
    {
        const double X=R.FRandRange(-86600,-61600),Y=R.FRandRange(34600,43000);
        const double Gap=FMath::Abs(X+70700+450*FMath::Sin(Y*.0005));
        if(Gap<650 || Born2FlapBay::CliffMask(X)<.7)continue;
        const double Z=Born2FlapBay::Height(X,Y);
        Place(R.FRand()<.72?Pine:Broadleaf,FVector(X,Y,Z-8),R.FRandRange(1050,1750),FRotator(0,R.FRandRange(0,360),0));++Trees;
    }
    auto* Grass=Instances(TEXT("/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_large_a_LOD0"),false);
    Grass->SetCullDistances(10000,22000);
    if(auto* M=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Nature/M_grass_medium_01_Foliage")))Grass->SetMaterial(0,M);
    auto* GrassB=Instances(TEXT("/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_large_c_LOD0"),false);
    GrassB->SetCullDistances(10000,22000);
    if(auto* M=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Nature/M_grass_medium_01_Foliage")))GrassB->SetMaterial(0,M);
    for(int I=0;I<52000;++I)
    {
        const double X=R.FRandRange(-88500,-59500),Y=Born2FlapBay::CliffEdge(X)-R.FRandRange(950,5800);
        if(Born2FlapBay::CliffMask(X)<.8 || FMath::PerlinNoise2D(FVector2D(X*.0011,Y*.0011))<-.12)continue;
        const double Z=Born2FlapBay::Height(X,Y);
        const bool Path=FMath::Abs(X+70700+450*FMath::Sin(Y*.0005))<230;
        Place(R.FRand()<.5?Grass:GrassB,FVector(X,Y,Z-3),Path?R.FRandRange(9,16):R.FRandRange(35,68),FRotator(0,R.FRandRange(0,360),0));
    }
    auto* LowGrass=Instances(TEXT("/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_small_b_LOD0"),false);
    LowGrass->SetCullDistances(7000,16000);
    if(auto* M=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Nature/M_grass_medium_01_Foliage")))LowGrass->SetMaterial(0,M);
    for(int I=0;I<26000;++I)
    {
        const double X=R.FRandRange(-88500,-59500),Y=Born2FlapBay::CliffEdge(X)-R.FRandRange(950,5800);
        if(Born2FlapBay::CliffMask(X)<.8 || FMath::Abs(X+70700+450*FMath::Sin(Y*.0005))<160)continue;
        Place(LowGrass,FVector(X,Y,Born2FlapBay::Height(X,Y)-2),R.FRandRange(16,30),FRotator(0,R.FRandRange(0,360),0));
    }
    auto* Fern=Instances(TEXT("/Game/Nature/SM_Fern0"),false);
    auto* Flowers=Instances(TEXT("/Game/Nature/periwinkle_plant/periwinkle_plant/StaticMeshes/periwinkle_plant_03_LOD0"),false);
    Fern->SetCullDistances(10000,21000);Flowers->SetCullDistances(9000,18000);
    for(int I=0;I<9500;++I)
    {
        const double X=R.FRandRange(-88500,-59500),Y=R.FRandRange(33700,45300);
        if(Born2FlapBay::CliffMask(X)<.8 || FMath::Abs(X+70700+450*FMath::Sin(Y*.0005))<400)continue;
        if(FMath::PerlinNoise2D(FVector2D(X*.0018,Y*.0018))<.02)continue;
        const double Z=Born2FlapBay::Height(X,Y);
        Place(Y<42700?Fern:Flowers,FVector(X,Y,Z-4),R.FRandRange(35,85),FRotator(0,R.FRandRange(0,360),0));
    }
    // Low, deeply embedded photographed stone outcrops in selected groups.
    // No volcanic boulder rows; leave the launch path and the recovery beach clear.
    TArray<UInstancedStaticMeshComponent*> Stones;
    for(int I=0;I<3;++I)Stones.Add(Instances(*FString::Printf(TEXT("/Game/Nature/SM_Rock%d"),I),true));
    for(int Group=0;Group<22;++Group)
    {
        const double CX=R.FRandRange(-88000,-60500),CY=Born2FlapBay::CliffEdge(CX)-R.FRandRange(1100,4200);
        if(FMath::Abs(CX+70700+450*FMath::Sin(CY*.0005))<1800)continue;
        const int Count=R.RandRange(2,4);
        for(int I=0;I<Count;++I)
        {
            const double X=CX+R.FRandRange(-270,270),Y=CY+R.FRandRange(-230,230),H=R.FRandRange(150,360);
            Place(Stones[R.RandRange(0,2)],FVector(X,Y,Born2FlapBay::Height(X,Y)-H*.65),H,
                FRotator(R.FRandRange(-8,8),R.FRandRange(0,360),R.FRandRange(-8,8)));
        }
    }
    int32 DetailCount=0;
    for(auto* C:Groups){C->bAutoRebuildTreeOnInstanceChanges=true;C->BuildTreeIfOutdated(false,true);DetailCount+=C->GetInstanceCount();}
    UE_LOG(LogTemp,Display,TEXT("BayCliffs READY continuousTerrain=1 forestTrees=%d details=%d"),Trees,DetailCount);
}

void ABorn2FlapBayTerrain::PlantWestHeadlandScrub()
{
    // The wilder west strand: the land tongue between the west-vegetation POI
    // and the campus was left bare. Plant loose, wind-resistant dune grass, low
    // fir bushes and a few mossy stones over the low "clifflet" ridge, keeping
    // the volcanic-islet and university sightlines open (sparse, low, and only
    // a handful of wind-cut trees). Roots follow Born2FlapBay::Height, so the
    // scrub hugs the ridge the runtime terrain just raised.
    TArray<UHierarchicalInstancedStaticMeshComponent*> Groups;
    auto Instances=[&](const TCHAR* Path,bool Collision)
    {
        auto* C=NewObject<UHierarchicalInstancedStaticMeshComponent>(this);
        C->bAutoRebuildTreeOnInstanceChanges=false;Groups.Add(C);
        C->SetupAttachment(RootComponent);C->SetStaticMesh(LoadObject<UStaticMesh>(nullptr,Path));
        C->SetCollisionProfileName(Collision?TEXT("BlockAll"):TEXT("NoCollision"));C->RegisterComponent();return C;
    };
    auto Place=[&](UInstancedStaticMeshComponent* C,FVector P,double Height,FRotator R)
    {
        if(!C->GetStaticMesh())return;
        const auto B=C->GetStaticMesh()->GetBounds();const double S=Height/FMath::Max(1.,double(2*B.BoxExtent.Z));
        const FQuat Q=R.Quaternion();
        const FVector Pivot=Q.RotateVector((B.Origin-FVector(0,0,B.BoxExtent.Z))*S);
        C->AddInstance(FTransform(Q,P-Pivot,FVector(S)),true);
    };
    auto* GrassA=Instances(TEXT("/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_large_a_LOD0"),false);
    auto* GrassC=Instances(TEXT("/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_large_c_LOD0"),false);
    auto* LowGrass=Instances(TEXT("/Game/Nature/grass_medium_01/grass_medium_01/StaticMeshes/grass_medium_01_small_b_LOD0"),false);
    GrassA->SetCullDistances(10000,22000);GrassC->SetCullDistances(10000,22000);LowGrass->SetCullDistances(7000,16000);
    if(auto* M=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Nature/M_grass_medium_01_Foliage")))
    { GrassA->SetMaterial(0,M);GrassC->SetMaterial(0,M);LowGrass->SetMaterial(0,M); }
    auto* Bush=Instances(TEXT("/Game/Nature/SM_Fir1"),false);
    auto* Tree=Instances(TEXT("/Game/Nature/SM_Fir2"),false);
    TArray<UHierarchicalInstancedStaticMeshComponent*> Stones;
    for(int I=0;I<3;++I)Stones.Add(Instances(*FString::Printf(TEXT("/Game/Nature/SM_Rock%d"),I),true));

    FRandomStream R(541019);int32 GrassN=0,BushN=0,StoneN=0,TreeN=0;
    // Wind-bent dune grass, loose on the flats and denser on the ridge crest.
    for(int I=0;I<12000;++I)
    {
        const double X=R.FRandRange(-60500.,-45800.);
        const double Y=R.FRandRange(3400.,16000.);
        const double Z=Born2FlapBay::Height(X,Y);
        if(Z<20.) continue;
        const double Crest=FMath::Exp(-FMath::Square((Y-9200.)/2600.));
        if(R.FRand()>0.30+0.55*Crest) continue;   // wild, wind-combed scatter
        auto* G=R.FRand()<.45?LowGrass:(R.FRand()<.5?GrassA:GrassC);
        Place(G,FVector(X,Y,Z-3),R.FRandRange(30,70),FRotator(0,R.FRandRange(0,360),0));++GrassN;
    }
    // Low fir bushes hugging the crest line, so the ridge reads wind-pruned.
    for(int I=0;I<900;++I)
    {
        const double X=R.FRandRange(-60200.,-46000.);
        const double Y=9200.+R.FRandRange(-2300.,2300.);
        const double Z=Born2FlapBay::Height(X,Y);
        if(Z<20.) continue;
        Place(Bush,FVector(X,Y,Z-4),R.FRandRange(70,170),FRotator(0,R.FRandRange(0,360),0));++BushN;
    }
    // Mossy stones, mostly embedded, scattered in small groups.
    for(int I=0;I<70;++I)
    {
        const double X=R.FRandRange(-60000.,-46500.);
        const double Y=R.FRandRange(4200.,15000.);
        const double Z=Born2FlapBay::Height(X,Y);
        const double H=R.FRandRange(60,180);
        Place(Stones[R.RandRange(0,2)],FVector(X,Y,Z-H*.65),H,
            FRotator(R.FRandRange(-10,10),R.FRandRange(0,360),R.FRandRange(-10,10)));++StoneN;
    }
    // A handful of wind-shaped firs well clear of the sightlines, so the west
    // strand stays open yet reads as a wild, wind-cut headland — not a forest.
    for(int I=0;I<26;++I)
    {
        const double X=R.FRandRange(-59800.,-47000.);
        const double Y=R.FRandRange(5000.,14800.);
        const double Z=Born2FlapBay::Height(X,Y);
        if(Z<24.) continue;
        Place(Tree,FVector(X,Y,Z-8),R.FRandRange(260,520),FRotator(0,R.FRandRange(0,360),0));++TreeN;
    }
    int32 InstancesBuilt=0;
    for(auto* C:Groups){C->bAutoRebuildTreeOnInstanceChanges=true;C->BuildTreeIfOutdated(false,true);InstancesBuilt+=C->GetInstanceCount();}
    UE_LOG(LogTemp,Display,TEXT("WestHeadlandScrub READY grass=%d bushes=%d stones=%d trees=%d instances=%d"),GrassN,BushN,StoneN,TreeN,InstancesBuilt);
}