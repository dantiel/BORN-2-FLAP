#include "Water/Born2FlapSurf.h"
#include "Water/Born2FlapWaterDirector.h"
#include "Water/Born2FlapFluidWater.h"
#include "Game/Born2FlapGameMode.h"
#include "ProceduralMeshComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Camera/PlayerCameraManager.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "RHI.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Rendering/Born2FlapGraphics.h"

namespace
{
    // Aperiodic foam turbulence: seven octaves of incommensurate product-sines
    // over world coordinates, animated in time. Kept on the CPU ONLY for the
    // five spray anchors; the full per-vertex field now lives in the material
    // WorldPositionOffset HLSL (finish_weather_assets.py). Returns ~[-1,1].
    inline double FoamTurb(double X, double Y, double T, double Seed, double BuildUp)
    {
        return 0.40*FMath::Sin(X*0.008+Seed*1.3+T*0.6)*FMath::Sin(Y*0.018+Seed*2.7-T*0.5)
             + 0.29*FMath::Sin(X*0.016+Seed*3.1-T*0.9)*FMath::Sin(Y*0.031+Seed*4.2+T*0.7)
             + BuildUp*0.15*FMath::Sin(X*0.027+Seed*5.3+T*1.3)*FMath::Sin(Y*0.047+Seed*6.1-T*1.1)
             + BuildUp*0.09*FMath::Sin(X*0.043+Seed*7.7-T*1.8)*FMath::Sin(Y*0.073+Seed*8.3+T*1.6)
             + BuildUp*0.06*FMath::Sin(X*0.067+Seed*9.1-T*2.3)*FMath::Sin(Y*0.111+Seed*10.7+T*2.0)
             + BuildUp*0.045*FMath::Sin(X*0.055+Seed*11.3+T*3.0)*FMath::Sin(Y*0.092+Seed*12.7-T*2.6)
             + BuildUp*0.035*FMath::Sin(X*0.083+Seed*13.9-T*3.6)*FMath::Sin(Y*0.143+Seed*14.5+T*3.1);
    }

    // Static per-vertex hash baked ONCE into vertex-colour B at mesh build time,
    // so the fine boiling grain shimmers in place instead of swimming with the
    // camera (the mesh is static; only the actor moves).
    inline double VHash(int32 I, int32 J, int32 Kind, int32 Wave)
    {
        const double V=FMath::Sin(double(I)*127.1+double(J)*311.7+double(Kind)*74.7+double(Wave)*13.1)*43758.5453;
        return 2.0*(V-FMath::Floor(V))-1.0;
    }
}

ABorn2FlapSurf::ABorn2FlapSurf()
{
    PrimaryActorTick.bCanEverTick=true;
    Mesh=CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("BreakingSurf"));
    RootComponent=Mesh;
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCastShadow(false);
    // Water precedes translucent bird membranes; it must not paint over them.
    Mesh->TranslucencySortPriority=-10;
    // Nine spray anchors (camera column ± 88 m at 22 m spacing): the visible
    // Nine spray anchors (camera column ± 88 m at 22 m spacing): the visible
    // strip reads as one continuous foam/water spray field that follows the
    // fractal crest fingers instead of a few pinned puffs.
    for (int32 I=0; I<9; ++I)
    {
        auto* S=CreateDefaultSubobject<UNiagaraComponent>(*FString::Printf(TEXT("SurfSprayFX%d"),I));
        S->SetupAttachment(RootComponent);
        S->SetAutoActivate(false);
        S->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        S->SetCastShadow(false);
        SprayFX.Add(S);
        auto* W=CreateDefaultSubobject<UNiagaraComponent>(*FString::Printf(TEXT("SurfWaterSprayFX%d"),I));
        W->SetupAttachment(RootComponent);
        W->SetAutoActivate(false);
        W->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        W->SetCastShadow(false);
        WaterSprayFX.Add(W);
        auto* F=CreateDefaultSubobject<UNiagaraComponent>(*FString::Printf(TEXT("SurfFoamFX%d"),I));
        F->SetupAttachment(RootComponent);
        F->SetAutoActivate(false);
        F->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        F->SetCastShadow(false);
        FoamFX.Add(F);
    }
    MistFX=CreateDefaultSubobject<UNiagaraComponent>(TEXT("SurfMistFX"));
    MistFX->SetupAttachment(RootComponent);
    MistFX->SetAutoActivate(false);
    MistFX->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    MistFX->SetCastShadow(false);
}

