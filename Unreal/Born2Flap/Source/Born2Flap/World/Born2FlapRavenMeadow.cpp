#include "World/Born2FlapValley.h"
#include "World/RavenSurface.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"

double ABorn2FlapValley::FootpathX(double Y)
{
    return -10500+2300*FMath::Sin((Y+30000)*.00013)+.07*(Y+30000);
}

double ABorn2FlapValley::RiverWalkY(double X)
{
    // Metres of south-bank offset: 4.5 m off the water's edge, dry all year.
    return (RiverCentre(X/100)-RiverWidth(X/100))*100-450;
}

void ABorn2FlapValley::BuildRiverWalk()
{
    // A small gravel walkway follows the south bank of the river: from the
    // western woodland edge, past the meadow footpath junction and under the
    // motorway bridge, ending on a timber jetty where the delta opens into
    // Raven Lake.
    TArray<TArray<FVector>> Path;
    double EndX=-60000;
    for(double X=-60000;X<46000;X+=120)
    {
        const double Y=RiverWalkY(X);
        if(IsWater(X,Y)) break;
        EndX=X;
        Path.Add({FVector(X,Y-110,GroundHeight(X,Y-110)+4),FVector(X+120,Y-110,GroundHeight(X+120,Y-110)+4),
                  FVector(X+120,Y+110,GroundHeight(X+120,Y+110)+4),FVector(X,Y+110,GroundHeight(X,Y+110)+4)});
    }
    RavenSurface(this,Path,TEXT("Footpath"),false);
    // Timber benches face the water, one every ~250 m along the walk.
    for(double X=-45000;X<EndX-5000;X+=25000)
    {
        const double Y=RiverWalkY(X)-600,Z=GroundHeight(X,Y);
        Part(TEXT("Cube"),TEXT("Timber"),FVector(X,Y,Z+60),FVector(2.4,.6,.10),FRotator::ZeroRotator,true);
        Part(TEXT("Cube"),TEXT("Timber"),FVector(X,Y-25,Z+105),FVector(2.4,.5,.08),FRotator(0,0,12),true);
        for(int S:{-1,1}) Part(TEXT("Cube"),TEXT("Stone"),FVector(X,Y+S*105,Z+25),FVector(.35,.35,.5),FRotator::ZeroRotator,true);
    }
    // A short timber jetty marks the end of the walk where the bank submerges.
    const double JX=EndX+60,JY=RiverWalkY(JX),JZ=GroundHeight(JX,JY)+35;
    for(int I=0;I<5;++I)
        Part(TEXT("Cube"),TEXT("Timber"),FVector(JX,JY+I*140+70,JZ),FVector(1.7,1.4,.14),FRotator::ZeroRotator,true);
    for(int S:{-1,1}) for(int I=0;I<5;++I)
    {
        const double PY=JY+I*140+70,BZ=GroundHeight(JX+S*70,PY);
        Part(TEXT("Cube"),TEXT("Timber"),FVector(JX+S*70,PY,(JZ-10+BZ)/2),FVector(.18,.18,(JZ-10-BZ)/100),FRotator::ZeroRotator,true);
    }
    UE_LOG(LogTemp,Display,TEXT("RavenRiverWalk x=%.0f..%.0f; south-bank gravel walk, benches, delta jetty"),-60000.,EndX);
}

