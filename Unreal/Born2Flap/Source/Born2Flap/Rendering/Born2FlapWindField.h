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
        SHADER_PARAMETER_RDG_TEXTURE_UAV(RWTexture3D<float4>, WindFieldOutput)
    END_SHADER_PARAMETER_STRUCT()

    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::SM5);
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
    };

    // Game-thread entry: recreate the volume target if its resolution changed
    // and enqueue the compute dispatch. Safe to call every tick.
    UTextureRenderTargetVolume* EnsureTarget(UTextureRenderTargetVolume* Existing, const FIntVector& Size);

    // Enqueues the curl-noise compute pass writing into Target this frame.
    void Update(UTextureRenderTargetVolume* Target, const FParams& Params);
}
