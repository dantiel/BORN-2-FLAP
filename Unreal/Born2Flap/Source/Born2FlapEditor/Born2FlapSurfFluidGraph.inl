// Project-owned Niagara graph authoring. Engine templates remain untouched.
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraSimulationStageBase.h"
#include "EdGraphSchema_Niagara.h"
#include "NiagaraDataInterfaceRenderTarget2D.h"

namespace SurfFluidGraph
{
// AddEmitterHandle only adds data. The system spawn/update graphs also need
// emitter-call nodes, or valid GPU scripts never receive CPU spawn parameters.
void ConnectEmitterCalls(UNiagaraSystem* System)
{
    auto* Source=CastChecked<UNiagaraScriptSource>(System->GetSystemSpawnScript()->GetLatestSource());
    UNiagaraGraph* Graph=Source->NodeGraph;
    auto* EmitterClass=FindObject<UClass>(nullptr,TEXT("/Script/NiagaraEditor.NiagaraNodeEmitter"));
    check(EmitterClass);
    for(const auto& H:System->GetEmitterHandles())
        for(int Pass=0;Pass<2;++Pass)
        {
            const auto Usage=Pass?ENiagaraScriptUsage::EmitterUpdateScript:ENiagaraScriptUsage::EmitterSpawnScript;
            bool Found=false;
            for(UEdGraphNode* N:Graph->Nodes)
                if(auto* E=N; E && E->IsA(EmitterClass))
                {
                    const auto* Id=FindFProperty<FStructProperty>(E->GetClass(),TEXT("EmitterHandleId"))->ContainerPtrToValuePtr<FGuid>(E);
                    const auto* Type=FindFProperty<FEnumProperty>(E->GetClass(),TEXT("ScriptType"));
                    Found |= *Id==H.GetId() && Type->GetUnderlyingProperty()->GetSignedIntPropertyValue(Type->ContainerPtrToValuePtr<void>(E))==int64(Usage);
                }
            if(Found) continue;
            UNiagaraNodeOutput* Out=nullptr;
            for(UEdGraphNode* N:Graph->Nodes)
                if(auto* O=Cast<UNiagaraNodeOutput>(N);O && O->GetUsage()==(Pass?ENiagaraScriptUsage::SystemUpdateScript:ENiagaraScriptUsage::SystemSpawnScript)) Out=O;
            check(Out);
            UEdGraphPin* Tail=nullptr;
            for(auto* P:Out->Pins) if(P->Direction==EGPD_Input && P->LinkedTo.Num()) {Tail=P;break;}
            check(Tail);
            auto* Previous=Tail->LinkedTo[0];
            auto* E=NewObject<UEdGraphNode>(Graph,EmitterClass);
            FindFProperty<FObjectPropertyBase>(E->GetClass(),TEXT("OwnerSystem"))->SetObjectPropertyValue_InContainer(E,System);
            *FindFProperty<FStructProperty>(E->GetClass(),TEXT("EmitterHandleId"))->ContainerPtrToValuePtr<FGuid>(E)=H.GetId();
            auto* Type=FindFProperty<FEnumProperty>(E->GetClass(),TEXT("ScriptType"));
            Type->GetUnderlyingProperty()->SetIntPropertyValue(Type->ContainerPtrToValuePtr<void>(E),uint64(Usage));
            E->CreateNewGuid(); Graph->AddNode(E,false,false);
            static_cast<UEdGraphNode*>(E)->AllocateDefaultPins();
            Tail->BreakAllPinLinks();
            for(auto* P:E->Pins)
                if(P->PinType.PinSubCategoryObject==FNiagaraTypeDefinition::GetParameterMapDef().GetStruct())
                    P->MakeLinkTo(P->Direction==EGPD_Input?Previous:Tail);
            UE_LOG(LogTemp,Display,TEXT("[FluidGraph] connected %s pass=%d"),*H.GetName().ToString(),Pass);
        }
    Graph->NotifyGraphChanged();
}
UEdGraphPin& Override(UNiagaraNodeFunctionCall* Fn, const FNiagaraVariable& V)
{
    auto H = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(FNiagaraParameterHandle(V.GetName()), Fn);
    return FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(*Fn, H, V.GetType(), FGuid(), FGuid());
}
void Value(UNiagaraNodeFunctionCall* Fn, const FNiagaraVariable& V, const FString& Text)
{
    auto& Pin = Override(Fn,V);
    Pin.BreakAllPinLinks();
    Pin.DefaultValue = Text;
}
void Link(UNiagaraNodeFunctionCall* Fn, const FNiagaraVariable& V, const FString& Target)
{
    auto& Pin=Override(Fn,V); Pin.BreakAllPinLinks();
    FNiagaraStackGraphUtilities::SetLinkedParameterValueForFunctionInput(Pin,FNiagaraVariableBase(V.GetType(),FName(*Target)),{});
}
void Expression(UNiagaraNodeFunctionCall* Fn, const FNiagaraVariable& V, const FString& Code,bool GridInputs=true)
{
    auto& Pin=Override(Fn,V);
    UNiagaraNodeCustomHlsl* Custom = Pin.LinkedTo.Num() ? Cast<UNiagaraNodeCustomHlsl>(Pin.LinkedTo[0]->GetOwningNode()) : nullptr;
    if (!Custom)
    {
        Pin.BreakAllPinLinks();
        auto* Graph=Fn->GetGraph();
        Custom=NewObject<UNiagaraNodeCustomHlsl>(Graph);
        Custom->CreateNewGuid();
        Custom->Signature.Name=TEXT("CustomHlsl");
        Custom->Signature.Inputs.Add(FNiagaraVariable(FNiagaraTypeDefinition::GetParameterMapDef(),TEXT("Map")));
        Custom->Signature.Outputs.Add(FNiagaraVariable(V.GetType(),TEXT("CustomHLSLOutput")));
        Custom->ScriptUsage=ENiagaraScriptUsage::DynamicInput;
        Graph->AddNode(Custom,false,false);
        // Virtual call: MinimalAPI node helpers are not exported by the engine.
        static_cast<UEdGraphNode*>(Custom)->AllocateDefaultPins();
        UEdGraphPin* MapInput=nullptr;
        for (auto* P:Pin.GetOwningNode()->Pins)
            if (P->Direction==EGPD_Input && P->LinkedTo.Num() && P->PinType.PinSubCategoryObject==FNiagaraTypeDefinition::GetParameterMapDef().GetStruct()) MapInput=P;
        check(MapInput);
        for (auto* P:Custom->Pins)
        {
            if (P->Direction==EGPD_Input && P->PinName==TEXT("Map")) P->MakeLinkTo(MapInput->LinkedTo[0]);
            if (P->Direction==EGPD_Output && P->PinName==TEXT("CustomHLSLOutput")) P->MakeLinkTo(&Pin);
        }
    }
    if(!GridInputs)
    {
        Custom->ScriptUsage=ENiagaraScriptUsage::DynamicInput;
        FindFProperty<FStrProperty>(Custom->GetClass(),TEXT("CustomHlsl"))->SetPropertyValue_InContainer(Custom,Code);
        Custom->PostEditChange();return;
    }
    Custom->ScriptUsage=ENiagaraScriptUsage::Function;
    for (const FString DIName : {FString(TEXT("GridDI")),FString(TEXT("WaterDI")),FString(TEXT("VelocityDI"))})
    {
        const FNiagaraTypeDefinition Type(UNiagaraDataInterfaceGrid2DCollection::StaticClass());
        auto* Input=Custom->FindPin(FName(*DIName),EGPD_Input);
        if(!Input)
        {
            Custom->Signature.Inputs.Add(FNiagaraVariable(Type,FName(*DIName)));
            Input=Custom->CreatePin(EGPD_Input,UEdGraphSchema_Niagara::TypeDefinitionToPinType(Type),FName(*DIName));
            Custom->Pins.Remove(Input);
            const int32 AddIndex=Custom->Pins.IndexOfByPredicate([](const UEdGraphPin* P){return P->Direction==EGPD_Input && P->PinType.PinCategory==UEdGraphSchema_Niagara::PinCategoryMisc;});
            Custom->Pins.Insert(Input,AddIndex==INDEX_NONE?Custom->Pins.Num():AddIndex);
        }
        const FNiagaraVariable Extra(Type,FName(*(FString(TEXT("Module.B2F"))+DIName)));
        Link(Fn,Extra,DIName==TEXT("GridDI")?TEXT("Emitter.GridCollection"):(DIName==TEXT("WaterDI")?TEXT("Emitter.WaterGrid"):TEXT("Emitter.VelocityGrid")));
        auto& Read=Override(Fn,Extra);
        Input->BreakAllPinLinks(); Input->MakeLinkTo(Read.LinkedTo[0]);
    }
    const FString Hlsl=Code.Replace(TEXT("Emitter.GridCollection."),TEXT("GridDI.")).Replace(TEXT("Emitter.VelocityGrid."),TEXT("VelocityDI.")).Replace(TEXT("Emitter.WaterGrid.Sample"),TEXT("WaterDI.Sample")).Replace(TEXT("Emitter.WaterGrid.Set"),TEXT("WaterDI.Set")).Replace(TEXT("StackContext.WaterDepth"),TEXT("Emitter.WaterGrid.WaterDepth"));
    FindFProperty<FStrProperty>(Custom->GetClass(),TEXT("CustomHlsl"))->SetPropertyValue_InContainer(Custom,Hlsl);
    Custom->PostEditChange();
}

UNiagaraGraph* OwnedModule(UNiagaraNodeFunctionCall* Fn,UNiagaraSystem* System,const TCHAR* Name)
{
    if(Fn->FunctionScript->GetOuter()!=System)
    {
        Fn->FunctionScript=DuplicateObject<UNiagaraScript>(Fn->FunctionScript,System,Name);
        Fn->RefreshFromExternalChanges();
    }
    // Modules can pin an older version. Edit the graph actually selected by
    // this call; editing GetLatestSource silently misses versioned templates.
    return Fn->GetFunctionScriptSource()->NodeGraph;
}
void CoupleSecondary(UNiagaraNodeFunctionCall* Fn,UNiagaraSystem* System,bool Spray)
{
    const FString Name=Fn->GetFunctionName();
    if(Name.Contains(TEXT("SpawnParticle")))
    {
        auto* Graph=OwnedModule(Fn,System,Spray?TEXT("B2F_SpraySpawnParticle"):TEXT("B2F_FoamSpawnParticle"));
        for(UEdGraphNode* Node:Graph->Nodes)
            if(auto* Hlsl=Cast<UNiagaraNodeCustomHlsl>(Node))
            {
                auto* Property=FindFProperty<FStrProperty>(Hlsl->GetClass(),TEXT("CustomHlsl"));
                FString Code=Property->GetPropertyValue_InContainer(Hlsl);
                if(Spray && !Code.Contains(TEXT("B2F_LIP_LAUNCH")))
                {
                    Code=Code.Replace(TEXT("World.z = Height + LocalToWorldTranslation.z;"),TEXT("float LipHeight; WaterReader.SamplePreviousGridFloatValue<Attribute=\"LipHeight\">(Unit,LipHeight); World.z = LocalToWorldTranslation.z + LipHeight; // B2F_LIP_LAUNCH"));
                    Property->SetPropertyValue_InContainer(Hlsl,Code);Hlsl->PostEditChange();
                }
                if(Spray && !Code.Contains(TEXT("B2F_AIRBORNE_LAUNCH")))
                {
                    Code=Code.Replace(TEXT("Velocity += NormalVelocityMagnitude * TmpNormal;"),TEXT("TmpNormal = normalize(float3(TmpNormal.x, min(TmpNormal.y,-0.25), max(abs(TmpNormal.z),0.8))); Velocity += NormalVelocityMagnitude * TmpNormal; // B2F_AIRBORNE_LAUNCH"));
                    Code=Code.Replace(TEXT("World.z = LocalToWorldTranslation.z + LipHeight;"),TEXT("World.z = LocalToWorldTranslation.z + LipHeight + 20;"));
                    Property->SetPropertyValue_InContainer(Hlsl,Code);Hlsl->PostEditChange();
                }
                if(Code.Contains(TEXT("World = mul")) && !Code.Contains(TEXT("B2F_CELL_JITTER")))
                {
                    Code+=TEXT("\n// B2F_CELL_JITTER\n#if GPU_SIMULATION\nWorld.xy += RandomVelocity.xy * 31.25;\n#endif\n");
                    Property->SetPropertyValue_InContainer(Hlsl,Code);Hlsl->PostEditChange();
                }
            }
        Graph->NotifyGraphChanged();
    }
    if(Name.Contains(TEXT("EmissionPoints")))
    {
        auto* Root=OwnedModule(Fn,System,Spray?TEXT("B2F_SprayEmission"):TEXT("B2F_FoamEmission"));
        for(UEdGraphNode* N:Root->Nodes)
            if(auto* Child=Cast<UNiagaraNodeFunctionCall>(N);Child && Child->FunctionScript && Child->FunctionScript->GetName().Contains(TEXT("SampleSecondaryEmission")))
            {
                auto* Graph=OwnedModule(Child,System,Spray?TEXT("B2F_SpraySampleSecondaryEmission"):TEXT("B2F_FoamSampleSecondaryEmission"));
                for(UEdGraphNode* Node:Graph->Nodes)
                    if(auto* Hlsl=Cast<UNiagaraNodeCustomHlsl>(Node))
                    {
                        auto* Property=FindFProperty<FStrProperty>(Hlsl->GetClass(),TEXT("CustomHlsl"));
                        FString Code=Property->GetPropertyValue_InContainer(Hlsl);
                        if(!Code.Contains(TEXT("DepthDifference"))) continue;
                        const int Marker=Code.Find(TEXT("// B2F_SECONDARY_SOURCE"));
                        if(Marker!=INDEX_NONE) Code.LeftInline(Marker);
                        Code+=FString::Printf(TEXT("\n// B2F_SECONDARY_SOURCE\n#if GPU_SIMULATION\nfloat B2FDensity;\nWaterReader.SamplePreviousGridFloatValue<Attribute=\"%s\">(CurrUnit.xy,B2FDensity);\nCurvature=max(0.0,B2FDensity)*0.08; DepthDifference=0; Curl=0;\n#endif\n"),Spray?TEXT("CrestEmission"):TEXT("Breaking"));
                        Property->SetPropertyValue_InContainer(Hlsl,Code);Hlsl->PostEditChange();
                    }
                Graph->NotifyGraphChanged();
            }
        Root->NotifyGraphChanged();
    }
    if(Spray && Name.Contains(TEXT("UpdateParticles")))
    {
        auto* Graph=OwnedModule(Fn,System,TEXT("B2F_SprayUpdateParticles"));
        for(UEdGraphNode* Node:Graph->Nodes)
            if(auto* Hlsl=Cast<UNiagaraNodeCustomHlsl>(Node))
            {
                auto* Property=FindFProperty<FStrProperty>(Hlsl->GetClass(),TEXT("CustomHlsl"));
                Property->SetPropertyValue_InContainer(Hlsl,TEXT(R"HLSL(
OutAlive=Alive;
OutVelocity=Velocity+Gravity*SimDt;
OutPosition=Position+(Velocity+OutVelocity)*(.5*SimDt);
OutColor=float4(0,1,0,1);
#if GPU_SIMULATION
float lip;
WaterReader.SamplePreviousGridFloatValue<Attribute="LipHeight">(CurrUnit,lip);
// Airborne spray stays ballistic. Re-entry feeds the existing surface film;
// do not turn it into another stationary layer of rendered foam dots.
if(OutVelocity.z<0 && OutPosition.z<LocalToWorldTranslation.z+max(0,lip)) OutAlive=false;
#endif
)HLSL"));
                Hlsl->PostEditChange();
            }
        Graph->NotifyGraphChanged();
    }
    if(!Spray && Name.Contains(TEXT("UpdateParticles")))
    {
        auto* Graph=OwnedModule(Fn,System,TEXT("B2F_FoamUpdateParticles"));
        for(UEdGraphNode* Node:Graph->Nodes)
            if(auto* Hlsl=Cast<UNiagaraNodeCustomHlsl>(Node))
            {
                auto* Property=FindFProperty<FStrProperty>(Hlsl->GetClass(),TEXT("CustomHlsl"));
                FString Code=Property->GetPropertyValue_InContainer(Hlsl);
                Code=Code.Replace(TEXT("if (length(OutVelocity) < eps)"),TEXT("if (false) // stationary foam decays by lifetime"));
                const int Marker=Code.Find(TEXT("// B2F_FLOW_TRANSPORT"));
                if(Marker!=INDEX_NONE) Code.LeftInline(Marker);
                Code+=TEXT(R"(
// B2F_FLOW_TRANSPORT
#if GPU_SIMULATION
float fx,fy;
WaterReader.SamplePreviousGridFloatValue<Attribute="FoamFlowX">(CurrUnit,fx);
WaterReader.SamplePreviousGridFloatValue<Attribute="FoamFlowY">(CurrUnit,fy);
OutVelocity=float3(fx,fy,0);
OutPosition=Position+OutVelocity*SimDt;
OutPosition.z=Height;
OutColor=float4(1,0,0,1);
#endif
)");
                Property->SetPropertyValue_InContainer(Hlsl,Code);Hlsl->PostEditChange();
            }
        Graph->NotifyGraphChanged();
    }
}

const FString Coordinates=TEXT(R"(
int ix,iy,nx,ny;
Emitter.GridCollection.ExecutionIndexToGridIndex(ix,iy);
Emitter.GridCollection.GetNumCells(nx,ny);
float2 uv=(float2(ix,iy)+0.5)/float2(nx,ny);
float2 p=User.SurfOrigin.xy+(uv-0.5)*User.WorldGridSize;
float shore=10000+520*sin(p.x*.00030+1.7)+300*sin(p.x*.00105+4.2)
 +160*sin(p.x*.0024+.6)+85*sin(p.x*.0056+2.3)+45*sin(p.x*.013+5.1);
float offshore=p.y-shore;
float bed=clamp(-0.04*offshore,-420.0,160.0);
)");

void Assignment(UNiagaraNodeOutput* Out,const TCHAR* Label,const TCHAR* Attribute,const FString& Code,int32 Index=INDEX_NONE)
{
    auto* Graph=Out->GetGraph(); UNiagaraNodeFunctionCall* Fn=nullptr;
    for (UEdGraphNode* N:Graph->Nodes)
        if (N->NodeComment==Label) Fn=Cast<UNiagaraNodeFunctionCall>(N);
    if (!Fn)
    {
        Fn=FNiagaraStackGraphUtilities::AddParameterModuleToStack({FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(),Attribute)},*Out,Index,{TEXT("0")});
        Fn->NodeComment=Label;
    }
    CastChecked<UNiagaraNodeAssignment>(Fn)->SetAssignmentTarget(0,FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(),Attribute));
    Fn->RefreshFromExternalChanges();
    Expression(Fn,FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(),FName(*(FString(TEXT("Module."))+Attribute))),Code);
}

