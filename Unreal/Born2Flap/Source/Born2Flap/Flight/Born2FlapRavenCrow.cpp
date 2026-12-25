#include "Flight/Born2FlapWingMesh.h"
#include "Flight/Born2FlapRavenMesh.h"
#include "Flight/Born2FlapFlightPawn.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"

namespace
{
// Every face owns its vertices: hard normals, folded paper, no smoothed ellipsoids.
struct FShardMesh
{
    // Texture projection modes matching Tools/create_falcon_texture_templates.py.
    enum class EMode { Body, Tail };
    EMode Mode = EMode::Body;
    const TCHAR* MaterialPath = TEXT("/Game/Birds/M_RavenShard");
    TArray<FVector> V, N;
    TArray<int32> T;
    TArray<FVector2D> UV;
    TArray<FLinearColor> C;
    // Planar UV so a painted side-view (body) or top-view (tail) texture wraps the shards.
    FVector2D Map(FVector P) const
    {
        if (Mode == EMode::Tail)
            return FVector2D((P.X+51.f)/51.f, (P.Y+22.f)/44.f); // tail: root->tip, left->right (re-based at root)
        return FVector2D((P.X+63.f)/133.f, (P.Z+12.f)/33.f);      // body: aft->nose, belly->back
    }
    void Tri(FVector A, FVector B, FVector D, FLinearColor Colour)
    {
        FVector Normal = FVector::CrossProduct(B-A,D-A).GetSafeNormal();
        if (Normal.Z<0) { Swap(B,D); Normal=-Normal; }
        for (bool Back : {false,true})
        {
            int32 Base = V.Num();
            V.Append({A, Back ? D : B, Back ? B : D});
            // Unreal's front-face winding is opposite the cross-product normal.
            T.Append({Base, Base+2, Base+1});
            for (int I=0; I<3; ++I) { N.Add(Back ? -Normal : Normal); C.Add(Back ? Colour*.65f : Colour); UV.Add(FVector2D::ZeroVector); }
        }
    }
    void Fold(FVector A, FVector B, FVector D, FVector E, float Height, FLinearColor Colour)
    {
        FVector Ridge = (A+B+D+E)*.25 + FVector(0,0,Height);
        Tri(A,B,Ridge,Colour); Tri(B,D,Ridge,Colour*.68f);
        Tri(D,E,Ridge,Colour*1.25f); Tri(E,A,Ridge,Colour*.85f);
    }
    // Flat double-sided polygon at Z — used for the manta's horizontal lifting body,
    // tail membrane and adornments. Ear-clipped so concave outlines tile exactly.
    void FlatPolygon(const TArray<FVector>& Outline, float Z, FLinearColor Colour)
    {
        if (Outline.Num() < 3) return;
        TArray<FVector> Pts; Pts.Reserve(Outline.Num());
        for (const FVector& P : Outline) { FVector Q = P; Q.Z = Z; Pts.Add(Q); }
        TArray<int32> Tris;
        Born2FlapTri::Triangulate(Pts, Tris);
        for (int32 I = 0; I + 2 < Tris.Num(); I += 3)
            Tri(Pts[Tris[I]], Pts[Tris[I+1]], Pts[Tris[I+2]], Colour);
    }
    UProceduralMeshComponent* Install(AActor* Owner, USceneComponent* Parent, FName Name)
    {
        for (int32 I=0; I<V.Num(); ++I) UV[I] = Map(V[I]);
        auto* Mesh = NewObject<UProceduralMeshComponent>(Owner,Name);
        Owner->AddInstanceComponent(Mesh);
        Mesh->SetupAttachment(Parent);
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetCastShadow(true);
        Mesh->bNeverDistanceCull = true;
        Mesh->RegisterComponent();
        Mesh->CreateMeshSection_LinearColor(0,V,T,N,UV,C,{},false);
        if (auto* Material = LoadObject<UMaterialInterface>(nullptr, MaterialPath))
            Mesh->SetMaterial(0,Material);
        else Mesh->SetMaterial(0,LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Training/M_Ink")));
        return Mesh;
    }
};
const FLinearColor Ink(.018,.025,.035), Slate(.05,.067,.088), Edge(.10,.13,.16);

// ---------------------------------------------------------------------------
// Neon Turtle (Design 3) — the Aether Nursery's baby sea-turtle.
// A domed oval carapace over a small turquoise body, two broad front flippers
// (the flapping pair, driven by the shoulders) and two hind fins on the tail
// pivot. The shell and fins carry an emissive livery that blends Mesoamerican
// (Maya) stepped-fret / greca borders with Polynesian (Māori) kōwhaiwhai koru
// spirals and tāniko chevrons — painted as vertex colours the neon material
// lifts into glow.
// ---------------------------------------------------------------------------
const FLinearColor NeonShell(.04,.50,.55), NeonBody(.10,.64,.68);
const FLinearColor NeonTeal(.00,.95,.85), NeonMagenta(.96,.16,.62), NeonGold(.99,.72,.16), NeonDeep(.02,.10,.16);
constexpr float TurtleTailRootX = -30.f;   // hind fins hinge here (the tail pivot)

// Maya stepped-fret (greca): a quantised meander band. U wraps around the
// shell (0..1), V runs apex(0) -> rim(1). Returns 1.0 where the fret is on.
double TurtleGreca(double U, double V)
{
    const double Cols = 12.0, Rows = 4.0;
    return FMath::Fmod(FMath::FloorToDouble(V * Rows) + FMath::Fmod(FMath::FloorToDouble(U * Cols), 2.0), 2.0);
}

// Carapace livery: soft turquoise base with a gold stepped-fret rim band,
// radial magenta tāniko chevrons and a ring of teal koru accents.
FLinearColor TurtleShellPaint(double U, double V)
{
    FLinearColor C = FMath::Lerp(NeonShell, NeonShell * 1.3f, FMath::Clamp(1.0 - V * 2.4, 0.0, 1.0));
    if (V > 0.84 && V < 0.97)
        C = FMath::Lerp(C, NeonGold, TurtleGreca(U, (V - 0.84) / 0.13));
    if (V >= 0.97) C = NeonDeep;
    const double ang = FMath::Frac(U * 10.0);
    const double chev = FMath::Abs(2.0 * ang - 1.0);
    const double spoke = FMath::Exp(-9.0 * FMath::Square(V - 0.5)) * FMath::Clamp(1.0 - chev * 3.5, 0.0, 1.0);
    C = FMath::Lerp(C, NeonMagenta, spoke);
    const double koru = FMath::Exp(-70.0 * FMath::Square(V - 0.70)) * FMath::Clamp(1.0 - FMath::Abs(FMath::Frac(U * 6.0) - 0.5) * 5.0, 0.0, 1.0);
    C = FMath::Lerp(C, NeonTeal, koru);
    return C;
}

// Head markings: turquoise skin with teal tā-moko cheek chevrons and a deep
// nose stripe (a sensitive, curious face).
FLinearColor TurtleHeadPaint(double U, double V)
{
    FLinearColor C = NeonBody;
    if (V < 0.12) C = NeonDeep;
    const double cheek = FMath::Exp(-14.0 * FMath::Square(V - 0.55));
    C = FMath::Lerp(C, NeonTeal, cheek * 0.85);
    return C;
}

// Painted ellipsoid (smooth lat/long grid). Paint maps (U,V) in 0..1 to a
// vertex colour; the neon material lifts the bright bands into emissive glow.
void BuildTurtleEllipsoid(AActor* Owner, USceneComponent* Parent, FName Name,
                          const FVector& Centre, const FVector& Radii,
                          const TCHAR* MaterialPath,
                          const TFunction<FLinearColor(double,double)>& Paint,
                          double AftTaper = 0.0, double ForeTaper = 0.0,
                          double SnoutBlunt = 0.0, const FRotator& LocalRotation = FRotator::ZeroRotator,
                          bool bFlipV = true, double UOffset = 0.0)
{
    const int32 Longs = 44, Lats = 16;
    TArray<FVector> V, N;
    TArray<int32> T;
    TArray<FVector2D> UV;
    TArray<FLinearColor> C;
    for (int32 J = 0; J <= Lats; ++J)
        for (int32 I = 0; I <= Longs; ++I)
        {
            const double Phi = PI * double(J) / Lats;
            const double Theta = 2.0 * PI * double(I) / Longs;
            const double S = FMath::Sin(Phi), Co = FMath::Cos(Phi);
            const FVector Dir(FMath::Cos(Theta) * S, FMath::Sin(Theta) * S, Co);
            // Teardrop planform: when AftTaper > 0 the shell narrows aft (blunt nose,
            // pointed tail) while the dome height is preserved — an aerodynamic carapace.
            // ForeTaper mirrors that for the head: the snout (nose, +X) tapers to a
            // blunt point while the cranium stays full — a turtle's beak, not a sphere.
            double PlanTaper = 1.0;
            if (AftTaper > 0.0)
                PlanTaper = FMath::Pow(FMath::Clamp((Dir.X + 1.0) * 0.5, 0.0, 1.0), AftTaper);
            if (ForeTaper > 0.0)
            {
                // SnoutBlunt is the taper floor: 0 = old knife-edge point, >0 = the
                // nose keeps a rounded blunt muzzle instead of collapsing to a sliver.
                const double F = FMath::Clamp((1.0 - Dir.X) * 0.5, 0.0, 1.0);
                PlanTaper *= FMath::Lerp(SnoutBlunt, 1.0, FMath::Pow(F, ForeTaper));
            }
            V.Add(FVector(Radii.X * Dir.X, Radii.Y * Dir.Y * PlanTaper, Radii.Z * Dir.Z));
            N.Add(FVector(Dir.X / (Radii.X * Radii.X), Dir.Y / (Radii.Y * Radii.Y), Dir.Z / (Radii.Z * Radii.Z)).GetSafeNormal());
            const double U = FMath::Frac(double(I) / Longs + UOffset); // UOffset centres a face texture on the snout (+X)
            const double Vv = double(J) / Lats;          // geometric: 0 = apex (top), 1 = rim (bottom)
            C.Add(Paint(U, Vv));                          // vertex livery (now superseded by the texture)
            UV.Add(FVector2D(U, bFlipV ? 1.0 - Vv : Vv)); // carapace flips V; face textures may not
        }
    for (int32 J = 0; J < Lats; ++J)
        for (int32 I = 0; I < Longs; ++I)
        {
            const int32 A = J * (Longs + 1) + I, B = A + 1, D = A + Longs + 1, E = D + 1;
            T.Append({A, B, D}); T.Append({B, E, D});
        }
    auto* Mesh = NewObject<UProceduralMeshComponent>(Owner, Name);
    Owner->AddInstanceComponent(Mesh);
    Mesh->SetupAttachment(Parent);
    Mesh->SetRelativeLocation(Centre);
    Mesh->SetRelativeRotation(LocalRotation);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCastShadow(true);
    Mesh->bNeverDistanceCull = true;
    Mesh->RegisterComponent();
    Mesh->CreateMeshSection_LinearColor(0, V, T, N, UV, C, {}, false);
    if (auto* M = LoadObject<UMaterialInterface>(nullptr, MaterialPath))
        Mesh->SetMaterial(0, M);
    else
        Mesh->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Birds/M_RavenShard")));
}

// Shell + plastron.
void BuildTurtleShell(AActor* Owner, USceneComponent* Parent)
{
    // Flat, wide, aft-tapered aerodynamic carapace (a gliding pancake-disc, not a
    // balloon): the dome height collapses from a tall oval to a low, elongated disc
    // that still tapers to a point aft via AftTaper.
    BuildTurtleEllipsoid(Owner, Parent, TEXT("TurtleShell_3"), FVector(0, 0, 1), FVector(46, 32, 9),
                          TEXT("/Game/NeonAbyss/M_TurtleShell"), &TurtleShellPaint, 0.55);
    FShardMesh Plastron;
    Plastron.MaterialPath = TEXT("/Game/NeonAbyss/M_TurtleShell");
    Plastron.Fold({18, 0, -4}, {8, 24, -7}, {-32, 0, -5}, {8, -24, -7}, -5, NeonBody);
    Plastron.Install(Owner, Parent, TEXT("TurtlePlastron_3"));
}

// Head (the eyes are painted onto the head texture, so no separate eye meshes).
void BuildTurtleHead(AActor* Owner, USceneComponent* Parent)
{
    // A big baby-turtle head: a rounded, slightly flattened cranium (wider than
    // tall) that narrows gently into a BLUNT snout. SnoutBlunt keeps the muzzle
    // rounded instead of collapsing to a vertical knife-edge lens, and AftTaper=0
    // leaves the neck full so it tucks into the shell rim instead of pinching.
    BuildTurtleEllipsoid(Owner, Parent, TEXT("TurtleHead_3"), FVector(50, 0, 2), FVector(13, 11, 8),
                          TEXT("/Game/NeonAbyss/M_TurtleHead"), &TurtleHeadPaint,
                          0.0,  // no aft taper: neck stays full against the shell
                          0.6,  // gentle rounding toward the snout
                          0.5,  // blunt muzzle — half the width survives at the nose
                          FRotator::ZeroRotator, false, 35.0 / 360.0);  // front-view face: no V flip, ~35° U roll toward the snout (flip sign to reverse)
}

// The hind-fin pair (rudder/elevator) on the tail pivot — rounded paddles, not the
// old pointed folded shards, angled downward-outward (anhedral) so they trail as
// the turtle's rear fins in the aether.
void BuildTurtleHindFins(AActor* Owner, USceneComponent* Parent)
{
    constexpr double Anhedral = 26.0;   // degrees the outward tip dips below horizontal
    for (int Side : {-1, 1})
    {
        // Roll about the fore-aft axis dips the outward tip: positive roll tips the
        // +Y fin's outward tip down (anhedral), so +Side*Anhedral fits both sides.
        const FRotator Roll(0.0, 0.0, Side * Anhedral);
        BuildTurtleEllipsoid(Owner, Parent, *FString::Printf(TEXT("TurtleHind%d_3"), Side),
                             FVector(-15, Side * 20.0, 0), FVector(8, 13, 2.5),
                             TEXT("/Game/NeonAbyss/M_TurtleShell"), &TurtleShellPaint,
                             0.0, 0.0, 0.0, Roll);
    }
}

// Kestrel (Design 2) body layout, in centimetres (game space, +X forward = nose).
//
// The authored fuselage mesh SM_KestrelFuselage is pre-scaled to cm with its
// pivot at the nose: X = 0 (nose) -> +100 (tail tip), Y = +/-7.67 (half width),
// Z dorsal up. It is yawed 180 so +X points aft, then scaled to the target
// silhouette. The wing membrane (Born2FlapWingMesh, Design 2) hangs from the
// shoulders at RavenRoot X=+3 and its trailing-edge root reaches X=-35.3, so the
// fuselage must extend aft of that to overlap the tail fan.
//
// The whole kestrel (fuselage + tail) is uniformly scaled by KestrelScale = 0.55,
// the same factor as Born2FlapWingMesh::KestrelMeshScale, so the body/tail stay
// mutually proportional to the 0.55 m physics half-span. All centimetre lengths
// and scale factors below are the authored silhouette multiplied by this one
// factor (the wing membrane is scaled separately, inside Born2FlapWingMesh).
constexpr float KestrelScale = 0.55f;             // matches Born2FlapWingMesh::KestrelMeshScale
// Articulated-wing wrist hinge: the joint sits at 40% of the authored 100-unit
// membrane span (matches Born2FlapWingMesh::KestrelWristSpan), so the inner arm
// wing spans 0..22 cm and the outer hand wing the remaining 22..55 cm — the
// hand wing is the larger section, as in most birds.
constexpr float KestrelWristSpanMesh = 40.0f;     // authored membrane span units (0..100)
constexpr float KestrelNoseX = 28.5f * KestrelScale;                // nose position (+forward); shifted aft 4 cm
constexpr float KestrelFuselageLengthCm = 82.f * KestrelScale;      // nose -> aft end of the body (elongated, slim)
constexpr float KestrelFuselageWidthCm = 15.f * KestrelScale;       // full side-to-side width (de-bulked)
constexpr float KestrelFuselageHeightScale = 0.62f * KestrelScale;  // authored height (~16.7 cm, slim)
constexpr float KestrelFuselageXScale = KestrelFuselageLengthCm / 100.f;
constexpr float KestrelFuselageYScale = KestrelFuselageWidthCm / 15.34f;

// Tail fan: the root tucks under the elongated body taper (body aft end ~-53.5)
// so the body extends a bit further over the fan; the tip sits at the overall
// kestrel length. Authored tail points run X -61 (root) to -112.0293 (tip) with
// Y +/-22; UVs stay pinned to the T_KestrelTail feather raster. The mapping is
// expressed through the authored span (negative delta) so the fan always sweeps
// AFT — root nearer the nose, tip further aft. Tuning pass: fan moved forward
// (root -42 -> -38), 10% slimmer in width (Y 1.35 -> 1.215), 7% smaller overall
// (span 42.5 -> 39.5 cm); then 5% narrower again (Y 1.215 -> 1.154).
constexpr float KestrelTailAuthoredRootX = -61.f;
constexpr float KestrelTailAuthoredTipX = -112.0293f;
constexpr float KestrelTailRootX = -38.f * KestrelScale;
// Pinned to a literal (not derived from KestrelNoseX) so shifting the body aft
// does not drag the tail with it: the wing-to-tail distance stays fixed while
// the fuselage overlaps the fan more.
constexpr float KestrelTailTipX = -77.5f * KestrelScale;
constexpr float KestrelTailYScale = 1.15425f * KestrelScale;   // 5% narrower than 1.215
constexpr float RavenTailRootX = -61.f;         // raven/crow tail base (where the fan meets the body)
FVector KestrelTailPosition(FVector P)
{
    const float T = (P.X - KestrelTailAuthoredRootX) / (KestrelTailAuthoredTipX - KestrelTailAuthoredRootX);
    return FVector(FMath::Lerp(KestrelTailRootX, KestrelTailTipX, T),
                   P.Y * KestrelTailYScale, 0.f);
}

// Kestrel fanned tail membrane (kestreltail.svg "tailmembrane"), authored top-view
// mapped into the game body: X = nose->tail (root -61 -> aft -112), Y = left/right,
// Z = 0 (flat). UVs land on the T_KestrelTail feather raster placement; the mesh is
// rendered from both sides by its material, without duplicate coplanar triangles.
const FVector KestrelTailPts[8] = {
    FVector(-61.0013, 5.5576, 0), FVector(-59.7605, 0, 0),
    FVector(-61.0013, -5.5576, 0), FVector(-108.1518, -21.9963, 0),
    FVector(-109.8579, -17.1992, 0), FVector(-112.0293, 0.0, 0),
    FVector(-109.8579, 17.1992, 0), FVector(-108.1518, 21.9963, 0),
};
const FVector2D KestrelTailUV[8] = {
    FVector2D(0.61677, 0.02647), FVector2D(0.49669, 0.00335),
    FVector2D(0.36327, 0.02647), FVector2D(0.0, 0.89923),
    FVector2D(0.09909, 0.93969), FVector2D(0.49936, 0.97725),
    FVector2D(0.88361, 0.93391), FVector2D(1.0, 0.91079),
};

void BuildKestrelTail(AActor* Owner, USceneComponent* Parent, int32 Design = 2)
{
    TArray<FVector> V, N;
    TArray<FVector2D> UV;
    TArray<int32> T;
    TArray<FLinearColor> C;
    for (int32 I = 0; I < 8; ++I)
    {
        FVector Pt = KestrelTailPosition(KestrelTailPts[I]);
        Pt.X -= KestrelTailRootX;   // hinge at the base (pivot sits at the root)
        V.Add(Pt); UV.Add(KestrelTailUV[I]);
        N.Add(FVector(0, 0, 1)); C.Add(FLinearColor::White);
    }
    // Mirror the physical quadrature about the centreline root as well.
    for (int32 I = 1; I < 7; ++I) T.Append({1, (I + 1) % 8, (I + 2) % 8});
    // The material is two-sided. A coincident reversed fan double-blends the
    // translucent paint and creates unstable overlap at grazing angles.

    auto* Mesh = NewObject<UProceduralMeshComponent>(Owner, *FString::Printf(TEXT("KestrelTail_%d"), Design));
    Owner->AddInstanceComponent(Mesh);
    Mesh->SetupAttachment(Parent);
    Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Mesh->SetCastShadow(true);
    Mesh->bNeverDistanceCull = true;
    Mesh->RegisterComponent();
    Mesh->CreateMeshSection_LinearColor(0, V, T, N, UV, C, {}, false);
    if (auto* Mat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Birds/M_KestrelTail")))
        Mesh->SetMaterial(0, Mat);
}

// Split elevon tail (gearbox kestrel, design 8): the kestrel fan is cut along its
// fore-aft centreline into two long elevons, each hinged at the centreline and
// driven by a micro servo. Rotating about the fore-aft (X) axis gives the V/A-tail
// angle: +angle = dihedral (V-tail, tips up, roll opposes yaw), -angle = anhedral
// (A-tail, tips down, proverse roll-yaw coupling). The fan is a clean symmetric
// delta; each elevon is one half (outboard = +Y in its local space).
static void BuildGearboxKestrelTail(AActor* Owner, USceneComponent* TailPivot, int32 Design,
                                     TObjectPtr<USceneComponent>* OutLeftTailV,
                                     TObjectPtr<USceneComponent>* OutRightTailV,
                                     TObjectPtr<USceneComponent>* OutLeftElevon,
                                     TObjectPtr<USceneComponent>* OutRightElevon)
{
    // Real ornithopter tail: the forward 50% is a fixed stabiliser (no control
    // deflection), the aft 50% is the long split-elevon. Both share one
    // inverted-V cant (dihedral/anhedral) node per side so the elevon deflects
    // along the set V axis, not the horizontal.
    const float RootHalf = 3.5f;    // root half-span (cm)
    const float MidX     = -10.85f; // 50% of tail length: stabiliser / elevon split
    const float TipX     = -21.7f;  // tail tip, aft of the root pivot (cm)
    const float MidHalf  = 8.75f;   // half-span at the split (cm)
    const float TipHalf  = 14.0f;   // tip half-span (cm)

    for (int32 Side : {-1, 1})
    {
        const float Sy = (float)Side;

        // Shared V-angle node: rolls the WHOLE side (stabiliser + elevon) into
        // the dihedral/anhedral V. The elevon hangs below it, so the elevon's
        // later pitch is a rotation about this (now tilted) spanwise hinge.
        auto* VNode = NewObject<USceneComponent>(Owner, *FString::Printf(TEXT("GearboxTailV%d_%d"), Side, Design));
        Owner->AddInstanceComponent(VNode);
        VNode->SetupAttachment(TailPivot);
        VNode->SetRelativeLocation(FVector::ZeroVector);
        VNode->RegisterComponent();

        // --- Forward fixed stabiliser (front 50%): no per-frame rotation ---
        {
            TArray<FVector> V;
            V.Add(FVector(0.f, 0.f, 0.f));
            V.Add(FVector(0.f, Sy * RootHalf, 0.f));
            V.Add(FVector(MidX, Sy * MidHalf, 0.f));
            V.Add(FVector(MidX, 0.f, 0.f));
            TArray<int32> T = { 0, 1, 2, 0, 2, 3 };
            TArray<FVector> N; N.Init(FVector(0.f, 0.f, 1.f), 4);
            TArray<FVector2D> UV;
            UV.Add(FVector2D(0.f, 0.5f));
            UV.Add(FVector2D(0.f, Sy < 0.f ? 0.f : 1.f));
            UV.Add(FVector2D(0.5f, Sy < 0.f ? 0.f : 1.f));
            UV.Add(FVector2D(0.5f, 0.5f));
            TArray<FLinearColor> C; C.Init(FLinearColor::White, 4);

            auto* Mesh = NewObject<UProceduralMeshComponent>(Owner, *FString::Printf(TEXT("GearboxStabiliser%d_%d"), Side, Design));
            Owner->AddInstanceComponent(Mesh);
            Mesh->SetupAttachment(VNode);
            Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Mesh->SetCastShadow(true);
            Mesh->bNeverDistanceCull = true;
            Mesh->RegisterComponent();
            Mesh->CreateMeshSection_LinearColor(0, V, T, N, UV, C, {}, false);
            if (auto* Mat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Birds/M_KestrelTail")))
                Mesh->SetMaterial(0, Mat);
        }

        // --- Rear elevon (aft 50%): hinges about the tilted V axis ---
        auto* ElevonPivot = NewObject<USceneComponent>(Owner, *FString::Printf(TEXT("GearboxElevonPivot%d_%d"), Side, Design));
        Owner->AddInstanceComponent(ElevonPivot);
        ElevonPivot->SetupAttachment(VNode);
        ElevonPivot->SetRelativeLocation(FVector(MidX, 0.f, 0.f));
        ElevonPivot->RegisterComponent();

        {
            TArray<FVector> V;
            V.Add(FVector(0.f, 0.f, 0.f));
            V.Add(FVector(0.f, Sy * MidHalf, 0.f));
            V.Add(FVector(TipX - MidX, Sy * TipHalf, 0.f));
            V.Add(FVector(TipX - MidX, 0.f, 0.f));
            TArray<int32> T = { 0, 1, 2, 0, 2, 3 };
            TArray<FVector> N; N.Init(FVector(0.f, 0.f, 1.f), 4);
            TArray<FVector2D> UV;
            UV.Add(FVector2D(0.5f, 0.5f));
            UV.Add(FVector2D(0.5f, Sy < 0.f ? 0.f : 1.f));
            UV.Add(FVector2D(1.f, Sy < 0.f ? 0.f : 1.f));
            UV.Add(FVector2D(1.f, 0.5f));
            TArray<FLinearColor> C; C.Init(FLinearColor::White, 4);

            auto* Mesh = NewObject<UProceduralMeshComponent>(Owner, *FString::Printf(TEXT("GearboxElevon%d_%d"), Side, Design));
            Owner->AddInstanceComponent(Mesh);
            Mesh->SetupAttachment(ElevonPivot);
            Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Mesh->SetCastShadow(true);
            Mesh->bNeverDistanceCull = true;
            Mesh->RegisterComponent();
            Mesh->CreateMeshSection_LinearColor(0, V, T, N, UV, C, {}, false);
            if (auto* Mat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Birds/M_KestrelTail")))
                Mesh->SetMaterial(0, Mat);
        }

        if (Side < 0) { if (OutLeftTailV) *OutLeftTailV = VNode; if (OutLeftElevon) *OutLeftElevon = ElevonPivot; }
        else          { if (OutRightTailV) *OutRightTailV = VNode; if (OutRightElevon) *OutRightElevon = ElevonPivot; }
    }
}

// Shared by the common kestrel (Design 2) and the articulated common kestrel
// (Design 7): the authored fuselage static mesh plus the fanned tail membrane.
void BuildKestrelBodyAndTail(AActor* Owner, USceneComponent* RavenRoot, USceneComponent* TailPivot, int32 Design)
{
    auto* Fuselage = NewObject<UStaticMeshComponent>(Owner, *FString::Printf(TEXT("KestrelFuselage_%d"), Design));
    Owner->AddInstanceComponent(Fuselage);
    Fuselage->SetupAttachment(RavenRoot);
    Fuselage->SetRelativeLocation(FVector(KestrelNoseX, 0.f, 0.f));
    Fuselage->SetRelativeRotation(FRotator(0, 180, 0));
    Fuselage->SetRelativeScale3D(FVector(KestrelFuselageXScale, KestrelFuselageYScale, KestrelFuselageHeightScale));
    Fuselage->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    Fuselage->SetCastShadow(true);
    Fuselage->bNeverDistanceCull = true;
    if (auto* FusMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Birds/SM_KestrelFuselage")))
        Fuselage->SetStaticMesh(FusMesh);
    if (auto* FusMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Birds/M_KestrelFuselage")))
        Fuselage->SetMaterial(0, FusMat);
    Fuselage->RegisterComponent();

    BuildKestrelTail(Owner, TailPivot, Design);
}
}

// ---------------------------------------------------------------------------
// AetherManta (Design 6) geometry — extracted from Tools/_aether-manta.svg.
// The SVG's "right side" group holds only the right half of each symmetric part;
// the sagittal centreline runs nose -> tail tip, so mirroring the half across it
// reconstructs the full shape.  1 SVG unit = 0.1283 cm (the same scale as the
// fin's 100-unit -> 47.7 cm half-span, mantaGeometryScale).
// ---------------------------------------------------------------------------
constexpr float MantaNoseX = 17.f;                // nose forward of the shoulder (fin root 15 cm aft of nose)
constexpr float MantaTailRootX = 17.f - 27.28f;   // tail base (SVG tail root 27.28 cm aft of nose)

static constexpr int32 MantaFuselageCount = 24;
static const FVector2D MantaFuselage[] = {
    FVector2D(-0.00f,0.00f), FVector2D(-4.65f,9.02f), FVector2D(-5.36f,10.37f), FVector2D(-6.28f,10.18f),
    FVector2D(-9.49f,9.49f), FVector2D(-11.59f,9.03f), FVector2D(-13.88f,8.54f), FVector2D(-18.65f,7.51f),
    FVector2D(-20.94f,7.01f), FVector2D(-24.81f,6.16f), FVector2D(-26.21f,5.85f), FVector2D(-27.41f,5.56f),
    FVector2D(-27.30f,0.04f),
    FVector2D(-27.41f,-5.56f), FVector2D(-26.21f,-5.85f), FVector2D(-24.81f,-6.16f), FVector2D(-20.94f,-7.01f),
    FVector2D(-18.65f,-7.51f), FVector2D(-16.26f,-8.02f), FVector2D(-11.59f,-9.03f), FVector2D(-9.49f,-9.49f),
    FVector2D(-6.28f,-10.18f), FVector2D(-5.36f,-10.37f), FVector2D(-4.65f,-9.02f),
};

static constexpr int32 MantaTailCount = 38;
static const FVector2D MantaTail[] = {   // tail-root origin (root at 0,0)
    FVector2D(0.00f,0.00f), FVector2D(-0.88f,7.11f), FVector2D(-1.75f,8.55f), FVector2D(-3.71f,11.33f),
    FVector2D(-4.73f,12.66f), FVector2D(-6.71f,15.19f), FVector2D(-6.97f,14.89f), FVector2D(-8.75f,12.90f),
    FVector2D(-10.05f,11.55f), FVector2D(-12.94f,8.90f), FVector2D(-14.30f,7.93f), FVector2D(-17.88f,6.02f),
    FVector2D(-19.67f,5.28f), FVector2D(-23.68f,4.10f), FVector2D(-26.05f,3.62f), FVector2D(-35.05f,2.41f),
    FVector2D(-42.26f,1.72f), FVector2D(-56.71f,0.65f), FVector2D(-62.57f,0.30f), FVector2D(-68.09f,-0.00f),
    FVector2D(-62.57f,-0.31f), FVector2D(-56.71f,-0.66f), FVector2D(-42.26f,-1.73f), FVector2D(-35.05f,-2.42f),
    FVector2D(-26.05f,-3.63f), FVector2D(-23.68f,-4.11f), FVector2D(-19.67f,-5.29f), FVector2D(-17.88f,-6.03f),
    FVector2D(-14.30f,-7.94f), FVector2D(-12.94f,-8.91f), FVector2D(-10.05f,-11.55f), FVector2D(-8.75f,-12.91f),
    FVector2D(-6.97f,-14.89f), FVector2D(-6.71f,-15.20f), FVector2D(-4.73f,-12.67f), FVector2D(-3.71f,-11.34f),
    FVector2D(-1.75f,-8.56f), FVector2D(-0.88f,-7.12f),
};

static const FLinearColor MantaWhite(.95f, .95f, .95f);   // membrane: wings + tail + body
static const FLinearColor MantaAdorn(1.f, .98f, .45f);    // yellow SVG adornment

// Tail membrane — the FULL SVG "tail membrane" outline (MantaTail), a single flat
// white panel hinged at the tail base. The physics tail is a rigid membrane panel
// (mantaTailLoads), so the visual is one rigid panel too: it pitches with the
// elevator but does not segment/bend. A yellow centre stripe carries the SVG
// adornment down the tail axis.
static void BuildMantaTail(AActor* Owner, USceneComponent* TailPivot,
    TArray<TObjectPtr<USceneComponent>>* OutSegs,
    UProceduralMeshComponent** OutMesh, FMantaTailMeshData* OutData)
{
    if (OutSegs) OutSegs->Reset();
    if (OutMesh) *OutMesh = nullptr;
    if (OutData) *OutData = FMantaTailMeshData();
    TArray<FVector> Outline; Outline.Reserve(MantaTailCount);
    for (int32 I = 0; I < MantaTailCount; ++I)
        Outline.Add(FVector(MantaTail[I].X, MantaTail[I].Y, 0.f));
    // Upper half-edge of the tail outline (root -> tip) for local half-widths.
    auto UpperY = [](double X) -> double
    {
        for (int32 I = 1; I <= MantaTailCount / 2; ++I)
        {
            if (X <= MantaTail[I - 1].X && X >= MantaTail[I].X)
            {
                const double T = (MantaTail[I - 1].X - X) /
                    FMath::Max(1.e-9, MantaTail[I - 1].X - MantaTail[I].X);
                return MantaTail[I].Y + T * (MantaTail[I - 1].Y - MantaTail[I].Y);
            }
        }
        return 0.0;
    };
    // Tapered yellow centre stripe: the half-width follows the membrane taper
    // (35% of the local half-width, capped at 0.7 cm) so the stripe never pokes
    // past the white membrane near the tip — the constant-width band used to
    // overshoot the tapering fin and read as a stray yellow sliver while the
    // tail whipped.
    static const double StripeX[] = { 0.0, -8.0, -16.0, -26.0, -35.0, -45.0, -56.0, -68.09 };
    constexpr int32 StripeN = 8;
    TArray<FVector> Stripe; Stripe.Reserve(2 * StripeN);
    for (double X : StripeX)
    {
        const double W = FMath::Min(0.7, 0.35 * UpperY(X));
        Stripe.Add(FVector(X, W, 0.f));
    }
    for (int32 I = StripeN - 1; I >= 0; --I)
        Stripe.Add(FVector(StripeX[I], -Stripe[I].Y, 0.f));
    // Chevron band at the tail base, echoing the wing painting's diagonal sweep
    // as it exits the fuselage onto the tail.
    TArray<FVector> Chevron;
    Chevron.Add(FVector(0.f, -6.2f, 0.f));
    Chevron.Add(FVector(-4.f, -4.4f, 0.f));
    Chevron.Add(FVector(-9.f, -2.2f, 0.f));
    Chevron.Add(FVector(-13.f, -0.6f, 0.f));
    Chevron.Add(FVector(-16.f, 0.f, 0.f));
    Chevron.Add(FVector(-13.f, 0.6f, 0.f));
    Chevron.Add(FVector(-9.f, 2.2f, 0.f));
    Chevron.Add(FVector(-4.f, 4.4f, 0.f));
    Chevron.Add(FVector(0.f, 6.2f, 0.f));

    FShardMesh Mesh;
    Mesh.MaterialPath = TEXT("/Game/Birds/M_WingMembrane");
    Mesh.FlatPolygon(Outline, 0.f, MantaWhite);
    Mesh.FlatPolygon(Stripe, 0.6f, MantaAdorn);
    Mesh.FlatPolygon(Chevron, 0.6f, MantaAdorn);
    UProceduralMeshComponent* PM = Mesh.Install(Owner, TailPivot, TEXT("MantaTail"));
    if (OutMesh) *OutMesh = PM;
    // Install computes the planar UVs from the undeformed positions, so capture
    // the geometry after Install. Positions/Normals are the bend base state.
    if (OutData)
    {
        OutData->Positions = Mesh.V;
        OutData->Triangles = Mesh.T;
        OutData->Normals = Mesh.N;
        OutData->UV = Mesh.UV;
        OutData->Colors = Mesh.C;
    }
}

USceneComponent* Born2FlapRaven::Build(AActor* Owner, USceneComponent* Parent,
                                        TObjectPtr<USceneComponent>& OutLeftShoulder,
                                        TObjectPtr<USceneComponent>& OutRightShoulder,
                                        TObjectPtr<USceneComponent>& OutTailPivot, int32 Design,
                                        TArray<TObjectPtr<USceneComponent>>* OutTailSegments,
                                        UProceduralMeshComponent** OutMantaTailMesh,
                                        FMantaTailMeshData* OutMantaTailData,
                                        TObjectPtr<USceneComponent>* OutLeftWrist,
                                        TObjectPtr<USceneComponent>* OutRightWrist,
                                        TObjectPtr<USceneComponent>* OutLeftTailV,
                                        TObjectPtr<USceneComponent>* OutRightTailV,
                                        TObjectPtr<USceneComponent>* OutLeftElevon,
                                        TObjectPtr<USceneComponent>* OutRightElevon)
{
    if (!Owner || !Parent)
        return nullptr;
    OutLeftShoulder = OutRightShoulder = OutTailPivot = nullptr;
    if (OutLeftWrist) *OutLeftWrist = nullptr;
    if (OutRightWrist) *OutRightWrist = nullptr;
    if (OutLeftTailV) *OutLeftTailV = nullptr;
    if (OutRightTailV) *OutRightTailV = nullptr;
    if (OutLeftElevon) *OutLeftElevon = nullptr;
    if (OutRightElevon) *OutRightElevon = nullptr;
    auto Node = [&](FName Name,USceneComponent* P,FVector Position)
    {
        auto* C = NewObject<USceneComponent>(Owner,*FString::Printf(TEXT("%s_%d"),*Name.ToString(),Design));
        Owner->AddInstanceComponent(C); C->SetupAttachment(P); C->SetRelativeLocation(Position); C->RegisterComponent();
        return C;
    };
    auto* RavenRoot = Node(TEXT("RavenCrow"),Parent,FVector::ZeroVector);
    // Tail fan pivot: the tail elevator trim pitches this node so the angle is
    // visible in the rendered bird. The pivot sits exactly at the tail's base
    // (where the fan meets the body) so it hinges there instead of swinging the
    // whole fan around the body origin and floating above/below the bird.
    const float TailRootX = (Design == 2 || Design == 7 || Design == 8 || Design == 9) ? KestrelTailRootX : (Design == 3) ? TurtleTailRootX : (Design == 6) ? MantaTailRootX : RavenTailRootX;
    auto* TailPivot = Node(TEXT("TailPivot"), RavenRoot, FVector(TailRootX, 0.f, 0.f));
    OutTailPivot = TailPivot;
    if(Design==5)
    {
        // A distinct membrane silhouette on the existing tested membrane-wing
        // aerodynamic model. The world supplies a new soaring lesson, not an
        // unvalidated claim of reconstructed prehistoric aerodynamics.
        const FLinearColor Bone(.78f,.59f,.34f), Ochre(.46f,.22f,.075f);
        FShardMesh Body;Body.MaterialPath=TEXT("/Game/Yunsha/Materials/M_Pterosaur");
        Body.Fold({42,0,8},{5,9,0},{-45,0,-5},{5,-9,0},9,Ochre);
        Body.Fold({65,0,12},{38,7,13},{20,0,20},{38,-7,13},7,Bone);
        Body.Fold({100,0,9},{48,5,10},{42,0,3},{48,-5,10},3,Bone);
        Body.Tri({45,0,17},{13,0,49},{22,0,15},Ochre);
        for(int Side:{-1,1})
        {
            Body.Tri({50,Side*5.1,15},{45,Side*7.1,16},{47,Side*6.8,12},FLinearColor(.015f,.012f,.008f));
            auto* Shoulder=Node(*FString::Printf(TEXT("PterosaurShoulder%d"),Side),RavenRoot,FVector(3,Side*1.,4));
            if(Side<0)OutLeftShoulder=Shoulder;else OutRightShoulder=Shoulder;
            FShardMesh Wing;Wing.MaterialPath=TEXT("/Game/Yunsha/Materials/M_Pterosaur");
            auto P=[Side](double X,double Y,double Z){return FVector(X,Side*Y,Z);};
            // The long wing finger and scalloped trailing membrane are modeled,
            // rather than a feather texture applied to a bird's fan.
            Wing.Fold(P(14,0,0),P(17,28,4),P(-6,73,0),P(-23,25,-2),2,Ochre);
            Wing.Tri(P(17,28,4),P(5,52,3),P(-6,73,0),Bone);
            Wing.Tri(P(-23,25,-2),P(-6,73,0),P(-24,48,-1),Ochre*.8f);
            Wing.Tri(P(-23,25,-2),P(-24,48,-1),P(-41,8,-3),Ochre*.9f);
            Wing.Tri(P(17,28,4),P(15,28,4.5),P(-6,73,.5),FLinearColor(.9f,.43f,.08f));
            Wing.Install(Owner,Shoulder,*FString::Printf(TEXT("PterosaurMembrane%d"),Side));
            Body.Tri({-35,Side*4.,-4},{-48,Side*14.,-10},{-40,Side*2.,-9},Bone);
        }
        Body.Install(Owner,RavenRoot,TEXT("PterosaurBody"));
        return RavenRoot;
    }
    if (Design == 3)
    {
        // --- Neon Turtle (the Aether Nursery's baby sea-turtle) --------------
        BuildTurtleShell(Owner, RavenRoot);
        BuildTurtleHead(Owner, RavenRoot);
        BuildTurtleHindFins(Owner, TailPivot);
        for (int Side : {-1, 1})
        {
            auto* Shoulder = Node(*FString::Printf(TEXT("TurtleShoulder%d"), Side), RavenRoot, FVector(6, Side * 29.0, 4));
            if (Side < 0) OutLeftShoulder = Shoulder; else OutRightShoulder = Shoulder;
            auto* Flipper = NewObject<UBorn2FlapWingMesh>(Owner, *FString::Printf(TEXT("TurtleFlipper%d_3"), Side));
            Owner->AddInstanceComponent(Flipper);
            Flipper->SetupAttachment(Shoulder);
            Flipper->RegisterComponent();
            Flipper->InitializeWing(Side, 3);
        }
        return RavenRoot;
    }
    if (Design == 8)
    {
        // Gearbox kestrel: the authored kestrel fuselage + a one-piece kestrel
        // wing (reusing Design 2's membrane so plumage, twist and ApplyShape stay
        // identical), but the tail is a split elevon pair instead of the fixed fan.
        // The wings are gearbox-driven at a FIXED amplitude + dihedral (flight-desk
        // only), so there is no wrist hinge / spring state here.
        auto* Fuselage = NewObject<UStaticMeshComponent>(Owner, *FString::Printf(TEXT("GearboxKestrelFuselage_%d"), Design));
        Owner->AddInstanceComponent(Fuselage);
        Fuselage->SetupAttachment(RavenRoot);
        Fuselage->SetRelativeLocation(FVector(KestrelNoseX, 0.f, 0.f));
        Fuselage->SetRelativeRotation(FRotator(0, 180, 0));
        Fuselage->SetRelativeScale3D(FVector(KestrelFuselageXScale, KestrelFuselageYScale, KestrelFuselageHeightScale));
        Fuselage->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Fuselage->SetCastShadow(true);
        Fuselage->bNeverDistanceCull = true;
        if (auto* FusMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Birds/SM_KestrelFuselage")))
            Fuselage->SetStaticMesh(FusMesh);
        if (auto* FusMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Birds/M_KestrelFuselage")))
            Fuselage->SetMaterial(0, FusMat);
        Fuselage->RegisterComponent();

        BuildGearboxKestrelTail(Owner, TailPivot, Design, OutLeftTailV, OutRightTailV, OutLeftElevon, OutRightElevon);

        for (int Side : {-1, 1})
        {
            auto* Shoulder = Node(*FString::Printf(TEXT("GearboxShoulder%d"), Side), RavenRoot, FVector(3, Side * 1., 2));
            if (Side < 0) OutLeftShoulder = Shoulder; else OutRightShoulder = Shoulder;
            auto* Wing = NewObject<UBorn2FlapWingMesh>(Owner, *FString::Printf(TEXT("GearboxWing%d_%d"), Side, Design));
            Owner->AddInstanceComponent(Wing);
            Wing->SetupAttachment(Shoulder);
            Wing->RegisterComponent();
            Wing->InitializeWing(Side, 2);   // reuse the kestrel one-piece membrane
        }
        return RavenRoot;
    }
    if (Design == 2)
    {
        // Common kestrel: the authored fuselage mesh + textured tail membrane.
        // The mesh is yawed 180 (nose forward) and scaled by the layout constants
        // above; the fuselage reaches aft past the wing TE to overlap the tail fan.
        BuildKestrelBodyAndTail(Owner, RavenRoot, TailPivot, Design);

        // Authored shoulder lowered 2 cm so the wing sits on the scaled fuselage;
        // the span offset (Side * 1) is also present in the physics.
        for (int Side : {-1, 1})
        {
            auto* Shoulder = Node(*FString::Printf(TEXT("RavenShoulder%d"), Side), RavenRoot, FVector(3, Side * 1., 2));
            if (Side < 0) OutLeftShoulder = Shoulder; else OutRightShoulder = Shoulder;
            auto* Wing = NewObject<UBorn2FlapWingMesh>(Owner, *FString::Printf(TEXT("RavenWing%d_%d"), Side, Design));
            Owner->AddInstanceComponent(Wing);
            Wing->SetupAttachment(Shoulder);
            Wing->RegisterComponent();
            Wing->InitializeWing(Side, Design);
        }
        return RavenRoot;
    }
    if (Design == 7)
    {
        // Articulated common kestrel: the same authored fuselage + tail fan as the
        // common kestrel, but each wing is split at the wrist into an INNER arm
        // wing (shoulder -> wrist) and an OUTER hand wing (wrist -> tip) hinged on
        // a spring-loaded joint. The hinge axis is PARALLEL to the bird's
        // centreline (roll about the forward X axis); ArticulatedWristAxisYawDeg is
        // the reserved sweep for future birds with a deviating articulation axis.
        BuildKestrelBodyAndTail(Owner, RavenRoot, TailPivot, Design);

        for (int Side : {-1, 1})
        {
            auto* Shoulder = Node(*FString::Printf(TEXT("RavenShoulder%d"), Side), RavenRoot, FVector(3, Side * 1., 2));
            if (Side < 0) OutLeftShoulder = Shoulder; else OutRightShoulder = Shoulder;

            // Inner arm wing hangs from the flap shoulder, exactly like the
            // one-piece kestrel membrane (its own spanwise twist).
            auto* InnerWing = NewObject<UBorn2FlapWingMesh>(Owner, *FString::Printf(TEXT("ArticKestrelInner%d_7"), Side));
            Owner->AddInstanceComponent(InnerWing);
            InnerWing->SetupAttachment(Shoulder);
            InnerWing->RegisterComponent();
            InnerWing->InitializeWingArticulated(Side, /*bOuter=*/false);

            // Wrist hinge: sits on the wing's origin line at the wrist span. Its
            // local X axis is parallel to the centreline (forward), so the
            // articulation is a roll. A future deviating articulation axis would
            // yaw this hinge by ArticulatedWristAxisYawDeg.
            auto* Wrist = Node(*FString::Printf(TEXT("ArticKestrelWrist%d"), Side), Shoulder,
                               FVector(0.f, Side * (KestrelWristSpanMesh * KestrelScale), 0.f));
            if (Side < 0) { if (OutLeftWrist) *OutLeftWrist = Wrist; }
            else          { if (OutRightWrist) *OutRightWrist = Wrist; }

            // Outer hand wing hangs from the wrist hinge (its own spanwise twist).
            auto* OuterWing = NewObject<UBorn2FlapWingMesh>(Owner, *FString::Printf(TEXT("ArticKestrelOuter%d_7"), Side));
            Owner->AddInstanceComponent(OuterWing);
            OuterWing->SetupAttachment(Wrist);
            OuterWing->RegisterComponent();
            OuterWing->InitializeWingArticulated(Side, /*bOuter=*/true);
        }
        return RavenRoot;
    }
    if (Design == 9)
    {
        // Gearbox + articulation kestrel: the gearbox kestrel's authored fuselage
        // and split-elevon tail, but each wing is split at the wrist into an inner
        // arm wing + a spring-folded outer hand wing (the model-7 hinge on the
        // model-8 one-motor drive). The wrist hinges are children of the flap
        // shoulders, so the crank flaps the arm wing and the spring folds the hand
        // wing — solved together in the math core.
        auto* Fuselage = NewObject<UStaticMeshComponent>(Owner, *FString::Printf(TEXT("GearboxArticFuselage_%d"), Design));
        Owner->AddInstanceComponent(Fuselage);
        Fuselage->SetupAttachment(RavenRoot);
        Fuselage->SetRelativeLocation(FVector(KestrelNoseX, 0.f, 0.f));
        Fuselage->SetRelativeRotation(FRotator(0, 180, 0));
        Fuselage->SetRelativeScale3D(FVector(KestrelFuselageXScale, KestrelFuselageYScale, KestrelFuselageHeightScale));
        Fuselage->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Fuselage->SetCastShadow(true);
        Fuselage->bNeverDistanceCull = true;
        if (auto* FusMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Birds/SM_KestrelFuselage")))
            Fuselage->SetStaticMesh(FusMesh);
        if (auto* FusMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Birds/M_KestrelFuselage")))
            Fuselage->SetMaterial(0, FusMat);
        Fuselage->RegisterComponent();

        BuildGearboxKestrelTail(Owner, TailPivot, Design, OutLeftTailV, OutRightTailV, OutLeftElevon, OutRightElevon);

        for (int Side : {-1, 1})
        {
            auto* Shoulder = Node(*FString::Printf(TEXT("GearboxArticShoulder%d"), Side), RavenRoot, FVector(3, Side * 1., 2));
            if (Side < 0) OutLeftShoulder = Shoulder; else OutRightShoulder = Shoulder;

            auto* InnerWing = NewObject<UBorn2FlapWingMesh>(Owner, *FString::Printf(TEXT("GearboxArticInner%d_%d"), Side, Design));
            Owner->AddInstanceComponent(InnerWing);
            InnerWing->SetupAttachment(Shoulder);
            InnerWing->RegisterComponent();
            InnerWing->InitializeWingArticulated(Side, /*bOuter=*/false);

            auto* Wrist = Node(*FString::Printf(TEXT("GearboxArticWrist%d"), Side), Shoulder,
                               FVector(0.f, Side * (KestrelWristSpanMesh * KestrelScale), 0.f));
            if (Side < 0) { if (OutLeftWrist) *OutLeftWrist = Wrist; }
            else          { if (OutRightWrist) *OutRightWrist = Wrist; }

            auto* OuterWing = NewObject<UBorn2FlapWingMesh>(Owner, *FString::Printf(TEXT("GearboxArticOuter%d_%d"), Side, Design));
            Owner->AddInstanceComponent(OuterWing);
            OuterWing->SetupAttachment(Wrist);
            OuterWing->RegisterComponent();
            OuterWing->InitializeWingArticulated(Side, /*bOuter=*/true);
        }
        return RavenRoot;
    }
    if (Design == 6)
    {
        // AetherManta — faithful to Tools/_aether-manta.svg. The "fuselage
        // membrane" (right half, mirrored across the sagittal centreline) is the
        // slender central lifting body; the "tail membrane" (right half, mirrored)
        // is the long tapering tail fin. Body and tail are single thin white
        // membranes; the tail is segmented so it bends like a whip; a yellow
        // adornment accents the head, tail and (via the wing mesh) the fins.
        auto Shifted = [](const FVector2D* Src, int32 N, float XShift)
        {
            TArray<FVector> Out; Out.Reserve(N);
            for (int32 I = 0; I < N; ++I) Out.Add(FVector(Src[I].X + XShift, Src[I].Y, 0.f));
            return Out;
        };

        // Lifting body: one flat white disc from the SVG fuselage outline.
        FShardMesh Body; Body.MaterialPath = TEXT("/Game/Birds/M_WingMembrane");
        Body.FlatPolygon(Shifted(MantaFuselage, MantaFuselageCount, MantaNoseX), 0.f, MantaWhite);
        // Symmetric yellow cephalic accent on the head.
        {
            TArray<FVector> Adorn;
            Adorn.Add(FVector(MantaNoseX - 0.5f, 0.f, 0.f));
            Adorn.Add(FVector(MantaNoseX - 6.f, 5.5f, 0.f));
            Adorn.Add(FVector(MantaNoseX - 11.f, 0.f, 0.f));
            Adorn.Add(FVector(MantaNoseX - 6.f, -5.5f, 0.f));
            Body.FlatPolygon(Adorn, 1.2f, MantaAdorn);
        }
        // Inboard continuation of the wing painting across the fuselage disc:
        // the SVG band crosses the body between the fin roots, so the paint
        // polygon's V<0 portion (constant root-section chord, the fin is
        // straight near the root) is mapped onto the body in cm and mirrored
        // for both halves — each side clipped at the sagittal centreline so
        // the two halves meet without double-drawing. Raised 1.2 cm above the
        // white disc like the head accent.
        for (int32 Side : {-1, 1})
        {
            TArray<FVector2D> Band;
            Born2FlapMantaPaint::ClipV(-8.0 / 47.7, 0.0, Band);
            if (Band.Num() < 3) continue;
            TArray<FVector> Pts; Pts.Reserve(Band.Num());
            for (const FVector2D& P : Band)
            {
                const double LE = 22.5874, TE = -24.6188;   // fin root section (wing units)
                const double X = 2.0 + 0.477 * (LE + P.X * (TE - LE));
                const double Y = Side * (8.0 + 47.7 * P.Y);
                Pts.Add(FVector(X, Y, 0.f));
            }
            Body.FlatPolygon(Pts, 1.2f, MantaAdorn);
        }
        Body.Install(Owner, RavenRoot, TEXT("MantaBody"));

        // Tail membrane — hinged at the tail base and segmented into a whip.
        BuildMantaTail(Owner, TailPivot, OutTailSegments, OutMantaTailMesh, OutMantaTailData);

        for (int Side : {-1, 1})
        {
            auto* Shoulder = Node(*FString::Printf(TEXT("MantaShoulder%d"), Side), RavenRoot, FVector(2, Side * 8., 0));
            if (Side < 0) OutLeftShoulder = Shoulder; else OutRightShoulder = Shoulder;
            auto* Wing = NewObject<UBorn2FlapWingMesh>(Owner, *FString::Printf(TEXT("MantaWing%d_6"), Side));
            Owner->AddInstanceComponent(Wing);
            Wing->SetupAttachment(Shoulder);
            Wing->RegisterComponent();
            Wing->InitializeWing(Side, 6);
        }
        return RavenRoot;
    }

    FShardMesh BodyMesh;
    BodyMesh.MaterialPath = TEXT("/Game/Birds/M_RavenShard");
    // A narrow architectural shoulder and keel, angular crow brow and spear beak.
    BodyMesh.Fold({55,0,7},{12,14,1},{-63,0,-3},{12,-14,1},8,Ink);
    BodyMesh.Fold({40,0,5},{8,-10,-2},{-50,0,-12},{8,10,-2},-8,Slate*.55f);
    BodyMesh.Fold({54,0,15},{34,11,13},{17,0,18},{34,-11,13},6,Slate);
    BodyMesh.Tri({70,0,9},{47,7,12},{49,0,17},Edge);
    BodyMesh.Tri({70,0,9},{49,0,17},{47,-7,12},Slate);
    BodyMesh.Tri({70,0,9},{47,-7,12},{47,7,12},Ink);
    // Layered scapular shards run aft along the spine.
    for (int Side : {-1,1})
    {
        for (int I=0; I<5; ++I)
        {
            const float X=16-I*10, Y=Side*(5+I*.65f);
            BodyMesh.Fold({X+12,Y*.65,13-I*2.f},{X+1,Y+Side*4,7.-I},
                          {X-29,Y*.7,2.-I},{X-2,Y*.25,10.-I},2, I%2 ? Slate : Ink);
        }
        // Small inset amber eye is a triangle, not a luminous sphere.
        BodyMesh.Tri({43,Side*8.8,16},{37,Side*10.4,17},{40,Side*10.,14},FLinearColor(.34,.19,.055));
        FShardMesh Tail;
        Tail.Mode = FShardMesh::EMode::Tail;
        Tail.MaterialPath = TEXT("/Game/Birds/M_RavenShard");
        // Fanned delta tail: shallow anhedral, spread to a wide trailing edge,
        // so the tail reads as a fan rather than a single backward spike.
        auto TP = [Side](double X,double Y) { return FVector(X - RavenTailRootX,Side*Y,1-Y*FMath::Tan(FMath::DegreesToRadians(12.))); };
        Tail.Tri(TP(-61,0),TP(-112,22),TP(-112,0),Slate);
        Tail.Tri(TP(-64,0),TP(-107,17),TP(-107,0),Ink);
        Tail.Install(Owner,TailPivot,*FString::Printf(TEXT("RavenTail%d_%d"),Side,Design));
        auto* Shoulder=Node(*FString::Printf(TEXT("RavenShoulder%d"),Side),RavenRoot,FVector(3,Side*11,10));
        if (Side<0) OutLeftShoulder=Shoulder; else OutRightShoulder=Shoulder;
        auto* Wing=NewObject<UBorn2FlapWingMesh>(Owner,*FString::Printf(TEXT("RavenWing%d_%d"),Side,Design));
        Owner->AddInstanceComponent(Wing);
        Wing->SetupAttachment(Shoulder);
        Wing->RegisterComponent();
        Wing->InitializeWing(Side,Design);
    }
    BodyMesh.Install(Owner,RavenRoot,*FString::Printf(TEXT("RavenBody%d"),Design));
    return RavenRoot;
}

// ---------------------------------------------------------------------------
// Dune (Design 10) — a four-wing helicopter-dragonfly ornithopter. Long narrow
// tapered membranes (root 70 mm → tip 20 mm over a 48 cm half-span, matching
// duneWing in MathCore/src/Born2Flap/Math/Model.hs) hang from FOUR shoulders:
// a front pair (+x, back-swept) and a back pair (−x, back-swept), counter-
// rotating like a dragonfly's fore/hind wings. No tail fan — the tapered,
// segmented abdomen IS the tail. The fuselage is a long narrow dragonfly with
// a domed head and two large compound eyes.
// ---------------------------------------------------------------------------
static const FLinearColor DuneBody(.04f,.20f,.15f), DuneBodyLight(.10f,.34f,.26f),
                         DuneEye(.12f,.68f,.45f), DuneWing(.30f,.72f,.62f);
static constexpr float DuneFrontMountX = 8.5f;   // +nose (wsMountX 0.085 m)
static constexpr float DuneBackMountX  = -11.5f; // -tail (wsMountX -0.115 m)

USceneComponent* Born2FlapRaven::BuildDune(AActor* Owner, USceneComponent* Parent,
                                           TObjectPtr<USceneComponent>& OutFrontLeftShoulder,
                                           TObjectPtr<USceneComponent>& OutFrontRightShoulder,
                                           TObjectPtr<USceneComponent>& OutBackLeftShoulder,
                                           TObjectPtr<USceneComponent>& OutBackRightShoulder)
{
    if (!Owner || !Parent)
        return nullptr;
    OutFrontLeftShoulder = OutFrontRightShoulder = OutBackLeftShoulder = OutBackRightShoulder = nullptr;
    auto Node = [&](FName Name, USceneComponent* P, FVector Position)
    {
        auto* C = NewObject<USceneComponent>(Owner, *FString::Printf(TEXT("%s_10"), *Name.ToString()));
        Owner->AddInstanceComponent(C); C->SetupAttachment(P); C->SetRelativeLocation(Position); C->RegisterComponent();
        return C;
    };
    auto* DuneRoot = Node(TEXT("Dune"), Parent, FVector::ZeroVector);

    // Long narrow tapered wing membrane, 7 cm root chord to 2 cm tip chord over
    // the 48 cm half-span (duneWing's four stations); mirrored across the
    // sagittal plane for the left wing. The leading edge is STRAIGHT (unswept) —
    // the dragonfly's four perpendicular membranes — and only the +4° net mount
    // sweep (shoulder yaw) back-sweeps the whole wing.
    auto BuildWing = [&](USceneComponent* Shoulder, int32 Side, FName Name)
    {
        TArray<FVector> Outline;
        // X is negated vs the body +X (nose): negative-X is AFT (the chord runs
        // aft from the straight LE), matching duneWing's zero `le` offsets.
        // A positive-X leading edge here rendered a FORWARD sweep (removed).
        Outline.Add(FVector(0.0f, 0.0f, 0.0f));       // LE root (straight)
        Outline.Add(FVector(0.0f, 16.0f, 0.0f));      // LE 33%
        Outline.Add(FVector(0.0f, 32.0f, 0.0f));      // LE 66%
        Outline.Add(FVector(0.0f, 48.0f, 0.0f));      // LE tip (straight, unswept)
        Outline.Add(FVector(-2.0f, 48.0f, 0.0f));     // TE tip (2 cm chord)
        Outline.Add(FVector(-3.4f, 32.0f, 0.0f));     // TE 66% (3.4 cm chord)
        Outline.Add(FVector(-5.2f, 16.0f, 0.0f));     // TE 33% (5.2 cm chord)
        Outline.Add(FVector(-7.0f, 0.0f, 0.0f));      // TE root (7 cm chord)
        for (FVector& P : Outline) P.Y = Side * P.Y;
        FShardMesh Wing;
        Wing.MaterialPath = TEXT("/Game/Birds/M_WingMembrane");
        Wing.FlatPolygon(Outline, 0.f, DuneWing);
        Wing.Install(Owner, Shoulder, Name);
    };

    // ---- Fuselage: domed head + thorax + segmented tapering abdomen. ----
    FShardMesh Body;
    Body.MaterialPath = TEXT("/Game/Birds/M_RavenShard");
    Body.Fold({12,0,3},{9,3,5},{-1,0,6},{9,-3,5},3,DuneBodyLight);   // head dome
    Body.Fold({18,0,2},{11,2,3},{7,0,1},{11,-2,3},1,DuneBody);       // brow
    Body.Fold({0,0,3},{3,4,2},{-10,0,2},{3,-4,2},2,DuneBody);        // thorax
    Body.Fold({-8,0,1},{-5,2,0},{-22,0,-1},{-5,-2,0},1,DuneBodyLight);  // abdomen seg 1
    Body.Fold({-18,0,0},{-15,1,-1},{-32,0,-2},{-15,-1,-1},1,DuneBody);   // abdomen seg 2
    Body.Fold({-28,0,-1},{-25,1,-2},{-40,0,-3},{-25,-1,-2},1,DuneBodyLight); // abdomen seg 3
    Body.Fold({-36,0,-2},{-33,1,-3},{-46,0,-4},{-33,-1,-3},0,DuneBody);  // abdomen point
    for (int Side : {-1, 1})
    {
        Body.Tri({13,Side*2.2f,4},{9,Side*4.6f,5},{15,Side*4.2f,3},DuneEye);
        Body.Tri({11,Side*3.2f,5},{6,Side*5.4f,5},{13,Side*5.0f,3},DuneEye*.72f);
    }
    Body.Install(Owner, DuneRoot, TEXT("DuneBody"));

    // ---- Four wings on four distinct mount points. ----
    for (int Side : {-1, 1})
    {
        auto* Front = Node(*FString::Printf(TEXT("DuneFrontShoulder%d"), Side), DuneRoot, FVector(DuneFrontMountX, Side * 1.0f, 2));
        if (Side < 0) OutFrontLeftShoulder = Front; else OutFrontRightShoulder = Front;
        BuildWing(Front, Side, *FString::Printf(TEXT("DuneFrontWing%d"), Side));

        auto* Back = Node(*FString::Printf(TEXT("DuneBackShoulder%d"), Side), DuneRoot, FVector(DuneBackMountX, Side * 1.0f, 2));
        if (Side < 0) OutBackLeftShoulder = Back; else OutBackRightShoulder = Back;
        BuildWing(Back, Side, *FString::Printf(TEXT("DuneBackWing%d"), Side));
    }
    return DuneRoot;
}

USceneComponent* Born2FlapRaven::BuildArthur(AActor* Owner, USceneComponent* Parent,
                                             TObjectPtr<USceneComponent>& OutLeftShoulder,
                                             TObjectPtr<USceneComponent>& OutRightShoulder,
                                             TObjectPtr<USceneComponent>& OutNeckPivot,
                                             TObjectPtr<USceneComponent>& OutLeftLeg,
                                             TObjectPtr<USceneComponent>& OutRightLeg,
                                             UProceduralMeshComponent** OutLeftWing,
                                             UProceduralMeshComponent** OutRightWing,
                                             FMantaTailMeshData* OutLeftWingData,
                                             FMantaTailMeshData* OutRightWingData,
                                             TArray<float>* OutLeftWingWeight,
                                             TArray<float>* OutRightWingWeight,
                                             UProceduralMeshComponent** OutLeftArmFoam,
                                             UProceduralMeshComponent** OutRightArmFoam,
                                             FMantaTailMeshData* OutLeftArmFoamData,
                                             FMantaTailMeshData* OutRightArmFoamData)
{
    if (!Owner || !Parent)
        return nullptr;
    OutLeftShoulder = OutRightShoulder = OutNeckPivot = OutLeftLeg = OutRightLeg = nullptr;
    if (OutLeftWing) *OutLeftWing = nullptr;
    if (OutRightWing) *OutRightWing = nullptr;
    if (OutLeftWingData) *OutLeftWingData = FMantaTailMeshData();
    if (OutRightWingData) *OutRightWingData = FMantaTailMeshData();
    if (OutLeftWingWeight) OutLeftWingWeight->Reset();
    if (OutRightWingWeight) OutRightWingWeight->Reset();
    if (OutLeftArmFoam) *OutLeftArmFoam = nullptr;
    if (OutRightArmFoam) *OutRightArmFoam = nullptr;
    if (OutLeftArmFoamData) *OutLeftArmFoamData = FMantaTailMeshData();
    if (OutRightArmFoamData) *OutRightArmFoamData = FMantaTailMeshData();
    auto Node = [&](FName Name, USceneComponent* P, FVector Position)
    {
        auto* C = NewObject<USceneComponent>(Owner, *FString::Printf(TEXT("%s_11"), *Name.ToString()));
        Owner->AddInstanceComponent(C); C->SetupAttachment(P); C->SetRelativeLocation(Position); C->RegisterComponent();
        return C;
    };
    auto* ArthurRoot = Node(TEXT("Arthurdactylus"), Parent, FVector::ZeroVector);

    // Weathered leather hide + bone, dusky forward-swept membrane, foam padding.
    const FLinearColor Hide(.52f, .42f, .30f), HideLight(.66f, .55f, .42f);
    const FLinearColor Bone(.78f, .70f, .55f), Membrane(.45f, .40f, .55f), Eye(.015f, .012f, .008f);
    const FLinearColor Foam(.66f, .62f, .54f);

    // ---- Forward-swept wing membrane (half-span 225 cm = 4.5 m full span). ----
    // The wing membrane is taken VERBATIM from the SVG "WING MEMBRANE" layer
    // (path3924) — a forward-swept planform with a rounded, recurved crescent
    // tip. Each vertex is sampled off the SVG cubic curves, so the roundness
    // and the exact sweep of the original are preserved (no hand-tapering).
    // Coordinate map: mesh +X = SVG forward (-X), mesh +Y = span (SVG -Y),
    // root chord 66 cm, half-span 225 cm (4.5 m full span). The leading edge
    // sweeps FORWARD (+X) outboard, matching arthurWing's NEGATIVE ssLeadX
    // (mesh X is negated vs the body +X nose, the same rule BuildDune documents).
    static const FVector2D ArthurMembrane[] = {
        FVector2D(  0.0f,   0.0f), FVector2D(  8.5f,  38.8f), FVector2D( 24.5f, 115.9f),
        FVector2D( 25.0f, 159.8f), FVector2D( 20.8f, 195.3f), FVector2D(  9.9f, 225.0f),
        FVector2D(  9.7f, 224.7f), FVector2D(  9.4f, 223.9f), FVector2D(  9.0f, 222.7f),
        FVector2D(  8.4f, 221.2f), FVector2D(  7.8f, 219.5f), FVector2D(  7.3f, 217.8f),
        FVector2D(  6.8f, 216.1f), FVector2D(  6.5f, 214.6f), FVector2D(  6.0f, 210.5f),
        FVector2D(  5.7f, 206.3f), FVector2D(  5.6f, 202.0f), FVector2D(  5.6f, 197.8f),
        FVector2D(  5.7f, 193.6f), FVector2D(  5.7f, 189.3f), FVector2D(  5.6f, 185.1f),
        FVector2D(  5.4f, 180.9f), FVector2D(  4.5f, 169.9f), FVector2D(  3.4f, 159.0f),
        FVector2D(  2.1f, 148.0f), FVector2D(  0.6f, 137.0f), FVector2D( -1.2f, 126.1f),
        FVector2D( -3.1f, 115.2f), FVector2D( -5.2f, 104.4f), FVector2D( -7.5f,  93.7f),
        FVector2D( -9.1f,  87.2f), FVector2D(-10.6f,  80.7f), FVector2D(-12.3f,  74.3f),
        FVector2D(-14.2f,  67.9f), FVector2D(-16.2f,  61.7f), FVector2D(-18.6f,  55.5f),
        FVector2D(-21.2f,  49.5f), FVector2D(-24.2f,  43.5f), FVector2D(-25.5f,  41.2f),
        FVector2D(-26.8f,  39.0f), FVector2D(-28.1f,  36.8f), FVector2D(-29.5f,  34.6f),
        FVector2D(-30.8f,  32.5f), FVector2D(-32.2f,  30.5f), FVector2D(-33.5f,  28.6f),
        FVector2D(-34.9f,  26.7f), FVector2D(-36.5f,  24.7f), FVector2D(-38.1f,  22.8f),
        FVector2D(-39.8f,  21.0f), FVector2D(-41.4f,  19.3f), FVector2D(-43.1f,  17.7f),
        FVector2D(-44.8f,  16.2f), FVector2D(-46.6f,  14.9f), FVector2D(-48.4f,  13.6f),
        FVector2D(-50.8f,  12.3f), FVector2D(-53.5f,  11.0f), FVector2D(-56.5f,   9.8f),
        FVector2D(-59.4f,   8.7f), FVector2D(-62.0f,   7.8f), FVector2D(-64.1f,   7.1f),
        FVector2D(-65.6f,   6.6f), FVector2D(-66.1f,   6.4f),
    };

    // ---- Body fuselage stations, lofted from the SVG "body side" (path1) and
    // "body top" (path2936) layers: { X(cm, front +, tail -), zTop(back), zBot(belly),
    // halfWidth }. Sampled + normalised off the two profiles exactly like the head
    // loft below, replacing the old Fold approximation.
    static const FVector4 ArthurBodyStn[] = {
        FVector4(-45.0f,  0.00f,  0.00f,  0.00f),
        FVector4(-41.3f,  0.50f, -0.50f,  0.93f),
        FVector4(-37.6f,  1.00f, -1.00f,  1.87f),
        FVector4(-33.7f,  1.50f, -1.50f,  2.80f),
        FVector4(-30.0f,  2.00f, -2.00f,  3.75f),
        FVector4(-26.3f,  2.30f, -2.50f,  4.68f),
        FVector4(-22.4f,  2.60f, -3.00f,  5.59f),
        FVector4(-18.7f,  2.80f, -3.50f,  6.26f),
        FVector4(-15.0f,  3.20f, -4.20f,  6.93f),
        FVector4(-11.3f,  3.60f, -4.80f,  7.60f),
        FVector4( -7.6f,  4.00f, -5.40f,  8.27f),
        FVector4( -3.7f,  4.40f, -5.90f,  8.94f),
        FVector4(  0.0f,  4.70f, -6.20f,  9.61f),
        FVector4(  3.7f,  4.80f, -6.40f,  9.80f),
        FVector4(  7.6f,  4.50f, -6.00f,  7.89f),
        FVector4( 11.3f,  3.50f, -4.50f,  5.70f),
        FVector4( 15.0f,  2.00f,  2.00f,  0.00f),
    };

    // Foam pad outlines in wing-local coords (chord X, span Y), sampled off the
    // SVG "arm foam patch" (path3926) and "legs foam patch" (path3948) layers —
    // the same wing-layer coordinate map as the membrane above.
    static const FVector2D ArthurArmFoam[] = {
        FVector2D( -1.85f,  -2.92f), FVector2D( -5.46f,  15.83f), FVector2D( -1.03f,  27.92f),
        FVector2D( 10.16f,  43.82f), FVector2D( 15.86f,  71.43f), FVector2D( 17.75f,  74.28f),
        FVector2D( 16.57f,  81.17f), FVector2D( 12.51f,  71.14f), FVector2D(  2.83f,  46.69f),
        FVector2D(-16.24f,  18.05f), FVector2D(-16.61f,  15.88f), FVector2D(-13.62f,  -7.38f),
    };
    static const FVector2D ArthurLegsFoam[] = {
        FVector2D(-27.86f, -11.10f), FVector2D(-37.55f,   2.28f), FVector2D(-39.58f,   2.24f),
        FVector2D(-42.24f,   2.43f), FVector2D(-45.42f,   2.82f), FVector2D(-49.02f,   3.36f),
        FVector2D(-52.93f,   4.02f), FVector2D(-57.04f,   4.75f), FVector2D(-61.23f,   5.51f),
        FVector2D(-65.40f,   6.26f), FVector2D(-69.44f,   6.97f), FVector2D(-73.23f,   7.58f),
        FVector2D(-78.90f,   5.57f), FVector2D(-78.07f,  12.12f), FVector2D(-72.55f,   8.19f),
        FVector2D(-33.85f,   4.79f), FVector2D(-20.12f,  -7.85f),
    };

    // Reflex region: the forward-swept inboard wing carries a strong reflexed
    // trailing edge (the tailless pterosaur's "tail", driven by the legs). It is
    // rendered as a chordwise+spanwise warp of the membrane so the reflex is
    // VISIBLE on the model (and verifiable): the inboard trailing edge rises
    // ~9 cm, fading to zero at the leading edge and past 72% span (matching
    // arthurWing's reflexBlend = max 0 (1 - f/0.72)).
    const float ReflexLift = 18.0f;   // cm of TE rise at the root (STATIC inboard reflex)
    const float ArthurWaistCm = 90.0f;      // waist attachment = 40% of the 225 cm half-span
    const float ArthurHalfSpanCm = 225.0f;  // half-span
    // Single shared waist anchor + C1 smoothstep: a taut membrane cannot kink, so
    // every reflex field (static inboard + leg outboard) must meet the waist with
    // no slope discontinuity — the old hard `max(0,..)`/`gate` step is what read as
    // the tip->shoulder crease.
    auto Smooth01 = [](float t) { t = FMath::Clamp(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); };
    // Inboard tail reflex: 1 at the root -> 0 at the waist (smooth).
    auto InboardReflex = [&](float SpanY) { return Smooth01(1.0f - FMath::Abs(SpanY) / ArthurWaistCm); };
    // Outboard leg reflex: 0 at the waist -> 1 at the tip (smooth).
    auto OutboardReflex = [&](float SpanY) { return Smooth01((FMath::Abs(SpanY) - ArthurWaistCm) / (ArthurHalfSpanCm - ArthurWaistCm)); };
    // Chordwise reflex hinge: the reflex is a FLAP hinged at the WAIST (mid of
    // the root chord, X = -33 cm = where the legs begin), NOT a chordwise warp
    // rising from the leading edge. Everything from the leading edge (X > 0) back
    // to the waist stays FIXED/flat; only the hind edge aft of the waist rises to
    // full reflex at the trailing edge — placing the reflex CREASE at the waist.
    auto ChordFrac = [](float X) { return FMath::Clamp((-X - 33.0f) / 33.0f, 0.0f, 1.0f); };
    auto BuildWing = [&](USceneComponent* Shoulder, int32 Side, FName Name,
                         UProceduralMeshComponent** OutMesh, FMantaTailMeshData* OutData, TArray<float>* OutWeight,
                         UProceduralMeshComponent** OutArmFoam, FMantaTailMeshData* OutArmFoamData)
    {
        TArray<FVector> Outline;
        Outline.Reserve(UE_ARRAY_COUNT(ArthurMembrane));
        for (const FVector2D& P : ArthurMembrane)
        {
            float reflexSpan = InboardReflex(P.Y);  // static: root->waist, smooth (no kink)
            // Chord fraction: leading edge (X>0) -> 0, trailing edge (X<0) -> 1,
            // normalised by the root chord (~66 cm membrane chord).
            float chordFrac = ChordFrac(P.X);
            float z = ReflexLift * reflexSpan * chordFrac;
            Outline.Add(FVector(P.X, Side * P.Y, z));
        }
        FShardMesh Wing;
        Wing.MaterialPath = TEXT("/Game/Birds/M_WingMembrane");
        // Triangulate in the XY plane, keeping the warped reflex Z on the vertices.
        TArray<int32> Tris;
        Born2FlapTri::Triangulate(Outline, Tris);
        for (int32 I = 0; I + 2 < Tris.Num(); I += 3)
            Wing.Tri(Outline[Tris[I]], Outline[Tris[I+1]], Outline[Tris[I+2]], Membrane);
        UProceduralMeshComponent* PM = Wing.Install(Owner, Shoulder, Name);
        if (OutMesh) *OutMesh = PM;
        // Capture the undeformed geometry (the static reflex warp is the base
        // state) so the pawn can re-raise/lower the trailing edge per frame as the
        // legs deflect. Positions/Normals come straight from the double-sided build.
        if (OutData)
        {
            OutData->Positions = Wing.V;
            OutData->Triangles = Wing.T;
            OutData->Normals = Wing.N;
            OutData->UV = Wing.UV;
            OutData->Colors = Wing.C;
        }
        // Per-vertex reflex weight = spanFade(|Y|) * chordFrac. Each emitted vertex
        // (front + back, doubled by FShardMesh::Tri) maps back to an outline point
        // by (X, |Y|), so the weight applies to both faces identically.
        if (OutWeight)
        {
            OutWeight->Reset();
            OutWeight->Reserve(Wing.V.Num());
            for (const FVector& P : Wing.V)
            {
                // Second (leg) reflex: the legs hinge at the WAIST (span ±6 cm,
                // chord -33 cm), so the leg-driven reflex peaks where
                // the legs actually pull — at the root — and fades to zero at the
                // waist (the taut, unmovable membrane attachment). The old
                // OutboardReflex (waist->tip) put the leg reflex on the wing tip,
                // where the legs never touch, so the hind edge never followed the
                // legs (and the inboard base never flexed).
                const float reflexSpan = InboardReflex(P.Y);
                const float chordFrac = ChordFrac(P.X);
                OutWeight->Add(reflexSpan * chordFrac);
            }
        }

        // ---- Foam pads: the real ornithopter's thin foam slabs glued to the top
        // and bottom of the membrane at the arm (leading-edge spar) and the legs
        // (trailing-edge root). Each pad follows the membrane's static reflex (z per
        // vertex), offset +Thickness on top and -Thickness below, with a rim wall so
        // it reads as a 3D slab rather than a flat decal.
        auto BuildFoamPad = [&](const FVector2D* Outline, int32 Count, float Thickness, FName PadName,
                                FMantaTailMeshData* OutData) -> UProceduralMeshComponent*
        {
            auto ReflexZ = [&](const FVector2D& P) -> float
            {
                float reflexSpan = InboardReflex(P.Y);  // static: root->waist, smooth (no kink)
                const float chordFrac = ChordFrac(P.X);
                return ReflexLift * reflexSpan * chordFrac;
            };
            FShardMesh Pad;
            Pad.MaterialPath = TEXT("/Game/Birds/M_RavenShard");
            TArray<FVector> Top, Bot, Flat;
            Top.Reserve(Count); Bot.Reserve(Count); Flat.Reserve(Count);
            for (int32 I = 0; I < Count; ++I)
            {
                const FVector P(Outline[I].X, Side * Outline[I].Y, ReflexZ(Outline[I]));
                Top.Add(FVector(P.X, P.Y, P.Z + Thickness));
                Bot.Add(FVector(P.X, P.Y, P.Z - Thickness));
                Flat.Add(FVector(P.X, P.Y, 0.f));
            }
            TArray<int32> Tris;
            Born2FlapTri::Triangulate(Flat, Tris);
            for (int32 I = 0; I + 2 < Tris.Num(); I += 3)
            {
                Pad.Tri(Top[Tris[I]], Top[Tris[I+1]], Top[Tris[I+2]], Foam);
                Pad.Tri(Bot[Tris[I]], Bot[Tris[I+1]], Bot[Tris[I+2]], Foam * .62f);
            }
            for (int32 I = 0; I < Count; ++I)
            {
                const int32 J = (I + 1) % Count;
                Pad.Tri(Top[I], Top[J], Bot[J], Foam * .85f);
                Pad.Tri(Top[I], Bot[J], Bot[I], Foam * .85f);
            }
            UProceduralMeshComponent* PM = Pad.Install(Owner, Shoulder, PadName);
            // Capture the undeformed geometry (static reflex + foam thickness) so
            // the pawn can bend/twist the pad with the wing membrane each frame.
            if (OutData)
            {
                OutData->Positions = Pad.V;
                OutData->Triangles = Pad.T;
                OutData->Normals   = Pad.N;
                OutData->UV        = Pad.UV;
                OutData->Colors    = Pad.C;
            }
            return PM;
        };
        if (OutArmFoam)
            *OutArmFoam = BuildFoamPad(ArthurArmFoam, UE_ARRAY_COUNT(ArthurArmFoam), 1.2f,
                                       *FString::Printf(TEXT("ArthurArmFoam%d"), Side), OutArmFoamData);
        // The LEGS foam pad is no longer built here on the shoulder: it is the
        // ACTUATED second-reflex surface, so it is built after the leg pivots
        // exist and parented to them (with an embedded carbon spar) — see below.
    };

    // ---- Body: closed fuselage lofted from the SVG side + top profiles. ----
    // The side silhouette gives the dorsal (back, +Z) and ventral (belly, -Z)
    // profile; the top planform gives the half-width (Y). Lofted into 6-sided
    // elliptical rings exactly like the head loft below — a smooth leather
    // fuselage with a deep chest tapering to the tail, replacing the Fold.
    FShardMesh Body;
    Body.MaterialPath = TEXT("/Game/Birds/M_RavenShard");
    const int32 BodyRings = UE_ARRAY_COUNT(ArthurBodyStn);
    const int32 BodyPPR = 6;
    TArray<TArray<FVector>> BRing; BRing.SetNum(BodyRings);
    for (int32 r = 0; r < BodyRings; ++r)
    {
        const float zc = (ArthurBodyStn[r].Y + ArthurBodyStn[r].Z) * 0.5f;
        const float rz = (ArthurBodyStn[r].Y - ArthurBodyStn[r].Z) * 0.5f;
        const float ry = ArthurBodyStn[r].W;
        BRing[r].SetNum(BodyPPR);
        for (int32 k = 0; k < BodyPPR; ++k)
        {
            const float ang = FMath::DegreesToRadians(60.f * k);
            BRing[r][k] = FVector(ArthurBodyStn[r].X, ry * FMath::Sin(ang), zc + rz * FMath::Cos(ang));
        }
    }
    for (int32 r = 0; r + 1 < BodyRings; ++r)
        for (int32 k = 0; k < BodyPPR; ++k)
        {
            const int32 k2 = (k + 1) % BodyPPR;
            const FVector a0 = BRing[r][k],  a1 = BRing[r][k2];
            const FVector b0 = BRing[r+1][k], b1 = BRing[r+1][k2];
            Body.Tri(a0, a1, b0, Hide);
            Body.Tri(a1, b1, b0, Hide);
        }
    Body.Install(Owner, ArthurRoot, TEXT("ArthurBody"));

    // ---- Head on a servo-yawed neck (the "turns left/right" servo). ----
    // Sculptured 3D head rebuilt VERBATIM from the SVG: the side silhouette is
    // sampled off "shell > shell side > head side" (path62551) and the width off
    // "shell > top > head top" (path28040). The two profiles are lofted into a
    // closed beak + skull (66 cm beak, deep keeled jaw, ~9 cm wide skull), with
    // the SVG's tall crest and eyes. The neck servo yaws the whole head, so the
    // deep crest fin doubles as the aerodynamic front rudder.
    auto* NeckPivot = Node(TEXT("ArthurNeck"), ArthurRoot, FVector(20.f, 0.f, 4.f));
    OutNeckPivot = NeckPivot;
    // The SVG head side profile is sampled with the crest on the DOWN side (SVG
    // Y-axis points down), so the loft comes out upside down. Mirror it VERTICALLY
    // (crest UP, chin DOWN) with a 180-degree ROLL about the forward axis — not a
    // pitch — so the beak keeps pointing forward (+X) instead of swinging inward.
    // Yaw still drives the neck pivot above.
    auto* HeadFlip = Node(TEXT("ArthurHeadFlip"), NeckPivot, FVector::ZeroVector);
    HeadFlip->SetRelativeRotation(FRotator(0.f, 0.f, 180.f));
    FShardMesh Head;
    Head.MaterialPath = TEXT("/Game/Birds/M_RavenShard");

    // { X(cm from neck, +nose), zTop, zBot, halfWidth } — sampled off the SVG.
    static const FVector4 Stn[] = {
        FVector4(  0.f,  2.20f,  2.20f, 4.60f),
        FVector4(  2.f,  2.95f,  2.16f, 3.43f),
        FVector4(  6.f, 13.73f,  0.95f, 1.61f),   // crest peak
        FVector4( 10.f, 11.10f, -1.33f, 1.43f),
        FVector4( 14.f, 11.06f, -5.51f, 1.26f),
        FVector4( 18.f, 11.03f,-13.30f, 1.55f),   // keeled chin
        FVector4( 24.f, 11.26f, -9.46f, 2.36f),
        FVector4( 32.f, 11.24f, -5.25f, 2.04f),
        FVector4( 40.f, 10.97f, -1.72f, 1.54f),
        FVector4( 48.f,  8.52f,  1.63f, 1.03f),
        FVector4( 56.f, 10.32f,  4.56f, 0.53f),
        FVector4( 62.f, 11.25f,  6.50f, 0.69f),
        FVector4( 66.f,  0.00f,  0.00f, 0.02f),   // beak tip
    };
    const int32 Rings = UE_ARRAY_COUNT(Stn);
    const int32 PPR = 6;   // points per elliptical ring
    TArray<TArray<FVector>> Ring; Ring.SetNum(Rings);
    for (int32 r = 0; r < Rings; ++r)
    {
        const float zc = (Stn[r].Y + Stn[r].Z) * 0.5f;
        const float rz = (Stn[r].Y - Stn[r].Z) * 0.5f;
        const float ry = Stn[r].W;
        Ring[r].SetNum(PPR);
        for (int32 k = 0; k < PPR; ++k)
        {
            const float ang = FMath::DegreesToRadians(60.f * k);
            Ring[r][k] = FVector(Stn[r].X, ry * FMath::Sin(ang), zc + rz * FMath::Cos(ang));
        }
    }
    for (int32 r = 0; r + 1 < Rings; ++r)
        for (int32 k = 0; k < PPR; ++k)
        {
            const int32 k2 = (k + 1) % PPR;
            const FVector a0 = Ring[r][k],  a1 = Ring[r][k2];
            const FVector b0 = Ring[r+1][k], b1 = Ring[r+1][k2];
            Head.Tri(a0, a1, b0, Bone);
            Head.Tri(a1, b1, b0, Bone);
        }
    // Crest fin — the SVG's tall bony crest as a thin vertical sail (this is the
    // aerodynamic front rudder: it yaws with the neck servo). Kept thin + tall so
    // it reads clearly as a control surface, not a solid skull.
    Head.Tri(FVector(0,0,3), FVector(6,0,16), FVector(12,0,3), HideLight);
    Head.Tri(FVector(12,0,3), FVector(6,0,16), FVector(14,0,1), Hide);
    // Eyes (eye outer socket + pupil), painted on both sides of the skull.
    for (int EyeSide : {-1, 1})
    {
        const float y = EyeSide * 2.2f;
        Head.Tri(FVector(23,y,-1), FVector(23,y,-7), FVector(30,y,-1), Eye);
        Head.Tri(FVector(23,y,-7), FVector(30,y,-7), FVector(30,y,-1), Eye);
    }
    Head.Install(Owner, HeadFlip, TEXT("ArthurHead"));

    // ---- Two servo leg pivots (weight-shift pitch + aileron). ----
    // The visible "leg" is the FOAM hind-edge pad built inside BuildWing above
    // (ArthurLegsFoam) — the separate thigh/shin/foot mesh was a doubled
    // duplicate and has been removed. The pivots remain as the weight-shift
    // anchors; the actual leg motion is the deformed membrane hind edge driven
    // per-frame by ABorn2FlapFlightPawn::UpdateArthurWingReflex.
    for (int Side : {-1, 1})
    {
        auto* Leg = Node(*FString::Printf(TEXT("ArthurLeg%d"), Side), ArthurRoot, FVector(-33.f, Side * 6.f, 0.f));
        if (Side < 0) OutLeftLeg = Leg; else OutRightLeg = Leg;
    }

    // ---- Leg foam pads + carbon spar: the ACTUATED second reflex at the waist. ----
    // Each leg carries a thin foam slab (ArthurLegsFoam) with an embedded carbon
    // rod along its hind rail. The slab is PARENTED TO THE LEG PIVOT, so it rotates
    // with the stick (pitch common / roll asymmetric) — it is the physical reflex
    // surface, not a static decal. Re-based from the shoulder frame into the leg
    // pivot's frame (shoulder @ (0,±10,16), leg @ (-33,±6,0)) so it stays glued to
    // the same membrane position while now hinging on the leg.
    for (int Side : {-1, 1})
    {
        USceneComponent* Leg = (Side < 0) ? OutLeftLeg.Get() : OutRightLeg.Get();
        if (!Leg) continue;
        const float Thickness = 1.2f;
        auto ReflexZLeg = [&](const FVector2D& P) -> float
        {
            const float reflexSpan = InboardReflex(P.Y);
            const float chordFrac = ChordFrac(P.X);
            return ReflexLift * reflexSpan * chordFrac;
        };
        const int32 Count = UE_ARRAY_COUNT(ArthurLegsFoam);
        FShardMesh Pad;
        Pad.MaterialPath = TEXT("/Game/Birds/M_RavenShard");
        TArray<FVector> Top, Bot, Flat;
        Top.Reserve(Count); Bot.Reserve(Count); Flat.Reserve(Count);
        for (int32 I = 0; I < Count; ++I)
        {
            const FVector P(ArthurLegsFoam[I].X + 33.f, Side * (ArthurLegsFoam[I].Y + 4.f), ReflexZLeg(ArthurLegsFoam[I]) + 16.f);
            Top.Add(FVector(P.X, P.Y, P.Z + Thickness));
            Bot.Add(FVector(P.X, P.Y, P.Z - Thickness));
            Flat.Add(FVector(P.X, P.Y, 0.f));
        }
        TArray<int32> Tris;
        Born2FlapTri::Triangulate(Flat, Tris);
        for (int32 I = 0; I + 2 < Tris.Num(); I += 3)
        {
            Pad.Tri(Top[Tris[I]], Top[Tris[I+1]], Top[Tris[I+2]], Foam);
            Pad.Tri(Bot[Tris[I]], Bot[Tris[I+1]], Bot[Tris[I+2]], Foam * .62f);
        }
        for (int32 I = 0; I < Count; ++I)
        {
            const int32 J = (I + 1) % Count;
            Pad.Tri(Top[I], Top[J], Bot[J], Foam * .85f);
            Pad.Tri(Top[I], Bot[J], Bot[I], Foam * .85f);
        }
        // Carbon spar: a thin dark rod along the foam's long hind rail (outline
        // points 1..12 run the chord). Drawn as a narrow vertical spar so the
        // "foam + carbon" leg reads as a real strut, not just a soft pad.
        const FLinearColor Carbon(.055f, .055f, .065f);
        const int32 RailA = 1, RailB = 12;
        const FVector CA(ArthurLegsFoam[RailA].X + 33.f, Side * (ArthurLegsFoam[RailA].Y + 4.f), ReflexZLeg(ArthurLegsFoam[RailA]) + 16.f);
        const FVector CB(ArthurLegsFoam[RailB].X + 33.f, Side * (ArthurLegsFoam[RailB].Y + 4.f), ReflexZLeg(ArthurLegsFoam[RailB]) + 16.f);
        const FVector UP(0.f, 0.f, 0.8f);
        Pad.Tri(CA, CB, CB + UP, Carbon);
        Pad.Tri(CA, CB + UP, CA + UP, Carbon);
        Pad.Install(Owner, Leg, *FString::Printf(TEXT("ArthurLegsFoam%d"), Side));
    }

    // ---- Wings on flapping shoulders (root at the body origin, +16 cm up). ----
    for (int Side : {-1, 1})
    {
        auto* Shoulder = Node(*FString::Printf(TEXT("ArthurShoulder%d"), Side), ArthurRoot, FVector(0.f, Side * 10.f, 16.f));
        if (Side < 0) OutLeftShoulder = Shoulder; else OutRightShoulder = Shoulder;
        UProceduralMeshComponent** Mesh = (Side < 0) ? OutLeftWing : OutRightWing;
        FMantaTailMeshData* Data = (Side < 0) ? OutLeftWingData : OutRightWingData;
        TArray<float>* Weight = (Side < 0) ? OutLeftWingWeight : OutRightWingWeight;
        UProceduralMeshComponent** ArmFoamMesh = (Side < 0) ? OutLeftArmFoam : OutRightArmFoam;
        FMantaTailMeshData* ArmFoamMeshData = (Side < 0) ? OutLeftArmFoamData : OutRightArmFoamData;
        BuildWing(Shoulder, Side, *FString::Printf(TEXT("ArthurWing%d"), Side), Mesh, Data, Weight, ArmFoamMesh, ArmFoamMeshData);
    }
    return ArthurRoot;
}

USceneComponent* Born2FlapRaven::BuildRavenstone(AActor* Owner, USceneComponent* Parent,
                                                 TObjectPtr<USceneComponent>& OutLeftShoulder,
                                                 TObjectPtr<USceneComponent>& OutRightShoulder,
                                                 TObjectPtr<USceneComponent>& OutTailPivot)
{
    if (!Owner || !Parent)
        return nullptr;
    OutLeftShoulder = OutRightShoulder = OutTailPivot = nullptr;
    auto Node = [&](FName Name, USceneComponent* P, FVector Position)
    {
        auto* C = NewObject<USceneComponent>(Owner, *FString::Printf(TEXT("%s_12"), *Name.ToString()));
        Owner->AddInstanceComponent(C); C->SetupAttachment(P); C->SetRelativeLocation(Position); C->RegisterComponent();
        return C;
    };
    auto* RavenstoneRoot = Node(TEXT("Ravenstone"), Parent, FVector::ZeroVector);

    // Tail plane pivots here (nose +x, tail -x) so the elevator trim is visible.
    auto* TailPivot = Node(TEXT("TailPivot"), RavenstoneRoot, FVector(-45.f, 0.f, 0.f));
    OutTailPivot = TailPivot;

    const FLinearColor Teal(.05f, .38f, .42f), TealDark(.03f, .24f, .27f);
    const FLinearColor Bone(.72f, .55f, .31f), BoneDark(.45f, .32f, .15f);
    const FLinearColor Timber(.34f, .22f, .11f), TimberDark(.20f, .12f, .05f);

    // ---- Fuselage: a teal membrane body over a wooden keel spar. ----
    FShardMesh Body; Body.MaterialPath = TEXT("/Game/Ravenstonefield/Materials/M_Teal");
    Body.Fold({28,0,0},{8,7,4},{-14,0,5},{8,-7,4},5,Teal);        // nose pod
    Body.Fold({6,0,5},{4,6,3},{-20,0,3},{4,-6,3},2,TealDark);     // mid body
    Body.Fold({-18,0,3},{-12,4,1},{-46,0,-2},{-12,-4,1},1,Teal);  // aft taper
    Body.Tri({28,0,0},{14,0,9},{22,0,3},TealDark);                // dorsal crest
    Body.Install(Owner, RavenstoneRoot, TEXT("RavenstoneBody"));

    FShardMesh Keel; Keel.MaterialPath = TEXT("/Game/Ravenstonefield/Materials/M_Timber");
    Keel.Tri({30,0,-2},{30,0,1},{-50,0,-2},Timber);
    Keel.Tri({30,0,1},{-50,0,1},{-50,0,-2},TimberDark);
    Keel.Install(Owner, RavenstoneRoot, TEXT("RavenstoneKeel"));

    // ---- Pilot (bemannt): a seated aviator at the wing-root controls. ----
    const FLinearColor Suit(.22f,.30f,.33f), SuitDark(.13f,.19f,.21f);
    const FLinearColor Skin(.82f,.62f,.48f);
    {
        FShardMesh Pilot; Pilot.MaterialPath = TEXT("/Game/Ravenstonefield/Materials/M_Amber");
        Pilot.Fold({6,-3.5f,4},{6,3.5f,4},{11,-3,13},{11,3,13},1,Suit);   // torso
        Pilot.Fold({7,-2.5f,6},{5,-4,5},{2,-5,8},{4,-3,8},1,SuitDark);    // left arm -> lever
        Pilot.Fold({7,2.5f,6},{5,4,5},{2,5,8},{4,3,8},1,SuitDark);        // right arm -> lever
        Pilot.Install(Owner, RavenstoneRoot, TEXT("RavenstonePilotSuit"));
    }
    {
        FShardMesh Head; Head.MaterialPath = TEXT("/Game/Ravenstonefield/Materials/M_Bone");
        Head.Fold({9,-2,12},{9,2,12},{13,-2,13},{13,2,13},4,Skin);         // head
        Head.Install(Owner, RavenstoneRoot, TEXT("RavenstonePilotHead"));
    }

    // ---- Tail: horizontal elevator (Höhenruder) + vertical fin/rudder. ----
    // The elevator fan hinges on the tail pivot; its leading edge sits AT the
    // pivot (local 0) so the physics tail incidence deflects it cleanly.
    FShardMesh Tail; Tail.MaterialPath = TEXT("/Game/Ravenstonefield/Materials/M_Bone");
    Tail.Fold({0,0,0},{-7,6,0},{-33,0,1},{-7,-6,0},1,Bone);
    Tail.Tri({-7,6,0},{-13,3,1},{-33,0,1},BoneDark);
    Tail.Tri({-7,-6,0},{-33,0,1},{-13,-3,1},BoneDark);
    Tail.Install(Owner, TailPivot, TEXT("RavenstoneElevator"));

    // Vertical fin + rudder (static): a dorsal shard for yaw stability.
    FShardMesh Fin; Fin.MaterialPath = TEXT("/Game/Ravenstonefield/Materials/M_Bone");
    Fin.Tri({-46,0,1},{-74,0,1},{-58,0,13},BoneDark);
    Fin.Tri({-58,0,13},{-74,0,1},{-66,0,5},Bone);
    Fin.Install(Owner, RavenstoneRoot, TEXT("RavenstoneFin"));

    // ---- Wings: cambered, swept ribbed membrane + wooden leading-edge spar. ----
    auto BuildWing = [&](USceneComponent* Shoulder, int32 Side, FName Name)
    {
        const int32 NR = 9, NC = 5;   // ribs × chord stations
        TArray<TArray<FVector>> G; G.SetNum(NR);
        for (int r = 0; r < NR; ++r)
        {
            const double U = double(r) / (NR - 1);                 // 0 root .. 1 tip
            const double Y = 6.0 + 56.0 * U;                       // half-span 6..62 cm
            const double Lead = 12.0 - 24.0 * U * U;               // LE sweeps aft (+12 -> -12)
            const double Chord = 26.0 * (1.0 - 0.79 * U);          // root 26 -> tip 5.5 cm
            const double Zbase = 3.0 + 6.0 * FMath::Sin(U * PI * 0.8);  // dihedral + camber arch
            G[r].SetNum(NC);
            for (int c = 0; c < NC; ++c)
            {
                const double F = double(c) / (NC - 1);
                const double X = Lead - Chord * F;
                const double Z = Zbase + 6.0 * FMath::Sin(F * PI) * (1.0 - U);  // scalloped TE
                G[r][c] = FVector(X, Side * Y, Z);
            }
        }
        FShardMesh Wing; Wing.MaterialPath = TEXT("/Game/Ravenstonefield/Materials/M_Bone");
        for (int r = 0; r + 1 < NR; ++r)
            for (int c = 0; c + 1 < NC; ++c)
            {
                const FVector A = G[r][c], B = G[r+1][c], D = G[r+1][c+1], E = G[r][c+1];
                const FLinearColor Col = FMath::Lerp(Bone, BoneDark, double(c) / (NC - 1));
                Wing.Tri(A, B, D, Col);
                Wing.Tri(A, D, E, Col);
            }
        Wing.Install(Owner, Shoulder, Name);

        // Visible wooden leading-edge spar riding just above the membrane.
        FShardMesh Spar; Spar.MaterialPath = TEXT("/Game/Ravenstonefield/Materials/M_Timber");
        for (int r = 0; r + 1 < NR; ++r)
        {
            const FVector A(G[r][0].X, G[r][0].Y, G[r][0].Z + 0.8f);
            const FVector B(G[r+1][0].X, G[r+1][0].Y, G[r+1][0].Z + 0.8f);
            const FVector A2(G[r][0].X - 1.4f, G[r][0].Y, G[r][0].Z + 0.2f);
            const FVector B2(G[r+1][0].X - 1.4f, G[r+1][0].Y, G[r+1][0].Z + 0.2f);
            Spar.Tri(A, B, B2, Timber);
            Spar.Tri(A, B2, A2, TimberDark);
        }
        Spar.Install(Owner, Shoulder, *FString::Printf(TEXT("%sSpar"), *Name.ToString()));
    };

    for (int Side : {-1, 1})
    {
        auto* Shoulder = Node(*FString::Printf(TEXT("RavenstoneShoulder%d"), Side), RavenstoneRoot, FVector(0.f, Side * 5.f, 5.f));
        if (Side < 0) OutLeftShoulder = Shoulder; else OutRightShoulder = Shoulder;
        BuildWing(Shoulder, Side, *FString::Printf(TEXT("RavenstoneWing%d"), Side));
    }
    return RavenstoneRoot;
}

void ABorn2FlapFlightPawn::BuildRavenCrow()
{
    RavenRoot = Born2FlapRaven::Build(this, VisualRoot, RavenLeftShoulder, RavenRightShoulder, RavenTailPivot);
    // RavenCrow is a 1.2 m wingspan bird (0.6 m half-span). Its folded-shard
    // silhouette is authored at ~102 cm half-span, so scale the whole node down
    // to match the raven physics outline (ravenModel in Model.hs, 0.60 m).
    constexpr float RavenCrowScale = 60.0f / 102.0f;
    if (RavenRoot) RavenRoot->SetRelativeScale3D(FVector(RavenCrowScale, RavenCrowScale, RavenCrowScale));
    MembraneRoot = Born2FlapRaven::Build(this, VisualRoot, MembraneLeftShoulder, MembraneRightShoulder, MembraneTailPivot,2);
    PterosaurRoot = Born2FlapRaven::Build(this, VisualRoot, PterosaurLeftShoulder, PterosaurRightShoulder, PterosaurTailPivot, 5);
    TurtleRoot = Born2FlapRaven::Build(this, VisualRoot, TurtleLeftShoulder, TurtleRightShoulder, TurtleTailPivot, 3);
    MantaRoot = Born2FlapRaven::Build(this, VisualRoot, MantaLeftShoulder, MantaRightShoulder, MantaTailPivot, 6, &MantaTailSegments, &MantaTailMesh, &MantaTailMeshData);
    ArticulatedKestrelRoot = Born2FlapRaven::Build(this, VisualRoot, ArticulatedKestrelLeftShoulder, ArticulatedKestrelRightShoulder, ArticulatedKestrelTailPivot, 7,
                                                    nullptr, nullptr, nullptr, &ArticulatedKestrelLeftWrist, &ArticulatedKestrelRightWrist);
    GearboxKestrelRoot = Born2FlapRaven::Build(this, VisualRoot, GearboxKestrelLeftShoulder, GearboxKestrelRightShoulder, GearboxKestrelTailPivot, 8,
                                                nullptr, nullptr, nullptr, nullptr, nullptr, &GearboxKestrelLeftTailV, &GearboxKestrelRightTailV, &GearboxKestrelLeftElevon, &GearboxKestrelRightElevon);
    GearboxArticulatedRoot = Born2FlapRaven::Build(this, VisualRoot, GearboxArticulatedLeftShoulder, GearboxArticulatedRightShoulder, GearboxArticulatedTailPivot, 9,
                                                    nullptr, nullptr, nullptr, &GearboxArticulatedLeftWrist, &GearboxArticulatedRightWrist, &GearboxArticulatedLeftTailV, &GearboxArticulatedRightTailV, &GearboxArticulatedLeftElevon, &GearboxArticulatedRightElevon);
    DuneRoot = Born2FlapRaven::BuildDune(this, VisualRoot, DuneFrontLeftShoulder, DuneFrontRightShoulder, DuneBackLeftShoulder, DuneBackRightShoulder);
    ArthurRoot = Born2FlapRaven::BuildArthur(this, VisualRoot, ArthurLeftShoulder, ArthurRightShoulder, ArthurNeckPivot, ArthurLeftLeg, ArthurRightLeg,
                                             &ArthurLeftWing, &ArthurRightWing, &ArthurLeftWingData, &ArthurRightWingData,
                                             &ArthurLeftWingWeight, &ArthurRightWingWeight,
                                             &ArthurLeftArmFoam, &ArthurRightArmFoam, &ArthurLeftArmFoamData, &ArthurRightArmFoamData);
    RavenstoneRoot = Born2FlapRaven::BuildRavenstone(this, VisualRoot, RavenstoneLeftShoulder, RavenstoneRightShoulder, RavenstoneTailPivot);
    // The Ravenstone is a man-carrying ornithopter; the hangar exhibits render
    // this same shared source at 8.5×, so the flyable silhouette matches that
    // full size (half-span ~5.4 m) instead of the 1.2 m kestrel-scale build.
    if (RavenstoneRoot) RavenstoneRoot->SetRelativeScale3D(FVector(8.5f, 8.5f, 8.5f));
}

void ABorn2FlapFlightPawn::SelectBirdModel(int32 Index)
{
    BirdModel = FMath::Clamp(Index, 0, 12);
    // Belt-and-suspenders: the silhouettes are runtime-created components
    // (NewObject + AddInstanceComponent), which can miss one render-state path.
    // Set BOTH visibility flags and propagate to children, then reveal exactly
    // one silhouette — the other four must never render stacked on top of it.
    auto ApplyRoot = [](USceneComponent* Root, bool bShow)
    {
        if (!Root) return;
        Root->SetVisibility(bShow, /*bPropagateToChildren=*/true);
        Root->SetHiddenInGame(!bShow, /*bPropagateToChildren=*/true);
    };
    ApplyRoot(PrototypeRoot, BirdModel == 1);
    ApplyRoot(RavenRoot, BirdModel == 0);
    ApplyRoot(MembraneRoot, BirdModel == 2 || BirdModel == 4);
    ApplyRoot(PterosaurRoot, BirdModel == 5);
    ApplyRoot(TurtleRoot, BirdModel == 3);
    ApplyRoot(MantaRoot, BirdModel == 6);
    ApplyRoot(ArticulatedKestrelRoot, BirdModel == 7);
    ApplyRoot(GearboxKestrelRoot, BirdModel == 8);
    ApplyRoot(GearboxArticulatedRoot, BirdModel == 9);
    ApplyRoot(DuneRoot, BirdModel == 10);
    ApplyRoot(ArthurRoot, BirdModel == 11);
    ApplyRoot(RavenstoneRoot, BirdModel == 12);
    UE_LOG(LogTemp, Display, TEXT("SelectBirdModel model=%d roots: prototype=%s raven=%s membrane=%s pterosaur=%s turtle=%s manta=%s artic=%s gearbox=%s gbxartic=%s dune=%s arthur=%s ravenstone=%s"),
        BirdModel,
        PrototypeRoot ? TEXT("ok") : TEXT("NULL"),
        RavenRoot ? TEXT("ok") : TEXT("NULL"),
        MembraneRoot ? TEXT("ok") : TEXT("NULL"),
        PterosaurRoot ? TEXT("ok") : TEXT("NULL"),
        TurtleRoot ? TEXT("ok") : TEXT("NULL"),
        MantaRoot ? TEXT("ok") : TEXT("NULL"),
        ArticulatedKestrelRoot ? TEXT("ok") : TEXT("NULL"),
        GearboxKestrelRoot ? TEXT("ok") : TEXT("NULL"),
        GearboxArticulatedRoot ? TEXT("ok") : TEXT("NULL"),
        DuneRoot ? TEXT("ok") : TEXT("NULL"),
        ArthurRoot ? TEXT("ok") : TEXT("NULL"),
        RavenstoneRoot ? TEXT("ok") : TEXT("NULL"));
    // Reset the wrist-spring state so a freshly selected articulated kestrel
    // starts with its hand wings straight (no residual droop from another bird).
    LeftWristArticulationDeg = RightWristArticulationDeg = 0.f;
    // Each silhouette is a distinct bird: its own dry mass (fed to Chaos) and
    // its own wing planform + carbon-rod inventory (fed to the Haskell solver
    // via SetWingModel). Per-model mass lives in the Haskell model config
    // (kestrel 50 g reference, raven ~86 g, prototype ~36 g) — queried here, not
    // hardcoded — so a model change never leaves a stale host-side constant.
    // Mass must be set BEFORE ApplyBodyMass so the inertia tensor reads the
    // correct model.
    BodyMassKg = 0.050f;  // fallback: kestrel reference
    if (MathBridge && MathBridge->IsReady())
    {
        const double ModelMass = MathBridge->GetModelMassKg((uint32_t)PhysicsBirdModel());
        if (ModelMass > 0.0)
            BodyMassKg = (float)ModelMass;
        MathBridge->SetWingModel((uint32_t)PhysicsBirdModel());
        ApplyPropulsion();
    }
    // The CG travel is length-dependent, so switching silhouettes must re-clamp
    // the centre of mass and re-apply the body mass (idempotent).
    ApplyBodyMass();
}