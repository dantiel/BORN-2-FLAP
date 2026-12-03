#include "Born2FlapFluidWaterFix.h"

#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "Misc/PackageName.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "AssetRegistry/AssetRegistryModule.h"

#include "NiagaraSystem.h"
#include "NiagaraEmitter.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraMeshRendererProperties.h"
#include "NiagaraMeshRendererMeshProperties.h"
#include "NiagaraSpriteRendererProperties.h"
#include "NiagaraComponentRendererProperties.h"
#include "NiagaraRibbonRendererProperties.h"
#include "NiagaraLightRendererProperties.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/Material.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraGraph.h"
#include "NiagaraNodeInput.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeCustomHlsl.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"
#include "NiagaraDataInterfaceGrid2DCollection.h"
#include "NiagaraDataInterfaceGrid2DCollectionReader.h"
#include "Born2FlapSurfFluidGraph.inl"

#define LOCTEXT_NAMESPACE "Born2FlapFluidWaterFix"

namespace
{
    static void LogMaterial(const TCHAR* Tag, UMaterialInterface* M)
    {
        if (!M)
        {
            UE_LOG(LogTemp, Display, TEXT("[FluidFix]     %s = null"), Tag);
            return;
        }
        FString Blend = TEXT("?");
        FString Parent = TEXT("(base)");
        if (UMaterial* Base = M->GetMaterial())
        {
            Blend = UEnum::GetValueAsString(Base->BlendMode);
            if (M != Base)
                Parent = Base->GetPathName();
        }
        UE_LOG(LogTemp, Display, TEXT("[FluidFix]     %s = %s  blend=%s parent=%s"),
            Tag, *M->GetPathName(), *Blend, *Parent);
    }

    void LogCandidateMaterial(const TCHAR* Path)
    {
        UMaterialInterface* M = LoadObject<UMaterialInterface>(nullptr, Path);
        if (!M)
        {
            UE_LOG(LogTemp, Display, TEXT("[FluidFix] candidate MISSING: %s"), Path);
            return;
        }
        LogMaterial(TEXT("candidate"), M);
    }

    void DumpGridDataInterfaces(const FNiagaraEmitterHandle& Handle);
    void DumpGridDataInterfaces(FVersionedNiagaraEmitterData* Data);

    void DumpEmitter(const FNiagaraEmitterHandle& Handle)
    {
        UE_LOG(LogTemp, Display, TEXT("[FluidFix] emitter \"%s\" id=%s enabled=%d"),
            *Handle.GetName().ToString(), *Handle.GetId().ToString(), Handle.GetIsEnabled() ? 1 : 0);

        FVersionedNiagaraEmitterData* Data = Handle.GetEmitterData();
        if (!Data)
        {
            UE_LOG(LogTemp, Display, TEXT("[FluidFix]   (no emitter data)"));
            return;
        }

        const TArray<UNiagaraRendererProperties*>& Renderers = Data->GetRenderers();
        UE_LOG(LogTemp, Display, TEXT("[FluidFix]   renderers=%d"), Renderers.Num());
        DumpGridDataInterfaces(Handle);
        for (int32 i = 0; i < Renderers.Num(); ++i)
        {
            UNiagaraRendererProperties* R = Renderers[i];
            UE_LOG(LogTemp, Display, TEXT("[FluidFix]   [%d] %s enabled=%d"), i,
                R ? *R->GetClass()->GetName() : TEXT("null"), R ? (R->GetIsEnabled() ? 1 : 0) : 0);
            if (!R)
                continue;

            if (UNiagaraMeshRendererProperties* Mesh = Cast<UNiagaraMeshRendererProperties>(R))
            {
                UE_LOG(LogTemp, Display, TEXT("[FluidFix]     Meshes=%d"), Mesh->Meshes.Num());
                for (int32 mi = 0; mi < Mesh->Meshes.Num(); ++mi)
                {
                    UStaticMesh* PM = Mesh->Meshes[mi].Mesh.Get();
                    UE_LOG(LogTemp, Display, TEXT("[FluidFix]     Meshes[%d].Mesh=%s"),
                        mi, PM ? *PM->GetPathName() : TEXT("null"));
                    UE_LOG(LogTemp,Display,TEXT("[FluidFix]     mesh binding=%s sourceMode=%d"),*Mesh->Meshes[mi].MeshParameterBinding.ToString(),int32(Mesh->SourceMode));
                }
                UE_LOG(LogTemp, Display, TEXT("[FluidFix]     bOverrideMaterials=%d OverrideMaterials=%d"),
                    Mesh->bOverrideMaterials, Mesh->OverrideMaterials.Num());
                for (int32 m = 0; m < Mesh->OverrideMaterials.Num(); ++m)
                {
                    LogMaterial(*FString::Printf(TEXT("OverrideMat[%d].ExplicitMat"), m), Mesh->OverrideMaterials[m].ExplicitMat.Get());
                    if (Mesh->OverrideMaterials[m].UserParamBinding.Parameter.IsValid())
                        UE_LOG(LogTemp, Display, TEXT("[FluidFix]     OverrideMat[%d].UserParam=%s"), m,
                            *Mesh->OverrideMaterials[m].UserParamBinding.Parameter.GetName().ToString());
                }
            }
            else if (UNiagaraSpriteRendererProperties* Sprite = Cast<UNiagaraSpriteRendererProperties>(R))
            {
                LogMaterial(TEXT("Sprite.Material"), Sprite->Material.Get());
            }
        }
    }

