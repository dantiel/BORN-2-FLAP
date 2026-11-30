#include "Born2FlapFluidWaterFix.h"

#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "Misc/PackageName.h"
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

    UE_LOG(LogTemp, Display, TEXT("[FluidFix] --- candidate materials ---"));
    LogCandidateMaterial(TEXT("/NiagaraFluids/Materials/ShallowWater/WaterMaterial.WaterMaterial"));
    LogCandidateMaterial(TEXT("/NiagaraFluids/Materials/ShallowWater/WaterMaterialSimple.WaterMaterialSimple"));
    LogCandidateMaterial(TEXT("/NiagaraFluids/Materials/ShallowWater/Instances/WaterMaterial_Inst.WaterMaterial_Inst"));
    LogCandidateMaterial(TEXT("/NiagaraFluids/Materials/ShallowWater/Instances/WaterMaterialSimple_Inst.WaterMaterialSimple_Inst"));
    LogCandidateMaterial(TEXT("/NiagaraFluids/Materials/ShallowWater/WhitewaterMaterial.WhitewaterMaterial"));

    const bool bApply = Params.Contains(TEXT("-apply"));
    if (bApply)
    {
        UMaterialInterface* FullMat = LoadObject<UMaterialInterface>(nullptr,
            TEXT("/NiagaraFluids/Materials/ShallowWater/Instances/WaterMaterial_Inst.WaterMaterial_Inst"));
        const int32 Swapped = SwapSurfaceMaterial(System, TEXT("WaterMaterialSimple_Inst"), FullMat);
        UE_LOG(LogTemp, Display, TEXT("[FluidFix] swapped=%d"), Swapped);

        if (Swapped > 0)
        {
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
        }
    }

    UE_LOG(LogTemp, Display, TEXT("[FluidFix] done (apply=%d)"), bApply ? 1 : 0);
    return 0;
}

#undef LOCTEXT_NAMESPACE