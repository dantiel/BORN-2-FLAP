#pragma once
#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"
#include "born2flap_math.h"
#include "Born2FlapWingMesh.generated.h"

class FBorn2FlapWingSceneProxy;

// UVs describe material coordinates, and never change with aerodynamic loading.
UCLASS()
class BORN2FLAP_API UBorn2FlapWingMesh : public UProceduralMeshComponent
{
    GENERATED_BODY()
public:
    void InitializeWing(int32 Side, int32 Design);
    // Articulated common kestrel (Design 7): build one span band of the kestrel
    // membrane — the INNER arm wing (bOuter=false, root -> wrist) or the OUTER
    // hand wing (bOuter=true, wrist -> tip). Each band carries its own spanwise
    // twist; the outer band is a free hinge (no root clamp).
    void InitializeWingArticulated(int32 Side, bool bOuter);
    void ApplyShape(const B2F_WingSection* Shape, double MountIncidenceRad = 0, int32 NumStations = B2F_WING_STATIONS);
    UFUNCTION(BlueprintCallable, Category="Wing")
    void SetPaintTexture(UTexture2D* Texture);
    int32 GetWingDesign() const { return WingDesign; }
    bool HasValidDeformation();
    // Deformed wingtip in mesh-local space — the outboard span extreme.
    // Used to anchor the outboard end of the leading-edge contact capsule.
    FVector GetWingTipLocal() const;
    // Deformed wing root in mesh-local space — the inboard span anchor.
    FVector GetWingRootLocal() const;
    // GPU compute-skinning scene proxy (replaces the procedural-mesh render path).
    virtual FPrimitiveSceneProxy* CreateSceneProxy() override;
private:
    // GPU rest mesh (authored -> cm) and per-vertex deformation attributes
    // (U, V, ChordCm, LeadingCm), built once after Initialize*.
    TArray<FVector> RestVerticesCm;
    TArray<FVector4f> GPUAttribs;
    void BuildDeformAttributes();
    void UploadSkinCoeffs(const B2F_WingSection* Shape, double MountIncidenceRad, int32 NumStations);
    int32 WingSide = 1;
    int32 WingDesign = 0;
    // Articulated-wing segmentation (Design 7 only). WingSpanOrigin is the
    // absolute authored membrane span (0..100) where this band's root sits;
    // WingSpanLength is the band's span extent. One-piece wings keep 0 / 100.
    double WingSpanOrigin = 0.0;
    double WingSpanLength = 100.0;
    bool bReceivedShape = false;
    double PeakBend = 0;
    TArray<FVector> Vertices, Normals, RestVertices;
    TArray<int32> Triangles;
    TArray<FVector2D> UV;
    TArray<FLinearColor> Colours;
    TArray<FProcMeshTangent> Tangents;
};

