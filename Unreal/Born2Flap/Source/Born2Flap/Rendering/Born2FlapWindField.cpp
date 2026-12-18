// Born2FlapWindField.cpp — compute-shader curl-noise wind field — the single
// wind authority. The GPU field is baked into a 3D volume each frame and read
// back (one-frame lag) so flight physics / audio / foliage all sample it.
#include "Rendering/Born2FlapWindField.h"

#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "PipelineStateCache.h"
#include "RHICommandList.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "Engine/TextureRenderTarget2D.h"
#include "RenderingThread.h"
#include "RHI.h"
#include "HAL/CriticalSection.h"

IMPLEMENT_GLOBAL_SHADER(FBorn2FlapWindFieldCS, "/Born2Flap/Private/Born2FlapWindField.usf", "WindFieldCS", SF_Compute);

namespace Born2FlapWindField
{

namespace
{
    // The last published volume + its mapping, so the game thread can sample the
    // field without touching the GPU. Consumed by PollReadback().
    TArray<FLinearColor> GCachedVoxels;
    FVector  GCachedOrigin = FVector::ZeroVector;
    FVector  GCachedExtent = FVector(20000.0);
    FIntVector GCachedSize = FIntVector(64);
    bool GCachedValid = false;

    // Render-thread → game-thread handoff. The render thread publishes a freshly
    // read volume + its size under the lock and flips GPublishReady; PollReadback
    // copies it out and clears the flag. This replaces FRHIGPUTextureReadback's
    // game-thread Lock()/MapStagingSurface, whose D3D12 readback-heap footprint
    // has a known UE 5.8 race that crashed at level load.
    FCriticalSection GPublishCS;
    TArray<FLinearColor> GPublishVoxels;
    FIntVector GPublishSize = FIntVector::ZeroValue;
    bool GPublishReady = false;
}

static void DispatchCS(FRDGBuilder& GraphBuilder, FRDGTextureRef OutputTexture, FRDGTextureRef OutputTexture2D, const FParams& Params)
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
    PassParameters->WindObstacleEnabled = Params.bObstacleCoupling ? 1.0f : 0.0f;
    PassParameters->WindObstacleDecay = Params.ObstacleDecay;
    PassParameters->WindObstacleShearLayer = Params.ObstacleShearLayer;
    PassParameters->WindObstacleShearStrength = Params.ObstacleShearStrength;
    PassParameters->WindHeading = Params.Heading;
    PassParameters->WindWander = Params.Wander;
    PassParameters->WindThermalScale = Params.ThermalScale;
    PassParameters->WindGustLevel = Params.GustLevel;
    PassParameters->WindFieldSize = FUintVector3(Params.Size.X, Params.Size.Y, Params.Size.Z);
    PassParameters->WindFieldOutput = GraphBuilder.CreateUAV(OutputTexture);
    PassParameters->WindFieldOutput2D = GraphBuilder.CreateUAV(OutputTexture2D);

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
    if (GUsingNullRHI)
        return nullptr;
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

UTextureRenderTarget2D* EnsureReadbackTarget(UTextureRenderTarget2D* Existing, const FIntVector& Size)
{
    if (GUsingNullRHI)
        return nullptr;
    // Flattened layout: width = X*Y, height = Z.
    const int32 FlatW = Size.X * Size.Y;
    const int32 FlatH = Size.Z;
    if (Existing && Existing->bSupportsUAV && Existing->SizeX == FlatW && Existing->SizeY == FlatH)
        return Existing;

    if (Existing)
    {
        Existing->MarkAsGarbage();
        Existing = nullptr;
    }

    UTextureRenderTarget2D* Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage(), NAME_None, RF_Transient);
    Target->bSupportsUAV = true;
    Target->InitCustomFormat(FlatW, FlatH, PF_FloatRGBA, false);
    Target->ClearColor = FLinearColor(0.0f, 0.0f, 0.0f, 0.0f);
    Target->UpdateResourceImmediate(false);
    return Target;
}

