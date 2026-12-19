#include "Rendering/Born2FlapGraphics.h"
#include "HAL/IConsoleManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/FileManager.h"

namespace
{
// Live multipliers consumed by ABorn2FlapWeather every tick. Seeded from the
// persisted [Graphics] values at startup; the settings menu updates them
// immediately through Apply*() so a slider move re-tints the rain without a
// reload. Defaults mirror Load*(): wetness 0.75 (the soaked mirror-gloss is
// intentionally tamed out of the box), wind sway 1.0 (authored strength).
float GWetnessIntensity = 0.75f;
float GWindSwayIntensity = 1.0f;
// Surf performance levers (seeded in ApplySavedOrDefault): detail tier 0..2
// and spray amount 0..1. Read every rebuild by the breaking-surf actor.
int32 GSurfDetail = 2;
float GSurfSpray = 1.0f;
// Volumetric cloud quality tier (seeded in ApplySavedOrDefault): 0=Low..3=Epic.
// Cached live so the weather actor derives its per-component sample scales from
// the same value the menu just set.
int32 GCloudQuality = 2;
// Master wave-simulation toggle (seeded in ApplySavedOrDefault): gates both the
// Niagara Fluids shallow-water sim AND the WPO breaking-surf strip + foam/spray.
bool GWaveSim = true;
// Input-visualizer overlay behaviour (seeded in ApplySavedOrDefault): mouse
// halo AUTO-fade toggle and RC gimbal always-on toggle.
bool GMouseVisualizerAuto = true;
bool GRcVisualizerAlwaysOn = true;

FString PreferencesPath()
{
    return FPaths::ProjectSavedDir() / (FParse::Param(FCommandLine::Get(), TEXT("B2FDesktopInputTest"))
        ? TEXT("Automation/FlightPreferences.ini") : TEXT("Config/FlightPreferences.ini"));
}

// Missing console variables are silently ignored: MegaLights is experimental
// and r.RayTracing may be absent on non-DXR platforms, so every toggle must
// degrade to a no-op rather than an assert.
void SetCVar(const TCHAR* Name, int32 Value)
{
    if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
    {
        Var->Set(Value, ECVF_SetByCode);
    }
}

void SetCVarF(const TCHAR* Name, float Value)
{
    if (IConsoleVariable* Var = IConsoleManager::Get().FindConsoleVariable(Name))
    {
        Var->Set(Value, ECVF_SetByCode);
    }
}
}  // namespace