// Shared flat-polygon triangulation for the procedural manta surfaces. Ear
// clipping tiles any simple polygon exactly (concave included), unlike a
// centroid triangle-fan which spills triangles outside concave outlines.
namespace Born2FlapTri
{
    inline void Triangulate(const TArray<FVector>& Pts, TArray<int32>& OutTri)
    {
        OutTri.Reset();
        const int32 N = Pts.Num();
        if (N < 3) return;

        TArray<int32> Idx;
        Idx.Reserve(N);
        for (int32 I = 0; I < N; ++I) Idx.Add(I);

        double Area = 0.0;
        for (int32 I = 0; I < N; ++I)
        {
            const FVector& A = Pts[Idx[I]];
            const FVector& B = Pts[Idx[(I + 1) % N]];
            Area += double(A.X) * B.Y - double(B.X) * A.Y;
        }
        const bool bCCW = Area > 0.0;

        auto Cross = [&](int32 A, int32 B, int32 C) -> double
        {
            const FVector& PA = Pts[A]; const FVector& PB = Pts[B]; const FVector& PC = Pts[C];
            return (double(PB.X) - PA.X) * (PC.Y - PA.Y) - (double(PB.Y) - PA.Y) * (PC.X - PA.X);
        };
        auto Inside = [&](int32 A, int32 B, int32 C, int32 P) -> bool
        {
            const FVector& PA = Pts[A]; const FVector& PB = Pts[B]; const FVector& PC = Pts[C]; const FVector& PP = Pts[P];
            auto S = [](double AX, double AY, double BX, double BY, double PX, double PY) -> double
            { return (PX - AX) * (BY - AY) - (PY - AY) * (BX - AX); };
            const double D1 = S(PB.X, PB.Y, PC.X, PC.Y, PP.X, PP.Y);
            const double D2 = S(PC.X, PC.Y, PA.X, PA.Y, PP.X, PP.Y);
            const double D3 = S(PA.X, PA.Y, PB.X, PB.Y, PP.X, PP.Y);
            const bool bNeg = D1 < -1e-9 || D2 < -1e-9 || D3 < -1e-9;
            const bool bPos = D1 >  1e-9 || D2 >  1e-9 || D3 >  1e-9;
            return !(bNeg && bPos);
        };

        int32 Guard = N * N + 8;
        while (Idx.Num() > 3 && Guard-- > 0)
        {
            const int32 M = Idx.Num();
            bool bClipped = false;
            for (int32 I = 0; I < M; ++I)
            {
                const int32 A = Idx[(I + M - 1) % M];
                const int32 B = Idx[I];
                const int32 C = Idx[(I + 1) % M];
                const double Cr = Cross(A, B, C);
                const bool bConvex = bCCW ? (Cr > 1e-9) : (Cr < -1e-9);
                if (!bConvex) continue;
                bool bEar = true;
                for (int32 J = 0; J < M; ++J)
                {
                    const int32 P = Idx[J];
                    if (P == A || P == B || P == C) continue;
                    if (Inside(A, B, C, P)) { bEar = false; break; }
                }
                if (bEar)
                {
                    OutTri.Append({A, B, C});
                    Idx.RemoveAt(I);
                    bClipped = true;
                    break;
                }
            }
            if (!bClipped) break;
        }
        if (Idx.Num() == 3)
            OutTri.Append({Idx[0], Idx[1], Idx[2]});
    }
}

