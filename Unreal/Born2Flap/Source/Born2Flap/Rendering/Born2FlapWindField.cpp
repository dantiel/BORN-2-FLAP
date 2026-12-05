// Born2FlapWindField.cpp — compute-shader curl-noise turbulence field.
#include "Rendering/Born2FlapWindField.h"

#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "PipelineStateCache.h"
#include "RHICommandList.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "RenderingThread.h"
#include "RHI.h"

IMPLEMENT_GLOBAL_SHADER(FBorn2FlapWindFieldCS, "/Born2Flap/Private/Born2FlapWindField.usf", "WindFieldCS", SF_Compute);

namespace Born2FlapWindField
{

static void DispatchCS(FRDGBuilder& GraphBuilder, FRDGTextureRef OutputTexture, const FParams& Params)
{
    const FVector3f Cell = FVector3f(
        (float)(Params.Extent.X / FMath::Max(1, Params.Size.X)),
        (float)(Params.Extent.Y / FMath::Max(1, Params.Size.Y)),
        (float)(Params.Extent.Z / FMath::Max(1, Params.Size.Z)));
    const FVector Dir3 = Params.BaseDir.GetSafeNormal();

    TShaderMapRef<FBorn2FlapWindFieldCS> ComputeShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    FBorn2FlapWindFieldCS::FParameters* PassParameters = GraphBuilder.AllocParameters<FBorn2FlapWindFieldCS::FParameters>();
    PassParameters->WindFieldOrigin = FVector3f(Params.Origin);
    PassParameters->WindFieldCellSize = Cell;
    PassParameters->WindFieldTime = Params.Time;
    PassParameters->WindFieldSpeed = Params.Speed;
    PassParameters->WindFieldGust = Params.Gust;
    PassParameters->WindFieldBaseDir = FVector3f(Dir3);
    PassParameters->WindWaveEnabled = Params.bWaveCoupling ? 1.0f : 0.0f;
    PassParameters->WindOceanLevel = Params.OceanLevel;
    PassParameters->WindSwellAmplitude = Params.SwellAmplitude;
    PassParameters->WindSwellLength = Params.SwellLength;
    PassParameters->WindSwellSpeed = Params.SwellSpeed;
    PassParameters->WindPrimaryDirDeg = Params.PrimaryWaveDirection;
    PassParameters->WindSeaState = Params.SeaState;
    PassParameters->WindWaveDecay = Params.WaveDecay;
    PassParameters->WindShearLayer = Params.ShearLayer;
    PassParameters->WindShearStrength = Params.ShearStrength;
    PassParameters->WindFieldOutput = GraphBuilder.CreateUAV(OutputTexture);

    const FIntVector GroupCount(
        FMath::DivideAndRoundUp(Params.Size.X, 4),
        FMath::DivideAndRoundUp(Params.Size.Y, 4),
        FMath::DivideAndRoundUp(Params.Size.Z, 4));

    GraphBuilder.AddPass(
        RDG_EVENT_NAME("Born2FlapWindField"),
        PassParameters,
        ERDGPassFlags::Compute,
        [PassParameters, ComputeShader, GroupCount](FRHIComputeCommandList& RHICmdList)
        {
            FRHIComputeShader* ShaderRHI = ComputeShader.GetComputeShader();
            SetComputePipelineState(RHICmdList, ShaderRHI);
            SetShaderParameters(RHICmdList, ComputeShader, ShaderRHI, *PassParameters);
            RHICmdList.DispatchComputeShader(GroupCount.X, GroupCount.Y, GroupCount.Z);
            UnsetShaderUAVs(RHICmdList, ComputeShader, ShaderRHI);
        });
}

UTextureRenderTargetVolume* EnsureTarget(UTextureRenderTargetVolume* Existing, const FIntVector& Size)
{
    if (Existing && Existing->bSupportsUAV && Existing->SizeX == Size.X && Existing->SizeY == Size.Y && Existing->SizeZ == Size.Z)
        return Existing;

    if (Existing)
    {
        Existing->MarkAsGarbage();
        Existing = nullptr;
    }

    UTextureRenderTargetVolume* Target = NewObject<UTextureRenderTargetVolume>(GetTransientPackage(), NAME_None, RF_Transient);
    Target->bSupportsUAV = true;
    Target->Init(Size.X, Size.Y, Size.Z, PF_FloatRGBA);
    Target->ClearColor = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
    Target->UpdateResourceImmediate(false);
    return Target;
}

void Update(UTextureRenderTargetVolume* Target, const FParams& Params)
{
    // Called from the game thread (weather actor tick). The render command
    // below asserts the thread; we only guard the null case here.
    if (!Target)
        return;

    UTextureRenderTargetVolume* RT = Target;
    const FParams P = Params;

    ENQUEUE_RENDER_COMMAND(Born2FlapWindFieldUpdate)(
        [RT, P](FRHICommandListImmediate& RHICmdList)
        {
            FRDGBuilder GraphBuilder(RHICmdList);
            const TRefCountPtr<IPooledRenderTarget> Pooled = CreateRenderTarget(RT->GetRenderTargetResource()->TextureRHI, TEXT("Born2FlapWindField"));
            FRDGTextureRef OutputTexture = GraphBuilder.RegisterExternalTexture(Pooled);
            DispatchCS(GraphBuilder, OutputTexture, P);
            GraphBuilder.Execute();
        });
}

}  // namespace Born2FlapWindField