namespace Born2FlapGraphics
{

// LOD hold distance per tier: LOW pulls low-poly LODs in early (cheap
// silhouettes), EPIC holds full-detail LOD0 furthest out. This is the
// multiplier on the engine's LOD switch distance, and the view-range scale
// rides on top so distant landmarks keep their detail when the range is pushed.
static float LODDistanceScaleForSettings(const FSettings& S)
{
    if (S.bHardwareLumenGI)    return 1.6f;   // EPIC
    if (S.bHardwareRayTracing) return 1.3f;   // HIGH
    if (S.bVolumetricFog)      return 1.0f;   // MEDIUM
    return 0.7f;                              // LOW
}

static void ApplyLODDistanceScale(const FSettings& S, float ViewScale)
{
    const float LOD = LODDistanceScaleForSettings(S) * FMath::Clamp(ViewScale, 0.5f, 2.0f);
    SetCVarF(TEXT("r.StaticMeshLODDistanceScale"), LOD);
    SetCVarF(TEXT("r.FoliageLODDistanceScale"), LOD);
    SetCVarF(TEXT("foliage.LODDistanceScale"), LOD);
}

FSettings ForQuality(EQuality Q)
{
    FSettings S;
    switch (Q)
    {
    case EQuality::Medium:
        S.bVolumetricFog = true;
        S.bVolumetricClouds = true;
        break;
    case EQuality::High:
        S.bVolumetricFog = true;
        S.bVolumetricClouds = true;
        S.bHardwareRayTracing = true;
        S.bHardwareLumenReflections = true;
        break;
    case EQuality::Epic:
        S.bVolumetricFog = true;
        S.bVolumetricClouds = true;
        S.bHardwareRayTracing = true;
        S.bHardwareLumenReflections = true;
        S.bHardwareLumenGI = true;
        S.bMegaLights = true;
        break;
    case EQuality::Low:
    default:
        break;
    }
    return S;
}

bool SupportsNiagara()
{
    return LoadQuality() >= static_cast<int32>(EQuality::High);
}

void Apply(const FSettings& S)
{
    SetCVar(TEXT("r.VolumetricFog"), S.bVolumetricFog ? 1 : 0);
    SetCVar(TEXT("r.VolumetricCloud"), S.bVolumetricClouds ? 1 : 0);
    SetCVar(TEXT("r.RayTracing"), S.bHardwareRayTracing ? 1 : 0);
    SetCVar(TEXT("r.Lumen.Reflections.HardwareRayTracing"), S.bHardwareLumenReflections ? 1 : 0);
    SetCVar(TEXT("r.Lumen.HardwareRayTracing"), S.bHardwareLumenGI ? 1 : 0);
    SetCVar(TEXT("r.Lumen.ScreenProbeGather.HardwareRayTracing"), S.bHardwareLumenGI ? 1 : 0);
    SetCVar(TEXT("r.MegaLights"), S.bMegaLights ? 1 : 0);

    // Lumen fidelity ladder. EPIC gathers at 2x quality, doubles the
    // surface-cache card resolution (foliage cards keep their real
    // silhouettes) and traces rougher surfaces; lower tiers stay on the
    // engine defaults.
    const bool bEpic = S.bHardwareLumenGI;
    SetCVarF(TEXT("r.LumenFinalGatherQuality"), bEpic ? 2.f : 1.f);
    SetCVar(TEXT("r.LumenScene.SurfaceCache.CardMaxResolution"), bEpic ? 512 : 256);
    SetCVarF(TEXT("r.Lumen.Reflections.MaxRoughnessToTrace"), bEpic ? .6f : .4f);
    SetCVar(TEXT("r.Lumen.TranslucencyVolume.Enable"), 1);
    // Ambient floor: skylight leaks through surface occlusion into the
    // blackest pockets — under-canopy forest shade, rock creases, dense
    // grass. EPIC leaks hardest (sky light visibly reaches sheltered
    // ground), HIGH leaks moderately, LOW/MEDIUM keep engine defaults.
    SetCVarF(TEXT("r.Lumen.SkylightLeaking"), bEpic ? .12f : (S.bHardwareRayTracing ? .04f : .005f));

    // Shadow softness: VSM is disabled (Nanite fault), so HIGH/EPIC run the
    // conventional shadow maps through PCSS (distance-dependent penumbra)
    // while LOW/MEDIUM keep the cheap uniform filter.
    // PCSS (r.Shadow.FilterMethod=1) needs the TDirectionalPercentageCloser
    // ShadowProjectionPS permutation, which is only compiled for SM5/SM6
    // platforms (bSupportsPercentageCloserShadows). The iOS/Android mobile
    // forward renderer (METAL_ES3_1 / Vulkan ES3.1) does NOT declare support,
    // so the shader is absent from the cooked library and requesting it
    // hard-crashes (check() in FGlobalShaderMap::GetShader) on the first
    // directional-light shadow projection. Never enable PCSS on mobile.
#if PLATFORM_DESKTOP
    SetCVar(TEXT("r.Shadow.FilterMethod"), (S.bHardwareRayTracing || bEpic) ? 1 : 0);
#else
    SetCVar(TEXT("r.Shadow.FilterMethod"), 0);
#endif

    // Foliage / geometry detail ladder. Every Nature + Yunsha flora mesh
    // carries auto-generated 4-level LODs (grass/leaf/fern 100/35/12/3.5%
    // triangles; trees 100/65/25/6%). LOW pulls those low-poly LODs in early
    // (cheap silhouettes), EPIC holds full-detail LOD0 further out. The scale
    // is the engine's LOD switch-distance multiplier: <1 switches closer. It
    // also rides the persisted view-range scale so a wide viewing range keeps
    // full detail further out (and a short one sheds it early).
    ApplyLODDistanceScale(S, LoadViewDistance());
}

int32 LoadQuality()
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    // Default HIGH: hardware reflections + volumetric, but not the experimental
    // MegaLights or full HW GI — the best "many shaders" baseline without the
    // most aggressive paths. Players can raise to EPIC or drop to LOW.
    int32 Q = static_cast<int32>(EQuality::High);
    Config.GetInt(TEXT("Graphics"), TEXT("Quality"), Q);
    return FMath::Clamp(Q, 0, static_cast<int32>(EQuality::Count) - 1);
}

