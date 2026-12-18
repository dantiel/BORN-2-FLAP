// Born2FlapWingSkin.h — GPU compute-skinning of the procedural wing mesh.
//
// The CPU ApplyShape loop is replaced by a compute pass that deforms the REST
// mesh from the solver's 16 spanwise stations, with a pressure-gradient-
// following (NACA mean-line) chordwise camber. The deformed position/normal
// buffers are written by the GPU each frame and read directly as vertex streams
// by a custom scene proxy (FLocalVertexFactory), so the wing is skinned on the
// GPU with no per-vertex CPU cost and no CPU->GPU mesh re-upload.
//
// Vertex layout matches the engine's standard dynamic-mesh layout (see
// FPooledDynamicMeshVertexBuffer in DynamicMeshBuilder.cpp), because on SM6 the
// FLocalVertexFactory compiles with MANUAL_VERTEX_FETCH=1 and reads vertices
// from SRVs:
//   Position  : tight float3 (12 B)   — GPU-written,  Buffer<float>    (PF_R32_FLOAT)
//   Tangent   : TangentX + normal      — interleaved 2x FPackedNormal (8 B)
//               TangentX static (CPU), normal GPU-written as FPackedNormal
//               Buffer<float4> (PF_R8G8B8A8_SNORM), UAV RWBuffer<uint> (PF_R32_UINT)
//   UV        : float2 (8 B)           — static,       Buffer<float2>   (PF_G32R32F)
//   Colour    : FColor (4 B)           — static,       Buffer<float4>   (PF_R8G8B8A8)
#pragma once

#include "CoreMinimal.h"
#include "HAL/ThreadSafeBool.h"
#include "GlobalShader.h"
#include "ShaderParameterStruct.h"
#include "LocalVertexFactory.h"
#include "DynamicMeshBuilder.h"
#include "RHIUtilities.h"
#include "PackedNormal.h"

// Solver coefficients + per-wing constants for one frame. Packed on the game
// thread in ApplyShape, copied to the proxy via a render command.
struct FBorn2FlapWingSkinCoeffs
{
    // Zero the two station arrays so a freshly-constructed Coeffs (e.g. the
    // proxy's initial state, bCoeffsDirty=true before the first live upload)
    // never dispatches with uninitialised FVector4f garbage.
    FBorn2FlapWingSkinCoeffs()
    {
        FMemory::Memzero(Stations, sizeof(Stations));
        FMemory::Memzero(StationAux, sizeof(StationAux));
    }
    FVector4f Stations[16];   // (bend_m, twist_geo_rad, twist_elastic_rad, camber)
    FVector4f StationAux[16]; // (span_fraction, load_norm, 0, 0)
    uint32 NumVertices = 0;
    uint32 NumTriangles = 0;
    uint32 NumStations = 16;
    uint32 Design = 0;
    float Side = 1.0f;
    float MountIncidenceRad = 0.0f;
    float AeroBendGain = 1.65f;
    float AeroBendDownGain = 1.65f;
    float AeroTwistGain = 1.3f;
    float ElasticAxisC0 = 0.30f;
    float ElasticAxisA = 0.20f;
    float ElasticAxisB = 0.70f;
    float RootSpanFraction = 0.031f;
    float WingSpanOrigin = 0.0f;
    float WingSpanLength = 100.0f;
    float bArticulated = 0.0f;
    float CamberApexBase = 0.40f;
    float CamberApexShiftPerLoad = 0.15f;
    float MeshScale = 1.0f;
};

BEGIN_SHADER_PARAMETER_STRUCT(FBorn2FlapWingSkinParameters, )
    SHADER_PARAMETER_SRV(Buffer<float4>, RestPosition)
    SHADER_PARAMETER_SRV(Buffer<float4>, DeformAttrib)
    SHADER_PARAMETER_SRV(Buffer<uint>, IndexBuffer)
    SHADER_PARAMETER_SRV(Buffer<uint>, TriStart)
    SHADER_PARAMETER_SRV(Buffer<uint>, TriList)
    SHADER_PARAMETER_ARRAY(FVector4f, Stations, [16])
    SHADER_PARAMETER_ARRAY(FVector4f, StationAux, [16])
    SHADER_PARAMETER(uint32, NumVertices)
    SHADER_PARAMETER(uint32, NumTriangles)
    SHADER_PARAMETER(uint32, NumStations)
    SHADER_PARAMETER(uint32, Design)
    SHADER_PARAMETER(float, Side)
    SHADER_PARAMETER(float, MountIncidenceRad)
    SHADER_PARAMETER(float, AeroBendGain)
    SHADER_PARAMETER(float, AeroBendDownGain)
    SHADER_PARAMETER(float, AeroTwistGain)
    SHADER_PARAMETER(float, ElasticAxisC0)
    SHADER_PARAMETER(float, ElasticAxisA)
    SHADER_PARAMETER(float, ElasticAxisB)
    SHADER_PARAMETER(float, RootSpanFraction)
    SHADER_PARAMETER(float, WingSpanOrigin)
    SHADER_PARAMETER(float, WingSpanLength)
    SHADER_PARAMETER(float, bArticulated)
    SHADER_PARAMETER(float, CamberApexBase)
    SHADER_PARAMETER(float, CamberApexShiftPerLoad)
    SHADER_PARAMETER(float, MeshScale)
    SHADER_PARAMETER_UAV(RWBuffer<float>, OutPosition)
    SHADER_PARAMETER_UAV(RWBuffer<uint>, TangentNormal)
END_SHADER_PARAMETER_STRUCT()

class FBorn2FlapWingDeformCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FBorn2FlapWingDeformCS);
    SHADER_USE_PARAMETER_STRUCT(FBorn2FlapWingDeformCS, FGlobalShader);
    using FParameters = FBorn2FlapWingSkinParameters;
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::ES3_1);
    }
};

