#include "Born2FlapNiagaraBuilder.h"

#include "UObject/Package.h"
#include "UObject/SavePackage.h"
#include "Misc/PackageName.h"
#include "AssetRegistry/AssetRegistryModule.h"

#include "NiagaraSystem.h"
#include "NiagaraEmitter.h"
#include "NiagaraScript.h"
#include "NiagaraScriptSource.h"
#include "NiagaraNodeFunctionCall.h"
#include "NiagaraNodeOutput.h"
#include "NiagaraNodeAssignment.h"
#include "NiagaraEmitterFactoryNew.h"
#include "NiagaraSystemFactoryNew.h"
#include "NiagaraEditorUtilities.h"
#include "NiagaraCommon.h"
#include "NiagaraConstants.h"
#include "NiagaraParameterMapHistory.h"
#include "NiagaraSpriteRendererProperties.h"
#include "Materials/MaterialInterface.h"
#include "ViewModels/Stack/NiagaraStackGraphUtilities.h"
#include "ViewModels/Stack/NiagaraParameterHandle.h"

#define LOCTEXT_NAMESPACE "Born2FlapNiagaraBuilder"

namespace
{
    UNiagaraNodeFunctionCall* AddModule(const TCHAR* AssetPath, UNiagaraNodeOutput& Out)
    {
        FSoftObjectPath Path(AssetPath);
        UObject* Obj = Path.TryLoad();
        UNiagaraScript* Script = Cast<UNiagaraScript>(Obj);
        if (!Script)
        {
            UE_LOG(LogTemp, Error, TEXT("[NiagaraBuilder] Missing module: %s"), AssetPath);
            return nullptr;
        }
        UNiagaraNodeFunctionCall* Node = FNiagaraStackGraphUtilities::AddScriptModuleToStack(
            Script, Out, INDEX_NONE, FString(), Script->GetExposedVersion().VersionGuid);
        UE_LOG(LogTemp, Display, TEXT("[NiagaraBuilder] + module %s -> %s"),
            AssetPath, Node ? *Node->GetFunctionName() : TEXT("FAILED"));
        return Node;
    }

    FName BareInputName(FName In)
    {
        FString S = In.ToString();
        int32 Dot = INDEX_NONE;
        if (S.FindLastChar(TEXT('.'), Dot)) { S = S.RightChop(Dot + 1); }
        return FName(*S);
    }

    void GetInputs(UNiagaraNodeFunctionCall& Node, TArray<FNiagaraVariable>& OutVars)
    {
        TSet<FNiagaraVariable> Hidden;
        FCompileConstantResolver Resolver;
        FNiagaraStackGraphUtilities::GetStackFunctionInputs(Node, OutVars, Hidden, Resolver,
            FNiagaraStackGraphUtilities::ENiagaraGetStackFunctionInputPinsOptions::ModuleInputsOnly, /*bIgnoreDisabled=*/false);
    }

    void LogStackInputs(UNiagaraNodeFunctionCall& Node, const FString& Label)
    {
        TArray<FNiagaraVariable> Vars;
        GetInputs(Node, Vars);
        for (const FNiagaraVariable& V : Vars)
        {
            UE_LOG(LogTemp, Display, TEXT("[NiagaraBuilder]   %s input: %s (%s)"),
                *Label, *V.GetName().ToString(), *V.GetType().GetName());
        }
    }

    // Exact-first discovery of a module input by bare name.
    bool DiscoverInput(UNiagaraNodeFunctionCall& Node, const TArray<FString>& Candidates,
        FName& OutName, FString& OutTypeName)
    {
        TArray<FNiagaraVariable> Vars;
        GetInputs(Node, Vars);

        for (const FNiagaraVariable& V : Vars)
        {
            FString Bare = BareInputName(V.GetName()).ToString();
            for (const FString& C : Candidates)
            {
                if (Bare.Equals(C, ESearchCase::IgnoreCase))
                {
                    OutName = BareInputName(V.GetName());
                    OutTypeName = V.GetType().GetName();
                    return true;
                }
            }
        }
        for (const FNiagaraVariable& V : Vars)
        {
            FString Bare = BareInputName(V.GetName()).ToString();
            for (const FString& C : Candidates)
            {
                if (Bare.Contains(C, ESearchCase::IgnoreCase))
                {
                    OutName = BareInputName(V.GetName());
                    OutTypeName = V.GetType().GetName();
                    return true;
                }
            }
        }
        return false;
    }

    template<typename T>
    void SetParam(const FString& EmitterName, UNiagaraScript& Script, UNiagaraNodeFunctionCall& Node,
        FName InputName, FNiagaraTypeDefinition Type, const T& Value)
    {
        FNiagaraParameterHandle H = FNiagaraParameterHandle::CreateModuleParameterHandle(InputName);
        FNiagaraParameterHandle Aliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(H, &Node);
        FNiagaraVariable InVar(Type, Aliased.GetParameterHandleString());
        FNiagaraVariable RIP = FNiagaraUtilities::ConvertVariableToRapidIterationConstantName(
            InVar, *EmitterName, Script.GetUsage());
        RIP.SetValue(Value);
        const bool bAddIfMissing = true;
        Script.RapidIterationParameters.SetParameterData(RIP.GetData(), RIP, bAddIfMissing);
    }

    template<typename T>
    bool SetMatched(const FString& EmitterName, UNiagaraScript& Script, UNiagaraNodeFunctionCall& Node,
        const TArray<FString>& Candidates, FNiagaraTypeDefinition Type, const T& Value, const FString& Label)
    {
        FName Name;
        FString TypeName;
        if (!DiscoverInput(Node, Candidates, Name, TypeName))
        {
            UE_LOG(LogTemp, Warning, TEXT("[NiagaraBuilder] %s: no input matched candidates"), *Label);
            return false;
        }
        SetParam(EmitterName, Script, Node, Name, Type, Value);
        UE_LOG(LogTemp, Display, TEXT("[NiagaraBuilder] %s: set %s (type=%s)"), *Label, *Name.ToString(), *TypeName);
        return true;
    }

    UNiagaraNodeOutput* OutputNode(UNiagaraScript& Script)
    {
        return FNiagaraEditorUtilities::GetScriptOutputNode(Script);
    }

