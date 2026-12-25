#include "Math/Born2FlapMathBridge.h"

#include "HAL/PlatformProcess.h"
#include "Misc/Paths.h"

namespace
{
#if !PLATFORM_IOS && !PLATFORM_ANDROID
FString MathLibraryName()
{
#if PLATFORM_WINDOWS
    return TEXT("born2flap_math.dll");
#elif PLATFORM_MAC
    return TEXT("libborn2flap_math.dylib");
#else
    return TEXT("libborn2flap_math.so");
#endif
}

template <typename FunctionType>
FunctionType LoadExport(void* Handle, const TCHAR* Name)
{
    return reinterpret_cast<FunctionType>(FPlatformProcess::GetDllExport(Handle, Name));
}
#endif
}

FBorn2FlapMathBridge::FBorn2FlapMathBridge() = default;

FBorn2FlapMathBridge::~FBorn2FlapMathBridge()
{
    Unload();
}

bool FBorn2FlapMathBridge::Load()
{
    Unload();
#if PLATFORM_IOS || PLATFORM_ANDROID
    // Static backend: the b2f_math_* symbols are linked directly (native GHC
    // via libborn2flap_math-ios.a on iOS; wasm3 + adapter on Android).
    // dlopen is forbidden here.
    {
        const uint32 FoundVersion = ::b2f_math_abi_version();
        if (FoundVersion != B2F_MATH_ABI_VERSION)
        {
            Status = FString::Printf(TEXT("Physics ABI %u; expected %u. Rebuild the math backend."),
                                     FoundVersion, B2F_MATH_ABI_VERSION);
            UE_LOG(LogTemp, Error, TEXT("%s"), *Status);
            return false;
        }
        if (::b2f_math_runtime_init() == 0)
        {
            Status = TEXT("Haskell runtime initialization failure");
            UE_LOG(LogTemp, Error, TEXT("%s"), *Status);
            return false;
        }
        bRuntimeInitialized = true;
        RuntimeShutdown = &::b2f_math_runtime_shutdown;
        DestroyFirmwareVehicle = &::b2f_math_destroy_firmware_vehicle;
        StepFirmwareVehicle = &::b2f_math_step_firmware_vehicle;
        SetWindPhaseNoise = &::b2f_math_set_wind_phase_noise;
        ReconfigureFirmwareVehicle = &::b2f_math_reconfigure_firmware_vehicle;
        GetWingShape = &::b2f_math_get_wing_shape;
        GetWingMembrane = &::b2f_math_get_wing_membrane;
        GetWingFields = &::b2f_math_get_wing_fields;
        GetBackWingFields = &::b2f_math_get_back_wing_fields;
        GetWingLoads = &::b2f_math_get_wing_loads;
        GetTailIncidence = &::b2f_math_get_tail_incidence;
        GetExternalForce = &::b2f_math_get_external_force;
        SetMassFrameHook = &::b2f_math_set_mass_frame;
        SetWingCamberBiasHook = &::b2f_math_set_wing_camber_bias;
        SetSolverQualityHook = &::b2f_math_set_solver_quality;
        SetWakeResolutionHook = &::b2f_math_set_wake_resolution;
        SetAeroDetailHook = &::b2f_math_set_aero_detail;
        SetWakeModelHook = &::b2f_math_set_wake_model;
        SetStripResolutionHook = &::b2f_math_set_strip_resolution;
        GetStripCountHook = &::b2f_math_get_strip_count;
        GetTailFields = &::b2f_math_get_tail_fields;
        GetBodyFields = &::b2f_math_get_body_fields;
        GetTailBend = &::b2f_math_get_tail_bend;
        GetTailBendShape = &::b2f_math_get_tail_bend_shape;
        SetStripWindHook = &::b2f_math_set_strip_wind;
        TransportAirfieldsHook = &::b2f_math_transport_airfields;
        SetWingModelHook = &::b2f_math_set_wing_model;
        GetModelMassKgHook = &::b2f_math_get_model_mass_kg;
        SetPropulsionHook = &::b2f_math_set_propulsion;
        GetGearboxElevonsHook = &::b2f_math_get_gearbox_elevons;
        SetVtailMixHook = &::b2f_math_set_vtail_mix;
        GetModelSolversHook = &::b2f_math_get_model_solvers;
        SetArticulationHook = &::b2f_math_set_articulation;
        GetArticulationHook = &::b2f_math_get_articulation;
        GetWakeLoops = &::b2f_math_get_wake_loops;
        GetWakeField = &::b2f_math_get_wake_field;

        B2F_FirmwareConfig FlightConfig{};
        FlightConfig.servo_no_load_speed_deg_s = 857;
        FlightConfig.servo_stall_torque_nm = 0.735;
        FlightConfig.servo_backdrive_deg_s_nm = 20;
        FlightConfig.battery_voltage = 8.4;
        FlightConfig.battery_resistance_ohm = .08;
        FlightConfig.battery_capacity_ah = 1.3;
        Context = ::b2f_math_create_firmware_vehicle(&FlightConfig);
        if (!Context)
        {
            Status = TEXT("Haskell backend could not create a firmware vehicle context");
            UE_LOG(LogTemp, Error, TEXT("%s"), *Status);
            return false;
        }

        Status = TEXT("Haskell firmware backend ready (static)");
        UE_LOG(LogTemp, Display, TEXT("%s"), *Status);
        return true;
    }
#else
    FString LibraryPath = FPaths::Combine(
        FPaths::ProjectDir(), TEXT("Binaries"), TEXT("ThirdParty"), MathLibraryName());
#if !UE_BUILD_SHIPPING
    // Isolated regression comparisons without replacing the installed DLL.
    if (FParse::Param(FCommandLine::Get(), TEXT("B2FFlightTest")))
        FParse::Value(FCommandLine::Get(), TEXT("B2FPhysicsTestLibrary="), LibraryPath);
#endif
    // Pin one loader reference for the process: GHC cannot be stopped/restarted
    // between PIE sessions. Per-aircraft contexts are still freed by Unload().
    static void* ProcessLibraryHandle = nullptr;
    if (!ProcessLibraryHandle)
    {
#if PLATFORM_WINDOWS
        // The Haskell RTS reads GHCRTS when it initialises (first FFI call
        // through the freshly loaded DLL). A 32 MB nursery absorbs the solver's
        // high short-lived allocation rate (~3 GB/s): ~11% of step time is
        // minor-GC work at the default 1 MB nursery. The DLL is linked with
        // -rtsopts so this environment variable takes effect.
        FPlatformMisc::SetEnvironmentVar(TEXT("GHCRTS"), TEXT("-A32m"));
#endif
        ProcessLibraryHandle = FPlatformProcess::GetDllHandle(*LibraryPath);
    }
    LibraryHandle = ProcessLibraryHandle;
    if (!LibraryHandle)
    {
        Status = FString::Printf(TEXT("Haskell math backend missing: %s"), *LibraryPath);
        UE_LOG(LogTemp, Error, TEXT("%s"), *Status);
        return false;
    }

    const AbiVersionFn AbiVersion = LoadExport<AbiVersionFn>(LibraryHandle, TEXT("b2f_math_abi_version"));
    const RuntimeInitFn RuntimeInit = LoadExport<RuntimeInitFn>(LibraryHandle, TEXT("b2f_math_runtime_init"));
    RuntimeShutdown = LoadExport<RuntimeShutdownFn>(LibraryHandle, TEXT("b2f_math_runtime_shutdown"));
    const CreateFirmwareVehicleFn CreateFirmwareVehicle =
        LoadExport<CreateFirmwareVehicleFn>(LibraryHandle, TEXT("b2f_math_create_firmware_vehicle"));
    DestroyFirmwareVehicle =
        LoadExport<DestroyFirmwareVehicleFn>(LibraryHandle, TEXT("b2f_math_destroy_firmware_vehicle"));
    StepFirmwareVehicle =
        LoadExport<StepFirmwareVehicleFn>(LibraryHandle, TEXT("b2f_math_step_firmware_vehicle"));
    SetWindPhaseNoise =
        LoadExport<SetWindPhaseNoiseFn>(LibraryHandle, TEXT("b2f_math_set_wind_phase_noise"));
    ReconfigureFirmwareVehicle =
        LoadExport<ReconfigureFn>(LibraryHandle, TEXT("b2f_math_reconfigure_firmware_vehicle"));
    GetWingShape = LoadExport<GetWingShapeFn>(LibraryHandle, TEXT("b2f_math_get_wing_shape"));
    GetWingMembrane = LoadExport<GetWingMembraneFn>(LibraryHandle, TEXT("b2f_math_get_wing_membrane"));
    GetWingForces = LoadExport<GetWingForcesFn>(LibraryHandle, TEXT("b2f_math_get_wing_forces"));
    GetWingFields = LoadExport<GetWingFieldsFn>(LibraryHandle, TEXT("b2f_math_get_wing_fields"));
    GetBackWingFields = LoadExport<GetBackWingFieldsFn>(LibraryHandle, TEXT("b2f_math_get_back_wing_fields"));
    GetWingLoads = LoadExport<GetWingLoadsFn>(LibraryHandle, TEXT("b2f_math_get_wing_loads"));
    GetTailIncidence = LoadExport<GetTailIncidenceFn>(LibraryHandle, TEXT("b2f_math_get_tail_incidence"));
    GetExternalForce = LoadExport<GetTailIncidenceFn>(LibraryHandle, TEXT("b2f_math_get_external_force"));
    SetMassFrameHook = LoadExport<SetMassFrameFn>(LibraryHandle, TEXT("b2f_math_set_mass_frame"));
    SetWingCamberBiasHook = LoadExport<SetWingCamberBiasFn>(LibraryHandle, TEXT("b2f_math_set_wing_camber_bias"));
    SetSolverQualityHook = LoadExport<SetSolverQualityFn>(LibraryHandle, TEXT("b2f_math_set_solver_quality"));
    SetWakeResolutionHook = LoadExport<SetWakeResolutionFn>(LibraryHandle, TEXT("b2f_math_set_wake_resolution"));
    SetAeroDetailHook = LoadExport<SetAeroDetailFn>(LibraryHandle, TEXT("b2f_math_set_aero_detail"));
    SetWakeModelHook = LoadExport<SetWakeModelFn>(LibraryHandle, TEXT("b2f_math_set_wake_model"));
    SetStripResolutionHook = LoadExport<SetStripResolutionFn>(LibraryHandle, TEXT("b2f_math_set_strip_resolution"));
    GetStripCountHook = LoadExport<GetStripCountFn>(LibraryHandle, TEXT("b2f_math_get_strip_count"));
    if (!SetWingCamberBiasHook)
        UE_LOG(LogTemp, Warning, TEXT("Airfoil bias unavailable in this physics library; rebuild the Haskell backend."));
    GetTailFields = LoadExport<GetTailFieldsFn>(LibraryHandle, TEXT("b2f_math_get_tail_fields"));
    GetBodyFields = LoadExport<GetBodyFieldsFn>(LibraryHandle, TEXT("b2f_math_get_body_fields"));
    GetTailBend = LoadExport<GetTailBendFn>(LibraryHandle, TEXT("b2f_math_get_tail_bend"));
    GetTailBendShape = LoadExport<GetTailBendShapeFn>(LibraryHandle, TEXT("b2f_math_get_tail_bend_shape"));
    TransportAirfieldsHook = LoadExport<TransportAirfieldsFn>(LibraryHandle, TEXT("b2f_math_transport_airfields"));
    SetStripWindHook = LoadExport<SetStripWindFn>(LibraryHandle, TEXT("b2f_math_set_strip_wind"));
    SetWingModelHook = LoadExport<SetWingModelFn>(LibraryHandle, TEXT("b2f_math_set_wing_model"));
    GetModelMassKgHook = LoadExport<GetModelMassKgFn>(LibraryHandle, TEXT("b2f_math_get_model_mass_kg"));
    SetPropulsionHook = LoadExport<SetPropulsionFn>(LibraryHandle, TEXT("b2f_math_set_propulsion"));
    GetModelSolversHook = LoadExport<GetModelSolversFn>(LibraryHandle, TEXT("b2f_math_get_model_solvers"));
    GetGearboxElevonsHook = LoadExport<GetGearboxElevonsFn>(LibraryHandle, TEXT("b2f_math_get_gearbox_elevons"));
    SetVtailMixHook = LoadExport<SetVtailMixFn>(LibraryHandle, TEXT("b2f_math_set_vtail_mix"));
    SetArticulationHook = LoadExport<SetArticulationFn>(LibraryHandle, TEXT("b2f_math_set_articulation"));
    GetArticulationHook = LoadExport<GetArticulationFn>(LibraryHandle, TEXT("b2f_math_get_articulation"));
    GetMassProperties = LoadExport<MassPropertiesFn>(LibraryHandle, TEXT("b2f_math_get_mass_properties"));
    GetWakeLoops = LoadExport<GetWakeLoopsFn>(LibraryHandle, TEXT("b2f_math_get_wake_loops"));
    GetWakeField = LoadExport<GetWakeFieldFn>(LibraryHandle, TEXT("b2f_math_get_wake_field"));
    if (!GetWingShape)
        UE_LOG(LogTemp, Warning, TEXT("Wing deformation unavailable: rebuild the Haskell backend for wing-shape telemetry."));
    if (!GetWingForces)
        UE_LOG(LogTemp, Warning, TEXT("Per-strip wing forces unavailable: rebuild the Haskell backend for force-driven audio."));
    if (!AbiVersion || !RuntimeInit || !RuntimeShutdown || !CreateFirmwareVehicle ||
        !DestroyFirmwareVehicle || !StepFirmwareVehicle || !ReconfigureFirmwareVehicle || !GetMassProperties ||
        !GetWingFields || !SetStripWindHook || !TransportAirfieldsHook || !GetTailIncidence ||
        !GetExternalForce || !SetMassFrameHook)
    {
        Status = TEXT("Haskell math backend has an incomplete C ABI");
        UE_LOG(LogTemp, Error, TEXT("%s"), *Status);
        Unload();
        return false;
    }
    const uint32 FoundVersion = AbiVersion();
    if (FoundVersion != B2F_MATH_ABI_VERSION)
    {
        Status = FString::Printf(TEXT("Physics ABI %u; expected %u. Rebuild and restart the game."),
                                 FoundVersion, B2F_MATH_ABI_VERSION);
        UE_LOG(LogTemp, Error, TEXT("%s Library: %s"), *Status, *LibraryPath);
        Unload();
        return false;
    }

    bRuntimeInitialized = RuntimeInit() != 0;
    if (!bRuntimeInitialized)
    {
        Status = TEXT("Haskell runtime initialization failure");
        UE_LOG(LogTemp, Error, TEXT("%s"), *Status);
        Unload();
        return false;
    }

    // Prototype flight hardware, in wing-hinge units: the former 2 Nm drive
    // stalled under the 1.44 m wing's load. This is a provisional vehicle setup,
    // not a force multiplier. The firmware still feels every aerodynamic load.
    B2F_FirmwareConfig FlightConfig{};
    FlightConfig.servo_no_load_speed_deg_s = 857;
    FlightConfig.servo_stall_torque_nm = 0.735;
    FlightConfig.servo_backdrive_deg_s_nm = 20;
    FlightConfig.battery_voltage = 8.4;
    FlightConfig.battery_resistance_ohm = .08;
    FlightConfig.battery_capacity_ah = 1.3;
    Context = CreateFirmwareVehicle(&FlightConfig);
    if (!Context)
    {
        Status = TEXT("Haskell math backend could not create a firmware vehicle context");
        UE_LOG(LogTemp, Error, TEXT("%s"), *Status);
        Unload();
        return false;
    }

    Status = TEXT("Haskell firmware backend ready");
    UE_LOG(LogTemp, Display, TEXT("%s: ABI=%u library=%s"), *Status, FoundVersion, *LibraryPath);
    return true;
#endif
}

