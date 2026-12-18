#pragma once
// Born2FlapWind.h — the atmospheric field: the third player in the valley.
//
// A procedurally-animated wind field (base wind + gust turbulence + drifting
// thermal columns + windward lift) sampled at any world point and time. It is
// the source of truth that feeds BOTH the flight physics (air-relative velocity +
// phase-noise the resonance layer must counter) and the aero-audio voices
// (wind hiss, wing-tone breakage, thermal leaf rustle, servo strain).

#include "CoreMinimal.h"

namespace Born2FlapWind
{
    // Atmospheric wind at world position P (centimetres) and time T (seconds).
    // Returns wind in metres/second, Unreal world axes (X/Y horizontal, Z up).
    FVector Sample(const FVector& P, double Time);

    // Turbulent wind-phase noise [rad/s] the MathCore resonance layer must
    // counter (b2f_math_set_wind_phase_noise). Scaled from gust magnitude.
    double PhaseNoise(const FVector& P, double Time);

    // Normalised 0..1 wind strength for vegetation/particle visual sway.
    double Gustiness(const FVector& P, double Time);

    // Height sampler: world X,Y (centimetres) -> obstacle-top height (centimetres).
    // Terrain, buildings and forest canopy all read through this so wind can
    // pile up against any of them alike.
    using FHeightSampler = double (*)(double X, double Y);

    // Windward lift [m/s, +Z]: horizontal wind deflected upward as it piles
    // against upwind terrain, buildings and trees. Wind = horizontal wind (m/s);
    // Height = the level's obstacle-top sampler. Zero when calm, unsampled, or
    // on the sheltered (lee) side of the obstacle.
    double WindwardLift(const FVector& P, const FVector& Wind, FHeightSampler Height);

    // Lee downdraft [m/s, signed]: horizontal wind sinking on the sheltered
    // (lee) side of terrain, buildings and trees after crossing the crest.
    // Wind = horizontal wind (m/s); Height = the level's obstacle-top sampler.
    // Zero when calm, unsampled, or on the windward side. Returns a downward
    // value (<=0) so callers can `Result.Z += ...` directly.
    double LeeDraft(const FVector& P, const FVector& Wind, FHeightSampler Height);

    // Building-edge vortex street [m/s]: alternating Kármán vortices shed from
    // sharp obstacle edges (warehouse roofs, canopy rims, cliff lips). A bird
    // crossing the wake feels a coherent transverse push that flips sign each
    // half period. Zero when calm, unsampled, or far from any sharp edge.
    FVector EdgeVortices(const FVector& P, const FVector& Wind, FHeightSampler Height, double Time);

    // Gusty-weather downburst / fallwind [m/s]: a deterministic, intermittent
    // microburst column that sinks aloft and spreads radially near the ground.
    // GustLevel 0..1 gates it — calm weather has no fallwinds. Returns signed
    // velocity (downward core + near-ground outflow) to add straight onto Wind.
    FVector Downburst(const FVector& P, double Time, double GustLevel);

    // Surface-reflected wind [m/s]: near any solid surface the impenetrable
    // boundary redirects the flow into ground-parallel motion. The vertical
    // component is suppressed and the horizontal wind follows the local slope,
    // decaying through a thin shear layer. Zero far from the surface.
    FVector GroundReflection(const FVector& P, const FVector& Wind, FHeightSampler Height);

    // Wave surface sampler: world X,Y (centimetres) + time (seconds) -> the
    // animated water-surface height in centimetres (OceanLevel + Gerstner
    // displacement). Provided by the water director; nullptr on levels with no
    // ocean. Unlike FHeightSampler (static terrain) this is time-dependent, so
    // the wind sees the actual moving waves, not a frozen waterline.
    using FWaveSampler = double (*)(double X, double Y, double Time);

    // Wave-slope up/down draft [m/s, +Z]: horizontal wind rides the moving wave
    // surface (the no-penetration boundary condition) — updraft on the windward
    // face, downdraft on the leeward face — decaying above the surface. Zero
    // over land, underwater, calm, or when no ocean sampler is present.
    double WaveDraft(const FVector& P, const FVector& Wind, FWaveSampler Waves, double Time);

    // Wave-crest vortex street [m/s]: alternating Kármán vortices shed from wave
    // crests, mirroring EdgeVortices but driven by the animated Gerstner surface.
    // A bird crossing the wake feels a coherent transverse push that flips sign
    // each half period. Zero over land, calm, or far from any crest.
    FVector WaveVortices(const FVector& P, const FVector& Wind, FWaveSampler Waves, double Time);

    // Forest canopy wind. Trees are NOT a solid wall: the canopy is porous
    // ("slightly transient to wind"), so it damps the horizontal wind only
    // partially, vents a weak always-on thermal updraft, and deflects the
    // impinging flow up its windward (leading) edge — strongest at the forest's
    // upwind margin where the density rises in the wind direction. Denser stands
    // read more solid (harder damping + stronger thermal) than thin woodland.
    struct FForestWind
    {
        double Damp = 1.0;    // horizontal-wind shelter 0..1 (1 = open air)
        double Lift = 0.0;    // additive vertical updraft [m/s, +Z]
    };
    // TopHeight = obstacle/canopy-top sampler; GroundHeight = bare-ground
    // sampler. Canopy depth (Top - Ground) is the forest density, so both
    // samplers are required. Zero everywhere when the two agree (open ground).
    FForestWind ForestWind(const FVector& P, const FVector& Wind, FHeightSampler TopHeight, FHeightSampler GroundHeight, double Time);

    // Enclosed-building wind occlusion. A building blocks the ambient field
    // except through its openings: a main entrance (strong) and windows (weak).
    // Sampled points inside get a portal-driven indoor flow instead of the raw
    // field, so the interior is sheltered but not dead-still.
    struct FWindPortal
    {
        FVector Position;         // world cm, portal centre (on/just inside the wall)
        FVector Normal;           // inward-facing unit normal (points into the interior)
        double  Radius = 100.0;   // cm, aperture falloff scale (door ~ door width)
        double  Flow = 0.3;       // 0..1 aperture efficiency (door ~1, window ~0.3)
    };
    struct FWindOccluder
    {
        FVector Min, Max;            // world cm, axis-aligned interior bounds
        TArray<FWindPortal> Portals; // openings (main door + windows)
        double Leak = 0.06;          // diffuse through-cracks fraction
    };

    // Replace the registry of occluders (level directors call this at BeginPlay).
    void RegisterOccluders(TArray<FWindOccluder>&& In);
    void ClearOccluders();

    // Blend P's ambient wind through any occluder containing it (world cm).
    FVector ApplyOcclusion(const FVector& P, const FVector& Ambient);
}