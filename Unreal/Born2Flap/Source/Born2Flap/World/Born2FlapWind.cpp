#include "World/Born2FlapWind.h"

namespace Born2FlapWind
{
namespace
{
constexpr int32 ThermalCount = 48;

// Deterministic 0..1 hash so the field is stable across runs and sessions.
double Hash01(int32 I, int32 Salt)
{
    uint32 H = uint32(I) * 2654435761u ^ uint32(Salt) * 40503u;
    H ^= H >> 13;
    H *= 0x5bd1e995u;
    H ^= H >> 15;
    return double(H) / double(0xFFFFFFFFu);
}

struct FThermal
{
    double X, Y;       // metres, drift origin
    double DriftX, DriftY; // m/s slow drift
    double R;          // metres radius
    double Strength;   // m/s peak updraft
};

FThermal Thermal(int32 I)
{
    FThermal T;
    T.X = (Hash01(I, 0) * 2.0 - 1.0) * 320.0;
    T.Y = (Hash01(I, 1) * 2.0 - 1.0) * 380.0;
    T.DriftX = (Hash01(I, 2) - 0.5) * 2.0;
    T.DriftY = (Hash01(I, 3) - 0.5) * 2.0;
    T.R = 18.0 + Hash01(I, 4) * 30.0;
    T.Strength = 3.0 + Hash01(I, 5) * 5.0;
    return T;
}
}

FVector Sample(const FVector& P, double Time)
{
    // Metres internally.
    const double X = P.X / 100.0, Y = P.Y / 100.0, Z = P.Z / 100.0;

    // Base wind: slowly rotating direction + breathing speed (metres/second).
    const double Dir = 0.35 * Time + 2.5 * FMath::PerlinNoise1D((float)(Time * 0.02));
    const double BaseSpeed = 2.5 + 1.5 * FMath::PerlinNoise1D((float)(Time * 0.015 + 40.0));
    const FVector Base(BaseSpeed * FMath::Cos(Dir), BaseSpeed * FMath::Sin(Dir), 0.0);

    // Gust turbulence: three decorrelated 3D noise channels (each -1..1).
    const double GX = FMath::PerlinNoise3D(FVector((float)(X * 0.05), (float)(Y * 0.05), (float)(Time * 0.30)));
    const double GY = FMath::PerlinNoise3D(FVector((float)(X * 0.05 + 100.0), (float)(Y * 0.05 + 100.0), (float)(Time * 0.30 + 50.0)));
    const double GZ = FMath::PerlinNoise3D(FVector((float)(X * 0.05 + 200.0), (float)(Y * 0.05 + 200.0), (float)(Time * 0.30 + 100.0)));
    const FVector Gust(GX, GY, GZ);

    // Thermals: drifting columns of buoyant updraft, peaking near 80 m.
    double Updraft = 0.0;
    for (int32 I = 0; I < ThermalCount; ++I)
    {
        const FThermal T = Thermal(I);
        const double Tx = T.X + T.DriftX * Time;
        const double Ty = T.Y + T.DriftY * Time;
        const double Dx = X - Tx, Dy = Y - Ty;
        const double Radial = FMath::Exp(-(Dx * Dx + Dy * Dy) / (T.R * T.R));
        // Vertical profile: zero at the ground, peaks at 80 m, decays above.
        const double Zp = Z <= 0.0 ? 0.0 : (Z / 80.0) * FMath::Exp(1.0 - Z / 80.0);
        Updraft += T.Strength * Radial * Zp;
    }

    // Terrain/building/tree windward lift is layered in elsewhere
    // (Born2FlapWeather::Wind via WindwardLift + the level's height sampler)
    // because this field has no terrain access. Here it supplies base wind,
    // turbulence and thermals only.
    FVector Wind = Base + Gust * 3.0;
    Wind.Z = Updraft + Gust.Z * 0.6;
    return Wind;
}

double PhaseNoise(const FVector& P, double Time)
{
    // Turbulence magnitude drives the resonance counter-input in rad/s.
    const FVector Wind = Sample(P, Time);
    const double BaseSpeed = 2.5 + 1.5 * FMath::PerlinNoise1D((float)(Time * 0.015 + 40.0));
    return FMath::Clamp((Wind - FVector(0, 0, Wind.Z)).Size() * 0.6 + FMath::Abs(Wind.Z) * 0.4, 0.0, 4.0);
}

double Gustiness(const FVector& P, double Time)
{
    return FMath::Clamp(Sample(P, Time).Size() / 12.0, 0.0, 1.0);
}

double WindwardLift(const FVector& P, const FVector& Wind, FHeightSampler Height)
{
    const double W = FMath::Sqrt(Wind.X * Wind.X + Wind.Y * Wind.Y);
    if (W < 0.25 || !Height) return 0.0;

    // Windward lift lives on the face the air piles against — which is downwind
    // of a bird riding the upwash. Probe downwind (with the wind) so the obstacle
    // ahead of the airflow (sea wall, headland, ridge, treeline, building) reads
    // correctly on its windward side, not the sheltered lee. Work in metres.
    const FVector2D Down = FVector2D(Wind.X, Wind.Y).GetSafeNormal();
    const double X = P.X / 100.0, Y = P.Y / 100.0, Z = P.Z / 100.0;
    const double Ground = Height(P.X, P.Y) / 100.0;   // metres under the bird

    // Upwash is a foot-of-obstacle effect: its reach is a few obstacle-heights,
    // so a distant ridge never lifts a bird kilometres away. The column rises
    // with the obstacle and fades once the bird tops the crest. Higher terrain
    // (more relief) always deflects more air — the tallest/steepest obstacle
    // ahead dominates locally.
    double Best = 0.0;
    for (double D : { 2.0, 4.0, 8.0, 16.0, 32.0, 64.0, 128.0, 256.0, 512.0, 1024.0, 2048.0, 4096.0 })
    {
        const double H = Height((X + Down.X * D) * 100.0, (Y + Down.Y * D) * 100.0) / 100.0;
        const double Relief = H - Ground;
        if (Relief <= 0.0) continue;
        if (D > Relief * 4.0) continue;   // beyond the upwash reach
        const double Falloff = FMath::Exp(-FMath::Max(0.0, Z - H) / FMath::Max(40.0, Relief * 0.75));
        Best = FMath::Max(Best, (Relief / (D + Relief)) * Falloff);
    }
    return FMath::Clamp(W * Best * 2.5, 0.0, 18.0);
}

double LeeDraft(const FVector& P, const FVector& Wind, FHeightSampler Height)
{
    const double W = FMath::Sqrt(Wind.X * Wind.X + Wind.Y * Wind.Y);
    if (W < 0.25 || !Height) return 0.0;

    // Lee downdraft lives on the sheltered face the air spills down after
    // crossing a crest — which is upwind of a bird caught in the sinking rotor.
    // Probe upwind (against the wind) so the obstacle the flow just descended
    // (sea wall, headland, ridge, treeline, building) reads correctly on its
    // lee side, not the upwash face. Work in metres.
    const FVector2D Up = -FVector2D(Wind.X, Wind.Y).GetSafeNormal();
    const double X = P.X / 100.0, Y = P.Y / 100.0, Z = P.Z / 100.0;
    const double Ground = Height(P.X, P.Y) / 100.0;   // metres under the bird

    // The sink is a foot-of-the-lee-slope effect: its reach is a few obstacle
    // heights downwind of the crest and fades with height above it. Higher
    // terrain (more relief) spills more air — the tallest/steepest obstacle
    // upwind dominates locally.
    double Best = 0.0;
    for (double D : { 2.0, 4.0, 8.0, 16.0, 32.0, 64.0, 128.0, 256.0, 512.0, 1024.0, 2048.0, 4096.0 })
    {
        const double H = Height((X + Up.X * D) * 100.0, (Y + Up.Y * D) * 100.0) / 100.0;
        const double Relief = H - Ground;
        if (Relief <= 0.0) continue;
        if (D > Relief * 5.0) continue;   // beyond the lee-sink reach
        const double Falloff = FMath::Exp(-FMath::Max(0.0, Z - H) / FMath::Max(60.0, Relief * 0.9));
        Best = FMath::Max(Best, (Relief / (D + Relief)) * Falloff);
    }
    // Signed downward: callers add it straight onto Result.Z.
    return -FMath::Clamp(W * Best * 2.0, 0.0, 14.0);
}

namespace
{
// Lateral relief gradient (dimensionless slope) — the "sharpness" of an edge.
// Warehouse roofs, canopy rims and cliff lips read steep; rolling terrain low.
double EdgeSharpness(FHeightSampler Height, double X, double Y, double StepM)
{
    if (!Height) return 0.0;
    const double S = StepM * 100.0;   // cm probe width
    const double Hx = Height(X + S, Y) - Height(X - S, Y);
    const double Hy = Height(X, Y + S) - Height(X, Y - S);
    return FMath::Sqrt(Hx * Hx + Hy * Hy) / (2.0 * S);
}
}

FVector EdgeVortices(const FVector& P, const FVector& Wind, FHeightSampler Height, double Time)
{
    // Alternating vortex street shed from sharp obstacle edges. The phase is a
    // travelling wave — it advances with time AND advects downwind — so the
    // street is coherent: a bird crossing the wake feels a transverse push that
    // flips sign every half period (a Kármán street), not independent noise.
    const double W = FMath::Sqrt(Wind.X * Wind.X + Wind.Y * Wind.Y);
    if (W < 0.5 || !Height) return FVector::ZeroVector;
    const FVector2D Dir = FVector2D(Wind.X, Wind.Y).GetSafeNormal();
    const FVector2D Nrm(-Dir.Y, Dir.X);
    const double X = P.X / 100.0, Y = P.Y / 100.0, Z = P.Z / 100.0;

    // The sharpest upwind edge within reach dominates the local street.
    double BestSlope = 0.0, BestD = 0.0, BestTop = 0.0;
    for (double D : { 4.0, 8.0, 16.0, 32.0, 64.0, 128.0 })
    {
        const double Qx = X - Dir.X * D, Qy = Y - Dir.Y * D;
        const double S = EdgeSharpness(Height, Qx * 100.0, Qy * 100.0, 3.0);
        if (S > BestSlope) { BestSlope = S; BestD = D; BestTop = Height(Qx * 100.0, Qy * 100.0) / 100.0; }
    }
    if (BestSlope < 0.20) return FVector::ZeroVector;   // no sharp edge

    // Strouhal shedding (St ~ 0.2) at the edge's length scale; the wake advects
    // at a fraction of the wind and decays downwind + above the obstacle top.
    const double EdgeSize = FMath::Clamp(BestSlope * 6.0, 6.0, 60.0);
    const double Freq = 0.20 * W / EdgeSize;
    const double Uadv = 0.8 * W;
    const double PhaseRad = Freq * (Time - BestD / Uadv);
    const double WakeLen = FMath::Max(30.0, EdgeSize * 10.0);
    const double Decay = FMath::Exp(-BestD / WakeLen) * FMath::Exp(-FMath::Max(0.0, Z - BestTop) / 40.0);
    const double A = FMath::Clamp(0.5 * W * BestSlope * Decay, 0.0, 3.0);

    FVector V;
    V.X = Dir.X * (-0.35 * A * FMath::Sin(2.0 * PhaseRad)) + Nrm.X * (A * FMath::Sin(PhaseRad));
    V.Y = Dir.Y * (-0.35 * A * FMath::Sin(2.0 * PhaseRad)) + Nrm.Y * (A * FMath::Sin(PhaseRad));
    V.Z = 0.5 * A * FMath::Cos(PhaseRad) * Decay;
    return V;
}

FVector Downburst(const FVector& P, double Time, double GustLevel)
{
    // Gusty weather only: a set of deterministic microburst cells fire on slow
    // independent periods. Each is a sinking column aloft that turns into a
    // radial outflow as it meets the ground — the classic aviation fallwind.
    if (GustLevel < 0.35) return FVector::ZeroVector;
    const double X = P.X / 100.0, Y = P.Y / 100.0, Z = P.Z / 100.0;
    FVector Acc = FVector::ZeroVector;
    for (int32 I = 0; I < 6; ++I)
    {
        const double Cx = (Hash01(I, 7) * 2.0 - 1.0) * 400.0;
        const double Cy = (Hash01(I, 8) * 2.0 - 1.0) * 400.0;
        const double Period = 90.0 + Hash01(I, 9) * 120.0;
        const double Phase0 = Hash01(I, 10) * Period;
        const double T = FMath::Fmod(Time + Phase0, Period);
        const double Active = FMath::Exp(-FMath::Square((T - Period * 0.35) / (Period * 0.08)));
        if (Active < 0.05) continue;
        const double R = 40.0 + Hash01(I, 11) * 60.0;
        const double R2 = (X - Cx) * (X - Cx) + (Y - Cy) * (Y - Cy);
        const double Radial = FMath::Exp(-R2 / (R * R));
        // Sinking core: strongest a little aloft, tapering to zero at the ground.
        const double Sink = FMath::Exp(-FMath::Max(0.0, Z - 15.0) / 120.0) * FMath::Clamp(Z / 15.0, 0.0, 1.0);
        Acc.Z -= (8.0 + 6.0 * GustLevel) * Radial * Sink * Active;
        // Near-surface outflow: air spreads radially outward as it hits the ground.
        const double Outflow = (9.0 + 7.0 * GustLevel) * Radial * Active * FMath::Exp(-FMath::Max(0.0, Z) / 25.0);
        const FVector2D Rd((float)(X - Cx), (float)(Y - Cy));
        if (Rd.Size() > 1.0) { const FVector2D O = Rd.GetSafeNormal(); Acc.X += O.X * Outflow; Acc.Y += O.Y * Outflow; }
    }
    return Acc;
}

FVector GroundReflection(const FVector& P, const FVector& Wind, FHeightSampler Height)
{
    // Near any solid surface the impenetrable boundary redirects the flow into
    // ground-parallel motion: the vertical component is suppressed (or, where
    // the flow points into an up-slope, mirrored into a weak upward bounce) and
    // the horizontal wind follows the local terrain through a thin shear layer.
    if (!Height) return FVector::ZeroVector;
    const double H0 = Height(P.X, P.Y);           // cm
    const double h = (P.Z - H0) / 100.0;          // metres above surface
    if (h > 60.0) return FVector::ZeroVector;     // only near the surface
    const double Fall = FMath::Exp(-h / 18.0);    // shear-layer thickness 18 m
    const double S = 400.0;                       // cm probe width
    const double gx = (Height(P.X + S, P.Y) - Height(P.X - S, P.Y)) / (2.0 * S);
    const double gy = (Height(P.X, P.Y + S) - Height(P.X, P.Y - S)) / (2.0 * S);
    FVector N(-gx, -gy, 1.0); N.Normalize();      // upward surface normal
    const double Wn = Wind | N;
    const FVector Tangential = Wind - N * Wn;     // ground-parallel part
    const double IntoSurface = FMath::Clamp(-Wn / FMath::Max(0.5, Wind.Size()), 0.0, 1.0);
    // The reflection only matters when the flow points into the surface; the
    // tangential component rides the slope, the mirrored normal component bounces.
    return (Tangential * 0.55 + (Wind - N * (2.0 * Wn)) * 0.45 * IntoSurface) * Fall;
}

double WaveDraft(const FVector& P, const FVector& Wind, FWaveSampler Waves, double Time)
{
    // The moving water surface is an impenetrable boundary just like terrain:
    // horizontal wind hitting a wave face is deflected vertically (w = ∇H · v),
    // strongest at the surface and decaying upward. Metres internally.
    if (!Waves) return 0.0;
    const double W = FMath::Sqrt(Wind.X * Wind.X + Wind.Y * Wind.Y);
    if (W < 0.25) return 0.0;
    const double H = Waves(P.X, P.Y, Time);       // cm, animated surface
    const double h = (P.Z - H) / 100.0;           // metres above surface
    if (h < 0.0 || h > 40.0) return 0.0;          // underwater or out of reach
    const double S = 300.0;                       // cm probe width
    const double gx = (Waves(P.X + S, P.Y, Time) - Waves(P.X - S, P.Y, Time)) / (2.0 * S);
    const double gy = (Waves(P.X, P.Y + S, Time) - Waves(P.X, P.Y - S, Time)) / (2.0 * S);
    const double wSurface = gx * Wind.X + gy * Wind.Y;   // m/s, signed
    const double Decay = FMath::Exp(-h / 8.0);           // ~8 m shear layer
    return FMath::Clamp(wSurface * 3.0 * Decay, -6.0, 6.0);
}

FVector WaveVortices(const FVector& P, const FVector& Wind, FWaveSampler Waves, double Time)
{
    // Mirror EdgeVortices, but the "obstacle" is a wave crest: the sharpest
    // upwind crest sheds an alternating Kármán street whose phase advances
    // with time and advects downwind. Metres internally.
    const double W = FMath::Sqrt(Wind.X * Wind.X + Wind.Y * Wind.Y);
    if (W < 0.5 || !Waves) return FVector::ZeroVector;
    const FVector2D Dir = FVector2D(Wind.X, Wind.Y).GetSafeNormal();
    const FVector2D Nrm(-Dir.Y, Dir.X);
    const double X = P.X / 100.0, Y = P.Y / 100.0, Z = P.Z / 100.0;

    double BestSlope = 0.0, BestD = 0.0, BestTop = 0.0;
    for (double D : { 2.0, 4.0, 8.0, 16.0, 32.0, 64.0 })
    {
        const double Qx = X - Dir.X * D, Qy = Y - Dir.Y * D;
        const double S = 300.0;   // cm probe width
        const double Hx = Waves(Qx * 100.0 + S, Qy * 100.0, Time) - Waves(Qx * 100.0 - S, Qy * 100.0, Time);
        const double Hy = Waves(Qx * 100.0, Qy * 100.0 + S, Time) - Waves(Qx * 100.0, Qy * 100.0 - S, Time);
        const double Slope = FMath::Sqrt(Hx * Hx + Hy * Hy) / (2.0 * S);
        if (Slope > BestSlope) { BestSlope = Slope; BestD = D; BestTop = Waves(Qx * 100.0, Qy * 100.0, Time) / 100.0; }
    }
    if (BestSlope < 0.02) return FVector::ZeroVector;   // no crest (open/glassy water)

    const double CrestSize = FMath::Clamp(BestSlope * 40.0, 2.0, 40.0);
    const double Freq = 0.20 * W / CrestSize;
    const double Uadv = 0.8 * W;
    const double PhaseRad = Freq * (Time - BestD / Uadv);
    const double WakeLen = FMath::Max(15.0, CrestSize * 8.0);
    const double Decay = FMath::Exp(-BestD / WakeLen) * FMath::Exp(-FMath::Max(0.0, Z - BestTop) / 12.0);
    const double A = FMath::Clamp(0.6 * W * BestSlope * Decay, 0.0, 3.5);

    FVector V;
    V.X = Dir.X * (-0.35 * A * FMath::Sin(2.0 * PhaseRad)) + Nrm.X * (A * FMath::Sin(PhaseRad));
    V.Y = Dir.Y * (-0.35 * A * FMath::Sin(2.0 * PhaseRad)) + Nrm.Y * (A * FMath::Sin(PhaseRad));
    V.Z = 0.5 * A * FMath::Cos(PhaseRad) * Decay;
    return V;
}

namespace
{
// Forest density 0..1 from canopy depth (obstacle-top minus ground, metres).
// Scattered trees (<= 3 m of canopy) read as open ground; a closed ~20 m stand
// reads as full forest. This single scalar drives drag, thermal and edge lift.
double ForestDensity(double TopM, double GroundM)
{
    const double Canopy = TopM - GroundM;
    if (Canopy <= 3.0) return 0.0;
    return FMath::Clamp((Canopy - 3.0) / 17.0, 0.0, 1.0);
}
}

FForestWind ForestWind(const FVector& P, const FVector& Wind, FHeightSampler TopHeight, FHeightSampler GroundHeight, double Time)
{
    FForestWind Out;
    if (!TopHeight || !GroundHeight) return Out;

    const double W = FMath::Sqrt(Wind.X * Wind.X + Wind.Y * Wind.Y);
    const double Z = P.Z / 100.0;
    const double Ground = GroundHeight(P.X, P.Y) / 100.0;
    const double Top = TopHeight(P.X, P.Y) / 100.0;
    const double D = ForestDensity(Top, Ground);
    if (D <= 0.0 && W < 0.25) return Out;

    // (1) Canopy drag — "trees dampen wind, but are slightly transient to it".
    //     A dense stand blocks more (reads solid); a thin wood is porous. The
    //     shelter is full within the crown and fades on a tree-height scale
    //     above it; below the crown the trunk space stays partly open.
    const double Above = FMath::Exp(-FMath::Max(0.0, Z - Top) / 8.0);
    const double Below = FMath::Clamp(1.0 - FMath::Max(0.0, (Top - 18.0) - Z) / 18.0, 0.0, 1.0);
    const double DampMax = 0.20 + 0.45 * D;   // 0.20 (thin) .. 0.65 (dense)
    Out.Damp = 1.0 - DampMax * (Above * Below);

    // (2) Always-on foliage thermal — trees vent heat and moisture upward even
    //     in calm air. Peaks just above the canopy top; denser/taller stands
    //     vent harder and from a broader plume.
    const double ThermalPeak = Top + 4.0;
    const double ThermalSigma = FMath::Max(6.0, 6.0 + D * 10.0);
    const double Thermal = (0.35 + 1.05 * D) * FMath::Exp(-FMath::Square((Z - ThermalPeak) / ThermalSigma));

    // (3) Windward-edge deflection — the "beginning of the forest" is where the
    //     density rises in the wind direction (grad D · wind > 0): the impinging
    //     flow is forced up the leading edge. Stronger with wind speed, taller
    //     canopy and a sharper edge; decays above the canopy top.
    double Edge = 0.0;
    if (W >= 0.25)
    {
        const FVector2D Dir = FVector2D(Wind.X, Wind.Y).GetSafeNormal();
        const double Step = FMath::Clamp(4.0 + 20.0 * D, 6.0, 24.0);   // metres
        const double Dp = ForestDensity(TopHeight(P.X + Dir.X * Step * 100.0, P.Y + Dir.Y * Step * 100.0) / 100.0,
                                        GroundHeight(P.X + Dir.X * Step * 100.0, P.Y + Dir.Y * Step * 100.0) / 100.0);
        const double Dm = ForestDensity(TopHeight(P.X - Dir.X * Step * 100.0, P.Y - Dir.Y * Step * 100.0) / 100.0,
                                        GroundHeight(P.X - Dir.X * Step * 100.0, P.Y - Dir.Y * Step * 100.0) / 100.0);
        const double GradW = (Dp - Dm) / (2.0 * Step);                 // density / metre
        const double TreeH = FMath::Clamp(Top - Ground, 6.0, 24.0);    // metres
        const double EdgeWindow = FMath::Exp(-FMath::Max(0.0, Z - Top) / 6.0);
        Edge = 1.4 * W * TreeH * FMath::Max(0.0, GradW) * EdgeWindow;
    }

    Out.Lift = Thermal + FMath::Clamp(Edge, 0.0, 5.0);
    return Out;
}

namespace
{
    // Enclosed-building occluders, registered once per level at BeginPlay and
    // sampled every wind query. A building blocks the ambient field except
    // through its portals (main door + windows).
    TArray<FWindOccluder> GOccluders;
}

void RegisterOccluders(TArray<FWindOccluder>&& In)
{
    GOccluders = MoveTemp(In);
}

void ClearOccluders()
{
    GOccluders.Reset();
}

FVector ApplyOcclusion(const FVector& P, const FVector& Ambient)
{
    for (const FWindOccluder& O : GOccluders)
    {
        if (P.X < O.Min.X || P.X > O.Max.X ||
            P.Y < O.Min.Y || P.Y > O.Max.Y ||
            P.Z < O.Min.Z || P.Z > O.Max.Z) continue;

        // Inside: the ambient horizontal wind is replaced by a portal-driven
        // indoor flow. The main door admits a strong directional jet; windows
        // admit weak side leakage; the deep interior decays toward near-still
        // (plus the O.Leak crack term). Vertical motion is heavily damped —
        // roofs and floors block thermals and downwash.
        const FVector H(Ambient.X, Ambient.Y, 0.0);
        FVector Indoor = H * O.Leak;
        for (const FWindPortal& Prt : O.Portals)
        {
            const double Dist = FVector::Dist(P, Prt.Position) / 100.0;   // metres
            const double Inflow = FMath::Max(0.0, H | Prt.Normal);        // only flow INTO the opening
            const double Falloff = FMath::Max(1.0, Prt.Radius / 100.0);   // metres
            Indoor += Prt.Normal * (Inflow * Prt.Flow * FMath::Exp(-Dist / Falloff));
        }
        Indoor.Z = Ambient.Z * O.Leak;
        return Indoor;
    }
    return Ambient;
}
}