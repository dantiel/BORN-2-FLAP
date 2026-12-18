// Born2FlapWingSkin.cpp — GPU compute-skinning of the procedural wing mesh.
#include "Rendering/Born2FlapWingSkin.h"
#include "Flight/Born2FlapWingMesh.h"

#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "PipelineStateCache.h"
#include "RHICommandList.h"
#include "RenderingThread.h"
#include "PrimitiveSceneProxy.h"
#include "PrimitiveUniformShaderParametersBuilder.h"
#include "Materials/Material.h"
#include "Materials/MaterialRenderProxy.h"
#include "RHI.h"

IMPLEMENT_GLOBAL_SHADER(FBorn2FlapWingDeformCS, "/Born2Flap/Private/Born2FlapWingSkin.usf", "DeformCS", SF_Compute);
IMPLEMENT_GLOBAL_SHADER(FBorn2FlapWingNormalCS, "/Born2Flap/Private/Born2FlapWingSkin.usf", "NormalCS", SF_Compute);

// ---------------------------------------------------------------------------
// FBorn2FlapSkinBuffer — tight float3 position buffer, also a compute UAV/SRV.
// ---------------------------------------------------------------------------
void FBorn2FlapSkinBuffer::Initialize(uint32 InNumVertices)
{
    NumVertices = InNumVertices;
}

void FBorn2FlapSkinBuffer::InitRHI(FRHICommandListBase& RHICmdList)
{
    const uint32 NumBytes = NumVertices * 12; // 3x float32, tight
    FRHIBufferCreateDesc CreateDesc = FRHIBufferCreateDesc::CreateVertex(TEXT("Born2FlapPosition"), NumBytes)
        .AddUsage(EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource)
        .SetInitialState(ERHIAccess::VertexOrIndexBuffer);
    VertexBufferRHI = RHICmdList.CreateBuffer(CreateDesc);
    UAV = RHICmdList.CreateUnorderedAccessView(
        VertexBufferRHI,
        FRHIViewDesc::CreateBufferUAV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32_FLOAT));
    SRV = RHICmdList.CreateShaderResourceView(
        VertexBufferRHI,
        FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32_FLOAT));
}

void FBorn2FlapSkinBuffer::ReleaseRHI()
{
    UAV.SafeRelease();
    SRV.SafeRelease();
    FVertexBuffer::ReleaseRHI();
}

// ---------------------------------------------------------------------------
// FBorn2FlapTangentBuffer — interleaved TangentX (static) + normal (GPU-written).
// ---------------------------------------------------------------------------
void FBorn2FlapTangentBuffer::Initialize(uint32 InNumVertices, const TArray<FPackedNormal>& InTangentX)
{
    NumVertices = InNumVertices;
    TangentX = InTangentX;
}

void FBorn2FlapTangentBuffer::InitRHI(FRHICommandListBase& RHICmdList)
{
    const uint32 NumBytes = NumVertices * 8; // 2x FPackedNormal per vertex
    FRHIBufferCreateDesc CreateDesc = FRHIBufferCreateDesc::CreateVertex(TEXT("Born2FlapTangent"), NumBytes)
        .AddUsage(EBufferUsageFlags::UnorderedAccess | EBufferUsageFlags::ShaderResource)
        .SetInitialState(ERHIAccess::VertexOrIndexBuffer);
    VertexBufferRHI = RHICmdList.CreateBuffer(CreateDesc);

    // Upload TangentX into even slots; the normal (odd slots) is written by NormalCS.
    TArray<uint32> Packed;
    Packed.SetNumZeroed(NumVertices * 2);
    for (uint32 I = 0; I < NumVertices && I < (uint32)TangentX.Num(); ++I)
        Packed[2 * I] = TangentX[I].Vector.Packed;

    void* Dest = RHICmdList.LockBuffer(VertexBufferRHI, 0, NumBytes, RLM_WriteOnly);
    FMemory::Memcpy(Dest, Packed.GetData(), NumBytes);
    RHICmdList.UnlockBuffer(VertexBufferRHI);

    UAV = RHICmdList.CreateUnorderedAccessView(
        VertexBufferRHI,
        FRHIViewDesc::CreateBufferUAV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32_UINT));
    SRV = RHICmdList.CreateShaderResourceView(
        VertexBufferRHI,
        FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R8G8B8A8_SNORM));
}