void Update(UTextureRenderTargetVolume* Target, UTextureRenderTarget2D* ReadbackTarget, const FParams& Params)
{
    FTextureRenderTargetResource* Resource = Target ? Target->GameThread_GetRenderTargetResource() : nullptr;
    FTextureRenderTargetResource* ReadbackResource = ReadbackTarget ? ReadbackTarget->GameThread_GetRenderTargetResource() : nullptr;
    if (!Resource || !ReadbackResource)
        return;

    const FParams P = Params;

    // Publish the mapping every frame so SampleWorld() uses the freshest origin/
    // extent even while the readback lags a frame behind.
    GCachedOrigin = P.Origin;
    GCachedExtent = P.Extent;

    const int32 FlatW = P.Size.X * P.Size.Y;
    const int32 FlatH = P.Size.Z;

    ENQUEUE_RENDER_COMMAND(Born2FlapWindFieldUpdate)(
        [Resource, ReadbackResource, P, FlatW, FlatH](FRHICommandListImmediate& RHICmdList)
        {
            if (!Resource->TextureRHI.IsValid() || !ReadbackResource->TextureRHI.IsValid())
                return;

            FRDGBuilder GraphBuilder(RHICmdList);
            const TRefCountPtr<IPooledRenderTarget> Pooled = CreateRenderTarget(Resource->TextureRHI, TEXT("Born2FlapWindField"));
            FRDGTextureRef OutputTexture = GraphBuilder.RegisterExternalTexture(Pooled);
            const TRefCountPtr<IPooledRenderTarget> Pooled2D = CreateRenderTarget(ReadbackResource->TextureRHI, TEXT("Born2FlapWindFieldFlatten"));
            FRDGTextureRef OutputTexture2D = GraphBuilder.RegisterExternalTexture(Pooled2D);
            DispatchCS(GraphBuilder, OutputTexture, OutputTexture2D, P);
            GraphBuilder.Execute();

            // Read back the flattened 2D field (width = X*Y, height = Z)
            // synchronously on the render thread. This deliberately replaces
            // FRHIGPUTextureReadback: its game-thread Lock()/MapStagingSurface
            // hits a known D3D12 readback-heap footprint race in UE 5.8 (crash at
            // level load). The render target lives on the default heap, so
            // ReadSurfaceData takes the temp-staging path — the well-tested route.
            TArray<FLinearColor> Raw;
            RHICmdList.ReadSurfaceData(
                ReadbackResource->TextureRHI,
                FIntRect(0, 0, FlatW, FlatH),
                Raw,
                FReadSurfaceDataFlags(RCM_MinMax));

            // Publish to the game thread.
            FScopeLock Lock(&GPublishCS);
            GPublishVoxels = MoveTemp(Raw);
            GPublishSize = P.Size;
            GPublishReady = true;
        });
}

bool PollReadback()
{
    bool bPublished = false;
    {
        FScopeLock Lock(&GPublishCS);
        if (GPublishReady && GPublishVoxels.Num() > 0)
        {
            // ReadSurfaceData returns a tight row-major array matching the 2D
            // flatten: pixel (x = X + Size.X*Y, z) at index z*X*Y + (X + Size.X*Y)
            // — bit-identical to SampleWorld()'s (Z*Size.Y + Y)*Size.X + X indexing.
            // So the whole array can be moved straight into the cache.
            GCachedVoxels = MoveTemp(GPublishVoxels);
            GCachedSize = GPublishSize;
            GCachedValid = true;
            GPublishReady = false;
            bPublished = true;
        }
    }
    return bPublished;
}

FVector SampleWorld(const FVector& WorldPos)
{
    if (!GCachedValid || GCachedVoxels.Num() == 0 || GCachedSize.GetMin() <= 0)
        return FVector::ZeroVector;

    // World cm → voxel-centre space. The shader writes voxel DTid at
    // Origin + (DTid + 0.5) * CellSize, so subtracting 0.5 lands on the index.
    const FVector Local = (WorldPos - GCachedOrigin) / GCachedExtent * FVector(GCachedSize) - FVector(0.5f);
    const FVector C = FVector(
        FMath::Clamp(Local.X, 0.0f, float(GCachedSize.X - 1)),
        FMath::Clamp(Local.Y, 0.0f, float(GCachedSize.Y - 1)),
        FMath::Clamp(Local.Z, 0.0f, float(GCachedSize.Z - 1)));

    const int32 X0 = FMath::FloorToInt(C.X), Y0 = FMath::FloorToInt(C.Y), Z0 = FMath::FloorToInt(C.Z);
    const int32 X1 = FMath::Min(X0 + 1, GCachedSize.X - 1), Y1 = FMath::Min(Y0 + 1, GCachedSize.Y - 1), Z1 = FMath::Min(Z0 + 1, GCachedSize.Z - 1);
    const float FX = C.X - X0, FY = C.Y - Y0, FZ = C.Z - Z0;

    auto At = [&](int32 X, int32 Y, int32 Z) -> FVector
    {
        const FLinearColor& C = GCachedVoxels[(Z * GCachedSize.Y + Y) * GCachedSize.X + X];
        return FVector(C.R, C.G, C.B);
    };

    const FVector C00 = FMath::Lerp(At(X0, Y0, Z0), At(X1, Y0, Z0), FX);
    const FVector C10 = FMath::Lerp(At(X0, Y1, Z0), At(X1, Y1, Z0), FX);
    const FVector C01 = FMath::Lerp(At(X0, Y0, Z1), At(X1, Y0, Z1), FX);
    const FVector C11 = FMath::Lerp(At(X0, Y1, Z1), At(X1, Y1, Z1), FX);
    const FVector C0 = FMath::Lerp(C00, C10, FY);
    const FVector C1 = FMath::Lerp(C01, C11, FY);
    return FMath::Lerp(C0, C1, FZ);
}

double PhaseNoise(const FVector& WorldPos)
{
    const FVector Wind = SampleWorld(WorldPos);
    const double Horizontal = FVector2D(Wind.X, Wind.Y).Size();
    return FMath::Clamp(Horizontal * 0.6 + FMath::Abs(Wind.Z) * 0.4, 0.0, 4.0);
}

void Reset()
{
    GCachedValid = false;
    GCachedVoxels.Empty();
    FScopeLock Lock(&GPublishCS);
    GPublishVoxels.Empty();
    GPublishReady = false;
}

}  // namespace Born2FlapWindField