    // Dump the Grid2D data interfaces wired into each emitter. This is the
    // decisive diagnostic for "no foam": the ShallowWater_Secondary_Emitter
    // reads the SAME Grid2D heightfield as ShallowWaterEmitter via a
    // Grid2DCollectionReader pointing at {EmitterName, DIName}. If the reader's
    // EmitterName/DIName do not match the surface emitter's collection, the
    // foam samples an EMPTY grid and spawns zero particles — no visible foam.
    void DumpGridDataInterfaces(const FNiagaraEmitterHandle& Handle)
    {
        FVersionedNiagaraEmitterData* Data = Handle.GetEmitterData();
        if (!Data)
            return;
        DumpGridDataInterfaces(Data);
    }

    void DumpGridDataInterfaces(FVersionedNiagaraEmitterData* Data)
    {
        if (!Data)
            return;
        TArray<UNiagaraScript*> Scripts;
        Data->GetScripts(Scripts);
        for (UNiagaraScript* Script : Scripts)
        {
            if (!Script)
                continue;
            for (const FNiagaraScriptDataInterfaceInfo& Info : Script->GetCachedDefaultDataInterfaces())
            {
                UNiagaraDataInterface* DI = Info.DataInterface;
                if (!DI)
                    continue;
                if (UNiagaraDataInterfaceGrid2DCollectionReader* Reader =
                        Cast<UNiagaraDataInterfaceGrid2DCollectionReader>(DI))
                {
                    UE_LOG(LogTemp, Display,
                        TEXT("[FluidFix]   DI %s = Grid2DReader  emitterName='%s' diName='%s'"),
                        *Info.Name.ToString(), *Reader->EmitterName, *Reader->DIName);
                }
                else if (UNiagaraDataInterfaceGrid2DCollection* Grid =
                        Cast<UNiagaraDataInterfaceGrid2DCollection>(DI))
                {
                    UE_LOG(LogTemp, Display,
                        TEXT("[FluidFix]   DI %s = Grid2DCollection (writer)"),
                        *Info.Name.ToString());
                }
            }
        }
    }