void FBorn2FlapTangentBuffer::ReleaseRHI()
{
    UAV.SafeRelease();
    SRV.SafeRelease();
    FVertexBuffer::ReleaseRHI();
}

// ---------------------------------------------------------------------------
// FBorn2FlapStaticBuffer — immutable vertex stream (UV / colour) with SRV.
// ---------------------------------------------------------------------------
void FBorn2FlapStaticBuffer::Set(const void* Ptr, int32 NumBytes)
{
    Data.SetNumUninitialized(NumBytes);
    if (NumBytes > 0) FMemory::Memcpy(Data.GetData(), Ptr, NumBytes);
}

void FBorn2FlapStaticBuffer::InitRHI(FRHICommandListBase& RHICmdList)
{
    if (Data.Num() <= 0) return;
    VertexBufferRHI = RHICmdList.CreateBuffer(
        FRHIBufferCreateDesc::CreateVertex(TEXT("Born2FlapStaticBuffer"), Data.Num())
            .AddUsage(EBufferUsageFlags::Static | EBufferUsageFlags::ShaderResource)
            .SetInitialState(ERHIAccess::VertexOrIndexBuffer));
    void* Dest = RHICmdList.LockBuffer(VertexBufferRHI, 0, Data.Num(), RLM_WriteOnly);
    FMemory::Memcpy(Dest, Data.GetData(), Data.Num());
    RHICmdList.UnlockBuffer(VertexBufferRHI);

    SRV = RHICmdList.CreateShaderResourceView(
        VertexBufferRHI,
        FRHIViewDesc::CreateBufferSRV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(SRVFormat));
}

void FBorn2FlapStaticBuffer::ReleaseRHI()
{
    SRV.SafeRelease();
    FVertexBuffer::ReleaseRHI();
}

