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
    // 2D point-to-point tension membrane: chord x span deflection grid [m].
    // Left/Right hold B2F_MEMBRANE_CHORD * B2F_WING_STATIONS doubles (row-major
    // span outer, chord inner). Reflex is the leg-driven TE reflex per station
    // [m], nullable (treated as 0). Returns false if the backend is absent.
    bool ReadWingMembrane(double* Left, double* Right, const double* LeftReflex, const double* RightReflex) const;
    bool ReadWingForces(double* Left, double* Right) const;
    bool ReadWingFields(B2F_WingField* Left, B2F_WingField* Right) const;
    bool ReadBackWingFields(B2F_WingField* Left, B2F_WingField* Right) const; // four-wing back pair (dune)
    bool ReadWingLoads(B2F_WingLoads* Left, B2F_WingLoads* Right) const;
    bool ReadTailIncidence(double& Degrees) const;
    int32 ReadTailFields(B2F_TailField* Fields) const;
    bool ReadFanNormal(FVector& Normal) const;
    int32 ReadBodyFields(B2F_TailField* Fields) const; // lifting-body patches, 0 on failure
    bool ReadTailBend(double& Q, double& V) const;     // flexible manta tail tip deflection/rate [m, m/s]
    bool ReadTailBendShape(double* Stations, double* Shape) const; // 33 stations, phi (0 root, 1 tip)
    bool ReadExternalForce(double* Force) const;
    bool ReadRollBalance(double* Values) const;
    bool SetMassFrame(double CgX, double PitchInertia, double YawInertia) const;
    bool SetWingCamberBias(double LeftFraction, double RightFraction) const;
    bool SetSolverQuality(double Tolerance, int32 MaxIterations) const;
    bool SetWakeResolution(double ShedHz, double LifespanSeconds) const;
    bool SetAeroDetail(int32 Detail) const;
    bool SetWakeModel(int32 Model) const;
    bool SetStripResolution(int32 StripCount) const; // spanwise aero strips (4..16)
    int32 GetStripCount() const;                     // current strip resolution, 0 if unready
    bool TransportAirfields(const FVector& RotationVector) const;
    bool SetStripWind(const double* Left, const double* Right) const;
    bool ReadMassProperties(double CgX, B2F_MassProperties& Out) const;

    // Free-wake visualization (additive ABI v27). Writes up to `capacity`
    // vortex loops, B2F_WAKE_LOOP_DOUBLES doubles each (4 corners + Γ + age),
    // body frame. Returns the loop count written (0 on failure).
    int32 ReadWakeLoops(double* Loops, uint32_t Capacity) const;
    // Samples the wake-induced velocity (m/s, body frame) on an nx×ny×nz grid,
    // x-major; 3 doubles per probe. Returns probe count written (0 on failure).
    int32 ReadWakeField(double* Field, uint32_t Nx, uint32_t Ny, uint32_t Nz,
                        const double* Origin, const double* Spacing) const;

    // Apply a complete live tuning profile (servo/battery/controller knobs) to
    // the running context in place. Takes effect next step; no-op if unready.
    bool Reconfigure(const B2F_TuningConfig& Tuning) const;

    // Select the bird's physical model (wing outline + carbon-rod inventory) by
    // id. Takes effect next step; no-op if unready or unsupported by the DLL.
    bool SetWingModel(uint32_t ModelId) const;

    // Dry mass of a model by id [kg], read from the math core's model config.
    // Returns 0.0 if unready/unsupported.
    double GetModelMassKg(uint32_t ModelId) const;

    // Swap the propulsion drive (0 = servo pair, 1 = gearbox crank). MotorConfig
    // is 6 doubles (NULL = defaults); amplitude/dihedral are the fixed gearbox
    // stroke geometry; ElevonVDeg is the split-elevon V-angle (tail cant).
    bool SetPropulsion(uint32_t PropulsionType, const double* MotorConfig,
                       double AmplitudeDeg, double DihedralDeg, double ElevonVDeg) const;

    // Comma-joined solver addon list of a model by id. Returns false if unready.
    bool GetModelSolvers(uint32_t ModelId, char* Buffer, uint32_t BufferSize) const;

    // Gearbox split-elevon deflection [common_deg, differential_deg] from the
    // solver's tail-only control. Returns false if unready.
    bool GetGearboxElevons(double& CommonDeg, double& DifferentialDeg) const;

    // Split-elevon V-tail mix weights (aileron/elevator/rudder, signed -100..100).
    // Feeds the firmware V-tail mixer for tail-only control. Returns false if unready.
    bool SetVtailMix(double AileronMix, double ElevatorMix, double RudderMix) const;

    // Articulated wrist fold: enable the fold DOF + set its spring, and read
    // the solved fold angles [left_deg, right_deg] (droop positive).
    bool SetArticulation(uint32_t Enabled, double SpringK, double MaxFoldDeg, double EngageDeg) const;
    bool GetArticulation(double& LeftDeg, double& RightDeg) const;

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
    using GetWingMembraneFn = int32_t (*)(B2F_MathContext*, uint32_t, double*, double*, const double*, const double*);
    using GetWingForcesFn = int32_t (*)(B2F_MathContext*, uint32_t, double*, double*);
    using GetWingFieldsFn = int32_t (*)(B2F_MathContext*, uint32_t, B2F_WingField*, B2F_WingField*);
    using GetBackWingFieldsFn = int32_t (*)(B2F_MathContext*, uint32_t, B2F_WingField*, B2F_WingField*);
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
    using SetPropulsionFn = int32_t (*)(B2F_MathContext*, uint32_t, const double*, double, double, double);
    using GetModelSolversFn = int32_t (*)(uint32_t, char*, uint32_t);
    using GetGearboxElevonsFn = int32_t (*)(B2F_MathContext*, double*);
    using SetVtailMixFn = int32_t (*)(B2F_MathContext*, double, double, double);
    using SetArticulationFn = int32_t (*)(B2F_MathContext*, uint32_t, double, double, double);
    using GetArticulationFn = int32_t (*)(B2F_MathContext*, double*);
    using GetWakeLoopsFn = int32_t (*)(B2F_MathContext*, uint32_t, double*);
    using GetWakeFieldFn = int32_t (*)(B2F_MathContext*, uint32_t, uint32_t, uint32_t, const double*, const double*, double*);
    void* LibraryHandle = nullptr;
    B2F_MathContext* Context = nullptr;
    bool bRuntimeInitialized = false;
    RuntimeShutdownFn RuntimeShutdown = nullptr;
    DestroyFirmwareVehicleFn DestroyFirmwareVehicle = nullptr;
    StepFirmwareVehicleFn StepFirmwareVehicle = nullptr;
    SetWindPhaseNoiseFn SetWindPhaseNoise = nullptr;
    ReconfigureFn ReconfigureFirmwareVehicle = nullptr;
    GetWingShapeFn GetWingShape = nullptr;
    GetWingMembraneFn GetWingMembrane = nullptr;
    GetWingForcesFn GetWingForces = nullptr;
    GetWingFieldsFn GetWingFields = nullptr;
    GetBackWingFieldsFn GetBackWingFields = nullptr;
    GetWingLoadsFn GetWingLoads = nullptr;
    GetTailIncidenceFn GetTailIncidence = nullptr;
    GetTailIncidenceFn GetExternalForce = nullptr;
    using SetMassFrameFn = int32_t (*)(B2F_MathContext*, double, double, double);
    SetMassFrameFn SetMassFrameHook = nullptr;
    using SetWingCamberBiasFn = int32_t (*)(B2F_MathContext*, double, double);
    SetWingCamberBiasFn SetWingCamberBiasHook = nullptr;
    using SetSolverQualityFn = int32_t (*)(B2F_MathContext*, double, int32_t);
    SetSolverQualityFn SetSolverQualityHook = nullptr;
    using SetWakeResolutionFn = int32_t (*)(B2F_MathContext*, double, double);
    SetWakeResolutionFn SetWakeResolutionHook = nullptr;
    using SetAeroDetailFn = int32_t (*)(B2F_MathContext*, int32_t);
    SetAeroDetailFn SetAeroDetailHook = nullptr;
    using SetWakeModelFn = int32_t (*)(B2F_MathContext*, int32_t);
    SetWakeModelFn SetWakeModelHook = nullptr;
    using SetStripResolutionFn = int32_t (*)(B2F_MathContext*, int32_t);
    SetStripResolutionFn SetStripResolutionHook = nullptr;
    using GetStripCountFn = int32_t (*)(B2F_MathContext*);
    GetStripCountFn GetStripCountHook = nullptr;
    GetTailFieldsFn GetTailFields = nullptr;
    GetBodyFieldsFn GetBodyFields = nullptr;
    GetTailBendFn GetTailBend = nullptr;
    GetTailBendShapeFn GetTailBendShape = nullptr;
    SetStripWindFn SetStripWindHook = nullptr;
    TransportAirfieldsFn TransportAirfieldsHook = nullptr;
    SetWingModelFn SetWingModelHook = nullptr;
    GetModelMassKgFn GetModelMassKgHook = nullptr;
    SetPropulsionFn SetPropulsionHook = nullptr;
    GetModelSolversFn GetModelSolversHook = nullptr;
    GetGearboxElevonsFn GetGearboxElevonsHook = nullptr;
    SetVtailMixFn SetVtailMixHook = nullptr;
    SetArticulationFn SetArticulationHook = nullptr;
    GetArticulationFn GetArticulationHook = nullptr;
    using MassPropertiesFn = int32_t (*)(B2F_MathContext*, double, B2F_MassProperties*);
    MassPropertiesFn GetMassProperties = nullptr;
    GetWakeLoopsFn GetWakeLoops = nullptr;
    GetWakeFieldFn GetWakeField = nullptr;
    FString Status = TEXT("Math backend not loaded");
};