void SaveQuality(int32 Q)
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    Config.bCanSaveAllSections = true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.SetInt64(TEXT("Graphics"), TEXT("Quality"),
        FMath::Clamp(Q, 0, static_cast<int32>(EQuality::Count) - 1));
    Config.Write(Path);
}

float LoadMotionBlur()
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    float Amount = 0.5f;
    Config.GetFloat(TEXT("Graphics"), TEXT("MotionBlur"), Amount);
    return FMath::IsFinite(Amount) ? FMath::Clamp(Amount, 0.f, 1.f) : 0.5f;
}

void SaveMotionBlur(float Amount)
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    Config.bCanSaveAllSections = true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.SetFloat(TEXT("Graphics"), TEXT("MotionBlur"),
        FMath::Clamp(Amount, 0.f, 1.f));
    Config.Write(Path);
}

void ApplyMotionBlur(float Amount)
{
    // 0 disables the whole pass (cheapest), otherwise full quality. The flight
    // pawn also scales its per-camera post-process amount by this value; the
    // global r.MotionBlur.Amount scalar is left at its engine default so the
    // per-camera override keeps its familiar 1:1 look.
    SetCVar(TEXT("r.MotionBlurQuality"), Amount <= 0.f ? 0 : 4);
}

float LoadViewDistance()
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    float Scale = 1.0f;
    Config.GetFloat(TEXT("Graphics"), TEXT("ViewDistanceScale"), Scale);
    return FMath::IsFinite(Scale) ? FMath::Clamp(Scale, 0.5f, 2.0f) : 1.0f;
}

void SaveViewDistance(float Scale)
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    Config.bCanSaveAllSections = true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.SetFloat(TEXT("Graphics"), TEXT("ViewDistanceScale"),
        FMath::Clamp(Scale, 0.5f, 2.0f));
    Config.Write(Path);
}

void ApplyViewDistance(float Scale)
{
    // r.ViewDistanceScale scales every distance-based cull (static meshes,
    // foliage, skeletal LOD, HLOD) — the single most effective performance
    // knob for wide-open landscapes. Lower values cull closer.
    SetCVarF(TEXT("r.ViewDistanceScale"), FMath::Clamp(Scale, 0.5f, 2.0f));
    // The LOD switch distance follows the viewing range: pushing the range out
    // also holds full-detail LOD0 further (distant landmarks keep their detail
    // instead of popping to low-poly silhouettes), pulling it in sheds detail
    // early for performance.
    ApplyLODDistanceScale(ForQuality(static_cast<EQuality>(LoadQuality())), Scale);
}

float LoadWetnessIntensity()
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    float V = 0.75f;
    Config.GetFloat(TEXT("Graphics"), TEXT("WetnessIntensity"), V);
    return FMath::IsFinite(V) ? FMath::Clamp(V, 0.f, 1.f) : 0.75f;
}

void SaveWetnessIntensity(float V)
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    Config.bCanSaveAllSections = true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.SetFloat(TEXT("Graphics"), TEXT("WetnessIntensity"), FMath::Clamp(V, 0.f, 1.f));
    Config.Write(Path);
}

void ApplyWetnessIntensity(float V)
{
    GWetnessIntensity = FMath::Clamp(V, 0.f, 1.f);
}

float GetWetnessIntensity()
{
    return GWetnessIntensity;
}

float LoadWindSwayIntensity()
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    float V = 1.0f;
    Config.GetFloat(TEXT("Graphics"), TEXT("WindSwayIntensity"), V);
    return FMath::IsFinite(V) ? FMath::Clamp(V, 0.f, 2.f) : 1.0f;
}

void SaveWindSwayIntensity(float V)
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    Config.bCanSaveAllSections = true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.SetFloat(TEXT("Graphics"), TEXT("WindSwayIntensity"), FMath::Clamp(V, 0.f, 2.f));
    Config.Write(Path);
}