// ---------------------------------------------------------------------------
// FBorn2FlapWingSceneProxy
// ---------------------------------------------------------------------------
FBorn2FlapWingSceneProxy::FBorn2FlapWingSceneProxy(
    const UBorn2FlapWingMesh* Component,
    const TArray<FVector>& InRestVertices,
    const TArray<FVector4f>& InAttribs,
    const TArray<int32>& InTriangles,
    const TArray<FVector2D>& InUV,
    const TArray<FLinearColor>& InColours,
    const TArray<FVector>& InTangents,
    const FBorn2FlapWingSkinCoeffs& InCoeffs)
    : FPrimitiveSceneProxy(const_cast<UBorn2FlapWingMesh*>(Component))
    , Material(Component ? const_cast<UBorn2FlapWingMesh*>(Component)->GetMaterial(0) : nullptr)
    , VertexFactory(GetScene().GetFeatureLevel(), "FBorn2FlapWingSkin")
    , NumVertices(InRestVertices.Num())
    , NumTriangles(InTriangles.Num() / 3)
{
    if (!Material)
        Material = UMaterial::GetDefaultMaterial(MD_Surface);

    Coeffs = InCoeffs;

    // Output position buffer (tight float3, GPU-written).
    OutPosition = new FBorn2FlapSkinBuffer();
    OutPosition->Initialize(NumVertices);

    // Tangent X (static) packed for the interleaved tangent/normal buffer.
    TArray<FPackedNormal> PackedTangents;
    PackedTangents.SetNum(NumVertices);
    for (int32 I = 0; I < (int32)NumVertices; ++I)
        PackedTangents[I] = FVector3f(InTangents.IsValidIndex(I) ? InTangents[I] : FVector(1, 0, 0));

    TangentBuffer = new FBorn2FlapTangentBuffer();
    TangentBuffer->Initialize(NumVertices, PackedTangents);

    TArray<FVector2f> UVf;
    UVf.SetNum(NumVertices);
    for (int32 I = 0; I < (int32)NumVertices; ++I)
        UVf[I] = FVector2f(InUV.IsValidIndex(I) ? InUV[I] : FVector2D::ZeroVector);

    TArray<FColor> Colors;
    Colors.SetNum(NumVertices);
    for (int32 I = 0; I < (int32)NumVertices; ++I)
        Colors[I] = (InColours.IsValidIndex(I) ? InColours[I] : FLinearColor::White).ToFColor(true);

    UVBuffer = new FBorn2FlapStaticBuffer();
    UVBuffer->Set(UVf.GetData(), UVf.Num() * sizeof(FVector2f));
    UVBuffer->SetSRVFormat(PF_G32R32F);
    ColorBuffer = new FBorn2FlapStaticBuffer();
    ColorBuffer->Set(Colors.GetData(), Colors.Num() * sizeof(FColor));
    ColorBuffer->SetSRVFormat(PF_R8G8B8A8);

    // Index buffer (render + compute SRV).
    TArray<uint32> Indices;
    Indices.SetNum(InTriangles.Num());
    for (int32 I = 0; I < InTriangles.Num(); ++I)
        Indices[I] = uint32(InTriangles[I]);
    IndexBufferResource.Indices = Indices;

    // CSR adjacency for the normal pass: per-vertex list of incident triangles.
    TArray<uint32> TriCounts;
    TriCounts.SetNumZeroed(NumVertices);
    for (int32 I = 0; I < (int32)NumTriangles; ++I)
    {
        TriCounts[Indices[3 * I + 0]]++;
        TriCounts[Indices[3 * I + 1]]++;
        TriCounts[Indices[3 * I + 2]]++;
    }
    TArray<uint32> CsrStart;
    CsrStart.SetNum(NumVertices + 1);
    uint32 Running = 0;
    for (int32 I = 0; I < (int32)NumVertices; ++I) { CsrStart[I] = Running; Running += TriCounts[I]; }
    CsrStart[NumVertices] = Running;

    TArray<uint32> CsrList;
    CsrList.SetNumZeroed(Running);
    TArray<uint32> Cursor = TriCounts;
    for (int32 I = 0; I < (int32)NumVertices; ++I) Cursor[I] = CsrStart[I];
    for (int32 T = 0; T < (int32)NumTriangles; ++T)
    {
        for (int32 K = 0; K < 3; ++K)
        {
            uint32 V = Indices[3 * T + K];
            CsrList[Cursor[V]++] = uint32(T);
        }
    }

    // Deferred render-thread resource creation. The proxy constructor runs on the
    // game thread; FRWBuffer/RHI creation must happen on the render thread.
    TArray<FVector4f> RestCopy;
    RestCopy.SetNum(NumVertices);
    for (int32 I = 0; I < (int32)NumVertices; ++I)
        RestCopy[I] = FVector4f(FVector3f(InRestVertices[I]), 0.0f);
    TArray<FVector4f> AttribCopy = InAttribs;
    TArray<uint32> IndexCopy = Indices;
    TArray<uint32> CsrStartCopy = CsrStart;
    TArray<uint32> CsrListCopy = CsrList;

    BeginInitResource(OutPosition);
    BeginInitResource(TangentBuffer);
    BeginInitResource(UVBuffer);
    BeginInitResource(ColorBuffer);
    BeginInitResource(&IndexBufferResource);

    ENQUEUE_RENDER_COMMAND(Born2FlapWingSkinInit)(
        [this, RestCopy, AttribCopy, IndexCopy, CsrStartCopy, CsrListCopy](FRHICommandListImmediate& RHICmdList)
        {
            RestPosition.InitializeWithData(RHICmdList, TEXT("Born2FlapRest"), 16, NumVertices, PF_A32B32G32R32F, ERHIAccess::SRVMask, BUF_None,
                [&](FRHIBufferInitializer& Init) { Init.WriteData(RestCopy.GetData(), RestCopy.Num() * sizeof(FVector4f)); });
            DeformAttrib.InitializeWithData(RHICmdList, TEXT("Born2FlapAttrib"), 16, NumVertices, PF_A32B32G32R32F, ERHIAccess::SRVMask, BUF_None,
                [&](FRHIBufferInitializer& Init) { Init.WriteData(AttribCopy.GetData(), AttribCopy.Num() * sizeof(FVector4f)); });
            IndexBuffer.InitializeWithData(RHICmdList, TEXT("Born2FlapIndex"), 4, IndexCopy.Num(), PF_R32_UINT, ERHIAccess::SRVMask, BUF_None,
                [&](FRHIBufferInitializer& Init) { Init.WriteData(IndexCopy.GetData(), IndexCopy.Num() * sizeof(uint32)); });
            TriStart.InitializeWithData(RHICmdList, TEXT("Born2FlapTriStart"), 4, CsrStartCopy.Num(), PF_R32_UINT, ERHIAccess::SRVMask, BUF_None,
                [&](FRHIBufferInitializer& Init) { Init.WriteData(CsrStartCopy.GetData(), CsrStartCopy.Num() * sizeof(uint32)); });
            TriList.InitializeWithData(RHICmdList, TEXT("Born2FlapTriList"), 4, CsrListCopy.Num(), PF_R32_UINT, ERHIAccess::SRVMask, BUF_None,
                [&](FRHIBufferInitializer& Init) { Init.WriteData(CsrListCopy.GetData(), CsrListCopy.Num() * sizeof(uint32)); });

            // Build the FDataType on the render thread: the vertex-fetch SRVs are
            // created in InitRHI (via BeginInitResource, enqueued before this
            // command), so they are valid here but not yet on the game thread.
            FLocalVertexFactory::FDataType VFData;
            VFData.PositionComponent = FVertexStreamComponent(OutPosition, 0, 12, VET_Float3);
            VFData.TangentBasisComponents[0] = FVertexStreamComponent(TangentBuffer, 0, 8, VET_PackedNormal, EVertexStreamUsage::ManualFetch);
            VFData.TangentBasisComponents[1] = FVertexStreamComponent(TangentBuffer, 4, 8, VET_PackedNormal, EVertexStreamUsage::ManualFetch);
            VFData.TextureCoordinates.Add(FVertexStreamComponent(UVBuffer, 0, sizeof(FVector2f), VET_Float2, EVertexStreamUsage::ManualFetch));
            VFData.ColorComponent = FVertexStreamComponent(ColorBuffer, 0, sizeof(FColor), VET_Color, EVertexStreamUsage::ManualFetch);
            VFData.NumTexCoords = 1;
            VFData.PositionComponentSRV = OutPosition->GetSRV();
            VFData.TangentsSRV = TangentBuffer->GetSRV();
            VFData.TextureCoordinatesSRV = UVBuffer->GetSRV();
            VFData.ColorComponentsSRV = ColorBuffer->GetSRV();

            VertexFactory.SetData(RHICmdList, VFData);
            VertexFactory.InitResource(RHICmdList);
        });
}

