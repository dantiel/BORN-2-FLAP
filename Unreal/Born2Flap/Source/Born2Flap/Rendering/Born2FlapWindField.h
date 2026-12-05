// Born2FlapWindField.h — the GPU half of the wind.
//
// The atmospheric field is split across two layers with opposite contracts:
//   • Born2FlapWind (CPU, deterministic) is the authority for FLIGHT — it owns
//     the obstacle-aware terms (edge vortices, downbursts, ground reflection)
//     and feeds the bit-exact MathCore replay contract through WindAt.
//   • Born2FlapWindField (GPU) bakes divergence-free curl-noise turbulence into
//     a 3D volume each frame for the CONSUMER layer — foliage, leaves, insects,
//     particles and any material — sampled per-instance/per-pixel with no CPU
//     round-trip.
#pragma once

#include "CoreMinimal.h"
#include "GlobalShader.h"
#include "ShaderParameterStruct.h"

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
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, WindFieldOutput)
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
    };

    // Game-thread entry: recreate the volume target if its resolution changed
    // and enqueue the compute dispatch. Safe to call every tick.
    UTextureRenderTargetVolume* EnsureTarget(UTextureRenderTargetVolume* Existing, const FIntVector& Size);

    // Enqueues the curl-noise compute pass writing into Target this frame.
    void Update(UTextureRenderTargetVolume* Target, const FParams& Params);
}