void ApplyWindSwayIntensity(float V)
{
    GWindSwayIntensity = FMath::Clamp(V, 0.f, 2.f);
}

float GetWindSwayIntensity()
{
    return GWindSwayIntensity;
}

int32 LoadSurfDetail()
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
#if PLATFORM_ANDROID || PLATFORM_IOS
    // Mobile: default to the minimal breaking-surf tier. The GPU-WPO surf strip
    // + foam mesh is the dominant Shiomori-Bay cost on tiled mobile GPUs, so we
    // ship LOW unless the player explicitly raises it. Desktop keeps HIGH.
    int32 V = 0;
#else
    int32 V = 2;
#endif
    Config.GetInt(TEXT("Graphics"), TEXT("SurfDetail"), V);
    return FMath::Clamp(V, 0, 2);
}

void SaveSurfDetail(int32 V)
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    Config.bCanSaveAllSections = true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.SetInt64(TEXT("Graphics"), TEXT("SurfDetail"), FMath::Clamp(V, 0, 2));
    Config.Write(Path);
}

void ApplySurfDetail(int32 V)
{
    GSurfDetail = FMath::Clamp(V, 0, 2);
}

int32 GetSurfDetail()
{
    return GSurfDetail;
}

float LoadSurfSpray()
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
#if PLATFORM_ANDROID || PLATFORM_IOS
    // Mobile: no Niagara surf spray by default (each anchor is a pooled emitter).
    float V = 0.0f;
#else
    float V = 1.0f;
#endif
    Config.GetFloat(TEXT("Graphics"), TEXT("SurfSpray"), V);
    return FMath::IsFinite(V) ? FMath::Clamp(V, 0.f, 1.f) : 1.0f;
}

void SaveSurfSpray(float V)
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    Config.bCanSaveAllSections = true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.SetFloat(TEXT("Graphics"), TEXT("SurfSpray"), FMath::Clamp(V, 0.f, 1.f));
    Config.Write(Path);
}

void ApplySurfSpray(float V)
{
    GSurfSpray = FMath::Clamp(V, 0.f, 1.f);
}

float GetSurfSpray()
{
    return GSurfSpray;
}

int32 LoadCloudQuality()
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    // Default HIGH: full-resolution reconstruction (no pixelation) without the
    // cinematic full-res tracing cost of EPIC.
    int32 Q = 2;
    Config.GetInt(TEXT("Graphics"), TEXT("CloudQuality"), Q);
    return FMath::Clamp(Q, 0, 3);
}

void SaveCloudQuality(int32 Q)
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    Config.bCanSaveAllSections = true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.SetInt64(TEXT("Graphics"), TEXT("CloudQuality"), FMath::Clamp(Q, 0, 3));
    Config.Write(Path);
}

void ApplyCloudQuality(int32 Q)
{
    Q = FMath::Clamp(Q, 0, 3);
    GCloudQuality = Q;

    // r.VolumetricRenderTarget.Mode is THE pixelation lever. The engine default
    // [0] traces at quarter resolution and reconstructs at half resolution,
    // which reads as coarse, blocky clouds. [2] reconstructs at FULL resolution
    // (sharp, but cannot intersect opaque meshes); [3] is cinematic — full
    // resolution tracing, sharpest of all. [1] sits between 0 and 2.
    static const int32 Modes[4] = { 0, 1, 2, 3 };
    SetCVar(TEXT("r.VolumetricRenderTarget.Mode"), Modes[Q]);
    // Bilateral upsampling keeps cloud edges soft at every resolution.
    SetCVar(TEXT("r.VolumetricRenderTarget.UpsamplingMode"), 4);

    // Per-ray sample budget cap (the component multiplies its base 96 samples
    // by ViewSampleCountScale; this max only caps the result). Raise it for the
    // higher tiers so the extra samples actually land instead of being clamped.
    static const float Caps[4] = { 128.f, 256.f, 384.f, 768.f };
    SetCVarF(TEXT("r.VolumetricCloud.ViewRaySampleMaxCount"), Caps[Q]);
}

int32 GetCloudQuality()
{
    return GCloudQuality;
}

