// Born2FlapWindField.h — the single wind authority (GPU).
//
// The atmospheric field is no longer split. Born2FlapWindField bakes the FULL
// field — prevailing base wind + wander, curl-noise gusts, thermal columns,
// ocean-wave drafts and volcanic-obstacle drafts — into a 3D volume each frame.
//   • Materials, foliage, leaves, insects and particles sample the volume
//     per-instance/per-pixel with no CPU round-trip.
//   • Flight physics reads the volume back (one-frame lag, non-deterministic)
//     via SampleWorld() / PhaseNoise() — the GPU field is now the ONLY wind.
#pragma once

#include "CoreMinimal.h"
#include "GlobalShader.h"
#include "ShaderParameterStruct.h"
#include "RHI.h"

class FBorn2FlapWindFieldCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FBorn2FlapWindFieldCS);
    SHADER_USE_PARAMETER_STRUCT(FBorn2FlapWindFieldCS, FGlobalShader);

    BEGIN_SHADER_PARAMETER_STRUCT(FParameters, )
        SHADER_PARAMETER(FVector3f, WindFieldOrigin)
        SHADER_PARAMETER(FVector3f, WindFieldCellSize)
        SHADER_PARAMETER(float, WindFieldTime)
        SHADER_PARAMETER(float, WindFieldSpeed)
        SHADER_PARAMETER(float, WindFieldGust)
        SHADER_PARAMETER(FVector3f, WindFieldBaseDir)
        SHADER_PARAMETER(float, WindWaveEnabled)
        SHADER_PARAMETER(float, WindOceanLevel)
        SHADER_PARAMETER(float, WindSwellAmplitude)
        SHADER_PARAMETER(float, WindSwellLength)
        SHADER_PARAMETER(float, WindSwellSpeed)
        SHADER_PARAMETER(float, WindPrimaryDirDeg)
        SHADER_PARAMETER(float, WindSeaState)
        SHADER_PARAMETER(float, WindWaveDecay)
        SHADER_PARAMETER(float, WindShearLayer)
        SHADER_PARAMETER(float, WindShearStrength)
        SHADER_PARAMETER(float, WindObstacleEnabled)
        SHADER_PARAMETER(float, WindObstacleDecay)
        SHADER_PARAMETER(float, WindObstacleShearLayer)
        SHADER_PARAMETER(float, WindObstacleShearStrength)
        SHADER_PARAMETER(float, WindHeading)
        SHADER_PARAMETER(float, WindWander)
        SHADER_PARAMETER(float, WindThermalScale)
        SHADER_PARAMETER(float, WindGustLevel)
        SHADER_PARAMETER(FUintVector3, WindFieldSize)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, WindFieldOutput)
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture2D<float4>, WindFieldOutput2D)
        SHADER_PARAMETER(float, WindTerrainEnabled)
        SHADER_PARAMETER(FVector2f, WindTerrainOrigin)
        SHADER_PARAMETER(FVector2f, WindTerrainExtent)
        SHADER_PARAMETER(float, WindTerrainDecay)
        SHADER_PARAMETER(float, WindTerrainShearLayer)
        SHADER_PARAMETER(float, WindTerrainShearStrength)
        SHADER_PARAMETER(float, WindTerrainDeflect)
        SHADER_PARAMETER(float, WindSurfaceBake)
        SHADER_PARAMETER(float, WindSurfaceOffset)
        SHADER_PARAMETER_TEXTURE(Texture2D, WindTerrainHeight)
        SHADER_PARAMETER_SAMPLER(SamplerState, WindTerrainHeightSampler)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        // Compute shaders + RWTexture3D are supported on ES3.1 (Android Vulkan /
        // GLES3.1). This shader runs UNCONDITIONALLY on mobile — Born2FlapWeather::
        // UpdateSurfaces() dispatches it every tick with no platform gate — so a
        // SM5-only gate omits the SF_VULKAN_ES31_ANDROID permutation and the
        // TShaderMapRef<> constructor's check(Shader.IsValid()) hard-crashes the
        // process at level load. ES3_1 is the correct threshold (it also covers
        // SM5/SM6 desktops, since those are >= ES3_1).
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::ES3_1);
    }
};

class UTextureRenderTargetVolume;
class UTextureRenderTarget2D;

namespace Born2FlapWindField
{
    struct FParams
    {
        FVector Origin = FVector::ZeroVector;   // world metres
        FVector Extent = FVector(20000.0);      // world metres (full volume span)
        FIntVector Size = FIntVector(64);       // voxels per axis
        float Time = 0.0;                       // seconds
        float Speed = 2.5;                      // base wind m/s
        float Gust = 2.0;                       // turbulence m/s
        FVector BaseDir = FVector(1.0, 0.0, 0.0); // prevailing direction (unit)
        // Self-contained base wind — the field derives its own base wind from
        // these, no longer fed from the CPU sampler.
        float Heading = 0.0;                    // prevailing heading (radians)
        float Wander = 0.0;                     // directional wander amplitude
        float ThermalScale = 1.0;               // thermal updraft multiplier
        float GustLevel = 0.0;                  // 0..1 gust magnitude (reserved)