void FBorn2FlapMathBridge::Unload()
{
    if (Context && DestroyFirmwareVehicle)
    {
        DestroyFirmwareVehicle(Context);
    }
    Context = nullptr;
    if (bRuntimeInitialized && LibraryHandle && RuntimeShutdown)
    {
        RuntimeShutdown();
    }
    bRuntimeInitialized = false;
    RuntimeShutdown = nullptr;
    DestroyFirmwareVehicle = nullptr;
    StepFirmwareVehicle = nullptr;
    SetWindPhaseNoise = nullptr;
    ReconfigureFirmwareVehicle = nullptr;
    GetWingShape = nullptr;
    GetWingMembrane = nullptr;
    GetMassProperties = nullptr;
    GetWingForces = nullptr;
    GetWingFields = nullptr;
    GetWingLoads = nullptr;
    GetTailIncidence = nullptr;
    GetExternalForce = nullptr;
    SetMassFrameHook = nullptr;
    SetWingCamberBiasHook = nullptr;
    GetTailFields = nullptr;
    GetBodyFields = nullptr;
    GetTailBend = nullptr;
    GetTailBendShape = nullptr;
    SetStripWindHook = nullptr;
    TransportAirfieldsHook = nullptr;
    SetWingModelHook = nullptr;
    GetModelMassKgHook = nullptr;
    SetPropulsionHook = nullptr;
    GetModelSolversHook = nullptr;
    GetGearboxElevonsHook = nullptr;
    SetVtailMixHook = nullptr;
    SetArticulationHook = nullptr;
    GetArticulationHook = nullptr;
    GetWakeLoops = nullptr;
    GetWakeField = nullptr;
    if (LibraryHandle)
    {
        // The process owns the loader reference, not this aircraft.
        LibraryHandle = nullptr;
    }
}

