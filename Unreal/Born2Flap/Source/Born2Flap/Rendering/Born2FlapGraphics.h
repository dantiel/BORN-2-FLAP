#pragma once
// Born2FlapGraphics.h — renderer quality tiers + feature toggles.
//
// The renderer ships with Unreal's full shader stack (Lumen, Virtual Shadow
// Maps, TSR, Nanite, Substrate). What varies is how much of that stack runs on
// dedicated hardware vs. the software fallback paths. These tiers map onto
// console variables only — turning a feature off is exactly the "software
// method": Lumen falls back to screen-space + signed-distance-field tracing,
// reflections fall back to screen-space, volumetric fog falls back to plain
// exponential height fog, and so on. No extra software implementation lives
// here; the engine's non-HW path IS the fallback.

#include "CoreMinimal.h"

namespace Born2FlapGraphics
{
    // LOW is the long-shipping software baseline; each tier up enables more
    // hardware/shader features. Ordering matters for the settings menu.
    enum class EQuality : int32
    {
        Low = 0,     // software Lumen + screen-space reflections, no volumetric fog/clouds, no HW RT
        Medium = 1,  // + volumetric fog + volumetric clouds
        High = 2,    // + hardware ray tracing + HW Lumen reflections
        Epic = 3,    // + full hardware Lumen GI + MegaLights
        Count = 4
    };

    // Per-feature flags, all defaulting to the LOW (software) state. A tier
    // populates these; advanced toggles can override before Apply().
    struct FSettings
    {
        bool bVolumetricFog = false;
        bool bVolumetricClouds = false;
        bool bHardwareRayTracing = false;       // master r.RayTracing
        bool bHardwareLumenReflections = false; // r.Lumen.Reflections.HardwareRayTracing
        bool bHardwareLumenGI = false;          // r.Lumen.HardwareRayTracing (+ screen-probe gather)
        bool bMegaLights = false;               // r.MegaLights (experimental)
    };

    BORN2FLAP_API FSettings ForQuality(EQuality Q);
    BORN2FLAP_API void Apply(const FSettings& S);
    // Niagara particle effects (rain/snow/insect swarm) run on the hardware
    // path only (HIGH/EPIC); LOW/MEDIUM keep the instanced-mesh software
    // fallback. Mirrors the rest of the tier ladder.
    BORN2FLAP_API bool SupportsNiagara();
    // Read/save the tier to Config/FlightPreferences.ini [Graphics] Quality.
    BORN2FLAP_API int32 LoadQuality();
    BORN2FLAP_API void SaveQuality(int32 Q);
    // Load the saved tier and apply it (startup hook).
    BORN2FLAP_API void ApplySavedOrDefault();
    BORN2FLAP_API const TCHAR* QualityName(EQuality Q);

    // Motion blur: a user preference independent of the hardware tier. Stored
    // in [Graphics] MotionBlur as a 0..1 amount; the flight pawn scales its
    // per-camera strength by it (0 = fully disabled).
    BORN2FLAP_API float LoadMotionBlur();
    BORN2FLAP_API void  SaveMotionBlur(float Amount);
    // Reflect the setting in the global motion-blur pass immediately (on/off at
    // the console level) so the menu applies it without a re-spawn.
    BORN2FLAP_API void  ApplyMotionBlur(float Amount);

    // View distance: a performance knob, persisted in [Graphics]
    // ViewDistanceScale as a multiplier on r.ViewDistanceScale (1.0 = engine
    // default; lower culls closer and is cheaper on wide-open landscapes).
    BORN2FLAP_API float LoadViewDistance();
    BORN2FLAP_API void  SaveViewDistance(float Scale);
    BORN2FLAP_API void  ApplyViewDistance(float Scale);

    // Weather visuals: user-preference multipliers for the material responses
    // to rain wetness and foliage wind sway, persisted in [Graphics]. The
    // weather actor multiplies the MPC_Weather values by these every tick
    // (0 = effect fully off). Wetness default 0.75 tames the fully-soaked
    // mirror-gloss look; wind default 1.0 keeps the authored sway.
    BORN2FLAP_API float LoadWetnessIntensity();
    BORN2FLAP_API void  SaveWetnessIntensity(float V);
    BORN2FLAP_API void  ApplyWetnessIntensity(float V);  // update the cached multiplier live
    BORN2FLAP_API float GetWetnessIntensity();           // cached read for the weather tick
    BORN2FLAP_API float LoadWindSwayIntensity();
    BORN2FLAP_API void  SaveWindSwayIntensity(float V);
    BORN2FLAP_API void  ApplyWindSwayIntensity(float V);
    BORN2FLAP_API float GetWindSwayIntensity();