FBorn2FlapWingSceneProxy::~FBorn2FlapWingSceneProxy()
{
    bValid = false;
    delete OutPosition;
    delete TangentBuffer;
    delete UVBuffer;
    delete ColorBuffer;
}

void FBorn2FlapWingSceneProxy::DestroyRenderThreadResources()
{
    // Runs on the render thread when the proxy is removed from the scene, before the
    // destructor. Release every RHI resource we created, otherwise the FRenderResource
    // destructor Fatals on an initialized resource.
    VertexFactory.ReleaseResource();
    IndexBufferResource.ReleaseResource();

    if (OutPosition)   OutPosition->ReleaseResource();
    if (TangentBuffer) TangentBuffer->ReleaseResource();
    if (UVBuffer)      UVBuffer->ReleaseResource();
    if (ColorBuffer)   ColorBuffer->ReleaseResource();

    RestPosition.Release();
    DeformAttrib.Release();
    IndexBuffer.Release();
    TriStart.Release();
    TriList.Release();
}

SIZE_T FBorn2FlapWingSceneProxy::GetTypeHash() const
{
    static size_t UniquePointer;
    return reinterpret_cast<size_t>(&UniquePointer);
}

uint32 FBorn2FlapWingSceneProxy::GetMemoryFootprint() const
{
    return (uint32)(sizeof(*this) + GetAllocatedSize());
}

FPrimitiveViewRelevance FBorn2FlapWingSceneProxy::GetViewRelevance(const FSceneView* View) const
{
    FPrimitiveViewRelevance Result;
    Result.bDrawRelevance = IsShown(View);
    Result.bShadowRelevance = IsShadowCast(View);
    Result.bDynamicRelevance = true;
    Result.bRenderInMainPass = ShouldRenderInMainPass();
    Result.bUsesLightingChannels = GetLightingChannelMask() != GetDefaultLightingChannelMask();
    Result.bRenderCustomDepth = ShouldRenderCustomDepth();
    Result.bTranslucentSelfShadow = bCastVolumetricTranslucentShadow;
    Material->GetRelevance_Concurrent(GetScene().GetShaderPlatform()).SetPrimitiveViewRelevance(Result);
    Result.bVelocityRelevance = DrawsVelocity() && Result.bOpaque && Result.bRenderInMainPass;
    return Result;
}