    // Wire the foam (secondary) emitter's Grid2DCollectionReader DIs to the
    // surface emitter's Grid2DCollection grids. The engine's
    // ShallowWater_Secondary_Emitter is authored with EMPTY reader names — it
    // relies on being wired to the sibling ShallowWaterEmitter after it is
    // added to a system. AddEmitterHandle does NOT do that wiring, so the foam
    // reads an empty grid, Grid2D_SW_EmissionCriteria never triggers and ZERO
    // foam particles spawn — the real root cause of "no foam since the rebuild".
    //
    // Reader -> surface grid mapping (by reader DI name):
    //   *VelocityReader -> VelocityGrid  (breaking = fast divergence)
    //   *WaterReader    -> WaterGrid     (surface height)
    //   *NormalReader   -> GridCollection (normals for particle orientation)
    int32 WireFoamReaders(UNiagaraSystem* System, const FString& SurfaceEmitterName)
    {
        int32 Wired = 0;
        const TArray<FNiagaraEmitterHandle>& Handles = System->GetEmitterHandles();
        for (const FNiagaraEmitterHandle& H : Handles)
        {
            const FString Name = H.GetName().ToString();
            if (!(Name.Contains(TEXT("Foam")) || Name.Contains(TEXT("Whitewater")) || Name.Contains(TEXT("Secondary"))))
                continue;

            FVersionedNiagaraEmitterData* Data = H.GetEmitterData();
            if (!Data)
                continue;

            // Author overrides in the emitter graph. Cached compiled DIs are
            // regenerated by Niagara; changing those alone loses the repair.
            if (auto* Source = Cast<UNiagaraScriptSource>(Data->GraphSource))
            {
                const auto Nodes = Source->NodeGraph->Nodes;
                auto Configure = [&](UNiagaraDataInterfaceGrid2DCollectionReader* Reader, const FString& InputName)
                {
                    if (!Reader) return;
                    FString GridName;
                    if (InputName.Contains(TEXT("Normal"))) GridName = TEXT("GridCollection");
                    else if (InputName.Contains(TEXT("Velocity"))) GridName = TEXT("VelocityGrid");
                    else if (InputName.Contains(TEXT("Water"))) GridName = TEXT("WaterGrid");
                    else if (InputName.EndsWith(TEXT(".Read"))) GridName = TEXT("WaterGrid");
                    else return;
                    Reader->Modify();
                    Reader->EmitterName = SurfaceEmitterName;
                    Reader->DIName = GridName;
                    ++Wired;
                };
                for (UEdGraphNode* Node : Nodes)
                {
                    if (auto* Input = Cast<UNiagaraNodeInput>(Node))
                    {
                        auto* Property = FindFProperty<FObjectPropertyBase>(Input->GetClass(), TEXT("DataInterface"));
                        Configure(Cast<UNiagaraDataInterfaceGrid2DCollectionReader>(Property->GetObjectPropertyValue_InContainer(Input)), Input->Input.GetName().ToString());
                    }
                    if (auto* Function = Cast<UNiagaraNodeFunctionCall>(Node))
                    {
                        TArray<FNiagaraVariable> Inputs;
                        TSet<FNiagaraVariable> Hidden;
                        FCompileConstantResolver Resolver;
                        FNiagaraStackGraphUtilities::GetStackFunctionInputs(*Function, Inputs, Hidden, Resolver,
                            FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly, false);
                        for (const auto& V : Inputs)
                        {
                            if (V.GetType().GetClass() != UNiagaraDataInterfaceGrid2DCollectionReader::StaticClass()) continue;
                            // Simulation-stage dispatch is bound to the shared
                            // Emitter.VelocityReader. Keep it live in GPU code;
                            // replacing every use with a private reader leaves
                            // the dispatch binding without a runtime interface.
                            const FString InputName=V.GetName().ToString();
                            if(InputName==TEXT("Module.VelocityReader") || InputName==TEXT("Module.WaterReader") || InputName==TEXT("Module.Read"))
                            {
                                SurfFluidGraph::Link(Function,V,InputName==TEXT("Module.VelocityReader")?TEXT("Emitter.VelocityReader"):TEXT("Emitter.WaterReader"));
                                continue;
                            }
                            const FNiagaraParameterHandle Aliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(V.GetName()), Function);
                            // Persist explicit per-module reader overrides.
                            auto& Pin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*Function, Aliased, V.GetType(), FGuid(), FGuid());
                            Pin.BreakAllPinLinks();
                            UNiagaraDataInterface* NewDI = nullptr;
                            FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(Pin, UNiagaraDataInterfaceGrid2DCollectionReader::StaticClass(), Aliased.GetParameterHandleString().ToString(), NewDI);
                            Configure(Cast<UNiagaraDataInterfaceGrid2DCollectionReader>(NewDI), V.GetName().ToString());
                        }
                    }
                }
                Source->NodeGraph->NotifyGraphChanged();
            }