bool FBorn2FlapMathBridge::Step(
    const B2F_PilotInput& Pilot, const B2F_BodyState& Body, B2F_FirmwareOutput& Output) const
{
    return Context && StepFirmwareVehicle &&
        StepFirmwareVehicle(Context, &Pilot, &Body, &Output) != 0;
}

bool FBorn2FlapMathBridge::InjectWindPhaseNoise(double NoiseRadS) const
{
    return Context && SetWindPhaseNoise && SetWindPhaseNoise(Context, NoiseRadS) != 0;
}

bool FBorn2FlapMathBridge::Reconfigure(const B2F_TuningConfig& Tuning) const
{
    return Context && ReconfigureFirmwareVehicle && ReconfigureFirmwareVehicle(Context, &Tuning) != 0;
}
bool FBorn2FlapMathBridge::SetWingModel(uint32_t ModelId) const
{
    return Context && SetWingModelHook && SetWingModelHook(Context, ModelId) != 0;
}
double FBorn2FlapMathBridge::GetModelMassKg(uint32_t ModelId) const
{
    return GetModelMassKgHook ? GetModelMassKgHook(ModelId) : 0.0;
}
bool FBorn2FlapMathBridge::SetPropulsion(uint32_t PropulsionType, const double* MotorConfig,
                                         double AmplitudeDeg, double DihedralDeg, double ElevonVDeg) const
{
    return Context && SetPropulsionHook &&
        SetPropulsionHook(Context, PropulsionType, MotorConfig, AmplitudeDeg, DihedralDeg, ElevonVDeg) != 0;
}
bool FBorn2FlapMathBridge::GetModelSolvers(uint32_t ModelId, char* Buffer, uint32_t BufferSize) const
{
    return GetModelSolversHook && GetModelSolversHook(ModelId, Buffer, BufferSize) != 0;
}
bool FBorn2FlapMathBridge::GetGearboxElevons(double& CommonDeg, double& DifferentialDeg) const
{
    if (!Context || !GetGearboxElevonsHook) return false;
    double Out[2] = { 0.0, 0.0 };
    if (GetGearboxElevonsHook(Context, Out) != 1) return false;
    CommonDeg = Out[0];
    DifferentialDeg = Out[1];
    return true;
}
bool FBorn2FlapMathBridge::SetVtailMix(double AileronMix, double ElevatorMix, double RudderMix) const
{
    return Context && SetVtailMixHook &&
        SetVtailMixHook(Context, AileronMix, ElevatorMix, RudderMix) != 0;
}
bool FBorn2FlapMathBridge::SetArticulation(uint32_t Enabled, double SpringK, double MaxFoldDeg, double EngageDeg) const
{
    return Context && SetArticulationHook &&
        SetArticulationHook(Context, Enabled, SpringK, MaxFoldDeg, EngageDeg) != 0;
}
bool FBorn2FlapMathBridge::GetArticulation(double& LeftDeg, double& RightDeg) const
{
    if (!Context || !GetArticulationHook) return false;
    double Out[2] = { 0.0, 0.0 };
    if (GetArticulationHook(Context, Out) != 1) return false;
    LeftDeg = Out[0];
    RightDeg = Out[1];
    return true;
}
bool FBorn2FlapMathBridge::ReadWingShape(B2F_WingSection* Left, B2F_WingSection* Right) const
{
    // The backend writes one station per configured strip (4..16) and returns that
    // count. Requiring exactly B2F_WING_STATIONS here silently disabled the whole
    // shape upload below full resolution, leaving the GPU wing on its stale/garbage
    // coefficients — the "camber twice the chord" freeze when strips < 16.
    return Context && GetWingShape && GetWingShape(Context, B2F_WING_STATIONS, Left, Right) > 0;
}
bool FBorn2FlapMathBridge::ReadWingMembrane(double* Left, double* Right,
                                            const double* LeftReflex, const double* RightReflex) const
{
    const uint32_t Capacity = B2F_MEMBRANE_CHORD * B2F_WING_STATIONS;
    return Context && GetWingMembrane
        && GetWingMembrane(Context, Capacity, Left, Right, LeftReflex, RightReflex) > 0;
}
bool FBorn2FlapMathBridge::ReadWingForces(double* Left, double* Right) const
{
    return Context && GetWingForces && GetWingForces(Context, B2F_WING_STATIONS, Left, Right) == B2F_WING_STATIONS;
}