void FBorn2FlapWingSceneProxy::SetCoefficients(const FBorn2FlapWingSkinCoeffs& InCoeffs)
{
    // Called on the render thread (from ENQUEUE_RENDER_COMMAND) before the frame's
    // GetDynamicMeshElements, so a single member is sufficient — no lock needed.
    Coeffs = InCoeffs;
    bCoeffsDirty = true;
}

void FBorn2FlapWingSceneProxy::DispatchSkin(FRHICommandList& RHICmdList) const
{
    if (!OutPosition->GetUAV() || !TangentBuffer->GetUAV() || !RestPosition.SRV.IsValid() || !bCoeffsDirty)
        return;
    bCoeffsDirty = false;

    TShaderMapRef<FBorn2FlapWingDeformCS> DeformShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));
    TShaderMapRef<FBorn2FlapWingNormalCS> NormalShader(GetGlobalShaderMap(GMaxRHIFeatureLevel));

    const uint32 NumGroups = FMath::DivideAndRoundUp(NumVertices, 64u);

    // Transition outputs from vertex-buffer (read by the vertex factory last frame)
    // to compute UAV.
    FRHITransitionInfo TransOutPos(OutPosition->GetUAV(), ERHIAccess::VertexOrIndexBuffer, ERHIAccess::UAVCompute);
    FRHITransitionInfo TransOutNrm(TangentBuffer->GetUAV(), ERHIAccess::VertexOrIndexBuffer, ERHIAccess::UAVCompute);
    RHICmdList.Transition(MakeArrayView(&TransOutPos, 1));
    RHICmdList.Transition(MakeArrayView(&TransOutNrm, 1));

    FBorn2FlapWingSkinParameters Params;
    Params.RestPosition = RestPosition.SRV;
    Params.DeformAttrib = DeformAttrib.SRV;
    Params.IndexBuffer = IndexBuffer.SRV;
    Params.TriStart = TriStart.SRV;
    Params.TriList = TriList.SRV;
    FMemory::Memcpy(Params.Stations.GetData(), Coeffs.Stations, sizeof(Params.Stations));
    FMemory::Memcpy(Params.StationAux.GetData(), Coeffs.StationAux, sizeof(Params.StationAux));
    Params.NumVertices = NumVertices;
    Params.NumTriangles = NumTriangles;
    Params.NumStations = Coeffs.NumStations;
    Params.Design = Coeffs.Design;
    Params.Side = Coeffs.Side;
    Params.MountIncidenceRad = Coeffs.MountIncidenceRad;
    Params.AeroBendGain = Coeffs.AeroBendGain;
    Params.AeroBendDownGain = Coeffs.AeroBendDownGain;
    Params.AeroTwistGain = Coeffs.AeroTwistGain;
    Params.ElasticAxisC0 = Coeffs.ElasticAxisC0;
    Params.ElasticAxisA = Coeffs.ElasticAxisA;
    Params.ElasticAxisB = Coeffs.ElasticAxisB;
    Params.RootSpanFraction = Coeffs.RootSpanFraction;
    Params.WingSpanOrigin = Coeffs.WingSpanOrigin;
    Params.WingSpanLength = Coeffs.WingSpanLength;
    Params.bArticulated = Coeffs.bArticulated;
    Params.CamberApexBase = Coeffs.CamberApexBase;
    Params.CamberApexShiftPerLoad = Coeffs.CamberApexShiftPerLoad;
    Params.MeshScale = Coeffs.MeshScale;
    Params.OutPosition = OutPosition->GetUAV();
    Params.TangentNormal = TangentBuffer->GetUAV();

    // Pass 1: deform positions (tight float3).
    {
        FRHIComputeShader* ShaderRHI = DeformShader.GetComputeShader();
        SetComputePipelineState(RHICmdList, ShaderRHI);
        SetShaderParameters(RHICmdList, DeformShader, ShaderRHI, Params);
        RHICmdList.DispatchComputeShader(NumGroups, 1, 1);
        UnsetShaderUAVs(RHICmdList, DeformShader, ShaderRHI);
    }

    // UAV->UAV barrier between the two passes (Deform wrote, Normal reads).
    FRHITransitionInfo BarrierPos(OutPosition->GetUAV(), ERHIAccess::UAVCompute, ERHIAccess::UAVCompute);
    FRHITransitionInfo BarrierNrm(TangentBuffer->GetUAV(), ERHIAccess::UAVCompute, ERHIAccess::UAVCompute);
    RHICmdList.Transition(MakeArrayView(&BarrierPos, 1));
    RHICmdList.Transition(MakeArrayView(&BarrierNrm, 1));

    // Pass 2: accumulate + normalize per-vertex normals.
    {
        FRHIComputeShader* ShaderRHI = NormalShader.GetComputeShader();
        SetComputePipelineState(RHICmdList, ShaderRHI);
        SetShaderParameters(RHICmdList, NormalShader, ShaderRHI, Params);
        RHICmdList.DispatchComputeShader(NumGroups, 1, 1);
        UnsetShaderUAVs(RHICmdList, NormalShader, ShaderRHI);
    }

    // Transition outputs back to vertex-buffer state for the vertex factory.
    FRHITransitionInfo BackPos(OutPosition->GetUAV(), ERHIAccess::UAVCompute, ERHIAccess::VertexOrIndexBuffer);
    FRHITransitionInfo BackNrm(TangentBuffer->GetUAV(), ERHIAccess::UAVCompute, ERHIAccess::VertexOrIndexBuffer);
    RHICmdList.Transition(MakeArrayView(&BackPos, 1));
    RHICmdList.Transition(MakeArrayView(&BackNrm, 1));
}