    // Per-emitter spec: every field one emitter needs. FBuildSpec carries the
    // main emitter inline (flat fields, legacy call sites unchanged) plus a
    // list of extra emitter specs for multi-emitter systems (e.g. a rock-hit
    // system that throws BOTH a teal water column AND a white foam cloud).
    struct FEmitterSpec
    {
        float SpawnRate = 1000.0f;
        FVector3f Velocity = FVector3f(0, 0, -500.0f);
        bool bBox = true;
        FVector3f BoxSize = FVector3f(2000, 2000, 1400);
        FVector3f BoxOffset = FVector3f(0, 0, 800);
        float SphereRadius = 500.0f;
        bool bGravity = false;
        FVector3f Gravity = FVector3f(0, 0, -980.0f);
        bool bDrag = false;
        float Drag = 0.0f;
        bool bCurlNoise = false;
        float NoiseStrength = 400.0f;
        // Soft radial sprite (M_SoftSprite) samples Particles.Color, so teal
        // droplets and white foam puffs stay tinted without a hard square edge.
        FString SpriteMaterialPath = TEXT("/Game/Weather/M_SoftSprite");
        float SpriteSize = 12.0f;
        float SpriteSizeY = -1.0f;
        float Lifetime = 5.0f;
        bool bGPU = false;
        bool bBurst = false;
        bool bConeVelocity = false;
        FVector3f ConeDirection = FVector3f(0, 0, 1);
        float ConeAngle = 45.0f;
        float ConeSpeed = 500.0f;
        bool bLocalSpace = false;
        // Link a second spawn AddVelocity to User.Wind (the live atmospheric wind
        // set per-tick by ABorn2FlapWeather) so precipitation drifts with wind.
        bool bWind = false;
        // Align the sprite's up-axis to Particles.Velocity so rain streaks slant
        // with the live wind (down + drift) instead of drawing as vertical
        // billboards that ignore the horizontal wind component.
        bool bVelocityAligned = false;
        // Particle tint (Particles.Color via the Color module). The soft sprite
        // material multiplies particle colour, so teal droplets and white foam
        // puffs need no per-system materials.
        FLinearColor ParticleColor = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);
        bool bSetColor = false;
    };

    struct FBuildSpec
    {
        FString AssetName;
        float SpawnRate = 1000.0f;
        FVector3f Velocity = FVector3f(0, 0, -500.0f);
        bool bBox = true;
        FVector3f BoxSize = FVector3f(2000, 2000, 1400);
        FVector3f BoxOffset = FVector3f(0, 0, 800);
        float SphereRadius = 500.0f;
        bool bGravity = false;
        FVector3f Gravity = FVector3f(0, 0, -980.0f);
        bool bDrag = false;
        float Drag = 0.0f;
        bool bCurlNoise = false;
        float NoiseStrength = 400.0f;
        // DefaultSpriteMaterial is additive with a constant opacity — additive
        // ignores alpha, so it draws every quad as a hard bright square (the
        // "square patches / heat shimmer" look). M_SoftSprite is a translucent
        // radial-alpha dot that fades to transparent at the quad border.
        FString SpriteMaterialPath = TEXT("/Game/Weather/M_SoftSprite");
        float SpriteSize = 12.0f;
        float SpriteSizeY = -1.0f;
        float Lifetime = 5.0f;
        // GPU sprite simulation: tens of thousands of fine grains on the GPU
        // (the ISM approach caps at ~640 CPU transforms, which is what reads as
        // "confetti balls"). GPU + soft depth-fade = pixel-level sand.
        bool bGPU = false;
        // One-shot burst (landing / wing-touch) instead of a continuous spawn.
        bool bBurst = false;
        // Cone ejection (outward-upward projectile spray) instead of a single
        // fixed velocity vector.
        bool bConeVelocity = false;
        FVector3f ConeDirection = FVector3f(0, 0, 1);
        float ConeAngle = 45.0f;
        float ConeSpeed = 500.0f;
        // Local-space simulation: the baked velocity becomes relative to the
        // emitter's transform, so rotating the component rotates the drift. Used
        // by NS_DuneGust so its rolling cloud follows the live wind direction.
        bool bLocalSpace = false;
        // Link a second spawn AddVelocity to User.Wind so rain/snow drift with the
        // live atmospheric wind (horizontal cm/s, set per-tick by ABorn2FlapWeather).
        bool bWind = false;
        // Align the sprite's up-axis to Particles.Velocity so rain streaks slant
        // with the live wind (down + drift) instead of drawing as vertical
        // billboards that ignore the horizontal wind component.
        bool bVelocityAligned = false;
        // Main-emitter particle tint (water-coloured spray etc.).
        FLinearColor ParticleColor = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);
        bool bSetColor = false;
        // Additional emitters for multi-emitter systems (e.g. rock-hit spray).
        TArray<FEmitterSpec> ExtraEmitters;
    };

    // Build one emitter from a spec. Shared by the main-emitter path and the
    // multi-emitter extras; NameBase + NameSuffix must be unique per system.
    UNiagaraEmitter* BuildEmitter(const FEmitterSpec& S, const FString& NameBase, const FString& NameSuffix)
    {
        UE_LOG(LogTemp, Display, TEXT("[NiagaraBuilder] === emitter %s%s ==="), *NameBase, *NameSuffix);

        UNiagaraEmitter* Emitter = NewObject<UNiagaraEmitter>(GetTransientPackage(),
            *(NameBase + NameSuffix + TEXT("_Emitter")), RF_Transactional);
        UNiagaraEmitterFactoryNew::InitializeEmitter(Emitter, /*bAddDefaultModulesAndRenderers=*/false);

        FVersionedNiagaraEmitterData* Data = Emitter->GetLatestEmitterData();
        const FString EmitterName = Emitter->GetUniqueEmitterName();
        Data->bLocalSpace = S.bLocalSpace;

        if (S.bGPU)
        {
            // GPU emitters need fixed bounds for culling (dynamic bounds are a
            // CPU-only path); without them the particles can vanish off-screen.
            Data->SimTarget = ENiagaraSimTarget::GPUComputeSim;
            Data->CalculateBoundsMode = ENiagaraEmitterCalculateBoundMode::Fixed;
            Data->FixedBounds = FBox(FVector(-4000.0), FVector(4000.0));
        }

        UNiagaraSpriteRendererProperties* SpriteRenderer =
            NewObject<UNiagaraSpriteRendererProperties>(Emitter, TEXT("Renderer"));
        // A bare sprite renderer carries no material — the particles would draw
        // as unlit dark quads. Bind the engine's Niagara default soft sprite
        // (the exact asset the editor assigns when a sprite renderer is added
        // by hand) so rain, snow and the insect swarm render as soft points.
        SpriteRenderer->Material = LoadObject<UMaterialInterface>(nullptr, *S.SpriteMaterialPath);
        if (S.bVelocityAligned)
        {
            SpriteRenderer->Alignment = ENiagaraSpriteAlignment::VelocityAligned;
        }
        Emitter->AddRenderer(SpriteRenderer, Data->Version.VersionGuid);

        UNiagaraScript* EmitterUpdate = Data->EmitterUpdateScriptProps.Script;
        UNiagaraScript* ParticleSpawn = Data->SpawnScriptProps.Script;
        UNiagaraScript* ParticleUpdate = Data->UpdateScriptProps.Script;

        UNiagaraNodeOutput* EmitterUpdateOut = OutputNode(*EmitterUpdate);
        UNiagaraNodeOutput* ParticleSpawnOut = OutputNode(*ParticleSpawn);
        UNiagaraNodeOutput* ParticleUpdateOut = OutputNode(*ParticleUpdate);

        UNiagaraNodeFunctionCall* StateNode = AddModule(TEXT("/Niagara/Modules/Emitter/EmitterState.EmitterState"), *EmitterUpdateOut);
        if (S.bBurst && StateNode)
        {
            // One-shot emitters must FINISH after the burst. UE 5.8's
            // EmitterState has no loop-behavior enum anymore — a finite Loop
            // Duration makes the emitter complete (<=0 = infinite). 3 s is
            // enough for every burst particle to die, after which the emitter
            // completes, the system auto-deactivates and the pooled component
            // returns to the director's rock-burst pool for reuse.
            SetMatched(EmitterName, *EmitterUpdate, *StateNode,
                { TEXT("Loop Duration"), TEXT("LoopDuration"), TEXT("Duration") },
                FNiagaraTypeDefinition::GetFloatDef(), 3.0f, TEXT("LoopDuration=3s"));
        }
        if (S.bBurst)
        {
            UNiagaraNodeFunctionCall* Burst = AddModule(TEXT("/Niagara/Modules/Emitter/SpawnBurst_Instantaneous.SpawnBurst_Instantaneous"), *EmitterUpdateOut);
            if (Burst)
            {
                LogStackInputs(*Burst, TEXT("SpawnBurst"));
                SetMatched(EmitterName, *EmitterUpdate, *Burst,
                    { TEXT("Spawn Count"), TEXT("SpawnCount"), TEXT("Count") },
                    FNiagaraTypeDefinition::GetIntDef(), int32(S.SpawnRate), TEXT("SpawnCount"));
            }
        }
        else
        {
            UNiagaraNodeFunctionCall* SpawnRateNode = AddModule(TEXT("/Niagara/Modules/Emitter/SpawnRate.SpawnRate"), *EmitterUpdateOut);
            if (SpawnRateNode)
            {
                LogStackInputs(*SpawnRateNode, TEXT("SpawnRate"));
                SetMatched(EmitterName, *EmitterUpdate, *SpawnRateNode,
                    { TEXT("SpawnRate") }, FNiagaraTypeDefinition::GetFloatDef(), S.SpawnRate, TEXT("SpawnRate"));
            }
        }

        if (S.bBox)
        {
            UNiagaraNodeFunctionCall* Loc = AddModule(TEXT("/Niagara/Modules/Spawn/Location/BoxLocation.BoxLocation"), *ParticleSpawnOut);
            if (Loc)
            {
                LogStackInputs(*Loc, TEXT("BoxLocation"));
                SetMatched(EmitterName, *ParticleSpawn, *Loc,
                    { TEXT("Box Size"), TEXT("BoxSize"), TEXT("Box Extents"), TEXT("BoxExtent"), TEXT("Extents"), TEXT("Extent") },
                    FNiagaraTypeDefinition::GetVec3Def(), S.BoxSize, TEXT("BoxSize"));
                SetMatched(EmitterName, *ParticleSpawn, *Loc,
                    { TEXT("Box Offset"), TEXT("BoxOffset"), TEXT("Offset") },
                    FNiagaraTypeDefinition::GetVec3Def(), S.BoxOffset, TEXT("BoxOffset"));
            }
        }
        else
        {
            UNiagaraNodeFunctionCall* Loc = AddModule(TEXT("/Niagara/Modules/Spawn/Location/SphereLocation.SphereLocation"), *ParticleSpawnOut);
            if (Loc)
            {
                LogStackInputs(*Loc, TEXT("SphereLocation"));
                SetMatched(EmitterName, *ParticleSpawn, *Loc,
                    { TEXT("Sphere Radius"), TEXT("SphereRadius"), TEXT("Radius") },
                    FNiagaraTypeDefinition::GetFloatDef(), S.SphereRadius, TEXT("SphereRadius"));
            }
        }

        if (!S.bConeVelocity)
        {
            UNiagaraNodeFunctionCall* Vel = AddModule(TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocity.AddVelocity"), *ParticleSpawnOut);
            if (Vel)
            {
                LogStackInputs(*Vel, TEXT("AddVelocity"));
                SetMatched(EmitterName, *ParticleSpawn, *Vel,
                    { TEXT("Velocity") }, FNiagaraTypeDefinition::GetVec3Def(), S.Velocity, TEXT("Velocity"));
            }
        }
        if (S.bConeVelocity)
        {
            UNiagaraNodeFunctionCall* Cone = AddModule(TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocityInCone.AddVelocityInCone"), *ParticleSpawnOut);
            if (Cone)
            {
                LogStackInputs(*Cone, TEXT("AddVelocityInCone"));
                SetMatched(EmitterName, *ParticleSpawn, *Cone,
                    { TEXT("Cone Axis"), TEXT("Axis") },
                    FNiagaraTypeDefinition::GetVec3Def(), S.ConeDirection, TEXT("ConeDirection"));
                SetMatched(EmitterName, *ParticleSpawn, *Cone,
                    { TEXT("Cone Angle"), TEXT("ConeAngle"), TEXT("Angle") },
                    FNiagaraTypeDefinition::GetFloatDef(), S.ConeAngle, TEXT("ConeAngle"));
                SetMatched(EmitterName, *ParticleSpawn, *Cone,
                    { TEXT("Velocity Strength"), TEXT("Strength"), TEXT("Speed") },
                    FNiagaraTypeDefinition::GetFloatDef(), S.ConeSpeed, TEXT("ConeSpeed"));
            }
        }
        if (S.bWind)
        {
            // Precipitation wind: a second spawn AddVelocity whose "Velocity" input
            // is linked to User.Wind (horizontal cm/s, set per-tick by
            // ABorn2FlapWeather::Tick). It ADDS to the baked downward velocity, so
            // rain/snow fall down AND drift with the live wind direction/strength.
            UNiagaraNodeFunctionCall* WindVel = AddModule(TEXT("/Niagara/Modules/Spawn/Velocity/AddVelocity.AddVelocity"), *ParticleSpawnOut);
            if (WindVel)
            {
                LogStackInputs(*WindVel, TEXT("WindAddVelocity"));
                FName VelName;
                FString VelType;
                if (DiscoverInput(*WindVel, { TEXT("Velocity") }, VelName, VelType))
                {
                    FNiagaraParameterHandle ModuleHandle = FNiagaraParameterHandle::CreateModuleParameterHandle(VelName);
                    FNiagaraParameterHandle Aliased = FNiagaraParameterHandle::CreateAliasedModuleParameterHandle(ModuleHandle, WindVel);
                    UEdGraphPin& OverridePin = FNiagaraStackGraphUtilities::GetOrCreateStackFunctionInputOverridePin(
                        *WindVel, Aliased, FNiagaraTypeDefinition::GetVec3Def(), FGuid(), FGuid());
                    FNiagaraStackGraphUtilities::SetLinkedParameterValueForFunctionInput(
                        OverridePin, FNiagaraVariableBase(FNiagaraTypeDefinition::GetVec3Def(), TEXT("User.Wind")),
                        TSet<FNiagaraVariableBase>(), ENiagaraDefaultMode::Value, FGuid());
                    UE_LOG(LogTemp, Display, TEXT("[NiagaraBuilder] wind-linked %s"), *VelName.ToString());
                }
                else
                {
                    UE_LOG(LogTemp, Warning, TEXT("[NiagaraBuilder] WindAddVelocity: no Velocity input matched"));
                }
            }
        }

        {
            TArray<FNiagaraVariable> Vars =
            {
                SYS_PARAM_PARTICLES_SPRITE_SIZE,
                SYS_PARAM_PARTICLES_SPRITE_ROTATION,
                SYS_PARAM_PARTICLES_LIFETIME
            };
            TArray<FString> Defaults =
            {
                FString::Printf(TEXT("X=%.2f Y=%.2f"), S.SpriteSize, S.SpriteSizeY > 0.0f ? S.SpriteSizeY : S.SpriteSize),
                FNiagaraConstants::GetAttributeDefaultValue(SYS_PARAM_PARTICLES_SPRITE_ROTATION),
                FString::SanitizeFloat(S.Lifetime)
            };
            FNiagaraStackGraphUtilities::AddParameterModuleToStack(Vars, *ParticleSpawnOut, INDEX_NONE, Defaults);
        }

        AddModule(TEXT("/Niagara/Modules/Update/Lifetime/UpdateAge.UpdateAge"), *ParticleUpdateOut);
        // Particles.Color: the tint every sprite material multiplies. Water-
        // coloured spray is just a Color-module value — no custom materials.
        UNiagaraNodeFunctionCall* ColorNode = AddModule(TEXT("/Niagara/Modules/Update/Color/Color.Color"), *ParticleUpdateOut);
        if (S.bSetColor && ColorNode)
        {
            SetMatched(EmitterName, *ParticleUpdate, *ColorNode,
                { TEXT("Color") }, FNiagaraTypeDefinition::GetColorDef(), S.ParticleColor, TEXT("ParticleColor"));
        }
        AddModule(TEXT("/Niagara/Modules/Solvers/SolveForcesAndVelocity.SolveForcesAndVelocity"), *ParticleUpdateOut);

        if (S.bGravity)
        {
            UNiagaraNodeFunctionCall* G = AddModule(TEXT("/Niagara/Modules/Update/Forces/GravityForce.GravityForce"), *ParticleUpdateOut);
            if (G)
            {
                LogStackInputs(*G, TEXT("GravityForce"));
                SetMatched(EmitterName, *ParticleUpdate, *G,
                    { TEXT("Gravity Acceleration"), TEXT("GravityAcceleration"), TEXT("Acceleration"), TEXT("Gravity") },
                    FNiagaraTypeDefinition::GetVec3Def(), S.Gravity, TEXT("Gravity"));
            }
        }
        if (S.bDrag)
        {
            UNiagaraNodeFunctionCall* D = AddModule(TEXT("/Niagara/Modules/Update/Forces/Drag.Drag"), *ParticleUpdateOut);
            if (D)
            {
                LogStackInputs(*D, TEXT("Drag"));
                SetMatched(EmitterName, *ParticleUpdate, *D,
                    { TEXT("Drag") }, FNiagaraTypeDefinition::GetFloatDef(), S.Drag, TEXT("Drag"));
            }
        }
        if (S.bCurlNoise)
        {
            UNiagaraNodeFunctionCall* C = AddModule(TEXT("/Niagara/Modules/Update/Forces/CurlNoiseForce.CurlNoiseForce"), *ParticleUpdateOut);
            if (C)
            {
                LogStackInputs(*C, TEXT("CurlNoiseForce"));
                SetMatched(EmitterName, *ParticleUpdate, *C,
                    { TEXT("Noise Strength"), TEXT("NoiseStrength"), TEXT("Strength") },
                    FNiagaraTypeDefinition::GetFloatDef(), S.NoiseStrength, TEXT("NoiseStrength"));
            }
        }

        return Emitter;
    }

    UNiagaraSystem* BuildSystem(const FString& PackagePath, const FBuildSpec& S)
    {
        UE_LOG(LogTemp, Display, TEXT("[NiagaraBuilder] === build %s ==="), *S.AssetName);

        // Main emitter: copy the legacy flat fields into a spec.
        FEmitterSpec Main;
        Main.SpawnRate = S.SpawnRate;
        Main.Velocity = S.Velocity;
        Main.bBox = S.bBox;
        Main.BoxSize = S.BoxSize;
        Main.BoxOffset = S.BoxOffset;
        Main.SphereRadius = S.SphereRadius;
        Main.bGravity = S.bGravity;
        Main.Gravity = S.Gravity;
        Main.bDrag = S.bDrag;
        Main.Drag = S.Drag;
        Main.bCurlNoise = S.bCurlNoise;
        Main.NoiseStrength = S.NoiseStrength;
        Main.SpriteMaterialPath = S.SpriteMaterialPath;
        Main.SpriteSize = S.SpriteSize;
        Main.SpriteSizeY = S.SpriteSizeY;
        Main.Lifetime = S.Lifetime;
        Main.bGPU = S.bGPU;
        Main.bBurst = S.bBurst;
        Main.bConeVelocity = S.bConeVelocity;
        Main.ConeDirection = S.ConeDirection;
        Main.ConeAngle = S.ConeAngle;
        Main.ConeSpeed = S.ConeSpeed;
        Main.bLocalSpace = S.bLocalSpace;
        Main.bWind = S.bWind;
        Main.bVelocityAligned = S.bVelocityAligned;
        Main.ParticleColor = S.ParticleColor;
        Main.bSetColor = S.bSetColor;

        UPackage* Pkg = CreatePackage(*PackagePath);
        UNiagaraSystem* System = NewObject<UNiagaraSystem>(Pkg, *S.AssetName, RF_Public | RF_Standalone);
        UNiagaraSystemFactoryNew::InitializeSystem(System, true);

        UNiagaraEmitter* MainEmitter = BuildEmitter(Main, S.AssetName, TEXT(""));
        FNiagaraEditorUtilities::AddEmitterToSystem(*System, *MainEmitter,
            MainEmitter->GetExposedVersion().VersionGuid, /*bCreateCopy=*/true);
        for (int32 I = 0; I < S.ExtraEmitters.Num(); ++I)
        {
            UNiagaraEmitter* Extra = BuildEmitter(S.ExtraEmitters[I], S.AssetName,
                *FString::Printf(TEXT("_%d"), I + 1));
            FNiagaraEditorUtilities::AddEmitterToSystem(*System, *Extra,
                Extra->GetExposedVersion().VersionGuid, /*bCreateCopy=*/true);
        }

        if (S.bWind)
        {
            // Declare the "Wind" user parameter so the component's per-tick
            // SetVectorParameter("Wind", Flow*100) resolves to the User.Wind the
            // emitter's linked AddVelocity reads.
            FNiagaraVariable WindVar(FNiagaraTypeDefinition::GetVec3Def(), TEXT("Wind"));
            System->GetExposedParameters().AddParameter(WindVar, /*bInitialize=*/true, /*bTriggerRebind=*/true);
        }

        FAssetRegistryModule::AssetCreated(System);
        System->MarkPackageDirty();
        Pkg->MarkAsFullyLoaded();
        FSavePackageArgs SaveArgs;
        SaveArgs.TopLevelFlags = RF_Public | RF_Standalone;
        FString FilePath = FPackageName::LongPackageNameToFilename(PackagePath, FPackageName::GetAssetPackageExtension());
        const bool bSaved = UPackage::SavePackage(Pkg, System, *FilePath, SaveArgs);
        UE_LOG(LogTemp, Display, TEXT("[NiagaraBuilder] saved %s -> %s (%s)"),
            *S.AssetName, *FilePath, bSaved ? TEXT("OK") : TEXT("FAILED"));

        return System;
    }
}

UBorn2FlapNiagaraBuilderCommandlet::UBorn2FlapNiagaraBuilderCommandlet()
{
    IsClient = false;
    IsEditor = true;
    IsServer = false;
    LogToConsole = true;
}

int32 UBorn2FlapNiagaraBuilderCommandlet::Main(const FString& Params)
{
    UE_LOG(LogTemp, Display, TEXT("[NiagaraBuilder] === START ==="));

    {
        FBuildSpec S;
        S.AssetName = TEXT("NS_Rain");
        // Soft vertical streak (M_Rain) on a tall thin quad reads as real rain
        // instead of the 6 cm additive squares that looked pixelated.
        S.SpriteMaterialPath = TEXT("/Game/Weather/M_Rain");
        S.SpriteSize = 3.0f;
        S.SpriteSizeY = 30.0f;
        S.Lifetime = 1.0f;
        S.SpawnRate = 2500.0f;
        S.Velocity = FVector3f(0, 0, -1500.0f);
        S.BoxSize = FVector3f(2000, 2000, 1400);
        S.BoxOffset = FVector3f(0, 0, 800);
        S.bGravity = true;
        S.Gravity = FVector3f(0, 0, -400.0f);
        S.bWind = true;
        S.bVelocityAligned = true;
        BuildSystem(TEXT("/Game/Weather/NS_Rain"), S);
    }

    {
        FBuildSpec S;
        S.AssetName = TEXT("NS_Snow");
        // Six-armed crystalline flake material (M_Snowflake) instead of the soft
        // dot — a soft-edged 6-fold star reads as real snow, not a round grain.
        S.SpriteMaterialPath = TEXT("/Game/Weather/M_Snowflake");
        S.SpriteSize = 16.0f;
        S.Lifetime = 4.5f;
        S.SpawnRate = 1100.0f;
        S.Velocity = FVector3f(0, 0, -180.0f);
        S.BoxSize = FVector3f(2400, 2400, 1800);
        S.BoxOffset = FVector3f(0, 0, 900);
        S.bGravity = true;
        S.Gravity = FVector3f(0, 0, -60.0f);
        S.bDrag = true;
        S.Drag = 0.5f;
        // Gentle curl-noise flutter: snowflakes wobble as they fall rather than
        // dropping on a straight line.
        S.bCurlNoise = true;
        S.NoiseStrength = 60.0f;
        S.bWind = true;
        // Explicit white: the Color-module default renders dark on some tiers,
        // which read as floating ash. Pin flakes to bright white.
        S.ParticleColor = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);
        S.bSetColor = true;
        BuildSystem(TEXT("/Game/Weather/NS_Snow"), S);
    }

    {
        FBuildSpec S;
        S.AssetName = TEXT("NS_InsectSwarm");
        S.SpriteSize = 5.0f;
        S.Lifetime = 3.0f;
        S.SpawnRate = 400.0f;
        S.Velocity = FVector3f(0, 0, 60.0f);
        S.bBox = false;
        S.SphereRadius = 550.0f;
        S.bDrag = true;
        S.Drag = 0.3f;
        S.bCurlNoise = true;
        S.NoiseStrength = 600.0f;
        BuildSystem(TEXT("/Game/Nature/Insects/NS_InsectSwarm"), S);
    }

    {
        // Surf spray: real water droplets thrown up off the breaking crest, arcing
        // back down under strong gravity — projectile, not a rising thermal column.
        // Small 2.5 cm bright droplet sprite + minimal curl noise (the high curl +
        // soft DefaultSpriteMaterial is what made it read as heat shimmer).
        FBuildSpec S;
        S.AssetName = TEXT("NS_SurfSpray");
        // White foam droplet: the breaking crest lip throws WHITE aerated water,
        // not teal (M_SurfDroplet is the still-liquid face spray).
        S.SpriteMaterialPath = TEXT("/Game/Weather/M_SurfSpray");
        S.SpriteSize = 6.0f;
        S.Lifetime = 1.3f;
        S.SpawnRate = 2800.0f;
        // Spread along the crest (wide flat box), not a point jet: a single
        // concentrated sphere was what read as a stationary "tornado" plume.
        S.bBox = true;
        S.BoxSize = FVector3f(900, 160, 60);
        S.BoxOffset = FVector3f(0, 0, 25);
        S.bConeVelocity = true;
        // Up + shoreward: water flung FORWARD over the falling lip, arcing back
        // down under strong gravity — projectile spray, not a rising column.
        S.ConeDirection = FVector3f(0, -0.55f, 1).GetSafeNormal();
        S.ConeAngle = 24.0f;
        S.ConeSpeed = 1350.0f;
        S.bGravity = true;
        S.Gravity = FVector3f(0, 0, -3200.0f);
        S.bDrag = true;
        S.Drag = 0.10f;
        S.bCurlNoise = true;
        S.NoiseStrength = 55.0f;
        // Foam-coloured: the breaking crest lip throws WHITE droplets.
        S.ParticleColor = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);
        S.bSetColor = true;
        BuildSystem(TEXT("/Game/Weather/NS_SurfSpray"), S);
    }

    {
        // Surf mist: a slow, soft white haze that settles over the white-water
        // wash, so the foam reads as aerated spray rather than hard geometry.
        // High drag + weak gravity keeps it hanging in the air like sea mist.
        FBuildSpec S;
        S.AssetName = TEXT("NS_SurfMist");
        // Dedicated soft white haze material (radial^1.4), not the generic dot.
        S.SpriteMaterialPath = TEXT("/Game/Weather/M_SurfMist");
        S.SpriteSize = 24.0f;
        S.Lifetime = 3.2f;
        S.SpawnRate = 900.0f;
        // Drift shoreward + gently rise, then dissipate — a soft haze, NOT a
        // hovering swirl column (high drag + balanced gravity made it read as a
        // stationary tornado cloud).
        S.Velocity = FVector3f(0, 60.0f, 70.0f);
        S.bBox = false;
        S.SphereRadius = 800.0f;
        S.bGravity = true;
        S.Gravity = FVector3f(0, 0, -60.0f);
        S.bDrag = true;
        S.Drag = 0.6f;
        S.bCurlNoise = true;
        S.NoiseStrength = 50.0f;
        // Explicit white: the Color module default renders dark on some tiers,
        // which read as floating ash. Pin it to soft white sea mist.
        S.ParticleColor = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);
        S.bSetColor = true;
        BuildSystem(TEXT("/Game/Weather/NS_SurfMist"), S);
    }

    {
        // Surf foam: the SECONDARY aerated-foam layer. Unlike the projectile
        // spray (arcs up, falls), foam is a flat white wash that sits ON the
        // water surface: it spawns in a thin slab at the breaking crest, drifts
        // slowly, churns gently and fades over ~3 s — the fractal Kanagawa
        // "white water" trail that lingers after the lip collapses.
        FBuildSpec S;
        S.AssetName = TEXT("NS_SurfFoam");
        // Additive white foam (M_SurfFoam): the SECONDARY aerated-foam layer —
        // a flat white wash ON the water surface at each breaking crest. Big
        // overlapping additive patches merge into one bright aerated band.
        S.SpriteMaterialPath = TEXT("/Game/Weather/M_SurfFoam");
        S.SpriteSize = 165.0f;
        S.Lifetime = 4.5f;
        S.SpawnRate = 1400.0f;
        S.bBox = true;
        S.BoxSize = FVector3f(2600, 420, 60);
        S.BoxOffset = FVector3f(0, 0, 20);
        S.bGravity = false;
        S.bDrag = true;
        S.Drag = 2.2f;
        S.bCurlNoise = true;
        S.NoiseStrength = 80.0f;
        S.bGPU = true;
        S.ParticleColor = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);
        S.bSetColor = true;

        // Second boiling layer: smaller additive patches in a taller slab above
        // the surface, churning with strong curl noise — the 3D/fractal-looking
        // white-water volume that sits on top of the flat wash.
        FEmitterSpec Churn;
        Churn.SpriteMaterialPath = TEXT("/Game/Weather/M_SurfFoam");
        Churn.SpriteSize = 60.0f;
        Churn.Lifetime = 2.6f;
        Churn.SpawnRate = 900.0f;
        Churn.bBox = true;
        Churn.BoxSize = FVector3f(2600, 340, 200);
        Churn.BoxOffset = FVector3f(0, 0, 90);
        Churn.Velocity = FVector3f(0, 0, 80.0f);
        Churn.bGravity = true;
        Churn.Gravity = FVector3f(0, 0, -500.0f);
        Churn.bDrag = true;
        Churn.Drag = 0.7f;
        Churn.bCurlNoise = true;
        Churn.NoiseStrength = 170.0f;
        Churn.bGPU = true;
        Churn.ParticleColor = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);
        Churn.bSetColor = true;
        S.ExtraEmitters.Add(Churn);

        BuildSystem(TEXT("/Game/Weather/NS_SurfFoam"), S);
    }

    {
        // Water-coloured spray from the wave FACE: teal droplets thrown up
        // ahead of the breaking lip — the still-liquid part of the wave, not
        // yet foamed. Tinted via Particles.Color, so it reads as flung water
        // while NS_SurfSpray reads as white foam off the crest.
        FBuildSpec S;
        S.AssetName = TEXT("NS_SurfSprayWater");
        // Teal water droplet: the still-liquid wave face throws WATER, not foam.
        S.SpriteMaterialPath = TEXT("/Game/Weather/M_SurfDroplet");
        S.SpriteSize = 7.0f;
        S.Lifetime = 1.4f;
        S.SpawnRate = 2200.0f;
        S.bBox = true;
        S.BoxSize = FVector3f(900, 140, 50);
        S.BoxOffset = FVector3f(0, 0, 20);
        S.bConeVelocity = true;
        S.ConeDirection = FVector3f(0, -0.45f, 1).GetSafeNormal();
        S.ConeAngle = 26.0f;
        S.ConeSpeed = 1150.0f;
        S.bGravity = true;
        S.Gravity = FVector3f(0, 0, -3000.0f);
        S.bDrag = true;
        S.Drag = 0.10f;
        S.bCurlNoise = true;
        S.NoiseStrength = 50.0f;
        S.ParticleColor = FLinearColor(0.42f, 0.80f, 0.95f, 1.0f);
        S.bSetColor = true;
        BuildSystem(TEXT("/Game/Weather/NS_SurfSprayWater"), S);
    }

    {
        // Rock-hit spray: a wave slamming a rock shatters upward — a teal
        // WATER column (the unbroken water thrown high) plus a white FOAM
        // cloud (the aerated part) burst together. Both emitters are one-shot
        // bursts, so a pooled component self-terminates after each impact.
        FBuildSpec S;
        S.AssetName = TEXT("NS_SurfRockSpray");
        // Teal water column (main) + white foam cloud (extra emitter below).
        S.SpriteMaterialPath = TEXT("/Game/Weather/M_SurfDroplet");
        S.SpriteSize = 11.0f;
        S.Lifetime = 2.0f;
        S.SpawnRate = 600.0f; // burst count
        S.bBox = false;
        S.SphereRadius = 60.0f;
        S.bBurst = true;
        S.bConeVelocity = true;
        S.ConeDirection = FVector3f(0, -0.4f, 1).GetSafeNormal();
        S.ConeAngle = 40.0f;
        S.ConeSpeed = 1500.0f;
        S.bGravity = true;
        S.Gravity = FVector3f(0, 0, -3200.0f);
        S.bDrag = true;
        S.Drag = 0.08f;
        S.bCurlNoise = true;
        S.NoiseStrength = 80.0f;
        S.ParticleColor = FLinearColor(0.55f, 0.85f, 0.97f, 1.0f);
        S.bSetColor = true;

        FEmitterSpec Foam;
        Foam.SpawnRate = 1600.0f; // burst count
        // White aerated cloud rising off the rock impact.
        Foam.SpriteMaterialPath = TEXT("/Game/Weather/M_SurfSpray");
        Foam.SpriteSize = 30.0f;
        Foam.Lifetime = 2.3f;
        Foam.bBox = false;
        Foam.SphereRadius = 120.0f;
        Foam.bBurst = true;
        Foam.bConeVelocity = true;
        Foam.ConeDirection = FVector3f(0, 0, 1);
        Foam.ConeAngle = 70.0f;
        Foam.ConeSpeed = 600.0f;
        Foam.bGravity = true;
        Foam.Gravity = FVector3f(0, 0, -700.0f);
        Foam.bDrag = true;
        Foam.Drag = 1.4f;
        Foam.bCurlNoise = true;
        Foam.NoiseStrength = 130.0f;
        Foam.ParticleColor = FLinearColor(1.0f, 1.0f, 1.0f, 1.0f);
        Foam.bSetColor = true;
        S.ExtraEmitters.Add(Foam);
        BuildSystem(TEXT("/Game/Weather/NS_SurfRockSpray"), S);
    }

    {
        // Ambient fine sand: thousands of sub-centimetre GPU sprite grains that
        // drift and settle in a flat slab near the ground under the camera. This
        // is the pixel-level haze the ISM (~640 big quads) could never produce.
        FBuildSpec S;
        S.AssetName = TEXT("NS_Sand");
        S.SpriteMaterialPath = TEXT("/Game/Nature/Insects/M_SandSprite");
        S.SpriteSize = 5.0f;
        S.Lifetime = 3.0f;
        S.SpawnRate = 9000.0f;
        S.bGPU = true;
        S.bBox = true;
        S.BoxSize = FVector3f(2200, 2200, 160);
        S.BoxOffset = FVector3f(0, 0, 80);
        S.bGravity = true;
        S.Gravity = FVector3f(0, 0, -300.0f);
        S.bDrag = true;
        S.Drag = 1.2f;
        S.bCurlNoise = true;
        S.NoiseStrength = 120.0f;
        // Ambient sand drifts with the live wind (User.Wind, fed per-tick by
        // Born2FlapWindLeaves) so the haze blows downwind instead of curling
        // in place; the foliage wind slider scales that drift.
        S.bWind = true;
        BuildSystem(TEXT("/Game/Weather/NS_Sand"), S);
    }

    {
        // One-shot sand burst (landing / wing touching ground): a cone of fine
        // grains thrown outward-upward, arcing back down under strong gravity —
        // a projectile spray, not a rising thermal column.
        FBuildSpec S;
        S.AssetName = TEXT("NS_SandBurst");
        S.SpriteMaterialPath = TEXT("/Game/Nature/Insects/M_SandSprite");
        S.SpriteSize = 3.5f;
        S.Lifetime = 1.4f;
        S.SpawnRate = 700.0f;   // SpawnCount for the one-shot burst
        S.bGPU = true;
        S.bBurst = true;
        S.bBox = false;
        S.SphereRadius = 40.0f;
        S.bConeVelocity = true;
        S.ConeDirection = FVector3f(0, 0, 1);
        S.ConeAngle = 55.0f;
        S.ConeSpeed = 500.0f;
        S.bGravity = true;
        S.Gravity = FVector3f(0, 0, -2000.0f);
        S.bDrag = true;
        S.Drag = 0.3f;
        BuildSystem(TEXT("/Game/Weather/NS_SandBurst"), S);
    }

    {
        // Yunsha desert: a big rolling sand cloud that occasionally sweeps over
        // the dunes. Large soft sprites + high drag + curl noise read as a wind-
        // blown sand haze, not fine grain. Fired one-shot and repositioned upwind
        // by Born2FlapWindLeaves so each gust rolls across the camera.
        FBuildSpec S;
        S.AssetName = TEXT("NS_DuneGust");
        S.SpriteMaterialPath = TEXT("/Game/Nature/Insects/M_SandSprite");
        S.SpriteSize = 42.0f;
        S.Lifetime = 8.0f;
        S.SpawnRate = 1400.0f;   // SpawnCount for the one-shot cloud
        S.bBurst = true;
        S.bBox = true;
        S.BoxSize = FVector3f(6000, 6000, 520);
        S.BoxOffset = FVector3f(0, 0, 220);
        // Local space: the baked +X velocity becomes the emitter's local +X, which
        // Born2FlapWindLeaves yaw-rotates to the live wind heading, so the cloud
        // rolls downwind instead of a fixed baked direction.
        S.bLocalSpace = true;
        S.Velocity = FVector3f(900, 0, 40);   // local +X drift; rotated to wind per gust
        S.bGravity = true;
        S.Gravity = FVector3f(0, 0, -70);
        S.bDrag = true;
        S.Drag = 1.6f;
        S.bCurlNoise = true;
        S.NoiseStrength = 260.0f;
        BuildSystem(TEXT("/Game/Weather/NS_DuneGust"), S);
    }

    {
        // Morning ground mist: soft white haze hugging valley floors, river banks
        // and oases. Local-space flat box so each bank sits where ABorn2FlapWeather
        // anchors it; opacity fades with MPC_Weather.MistAmount (day-time + season
        // gate) rather than being baked here.
        FBuildSpec S;
        S.AssetName = TEXT("NS_MorningMist");
        S.SpriteMaterialPath = TEXT("/Game/Weather/M_MorningMist");
        S.SpriteSize = 140.0f;
        S.Lifetime = 14.0f;
        S.SpawnRate = 600.0f;
        S.bBox = true;
        S.BoxSize = FVector3f(3600, 3600, 260);
        S.BoxOffset = FVector3f(0, 0, 120);
        S.bLocalSpace = true;
        S.Velocity = FVector3f(60, 0, 20);
        S.bGravity = true;
        S.Gravity = FVector3f(0, 0, -25);
        S.bDrag = true;
        S.Drag = 1.2f;
        S.bCurlNoise = true;
        S.NoiseStrength = 60.0f;
        BuildSystem(TEXT("/Game/Weather/NS_MorningMist"), S);
    }

    {
        // Ambient wind rendered as in-world Niagara streaks: GPU particles
        // emitted across a wind-aligned volume, drifting with User.Wind (the
        // live atmospheric wind, set per-tick on the host component) and
        // elongated + velocity-aligned so they read as continuous wind lines
        // rather than dots. A pale sky-blue soft sprite so the streaks register
        // as air, not smoke. The exact field geometry remains in the F5 wind
        // view (streamlines); this is the always-on in-world wind presence.
        FBuildSpec S;
        S.AssetName = TEXT("NS_WindLines");
        S.SpriteMaterialPath = TEXT("/Game/Weather/M_SoftSprite");
        S.SpriteSize = 16.0f;
        S.SpriteSizeY = 110.0f;
        S.Lifetime = 4.5f;
        S.SpawnRate = 260.0f;
        S.bBox = true;
        S.BoxSize = FVector3f(6000, 3600, 900);
        S.BoxOffset = FVector3f(0, 0, 450);
        S.bLocalSpace = false;
        S.Velocity = FVector3f(0, 0, 0);   // drift comes entirely from User.Wind
        S.bWind = true;                    // link spawn AddVelocity to User.Wind
        S.bVelocityAligned = true;         // streak follows the wind direction
        S.bDrag = true;
        S.Drag = 0.15f;
        S.bCurlNoise = true;
        S.NoiseStrength = 45.0f;
        S.bGPU = true;
        S.ParticleColor = FLinearColor(0.62f, 0.82f, 1.0f, 0.45f);
        S.bSetColor = true;
        BuildSystem(TEXT("/Game/Weather/NS_WindLines"), S);
    }

    {
        // Free-wake presence: the bird's shed vortex wake rendered as a soft
        // drifting trail behind the body. The exact per-loop quad geometry stays
        // in the F5 free-wake debug view (view 3); this Niagara system is the
        // in-world wake — pale air-disturbance sprites that advect with the
        // ambient wind (User.Wind) exactly as the real vortex loops do, so the
        // wake visibly bends downwind instead of trailing rigidly behind the
        // body. Hosted by Born2FlapFlightPawn::WakeNiagaraComp in view 3.
        FBuildSpec S;
        S.AssetName = TEXT("NS_Wake");
        S.SpriteMaterialPath = TEXT("/Game/Weather/M_SoftSprite");
        S.SpriteSize = 26.0f;
        S.Lifetime = 1.5f;
        S.SpawnRate = 900.0f;
        S.bBox = true;
        S.BoxSize = FVector3f(260, 140, 80);
        S.BoxOffset = FVector3f(-60, 0, -20);
        S.bLocalSpace = false;
        S.Velocity = FVector3f(0, 0, 0);   // advection comes from User.Wind
        S.bWind = true;
        S.bDrag = true;
        S.Drag = 0.6f;
        S.bCurlNoise = true;
        S.NoiseStrength = 120.0f;
        S.bGPU = true;
        S.ParticleColor = FLinearColor(0.55f, 0.75f, 1.0f, 0.35f);
        S.bSetColor = true;
        BuildSystem(TEXT("/Game/Weather/NS_Wake"), S);
    }

    UE_LOG(LogTemp, Display, TEXT("[NiagaraBuilder] === DONE ==="));
    return 0;
}

#undef LOCTEXT_NAMESPACE