    // Wave simulation: performance levers for the Shiomori breaking surf,
    // persisted in [Graphics]. SurfDetail (0=Low,1=Medium,2=High) scales the
    // foam mesh fineness, wave count and rebuild rate; SurfSpray (0..1) scales
    // how many Niagara spray anchors the break throws (0 = fully off). Both
    // are cached live so the surf actor picks them up on its next rebuild.
    BORN2FLAP_API int32 LoadSurfDetail();
    BORN2FLAP_API void  SaveSurfDetail(int32 V);
    BORN2FLAP_API void  ApplySurfDetail(int32 V);   // update the cached tier live
    BORN2FLAP_API int32 GetSurfDetail();            // cached read for the surf tick
    BORN2FLAP_API float LoadSurfSpray();
    BORN2FLAP_API void  SaveSurfSpray(float V);
    BORN2FLAP_API void  ApplySurfSpray(float V);
    BORN2FLAP_API float GetSurfSpray();

    // Volumetric cloud quality: a resolution + ray-march fidelity ladder
    // independent of the master graphics tier, persisted in [Graphics]
    // CloudQuality (0=Low..3=Epic). This drives r.VolumetricRenderTarget.Mode
    // (quarter/half/full-resolution tracing + reconstruction) — the lever that
    // removes cloud pixelation — plus the per-ray sample budget cap.
    BORN2FLAP_API int32 LoadCloudQuality();
    BORN2FLAP_API void  SaveCloudQuality(int32 Q);
    BORN2FLAP_API void  ApplyCloudQuality(int32 Q);  // set CVars + cache live
    BORN2FLAP_API int32 GetCloudQuality();           // cached read

    // Master wave-simulation toggle: gates BOTH the Niagara Fluids shallow-water
    // sim AND the GPU-WPO breaking-surf strip + foam/spray emitters. Persisted
    // in [Graphics] WaveSim (0/1), default ON. This is the "checkbox" that turns
    // the whole wave simulation on/off; r.B2F.NiagaraFluidWater separately A/B's
    // the sim type (Niagara fluids vs the mobile-compatible WPO fallback).
    BORN2FLAP_API bool LoadWaveSim();
    BORN2FLAP_API void SaveWaveSim(bool bOn);
    BORN2FLAP_API void ApplyWaveSim(bool bOn);
    BORN2FLAP_API bool GetWaveSim();     // cached read, honours the console var

    // FPS counter: a HUD overlay toggle, persisted in [Graphics] ShowFps.
    // Defaults to ON so the frame-rate readout is visible out of the box.
    BORN2FLAP_API bool LoadShowFps();
    BORN2FLAP_API void SaveShowFps(bool bOn);

    // Input-visualizer overlay (F9 show/hide) behaviour, persisted in
    // [Graphics]. MouseVisualizerAuto (default ON/AUTO) fades the mouse halo
    // after a short idle; OFF hides it. RcVisualizerAlwaysOn (default
    // ON/ALWAYS) keeps the stick gimbals up even while steering with the
    // mouse; AUTO shows them only while a transmitter is connected.
    BORN2FLAP_API bool LoadMouseVisualizerAuto();
    BORN2FLAP_API void SaveMouseVisualizerAuto(bool bOn);
    BORN2FLAP_API void ApplyMouseVisualizerAuto(bool bOn);
    BORN2FLAP_API bool GetMouseVisualizerAuto();
    BORN2FLAP_API bool LoadRcVisualizerAlwaysOn();
    BORN2FLAP_API void SaveRcVisualizerAlwaysOn(bool bOn);
    BORN2FLAP_API void ApplyRcVisualizerAlwaysOn(bool bOn);
    BORN2FLAP_API bool GetRcVisualizerAlwaysOn();
}