void FBorn2FlapWingSceneProxy::GetDynamicMeshElements(const TArray<const FSceneView*>& Views, const FSceneViewFamily& ViewFamily, uint32 VisibilityMap, FMeshElementCollector& Collector) const
{
    const bool bWireframe = AllowDebugViewmodes() && ViewFamily.EngineShowFlags.Wireframe;
    FColoredMaterialRenderProxy* WireframeMaterialInstance = nullptr;
    if (bWireframe)
    {
        WireframeMaterialInstance = new FColoredMaterialRenderProxy(
            GEngine->WireframeMaterial ? GEngine->WireframeMaterial->GetRenderProxy() : nullptr,
            FLinearColor(0.0f, 0.5f, 1.0f));
        Collector.RegisterOneFrameMaterialProxy(WireframeMaterialInstance);
    }

    FRHICommandList& RHICmdList = Collector.GetRHICommandList();
    const_cast<FBorn2FlapWingSceneProxy*>(this)->DispatchSkin(RHICmdList);

    FMaterialRenderProxy* MaterialProxy = bWireframe ? WireframeMaterialInstance : Material->GetRenderProxy();

    for (int32 ViewIndex = 0; ViewIndex < Views.Num(); ++ViewIndex)
    {
        if (!(VisibilityMap & (1 << ViewIndex))) continue;
        const FSceneView* View = Views[ViewIndex];

        FMeshBatch& Mesh = Collector.AllocateMesh();
        FMeshBatchElement& BatchElement = Mesh.Elements[0];
        BatchElement.IndexBuffer = &IndexBufferResource;
        Mesh.bWireframe = bWireframe;
        Mesh.VertexFactory = &VertexFactory;
        Mesh.MaterialRenderProxy = MaterialProxy;
        Mesh.ReverseCulling = IsLocalToWorldDeterminantNegative();
        Mesh.Type = PT_TriangleList;
        Mesh.DepthPriorityGroup = SDPG_World;
        Mesh.bCanApplyViewModeOverrides = true;

        FDynamicPrimitiveUniformBuffer& DynamicPrimitiveUniformBuffer = Collector.AllocateOneFrameResource<FDynamicPrimitiveUniformBuffer>();
        FPrimitiveUniformShaderParametersBuilder Builder;
        BuildUniformShaderParameters(Builder);
        DynamicPrimitiveUniformBuffer.Set(Collector.GetRHICommandList(), Builder);

        BatchElement.PrimitiveUniformBufferResource = &DynamicPrimitiveUniformBuffer.UniformBuffer;
        BatchElement.FirstIndex = 0;
        BatchElement.NumPrimitives = IndexBufferResource.Indices.Num() / 3;
        BatchElement.MinVertexIndex = 0;
        BatchElement.MaxVertexIndex = NumVertices - 1;
        Collector.AddMesh(ViewIndex, Mesh);
    }
}