bool FBorn2FlapMathBridge::ReadWingFields(B2F_WingField* Left, B2F_WingField* Right) const
{
    return Context && GetWingFields && GetWingFields(Context, B2F_WING_STATIONS, Left, Right) == B2F_WING_STATIONS;
}

bool FBorn2FlapMathBridge::ReadBackWingFields(B2F_WingField* Left, B2F_WingField* Right) const
{
    return Context && GetBackWingFields && GetBackWingFields(Context, B2F_WING_STATIONS, Left, Right) == B2F_WING_STATIONS;
}

bool FBorn2FlapMathBridge::ReadWingLoads(B2F_WingLoads* Left, B2F_WingLoads* Right) const
{
    return Context && GetWingLoads && GetWingLoads(Context, B2F_WING_STATIONS, Left, Right) == B2F_WING_STATIONS;
}

bool FBorn2FlapMathBridge::ReadTailIncidence(double& Degrees) const
{
    return Context && GetTailIncidence && GetTailIncidence(Context, &Degrees) == 1;
}

int32 FBorn2FlapMathBridge::ReadTailFields(B2F_TailField* Fields) const
{
    return Context && GetTailFields ? GetTailFields(Context, B2F_TAIL_PATCHES, Fields) : 0;
}

bool FBorn2FlapMathBridge::ReadFanNormal(FVector& Normal) const
{
    B2F_TailField Fields[B2F_TAIL_PATCHES];
    if (ReadTailFields(Fields) <= 0) return false;
    Normal = FVector(Fields[0].normal[0], Fields[0].normal[1], Fields[0].normal[2]);
    return true;
}