            TArray<UNiagaraScript*> Scripts;
            Data->GetScripts(Scripts);
            for (UNiagaraScript* Script : Scripts)
            {
                if (!Script)
                    continue;
                for (FNiagaraScriptDataInterfaceInfo& Info : Script->GetCachedDefaultDataInterfaces())
                {
                    UNiagaraDataInterfaceGrid2DCollectionReader* Reader =
                        Cast<UNiagaraDataInterfaceGrid2DCollectionReader>(Info.DataInterface);
                    if (!Reader)
                        continue;

                    const FString ReaderName = Info.Name.ToString();
                    FString GridName;
                    if (ReaderName.Contains(TEXT("Normal")))
                        GridName = TEXT("GridCollection");
                    else if (ReaderName.Contains(TEXT("Velocity")))
                        GridName = TEXT("VelocityGrid");
                    else if (ReaderName.Contains(TEXT("Water")))
                        GridName = TEXT("WaterGrid");
                    else if (ReaderName.Contains(TEXT("Normal")))
                        GridName = TEXT("GridCollection");
                    else
                        continue;

                    UE_LOG(LogTemp, Display,
                        TEXT("[FluidFix] WIRE reader '%s' -> emitter='%s' grid='%s'  DI_outer='%s'"),
                        *ReaderName, *SurfaceEmitterName, *GridName,
                        *Reader->GetOutermost()->GetName());
                    Reader->Modify();
                    Reader->EmitterName = SurfaceEmitterName;
                    Reader->DIName = GridName;
                    ++Wired;
                }
            }
        }
        return Wired;
    }

    // Swap the foam sprite material. The engine's secondary emitter ships with
    // /NiagaraFluids/Materials/Particles/WhitewaterMaterial (BLEND_Translucent),
    // which under Shiomori's photometric auto-exposure renders near-black. The
    // ShallowWater folder ships a BLEND_Additive WhitewaterMaterial that
    // accumulates to bright white foam. Swap translucent -> additive.
    int32 SwapFoamMaterial(UNiagaraSystem* System, UMaterialInterface* To)
    {
        int32 Swapped = 0;
        const TArray<FNiagaraEmitterHandle>& Handles = System->GetEmitterHandles();
        for (const FNiagaraEmitterHandle& H : Handles)
        {
            const FString Name = H.GetName().ToString();
            if (!(Name.Contains(TEXT("Foam")) || Name.Contains(TEXT("Whitewater")) || Name.Contains(TEXT("Secondary"))))
                continue;
            FVersionedNiagaraEmitterData* Data = H.GetEmitterData();
            if (!Data)
                continue;
            for (UNiagaraRendererProperties* R : Data->GetRenderers())
            {
                UNiagaraSpriteRendererProperties* Sprite = Cast<UNiagaraSpriteRendererProperties>(R);
                if (!Sprite || !Sprite->Material)
                    continue;
                UE_LOG(LogTemp, Display, TEXT("[FluidFix] FOAM material %s -> %s"),
                    *Sprite->Material->GetPathName(), To ? *To->GetPathName() : TEXT("null"));
                Sprite->Modify();
                Sprite->Material = To;
                ++Swapped;
            }
        }
        return Swapped;
    }

    int32 SwapSurfaceMaterial(UNiagaraSystem* System, const FString& FromSubstring, UMaterialInterface* To)
    {
        int32 Swapped = 0;
        const TArray<FNiagaraEmitterHandle>& Handles = System->GetEmitterHandles();
        for (const FNiagaraEmitterHandle& H : Handles)
        {
            FVersionedNiagaraEmitterData* Data = H.GetEmitterData();
            if (!Data)
                continue;
            for (UNiagaraRendererProperties* R : Data->GetRenderers())
            {
                UNiagaraMeshRendererProperties* Mesh = Cast<UNiagaraMeshRendererProperties>(R);
                if (!Mesh)
                    continue;
                for (FNiagaraMeshMaterialOverride& Ov : Mesh->OverrideMaterials)
                {
                    if (Ov.ExplicitMat && Ov.ExplicitMat->GetPathName().Contains(FromSubstring))
                    {
                        UE_LOG(LogTemp, Display, TEXT("[FluidFix] SWAP %s -> %s"),
                            *Ov.ExplicitMat->GetPathName(), To ? *To->GetPathName() : TEXT("null"));
                        Ov.ExplicitMat = To;
                        ++Swapped;
                    }
                }
            }
        }
        return Swapped;
    }

    // Disable any renderer still bound to a *Debug* material (the opaque
    // simulation overlay from the engine template). Left enabled it z-fights
    // the real water surface and hides the foam.
    int32 DisableDebugRenderers(UNiagaraSystem* System)
    {
        int32 Disabled = 0;
        const TArray<FNiagaraEmitterHandle>& Handles = System->GetEmitterHandles();
        for (const FNiagaraEmitterHandle& H : Handles)
        {
            FVersionedNiagaraEmitterData* Data = H.GetEmitterData();
            if (!Data)
                continue;
            for (UNiagaraRendererProperties* R : Data->GetRenderers())
            {
                if (!R || !R->GetIsEnabled())
                    continue;
                FString MatPath;
                if (UNiagaraMeshRendererProperties* Mesh = Cast<UNiagaraMeshRendererProperties>(R))
                {
                    for (const FNiagaraMeshMaterialOverride& Ov : Mesh->OverrideMaterials)
                        if (Ov.ExplicitMat) { MatPath = Ov.ExplicitMat->GetPathName(); break; }
                }
                else if (UNiagaraSpriteRendererProperties* Sprite = Cast<UNiagaraSpriteRendererProperties>(R))
                {
                    if (Sprite->Material) MatPath = Sprite->Material->GetPathName();
                }
                if (MatPath.Contains(TEXT("Debug")))
                {
                    UE_LOG(LogTemp, Display, TEXT("[FluidFix] DISABLE debug renderer %s (%s)"),
                        *R->GetClass()->GetName(), *MatPath);
                    R->SetIsEnabled(false);
                    ++Disabled;
                }
            }
        }
        return Disabled;
    }

    // Dump a bare emitter asset (not yet a system handle) so we can see what
    // the engine's ShallowWater_Secondary_Emitter actually renders before we
    // attach it as the foam layer.
    void DumpEmitterAsset(const TCHAR* Tag, UNiagaraEmitter* Emitter)
    {
        if (!Emitter)
        {
            UE_LOG(LogTemp, Error, TEXT("[FluidFix] %s = null"), Tag);
            return;
        }
        UE_LOG(LogTemp, Display, TEXT("[FluidFix] %s = %s"), Tag, *Emitter->GetPathName());
        FVersionedNiagaraEmitterData* Data = Emitter->GetLatestEmitterData();
        if (!Data)
        {
            UE_LOG(LogTemp, Display, TEXT("[FluidFix]   (no emitter data)"));
            return;
        }
        const TArray<UNiagaraRendererProperties*>& Renderers = Data->GetRenderers();
        UE_LOG(LogTemp, Display, TEXT("[FluidFix]   renderers=%d"), Renderers.Num());
        DumpGridDataInterfaces(Data);
        for (int32 i = 0; i < Renderers.Num(); ++i)
        {
            UNiagaraRendererProperties* R = Renderers[i];
            UE_LOG(LogTemp, Display, TEXT("[FluidFix]   [%d] %s enabled=%d"), i,
                R ? *R->GetClass()->GetName() : TEXT("null"), R ? (R->GetIsEnabled() ? 1 : 0) : 0);
            if (!R)
                continue;
            if (UNiagaraMeshRendererProperties* Mesh = Cast<UNiagaraMeshRendererProperties>(R))
            {
                for (int32 m = 0; m < Mesh->OverrideMaterials.Num(); ++m)
                    LogMaterial(*FString::Printf(TEXT("Mesh[%d].ExplicitMat"), m), Mesh->OverrideMaterials[m].ExplicitMat.Get());
            }
            else if (UNiagaraSpriteRendererProperties* Sprite = Cast<UNiagaraSpriteRendererProperties>(R))
            {
                LogMaterial(TEXT("Sprite.Material"), Sprite->Material.Get());
            }
        }
    }

    // Restore the foam/whitewater layer the project's NS_ShiomoriFluidWater lost
    // when it was duplicated from the engine ShallowWater template. The engine
    // ships ShallowWater_Secondary_Emitter as the canonical foam emitter that
    // reads the SAME Grid2D heightfield as ShallowWaterEmitter; AddEmitterHandle
    // parents a child of it into the system so the pair shares the data channel.
    // Returns 1 on add, 0 if already present, -1 on failure.
    int32 AddFoamSecondaryEmitter(UNiagaraSystem* System)
    {
        for (const FNiagaraEmitterHandle& H : System->GetEmitterHandles())
        {
            const FString N = H.GetName().ToString();
            if (N.Contains(TEXT("Foam")) || N.Contains(TEXT("Whitewater")) || N.Contains(TEXT("Secondary")))
            {
                UE_LOG(LogTemp, Display, TEXT("[FluidFix] foam emitter already present: %s"), *N);
                return 0;
            }
        }

        UNiagaraEmitter* Secondary = LoadObject<UNiagaraEmitter>(nullptr,
            TEXT("/NiagaraFluids/Templates/Liquid/2D/Emitters/ShallowWater_Secondary_Emitter.ShallowWater_Secondary_Emitter"));
        if (!Secondary)
        {
            UE_LOG(LogTemp, Error, TEXT("[FluidFix] ShallowWater_Secondary_Emitter missing — cannot add foam layer."));
            return -1;
        }
        DumpEmitterAsset(TEXT("secondary emitter"), Secondary);

        System->Modify();
        const FGuid Version = Secondary->GetExposedVersion().VersionGuid;
        FNiagaraEmitterHandle Handle = System->AddEmitterHandle(*Secondary, FName("FoamWhitewater"), Version);
        UE_LOG(LogTemp, Display, TEXT("[FluidFix] added %s — emitters now %d"),
            *Handle.GetName().ToString(), System->GetEmitterHandles().Num());
        return 1;
    }
}

