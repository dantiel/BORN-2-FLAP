#include "World/Born2FlapWindLeaves.h"

#include "World/Born2FlapWind.h"
#include "Game/Born2FlapGameMode.h"

namespace {
FVector WeatherWind(const AActor* Actor,const FVector& P,double Time)
{
    const auto* GM=Cast<ABorn2FlapGameMode>(Actor->GetWorld()->GetAuthGameMode());
    return GM ? GM->WindAt(P,Time) : Born2FlapWind::Sample(P,Time);
}
FVector WeatherWindLite(const AActor* Actor,const FVector& P,double Time)
{
    const auto* GM=Cast<ABorn2FlapGameMode>(Actor->GetWorld()->GetAuthGameMode());
    return GM ? GM->WindAtLite(P,Time) : Born2FlapWind::Sample(P,Time);
}
// Distance-graded wind sampling for the thousands of foliage/insect instances.
// They only ever read the CHEAP WindLite field (base wind + gust) — the full
// flight-fidelity field (windward lift, lee draft, Kármán street, wave coupling,
// occlusion) is O(sampler) work that only the bird and the wind-line debug view
// need. Distance controls the sampling cadence instead: near instances update
// every frame (accurate motion), far instances re-sample on a slow cadence (the
// field is spatially low-frequency, so a cached value reads as smooth drift).
// Returns m/s (call sites scale to cm/s where needed).
FVector WindLOD(const AActor* Actor,const FVector& Pos,const FVector& Cam,double Time,FVector& Cache,double& NextSample)
{
    if (Time >= NextSample)
    {
        const double D = Cam.IsZero() ? 0.0 : FVector::Dist(Pos, Cam);
        const double Interval = D < 6000.0 ? 0.0 : FMath::Lerp(0.10, 0.30, FMath::Clamp((D - 6000.0) / 8000.0, 0.0, 1.0));
        NextSample = Time + Interval;
        Cache = WeatherWindLite(Actor, Pos, Time);
    }
    return Cache;
}
}

#include "World/Born2FlapValley.h"

namespace {
// Level-aware ground: the coast and the valley have different terrain. The
// game mode dispatches to the correct profile (Born2FlapBay::Height on the
// coast, ABorn2FlapValley::GroundHeight on the valley); sampling the valley
// directly leaves coast-side blades/leaves anchored at the wrong altitude.
double WeatherGround(const AActor* Actor, double X, double Y)
{
    const auto* GM = Cast<ABorn2FlapGameMode>(Actor->GetWorld()->GetAuthGameMode());
    return GM ? GM->GroundHeight(X, Y) : ABorn2FlapValley::GroundHeight(X, Y);
}
}

namespace {
// Billboard a +Z-facing plane toward the camera so soft grain sprites always
// face the viewer — the Niagara-sprite look without a Niagara renderer. The
// radial sprite is rotation-invariant, so the arbitrary roll from MakeFromZ is
// irrelevant.
FRotator GrainBillboard(const FVector& Pos, const FVector& Cam)
{
    FVector Dir = Cam - Pos;
    if (Dir.IsNearlyZero()) { Dir = FVector::ForwardVector; }
    Dir.Normalize();
    return FRotationMatrix::MakeFromZ(Dir).Rotator();
}
}

#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "EngineUtils.h"
#include "UObject/UObjectIterator.h"
#include "GameFramework/Pawn.h"
#include "Kismet/GameplayStatics.h"
#include "Camera/PlayerCameraManager.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "Rendering/Born2FlapGraphics.h"

ABorn2FlapWindLeaves::ABorn2FlapWindLeaves()
{
    PrimaryActorTick.bCanEverTick = true;
    RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("WindLeavesRoot"));

    Leaves = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Leaves"));
    Leaves->SetupAttachment(RootComponent);
    Leaves->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Leaves->SetMobility(EComponentMobility::Movable);
    Leaves->SetCastShadow(false);

    Leaves2 = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Leaves2"));
    Leaves2->SetupAttachment(RootComponent);
    Leaves2->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Leaves2->SetMobility(EComponentMobility::Movable);
    Leaves2->SetCastShadow(false);

    Samaras = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Samaras"));
    Samaras->SetupAttachment(RootComponent);
    Samaras->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Samaras->SetMobility(EComponentMobility::Movable);
    Samaras->SetCastShadow(false);

    Seeds = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Seeds"));
    Seeds->SetupAttachment(RootComponent);
    Seeds->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Seeds->SetMobility(EComponentMobility::Movable);
    Seeds->SetCastShadow(false);

    Petals = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Petals"));
    Petals->SetupAttachment(RootComponent);
    Petals->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Petals->SetMobility(EComponentMobility::Movable);
    Petals->SetCastShadow(false);

    Blades = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Blades"));
    Blades->SetupAttachment(RootComponent);
    Blades->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Blades->SetMobility(EComponentMobility::Movable);
    Blades->SetCastShadow(false);

    Dust = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("Dust"));
    Dust->SetupAttachment(RootComponent);
    Dust->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Dust->SetMobility(EComponentMobility::Movable);
    Dust->SetCastShadow(false);

    DustFX = CreateDefaultSubobject<UNiagaraComponent>(TEXT("DustFX"));
    DustFX->SetupAttachment(RootComponent);
    DustFX->SetAutoActivate(false);
    DustFX->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    DustFX->SetCastShadow(false);
    SandBurstFX = CreateDefaultSubobject<UNiagaraComponent>(TEXT("SandBurstFX"));
    SandBurstFX->SetupAttachment(RootComponent);
    SandBurstFX->SetAutoActivate(false);
    SandBurstFX->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SandBurstFX->SetCastShadow(false);
    DuneGustFX = CreateDefaultSubobject<UNiagaraComponent>(TEXT("DuneGustFX"));
    DuneGustFX->SetupAttachment(RootComponent);
    DuneGustFX->SetAutoActivate(false);
    DuneGustFX->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    DuneGustFX->SetCastShadow(false);
}