int32 FBorn2FlapMathBridge::ReadBodyFields(B2F_TailField* Fields) const
{
    return Context && GetBodyFields ? GetBodyFields(Context, B2F_BODY_PATCHES, Fields) : 0;
}

bool FBorn2FlapMathBridge::ReadTailBend(double& Q, double& V) const
{
    if (!Context || !GetTailBend)
        return false;
    double Out[2] = { 0.0, 0.0 };
    if (GetTailBend(Context, Out) != 1)
        return false;
    Q = Out[0];
    V = Out[1];
    return true;
}

bool FBorn2FlapMathBridge::ReadTailBendShape(double* Stations, double* Shape) const
{
    return Context && GetTailBendShape &&
        GetTailBendShape(Context, Stations, Shape) == B2F_TAIL_BEND_STATIONS;
}

bool FBorn2FlapMathBridge::ReadRollBalance(double* Values) const
{
#if !PLATFORM_IOS && !PLATFORM_ANDROID
    using ReadFn = int32_t (*)(B2F_MathContext*, double*);
    const auto Read = LibraryHandle ? reinterpret_cast<ReadFn>(FPlatformProcess::GetDllExport(LibraryHandle, TEXT("b2f_math_get_roll_balance"))) : nullptr;
    return Context && Read && Read(Context, Values) != 0;
#else
    return false;
#endif
}