static TAutoConsoleVariable<int32> CVarB2FWaveSim(
    TEXT("r.B2F.WaveSim"),
    1,
    TEXT("1 = run the wave simulation (Niagara Fluids shallow-water sim + WPO breaking-surf strip/foam/spray); 0 = disable both."),
    ECVF_Default);

bool LoadWaveSim()
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    bool V = true;
    Config.GetBool(TEXT("Graphics"), TEXT("WaveSim"), V);
    return V;
}

void SaveWaveSim(bool bOn)
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    Config.bCanSaveAllSections = true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.SetBool(TEXT("Graphics"), TEXT("WaveSim"), bOn);
    Config.Write(Path);
}

void ApplyWaveSim(bool bOn)
{
    GWaveSim = bOn;
}

bool GetWaveSim()
{
    return GWaveSim && CVarB2FWaveSim.GetValueOnAnyThread() != 0;
}

bool LoadShowFps()
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    bool bOn = true;
    Config.GetBool(TEXT("Graphics"), TEXT("ShowFps"), bOn);
    return bOn;
}

void SaveShowFps(bool bOn)
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    Config.bCanSaveAllSections = true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.SetBool(TEXT("Graphics"), TEXT("ShowFps"), bOn);
    Config.Write(Path);
}

bool LoadMouseVisualizerAuto()
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    bool bOn = true;
    Config.GetBool(TEXT("Graphics"), TEXT("MouseVisualizerAuto"), bOn);
    return bOn;
}

void SaveMouseVisualizerAuto(bool bOn)
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    Config.bCanSaveAllSections = true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.SetBool(TEXT("Graphics"), TEXT("MouseVisualizerAuto"), bOn);
    Config.Write(Path);
}

void ApplyMouseVisualizerAuto(bool bOn)
{
    GMouseVisualizerAuto = bOn;
}

bool GetMouseVisualizerAuto()
{
    return GMouseVisualizerAuto;
}

bool LoadRcVisualizerAlwaysOn()
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    bool bOn = true;
    Config.GetBool(TEXT("Graphics"), TEXT("RcVisualizerAlwaysOn"), bOn);
    return bOn;
}

void SaveRcVisualizerAlwaysOn(bool bOn)
{
    const FString Path = PreferencesPath();
    FConfigFile Config;
    Config.Read(Path);
    Config.bCanSaveAllSections = true;
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Path), true);
    Config.SetBool(TEXT("Graphics"), TEXT("RcVisualizerAlwaysOn"), bOn);
    Config.Write(Path);
}

void ApplyRcVisualizerAlwaysOn(bool bOn)
{
    GRcVisualizerAlwaysOn = bOn;
}

bool GetRcVisualizerAlwaysOn()
{
    return GRcVisualizerAlwaysOn;
}

void ApplySavedOrDefault()
{
    Apply(ForQuality(static_cast<EQuality>(LoadQuality())));
    // Seed the weather-visual multipliers from the persisted settings so the
    // very first rain shower already carries the player's chosen intensity.
    GWetnessIntensity = LoadWetnessIntensity();
    GWindSwayIntensity = LoadWindSwayIntensity();
    // Seed the surf performance levers so the first break already honours them.
    GSurfDetail = LoadSurfDetail();
    GSurfSpray = LoadSurfSpray();
    GWaveSim = LoadWaveSim();
    // Volumetric cloud quality drives a set of render-thread CVars, so it must
    // be applied (not just cached) at startup — otherwise the first frame falls
    // back to the quarter-res engine default and clouds look pixelated.
    ApplyCloudQuality(LoadCloudQuality());
    // Seed the input-visualizer behaviour so the F9 overlay honours the menu.
    GMouseVisualizerAuto = LoadMouseVisualizerAuto();
    GRcVisualizerAlwaysOn = LoadRcVisualizerAlwaysOn();
}

const TCHAR* QualityName(EQuality Q)
{
    switch (Q)
    {
    case EQuality::Low:    return TEXT("LOW");
    case EQuality::Medium: return TEXT("MEDIUM");
    case EQuality::High:   return TEXT("HIGH");
    case EQuality::Epic:   return TEXT("EPIC");
    default:               return TEXT("LOW");
    }
}

}  // namespace Born2FlapGraphics