        // Ocean-wave coupling: the Gerstner spectrum (mirrors FOceanParameters)
        // that the GPU re-samples to turn wave slopes into up/down drafts and a
        // near-surface shear layer. Units are Unreal cm (matching the volume and
        // Born2FlapWater). Leave bWaveCoupling false when the level has no ocean.
        bool bWaveCoupling = false;
        float OceanLevel = -50.0f;              // still-water Z (cm)
        float SwellAmplitude = 44.0f;           // cm
        float SwellLength = 4000.0f;            // cm
        float SwellSpeed = 530.0f;              // cm/s
        float PrimaryWaveDirection = 270.0f;    // degrees
        float SeaState = 3.0f;                  // 0..6
        float WaveDecay = 800.0f;               // cm — draft decay above surface
        float ShearLayer = 400.0f;              // cm — surface shear thickness
        float ShearStrength = 0.6f;             // 0..1 — wind reduction at surface

        // Volcanic obstacle coupling (Shiomori islet + rock clusters): the wind
        // drafts + shears off land exactly like the ocean waves. Leave false on
        // levels without the volcanic landmasses (gated with the water director).
        bool bObstacleCoupling = false;
        float ObstacleDecay = 900.0f;           // cm — draft decay above rock
        float ObstacleShearLayer = 600.0f;      // cm — surface shear thickness
        float ObstacleShearStrength = 0.55f;    // 0..1 — wind reduction at rock

        // Terrain coupling (Yunsha dune sea): the wind drafts/shears/deflects
        // off the dune terrain exactly like the wave/rock coupling, using a
        // baked GroundHeight heightfield. Enabled only when TerrainHeightRHI is
        // bound (the generation-time surface bake); the runtime field keeps the
        // CPU terrain samplers. bSurfaceBake re-anchors the bake AT the sand.
        bool bTerrainCoupling = false;
        FVector2D TerrainOrigin = FVector2D::ZeroVector;   // cm (map XY)
        FVector2D TerrainExtent = FVector2D(600000.0);     // cm (map XY span)
        float TerrainDecay = 900.0f;        // cm — draft decay above sand
        float TerrainShearLayer = 600.0f;   // cm — surface shear thickness
        float TerrainShearStrength = 0.55f; // 0..1 — wind reduction at sand
        float TerrainDeflect = 0.5f;        // 0..1 — horizontal wrap-around
        bool bSurfaceBake = false;
        float SurfaceOffset = 60.0f;        // cm — bake height above the sand
        FTextureRHIRef TerrainHeightRHI;    // transient heightfield (or null)
    };

    // Game-thread entry: recreate the volume target if its resolution changed
    // and enqueue the compute dispatch. Safe to call every tick.
    UTextureRenderTargetVolume* EnsureTarget(UTextureRenderTargetVolume* Existing, const FIntVector& Size);

    // The flattened 2D texture the field is read back from: a plain 2D texture
    // (width = Size.X*Size.Y, height = Size.Z) so the volume can be read back
    // without the 3D-volume staging path.
    UTextureRenderTarget2D* EnsureReadbackTarget(UTextureRenderTarget2D* Existing, const FIntVector& Size);

    // Enqueues the curl-noise compute pass writing into Target (3D volume) and
    // ReadbackTarget (2D flatten) this frame, then reads the flatten back
    // synchronously ON THE RENDER THREAD (ReadSurfaceData) and publishes it to
    // the game thread. ReadSurfaceData avoids FRHIGPUTextureReadback's
    // MapStagingSurface, which has a known D3D12 readback-heap footprint race in
    // UE 5.8 that crashed at level load.
    void Update(UTextureRenderTargetVolume* Target, UTextureRenderTarget2D* ReadbackTarget, const FParams& Params);

    // Consume the render thread's published volume into the CPU cache that
    // SampleWorld() / PhaseNoise() trilinearly sample. Returns true when new
    // data was published this call.
    bool PollReadback();

    // The wind at a world position (centimetres) in metres/second, sampled from
    // the last published GPU volume. Returns FVector::ZeroVector before the
    // first readback lands or outside the cached volume.
    FVector SampleWorld(const FVector& WorldPos);

    // Turbulent phase-noise [rad/s] for the MathCore resonance layer, derived
    // from the sampled field magnitude (replaces Born2FlapWind::PhaseNoise).
    double PhaseNoise(const FVector& WorldPos);

    // Drop the cached volume (level teardown / no-field fallback).
    void Reset();

    // Generation-time bake: run the GPU wind field over a horizontal grid at
    // several time instants and return the time-averaged surface wind as a flat
    // row-major array (Resolution*Resolution entries; R/G = horizontal wind m/s,
    // B = horizontal magnitude m/s, A unused). The map generator writes this to
    // a texture the sand material samples, so the desert surface structure is
    // authored from the actual GPU wind the game flies through, averaged over
    // multiple simulation frames ("run the wind a couple of times").
    TArray<FLinearColor> BakeSurfaceWind(const FVector& Origin, const FVector& Extent, int32 Resolution,
        int32 TimeSamples, float TimeStep, float Speed, float Gust, float HeadingRad,
        const TArray<float>* HeightField = nullptr);
}