bool FBorn2FlapMathBridge::ReadExternalForce(double* Force) const
{
    return Context && GetExternalForce && GetExternalForce(Context, Force) == 1;
}

bool FBorn2FlapMathBridge::SetMassFrame(double CgX, double PitchInertia, double YawInertia) const
{
    return Context && SetMassFrameHook && SetMassFrameHook(Context, CgX, PitchInertia, YawInertia) == 1;
}

bool FBorn2FlapMathBridge::SetWingCamberBias(double LeftFraction, double RightFraction) const
{
    return Context && SetWingCamberBiasHook && SetWingCamberBiasHook(Context, LeftFraction, RightFraction) == 1;
}

bool FBorn2FlapMathBridge::SetSolverQuality(double Tolerance, int32 MaxIterations) const
{
    return Context && SetSolverQualityHook && SetSolverQualityHook(Context, Tolerance, MaxIterations) == 1;
}

bool FBorn2FlapMathBridge::SetWakeResolution(double ShedHz, double LifespanSeconds) const
{
    return Context && SetWakeResolutionHook && SetWakeResolutionHook(Context, ShedHz, LifespanSeconds) == 1;
}

bool FBorn2FlapMathBridge::SetAeroDetail(int32 Detail) const
{
    return Context && SetAeroDetailHook && SetAeroDetailHook(Context, Detail) == 1;
}