void ABorn2FlapWindLeaves::BeginPlay()
{
    Super::BeginPlay();

    // Level-aware foliage: each world sheds its own leaf type. The valley drops
    // broad autumn leaves; the coast mixes a heart leaf with dried grass; the
    // desert strips to dried blades; the aether keeps glowing petals aloft.
    FString LevelId = TEXT("Training");
    if (const auto* GM = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
        LevelId = GM->GetLevelId();
    bDesert = (LevelId == TEXT("Yunsha"));

    // Individual wind-borne particles (built by create_wind_particles.py).
    // Each is a single element — leaf, maple samara, linden bract, cherry petal
    // — not a clump, so the wind reads as a flurry of separate objects. Falls
    // back to the older /Game/Nature meshes so older worlds still shed.
    UStaticMesh* LeafMesh   = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Nature/Wind/SM_WindLeaf0"));
    UStaticMesh* LeafMesh2  = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Nature/Wind/SM_WindLeaf1"));
    UStaticMesh* SamaraMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Nature/Wind/SM_WindSamara"));
    UStaticMesh* SeedMesh   = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Nature/Wind/SM_WindLinden"));
    UStaticMesh* PetalMesh  = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Nature/Wind/SM_WindPetal"));
    if (!LeafMesh)   LeafMesh   = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Nature/SM_Leaf0"));
    if (!LeafMesh2)  LeafMesh2  = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Nature/SM_Leaf1"));
    if (!LeafMesh2)  LeafMesh2  = LeafMesh;
    if (!SamaraMesh) SamaraMesh = LeafMesh;
    if (!SeedMesh)   SeedMesh   = LeafMesh2;
    if (!PetalMesh)  PetalMesh  = LeafMesh2;
    UStaticMesh* BladeMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Nature/SM_Grass1"));
    UStaticMesh* SpeckMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane"));
    Leaves->SetStaticMesh(LeafMesh);
    Leaves2->SetStaticMesh(LeafMesh2);
    Samaras->SetStaticMesh(SamaraMesh);
    Seeds->SetStaticMesh(SeedMesh);
    Petals->SetStaticMesh(PetalMesh);
    Blades->SetStaticMesh(BladeMesh);
    // Sand/dust motes are soft billboard sprites, not spheres: a camera-facing
    // plane with a radial-alpha material reads as a Niagara-style particle. The
    // leaf quad only remains as a fallback if the engine shape is absent.
    Dust->SetStaticMesh(SpeckMesh ? SpeckMesh : LeafMesh);
    // Soft grain sprite. Prefer M_SandSprite — a translucent unlit radial-alpha
    // sprite — so grains are soft round motes, not hard opaque balls. Falls back
    // to M_InsectSpeck (translucent tint) if the sand sprite hasn't been built.
    UMaterialInterface* SandMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Nature/Insects/M_SandSprite"));
    if (!SandMat)
        SandMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Nature/Insects/M_InsectSpeck"));
    if (SandMat)
    {
        if (UMaterialInstanceDynamic* MID = UMaterialInstanceDynamic::Create(SandMat, Dust))
        {
            MID->SetVectorParameterValue(TEXT("Color"), FLinearColor(0.98f, 0.95f, 0.88f));
            Dust->SetMaterial(0, MID);
        }
    }

    // GPU Niagara sand (High/Epic): thousands of fine grains instead of ~640 ISM
    // quads. The ISM Dust is hidden on this path; it stays the software fallback
    // on Low/Medium so the wind remains visible without Niagara.
    bNiagaraSand = Born2FlapGraphics::SupportsNiagara();
    if (bNiagaraSand)
    {
        // Ambient sand haze is a desert phenomenon; a coastal bay has surf
        // spray/foam, not a standing sandstorm (the "random sand particles"
        // reported at the Shiomori spawn). One-shot landing bursts still fire.
        if (bDesert)
        {
            if (auto* Ambient = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Weather/NS_Sand")))
            {
                DustFX->SetAsset(Ambient);
                DustFX->Activate(true);
            }
        }
        if (auto* Burst = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Weather/NS_SandBurst")))
        {
            SandBurstFX->SetAsset(Burst);
        }
        Dust->SetVisibility(false);
    }

    // Yunsha desert: occasionally a big rolling sand cloud sweeps over the dunes.
    if (bDesert)
    {
        if (bNiagaraSand)
        {
            if (auto* Gust = LoadObject<UNiagaraSystem>(nullptr, TEXT("/Game/Weather/NS_DuneGust")))
                DuneGustFX->SetAsset(Gust);
        }
        NextGustTime = (GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0) + 6.0;
    }

    if (!LeafMesh && !BladeMesh)
    {
        UE_LOG(LogTemp, Warning, TEXT("Born2FlapWindLeaves: no grass meshes found — wind invisible"));
        return;
    }

    ScanTrees();

    // Season abundance: autumn sheds a storm of leaves, winter strips the
    // canopy, spring is sparse and green. Resolved once from the level's
    // chosen season (a single hermetic knob, not a per-leaf setting).
    if (const auto* GM = Cast<ABorn2FlapGameMode>(GetWorld()->GetAuthGameMode()))
        Season = Born2FlapWeather::Season(GM->GetConditions().Season);

    FRandomStream R(120724);
    const FVector Cam = CameraLocation();
    LastCam = Cam;

    if (LeafMesh && LeafMesh2)
    {
        // A shuffled mix of debris kinds so the sky is a loose flurry of leaves,
        // samaras, linden bracts and petals — never one uniform sheet. The mix is
        // fixed and deterministic; the wind only reveals how much of it is aloft.
        TArray<uint8> Kinds;
        Kinds.SetNumUninitialized(MaxLeaves);
        int32 K = 0;
        const int32 NLeaf = 170, NLeaf2 = 130, NSamara = 90, NLinden = 70, NPetal = 60;
        for (int32 i = 0; i < NLeaf;   ++i) Kinds[K++] = (uint8)EWindDebris::Leaf;
        for (int32 i = 0; i < NLeaf2;  ++i) Kinds[K++] = (uint8)EWindDebris::Leaf2;
        for (int32 i = 0; i < NSamara; ++i) Kinds[K++] = (uint8)EWindDebris::Samara;
        for (int32 i = 0; i < NLinden; ++i) Kinds[K++] = (uint8)EWindDebris::Linden;
        for (int32 i = 0; i < NPetal;  ++i) Kinds[K++] = (uint8)EWindDebris::Petal;
        FRandomStream Shuffle(0xD157B0B);
        for (int32 i = MaxLeaves - 1; i > 0; --i)
        {
            const int32 j = Shuffle.RandRange(0, i);
            Swap(Kinds[i], Kinds[j]);
        }
        int32 CountPerComp[5] = {0, 0, 0, 0, 0};
        LeafPool.SetNum(MaxLeaves);
        for (int32 I = 0; I < MaxLeaves; ++I)
        {
            const uint8 Kind = Kinds[I];
            LeafPool[I] = SpawnAirborne(R, Cam, Kind);
            LeafPool[I].Kind = Kind;
            LeafPool[I].MeshIdx = Kind;
            LeafPool[I].InstanceIdx = CountPerComp[Kind]++;
            const FTransform T(LeafPool[I].Rot, LeafPool[I].Pos, FVector(LeafPool[I].Scale));
            ComponentFor(Kind)->AddInstance(T);
        }
    }
    if (BladeMesh)
    {
        BladePool.SetNum(MaxBlades);
        for (int32 I = 0; I < MaxBlades; ++I)
        {
            BladePool[I] = SpawnBlade(R, Cam);
            Blades->AddInstance(FTransform(BladePool[I].Base, BladePool[I].Anchor, FVector(BladePool[I].Scale)));
        }
    }
    if (LeafMesh)
    {
        DustPool.SetNum(MaxDust);
        for (int32 I = 0; I < MaxDust; ++I)
        {
            DustPool[I] = SpawnDust(R, Cam, Cam, false);
            Dust->AddInstance(FTransform(DustPool[I].Rot, DustPool[I].Pos, FVector(DustPool[I].Scale)));
        }
    }
    bInitialized = true;
}

void ABorn2FlapWindLeaves::ScanTrees()
{
    TreePositions.Reset();
    TreeHeights.Reset();

    const auto IsTreeMesh = [](const UStaticMesh* Mesh) -> bool
    {
        if (!Mesh) return false;
        const FString MeshName = Mesh->GetName();
        return MeshName.Contains(TEXT("Fir")) || MeshName.Contains(TEXT("Tree"))
            || MeshName.Contains(TEXT("Autumn")) || MeshName.Contains(TEXT("Deadwood"))
            || MeshName.Contains(TEXT("Jacaranda"));
    };
    const auto AddTree = [this](const FVector& Loc, const UStaticMesh* Mesh, const FVector& Scale)
    {
        const FBox B = Mesh->GetBounds().GetBox();
        const float H = (B.Max.Z - B.Min.Z) * Scale.Z;
        TreePositions.Add(Loc);
        TreeHeights.Add(FMath::Max(H, 60.0f));
    };

    // Individually placed tree actors.
    for (TActorIterator<AStaticMeshActor> It(GetWorld()); It; ++It)
    {
        UStaticMeshComponent* SMC = It->GetStaticMeshComponent();
        if (!SMC || !SMC->GetStaticMesh()) continue;
        if (!IsTreeMesh(SMC->GetStaticMesh())) continue;
        AddTree(It->GetActorLocation(), SMC->GetStaticMesh(), It->GetActorScale3D());
    }

    // Instanced woodland — the coast/valley trees are authored as ISM components
    // (PlantWoodland et al.), not as AStaticMeshActors. Without scanning these the
    // canopy list stays empty and leaves fall back to spawning in a camera-centred
    // ring, which reads as one rigid swarm glued to the pilot. Each instance is a
    // real canopy, so shed leaves actually burst from the groves.
    for (TObjectIterator<UInstancedStaticMeshComponent> It; It; ++It)
    {
        if (!It->IsValidLowLevel()) continue;
        if (It->GetWorld() != GetWorld()) continue;
        if (!IsTreeMesh(It->GetStaticMesh())) continue;
        const int32 Count = It->GetInstanceCount();
        for (int32 I = 0; I < Count; ++I)
        {
            FTransform T;
            if (!It->GetInstanceTransform(I, T, true)) continue;
            AddTree(T.GetLocation(), It->GetStaticMesh(), T.GetScale3D());
        }
    }
}

void ABorn2FlapWindLeaves::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (!bInitialized)
        return;

    const double Time = GetWorld()->GetTimeSeconds();
    const FVector Cam = CameraLocation();
    const bool CamMoved = FVector::Dist(Cam, LastCam) > 2500.0;

    if (bDesert && bNiagaraSand && DustFX && DustFX->GetAsset())
    {
        // Pin the ambient sand slab to the ground under the camera — not the
        // camera altitude: sand lives on the beach, the bird soars above it.
        const double G = WeatherGround(this, Cam.X, Cam.Y);
        DustFX->SetWorldLocation(FVector(Cam.X, Cam.Y, G));
        // Ambient sand drifts downwind; the foliage wind slider scales the
        // drift so "0" parks the haze and "1" blows it at full wind strength.
        const FVector WindAtCam = WeatherWind(this, Cam, Time);
        DustFX->SetVectorParameter(TEXT("Wind"), WindAtCam * 100.0 * Born2FlapGraphics::GetWindSwayIntensity());
    }

    if (LeafPool.Num() == MaxLeaves)
    {
        // Wind strength drives how many leaves are airborne: calm air holds a
        // few drifting stragglers near the trees, a gale tears whole canopies
        // loose. Horizontal wind only — thermals are lift, not "windiness".
        const FVector WindAtCam = WeatherWind(this, Cam, Time);
        const float WindMS = FMath::Sqrt(WindAtCam.X * WindAtCam.X + WindAtCam.Y * WindAtCam.Y);
        const float WindNorm = FMath::Clamp((WindMS - 1.0f) / 9.0f, 0.0f, 1.0f);
        // The season scales how full the sky gets: autumn fills it at a light
        // breeze (LeafFactor > 1), winter barely lifts a leaf even in a gale.
        const int32 Active = FMath::RoundToInt(FMath::Lerp((float)MinLeaves, (float)MaxLeaves * Season.LeafFactor, WindNorm));

        FRandomStream R(120724 + int32(Time * 0.25));  // stable-enough reseed for respawn variety
        for (int32 I = 0; I < LeafPool.Num(); ++I)
        {
            FLeaf& L = LeafPool[I];
            UInstancedStaticMeshComponent* Cmp = ComponentFor(L.MeshIdx);
            if (I >= Active)
            {
                // Parked while the air is calm; respawns near a tree the moment
                // stronger wind reveals it.
                L.Life = 0.0f;
                Cmp->UpdateInstanceTransform(L.InstanceIdx, FTransform(FRotator::ZeroRotator, Cam + FVector(0, 0, -50000.0), FVector::ZeroVector), true, false, false);
                continue;
            }

            const FVector Wind = WindLOD(this, L.Pos, Cam, Time, L.CachedWind, L.NextWindSample) * 100.0;  // m/s → cm/s
            L.Vel = FMath::VInterpTo(L.Vel, Wind, DeltaSeconds, 1.5f);

            // Independent turbulence — the "free flurry" fix. Each leaf carries
            // its own random steering that nudges its heading every fraction of a
            // second and then decays, so two leaves riding the same coherent wind
            // field still peel apart, wander and cross paths instead of sliding
            // along as one rigid connected sheet.
            L.NudgeTimer -= DeltaSeconds;
            if (L.NudgeTimer <= 0.0)
            {
                L.NudgeTimer = FMath::FRandRange(0.35, 1.6);
                const double A = FMath::FRandRange(0.0, 2.0 * PI);
                const double K = FMath::FRandRange(80.0, 320.0);
                L.Steer = FVector(FMath::Cos(A), FMath::Sin(A), FMath::FRandRange(-0.45, 0.45)) * K;
            }
            L.Steer = FMath::VInterpTo(L.Steer, FVector::ZeroVector, DeltaSeconds, 1.15f);

            // Realistic flutter — three coupled motions, each with its own
            // per-leaf rhythm (Phase/Freq/Amp set at spawn):
            //   Sway   — lateral zigzag while sinking (the leaf side-slips).
            //   Glide  — stall-and-drop: it "glides" broadside, then stalls and
            //            drops edge-on, so the sink speed breathes instead of
            //            being a constant -80 cm/s.
            //   Tumble — the leaf flips over its axis with a wandering cadence
            //            rather than spinning rigidly on one fixed axis.
            const double W = 2.0 * PI;
            const double Sway  = FMath::Sin(Time * L.SwayFreq * W + L.Phase) * L.SwayAmp;
            const double Glide = FMath::Sin(Time * L.GlideFreq * W + L.Phase) * L.GlideAmp;
            L.Pos += (L.Vel + L.Steer + FVector(Sway, Sway * 0.6, L.SinkRate + Glide)) * DeltaSeconds;
            L.Rot += L.Spin * DeltaSeconds;
            if (L.Kind == (uint8)EWindDebris::Samara)
            {
                // Maple samara: helicopter spin around the vertical axis while
                // the wing stays near-horizontal — the classic autorotating fall.
                L.Rot.Pitch = FMath::Sin(Time * L.TumbleFreq * W + L.Phase) * 16.0f;
                L.Rot.Roll  = FMath::Cos(Time * L.TumbleFreq * W * 0.7 + L.Phase) * 16.0f;
            }
            else
            {
                // Leaves, linden bracts and petals tumble and flutter. The
                // per-kind TumbleStrength makes leaves/bracts flip hard while
                // petals drift gently.
                const float T = L.TumbleStrength;
                L.Rot.Pitch += FMath::Sin(Time * L.TumbleFreq * W + L.Phase) * 120.0f * T * DeltaSeconds;
                L.Rot.Roll  += FMath::Cos(Time * L.TumbleFreq * W * 0.8 + L.Phase) * 90.0f * T * DeltaSeconds;
                L.Rot.Yaw   += FMath::Sin(Time * L.SwayFreq * W * 0.6 + L.Phase) * 60.0f * T * DeltaSeconds;
            }
            L.Life -= DeltaSeconds;

            const double Ground = WeatherGround(this, L.Pos.X, L.Pos.Y);
            if (L.Life <= 0.0 || L.Pos.Z < Ground - 200.0 || FVector::Dist(L.Pos, Cam) > 12000.0)
            {
                // Respawn into the same component slot — Kind (== MeshIdx) and
                // InstanceIdx are tied to the instance already allocated.
                const uint8 Kind = L.Kind;
                const int32 InstanceIdx = L.InstanceIdx;
                L = SpawnAirborne(R, Cam, Kind);
                L.Kind = Kind;
                L.MeshIdx = Kind;
                L.InstanceIdx = InstanceIdx;
            }

            Cmp->UpdateInstanceTransform(L.InstanceIdx, FTransform(L.Rot, L.Pos, FVector(L.Scale)), true, false, false);
        }
        Leaves->MarkRenderStateDirty();
        Leaves2->MarkRenderStateDirty();
        Samaras->MarkRenderStateDirty();
        Seeds->MarkRenderStateDirty();
        Petals->MarkRenderStateDirty();
    }

    if (CamMoved || BladePool.Num() != MaxBlades)
        RespawnBlades(true);

    if (BladePool.Num() == MaxBlades)
    {
        for (int32 I = 0; I < BladePool.Num(); ++I)
        {
            FBlade& B = BladePool[I];
            const FVector Wind = WindLOD(this, B.Anchor, Cam, Time, B.CachedWind, B.NextWindSample);   // m/s
            const double Strength = Wind.Size();
            const double K = FMath::Min(1.0, Strength / 8.0);
            const double Flutter = FMath::Sin(Time * 5.0 + B.Phase) * 4.0 * K;
            const FRotator Tilt(FMath::Clamp(Wind.Z * -0.9, -22.0, 22.0),
                                FMath::Clamp(Wind.Y * -0.7, -28.0, 28.0),
                                FMath::Clamp(Wind.X * -0.7, -28.0, 28.0));
            const FRotator Rot = B.Base + Tilt + FRotator(Flutter, Flutter * 0.4, Flutter * 0.6);
            Blades->UpdateInstanceTransform(I, FTransform(Rot, B.Anchor, FVector(B.Scale)), true, false, false);
        }
        Blades->MarkRenderStateDirty();
    }

    // Ground dust/sand: stirred up by strong gusts (sand blowing along the
    // beach) and by the bird's wings when it flaps close to the ground.
    if (DustPool.Num() == MaxDust)
    {
        const APawn* Pawn = UGameplayStatics::GetPlayerPawn(GetWorld(), 0);
        const FVector Bird = Pawn ? Pawn->GetActorLocation() : Cam;
        const double BirdGround = WeatherGround(this, Bird.X, Bird.Y);
        const double BirdLow = FMath::Clamp(1.0 - (Bird.Z - BirdGround) / 300.0, 0.0, 1.0);

        const FVector WindC = WeatherWind(this, Cam, Time);
        const float WindMS = FMath::Sqrt(WindC.X * WindC.X + WindC.Y * WindC.Y);
        const float Gust = FMath::Clamp((WindMS - 4.0f) / 12.0f, 0.0f, 1.0f);

        // Ambient grains only stir in the desert; elsewhere they stay parked
        // (one-shot landing bursts, handled below, are unaffected by Activity).
        const float Activity = bDesert ? FMath::Max(BirdLow, Gust) : 0.0f;
        const int32 Active = FMath::RoundToInt(Activity * MaxDust);

        FRandomStream R(0xD157 + int32(Time * 0.5));
        for (int32 I = 0; I < DustPool.Num(); ++I)
        {
            FLeaf& D = DustPool[I];
            if (I >= Active && !D.bBurst)
            {
                D.Life = 0.0f;
                Dust->UpdateInstanceTransform(I, FTransform(FRotator::ZeroRotator, Cam + FVector(0, 0, -50000.0), FVector::ZeroVector), true, false, false);
                continue;
            }

            if (D.bBurst)
            {
                // One-shot sand grain: a true projectile. It is NOT coupled to
                // the wind field — it shoots out, arcs under gravity, bounces
                // once with damping, and fades to nothing (never morphing into
                // ambient drift, which is what read as "thermal waves").
                if (D.Life <= 0.0f)
                {
                    D.bBurst = false;
                    Dust->UpdateInstanceTransform(I, FTransform(FRotator::ZeroRotator, Cam + FVector(0, 0, -50000.0), FVector::ZeroVector), true, false, false);
                    continue;
                }
                // Dust puffs are nearly weightless and billow in place; grains
                // fall hard. The puff also churns a little so the cloud drifts.
                D.Vel.Z -= (D.bCloud ? 140.0f : 980.0f) * DeltaSeconds;
                if (D.bCloud)
                    D.Vel += FVector(FMath::Sin(Time * 6.0 + D.Rot.Yaw) * 30.0,
                                     FMath::Cos(Time * 5.0 + D.Rot.Pitch) * 30.0, 0.0) * DeltaSeconds;
                D.Pos += D.Vel * DeltaSeconds;
                D.Rot += D.Spin * DeltaSeconds;
                D.Life -= DeltaSeconds;
                const float Fade = FMath::Clamp((float)(D.Life / FMath::Max(D.LifeMax, 0.001)), 0.0f, 1.0f);
                const double G = WeatherGround(this, D.Pos.X, D.Pos.Y);
                if (D.Pos.Z < G + 4.0)
                {
                    D.Pos.Z = G + 4.0;
                    D.Vel.Z = FMath::Abs(D.Vel.Z) * 0.22f;   // damped bounce
                    D.Vel.X *= 0.5f;
                    D.Vel.Y *= 0.5f;
                }
                Dust->UpdateInstanceTransform(I, FTransform(GrainBillboard(D.Pos, Cam), D.Pos, FVector(D.Scale * Fade)), true, false, false);
                continue;
            }

            if (D.Life <= 0.0f)
                D = SpawnDust(R, Cam, Bird, BirdLow > 0.05f);
            const FVector Wind = WindLOD(this, D.Pos, Cam, Time, D.CachedWind, D.NextWindSample) * 100.0 * Born2FlapGraphics::GetWindSwayIntensity();  // m/s → cm/s
            D.Vel = FMath::VInterpTo(D.Vel, Wind, DeltaSeconds, 2.0f);
            D.Vel.Z -= (D.bCloud ? 120.0f : 980.0f) * DeltaSeconds;   // puffs float, grains settle
            D.Pos += D.Vel * DeltaSeconds;
            D.Rot += D.Spin * DeltaSeconds;
            D.Life -= DeltaSeconds;
            const double G = WeatherGround(this, D.Pos.X, D.Pos.Y);
            if (D.Pos.Z < G + 2.0) { D.Pos.Z = G + 2.0; D.Vel.Z = -FMath::Abs(D.Vel.Z) * 0.25f; D.Vel.X *= 0.7f; D.Vel.Y *= 0.7f; }
            const float FadeA = FMath::Clamp((float)(D.Life / FMath::Max(D.LifeMax, 0.001)), 0.0f, 1.0f);
            Dust->UpdateInstanceTransform(I, FTransform(GrainBillboard(D.Pos, Cam), D.Pos, FVector(D.Scale * FadeA)), true, false, false);
        }
        Dust->MarkRenderStateDirty();
    }

    // Yunsha desert: big sand clouds roll over the dunes on a slow cadence —
    // sooner when the wind is up. The cloud rides a sluggish mean wind heading
    // (GustWindDir) that eases toward the live horizontal wind, so gusts follow
    // the weather's average drift with a natural, heavy air-mass lag instead of
    // tracking each frame's wobble.
    if (bDesert)
    {
        const FVector WindC = WeatherWind(this, Cam, Time);
        FVector TargetDir(WindC.X, WindC.Y, 0.0);
        if (TargetDir.SizeSquared() < 1.0) TargetDir = FVector(1.0, 0.0, 0.0);
        TargetDir.Normalize();
        if (!bGustWindSeeded) { GustWindDir = TargetDir; bGustWindSeeded = true; }
        else GustWindDir = FMath::VInterpTo(GustWindDir, TargetDir, DeltaSeconds, 0.35f);
        GustWindDir.Normalize();
    }

    if (bDesert && Time >= NextGustTime)
    {
        const FVector WindC = WeatherWind(this, Cam, Time);
        const float WindMS = FMath::Sqrt(WindC.X * WindC.X + WindC.Y * WindC.Y);
        const float K = FMath::Clamp((WindMS - 2.0f) / 10.0f, 0.0f, 1.0f);
        NextGustTime = Time + FMath::Lerp(45.0, 18.0, K);

        const FVector WindDir = GustWindDir;
        const double G = WeatherGround(this, Cam.X, Cam.Y);
        const FVector GustPos = FVector(Cam.X - WindDir.X * 2600.0, Cam.Y - WindDir.Y * 2600.0, G);

        if (bNiagaraSand && DuneGustFX && DuneGustFX->GetAsset())
        {
            // Align the emitter's local +X with the wind so the baked local-space
            // velocity rolls downwind; yaw-only keeps the cloud upright.
            const float Yaw = FMath::RadiansToDegrees(FMath::Atan2(WindDir.Y, WindDir.X));
            DuneGustFX->SetWorldLocation(GustPos);
            DuneGustFX->SetWorldRotation(FRotator(0.0f, Yaw, 0.0f));
            DuneGustFX->Activate(true);   // re-fire the one-shot rolling cloud
        }
        EmitDuneGust();   // ISM fallback cluster (visible when Niagara is off)
    }
    LastCam = Cam;
}

FVector ABorn2FlapWindLeaves::CameraLocation() const
{
    if (APlayerCameraManager* CM = UGameplayStatics::GetPlayerCameraManager(this, 0))
        return CM->GetCameraLocation();
    return GetActorLocation();
}

UInstancedStaticMeshComponent* ABorn2FlapWindLeaves::ComponentFor(uint8 Kind)
{
    switch (Kind)
    {
        case 1: return Leaves2.Get();
        case 2: return Samaras.Get();
        case 3: return Seeds.Get();
        case 4: return Petals.Get();
        default: return Leaves.Get();
    }
}

ABorn2FlapWindLeaves::FLeaf ABorn2FlapWindLeaves::SpawnAirborne(FRandomStream& R, const FVector& Cam, uint8 Kind)
{
    FLeaf L;
    L.Kind = Kind;
    FVector At;
    // Collect canopies within the visible radius so debris visibly sheds from
    // trees the player can actually see. When the player is over open water or
    // beach with no grove nearby, fall back to a camera-centred ring so the sky
    // never goes empty.
    TArray<int32> NearTrees;
    for (int32 I = 0; I < TreePositions.Num(); ++I)
        if (FVector::Dist2D(TreePositions[I], Cam) < 8000.0)
            NearTrees.Add(I);

    if (NearTrees.Num() > 0)
    {
        // Shed from a real canopy: spawn at the crown of a nearby tree and let
        // the field carry it away, so debris clusters where the groves stand.
        const int32 T = NearTrees[R.RandRange(0, NearTrees.Num() - 1)];
        const FVector& P = TreePositions[T];
        const float H = TreeHeights[T];
        const double A = R.FRandRange(0.0, 2.0 * PI);
        const double Rad = R.FRandRange(0.0, FMath::Max(240.0f, H * 0.6f));
        At = P + FVector(FMath::Cos(A) * Rad, FMath::Sin(A) * Rad, H * R.FRandRange(0.30, 0.98));
    }
    else
    {
        const double A = R.FRandRange(0.0, 2.0 * PI);
        const double Rad = R.FRandRange(900.0, 5500.0);
        At = Cam + FVector(FMath::Cos(A) * Rad, FMath::Sin(A) * Rad, R.FRandRange(100.0, 2600.0));
    }
    L.Pos = At;
    const FVector Wind = WeatherWind(this, L.Pos, GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0) * 100.0;
    L.Vel = Wind;
    L.Rot = FRotator(R.FRandRange(0.0, 360.0), R.FRandRange(0.0, 360.0), R.FRandRange(0.0, 360.0));
    L.Spin = FRotator(R.FRandRange(-160.0, 160.0), R.FRandRange(-240.0, 240.0), R.FRandRange(-160.0, 160.0));
    L.Scale = R.FRandRange(0.8f, 1.4f);   // individual leaves, life-size cm
    L.Life = R.FRandRange(8.0, 22.0);
    // Per-leaf turbulence: a first nudge lands almost immediately so no leaf
    // sits in lock-step with the wind, then the cadence wanders from there.
    L.NudgeTimer = R.FRandRange(0.15, 0.8);
    L.Steer = FVector::ZeroVector;
    // Per-leaf flutter rhythm: a deterministic cadence drawn once at spawn so
    // no two leaves sway, glide, or flip in lock-step.
    L.Phase      = R.FRandRange(0.0, 2.0 * PI);
    L.SwayFreq   = R.FRandRange(0.8f, 1.8f);
    L.SwayAmp    = R.FRandRange(15.0f, 45.0f);
    L.GlideFreq  = R.FRandRange(0.5f, 1.2f);
    L.GlideAmp   = R.FRandRange(15.0f, 50.0f);
    L.TumbleFreq = R.FRandRange(0.6f, 2.0f);
    L.SinkRate = -80.0f;
    L.TumbleStrength = 1.0f;

    // Per-kind characteristic flight: each kind flies in its own way.
    switch ((EWindDebris)Kind)
    {
        case EWindDebris::Leaf:
        case EWindDebris::Leaf2:
            // Broadleaf/heart leaf: tumble hard as they flutter down.
            L.TumbleStrength = 1.3f;
            break;
        case EWindDebris::Samara:
            // Maple helicopter seed: rapid spin around the vertical axis with a
            // near-horizontal wing — the classic autorotating fall.
            L.Spin = FRotator(0.0, 0.0, R.FRandRange(520.0, 760.0) * (R.FRand() < 0.5 ? -1.0 : 1.0));
            L.Rot = FRotator(R.FRandRange(-6.0, 6.0), R.FRandRange(0.0, 360.0), R.FRandRange(-6.0, 6.0));
            L.SinkRate = -26.0f;
            L.SwayAmp = R.FRandRange(6.0f, 16.0f);
            L.GlideAmp = R.FRandRange(4.0f, 12.0f);
            L.TumbleFreq = R.FRandRange(0.3f, 0.8f);
            L.Scale = R.FRandRange(0.9f, 1.3f);
            break;
        case EWindDebris::Linden:
            // Linden bract: a narrow bract that flips end-over-end as it falls.
            L.TumbleStrength = 1.6f;
            L.SinkRate = -55.0f;
            L.Spin = FRotator(R.FRandRange(-120.0, 120.0), R.FRandRange(-320.0, 320.0), R.FRandRange(-120.0, 120.0));
            L.Scale = R.FRandRange(1.0f, 1.5f);
            break;
        case EWindDebris::Petal:
            // Cherry petal: light, drifts and sways gently on the breeze.
            L.TumbleStrength = 0.6f;
            L.SinkRate = -32.0f;
            L.Spin = FRotator(R.FRandRange(-70.0, 70.0), R.FRandRange(-110.0, 110.0), R.FRandRange(-70.0, 70.0));
            L.SwayAmp = R.FRandRange(20.0f, 55.0f);
            L.GlideAmp = R.FRandRange(10.0f, 30.0f);
            L.Scale = R.FRandRange(0.5f, 1.0f);
            break;
    }
    return L;
}

ABorn2FlapWindLeaves::FBlade ABorn2FlapWindLeaves::SpawnBlade(FRandomStream& R, const FVector& Cam)
{
    FBlade B;
    const double A = R.FRandRange(0.0, 2.0 * PI);
    const double Rad = R.FRandRange(350.0, 5200.0);
    const FVector2D At(Cam.X + FMath::Cos(A) * Rad, Cam.Y + FMath::Sin(A) * Rad);
    const double Ground = WeatherGround(this, At.X, At.Y);
    B.Anchor = FVector(At.X, At.Y, Ground - 4.0);
    B.Base = FRotator(0.0, R.FRandRange(0.0, 360.0), 0.0);
    B.Scale = R.FRandRange(0.55f, 1.3f);
    B.Phase = R.FRandRange(0.0, 2.0 * PI);
    return B;
}

ABorn2FlapWindLeaves::FLeaf ABorn2FlapWindLeaves::SpawnDust(FRandomStream& R, const FVector& Cam, const FVector& Bird, bool bNearBird)
{
    FLeaf D;
    FVector At;
    if (bNearBird)
    {
        // Stirred by the bird's wing-beat: a tight ring around the bird, low.
        const double A = R.FRandRange(0.0, 2.0 * PI);
        const double Rad = R.FRandRange(60.0, 700.0);
        At = Bird + FVector(FMath::Cos(A) * Rad, FMath::Sin(A) * Rad, R.FRandRange(-30.0, 50.0));
    }
    else
    {
        // Sand swept up by a gust: scattered along the ground near the camera.
        const double A = R.FRandRange(0.0, 2.0 * PI);
        const double Rad = R.FRandRange(300.0, 5200.0);
        At = Cam + FVector(FMath::Cos(A) * Rad, FMath::Sin(A) * Rad, 0.0);
    }
    const double Ground = WeatherGround(this, At.X, At.Y);
    D.Pos = FVector(At.X, At.Y, Ground + R.FRandRange(2.0, 40.0));
    D.Vel = FVector(R.FRandRange(-40.0, 40.0), R.FRandRange(-40.0, 40.0), R.FRandRange(10.0, 40.0));
    D.Rot = FRotator(R.FRandRange(0.0, 360.0), R.FRandRange(0.0, 360.0), R.FRandRange(0.0, 360.0));
    D.Spin = FRotator(R.FRandRange(-200.0, 200.0), R.FRandRange(-260.0, 260.0), R.FRandRange(-200.0, 200.0));
    // Fine grains with a wide size spread, plus occasional soft dust puffs so
    // the motes read as a granular cloud, not uniform confetti. Grains are tiny
    // (sub-cm to ~4 cm) and settle fast; puffs are larger, lighter, and linger.
    const bool bPuff = (R.FRandRange(0.0f, 1.0f) < 0.32f);
    D.bCloud = bPuff;
    if (bPuff)
    {
        D.Scale = R.FRandRange(0.10f, 0.24f);   // soft dust puff
        D.Life = R.FRandRange(2.5, 5.0);
        D.Vel.Z = R.FRandRange(20.0, 70.0);     // buoyant, slow rise
    }
    else
    {
        D.Scale = R.FRandRange(0.005f, 0.032f); // fine grain, 0.5–3.2 cm
        D.Life = R.FRandRange(1.0, 3.5);
    }
    D.LifeMax = D.Life;
    D.bBurst = false;
    return D;
}

void ABorn2FlapWindLeaves::RespawnBlades(bool bForce)
{
    if (!bForce)
        return;
    FRandomStream R(230924);
    const FVector Cam = CameraLocation();
    for (int32 I = 0; I < BladePool.Num(); ++I)
    {
        BladePool[I] = SpawnBlade(R, Cam);
        Blades->UpdateInstanceTransform(I, FTransform(BladePool[I].Base, BladePool[I].Anchor, FVector(BladePool[I].Scale)), true, false, false);
    }
    Blades->MarkRenderStateDirty();
}

void ABorn2FlapWindLeaves::EmitDuneGust()
{
    // GPU Niagara path: the rolling cloud is fired by DuneGustFX (NS_DuneGust),
    // so the ISM cluster below is only the software fallback.
    if (bNiagaraSand) return;
    if (!Dust || DustPool.Num() == 0) return;

    const FVector Cam = CameraLocation();
    // Ride the same sluggish mean heading as the GPU cloud so the two paths
    // (Niagara + ISM fallback) read as one coherent gust, not two mismatched ones.
    const FVector WindDir = GustWindDir;
    const double G = WeatherGround(this, Cam.X, Cam.Y);
    const FVector Origin = FVector(Cam.X - WindDir.X * 2400.0, Cam.Y - WindDir.Y * 2400.0, G);

    // A dense cluster of large, nearly-weightless dust puffs forms a rolling
    // cloud that drifts downwind and slowly settles — the desert's big sand gust.
    FRandomStream R(int32(FMath::Rand()) ^ int32(FPlatformTime::Cycles()));
    const int32 Count = 64;
    for (int32 I = 0; I < Count; ++I)
    {
        const int32 Idx = (LastBurstIdx + I) % DustPool.Num();
        FLeaf& D = DustPool[Idx];
        const double A = R.FRandRange(0.0, 2.0 * PI);
        const double Rad = R.FRandRange(0.0, 1400.0);
        D.Pos = Origin + FVector(FMath::Cos(A) * Rad, FMath::Sin(A) * Rad, R.FRandRange(0.0, 260.0));
        D.bCloud = true;
        D.bBurst = true;   // lives out its life, never parked by ambient activity
        D.Scale = R.FRandRange(0.28f, 0.60f);
        D.Life = R.FRandRange(4.0, 9.0);
        D.LifeMax = D.Life;
        const double Drift = R.FRandRange(80.0, 320.0);
        D.Vel = WindDir * Drift + FVector(0.0, 0.0, R.FRandRange(10.0, 50.0));
        D.Rot = FRotator(R.FRandRange(0.0, 360.0), R.FRandRange(0.0, 360.0), R.FRandRange(0.0, 360.0));
        D.Spin = FRotator(R.FRandRange(-40.0, 40.0), R.FRandRange(-40.0, 40.0), R.FRandRange(-40.0, 40.0));
    }
    LastBurstIdx = (LastBurstIdx + Count) % DustPool.Num();
    Dust->MarkRenderStateDirty();
}

void ABorn2FlapWindLeaves::EmitSandBurst(const FVector& WorldPos, float Strength)
{
    // GPU Niagara path: fire the one-shot projectile burst at the contact point.
    if (bNiagaraSand && SandBurstFX && SandBurstFX->GetAsset())
    {
        SandBurstFX->SetWorldLocation(WorldPos);
        SandBurstFX->Activate(true);   // reset + re-fire the one-shot cone burst
        return;
    }
    if (!Dust || DustPool.Num() == 0)
        return;
    Strength = FMath::Clamp(Strength, 0.05f, 1.0f);
    const int32 Count = FMath::Clamp(FMath::RoundToInt(Strength * 80.0f), 16, 80);
    // Per-burst stream so two bursts in the same frame don't reuse the same seed
    // (a stable seed would place every landing's motes on identical tracks).
    FRandomStream R(int32(FMath::Rand()) ^ int32(FPlatformTime::Cycles()));
    const double Ground = WeatherGround(this, WorldPos.X, WorldPos.Y);
    for (int32 I = 0; I < Count; ++I)
    {
        const int32 Idx = (LastBurstIdx + I) % DustPool.Num();
        FLeaf& D = DustPool[Idx];
        const double A = R.FRandRange(0.0, 2.0 * PI);
        const double Rad = R.FRandRange(0.0, 220.0 * Strength);
        D.Pos = WorldPos + FVector(FMath::Cos(A) * Rad, FMath::Sin(A) * Rad, 0.0);
        D.Pos.Z = Ground + R.FRandRange(2.0, 12.0);
        // Fast outward-upward cone for the grains — ballistic, no wind coupling.
        // A fraction are soft dust puffs: slower, larger, longer-lived, so a
        // landing kicks up a lingering cloud around the sharp ballistic spray.
        const double Eject = 220.0 + R.FRandRange(0.0, 260.0) * Strength;   // cm/s outward
        const bool bPuff = (R.FRandRange(0.0f, 1.0f) < 0.45f);
        D.bCloud = bPuff;
        if (bPuff)
        {
            D.Vel = FVector(FMath::Cos(A) * Eject * 0.35, FMath::Sin(A) * Eject * 0.35, R.FRandRange(40.0, 120.0) * Strength);
            D.Scale = R.FRandRange(0.12f, 0.28f);   // soft cloud puff
            D.Life = R.FRandRange(1.8, 4.5);
        }
        else
        {
            D.Vel = FVector(FMath::Cos(A) * Eject, FMath::Sin(A) * Eject, R.FRandRange(180.0, 460.0) * Strength);
            D.Scale = R.FRandRange(0.01f, 0.04f);   // fine grains, varied size
            D.Life = R.FRandRange(0.7, 1.6);
        }
        D.Rot = FRotator(R.FRandRange(0.0, 360.0), R.FRandRange(0.0, 360.0), R.FRandRange(0.0, 360.0));
        D.Spin = FRotator(R.FRandRange(-420.0, 420.0), R.FRandRange(-420.0, 420.0), R.FRandRange(-420.0, 420.0));
        D.LifeMax = D.Life;
        D.bBurst = true;
    }
    LastBurstIdx = (LastBurstIdx + Count) % DustPool.Num();
    Dust->MarkRenderStateDirty();
}