// AetherManta "wing painting" adornment (aether-manta.svg path9), shared by the
// wing mesh (the V>=0 portion on the fin) and the raven-crow body mesh (the
// inboard V<0 portion continued across the fuselage). Mapped to the fin's
// (U,V) frame: U = chord fraction (0 = LE, 1 = TE), V = span fraction
// (0 = root, 1 = tip; V<0 continues inboard over the body disc).
namespace Born2FlapMantaPaint
{
    inline constexpr int32 Count = 84;
    inline const FVector2D Poly[] = {
        FVector2D(0.544f,-0.178f), FVector2D(0.528f,-0.178f), FVector2D(0.487f,-0.175f), FVector2D(0.428f,-0.171f),
        FVector2D(0.360f,-0.164f), FVector2D(0.289f,-0.155f), FVector2D(0.225f,-0.142f), FVector2D(0.175f,-0.125f),
        FVector2D(0.147f,-0.105f), FVector2D(0.133f,-0.073f), FVector2D(0.120f,-0.024f), FVector2D(0.103f,0.036f),
        FVector2D(0.084f,0.102f), FVector2D(0.069f,0.172f), FVector2D(0.058f,0.238f), FVector2D(0.049f,0.298f),
        FVector2D(0.045f,0.346f), FVector2D(0.045f,0.395f), FVector2D(0.043f,0.446f), FVector2D(0.042f,0.501f),
        FVector2D(0.039f,0.558f), FVector2D(0.041f,0.617f), FVector2D(0.050f,0.677f), FVector2D(0.072f,0.739f),
        FVector2D(0.116f,0.801f), FVector2D(0.152f,0.831f), FVector2D(0.195f,0.855f), FVector2D(0.246f,0.874f),
        FVector2D(0.300f,0.889f), FVector2D(0.353f,0.900f), FVector2D(0.399f,0.908f), FVector2D(0.429f,0.912f),
        FVector2D(0.464f,0.912f), FVector2D(0.529f,0.908f), FVector2D(0.621f,0.900f), FVector2D(0.724f,0.887f),
        FVector2D(0.819f,0.868f), FVector2D(0.894f,0.843f), FVector2D(0.960f,0.811f), FVector2D(1.009f,0.769f),
        FVector2D(1.011f,0.786f), FVector2D(1.011f,0.798f), FVector2D(1.010f,0.811f), FVector2D(1.007f,0.827f),
        FVector2D(1.009f,0.844f), FVector2D(1.014f,0.861f), FVector2D(1.015f,0.876f), FVector2D(1.015f,0.891f),
        FVector2D(1.009f,0.907f), FVector2D(1.017f,0.923f), FVector2D(1.061f,0.938f), FVector2D(1.113f,0.953f),
        FVector2D(1.174f,0.967f), FVector2D(1.238f,0.980f), FVector2D(1.272f,0.986f), FVector2D(1.303f,0.991f),
        FVector2D(1.321f,0.994f), FVector2D(1.293f,0.997f), FVector2D(1.136f,0.998f), FVector2D(-0.247f,0.999f),
        FVector2D(-0.007f,0.933f), FVector2D(-0.011f,0.866f), FVector2D(-0.012f,0.801f), FVector2D(-0.011f,0.737f),
        FVector2D(-0.010f,0.677f), FVector2D(-0.008f,0.622f), FVector2D(-0.006f,0.573f), FVector2D(-0.004f,0.532f),
        FVector2D(0.001f,0.496f), FVector2D(0.005f,0.451f), FVector2D(0.009f,0.400f), FVector2D(0.007f,0.347f),
        FVector2D(0.004f,0.294f), FVector2D(0.002f,0.246f), FVector2D(0.000f,0.207f), FVector2D(-0.000f,0.179f),
        FVector2D(-0.000f,0.154f), FVector2D(-0.001f,0.122f), FVector2D(-0.001f,0.087f), FVector2D(-0.001f,0.051f),
        FVector2D(-0.002f,0.019f), FVector2D(-0.003f,-0.009f), FVector2D(-0.005f,-0.027f), FVector2D(-0.141f,-0.235f),
    };

    // Sutherland–Hodgman clip of the closed polygon to VMin <= V <= VMax.
    // The fin keeps V in [0,1]; the body disc takes the root->centreline
    // band [-8/47.7, 0] (the shoulder sits 8 cm outboard of the sagittal
    // plane and the fin scales 100 units -> 47.7 cm).
    inline void ClipV(double VMin, double VMax, TArray<FVector2D>& Out)
    {
        Out.Reset();
        Out.Reserve(Count + 8);
        for (int32 I = 0; I < Count; ++I) Out.Add(Poly[I]);
        auto ClipPlane = [](TArray<FVector2D>& Src, TArray<FVector2D>& Dst, double V, bool bKeepAbove)
        {
            TArray<FVector2D> Keep;
            Keep.Reserve(Src.Num() + 2);
            const int32 M = Src.Num();
            if (M == 0) { Dst.Reset(); return; }
            for (int32 I = 0; I < M; ++I)
            {
                const FVector2D P = Src[I];
                const FVector2D Q = Src[(I + 1) % M];
                const bool bP = bKeepAbove ? (P.Y >= V) : (P.Y <= V);
                const bool bQ = bKeepAbove ? (Q.Y >= V) : (Q.Y <= V);
                if (bP) Keep.Add(P);
                if (bP != bQ)
                {
                    const double T = (V - P.Y) / (Q.Y - P.Y);
                    Keep.Add(FVector2D(P.X + T * (Q.X - P.X), V));
                }
            }
            Dst = MoveTemp(Keep);
        };
        TArray<FVector2D> Tmp;
        ClipPlane(Out, Tmp, VMin, true);
        ClipPlane(Tmp, Out, VMax, false);
    }
}