bool FBorn2FlapMathBridge::SetWakeModel(int32 Model) const
{
    return Context && SetWakeModelHook && SetWakeModelHook(Context, Model) == 1;
}

bool FBorn2FlapMathBridge::SetStripResolution(int32 StripCount) const
{
    return Context && SetStripResolutionHook && SetStripResolutionHook(Context, StripCount) == 1;
}

int32 FBorn2FlapMathBridge::GetStripCount() const
{
    return (Context && GetStripCountHook) ? GetStripCountHook(Context) : 0;
}

bool FBorn2FlapMathBridge::SetStripWind(const double* Left, const double* Right) const
{
    return Context && SetStripWindHook && SetStripWindHook(Context, B2F_WING_STATIONS, Left, Right) == 1;
}

bool FBorn2FlapMathBridge::ReadMassProperties(double CgX, B2F_MassProperties& Out) const
{
    return Context && GetMassProperties && GetMassProperties(Context, CgX, &Out) != 0;
}

bool FBorn2FlapMathBridge::TransportAirfields(const FVector& RotationVector) const
{
    const double Rotation[3] = {RotationVector.X, RotationVector.Y, RotationVector.Z};
    return Context && TransportAirfieldsHook && TransportAirfieldsHook(Context, Rotation) == 1;
}

int32 FBorn2FlapMathBridge::ReadWakeLoops(double* Loops, uint32_t Capacity) const
{
    return Context && GetWakeLoops ? GetWakeLoops(Context, Capacity, Loops) : 0;
}

int32 FBorn2FlapMathBridge::ReadWakeField(double* Field, uint32_t Nx, uint32_t Ny, uint32_t Nz,
                                          const double* Origin, const double* Spacing) const
{
    return Context && GetWakeField ? GetWakeField(Context, Nx, Ny, Nz, Origin, Spacing, Field) : 0;
}