UBorn2FlapFluidWaterFixCommandlet::UBorn2FlapFluidWaterFixCommandlet()
{
    IsClient = false;
    IsEditor = true;
    IsServer = false;
    LogToConsole = true;
}

int32 UBorn2FlapFluidWaterFixCommandlet::Main(const FString& Params)
{
    FString SysPath = TEXT("/Game/Shiomori/Fluid/NS_ShiomoriFluidWater.NS_ShiomoriFluidWater");
    {
        FString SysOverride;
        if (FParse::Value(*Params, TEXT("-sys="), SysOverride))
            SysPath = SysOverride;
    }
    UNiagaraSystem* System = LoadObject<UNiagaraSystem>(nullptr, *SysPath);
    if (!System)
    {
        UE_LOG(LogTemp, Error, TEXT("[FluidFix] failed to load %s"), *SysPath);
        return 1;
    }

    UE_LOG(LogTemp, Display, TEXT("[FluidFix] system=%s"), *System->GetPathName());
    const TArray<FNiagaraEmitterHandle>& Handles = System->GetEmitterHandles();
    UE_LOG(LogTemp, Display, TEXT("[FluidFix] emitters=%d"), Handles.Num());
    for (int32 i = 0; i < Handles.Num(); ++i)
        DumpEmitter(Handles[i]);

    if (Params.Contains(TEXT("-dumpgraph")))
    {
        for (const FNiagaraEmitterHandle& H : Handles)
        {
            auto* Data = H.GetEmitterData();
            auto* Source = Data ? Cast<UNiagaraScriptSource>(Data->GraphSource) : nullptr;
            if (!Source || !Source->NodeGraph) continue;
            for (UEdGraphNode* Node : Source->NodeGraph->Nodes)
            {
                if (auto* Input = Cast<UNiagaraNodeInput>(Node))
                    UE_LOG(LogTemp, Display, TEXT("[FluidGraph] %s input %s DI=%s"), *H.GetName().ToString(), *Input->Input.GetName().ToString(), *GetNameSafe(FindFProperty<FObjectPropertyBase>(Input->GetClass(), TEXT("DataInterface"))->GetObjectPropertyValue_InContainer(Input)));
                if (auto* Function = Cast<UNiagaraNodeFunctionCall>(Node))
                {
                    if (auto* FS = Function->GetFunctionScriptSource())
                        for (UEdGraphNode* FN : FS->NodeGraph->Nodes)
                            if (auto* Custom = Cast<UNiagaraNodeCustomHlsl>(FN))
                            {
                                const auto* P = FindFProperty<FStrProperty>(Custom->GetClass(), TEXT("CustomHlsl"));
                                FFileHelper::SaveStringToFile(P->GetPropertyValue_InContainer(Custom),
                                    *(FPaths::ProjectSavedDir() / (TEXT("FluidSource_") + Function->GetFunctionName() + TEXT("_") + Custom->GetName() + TEXT(".hlsl"))));
                            }
                    UE_LOG(LogTemp, Display, TEXT("[FluidGraph] %s module %s script=%s"), *H.GetName().ToString(), *Function->GetFunctionName(), *GetPathNameSafe(Function->FunctionScript));
                    TArray<FNiagaraVariable> Inputs;
                    TSet<FNiagaraVariable> Hidden;
                    FCompileConstantResolver Resolver;
                    FNiagaraStackGraphUtilities::GetStackFunctionInputs(*Function, Inputs, Hidden, Resolver,
                        FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly, false);
                    for (const auto& V : Inputs)
                        UE_LOG(LogTemp, Display, TEXT("[FluidGraph]   %s (%s)"), *V.GetName().ToString(), *V.GetType().GetName());
                }
                for (auto* Pin : Node->Pins)
                    if (!Pin->DefaultValue.IsEmpty())
                        UE_LOG(LogTemp, Display, TEXT("[FluidGraph]   pin %s = %s"), *Pin->PinName.ToString(), *Pin->DefaultValue);
            }
        }
    }

    // Diagnostic: dump the bare engine secondary emitter's reader wiring so we
    // can learn the canonical EmitterName/DIName the ShallowWater template uses.
    if (Params.Contains(TEXT("-dumpsecondary")))
    {
        UNiagaraEmitter* Sec = LoadObject<UNiagaraEmitter>(nullptr,
            TEXT("/NiagaraFluids/Templates/Liquid/2D/Emitters/ShallowWater_Secondary_Emitter.ShallowWater_Secondary_Emitter"));
        DumpEmitterAsset(TEXT("secondary emitter"), Sec);
    }

    UE_LOG(LogTemp, Display, TEXT("[FluidFix] --- candidate materials ---"));
    LogCandidateMaterial(TEXT("/NiagaraFluids/Materials/ShallowWater/WaterMaterial.WaterMaterial"));
    LogCandidateMaterial(TEXT("/NiagaraFluids/Materials/ShallowWater/WaterMaterialSimple.WaterMaterialSimple"));
    LogCandidateMaterial(TEXT("/NiagaraFluids/Materials/ShallowWater/Instances/WaterMaterial_Inst.WaterMaterial_Inst"));
    LogCandidateMaterial(TEXT("/NiagaraFluids/Materials/ShallowWater/Instances/WaterMaterialSimple_Inst.WaterMaterialSimple_Inst"));
    LogCandidateMaterial(TEXT("/NiagaraFluids/Materials/ShallowWater/WhitewaterMaterial.WhitewaterMaterial"));

    bool bDirty = false;
    if (Params.Contains(TEXT("-configurecoast")))
        bDirty |= SurfFluidGraph::Configure(System);

    const bool bApply = Params.Contains(TEXT("-apply"));
    if (bApply)
    {
        UMaterialInterface* FullMat = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/NiagaraFluids/Materials/ShallowWater/Instances/WaterMaterial_Inst.WaterMaterial_Inst"));
        const int32 Swapped = SwapSurfaceMaterial(System, TEXT("WaterMaterialSimple_Inst"), FullMat);
        UE_LOG(LogTemp, Display, TEXT("[FluidFix] swapped=%d"), Swapped);

        const int32 DebugDisabled = DisableDebugRenderers(System);
        UE_LOG(LogTemp, Display, TEXT("[FluidFix] debug renderers disabled=%d"), DebugDisabled);

        bDirty |= (Swapped > 0 || DebugDisabled > 0);
    }

    const bool bAddFoam = Params.Contains(TEXT("-addfoam"));
    if (bAddFoam)
    {
        const int32 Added = AddFoamSecondaryEmitter(System);
        bDirty |= (Added > 0);
    }

    const bool bFixFoam = Params.Contains(TEXT("-fixfoam"));
    if (bFixFoam)
    {
        // Surface emitter name is the handle name of the emitter that OWNS the
        // Grid2DCollection writer grids (the ShallowWaterEmitter).
        FString SurfaceName;
        for (const FNiagaraEmitterHandle& H : System->GetEmitterHandles())
        {
            const FString N = H.GetName().ToString();
            if (N.Contains(TEXT("ShallowWater")) && !N.Contains(TEXT("Secondary")))
            {
                SurfaceName = N;
                break;
            }
        }
        UE_LOG(LogTemp, Display, TEXT("[FluidFix] surface emitter = '%s'"), *SurfaceName);

        const int32 Wired = WireFoamReaders(System, SurfaceName);
        UE_LOG(LogTemp, Display, TEXT("[FluidFix] wired readers=%d"), Wired);
        bDirty |= (Wired > 0);

        UMaterialInterface* AdditiveFoam = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/Game/Shiomori/Fluid/M_FluidFoam.M_FluidFoam"));
        const int32 FoamMatSwapped = SwapFoamMaterial(System, AdditiveFoam);
        UE_LOG(LogTemp, Display, TEXT("[FluidFix] foam material swapped=%d"), FoamMatSwapped);
        bDirty |= (FoamMatSwapped > 0);
    }

    if (bDirty)
    {
        System->RequestCompile(true);
        System->WaitForCompilationComplete(true, false);
        if (!System->IsValid())
        {
            UE_LOG(LogTemp,Error,TEXT("[FluidFix] compilation failed; refusing to save"));
            return 2;
        }
        UPackage* Pkg = System->GetOutermost();
        FAssetRegistryModule::AssetCreated(System);
        System->MarkPackageDirty();
        Pkg->MarkAsFullyLoaded();
        FSavePackageArgs SaveArgs;
        SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
        const FString FilePath = FPackageName::LongPackageNameToFilename(
            System->GetOutermost()->GetName(), FPackageName::GetAssetPackageExtension());
        const bool bSaved = UPackage::SavePackage(Pkg, System, *FilePath, SaveArgs);
        UE_LOG(LogTemp, Display, TEXT("[FluidFix] saved -> %s (%s)"), *FilePath, bSaved ? TEXT("OK") : TEXT("FAILED"));
        if (!bSaved) return 3;
    }

    if (Params.Contains(TEXT("-dumphlsl")))
    {
        for(auto* Script : {System->GetSystemSpawnScript(),System->GetSystemUpdateScript()})
            FFileHelper::SaveStringToFile(Script->GetVMExecutableData().LastHlslTranslation,
                *(FPaths::ProjectSavedDir() / (TEXT("FluidCPU_") + Script->GetName() + TEXT(".hlsl"))));
        for (const auto& H : System->GetEmitterHandles())
        {
            TArray<UNiagaraScript*> Scripts;
            H.GetEmitterData()->GetScripts(Scripts);
            for (auto* Script : Scripts)
            {
                if (Script && !Script->GetVMExecutableData().LastHlslTranslation.IsEmpty())
                    FFileHelper::SaveStringToFile(Script->GetVMExecutableData().LastHlslTranslation,
                        *(FPaths::ProjectSavedDir() / (TEXT("FluidCPU_") + H.GetName().ToString() + TEXT("_") + Script->GetName() + TEXT(".hlsl"))));
                if (Script && !Script->GetVMExecutableData().LastHlslTranslationGPU.IsEmpty())
                    FFileHelper::SaveStringToFile(Script->GetVMExecutableData().LastHlslTranslationGPU,
                        *(FPaths::ProjectSavedDir() / (TEXT("Fluid_") + H.GetName().ToString() + TEXT("_") + Script->GetName() + TEXT(".hlsl"))));
            }
        }
    }

    UE_LOG(LogTemp, Display, TEXT("[FluidFix] done (apply=%d addfoam=%d)"), bApply ? 1 : 0, bAddFoam ? 1 : 0);
    return 0;
}

#undef LOCTEXT_NAMESPACE