void ABorn2FlapValley::BuildFieldDetails()
{
    TArray<TArray<FVector>> Path,Turf;
    for(double Y=-30000;Y<16000;Y+=100)
    {
        const double X=FootpathX(Y),NX=FootpathX(Y+100);
        if(Y>RiverCentre(X/100)*100-RiverWidth(X/100)*100-140)break;
        const double W=105+18*FMath::Sin(Y*.003);
        Path.Add({FVector(X-W,Y,GroundHeight(X-W,Y)+3),FVector(X+W,Y,GroundHeight(X+W,Y)+3),FVector(NX+W,Y+100,GroundHeight(NX+W,Y+100)+3),FVector(NX-W,Y+100,GroundHeight(NX-W,Y+100)+3)});
    }
    RavenSurface(this,Path,TEXT("Footpath"),false);
    // Close ground cover remains visible beyond the individual blade draw distance.
    for(double X=-18000;X<36500;X+=200)for(double Y=-12000;Y<16000;Y+=200)
    {
        if(FMath::Abs(X-18500)<2800||FVector2D(X+14300,Y+14400).Size()<4300)continue;
        if(FMath::Abs(Y-RiverWalkY(X))<220&&X>-62000&&X<47000)continue;
        if(Y+200>RiverCentre(X/100)*100-RiverWidth(X/100)*100-220)continue;
        TArray<FVector> Q;for(FVector2D D:{FVector2D(0,0),FVector2D(200,0),FVector2D(200,200),FVector2D(0,200)})Q.Add(FVector(X+D.X,Y+D.Y,GroundHeight(X+D.X,Y+D.Y)+1));
        Turf.Add(Q);
    }
    RavenSurface(this,Turf,TEXT("FieldTurf"),false);
    FRandomStream R(261010);
    TArray<TArray<FVector>> White,Gold,Purple,Stems;
    int Count=0;
    for(int I=0;I<42000;++I)
    {
        const double X=R.FRandRange(-17500,36000),Y=R.FRandRange(-11500,14500);
        if(IsWater(X,Y)||Y>RiverCentre(X/100)*100-RiverWidth(X/100)*100-250||FMath::Abs(X-18500)<3000||FMath::Abs(X-FootpathX(Y))<175||(X>-62000&&X<47000&&FMath::Abs(Y-RiverWalkY(X))<220))continue;
        if(FVector2D(X+14300,Y+14400).Size()<4400||(X>-1700&&X<14200&&FMath::Abs(Y)<750))continue;
        const double Patch=.5+.5*FMath::PerlinNoise2D(FVector2D(X*.00065,Y*.00065));
        // Meadow faces: the same low-frequency field as the sward herbs —
        // flower country keeps the dense flower colonies, while nettle and
        // wheat country thin them out in favour of their own species.
        const double Face=.5+.5*FMath::PerlinNoise2D(FVector2D(X*.00021+37,Y*.00021-19));
        const double FlowerFace=FMath::Clamp(1.0-2.0*FMath::Abs(Face-.5),0.0,1.0);
        if(R.FRand()>FMath::Pow(Patch,2)*1.65*(.3+.9*FlowerFace))continue;
        const double Z=GroundHeight(X,Y),H=R.FRandRange(42,85),A=R.FRandRange(0,2*PI);
        for(int S=0;S<2;++S)
        {
            const FVector D(FMath::Cos(A+S*PI/2)*.9,FMath::Sin(A+S*PI/2)*.9,0);
            Stems.Add({FVector(X,Y,Z)-D,FVector(X,Y,Z)+D,FVector(X+3,Y,Z+H)+D,FVector(X+3,Y,Z+H)-D});
        }
        auto& Petals=I%5==0?Purple:(I%3==0?Gold:White);
        const FVector Centre(X+3,Y,Z+H);
        const double Radius=R.FRandRange(5,9);
        for(int Petal=0;Petal<6;++Petal)
        {
            const double Angle=A+Petal*PI/3;const FVector D(FMath::Cos(Angle),FMath::Sin(Angle),0),Side(-D.Y,D.X,0);
            Petals.Add({Centre,Centre+D*Radius*.7-Side*Radius*.32,Centre+D*Radius+FVector(0,0,1.5),Centre+D*Radius*.7+Side*Radius*.32});
        }
        Gold.Add({Centre+FVector(-2,-2,1),Centre+FVector(2,-2,1),Centre+FVector(2,2,1),Centre+FVector(-2,2,1)});
        ++Count;
        // Dense colonies alternate with grass-dominated stretches.
        for(int Extra=0;Extra<(Patch>.55?6:1);++Extra)
        {
            const FVector C=Centre+FVector(R.FRandRange(-65,65),R.FRandRange(-65,65),R.FRandRange(-15,12));
            const FVector B(C.X,C.Y,GroundHeight(C.X,C.Y));
            Stems.Add({B-FVector(.8,0,0),B+FVector(.8,0,0),C+FVector(.8,0,0),C-FVector(.8,0,0)});
            for(int Petal=0;Petal<6;++Petal)
            {
                const double Angle=A+Petal*PI/3;const FVector D(FMath::Cos(Angle),FMath::Sin(Angle),0),Side(-D.Y,D.X,0);
                Petals.Add({C,C+D*Radius*.7-Side*Radius*.32,C+D*Radius+FVector(0,0,1.5),C+D*Radius*.7+Side*Radius*.32});
            }
            Gold.Add({C+FVector(-2,-2,1),C+FVector(2,-2,1),C+FVector(2,2,1),C+FVector(-2,2,1)});
            ++Count;
        }
    }
    RavenSurface(this,White,TEXT("FlowerWhite"),false);RavenSurface(this,Gold,TEXT("FlowerGold"),false);
    RavenSurface(this,Purple,TEXT("FlowerPurple"),false);RavenSurface(this,Stems,TEXT("FlowerStem"),false);
    // Meadow herbs: broadleaf tufts and ferns mixed into the flower colonies —
    // more meadow species than the managed sward alone, all wind-swayed.
    auto PlantHerb=[this](UHierarchicalInstancedStaticMeshComponent* G,double X,double Y,double H,double Yaw)
    {
        if(!G->GetStaticMesh()) return;
        const FBoxSphereBounds B=G->GetStaticMesh()->GetBounds();
        const double S=H/FMath::Max(B.BoxExtent.Z*2,1.);
        const FVector Offset(-B.Origin.X,-B.Origin.Y,-B.Origin.Z+B.BoxExtent.Z);
        G->AddInstance(FTransform(FRotator(0,Yaw,0),FVector(X,Y,GroundHeight(X,Y)-1)+FRotator(0,Yaw,0).RotateVector(Offset*S),FVector(S)));
    };
    auto* HerbTuft=Group(TEXT("/Game/Nature/SM_Grass1"),TEXT("/Game/Nature/M_grass_medium_01_Foliage"),false,16000);
    auto* HerbFern=Group(TEXT("/Game/Nature/SM_Fern0"),TEXT(""),false,14000);
    auto* HerbCreep=Group(TEXT("/Game/Nature/periwinkle_plant/periwinkle_plant/StaticMeshes/periwinkle_plant_01_LOD0"),TEXT("/Game/Nature/M_CampusPeriwinkle"),false,12000);
    // Tall-grass stands and the two colony species (procedural assets from
    // create_meadow_species.py). PlantHerb silently skips groups whose mesh
    // has not been generated yet.
    auto* HerbTall=Group(TEXT("/Game/Nature/grass_medium_01/StaticMeshes/grass_medium_01_tall_a_LOD0"),TEXT("/Game/Nature/M_grass_medium_01_Foliage"),false,16000);
    auto* HerbTall2=Group(TEXT("/Game/Nature/grass_medium_01/StaticMeshes/grass_medium_01_tall_b_LOD0"),TEXT("/Game/Nature/M_grass_medium_01_Foliage"),false,16000);
    auto* HerbWheat=Group(TEXT("/Game/Ravenstonefield/Meshes/SM_Wheat"),TEXT("/Game/Ravenstonefield/Materials/M_Wheat"),false,16000);
    auto* HerbNettle=Group(TEXT("/Game/Ravenstonefield/Meshes/SM_Nettle"),TEXT("/Game/Ravenstonefield/Materials/M_Nettle"),false,16000);
    FRandomStream H(261011); int32 Herbs=0;
    for(int I=0;I<26000;++I)
    {
        const double X=H.FRandRange(-17500,36000),Y=H.FRandRange(-11500,14500);
        if(IsWater(X,Y)||FMath::Abs(X-18500)<3000||FMath::Abs(X-FootpathX(Y))<175||(X>-62000&&X<47000&&FMath::Abs(Y-RiverWalkY(X))<220))continue;
        if(FVector2D(X+14300,Y+14400).Size()<4400||(X>-1700&&X<14200&&FMath::Abs(Y)<750))continue;
        if(Y>RiverCentre(X/100)*100-RiverWidth(X/100)*100-250)continue;
        const double Patch=.5+.5*FMath::PerlinNoise2D(FVector2D(X*.00065,Y*.00065));
        if(H.FRand()>FMath::Pow(Patch,2)*1.35)continue;
        const double Face=.5+.5*FMath::PerlinNoise2D(FVector2D(X*.00021+37,Y*.00021-19));
        const int32 Kind=H.RandHelper(10);
        if(Face>.66)              // nettle country: dark serrated colonies
        {
            if(Kind<6)        PlantHerb(HerbNettle,X,Y,H.FRandRange(45,90),H.FRandRange(0,360));
            else if(Kind<8)   PlantHerb(HerbTuft,X,Y,H.FRandRange(24,52),H.FRandRange(0,360));
            else if(Kind<9)   PlantHerb(HerbFern,X,Y,H.FRandRange(40,80),H.FRandRange(0,360));
            else              PlantHerb(HerbCreep,X,Y,H.FRandRange(9,16),H.FRandRange(0,360));
        }
        else if(Face<.34)         // wheat country: golden stands over tall grass
        {
            if(Kind<5)        PlantHerb(HerbWheat,X,Y,H.FRandRange(50,95),H.FRandRange(0,360));
            else if(Kind<8)   PlantHerb(Kind<7?HerbTall:HerbTall2,X,Y,H.FRandRange(45,80),H.FRandRange(0,360));
            else if(Kind<9)   PlantHerb(HerbFern,X,Y,H.FRandRange(40,80),H.FRandRange(0,360));
            else              PlantHerb(HerbTuft,X,Y,H.FRandRange(24,52),H.FRandRange(0,360));
        }
        else                      // flower country: grass carpet with few ferns
        {
            if(Kind<1)        PlantHerb(HerbFern,X,Y,H.FRandRange(40,80),H.FRandRange(0,360));
            else if(Kind<6)   PlantHerb(HerbTuft,X,Y,H.FRandRange(24,52),H.FRandRange(0,360));
            else              PlantHerb(HerbCreep,X,Y,H.FRandRange(9,16),H.FRandRange(0,360));
        }
        ++Herbs;
    }
    UE_LOG(LogTemp,Display,TEXT("RavenMeadowHerbs herbs=%d; face-driven colonies: nettle/wheat/tall-grass/flowers, ferns thinned"),Herbs);
    UE_LOG(LogTemp,Display,TEXT("RavenMeadowDetails flowers=%d; forest-to-river footpath; continuous green turf"),Count);
}