class FBorn2FlapWingNormalCS : public FGlobalShader
{
    DECLARE_GLOBAL_SHADER(FBorn2FlapWingNormalCS);
    SHADER_USE_PARAMETER_STRUCT(FBorn2FlapWingNormalCS, FGlobalShader);
    using FParameters = FBorn2FlapWingSkinParameters;
    static bool ShouldCompilePermutation(const FGlobalShaderPermutationParameters& Parameters)
    {
        return IsFeatureLevelSupported(Parameters.Platform, ERHIFeatureLevel::ES3_1);
    }
};

// A tight float3 position buffer that is also a compute UAV/SRV target. The
// deformed positions are written by DeformCS each frame and read by the vertex
// factory (stream + manual-fetch SRV). Stride is 12 bytes (3x float32).
class FBorn2FlapSkinBuffer : public FVertexBuffer
{
public:
    void Initialize(uint32 InNumVertices);
    virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
    virtual void ReleaseRHI() override;

    uint32 GetNumVertices() const { return NumVertices; }
    uint32 GetStride() const { return 12; }
    FUnorderedAccessViewRHIRef GetUAV() const { return UAV; }
    FShaderResourceViewRHIRef GetSRV() const { return SRV; }

private:
    uint32 NumVertices = 0;
    FUnorderedAccessViewRHIRef UAV;   // PF_R32_FLOAT — RWBuffer<float>
    FShaderResourceViewRHIRef SRV;    // PF_R32_FLOAT — Buffer<float>
};

// Interleaved tangent + normal buffer: TangentX (static, CPU) in even slots and
// the GPU-computed normal in odd slots, 8 bytes per vertex (2x FPackedNormal).
// Matches the standard tangent layout the FLocalVertexFactory manual fetch reads
// (VertexFetch_PackedTangentsBuffer[2i] = TangentX, [2i+1] = TangentZ/normal).
class FBorn2FlapTangentBuffer : public FVertexBuffer
{
public:
    void Initialize(uint32 InNumVertices, const TArray<FPackedNormal>& InTangentX);
    virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
    virtual void ReleaseRHI() override;

    FUnorderedAccessViewRHIRef GetUAV() const { return UAV; }   // PF_R32_UINT — RWBuffer<uint>
    FShaderResourceViewRHIRef GetSRV() const { return SRV; }    // PF_R8G8B8A8_SNORM — Buffer<float4>

private:
    uint32 NumVertices = 0;
    TArray<FPackedNormal> TangentX;
    FUnorderedAccessViewRHIRef UAV;
    FShaderResourceViewRHIRef SRV;
};

// Static (read-only) vertex stream buffer (UV / colour), with an optional typed
// SRV for manual vertex fetch.
class FBorn2FlapStaticBuffer : public FVertexBuffer
{
public:
    void Set(const void* Ptr, int32 NumBytes);
    void SetSRVFormat(EPixelFormat InFormat) { SRVFormat = InFormat; }
    virtual void InitRHI(FRHICommandListBase& RHICmdList) override;
    virtual void ReleaseRHI() override;

    FShaderResourceViewRHIRef GetSRV() const { return SRV; }

private:
    TArray<uint8> Data;
    EPixelFormat SRVFormat = PF_R32_FLOAT;
    FShaderResourceViewRHIRef SRV;
};

class UBorn2FlapWingMesh;

class FBorn2FlapWingSceneProxy final : public FPrimitiveSceneProxy
{
public:
    FBorn2FlapWingSceneProxy(const UBorn2FlapWingMesh* Component,
                             const TArray<FVector>& InRestVertices,
                             const TArray<FVector4f>& InAttribs,
                             const TArray<int32>& InTriangles,
                             const TArray<FVector2D>& InUV,
                             const TArray<FLinearColor>& InColours,
                             const TArray<FVector>& InTangents,
                             const FBorn2FlapWingSkinCoeffs& InCoeffs);
    virtual ~FBorn2FlapWingSceneProxy();

    virtual SIZE_T GetTypeHash() const override;
    virtual void GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const override;
    virtual FPrimitiveViewRelevance GetViewRelevance(const FSceneView* View) const override;
    virtual uint32 GetMemoryFootprint() const override;
    virtual void DestroyRenderThreadResources() override;

    // Render-thread update of the per-frame coefficients (called from ApplyShape
    // via ENQUEUE_RENDER_COMMAND). Render-thread sequential with the next
    // GetDynamicMeshElements, so a single member + dirty flag suffices.
    void SetCoefficients(const FBorn2FlapWingSkinCoeffs& InCoeffs);
    bool IsValidForRender() const { return bValid; }

private:
    void DispatchSkin(FRHICommandList& RHICmdList) const;

    UMaterialInterface* Material = nullptr;
    FBorn2FlapSkinBuffer* OutPosition = nullptr;
    FBorn2FlapTangentBuffer* TangentBuffer = nullptr;
    FRWBuffer RestPosition;
    FRWBuffer DeformAttrib;
    FRWBuffer IndexBuffer;
    FRWBuffer TriStart;
    FRWBuffer TriList;
    FBorn2FlapStaticBuffer* UVBuffer = nullptr;
    FBorn2FlapStaticBuffer* ColorBuffer = nullptr;
    FLocalVertexFactory VertexFactory;
    FDynamicMeshIndexBuffer32 IndexBufferResource; // render index buffer (shared with the compute SRV indices)
    uint32 NumVertices = 0;
    uint32 NumTriangles = 0;

    mutable FBorn2FlapWingSkinCoeffs Coeffs;
    mutable bool bCoeffsDirty = true;
    FThreadSafeBool bValid = true;
};