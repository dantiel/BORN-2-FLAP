#pragma once

#include "CoreMinimal.h"
#include "born2flap_math.h"

// Thin C++ wrapper around the Haskell math backend's firmware-emulation ABI.
// Owns the dlopen/dlsym plumbing and a single B2F_MathContext created with
// b2f_math_create_firmware_vehicle. Unreal stays runnable without the backend:
// Load() reports false and the pawn simply does not step the math.
class FBorn2FlapMathBridge final
{
public:
    FBorn2FlapMathBridge();
    ~FBorn2FlapMathBridge();

    FBorn2FlapMathBridge(const FBorn2FlapMathBridge&) = delete;
    FBorn2FlapMathBridge& operator=(const FBorn2FlapMathBridge&) = delete;

    bool Load();
    void Unload();
    bool IsReady() const { return Context != nullptr; }

    // One closed-loop firmware step: pilot sticks + body state in, forces +
    // flap angles + battery observables out.
    bool Step(const B2F_PilotInput& Pilot, const B2F_BodyState& Body, B2F_FirmwareOutput& Output) const;

    // Inject the environmental wind phase noise η [rad/s] the MathCore resonance
    // layer is designed to counter. Takes effect next step; no-op if unready.
    bool InjectWindPhaseNoise(double NoiseRadS) const;
    bool ReadWingShape(B2F_WingSection* Left, B2F_WingSection* Right) const;
    bool ReadWingForces(double* Left, double* Right) const;
    bool ReadWingFields(B2F_WingField* Left, B2F_WingField* Right) const;
    bool ReadWingLoads(B2F_WingLoads* Left, B2F_WingLoads* Right) const;
    bool ReadTailIncidence(double& Degrees) const;
    int32 ReadTailFields(B2F_TailField* Fields) const; // returns patch count written, 0 on failure
    int32 ReadBodyFields(B2F_TailField* Fields) const; // lifting-body patches, 0 on failure
    bool ReadTailBend(double& Q, double& V) const;     // flexible manta tail tip deflection/rate [m, m/s]
    bool ReadTailBendShape(double* Stations, double* Shape) const; // 33 stations, phi (0 root, 1 tip)
    bool ReadExternalForce(double* Force) const;
    bool ReadRollBalance(double* Values) const;
    bool SetMassFrame(double CgX, double PitchInertia, double YawInertia) const;
    bool SetWingCamberBias(double LeftFraction, double RightFraction) const;
    bool TransportAirfields(const FVector& RotationVector) const;
    bool SetStripWind(const double* Left, const double* Right) const;
    bool ReadMassProperties(double CgX, B2F_MassProperties& Out) const;

    // Apply a complete live tuning profile (servo/battery/controller knobs) to
    // the running context in place. Takes effect next step; no-op if unready.
    bool Reconfigure(const B2F_TuningConfig& Tuning) const;

    // Select the bird's physical model (wing outline + carbon-rod inventory) by
    // id. Takes effect next step; no-op if unready or unsupported by the DLL.
    bool SetWingModel(uint32_t ModelId) const;

    // Dry mass of a model by id [kg], read from the math core's model config.
    // Returns 0.0 if unready/unsupported.
    double GetModelMassKg(uint32_t ModelId) const;

    const FString& GetStatus() const { return Status; }

private:
    using AbiVersionFn = uint32_t (*)();
    using RuntimeInitFn = int32_t (*)();
    using RuntimeShutdownFn = void (*)();
    using CreateFirmwareVehicleFn = B2F_MathContext* (*)(const B2F_FirmwareConfig*);
    using DestroyFirmwareVehicleFn = void (*)(B2F_MathContext*);
    using StepFirmwareVehicleFn = int32_t (*)(
        B2F_MathContext*, const B2F_PilotInput*, const B2F_BodyState*, B2F_FirmwareOutput*);
    using SetWindPhaseNoiseFn = int32_t (*)(B2F_MathContext*, double);
    using ReconfigureFn = int32_t (*)(B2F_MathContext*, const B2F_TuningConfig*);
    using GetWingShapeFn = int32_t (*)(B2F_MathContext*, uint32_t, B2F_WingSection*, B2F_WingSection*);
    using GetWingForcesFn = int32_t (*)(B2F_MathContext*, uint32_t, double*, double*);
    using GetWingFieldsFn = int32_t (*)(B2F_MathContext*, uint32_t, B2F_WingField*, B2F_WingField*);
    using GetWingLoadsFn = int32_t (*)(B2F_MathContext*, uint32_t, B2F_WingLoads*, B2F_WingLoads*);
    using GetTailIncidenceFn = int32_t (*)(B2F_MathContext*, double*);
    using GetTailFieldsFn = int32_t (*)(B2F_MathContext*, uint32_t, B2F_TailField*);
    using GetBodyFieldsFn = int32_t (*)(B2F_MathContext*, uint32_t, B2F_TailField*);
    using GetTailBendFn = int32_t (*)(B2F_MathContext*, double*);
    using GetTailBendShapeFn = int32_t (*)(B2F_MathContext*, double*, double*);
    using TransportAirfieldsFn = int32_t (*)(B2F_MathContext*, const double*);
    using SetStripWindFn = int32_t (*)(B2F_MathContext*, uint32_t, const double*, const double*);
    using SetWingModelFn = int32_t (*)(B2F_MathContext*, uint32_t);
    using GetModelMassKgFn = double (*)(uint32_t);
    void* LibraryHandle = nullptr;
    B2F_MathContext* Context = nullptr;
    bool bRuntimeInitialized = false;
    RuntimeShutdownFn RuntimeShutdown = nullptr;
    DestroyFirmwareVehicleFn DestroyFirmwareVehicle = nullptr;
    StepFirmwareVehicleFn StepFirmwareVehicle = nullptr;
    SetWindPhaseNoiseFn SetWindPhaseNoise = nullptr;
    ReconfigureFn ReconfigureFirmwareVehicle = nullptr;
    GetWingShapeFn GetWingShape = nullptr;
    GetWingForcesFn GetWingForces = nullptr;
    GetWingFieldsFn GetWingFields = nullptr;
    GetWingLoadsFn GetWingLoads = nullptr;
    GetTailIncidenceFn GetTailIncidence = nullptr;
    GetTailIncidenceFn GetExternalForce = nullptr;
    using SetMassFrameFn = int32_t (*)(B2F_MathContext*, double, double, double);
    SetMassFrameFn SetMassFrameHook = nullptr;
    using SetWingCamberBiasFn = int32_t (*)(B2F_MathContext*, double, double);
    SetWingCamberBiasFn SetWingCamberBiasHook = nullptr;
    GetTailFieldsFn GetTailFields = nullptr;
    GetBodyFieldsFn GetBodyFields = nullptr;
    GetTailBendFn GetTailBend = nullptr;
    GetTailBendShapeFn GetTailBendShape = nullptr;
    SetStripWindFn SetStripWindHook = nullptr;
    TransportAirfieldsFn TransportAirfieldsHook = nullptr;
    SetWingModelFn SetWingModelHook = nullptr;
    GetModelMassKgFn GetModelMassKgHook = nullptr;
    using MassPropertiesFn = int32_t (*)(B2F_MathContext*, double, B2F_MassProperties*);
    MassPropertiesFn GetMassProperties = nullptr;
    FString Status = TEXT("Math backend not loaded");
};