void ABorn2FlapSurf::BeginPlay()
{
    Super::BeginPlay();
    // Guard against a missing/broken surf material: a null slot would make the
    // procedural foam mesh render with Unreal's default checkered material.
    if (UMaterialInterface* SurfMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Weather/M_BreakingSurf")))
    {
        SurfMID = UMaterialInstanceDynamic::Create(SurfMat, this);
        Mesh->SetMaterial(0, SurfMID);
    }
    else
    {
        Mesh->SetVisibility(false);
    }
    // Surf spray: NS_SurfSpray is an upward-arcing foam burst authored by the
    // NiagaraBuilder commandlet. Missing asset → no spray, never a null renderer.
    if (auto* System = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Weather/NS_SurfSpray")))
    {
        // Set the asset but DO NOT activate here: Tick activates each anchor only
        // when a wave is actually breaking at it. Activating everything in BeginPlay
        // spawned orphan spray clouds at the actor origin (camera column, Y=0, Z=0)
        // that read as fixed "tornado" plumes far from any wave until the first break.
        for (auto FX : SprayFX) { FX->SetAsset(System); }
    }
    else
    {
        for (auto FX : SprayFX) FX->SetVisibility(false);
    }
    // Water-coloured face spray: NS_SurfSprayWater throws teal droplets ahead
    // of the lip — the still-liquid part of the breaking wave.
    if (auto* System = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Weather/NS_SurfSprayWater")))
    {
        for (auto FX : WaterSprayFX) { FX->SetAsset(System); }
    }
    else
    {
        for (auto FX : WaterSprayFX) FX->SetVisibility(false);
    }
    // Surf mist: NS_SurfMist is a slow, soft white haze that sits over the wash.
    if (auto* Mist = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Weather/NS_SurfMist")))
    {
        MistFX->SetAsset(Mist);
    }
    else
    {
        MistFX->SetVisibility(false);
    }
    // Surf foam: NS_SurfFoam is the secondary aerated-foam layer — a flat white
    // wash ON the water surface that lingers after each breaking lip collapses.
    if (auto* Foam = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Weather/NS_SurfFoam")))
    {
        for (auto FX : FoamFX) { FX->SetAsset(Foam); }
    }
    else
    {
        for (auto FX : FoamFX) FX->SetVisibility(false);
    }

    BuildRockTexture();
    // Initial mesh at HIGH detail; BuildSurfMesh re-runs only if the quality
    // tier changes (rare). The GPU displaces everything from here on.
    BuildSurfMesh(440, 38, 3);
}

void ABorn2FlapSurf::BuildSurfMesh(int32 NX, int32 NY, int32 Waves)
{
    BuiltNX=NX; BuiltNY=NY; BuiltWaves=Waves;
    const double ColDx=22000.0/double(NX);
    TArray<FVector> Vertices;
    TArray<int32> Triangles;
    TArray<FVector> Normals;
    TArray<FVector2D> UV;
    TArray<FLinearColor> Colors;
    const int32 NSections=Waves*2;
    const int32 Stride=(NX+1)*(NY+1);
    Vertices.Reserve(NSections*Stride);
    Normals.Reserve(NSections*Stride);
    UV.Reserve(NSections*Stride);
    Colors.Reserve(NSections*Stride);
    // Flat rest pose in local space (X spans the strip, Y=Z=0). The WPO moves
    // each vertex to its world position, so local positions only need to be a
    // regular grid covering the camera column.
    for(int Section=0;Section<NSections;++Section)
    {
        const int32 Kind=Section&1;   // even=curl(0), odd=wash(1)
        const int32 Wave=Section>>1;  // 0..Waves-1
        for(int I=0;I<=NX;++I)
        {
            const double LX=-11000.0+I*ColDx;
            const double EdgeSoft=FMath::SmoothStep(0.,30.,double(FMath::Min(I,NX-I)));
            const double EdgeFade=EdgeSoft*EdgeSoft*(3.-2.*EdgeSoft);
            for(int J=0;J<=NY;++J)
            {
                const double V=double(J)/NY;
                const double Shimmer=VHash(I,J,Kind,Wave);
                const float Shimmer01=float((Shimmer+1.0)*0.5);
                Vertices.Add(FVector(float(LX),0.f,0.f));
                Normals.Add(FVector(0.f,0.f,1.f));
                // U is unused; V is the cross-shore coordinate the WPO consumes.
                UV.Add(FVector2D(float(I)/NX,float(V)));
                // R = Kind, G = Wave/2 (0..1), B = Shimmer (0..1), A = EdgeFade.
                Colors.Add(FLinearColor(float(Kind),float(Wave)*0.5f,Shimmer01,float(EdgeFade)));
            }
        }
    }
    Triangles.Reserve(NSections*NX*NY*6);
    for(int Section=0;Section<NSections;++Section)
    for(int I=0;I<NX;++I) for(int J=0;J<NY;++J)
    {
        const int A=Section*Stride+I*(NY+1)+J,B=A+NY+1;
        Triangles.Append({A,B,A+1,A+1,B,B+1});
    }
    // Ghost vertices: unreferenced by any triangle, added only so the section's
    // local bounds (UpdateLocalBounds reads EVERY vertex in the buffer, not just
    // triangulated ones) cover the WPO-displaced strip — Y≈[7000,19000],
    // Z≈[-3000,4000] — instead of the flat rest sheet (Y=Z=0). Without these,
    // UpdateBounds() re-derives a flat-sheet box every frame (SetActorLocation
    // marks the transform dirty) and the frustum culls the waves the moment the
    // camera looks straight at them, leaving them visible only in peripheral view.
    const FVector BMin(-12000.f, 7000.f, -3000.f), BMax(12000.f, 19000.f, 4000.f);
    for (int32 C=0; C<8; ++C)
    {
        Vertices.Add(FVector((C&1)?BMax.X:BMin.X, (C&2)?BMax.Y:BMin.Y, (C&4)?BMax.Z:BMin.Z));
        Normals.Add(FVector(0.f,0.f,1.f));
        UV.Add(FVector2D(0.f,0.f));
        Colors.Add(FLinearColor(0.f,0.f,0.f,0.f));
    }
    Mesh->ClearAllMeshSections();
    Mesh->CreateMeshSection_LinearColor(0,Vertices,Triangles,Normals,UV,Colors,{},false);
}

void ABorn2FlapSurf::BuildRockTexture()
{
    RockTex=nullptr;
    const auto* Director=AShiomoriWaterDirector::Get(GetWorld());
    const int32 Width=64;
    RockTex=UTexture2D::CreateTransient(Width,1,PF_A32B32G32R32F);
    if(!RockTex) return;
    RockTex->Filter=TextureFilter::TF_Nearest;
    RockTex->SRGB=false;
    RockTex->AddressX=TextureAddress::TA_Clamp;
    RockTex->AddressY=TextureAddress::TA_Clamp;
    const TArray<AShiomoriWaterDirector::FRockInfo>* Rocks=Director ? &Director->GetRocks() : nullptr;
    const int32 Count=Rocks ? FMath::Min(Rocks->Num(),Width) : 0;
    FTexture2DMipMap& Mip=RockTex->GetPlatformData()->Mips[0];
    void* Data=Mip.BulkData.Lock(LOCK_READ_WRITE);
    FMemory::Memzero(Data,Width*1*sizeof(FLinearColor));
    if(Data)
    {
        FLinearColor* Pixels=static_cast<FLinearColor*>(Data);
        for(int32 I=0;I<Count;++I)
        {
            const auto& R=(*Rocks)[I];
            // R = world X, G = ShoreDist, B = Radius, A = TopZ.
            Pixels[I]=FLinearColor(float(R.X),float(R.ShoreDist),float(R.Radius),float(R.TopZ));
        }
        Mip.BulkData.Unlock();
    }
    RockTex->UpdateResource();
    if(SurfMID)
    {
        SurfMID->SetTextureParameterValue(TEXT("SurfRockTex"),RockTex);
        SurfMID->SetScalarParameterValue(TEXT("SurfRockCount"),float(Count));
    }
}

void ABorn2FlapSurf::Tick(float Dt)
{
    Super::Tick(Dt);
    // Master WaveSim checkbox: when off, silence the whole breaking-surf layer
    // (WPO mesh + spray/foam/mist emitters) so the scene has neither the strip
    // nor orphan particles. Cheap + idempotent; the sim resumes cleanly on the
    // next tick once the toggle is back on.
    if (!Born2FlapGraphics::GetWaveSim())
    {
        if (Mesh) Mesh->SetVisibility(false);
        for (auto FX : SprayFX)   if (FX) FX->Deactivate();
        for (auto FX : WaterSprayFX) if (FX) FX->Deactivate();
        for (auto FX : FoamFX)    if (FX) FX->Deactivate();
        if (MistFX) MistFX->Deactivate();
        if (FxOn.Num() == 28) FxOn.Init(false, 28);
        return;
    }
    if (Mesh) Mesh->SetVisibility(true);
    const auto* Camera=UGameplayStatics::GetPlayerCameraManager(this,0);
    if(!Camera) return;
    const FVector Cam=Camera->GetCameraLocation();
    const double CX=Cam.X;
    // Reposition the whole strip to the camera column. The WPO reads absolute
    // world X from the mesh's transformed position, so the wave field follows
    // the camera with no per-frame mesh rebuild. Only move when the column
    // actually changed — a per-frame SetActorLocation re-dirties the render
    // transform and re-derives bounds for no reason.
    if (!bHasCX || !FMath::IsNearlyEqual(CX, LastCX, 1.0))
    {
        bHasCX = true;
        LastCX = CX;
        SetActorLocation(FVector(float(CX),0.f,0.f));
    }

    auto* GM=Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode());
    if (!CachedDirector)
        CachedDirector = AShiomoriWaterDirector::Get(GetWorld());
    auto* Director = CachedDirector.Get();
    const double Strength=Director ? Director->GetParameters().ShoreBreakIntensity : 1.;
    const float SprayAmount=Born2FlapGraphics::GetSurfSpray();
    const double Time=GetWorld()->GetTimeSeconds();

    // Quality tier can change the mesh resolution; rebuild only on change.
    const int32 Detail=Born2FlapGraphics::GetSurfDetail();
    int32 NX, NY, Waves;
    if (Detail<=0)      { NX=220; NY=20; Waves=2; }
    else if (Detail==1) { NX=330; NY=26; Waves=3; }
    else                { NX=880; NY=38; Waves=3; }
    if (BuiltNX!=NX || BuiltNY!=NY || BuiltWaves!=Waves)
        BuildSurfMesh(NX,NY,Waves);

    // Rock spray: exactly one burst per crest passage per rock (rising-edge
    // hysteresis). The GPU draws the rock shatter; the CPU only detects the
    // impact for the pooled Niagara burst.
    if (Director)
    {
        const TArray<AShiomoriWaterDirector::FRockInfo>& Rocks=Director->GetRocks();
        if (RockLastPass.Num()!=Rocks.Num()) RockLastPass.SetNumZeroed(Rocks.Num());
        for (int32 RI=0;RI<Rocks.Num();++RI)
        {
            const auto& R=Rocks[RI];
            if (R.ShoreDist < -400. || R.ShoreDist > 6200.) continue;
            double Pass=0.;
            for (int W=0;W<Waves;++W)
            {
                const double DF=Born2FlapSurf::Front(R.X,Time,W)-R.ShoreDist;
                const double SigY=95.+R.Radius*.7;
                Pass=FMath::Max(Pass,FMath::Exp(-(DF*DF)/(2.*SigY*SigY)));
            }
            if (Pass>0.45f && RockLastPass[RI]<=0.45f)
                Director->BurstRockSpray(RI);
            RockLastPass[RI]=Pass;
        }
    }

    // Keep the Gerstner-connected curling mesh. Desktop fluid provides the
    // secondary foam and spray instead of the old fixed shoreline anchors.
    // Cache the world-iterating presence check so it doesn't run every frame.
    FluidCheckTimer -= Dt;
    if (FluidCheckTimer <= 0.f)
    {
        bCachedFluidFoam = ABorn2FlapFluidWater::HasActiveSurface(GetWorld());
        FluidCheckTimer = 0.5f;
    }
    const bool bFluidFoam = bCachedFluidFoam;
    if(SurfMID) SurfMID->SetScalarParameterValue(TEXT("FluidFoamEnabled"),bFluidFoam?1.f:0.f);
    if(bFluidFoam)
    {
        for(auto FX:SprayFX) if(FX) FX->Deactivate();
        for(auto FX:WaterSprayFX) if(FX) FX->Deactivate();
        for(auto FX:FoamFX) if(FX) FX->Deactivate();
        if(MistFX) MistFX->Deactivate();
        return;
    }

    // Spray anchors: camera column + flanks at ±45/90 m, positioned ON the
    // visibly ragged lip (jag + claw offset) at the crest tip, and gated so
    // spray only runs where a wave is actually breaking.
    const double AnchorDx[9]={0.,-2200.,2200.,-4400.,4400.,-6600.,6600.,-8800.,8800.};
    const int32 NAnchors=SprayAmount<=0.001f?0:(SprayAmount<0.34f?2:(SprayAmount<0.67f?5:9));
    if (FxOn.Num()!=28) FxOn.Init(false,28);
    for (int32 A=0;A<9;++A)
    {
        const bool bWantOn=A<NAnchors;
        const double AX=CX+AnchorDx[A];
        int32 BestWave=0; double BestDist=1e9;
        for (int W=0;W<Waves;++W)
        {
            const double D=FMath::Abs(Born2FlapSurf::Front(AX,Time,W)-250.);
            if (D<BestDist) { BestDist=D; BestWave=W; }
        }
        const double Front=Born2FlapSurf::Front(AX,Time,BestWave);
        const double Shore=Born2FlapSurf::Shore(AX);
        const double Growth=(1.-FMath::SmoothStep(3400.,6100.,Front));
        const double Collapse=FMath::SmoothStep(-400.,1100.,Front);
        const double BuildUp=FMath::SmoothStep(2400.,300.,Front);
        const double Curl=(1.-FMath::SmoothStep(1600.,3000.,Front))*Collapse;
        const double Jag=BuildUp*
            (0.52*FMath::Sin(AX*.031+BestWave*5.1+Time*1.7)*FMath::Sin(AX*.059-BestWave*2.3-Time*1.4)
           + 0.32*FMath::Sin(AX*.083+BestWave*1.7+Time*2.6)*FMath::Sin(AX*.137-BestWave*4.4-Time*2.1)
           + 0.16*FMath::Sin(AX*.149-BestWave*2.9+Time*3.3)*FMath::Sin(AX*.241+BestWave*5.6-Time*2.8));
        const double Claw=0.50*FMath::Sin(AX*.023+BestWave*1.9+Time*.85)*FMath::Sin(AX*.051-BestWave*3.5-Time*1.4)
                        + 0.30*FMath::Sin(AX*.067+BestWave*2.7+Time*1.6)*FMath::Sin(AX*.121-BestWave*4.9-Time*2.1)
                        + 0.20*FMath::Sin(AX*.137+BestWave*5.3-Time*2.6)*FMath::Sin(AX*.211+BestWave*1.2+Time*3.0);
        const double Turb=FoamTurb(AX,Shore+Front,Time,BestWave*3.7,BuildUp);
        const double CrestNoise=0.45*FMath::Sin(AX*.0063+BestWave*2.4+Time*.4)*FMath::Sin(AX*.0117-BestWave*1.7+Time*.6)
                              + 0.32*FMath::Sin(AX*.0171+BestWave*.9-Time*.5)*FMath::Sin(AX*.0297+BestWave*3.3+Time*.8)
                              + 0.24*FMath::Sin(AX*.039+BestWave*4.1+Time*1.1)*FMath::Sin(AX*.071-BestWave*2.2-Time*1.3);
        const double H=(100.+(30.+60.*BuildUp)*CrestNoise+22.*Turb)*Growth*Collapse*Strength;
        const double BGate=Growth*FMath::SmoothStep(900.,200.,Front);
        const double LipOff=240.*Jag+120.*BuildUp*Curl*Claw;
        const double LipY=Shore+Front+LipOff;
        // Spray only where a wave is genuinely breaking: inside the shore zone
        // (BGate), already built up (BuildUp) AND tall enough to throw a visible
        // crest (H). Small ripples wash ashore without a spray plume.
        // Relaxed gate: fire foam/spray across the WHOLE breaking zone (not just
        // the rare fingers where the fractal noise peaks above 18 cm). Small
        // ripples still skip the plume; breaking crests always throw one.
        const bool bBreaking=bWantOn && BGate>0.04 && BuildUp>0.05 && H>6.0;
        // Per-anchor spray size: bigger, harder-breaking crest fingers throw
        // visibly more spray (the fractal Kanagawa claw scaling). Floor raised so
        // even a modest break throws a clearly-visible foam patch.
        const float SprayScale=FMath::Clamp(1.0f+float(FMath::Max(0.0,H))*0.012f, 1.0f, 3.4f);
        if (A<SprayFX.Num() && SprayFX[A] && SprayFX[A]->GetAsset())
        {
            if (bBreaking)
            {
                const double SprayZ=(Director ? FMath::Max(Director->GetWaterHeightAt(AX,LipY), Director->GetOceanLevel()) : -50.)+FMath::Max(45.,H*0.9);
                SprayFX[A]->SetWorldLocation(FVector(AX,LipY,SprayZ));
                SprayFX[A]->SetWorldScale3D(FVector(SprayScale));
                if (!FxOn[A]) { SprayFX[A]->Activate(true); FxOn[A]=true; }
            }
            else if (FxOn[A]) { SprayFX[A]->Deactivate(); FxOn[A]=false; }
        }
        if (A<WaterSprayFX.Num() && WaterSprayFX[A] && WaterSprayFX[A]->GetAsset())
        {
            if (bBreaking)
            {
                const double FaceY=LipY+300.;
                const double FaceZ=(Director ? FMath::Max(Director->GetWaterHeightAt(AX,FaceY), Director->GetOceanLevel()) : -50.)+FMath::Max(35.,H*0.35);
                WaterSprayFX[A]->SetWorldLocation(FVector(AX,FaceY,FaceZ));
                WaterSprayFX[A]->SetWorldScale3D(FVector(SprayScale));
                if (!FxOn[9+A]) { WaterSprayFX[A]->Activate(true); FxOn[9+A]=true; }
            }
            else if (FxOn[9+A]) { WaterSprayFX[A]->Deactivate(); FxOn[9+A]=false; }
        }
        if (A<FoamFX.Num() && FoamFX[A] && FoamFX[A]->GetAsset())
        {
            if (bBreaking)
            {
                // Foam is the white wash ON the water at the crest. It spawns a
                // short distance ABOVE the analytic water level so the desktop
                // fluid-sim surface (its own heightfield) never buries it — the
                // additive patch reads as foam riding the surface, not a detached
                // cloud. Scale with crest height: bigger breaks foam wider.
                const double FoamY=LipY+40.;
                const double FoamZ=(Director ? Director->GetWaterHeightAt(AX,FoamY) : -50.)+3.;
                FoamFX[A]->SetWorldLocation(FVector(AX,FoamY,FoamZ));
                FoamFX[A]->SetWorldScale3D(FVector(SprayScale));
                if (!FxOn[19+A]) { FoamFX[A]->Activate(true); FxOn[19+A]=true; }
            }
            else if (FxOn[19+A]) { FoamFX[A]->Deactivate(); FxOn[19+A]=false; }
        }
    }
    if (MistFX && MistFX->GetAsset())
    {
        const bool bMistOn=SprayAmount>0.4f;
        if (bMistOn)
        {
            if (!FxOn[18]) { MistFX->Activate(true); FxOn[18]=true; }
            const double MistY=Born2FlapSurf::Shore(CX)+150.;
            const double MistZ=(Director ? Director->GetOceanLevel() : -50.)+40.;
            MistFX->SetWorldLocation(FVector(CX,MistY,MistZ));
        }
        else if (FxOn[18]) { MistFX->Deactivate(); FxOn[18]=false; }
    }


}

bool ABorn2FlapSurf::ValidateGeometry() const
{
    return Mesh && Mesh->GetNumSections()>0 && SurfMID != nullptr;
}