bool Configure(UNiagaraSystem* System)
{
    FString Profile;
    check(FFileHelper::LoadFileToString(Profile,*(FPaths::ProjectDir()/TEXT("Tools/surf_profile.hlsl"))));
    // The shallow-water template integrates 1/60 s per tick. Substep the
    // complete system so water, foam and spray keep the same physical clock.
    FindFProperty<FBoolProperty>(System->GetClass(),TEXT("bFixedTickDelta"))->SetPropertyValue_InContainer(System,true);
    FindFProperty<FFloatProperty>(System->GetClass(),TEXT("FixedTickDeltaTime"))->SetPropertyValue_InContainer(System,1.f/60.f);
    auto& Params=System->GetExposedParameters();
    auto Add=[&](FNiagaraVariable V){if(!Params.FindParameterOffset(V)) Params.AddParameter(V);};
    FNiagaraVariable Origin(FNiagaraTypeDefinition::GetVec3Def(),TEXT("User.SurfOrigin"));
    Origin.SetValue(FVector3f(0,13000,-50)); Add(Origin);
    FNiagaraVariable WaveTime(FNiagaraTypeDefinition::GetFloatDef(),TEXT("User.SurfTime"));
    WaveTime.SetValue(0.f); Add(WaveTime);
    FNiagaraVariable FrameDelta(FNiagaraTypeDefinition::GetFloatDef(),TEXT("User.SurfDelta"));
    FrameDelta.SetValue(1.f/60.f); Add(FrameDelta);
    FNiagaraVariable Strength(FNiagaraTypeDefinition::GetFloatDef(),TEXT("User.BreakStrength"));
    Strength.SetValue(1.f); Add(Strength);
    FNiagaraVariable Resolution(FNiagaraTypeDefinition::GetVec2Def(),TEXT("User.SurfResolution"));
    Resolution.SetValue(FVector2f(384,192)); Add(Resolution);
    FNiagaraVariable CellSize(FNiagaraTypeDefinition::GetFloatDef(),TEXT("User.SurfCellSize"));
    CellSize.SetValue(62.5f); Add(CellSize);
    Params.RemoveParameter(FNiagaraVariable(FNiagaraTypeDefinition(UTextureRenderTarget2D::StaticClass()),TEXT("User.SurfRenderTarget")));
    Add(FNiagaraVariable(FNiagaraTypeDefinition::GetUTextureRenderTargetDef(),TEXT("User.SurfRenderTarget")));
    bool HasSpray=false;
    for(const auto& H:System->GetEmitterHandles()) HasSpray |= H.GetName()==TEXT("FoamSpray");
    if(!HasSpray)
    {
        const auto Handles=System->GetEmitterHandles();
        for(const auto& H:Handles)
            if(H.GetName()==TEXT("FoamWhitewater")) { System->DuplicateEmitterHandle(H,TEXT("FoamSpray")); break; }
    }
    for (const auto& H:System->GetEmitterHandles())
    {
        auto* Data=H.GetEmitterData();
        auto* Source=Data?Cast<UNiagaraScriptSource>(Data->GraphSource):nullptr;
        if(!Source) continue;
        auto Nodes=Source->NodeGraph->Nodes;
        const bool Foam=H.GetName().ToString().Contains(TEXT("Foam"));
        const bool Spray=H.GetName()==TEXT("FoamSpray");
        // The ocean is rendered once by its Gerstner mesh. The shallow-water
        // grid drives secondary transport; its template surface must not sit
        // over that ocean as a second competing sheet of water.
        for(auto* Renderer:Data->GetRenderers()) Renderer->SetIsEnabled(Spray);
        if(Foam)
            for(auto* Renderer:Data->GetRenderers())
                if(auto* Sprite=Cast<UNiagaraSpriteRendererProperties>(Renderer))
                    Sprite->FacingMode=Spray?ENiagaraSpriteFacingMode::FaceCamera:ENiagaraSpriteFacingMode::CustomFacingVector;
        if(Foam && !Spray)
        {
            bool Facing=false;
            for(UEdGraphNode* N:Nodes) Facing |= N->NodeComment==TEXT("B2F_SurfaceFacing");
            if(!Facing)
                for(UEdGraphNode* N:Nodes)
                    if(auto* Out=Cast<UNiagaraNodeOutput>(N);Out && Out->GetUsage()==ENiagaraScriptUsage::ParticleSpawnScript)
                    {
                        auto* Fn=FNiagaraStackGraphUtilities::AddParameterModuleToStack({FNiagaraVariable(FNiagaraTypeDefinition::GetVec3Def(),TEXT("Particles.SpriteFacing"))},*Out,INDEX_NONE,{TEXT("0.0,0.0,1.0")});
                        Fn->NodeComment=TEXT("B2F_SurfaceFacing");
                    }
        }
        if(Foam)
        {
            UNiagaraNodeFunctionCall* Random=nullptr;
            for(UEdGraphNode* N:Nodes) if(N->NodeComment==TEXT("B2F_MaterialRandom")) Random=Cast<UNiagaraNodeFunctionCall>(N);
            if(!Random)
                for(UEdGraphNode* N:Nodes)
                    if(auto* Out=Cast<UNiagaraNodeOutput>(N);Out && Out->GetUsage()==ENiagaraScriptUsage::ParticleSpawnScript)
                    {
                        Random=FNiagaraStackGraphUtilities::AddParameterModuleToStack({FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(),TEXT("Particles.MaterialRandom"))},*Out,INDEX_NONE,{TEXT("0")});
                        Random->NodeComment=TEXT("B2F_MaterialRandom");
                    }
            if(Random) Expression(Random,FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(),TEXT("Module.Particles.MaterialRandom")),TEXT("frac(sin(float(Particles.UniqueID)*12.9898+17.17)*43758.5453)"),false);
        }
        for(auto* Stage:Data->GetSimulationStages())
            for(const TCHAR* Key:{TEXT("IterationSource"),TEXT("DataInterface"),TEXT("NumIterations"),TEXT("ExecuteBehavior"),TEXT("bEnabled")})
                if(auto* Prop=FindFProperty<FProperty>(Stage->GetClass(),Key))
                {FString S;Prop->ExportText_InContainer(0,S,Stage,Stage,Stage,PPF_None);UE_LOG(LogTemp,Display,TEXT("[FluidStage] %s %s %s=%s"),*H.GetName().ToString(),*Stage->SimulationStageName.ToString(),Key,*S);}
        for (UEdGraphNode* Node:Nodes)
        {
            if(auto* Input=Cast<UNiagaraNodeInput>(Node))
            {
                auto* DI=FindFProperty<FObjectPropertyBase>(Input->GetClass(),TEXT("DataInterface"))->GetObjectPropertyValue_InContainer(Input);
                if(auto* RT=Cast<UNiagaraDataInterfaceRenderTarget2D>(DI);RT && Input->Input.GetName().ToString().Contains(TEXT("SimGridRT")))
                    RT->RenderTargetUserParameter.Parameter=FNiagaraVariable(FNiagaraTypeDefinition::GetUTextureRenderTargetDef(),TEXT("User.SurfRenderTarget"));
                if(DI && DI->GetClass()->GetName()==TEXT("NiagaraDataInterfaceSimpleCounter"))
                {
                    auto* Sync=FindFProperty<FEnumProperty>(DI->GetClass(),TEXT("GpuSyncMode"));
                    auto* Ptr=Sync->ContainerPtrToValuePtr<void>(DI);
                    UE_LOG(LogTemp,Display,TEXT("[FluidCounter] %s sync=%lld"),*Input->Input.GetName().ToString(),Sync->GetUnderlyingProperty()->GetSignedIntPropertyValue(Ptr));
                    Sync->GetUnderlyingProperty()->SetIntPropertyValue(Ptr,uint64(ENiagaraGpuSyncMode::SyncBoth));
                }
            }
            auto* Fn=Cast<UNiagaraNodeFunctionCall>(Node); if(!Fn) continue;
            if(Foam && Fn->FunctionScript) CoupleSecondary(Fn,System,Spray);
            TArray<FNiagaraVariable> Inputs; TSet<FNiagaraVariable> Hidden; FCompileConstantResolver Resolver;
            FNiagaraStackGraphUtilities::GetStackFunctionInputs(*Fn,Inputs,Hidden,Resolver,FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly,false);
            const FString Name=Fn->GetFunctionName();
            for(const auto& V:Inputs)
            {
                const FString N=V.GetName().ToString();
                if(!Foam && N==TEXT("Module.Emitter.SimGridRT"))
                {
                    // This assignment owns the live RT, not the disconnected
                    // graph input default. Bind the actual emitter interface.
                    auto& Pin=Override(Fn,V); Pin.BreakAllPinLinks();
                    UNiagaraDataInterface* NewDI=nullptr;
                    FNiagaraStackGraphUtilities::SetDataInterfaceValueForFunctionInput(Pin,UNiagaraDataInterfaceRenderTarget2D::StaticClass(),TEXT("B2F_FoamFieldRT"),NewDI);
                    CastChecked<UNiagaraDataInterfaceRenderTarget2D>(NewDI)->RenderTargetUserParameter.Parameter=FNiagaraVariable(FNiagaraTypeDefinition::GetUTextureRenderTargetDef(),TEXT("User.SurfRenderTarget"));
                }
                if(!Foam && Name==TEXT("Grid2D_Gas_SetRTValues001"))
                {
                    if(N==TEXT("Module.Blue")) Link(Fn,V,TEXT("Emitter.WaterGrid.Foam"));
                    if(N==TEXT("Module.Alpha")) Link(Fn,V,TEXT("Emitter.WaterGrid.FreshFoam"));
                    if(N==TEXT("Module.Red")) Link(Fn,V,TEXT("Emitter.WaterGrid.FoamCoordX"));
                    if(N==TEXT("Module.Green")) Link(Fn,V,TEXT("Emitter.WaterGrid.FoamCoordY"));
                }
                if(Foam && N==TEXT("Module.SimRes")) Link(Fn,V,TEXT("User.SurfResolution"));
                if(Foam && N==TEXT("Module.dx")) Link(Fn,V,TEXT("User.SurfCellSize"));
                if(Foam && N==TEXT("Module.SimDt")) Link(Fn,V,TEXT("Engine.DeltaTime"));
                if(Foam && Name==TEXT("ScratchModule_06") && N==TEXT("Module.Extents")) Link(Fn,V,TEXT("User.WorldGridSize"));
                if(Foam && N==TEXT("Module.Emitter.MaxSecondaryParticlesPerFrame")) Value(Fn,V,Spray?TEXT("256"):TEXT("768"));
                if(Foam && N==TEXT("Module.Lifetime") && !Name.Contains(TEXT("ParticleState"))) Expression(Fn,V,Spray?TEXT("1.0+frac(sin(float(Particles.UniqueID)*4.17)*15371.37)"):TEXT("2.8+3.2*frac(sin(float(Particles.UniqueID)*4.17)*15371.37)"),false);
                if(Foam && N==TEXT("Module.SpriteSize")) Value(Fn,V,Spray?TEXT("(X=22,Y=22)"):TEXT("(X=65,Y=65)"));
                if(Foam && N==TEXT("Module.ParticleCullTolerance")) Value(Fn,V,TEXT("2.0"));
                if(Foam && N==TEXT("Module.Gravity") && V.GetType()==FNiagaraTypeDefinition::GetVec3Def()) Value(Fn,V,TEXT("(X=0,Y=0,Z=-980)"));
                if(Foam && N==TEXT("Module.FoamSnapTolerance")) Value(Fn,V,Spray?TEXT("0.04"):TEXT("1.0"));
                if(Foam && Name.Contains(TEXT("SpawnParticle")))
                {
                    if(N==TEXT("Module.FluidVelocityMagnitude")) Value(Fn,V,TEXT("1.0"));
                    if(N==TEXT("Module.NormalVelocityMagnitude")) Value(Fn,V,Spray?TEXT("560.0"):TEXT("0.0"));
                    if(N==TEXT("Module.RandomVelocityMagnitude")) Value(Fn,V,Spray?TEXT("75.0"):TEXT("0.0"));
                    if(N==TEXT("Module.OffsetPositionByVelocity")) Value(Fn,V,Spray?TEXT("0.04"):TEXT("0.0"));
                }
                if(Foam && N==TEXT("Module.WorldGridExtents")) Link(Fn,V,TEXT("User.WorldGridSize"));
                if(Foam && N==TEXT("Module.Emitter.DeltaTime")) Link(Fn,V,TEXT("Engine.DeltaTime"));
                if(Foam && N==TEXT("Module.Emitter.UnitToWorld")) Link(Fn,V,TEXT("ShallowWaterEmitter.Grid2D_CreateUnitToWorldTransform.UnitToWorld"));
                if(Foam && N==TEXT("Module.Emitter.WorldToUnit")) Link(Fn,V,TEXT("ShallowWaterEmitter.Grid2D_CreateUnitToWorldTransform.WorldToUnit"));
                if(Foam && Name.Contains(TEXT("EmissionPoints")))
                {
                    if(N==TEXT("Module.SampleFromGrid")) Value(Fn,V,TEXT("true"));
                    if(N==TEXT("Module.CurvatureEmissionMult")) Value(Fn,V,TEXT("1.0"));
                    if(N==TEXT("Module.CurvatureEmissionRange")) Value(Fn,V,TEXT("(X=0.005,Y=0.08)"));
                    if(N==TEXT("Module.DepthDifferenceEmissionMult")) Value(Fn,V,TEXT("0.0"));
                    if(N==TEXT("Module.DepthDifferenceEmissionRange")) Value(Fn,V,TEXT("(X=3.0,Y=30.0)"));
                    if(N==TEXT("Module.RestrictEmissionDepthRange")) Value(Fn,V,TEXT("(X=1.0,Y=8.0)"));
                    if(N==TEXT("Module.RestrictEmissionSpeedRange")) Value(Fn,V,TEXT("(X=-1.0,Y=0.0)"));
                    if(N==TEXT("Module.EmissionMult")) Value(Fn,V,Spray?TEXT("0.24"):TEXT("0.22"));
                }
            }
        }
        if(!Foam)
            for(auto* Stage:Data->GetSimulationStages())
                for(UEdGraphNode* Node:Nodes)
                {
                    auto* Out=Cast<UNiagaraNodeOutput>(Node);
                    if(!Out || Out->GetUsageId()!=Stage->Script->GetUsageId()) continue;
                    const FString StageName=Stage->SimulationStageName.ToString();
                    UE_LOG(LogTemp,Display,TEXT("[FluidGraph] stage %s"),*StageName);
                    if(StageName==TEXT("Init"))
                    {
                        Assignment(Out,TEXT("B2F_InitBed"),TEXT("StackContext.BottomContour"),Coordinates+TEXT("CustomHLSLOutput=bed;"));
                        Assignment(Out,TEXT("B2F_InitDepth"),TEXT("Transient.B2FInitDepth"),Coordinates+TEXT("Emitter.WaterGrid.SetFloatValue<Attribute=\"WaterDepth\">(ix,iy,max(0.0,-bed)); CustomHLSLOutput=0;"));
                        Assignment(Out,TEXT("B2F_InitHeight"),TEXT("Transient.B2FInitHeight"),Coordinates+TEXT("Emitter.WaterGrid.SetFloatValue<Attribute=\"WaterHeight\">(ix,iy,max(0.0,bed)); CustomHLSLOutput=0;"));
                    }
                    if(StageName==TEXT("Pre Sim"))
                        Assignment(Out,TEXT("B2F_ShoreBed"),TEXT("StackContext.BottomContour"),Coordinates+TEXT("CustomHLSLOutput=bed;"));
                    if(StageName==TEXT("Post Sim"))
                        Assignment(Out,TEXT("B2F_AdvectFoam"),TEXT("StackContext.Foam"),Coordinates+Profile+TEXT(R"(
float2 velocity, vl,vr,vb,vt;
float2 du=1.0/float2(nx,ny);
Emitter.VelocityGrid.SamplePreviousGridVector2DValue<Attribute="Velocity">(uv,velocity);
Emitter.VelocityGrid.SamplePreviousGridVector2DValue<Attribute="Velocity">(uv-float2(du.x,0),vl);
Emitter.VelocityGrid.SamplePreviousGridVector2DValue<Attribute="Velocity">(uv+float2(du.x,0),vr);
Emitter.VelocityGrid.SamplePreviousGridVector2DValue<Attribute="Velocity">(uv-float2(0,du.y),vb);
Emitter.VelocityGrid.SamplePreviousGridVector2DValue<Attribute="Velocity">(uv+float2(0,du.y),vt);
float2 cell=User.WorldGridSize/float2(nx,ny);
float spin=(vr.y-vl.y)/(2*cell.x)-(vt.x-vb.x)/(2*cell.y);
float compression=max(0.0,-(vr.x-vl.x)/(2*cell.x)-(vt.y-vb.y)/(2*cell.y));
float source=0,carrier=0,crestCarrier=0,lipHeight=0,freshCrest=0,swashCoverage=0,swashFoam=0,swashMotion=0;
for(int wave=0;wave<3;++wave)
{
    float3 lip=Surf.Sample(p.x,User.SurfTime,float(wave),.82,User.BreakStrength);
    float3 runup=Surf.Runup(p.x,User.SurfTime,float(wave));
    float runDistance=offshore-runup.x;
    float wash=smoothstep(-45,65,runDistance)*(1-smoothstep(1200,1450,runDistance))*runup.y;
    swashCoverage=max(swashCoverage,wash);
    swashFoam=max(swashFoam,wash*(.35+.35*exp(-pow((runDistance-90)/130,2)))*lerp(1,.25,smoothstep(.32,.85,runup.z)));
    float3 previousRunup=Surf.Runup(p.x,User.SurfTime-.05,float(wave));
    swashMotion+=wash*(runup.x-previousRunup.x)/.05;

    float distance=offshore-lip.x;
    float width=85+User.SurfDelta*320;
    float front=exp(-pow((distance-User.SurfDelta*320)/width,2))*85/width;
    float wake=exp(-pow((distance-120)/380.0,2))*lip.z;
    carrier=max(carrier,wake);
    crestCarrier=max(crestCarrier,front*lip.z);
    float lipBand=exp(-pow(distance/110.0,2));
    freshCrest=max(freshCrest,lipBand*lip.z);
    lipHeight=max(lipHeight,max(0.0,lip.y)*lipBand);
    float turbulent=saturate(abs(spin)*.45+compression*.25);
    source=max(source,lip.z*(front*.7+wake*turbulent));
}
// Near the moving breaker entrained water travels shoreward with the crest.
// Away from it, particles and density use the solver's rotational velocity.
float2 flow=lerp(clamp(velocity,-1100,1100),float2(clamp(velocity.x,-500,500),-lerp(240,600,saturate(crestCarrier))),saturate(carrier));
float wet=smoothstep(0,55,offshore);
flow*=wet;
wet=max(wet,swashCoverage);
flow.y=lerp(flow.y,clamp(swashMotion,-1000,220),saturate(swashCoverage));
source=max(source,swashFoam);
float2 previousUV=clamp(uv-flow*User.SurfDelta/User.WorldGridSize,du*.5,1-du*.5);
float previousFoam;
Emitter.WaterGrid.SamplePreviousGridFloatValue<Attribute="Foam">(previousUV,previousFoam);
Emitter.WaterGrid.SetFloatValue<Attribute="FoamFlowX">(ix,iy,flow.x);
Emitter.WaterGrid.SetFloatValue<Attribute="FoamFlowY">(ix,iy,flow.y);
Emitter.WaterGrid.SetFloatValue<Attribute="Vorticity">(ix,iy,spin);
Emitter.WaterGrid.SetFloatValue<Attribute="Breaking">(ix,iy,saturate(source)*wet);
Emitter.WaterGrid.SetFloatValue<Attribute="CrestEmission">(ix,iy,saturate(freshCrest)*wet);
Emitter.WaterGrid.SetFloatValue<Attribute="LipHeight">(ix,iy,lipHeight);
float previousFresh;
Emitter.WaterGrid.SamplePreviousGridFloatValue<Attribute="FreshFoam">(previousUV,previousFresh);
Emitter.WaterGrid.FreshFoam=max(previousFresh*exp(-User.SurfDelta/.55),saturate(max(freshCrest,swashFoam*.25)))*wet;
float coordX,coordY;
Emitter.WaterGrid.SamplePreviousGridFloatValue<Attribute="FoamCoordX">(previousUV,coordX);
Emitter.WaterGrid.SamplePreviousGridFloatValue<Attribute="FoamCoordY">(previousUV,coordY);
float2 coords=lerp((p-User.SurfOrigin.xy)*.01,float2(coordX,coordY),smoothstep(.002,.025,previousFoam));
// Foam microstructure renews as bubbles merge and burst. Relax material
// strain gradually, preventing permanently collapsed coordinates/long stripes.
coords=lerp(coords,(p-User.SurfOrigin.xy)*.01,1-exp(-User.SurfDelta/.7));
Emitter.WaterGrid.FoamCoordX=coords.x;
Emitter.WaterGrid.FoamCoordY=coords.y;
float fl,fr,fb,ft;
Emitter.WaterGrid.SamplePreviousGridFloatValue<Attribute="Foam">(previousUV-float2(du.x,0),fl);
Emitter.WaterGrid.SamplePreviousGridFloatValue<Attribute="Foam">(previousUV+float2(du.x,0),fr);
Emitter.WaterGrid.SamplePreviousGridFloatValue<Attribute="Foam">(previousUV-float2(0,du.y),fb);
Emitter.WaterGrid.SamplePreviousGridFloatValue<Attribute="Foam">(previousUV+float2(0,du.y),ft);
// Conservative concentration under expansion/compression, with limited mixing
// between adjacent water parcels: connected trails rather than isolated stamps.
float divergence=(vr.x-vl.x)/(2*cell.x)+(vt.y-vb.y)/(2*cell.y);
float mixed=lerp(previousFoam,(fl+fr+fb+ft)*.25,min(.24,User.SurfDelta*9));
float retained=mixed*exp(-User.SurfDelta*(.45+clamp(divergence,-.16,1.5)));
CustomHLSLOutput=saturate(max(retained+source*User.SurfDelta*1.6,max(freshCrest*.85,swashFoam*.42)))*wet;
)"),0);
                    if(StageName==TEXT("Update Depth"))
                    {
                        Assignment(Out,TEXT("B2F_WavePaddle"),TEXT("StackContext.WaterDepth"),Coordinates+TEXT(R"(
float depth=StackContext.WaterDepth;
float incoming=0;
for(int wave=0;wave<3;++wave)
{
    float front=6100-fmod(User.SurfTime*640+wave*2200+160*sin(p.x*.0005),6600);
    float d=offshore-front;
    incoming+=User.BreakStrength*(90*exp(-pow(d/330,2))-24*exp(-pow((d-600)/500,2)));
}
float paddle=exp(-pow((offshore-4400)/650,2));
float blend=(1-exp(-Emitter.SimDt*2.5))*paddle;
CustomHLSLOutput=max(0.0,lerp(depth,max(0.0,incoming-bed),blend));
)"));
                        Assignment(Out,TEXT("B2F_WaveHeight"),TEXT("StackContext.WaterHeight"),Coordinates+TEXT("CustomHLSLOutput=bed+StackContext.WaterDepth;"));
                    }
                }
        Source->NodeGraph->NotifyGraphChanged();
    }
    ConnectEmitterCalls(System);
    return true;
}
}
