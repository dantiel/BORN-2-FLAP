{-# LANGUAGE ForeignFunctionInterface #-}

module Born2Flap.Math.FFI where

import Born2Flap.Math.Types (Vec3(..))
import Born2Flap.Math.Airframe
import Born2Flap.Math.Vehicle
import Born2Flap.Math.LiftField (PressureField(..))
import Born2Flap.Math.Model (WingModel(..), kestrelModel, kestrelLightModel, ravenModel, prototypeModel, turtleModel, aetherMantaModel, duneModel, duneBackModel, arthurModel, mkWingModelN)
import Born2Flap.Math.Planform (shapeChord, shapeTwistRad)
import Born2Flap.Math.Membrane2D (membraneChordPts, solveMembrane)
import Born2Flap.Math.PhaseEnvelope (phaseEnvelope, phaseCoverage)
import Born2Flap.Math.ResponsePhase (rpPhaseError)
import Born2Flap.Math.Firmware
  ( FirmwareParams(..), FlightProfile(..), defaultFirmwareParams, FirmwareState(..)
  , PilotInput(..), defaultPilotInput, pilotToRc )
import Born2Flap.Math.FirmwareVehicle
import Born2Flap.Math.RollDynamics (SolverSpec(..))
import Born2Flap.Math.Wake ( Wake(..), Vortex(..), wakeVelocity )
import Born2Flap.Math.Servo
  ( ServoSpec(..), BatterySpec(..), ServoState(..)
  , defaultServoSpec, defaultBatterySpec
  , servoFromNominal, servoNominalSpeedDegPerSec, servoNominalTorqueNm )
import Born2Flap.Math.Motor
  ( PropulsionType(..), MotorSpec(..), defaultMotorSpec
  , GearboxConfig(..), defaultGearboxConfig )
import Control.Exception (SomeException, catch, evaluate)
import Data.IORef
import Data.List (intercalate)
import Data.Int (Int32)
import Data.Word (Word32)
import Foreign.C.String (CString, peekCString)
import Foreign.C.Types (CDouble(..), CChar(..), CInt(..), CUInt(..))
import Foreign.Marshal.Array (pokeArray, peekArray)
import Foreign.Ptr
import Foreign.StablePtr
import Foreign.Storable
import Born2Flap.Math.ModelCatalog

foreign export ccall "hs_b2f_math_abi_version" b2f_math_abi_version :: IO Word32
foreign export ccall "hs_b2f_math_get_wing_loads" b2f_math_get_wing_loads :: Ptr () -> Word32 -> Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_runtime_init" b2f_math_runtime_init :: IO Int32
foreign export ccall "hs_b2f_math_runtime_shutdown" b2f_math_runtime_shutdown :: IO ()
foreign export ccall "hs_b2f_math_create_default_vehicle" b2f_math_create_default_vehicle :: IO (Ptr ())
foreign export ccall "hs_b2f_math_destroy_vehicle" b2f_math_destroy_vehicle :: Ptr () -> IO ()
foreign export ccall "hs_b2f_math_step_vehicle" b2f_math_step_vehicle :: Ptr () -> Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_create_firmware_vehicle" b2f_math_create_firmware_vehicle :: Ptr () -> IO (Ptr ())
foreign export ccall "hs_b2f_math_destroy_firmware_vehicle" b2f_math_destroy_firmware_vehicle :: Ptr () -> IO ()
foreign export ccall "hs_b2f_math_step_firmware_vehicle" b2f_math_step_firmware_vehicle :: Ptr () -> Ptr () -> Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_set_stabilization" b2f_math_set_stabilization :: Ptr () -> Word32 -> IO Int32
foreign export ccall "hs_b2f_math_set_wind_phase_noise" b2f_math_set_wind_phase_noise :: Ptr () -> Double -> IO Int32
foreign export ccall "hs_b2f_math_reconfigure_firmware_vehicle" b2f_math_reconfigure_firmware_vehicle :: Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_set_wing_model" b2f_math_set_wing_model :: Ptr () -> Word32 -> IO Int32
foreign export ccall "hs_b2f_math_get_model_mass_kg" b2f_math_get_model_mass_kg :: Word32 -> IO Double
foreign export ccall "hs_b2f_math_load_model" b2f_math_load_model :: CString -> IO Int32
foreign export ccall "hs_b2f_math_set_wing_model_by_name" b2f_math_set_wing_model_by_name :: Ptr () -> CString -> IO Int32
foreign export ccall "hs_b2f_math_get_model_count" b2f_math_get_model_count :: IO Word32
foreign export ccall "hs_b2f_math_prime_models" b2f_math_prime_models :: IO ()
foreign export ccall "hs_b2f_math_get_model_name" b2f_math_get_model_name :: Word32 -> Ptr CChar -> Word32 -> IO Int32
foreign export ccall "hs_b2f_math_get_wing_shape" b2f_math_get_wing_shape :: Ptr () -> Word32 -> Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_get_wing_membrane" b2f_math_get_wing_membrane :: Ptr () -> Word32 -> Ptr () -> Ptr () -> Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_set_propulsion" b2f_math_set_propulsion :: Ptr () -> Word32 -> Ptr () -> Double -> Double -> Double -> IO Int32
foreign export ccall "hs_b2f_math_get_gearbox_elevons" b2f_math_get_gearbox_elevons :: Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_set_vtail_mix" b2f_math_set_vtail_mix :: Ptr () -> Double -> Double -> Double -> IO Int32
foreign export ccall "hs_b2f_math_set_articulation" b2f_math_set_articulation :: Ptr () -> Word32 -> Double -> Double -> Double -> IO Int32
foreign export ccall "hs_b2f_math_get_articulation" b2f_math_get_articulation :: Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_get_model_solvers" b2f_math_get_model_solvers :: Word32 -> Ptr CChar -> Word32 -> IO Int32
foreign export ccall "hs_b2f_math_get_wing_forces" b2f_math_get_wing_forces :: Ptr () -> Word32 -> Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_get_wing_fields" b2f_math_get_wing_fields :: Ptr () -> Word32 -> Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_get_back_wing_fields" b2f_math_get_back_wing_fields :: Ptr () -> Word32 -> Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_set_strip_wind" b2f_math_set_strip_wind :: Ptr () -> Word32 -> Ptr () -> Ptr () -> IO Int32

foreign export ccall "hs_b2f_math_transport_airfields" b2f_math_transport_airfields :: Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_get_tail_incidence" b2f_math_get_tail_incidence :: Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_get_hang_state" b2f_math_get_hang_state :: Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_get_tail_fields" b2f_math_get_tail_fields :: Ptr () -> Word32 -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_get_body_fields" b2f_math_get_body_fields :: Ptr () -> Word32 -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_get_wake_loops" b2f_math_get_wake_loops :: Ptr () -> Word32 -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_get_wake_field" b2f_math_get_wake_field :: Ptr () -> Word32 -> Word32 -> Word32 -> Ptr () -> Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_get_tail_bend" b2f_math_get_tail_bend :: Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_get_tail_bend_shape" b2f_math_get_tail_bend_shape :: Ptr () -> Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_get_external_force" b2f_math_get_external_force :: Ptr () -> Ptr () -> IO Int32
foreign export ccall "hs_b2f_math_set_mass_frame" b2f_math_set_mass_frame :: Ptr () -> Double -> Double -> Double -> IO Int32
foreign export ccall "hs_b2f_math_set_wing_camber_bias" b2f_math_set_wing_camber_bias :: Ptr () -> Double -> Double -> IO Int32
foreign export ccall "hs_b2f_math_set_solver_quality" b2f_math_set_solver_quality :: Ptr () -> Double -> Int32 -> IO Int32
foreign export ccall "hs_b2f_math_set_wake_resolution" b2f_math_set_wake_resolution :: Ptr () -> Double -> Double -> IO Int32
foreign export ccall "hs_b2f_math_set_strip_resolution" b2f_math_set_strip_resolution :: Ptr () -> Int32 -> IO Int32
foreign export ccall "hs_b2f_math_set_aero_detail" b2f_math_set_aero_detail :: Ptr () -> Int32 -> IO Int32
foreign export ccall "hs_b2f_math_set_wake_model" b2f_math_set_wake_model :: Ptr () -> Int32 -> IO Int32
foreign export ccall "hs_b2f_math_get_strip_count" b2f_math_get_strip_count :: Ptr () -> IO Int32

-- Additive ABI extension; fractions of chord, not force multipliers.
b2f_math_set_wing_camber_bias :: Ptr () -> Double -> Double -> IO Int32
b2f_math_set_wing_camber_bias pointer left right
  | pointer == nullPtr || any (\v -> isNaN v || isInfinite v || abs v > 0.01) [left,right] = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      modifyIORef' ref (\context -> context {fwcState=(fwcState context)
        {fvWingCamberBias=(left,right),fvTangent=Nothing}})
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- Tune the coupled Newton solve's accuracy/effort trade-off. `tolerance` is
-- the residual max-abs norm threshold (physical units, e.g. 1e-7 maximum,
-- 1e-5 balanced, 1e-4 fast) and `maxIterations` the iteration budget (default
-- 20). Invalidating the cached tangent forces a fresh Jacobian on the next
-- step, so the new accuracy applies immediately. Read-only w.r.t. the flight
-- state: it only changes convergence behaviour, never the physical model.
b2f_math_set_solver_quality :: Ptr () -> Double -> Int32 -> IO Int32
b2f_math_set_solver_quality pointer tolerance maxIterations
  | pointer == nullPtr || isNaN tolerance || isInfinite tolerance
      || tolerance <= 0 || tolerance > 1e-2 || maxIterations < 1 || maxIterations > 200 = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      modifyIORef' ref (\context -> context {fwcState=(fwcState context)
        {fvSolverSpec=SolverSpec tolerance (fromIntegral maxIterations),fvTangent=Nothing}})
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- Configure the free-wake resolution independently of the main solver rate.
-- `shedHz` is the vortex-loop emission rate (60 = baseline, 30 = coarse, 15 =
-- very coarse); `lifespan` is the seconds a loop survives before age
-- truncation (1.0 = baseline, 0.5 = coarse). Lowering either coarsens the near
-- wake: it is a physically-motivated resolution lever (the near wake dominates
-- the induced field), not an empirical damping. The live wake carries its own
-- copy of these two values, so the change is purely additive to the state and
-- applies from the next step. Read-only w.r.t. the flight state.
b2f_math_set_wake_resolution :: Ptr () -> Double -> Double -> IO Int32
b2f_math_set_wake_resolution pointer shedHz lifespan
  | pointer == nullPtr || isNaN shedHz || isInfinite shedHz
      || isNaN lifespan || isInfinite lifespan
      || shedHz < 1 || shedHz > 480 || lifespan < 0.05 || lifespan > 10 = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      modifyIORef' ref (\context -> context {fwcState=(fwcState context)
        {fvWake=(fvWake (fwcState context)){wakeShedHz=shedHz, wakeLifespan=lifespan}}})
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- Set the active spanwise strip resolution (4..16). This rebuilds the wing
-- model's station + elastic tables at the new resolution and re-initialises the
-- left/right strip memory, so the coupled solve iterates over `n` strips
-- instead of the full 16. Lower n cuts the dominant per-strip aero cost roughly
-- linearly (16->8 ~ -50% Newton cost); the inboard strips are kept (root->tip),
-- so the spanwise lift/moment distribution stays representative. Read-only
-- w.r.t. the flight state beyond the resolution itself.
b2f_math_set_strip_resolution :: Ptr () -> Int32 -> IO Int32
b2f_math_set_strip_resolution pointer nRaw
  | pointer == nullPtr || nRaw < 4 || nRaw > fromIntegral stripCount = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      modifyIORef' ref (\context ->
        let n = fromIntegral nRaw
            model = fwcModel context
            model' = mkWingModelN n (wmName model) (wmWing model) (wmSpars model) (wmMassKg model)
            modelBack' = fmap (\m -> mkWingModelN n (wmName m) (wmWing m) (wmSpars m) (wmMassKg m)) (fwcModelBack context)
            state = fwcState context
        in context { fwcModel = model', fwcModelBack = modelBack', fwcMass = wmMassKg model'
                   , fwcState = state { fvStripCount = n
                                      , fvLeftStrips = initialStripsN n
                                      , fvRightStrips = initialStripsN n
                                      , fvBackStripsL = initialStripsN n
                                      , fvBackStripsR = initialStripsN n
                                      , fvTangent = Nothing } })
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- Set the unsteady aerodynamic fidelity tier (0..2). Higher tiers enable
-- progressively more expensive lagged/relaxed strip state:
--   0 = steady — Wagner circulation memory off, LEV/separation/camber snap;
--   1 = unsteady circulation + LEV relaxation, steady separation + camber;
--   2 = full — Wagner + LEV + stall hysteresis + membrane camber lag (default).
-- Tier 0 drops the most exp() lag evaluations per strip (cheap "reduce
-- realism" lever for weak devices). Read-only w.r.t. the flight state beyond
-- the tier itself.
b2f_math_set_aero_detail :: Ptr () -> Int32 -> IO Int32
b2f_math_set_aero_detail pointer detail
  | pointer == nullPtr || detail < 0 || detail > 2 = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      modifyIORef' ref (\context -> context { fwcState = (fwcState context) { fvAeroDetail = fromIntegral detail } })
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- Set the free-wake fidelity tier (0..2): 0 = off (no shedding, closed-form
-- induced field), 1 = coarse (shed + visualize loops, skip the Biot-Savart
-- induced-velocity injection), 2 = full (default — inject the near-wake field).
-- Coarse cuts the dominant O(vortices x strips) kernel entirely while keeping
-- the F5 loop visual alive; off additionally drops loop bookkeeping.
b2f_math_set_wake_model :: Ptr () -> Int32 -> IO Int32
b2f_math_set_wake_model pointer model
  | pointer == nullPtr || model < 0 || model > 2 = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      modifyIORef' ref (\context -> context { fwcState = (fwcState context) { fvWakeModel = fromIntegral model } })
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- Query the active spanwise strip resolution (4..16). The host uses this to
-- size its per-strip telemetry/input buffers after a resolution change.
b2f_math_get_strip_count :: Ptr () -> IO Int32
b2f_math_get_strip_count pointer
  | pointer == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      context <- readIORef ref
      pure (fromIntegral (length (fvLeftStrips (fwcState context))))
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- Enable simultaneous angular force evaluation using the host's actual tensor.
-- Existing prescribed-pitch/yaw wind tunnels leave this extension unset.
b2f_math_set_mass_frame :: Ptr () -> Double -> Double -> Double -> IO Int32
b2f_math_set_mass_frame pointer cgX iy iz
  | pointer == nullPtr || any (\v -> isNaN v || isInfinite v) [cgX,iy,iz]
      || abs cgX > 1 || iy <= 0 || iz <= 0 = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      modifyIORef' ref (\context -> context { fwcState = (fwcState context)
        { fvMassFrame = Just (cgX,iy,iz), fvTangent = Nothing } })
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- Host-equivalent force also contains added-mass, recoil and gravity terms;
-- those are not surface forces and must not be moved to an aerodynamic arm.
foreign export ccall "hs_b2f_math_get_roll_balance" b2f_math_get_roll_balance :: Ptr () -> Ptr () -> IO Int32
b2f_math_get_roll_balance :: Ptr () -> Ptr () -> IO Int32
b2f_math_get_roll_balance pointer output
  | pointer == nullPtr || output == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      context <- readIORef ref
      let values = fvRollBalance (fwcState context)
      sequence_ [pokeElemOff (castPtr output :: Ptr CDouble) i (CDouble v) | (i,v) <- zip [0..7] values]
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

b2f_math_get_external_force :: Ptr () -> Ptr () -> IO Int32
b2f_math_get_external_force pointer output
  | pointer == nullPtr || output == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      context <- readIORef ref
      let Vec3 fx fy fz = fvExternalForce (fwcState context)
          values = [fx,fy,fz]
      if any (\v -> isNaN v || isInfinite v) values then pure 0 else do
        sequence_ [pokeElemOff (castPtr output :: Ptr CDouble) i (CDouble v) | (i,v) <- zip [0..] values]
        pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

b2f_math_get_tail_fields :: Ptr () -> Word32 -> Ptr () -> IO Int32
b2f_math_get_tail_fields pointer capacity output
  | pointer==nullPtr || output==nullPtr || capacity==0 = pure 0
  | otherwise = run `catch` failure
 where
  run = do
    ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
    context <- readIORef ref
    let fields = fvTailFields (fwcState context)
        xyz (Vec3 a b c) = [a,b,c]
        values = concatMap (\f -> concatMap xyz [tfPosition f,tfNormal f,tfVelocity f,
                    tfLift f,tfPressure f,tfDrag f,tfMoment f]) fields
        n = length fields
    if n==0 || fromIntegral n > capacity || not(all (\v -> not(isNaN v || isInfinite v)) values) then pure 0 else do
      sequence_ [pokeElemOff (castPtr output :: Ptr CDouble) i (CDouble v) | (i,v)<-zip [0..] values]
      pure (fromIntegral n)
  failure :: SomeException -> IO Int32
  failure _ = pure 0

-- Lifting-body (manta fuselage membrane) force diagnostics. Same TailField
-- layout as the tail: position, normal, flow, lift, pressure, drag, moment.
-- Empty (0 patches) for non-manta models. Additive ABI extension.
b2f_math_get_body_fields :: Ptr () -> Word32 -> Ptr () -> IO Int32
b2f_math_get_body_fields pointer capacity output
  | pointer==nullPtr || output==nullPtr || capacity==0 = pure 0
  | otherwise = run `catch` failure
 where
  run = do
    ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
    context <- readIORef ref
    let fields = fvBodyFields (fwcState context)
        xyz (Vec3 a b c) = [a,b,c]
        values = concatMap (\f -> concatMap xyz [tfPosition f,tfNormal f,tfVelocity f,
                    tfLift f,tfPressure f,tfDrag f,tfMoment f]) fields
        n = length fields
    if n==0 || fromIntegral n > capacity || not(all (\v -> not(isNaN v || isInfinite v)) values) then pure 0 else do
      sequence_ [pokeElemOff (castPtr output :: Ptr CDouble) i (CDouble v) | (i,v)<-zip [0..] values]
      pure (fromIntegral n)
  failure :: SomeException -> IO Int32
  failure _ = pure 0

-- ── Free-wake visualization (additive ABI v27) ────────────────────────────
-- b2f_math_get_wake_loops: the live unsteady near-wake as closed 4-corner
-- vortex loops, body frame. Each loop is 14 doubles: four corners (x,y,z),
-- circulation Γ [m²/s], age [s]. Returns the loop count written (0 on fail).
b2f_math_get_wake_loops :: Ptr () -> Word32 -> Ptr () -> IO Int32
b2f_math_get_wake_loops pointer capacity output
  | pointer == nullPtr || output == nullPtr || capacity == 0 = pure 0
  | otherwise = run `catch` failure
 where
  run = do
    ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
    context <- readIORef ref
    let loops = wakeVortices (fvWake (fwcState context))
        xyz (Vec3 a b c) = [a, b, c]
        values = concatMap (\v -> concatMap xyz (vortexCorners v) ++ [vortexGamma v, vortexAge v]) loops
        n = length loops
    if n == 0 || fromIntegral n > capacity || not (all (\x -> not (isNaN x || isInfinite x)) values) then pure 0 else do
      sequence_ [pokeElemOff (castPtr output :: Ptr CDouble) i (CDouble v) | (i, v) <- zip [0..] values]
      pure (fromIntegral n)
  failure :: SomeException -> IO Int32
  failure _ = pure 0

-- b2f_math_get_wake_field: sample the wake-induced velocity (body frame, m/s)
-- on an nx×ny×nz grid from `origin` with `spacing`, x-major. Writes 3 doubles
-- per probe; returns the probe count written (0 on fail).
b2f_math_get_wake_field :: Ptr () -> Word32 -> Word32 -> Word32 -> Ptr () -> Ptr () -> Ptr () -> IO Int32
b2f_math_get_wake_field pointer nx ny nz originPointer spacingPointer output
  | pointer == nullPtr || originPointer == nullPtr || spacingPointer == nullPtr
      || output == nullPtr || nx == 0 || ny == 0 || nz == 0 = pure 0
  | otherwise = run `catch` failure
 where
  run = do
    ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
    context <- readIORef ref
    origin <- mapM (peekElemOff (castPtr originPointer :: Ptr CDouble)) [0..2]
    spacing <- mapM (peekElemOff (castPtr spacingPointer :: Ptr CDouble)) [0..2]
    let readVec (CDouble a : CDouble b : CDouble c : _) = Vec3 a b c
        readVec _ = zeroVec
        Vec3 ox oy oz = readVec origin
        Vec3 dx dy dz = readVec spacing
        ni = fromIntegral nx :: Int
        nj = fromIntegral ny :: Int
        nk = fromIntegral nz :: Int
        points = [ Vec3 (ox + dx * fromIntegral i) (oy + dy * fromIntegral j) (oz + dz * fromIntegral k)
                 | k <- [0 .. nk - 1], j <- [0 .. nj - 1], i <- [0 .. ni - 1] ]
        values = concatMap (\(Vec3 a b c) -> [a, b, c]) (map (wakeVelocity (fvWake (fwcState context))) points)
        n = ni * nj * nk
    if not (all (\x -> not (isNaN x || isInfinite x)) values) then pure 0 else do
      sequence_ [pokeElemOff (castPtr output :: Ptr CDouble) i (CDouble v) | (i, v) <- zip [0..] values]
      pure (fromIntegral n)
  failure :: SomeException -> IO Int32
  failure _ = pure 0

-- Read the angle used for the common tail force; the host must not duplicate
-- the controller's throttle/pitch mix in its animation. The tail is FIXED to
-- the fuselage and rotates with it: its actual incidence is the mounting trim
-- PLUS the elevator stick's tail-servo command, for every model.
b2f_math_get_tail_incidence :: Ptr () -> Ptr () -> IO Int32
b2f_math_get_tail_incidence pointer output
  | pointer==nullPtr || output==nullPtr = pure 0
  | otherwise = run `catch` failure
 where
  run = do
    ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
    context <- readIORef ref
    let angle = fvTailIncidenceDeg (fwcState context)
    if isNaN angle || isInfinite angle then pure 0 else do
      poke (castPtr output :: Ptr CDouble) (CDouble angle)
      pure 1
  failure :: SomeException -> IO Int32
  failure _ = pure 0

-- | Gearbox split-elevon deflection (additive ABI v24). Writes two doubles
-- [common_incidence_deg, differential_deg] — the tail-only control the solver
-- derived from pitch/roll/yaw stick. The host renders each elevon as its
-- static V-angle (b2f_math_set_propulsion elevon V) plus common ± differential.
b2f_math_get_gearbox_elevons :: Ptr () -> Ptr () -> IO Int32
b2f_math_get_gearbox_elevons pointer output
  | pointer==nullPtr || output==nullPtr = pure 0
  | otherwise = run `catch` failure
 where
  run = do
    ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
    context <- readIORef ref
    let common = fvTailIncidenceDeg (fwcState context)
        differential = fvElevonDifferentialDeg (fwcState context)
    if (isNaN common || isInfinite common || isNaN differential || isInfinite differential)
      then pure 0
      else do
        poke (castPtr output :: Ptr CDouble) (CDouble common)
        pokeElemOff (castPtr output :: Ptr CDouble) 1 (CDouble differential)
        pure 1
  failure :: SomeException -> IO Int32
  failure _ = pure 0

-- | Configure the articulated wrist fold (additive ABI v26). @enabled@ turns
-- the fold DOF on/off; @springK@ [N·m/rad] is the wrist torsional stiffness;
-- @maxFoldDeg@ is the fold clamp (droop positive); @engageDeg@ is the
-- engagement flap angle [deg] NEGATED — the fold begins at @flapDeg = -engageDeg@
-- (negative engageDeg => the fold engages ABOVE the horizontal, i.e. during
-- dihedral/upstroke). Returns 1 on success. The loop state's tangent is reset
-- so the new geometry starts fresh.
b2f_math_set_articulation :: Ptr () -> Word32 -> Double -> Double -> Double -> IO Int32
b2f_math_set_articulation pointer enabled springK maxFoldDeg engageDeg
  | pointer == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      contextRef <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      modifyIORef' contextRef $ \context ->
        let st = fwcState context
            newState = st
              { fvArticulated = enabled /= 0
              , fvFoldSpringK = clampRange 0.001 10 springK
              , fvFoldMaxDeg = clampRange 0 90 maxFoldDeg
              , fvFoldEngageDeg = clampRange (-90) 90 engageDeg
              , fvFoldLeftRad = 0
              , fvFoldRightRad = 0
              , fvTangent = Nothing
              }
        in context { fwcState = newState }
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- | Read the solved wrist fold angles [left_deg, right_deg] (droop positive).
-- Returns 1 on success. The host renders the wrist hinge from these two values.
b2f_math_get_articulation :: Ptr () -> Ptr () -> IO Int32
b2f_math_get_articulation pointer output
  | pointer == nullPtr || output == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      context <- readIORef ref
      let st = fwcState context
          values = [fvFoldLeftRad st * 180 / pi, fvFoldRightRad st * 180 / pi]
      if any (\x -> isNaN x || isInfinite x) values then pure 0 else do
        sequence_ [pokeElemOff (castPtr output :: Ptr CDouble) i (CDouble x) | (i,x) <- zip [0..] values]
        pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- Flexible manta tail bend state: [0] = tip deflection q [m] (out-of-plane,
-- tip-up +), [1] = tip deflection rate v [m/s]. The host bends the tail
-- membrane by w(s) = q · φ(s) along the +Z local normal, where φ(s) is the
-- first cantilever mode read via b2f_math_get_tail_bend_shape.
b2f_math_get_tail_bend :: Ptr () -> Ptr () -> IO Int32
b2f_math_get_tail_bend pointer output
  | pointer == nullPtr || output == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      context <- readIORef ref
      let q = fvTailBendQ (fwcState context)
          v = fvTailBendV (fwcState context)
          values = [q, v]
      if any (\x -> isNaN x || isInfinite x) values then pure 0 else do
        sequence_ [pokeElemOff (castPtr output :: Ptr CDouble) i (CDouble x) | (i,x) <- zip [0..] values]
        pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- First cantilever bend-mode shape φ(s) of the flexible manta tail, static per
-- model (the host may read it once). stations_m and shape each receive the same
-- count of doubles: stations_m[i] = spanwise distance from the tail root [m],
-- shape[i] = φ (0 at the root, 1 at the tip). Returns the count written (33).
b2f_math_get_tail_bend_shape :: Ptr () -> Ptr () -> Ptr () -> IO Int32
b2f_math_get_tail_bend_shape pointer stationsOut shapeOut
  | pointer == nullPtr || stationsOut == nullPtr || shapeOut == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      _ <- readIORef ref
      let (_, bendShape, _, _, _, _, _) = mantaTailFlexTable
          stations = 0 : mantaTailFlexStations
          shape = 0 : bendShape
          n = length stations
      sequence_ [pokeElemOff (castPtr stationsOut :: Ptr CDouble) i (CDouble x) | (i,x) <- zip [0..] stations]
      sequence_ [pokeElemOff (castPtr shapeOut :: Ptr CDouble) i (CDouble x) | (i,x) <- zip [0..] shape]
      pure (fromIntegral n)
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- Fuselage shoulder-hinge pendulum state. The fuselage is ALWAYS hung from
-- the wing plane: [0] = hang angle (fuselage roll RELATIVE to the wing
-- plane) [rad], [1] = its rate [rad/s]. The host renders the fuselage/tail
-- mesh rotated by this angle about the body X axis.
b2f_math_get_hang_state :: Ptr () -> Ptr () -> IO Int32
b2f_math_get_hang_state pointer output
  | pointer == nullPtr || output == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      context <- readIORef ref
      let delta = fvHangDelta (fwcState context)
          rate = fvHangDeltaRate (fwcState context)
          values = [delta,rate]
      if any (\v -> isNaN v || isInfinite v) values then pure 0 else do
        sequence_ [pokeElemOff (castPtr output :: Ptr CDouble) i (CDouble v) | (i,v) <- zip [0..] values]
        pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- Correct the predicted body basis to the authoritative host attitude. This
-- re-expresses field directions and fixed air anchors in the new body basis;
-- it does not change wing geometry or motion.
b2f_math_transport_airfields :: Ptr () -> Ptr () -> IO Int32
b2f_math_transport_airfields pointer rotationPointer
  | pointer==nullPtr || rotationPointer==nullPtr = pure 0
  | otherwise = run `catch` failure
 where
  run = do
    values <- mapM (peekElemOff (castPtr rotationPointer :: Ptr CDouble)) [0..2]
    let vector=case values of [CDouble a,CDouble b,CDouble c] -> Vec3 a b c; _ -> zeroVec
        size=magnitude vector
    if isNaN size || isInfinite size then pure 0 else do
      ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
      context <- readIORef ref
      let next=transportAirfields vector (fwcState context)
      writeIORef ref (context {fwcState=next})
      pure 1
  failure :: SomeException -> IO Int32
  failure _ = pure 0

-- Read the same solved per-strip force decomposition used by the mechanics.
-- Validate both arrays before writing either; diagnostics never advance state.
b2f_math_get_wing_loads :: Ptr () -> Word32 -> Ptr () -> Ptr () -> IO Int32
b2f_math_get_wing_loads pointer capacity leftPointer rightPointer
  | pointer == nullPtr || leftPointer == nullPtr || rightPointer == nullPtr
      || capacity < fromIntegral stripCount = pure 0
  | otherwise = run `catch` failure
 where
  run = do
    ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
    context <- readIORef ref
    let state = fwcState context
        n = length (fvLeftStrips state)
        xyz (Vec3 a b c) = [a,b,c]
        values = concatMap (\s -> concatMap xyz
          [addVec (stripLift s) (addVec (stripDrag s) (stripPressure s)), stripDrag s, stripMoment s])
        left = values (fvLeftStrips state)
        right = values (fvRightStrips state)
        valid xs = length xs == n*9 && all (\v -> not (isNaN v || isInfinite v)) xs
        write p xs = sequence_ [pokeElemOff (castPtr p :: Ptr CDouble) i (CDouble v) | (i,v)<-zip [0..] xs]
    if not (valid left && valid right) then pure 0 else do
      write leftPointer left
      write rightPointer right
      pure (fromIntegral n)
  failure :: SomeException -> IO Int32
  failure _ = pure 0

-- Additive ABI-16 extensions: existing input/output layouts are unchanged.
b2f_math_get_wing_fields :: Ptr () -> Word32 -> Ptr () -> Ptr () -> IO Int32
b2f_math_get_wing_fields pointer capacity leftPointer rightPointer
  | pointer == nullPtr || leftPointer == nullPtr || rightPointer == nullPtr
      || capacity < fromIntegral stripCount = pure 0
  | otherwise = run `catch` failure
 where
  run = do
    ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
    context <- readIORef ref
    let state = fwcState context
        n = length (fvLeftStrips state)
        xyz (Vec3 a b c) = [a,b,c]
        values = concatMap (\s -> concatMap xyz
          [stripPosition s, stripNormal s, stripLift s, stripPressure s,
           stripAirVelocity s, fieldDisplacement (stripPressureField s),
           fieldDirection (stripPressureField s)])
        left = values (fvLeftStrips state)
        right = values (fvRightStrips state)
        valid xs = length xs == n*21 && all (\v -> not (isNaN v || isInfinite v)) xs
        write p xs = sequence_ [pokeElemOff (castPtr p :: Ptr CDouble) i (CDouble v) | (i,v)<-zip [0..] xs]
    if not (valid left && valid right) then pure 0 else do
      write leftPointer left
      write rightPointer right
      pure (fromIntegral n)
  failure :: SomeException -> IO Int32
  failure _ = pure 0

-- | Back wing pair (four-wing ornithopters) strip fields — identical 21-double
-- layout to 'b2f_math_get_wing_fields', read from the back pair's own strip
-- solver memory ('fvBackStripsL' / 'fvBackStripsR'). For two-wing models the
-- back strips remain at their initial (unstepped) state; the host gates the F5
-- read on the dune model. Additive: no struct-layout change.
b2f_math_get_back_wing_fields :: Ptr () -> Word32 -> Ptr () -> Ptr () -> IO Int32
b2f_math_get_back_wing_fields pointer capacity leftPointer rightPointer
  | pointer == nullPtr || leftPointer == nullPtr || rightPointer == nullPtr
      || capacity < fromIntegral stripCount = pure 0
  | otherwise = run `catch` failure
 where
  run = do
    ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
    context <- readIORef ref
    let state = fwcState context
        n = length (fvBackStripsL state)
        xyz (Vec3 a b c) = [a,b,c]
        values = concatMap (\s -> concatMap xyz
          [stripPosition s, stripNormal s, stripLift s, stripPressure s,
           stripAirVelocity s, fieldDisplacement (stripPressureField s),
           fieldDirection (stripPressureField s)])
        left = values (fvBackStripsL state)
        right = values (fvBackStripsR state)
        valid xs = length xs == n*21 && all (\v -> not (isNaN v || isInfinite v)) xs
        write p xs = sequence_ [pokeElemOff (castPtr p :: Ptr CDouble) i (CDouble v) | (i,v)<-zip [0..] xs]
    if not (valid left && valid right) then pure 0 else do
      write leftPointer left
      write rightPointer right
      pure (fromIntegral n)
  failure :: SomeException -> IO Int32
  failure _ = pure 0

-- Wind increments relative to the wind already subtracted at the body origin.
-- Validate BOTH arrays before committing any state.
b2f_math_set_strip_wind :: Ptr () -> Word32 -> Ptr () -> Ptr () -> IO Int32
b2f_math_set_strip_wind pointer count leftPointer rightPointer
  | pointer == nullPtr || leftPointer == nullPtr || rightPointer == nullPtr
      || count < 1 || count > fromIntegral stripCount = pure 0
  | otherwise = run `catch` failure
 where
  run = do
    ref <- deRefStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))
    context <- readIORef ref
    let state = fwcState context
        n = length (fvLeftStrips state)
    if fromIntegral count /= n then pure 0 else do
      left <- mapM (peekElemOff (castPtr leftPointer :: Ptr CDouble)) [0..n*3-1]
      right <- mapM (peekElemOff (castPtr rightPointer :: Ptr CDouble)) [0..n*3-1]
      let values = map (\(CDouble v) -> v)
          finite v = not (isNaN v || isInfinite v)
          vectors (a:b:c:rest) = Vec3 a b c : vectors rest
          vectors [] = []
          vectors _ = error "invalid wind vector array"
      if not (all finite (values (left++right))) then pure 0 else do
        let update wind strips = zipWith (\w s -> s {stripWindDelta=w}) (vectors (values wind)) strips
            next = state {fvLeftStrips=update left (fvLeftStrips state), fvRightStrips=update right (fvRightStrips state)}
        writeIORef ref (context {fwcState=next})
        pure 1
  failure :: SomeException -> IO Int32
  failure _ = pure 0

b2f_math_get_wing_shape :: Ptr () -> Word32 -> Ptr () -> Ptr () -> IO Int32
b2f_math_get_wing_shape contextPointer capacity leftPointer rightPointer
  | contextPointer == nullPtr || leftPointer == nullPtr || rightPointer == nullPtr
      || capacity < fromIntegral stripCount = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      contextRef <- deRefStablePtr (castPtrToStablePtr contextPointer :: StablePtr (IORef FwContext))
      context <- readIORef contextRef
      let state = fwcState context
          n = length (fvLeftStrips state)
          wp = wmWing (fwcModel context)
          values strips = concat
            [ let fraction = (fromIntegral i + 0.5) / fromIntegral n
              in [fraction, shapeChord wp fraction, stripBendM s,
                  shapeTwistRad wp fraction, stripTwistAero s, stripCamber s]
            | (i, s) <- zip [0 :: Int ..] strips ]
          left = values (fvLeftStrips state)
          right = values (fvRightStrips state)
          valid xs = length xs == n * 6 && all (\v -> not (isNaN v || isInfinite v)) xs
          write pointer xs = sequence_
            [pokeElemOff (castPtr pointer :: Ptr CDouble) i (CDouble v) | (i,v) <- zip [0..] xs]
      if not (valid left && valid right) then pure 0 else do
        write leftPointer left
        write rightPointer right
        pure (fromIntegral n)
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- | 2D point-to-point tension membrane shape (the "multipoint membrane").
--
-- Returns, per wing, a chordwise x spanwise grid of membrane deflections [m]
-- (row-major: index = span*membraneChordPts + chord) solved by relaxing a
-- tensioned sheet toward the aero targets (bend/twist/camber) plus the
-- leg-driven reflex. Unlike the reduced-order 1D strip shape, this couples
-- every point to its neighbours, so the reflex hinge diffuses smoothly and
-- camber builds as a natural arch with no crease.
b2f_math_get_wing_membrane :: Ptr () -> Word32 -> Ptr () -> Ptr () -> Ptr () -> Ptr () -> IO Int32
b2f_math_get_wing_membrane contextPointer capacity leftPointer rightPointer leftReflexPtr rightReflexPtr
  | contextPointer == nullPtr || leftPointer == nullPtr || rightPointer == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      contextRef <- deRefStablePtr (castPtrToStablePtr contextPointer :: StablePtr (IORef FwContext))
      context <- readIORef contextRef
      let state = fwcState context
          n = length (fvLeftStrips state)
          wp = wmWing (fwcModel context)
          need = n * membraneChordPts
      if capacity < fromIntegral need then pure 0 else do
        lr <- if leftReflexPtr == nullPtr then pure (replicate n 0)
              else map realToFrac <$> peekArray n (castPtr leftReflexPtr :: Ptr CDouble)
        rr <- if rightReflexPtr == nullPtr then pure (replicate n 0)
              else map realToFrac <$> peekArray n (castPtr rightReflexPtr :: Ptr CDouble)
        let grid strips reflex =
              let fracs = [ (fromIntegral i + 0.5) / fromIntegral n | i <- [0 .. n - 1] ]
                  chords = map (shapeChord wp) fracs
                  rootTwist0 = shapeTwistRad wp (head fracs) + stripTwistAero (head strips)
                  rootBend = stripBendM (head strips)
                  bend = map (\s -> stripBendM s - rootBend) strips
                  twist = [ (shapeTwistRad wp (fracs !! i) + stripTwistAero (strips !! i)) - rootTwist0
                          | i <- [0 .. n - 1] ]
                  camber = map stripCamber strips
              in solveMembrane chords bend twist camber reflex
            left = grid (fvLeftStrips state) lr
            right = grid (fvRightStrips state) rr
            ok xs = length xs == need && all (\v -> not (isNaN v || isInfinite v)) xs
            write pointer xs = sequence_
              [ pokeElemOff (castPtr pointer :: Ptr CDouble) i (CDouble v) | (i, v) <- zip [0 ..] xs ]
        if ok left && ok right then do
          write leftPointer left
          write rightPointer right
          pure (fromIntegral n)
        else pure 0
    failure :: SomeException -> IO Int32
    failure _ = pure 0
b2f_math_get_wing_forces :: Ptr () -> Word32 -> Ptr () -> Ptr () -> IO Int32
b2f_math_get_wing_forces contextPointer capacity leftPointer rightPointer
  | contextPointer == nullPtr || leftPointer == nullPtr || rightPointer == nullPtr
      || capacity < fromIntegral stripCount = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      contextRef <- deRefStablePtr (castPtrToStablePtr contextPointer :: StablePtr (IORef FwContext))
      context <- readIORef contextRef
      let state = fwcState context
          n = length (fvLeftStrips state)
          left = fvLeftStripForceMag state
          right = fvRightStripForceMag state
          valid xs = length xs == n && all (\v -> not (isNaN v || isInfinite v)) xs
          write pointer xs = sequence_
            [pokeElemOff (castPtr pointer :: Ptr CDouble) i (CDouble v) | (i, v) <- zip [0 ..] xs]
      if not (valid left && valid right) then pure 0 else do
        write leftPointer left
        write rightPointer right
        pure (fromIntegral n)
    failure :: SomeException -> IO Int32
    failure _ = pure 0
b2f_math_abi_version :: IO Word32
b2f_math_abi_version = pure 33

b2f_math_runtime_init :: IO Int32
b2f_math_runtime_init = pure 1

b2f_math_runtime_shutdown :: IO ()
b2f_math_runtime_shutdown = pure ()

b2f_math_create_default_vehicle :: IO (Ptr ())
b2f_math_create_default_vehicle =
  castStablePtrToPtr <$> (newIORef defaultVehicle >>= newStablePtr)

b2f_math_destroy_vehicle :: Ptr () -> IO ()
b2f_math_destroy_vehicle pointer
  | pointer == nullPtr = pure ()
  | otherwise = freeStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef VehicleState))

b2f_math_step_vehicle :: Ptr () -> Ptr () -> Ptr () -> IO Int32
b2f_math_step_vehicle contextPointer inputPointer outputPointer
  | contextPointer == nullPtr || inputPointer == nullPtr || outputPointer == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      stateRef <- deRefStablePtr (castPtrToStablePtr contextPointer :: StablePtr (IORef VehicleState))
      input <- peekInput inputPointer
      state <- readIORef stateRef
      let (output, nextState) = stepVehicle input state
      writeIORef stateRef nextState
      pokeOutput outputPointer output
      pure (if outputFlags output == 0 then 1 else 0)
    failure :: SomeException -> IO Int32
    failure _ = pure 0

peekInput :: Ptr () -> IO VehicleInput
peekInput pointer = do
  values <- mapM (peekElemOff (castPtr pointer :: Ptr CDouble)) [0 .. 10]
  let doubles = map (\(CDouble value) -> value) values
  case doubles of
    [dt, lvx, lvy, lvz, avx, avy, avz, throttle, roll, pitch, yaw] ->
      pure VehicleInput
        { stepSeconds = dt
        , bodyVelocityMS = Vec3 lvx lvy lvz
        , bodyRatesRadS = Vec3 avx avy avz
        , throttleCommand = throttle
        , rollCommand = roll
        , pitchCommand = pitch
        , yawCommand = yaw
        , groundClearanceM = 1e9  -- legacy path carries no ground info
        , bodyUpB = Vec3 0 0 1    -- legacy path carries no attitude info
        }
    _ -> error "unreachable input layout"

pokeOutput :: Ptr () -> VehicleOutput -> IO ()
pokeOutput pointer output = do
  let Vec3 fx fy fz = totalForceN output
      Vec3 mx my mz = totalMomentNm output
      doubles = [fx, fy, fz, mx, my, mz, totalMechanicalPowerW output, maxSeparation output]
      doublePointer = castPtr pointer :: Ptr CDouble
  sequence_ [pokeElemOff doublePointer index (CDouble value) | (index, value) <- zip [0 ..] doubles]
  pokeByteOff pointer 64 (CInt (fromIntegral (firstStalledElement output)))
  pokeByteOff pointer 68 (CUInt (fromIntegral (outputFlags output)))

-- ── Firmware vehicle ABI (logical channels, selectable components) ─

-- | Mutable firmware-vehicle context: fixed component selection (servo +
-- battery + mixer params) around a mutable loop state.
data FwContext = FwContext
  { fwcParams     :: !FirmwareParams
  , fwcServo      :: !ServoSpec
  , fwcBattery    :: !BatterySpec
  , fwcState      :: !FirmwareVehicleState
  , fwcModel      :: !WingModel  -- ^ the bird's physical model (front wing pair + carbon rods)
  , fwcModelBack  :: !(Maybe WingModel)  -- ^ second (back) wing pair for four-wing ornithopters
  , fwcMass :: !Double
  }

-- | Raw component-selection config (6 doubles, 0 = use default).
data FwConfig = FwConfig
  { cfgServoSpeed        :: !Double
  , cfgStallTorque       :: !Double
  , cfgBackdrive         :: !Double
  , cfgBatteryVoltage    :: !Double
  , cfgBatteryResistance :: !Double
  , cfgBatteryCapacity   :: !Double
  }

-- | Live tuning profile: servo + battery + controller knobs the in-game hangar
-- edits. Every field is an explicit double — the C++ host always sends a
-- complete profile (no \"0 = default\" sentinel).
data TuningConfig = TuningConfig
  { tgServoSpeed        :: !Double  -- ^ no-load slew rate [deg/s]
  , tgStallTorque       :: !Double  -- ^ stall torque [N·m]
  , tgBackdrive         :: !Double  -- ^ backdrive compliance [deg/s per N·m]
  , tgBatteryVoltage    :: !Double  -- ^ nominal voltage [V]
  , tgBatteryResistance :: !Double  -- ^ internal resistance [Ω]
  , tgBatteryCapacity   :: !Double  -- ^ capacity [Ah]
  , tgBatteryCRating    :: !Double  -- ^ continuous discharge rating (C), e.g. 30
  , tgBatteryBurstCRating :: !Double  -- ^ burst discharge rating (C), e.g. 60 = momentarily double
  , tgFlapBaseFreqDh    :: !Double  -- ^ flap frequency ceiling [deci-Hz, 10..200]
  , tgTailElevatorAngleDeg :: !Double  -- ^ physical tail mounting incidence [deg]
  , tgGlideAngleDeg     :: !Double  -- ^ glide incidence [deg]
  , tgStrokeFerocity    :: !Double  -- ^ downstroke ferocity [0..100]
  , tgAileronScale      :: !Double  -- ^ aileron (dihedral) servo authority [0..100]
  , tgElevatorScale     :: !Double  -- ^ elevator (tail) servo authority [0..100]
  , tgFlapCentreDeg     :: !Double  -- ^ flap stroke centre trim (dihedral), like tail elevator [deg]
  , tgBodyMassKg        :: !Double  -- ^ airframe mass [kg], scales the wing planform
  , tgVerticalMountAngleDeg :: !Double  -- ^ real wing mount incidence (nose-up +) [deg]
  , tgReturnFerocity     :: !Double  -- ^ upstroke/return ferocity [0..100] (ABI v15)
  , tgYawScale           :: !Double  -- ^ rudder amplitude differential (YAW SCALE) [0..100] (ABI v18)
  , tgStrokeSkew         :: !Double  -- ^ downstroke centre-skew [-100..+100] (ABI v19)
  , tgReturnSkew         :: !Double  -- ^ upstroke centre-skew [-100..+100] (ABI v19)
  , tgShapeMix           :: !Double  -- ^ square↔pyramidal stroke transmute [0..100] (ABI v20)
  , tgThrottleThrustShapeMix :: !Double  -- ^ throttle→dwell+centre-skew reshaping [0..100] (ABI v20)
  , tgThrottleThrustExpo :: !Double  -- ^ throttle thrust exponential [-100..+100] (ABI v20)
  , tgAileronSkewMix     :: !Double  -- ^ aileron→L/R stroke timing skew [0..100] (ABI v20)
  , tgThrottleSkewRateMix :: !Double  -- ^ throttle slew→stroke skew rate feedback [0..100] (ABI v20)
  , tgAileronSkewRateMix :: !Double  -- ^ aileron slew→L/R skew rate feedback [0..100] (ABI v20)
  , tgElevatorFerocityMix :: !Double  -- ^ elevator→stroke/return ferocity asymmetry [0..100] (ABI v20)
  , tgPhaseShiftDeg       :: !Double  -- ^ front↔back wing-beat phase shift [deg], back leads when + (ABI v32)
  , tgBackStrokeScale     :: !Double  -- ^ back-pair stroke amplitude as % of front [0..100] (ABI v32)
  , tgBackCentreDeg       :: !Double  -- ^ back-pair flap centre trim [deg] (ABI v32)
  , tgBackAileronScale    :: !Double  -- ^ back-pair share of aileron differential [0..100] (ABI v32)
  }

b2f_math_create_firmware_vehicle :: Ptr () -> IO (Ptr ())
b2f_math_create_firmware_vehicle configPointer = do
  config <- if configPointer == nullPtr
              then pure (FwConfig 0 0 0 0 0 0)
              else peekConfig configPointer
  let servo = servoFromNominal
        (servoName defaultServoSpec)
        (posOr (servoNominalSpeedDegPerSec defaultServoSpec) (cfgServoSpeed config))
        (posOr (servoNominalTorqueNm defaultServoSpec) (cfgStallTorque config))
        (posOr (servoBackdriveDegPerSecNm defaultServoSpec) (cfgBackdrive config))
      battery = defaultBatterySpec
        { batteryNominalVoltage = posOr (batteryNominalVoltage defaultBatterySpec) (cfgBatteryVoltage config)
        , batteryInternalResistanceOhm = posOr (batteryInternalResistanceOhm defaultBatterySpec) (cfgBatteryResistance config)
        , batteryCapacityAh = posOr (batteryCapacityAh defaultBatterySpec) (cfgBatteryCapacity config)
        }
      -- Match cadence/amplitude demand to the selected actuator and select
      -- the simulator's RC amplitude/timing/position mixes for this vehicle.
      -- A full stroke at excessive cadence used to saturate the actuator, so
      -- more throttle barely changed its actual motion.
      flightParams = defaultFirmwareParams
        { fwServoSpeedMs = 60000 / servoNominalSpeedDegPerSec servo
        , fwFlapBaseFreqDh = 32
        , fwProfile = (fwProfile defaultFirmwareParams)
            { profThrottleFrequencyMix = 100, profAileronSkewMix = 10
            , profRudderAmplitudeDiff = 100, profRudderFerocityRange = 20
            , profAileronScale = 10, profElevatorScale = 55 }
        }
      context = FwContext flightParams servo battery defaultFirmwareVehicleState kestrelModel Nothing 0.050
  castStablePtrToPtr <$> (newIORef context >>= newStablePtr)

b2f_math_destroy_firmware_vehicle :: Ptr () -> IO ()
b2f_math_destroy_firmware_vehicle pointer
  | pointer == nullPtr = pure ()
  | otherwise = freeStablePtr (castPtrToStablePtr pointer :: StablePtr (IORef FwContext))

-- | LEGACY no-op (ABI-preserved). The former ONDAS "stabilized" master switch
-- gated a phase-lock resonance controller that has been removed: physical
-- resonance is now emergent from the wing's elastic spring model, so there is
-- no stabilization flag to set. The symbol is kept so the host ABI is stable.
b2f_math_set_stabilization :: Ptr () -> Word32 -> IO Int32
b2f_math_set_stabilization contextPointer _enabled
  | contextPointer == nullPtr = pure 0
  | otherwise = pure 1

-- | LEGACY no-op (ABI-preserved). Wind phase noise (eta) only fed the removed
-- phase-lock resonance controller; the read-only response-phase diagnostic
-- takes no injected noise, and the physical spring model is driven by real
-- aerodynamic forcing. The symbol is kept so the host can still link/call it.
b2f_math_set_wind_phase_noise :: Ptr () -> Double -> IO Int32
b2f_math_set_wind_phase_noise contextPointer _noiseRadS
  | contextPointer == nullPtr = pure 0
  | otherwise = pure 1

-- | Select the bird's physical model (wing outline + carbon-rod inventory) by
-- id. This is the per-model configuration hook: a second bird is a new
-- 'WingModel' value registered here, not a code change in the solver. Model 0
-- is the kestrel; unknown ids fall back to the kestrel. Additive ABI extension.
b2f_math_set_wing_model :: Ptr () -> Word32 -> IO Int32
b2f_math_set_wing_model contextPointer modelId
  | contextPointer == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      contextRef <- deRefStablePtr (castPtrToStablePtr contextPointer :: StablePtr (IORef FwContext))
      context <- readIORef contextRef
      let model = modelById modelId
          backModel = if modelId == 7 then Just duneBackModel else Nothing
      writeIORef contextRef context { fwcModel = model, fwcMass = wmMassKg model, fwcModelBack = backModel }
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

modelById :: Word32 -> WingModel
modelById i = go modelByIdTable
  where
    go ((k, m) : rest)
      | i == k    = m
      | otherwise = go rest
    go [] = kestrelModel

-- Deliberately an explicit assoc-list scan, not a dense case. Under -O2 the
-- dense 8-way case compiles to a relative jump table, and GHC's Windows
-- standalone foreign-library build mis-relocates those 32-bit offsets under
-- ASLR (crash: read from 0xffffffffffffffff). A list scan lowers to a loop
-- with no jump table, so -O2 stays safe.
modelByIdTable :: [(Word32, WingModel)]
modelByIdTable =
  [ (0, ravenModel)        -- RavenCrow (nature valley)
  , (1, prototypeModel)    -- Prototype (training arena)
  , (2, kestrelModel)      -- Kestrel / falcon (Shiomori coast)
  , (3, turtleModel)       -- Neon turtle (void level)
  , (4, kestrelLightModel) -- Kestrel light (25 g, thinner rods, D43S servo)
  , (6, aetherMantaModel)  -- AetherManta (29 g, 13° horizontal mount, D43S servo)
  , (7, duneModel)         -- Dune ornithopter (four wings, two pairs, no tail)
  , (8, arthurModel)       -- Arthurdactylus (giant 4.5 m gearbox ornithopter, forward-swept)
  ]

-- | A model's dry mass by id — the C++ host reads this to set the Chaos body
-- mass, so per-model mass lives with the model config, never as a C++ constant.
b2f_math_get_model_mass_kg :: Word32 -> IO Double
b2f_math_get_model_mass_kg = pure . wmMassKg . modelById

-- | Force the built-in wing-model CAFs (planform resampling, elastic beam/
-- twist tables, flap inertia) to WHNF at RTS init. In the standalone Windows
-- foreign-library build the first FFI call that lazily forces a model CAF
-- (e.g. @get_model_mass_kg 2@ -> @wmMassKg kestrelModel@) corrupts a closure
-- pointer and fastfails; forcing them here, on a freshly initialised RTS,
-- keeps the lazy evaluation out of the host's hot path. Cheap and idempotent.
b2f_math_prime_models :: IO ()
b2f_math_prime_models = do
  _ <- mapM (evaluate . wmMassKg) allBuiltins
  pure ()
  where
    allBuiltins =
      [ ravenModel, prototypeModel, kestrelModel, turtleModel
      , kestrelLightModel, aetherMantaModel, duneModel, duneBackModel, arthurModel
      ]

-- | Load a @.b2f-model@ manifest (JSON text) into the runtime catalog, keyed by
-- the model's @name@. Returns 1 on success (model registered and selectable by
-- name), 0 on parse/validation failure. Additive ABI v20 extension — the
-- exchange/custom-model entry point; old hosts simply never call it.
b2f_math_load_model :: CString -> IO Int32
b2f_math_load_model jsonPointer
  | jsonPointer == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      text <- peekCString jsonPointer
      result <- loadModelFromManifestText text
      pure (case result of Right _ -> 1; Left _ -> 0)
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- | Select the bird's physical model by its catalog @name@ (as loaded by
-- 'b2f_math_load_model' or one of the built-ins). Returns 1 on success, 0 if
-- the name is unknown. Additive ABI v20 extension — the name-based counterpart
-- of the legacy id-based 'b2f_math_set_wing_model'.
b2f_math_set_wing_model_by_name :: Ptr () -> CString -> IO Int32
b2f_math_set_wing_model_by_name contextPointer namePointer
  | contextPointer == nullPtr || namePointer == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      name <- peekCString namePointer
      mModel <- lookupModelByName name
      case mModel of
        Nothing -> pure 0
        Just model -> do
          contextRef <- deRefStablePtr (castPtrToStablePtr contextPointer :: StablePtr (IORef FwContext))
          let backModel = if name == "dune" then Just duneBackModel else Nothing
          modifyIORef' contextRef (\context -> context { fwcModel = model, fwcMass = wmMassKg model, fwcModelBack = backModel })
          pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- | Select the propulsion drive (additive ABI v23, extended v24). A gearbox is
-- a DISTINCT drive — one motor crank flaps both wings at a fixed
-- amplitude/dihedral with tail-only control — not a servo rename.
-- @propulsionType@ 0 = servo pair, 1 = gearbox. @motorPointer@ is 6 doubles
-- [no_load_rotor_deg_s, stall_torque_nm, stall_current_a, rotor_inertia,
-- reference_voltage, gear_ratio] (0 = use default). @ampDeg@/@dihedralDeg@ are
-- the fixed gearbox stroke geometry; @elevonVDeg@ is the split-elevon V-angle
-- (dihedral +, anhedral -, the tail cant) used by tail-only control.
-- Returns 1 on success; the loop state's tangent is reset so the new solver
-- path starts from a fresh Jacobian.
b2f_math_set_propulsion :: Ptr () -> Word32 -> Ptr () -> Double -> Double -> Double -> IO Int32
b2f_math_set_propulsion contextPointer propulsionType motorPointer ampDeg dihedralDeg elevonVDeg
  | contextPointer == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      motor <- peekMotor motorPointer
      contextRef <- deRefStablePtr (castPtrToStablePtr contextPointer :: StablePtr (IORef FwContext))
      modifyIORef' contextRef $ \context ->
        let st = fwcState context
            newType = if propulsionType == 1 then GearboxPropulsion else ServoPropulsion
            clampedDihedralDeg = clampRange (-45) 45 dihedralDeg
            newState = st
              { fvPropulsion = newType
              , fvMotor = motor
              , fvGearboxAmpDeg = clampRange 1 90 ampDeg
              , fvGearboxCentreDeg = clampedDihedralDeg
              , fvUnisonDihedralRad = radians clampedDihedralDeg
              , fvElevonCantDeg = clampRange (-60) 60 elevonVDeg
              , fvCrankPhase = 0
              , fvCrankRate = 0
              , fvTangent = Nothing
              }
        in context { fwcState = newState }
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- | Set the split-elevon V-tail mix weights (additive ABI v34). Each weight is
-- signed [-100..100] and scales how much of its stick channel feeds the
-- inverted-V ruddervator: aileron (roll) and rudder (yaw) feed the elevon
-- differential, elevator (pitch) feeds the common incidence. This is the
-- firmware-side V-tail mixer, so a servo bird with a split tail is tunable
-- independently of the wing authority scales. Returns 1 on success.
b2f_math_set_vtail_mix :: Ptr () -> Double -> Double -> Double -> IO Int32
b2f_math_set_vtail_mix contextPointer aileronMix elevatorMix rudderMix
  | contextPointer == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      contextRef <- deRefStablePtr (castPtrToStablePtr contextPointer :: StablePtr (IORef FwContext))
      modifyIORef' contextRef $ \context ->
        let st = fwcState context
            newState = st
              { fvTailAileronMix = clampRange (-100) 100 aileronMix
              , fvTailElevatorMix = clampRange (-100) 100 elevatorMix
              , fvTailRudderMix = clampRange (-100) 100 rudderMix
              }
        in context { fwcState = newState }
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- | Marshal the optional motor-config block (6 doubles) into a 'MotorSpec'.
-- A null pointer or any non-positive field falls back to the default motor.
peekMotor :: Ptr () -> IO MotorSpec
peekMotor pointer
  | pointer == nullPtr = pure defaultMotorSpec
  | otherwise = do
      values <- mapM (peekElemOff (castPtr pointer :: Ptr CDouble)) [0 .. 5]
      case map (\(CDouble value) -> value) values of
        [speed, stallTorque, stallCurrent, rotorInertia, refVoltage, gearRatio] ->
          pure (defaultMotorSpec
            { motorKv = if speed > 0 then speed else motorKv defaultMotorSpec
            , motorStallTorqueNm = if stallTorque > 0 then stallTorque else motorStallTorqueNm defaultMotorSpec
            , motorStallCurrentA = if stallCurrent > 0 then stallCurrent else motorStallCurrentA defaultMotorSpec
            , motorRotorInertia = if rotorInertia > 0 then rotorInertia else motorRotorInertia defaultMotorSpec
            , motorReferenceVoltage = if refVoltage > 0 then refVoltage else motorReferenceVoltage defaultMotorSpec
            , motorGearRatio = if gearRatio > 0 then gearRatio else motorGearRatio defaultMotorSpec
            })
        _ -> pure defaultMotorSpec

-- | Number of models in the runtime catalog (built-ins + loaded). Additive ABI
-- v20 extension; pairs with 'b2f_math_get_model_name' for enumeration.
b2f_math_get_model_count :: IO Word32
b2f_math_get_model_count = fromIntegral <$> modelCount

-- | Name of the catalog model at @index@ (0-based, alphabetical), written
-- NUL-terminated into the caller's buffer of @bufferSize@ bytes. Returns 1 on
-- success, 0 if the index is out of range or the buffer is too small.
b2f_math_get_model_name :: Word32 -> Ptr CChar -> Word32 -> IO Int32
b2f_math_get_model_name index buffer bufferSize
  | buffer == nullPtr || bufferSize < 2 = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      mName <- modelNameAt (fromIntegral index)
      case mName of
        Nothing -> pure 0
        Just name -> do
          let budget = fromIntegral bufferSize - 1
              cs = map (fromIntegral . fromEnum) (take budget name) :: [CChar]
          pokeArray buffer (cs ++ [0])
          pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- | Solver addon list of a model by @id@ (the same id space as
-- 'b2f_math_set_wing_model' / 'b2f_math_get_model_mass_kg'), joined by commas
-- and written NUL-terminated into the caller's buffer. This is the
-- config-driven counterpart of the hard-coded solver dispatch: the host reads
-- it to decide which flight-desk tabs/features apply (e.g. \"gearbox\" swaps
-- the servo tab for a motor tab). Returns 1 on success, 0 on failure.
b2f_math_get_model_solvers :: Word32 -> Ptr CChar -> Word32 -> IO Int32
b2f_math_get_model_solvers modelId buffer bufferSize
  | buffer == nullPtr || bufferSize < 2 = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      let name = wmName (modelById modelId)
      solvers <- lookupModelSolvers name
      let joined = if null solvers then "servo" else intercalate "," solvers
          budget = fromIntegral bufferSize - 1
          cs = map (fromIntegral . fromEnum) (take budget joined) :: [CChar]
      pokeArray buffer (cs ++ [0])
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

-- | Apply a complete live tuning profile to an existing firmware-vehicle
-- context. Servo, battery and the exposed controller knobs are swapped in
-- place; the loop state (oscillator, strips, envelope, resonance) is kept, so
-- edits are smooth and take effect on the next step.
b2f_math_reconfigure_firmware_vehicle :: Ptr () -> Ptr () -> IO Int32
b2f_math_reconfigure_firmware_vehicle contextPointer tuningPointer
  | contextPointer == nullPtr || tuningPointer == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      tuning <- peekTuning tuningPointer
      contextRef <- deRefStablePtr (castPtrToStablePtr contextPointer :: StablePtr (IORef FwContext))
      context <- readIORef contextRef
      writeIORef contextRef (applyTuning tuning context)
      pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

peekTuning :: Ptr () -> IO TuningConfig
peekTuning pointer = do
 values <- mapM (peekElemOff (castPtr pointer :: Ptr CDouble)) [0 .. 31]
 case map (\(CDouble value) -> value) values of
   [speed, stall, backdrive, voltage, resistance, capacity, cRating, burstRating, freq, tailElev, glide, ferocity, aileron, elevator, flapCentre, mass, verticalMount, returnFerocity, yawScale, strokeSkew, returnSkew, shapeMix, thrustShapeMix, thrustExpo, aileronSkewMix, throttleSkewRateMix, aileronSkewRateMix, elevatorFerocityMix, phaseShift, backStroke, backCentre, backAileron] ->
     pure (TuningConfig speed stall backdrive voltage resistance capacity cRating burstRating freq tailElev glide ferocity aileron elevator flapCentre mass verticalMount returnFerocity yawScale strokeSkew returnSkew shapeMix thrustShapeMix thrustExpo aileronSkewMix throttleSkewRateMix aileronSkewRateMix elevatorFerocityMix phaseShift backStroke backCentre backAileron)
   _ -> error "unreachable tuning layout"

applyTuning :: TuningConfig -> FwContext -> FwContext
applyTuning t ctx =
  let servo = servoFromNominal
        (servoName (fwcServo ctx))
        (max 1 (tgServoSpeed t))
        (max 0 (tgStallTorque t))
        (max 0 (tgBackdrive t))
      cRate = clampRange 1 200 (tgBatteryCRating t)
      battery = (fwcBattery ctx)
        { batteryNominalVoltage = max 0 (tgBatteryVoltage t)
        , batteryInternalResistanceOhm = max 0 (tgBatteryResistance t)
        , batteryCapacityAh = max 0 (tgBatteryCapacity t)
        , batteryCRating = cRate
        , batteryBurstCRating = max cRate (clampRange 1 400 (tgBatteryBurstCRating t))
        }
      profile = (fwProfile (fwcParams ctx))
        { profTailElevatorAngleDeg = clampRange (-15) 15 (tgTailElevatorAngleDeg t)
        , profGlideAngleDeg = clampRange (-15) 15 (tgGlideAngleDeg t)
        , profStrokeFerocity = clampRange 0 100 (tgStrokeFerocity t)
        , profReturnFerocity = clampRange 0 100 (tgReturnFerocity t)
        , profAileronScale = clampRange 0 100 (tgAileronScale t)
        , profElevatorScale = clampRange 0 100 (tgElevatorScale t)
        , profRudderAmplitudeDiff = clampRange 0 100 (tgYawScale t)
        , profStrokeSkew = clampRange (-100) 100 (tgStrokeSkew t)
        , profReturnSkew = clampRange (-100) 100 (tgReturnSkew t)
        , profFerocityShapeMix = clampRange 0 100 (tgShapeMix t)
        , profThrottleThrustShapeMix = clampRange 0 100 (tgThrottleThrustShapeMix t)
        , profThrottleThrustExpo = clampRange (-100) 100 (tgThrottleThrustExpo t)
        , profAileronSkewMix = clampRange 0 100 (tgAileronSkewMix t)
        , profThrottleSkewRateMix = clampRange 0 100 (tgThrottleSkewRateMix t)
        , profAileronSkewRateMix = clampRange 0 100 (tgAileronSkewRateMix t)
        , profElevatorFerocityMix = clampRange 0 100 (tgElevatorFerocityMix t)
        }
      -- Preserve the requested frequency. The mixer limits cadence using the
      -- actual arc and waveform derivative, once all control mixes are known.
      -- Adding body mass does not change the requested motion or wing geometry.
      servoSpeedDegS = max 1 (servoNominalSpeedDegPerSec servo)
      flapBaseFreqDh = clampRange 10 200 (tgFlapBaseFreqDh t)
      params = (fwcParams ctx)
        { fwServoSpeedMs = 60000 / servoSpeedDegS
        , fwFlapBaseFreqDh = flapBaseFreqDh
        , fwFlapCentreDeg = clampRange (-15) 15 (tgFlapCentreDeg t)
        , fwVerticalMountIncidenceDeg = clampRange (-15) 15 (tgVerticalMountAngleDeg t)
        , fwProfile = profile
        , fwPhaseShiftDeg = clampRange (-180) 180 (tgPhaseShiftDeg t)
        , fwBackStrokeScale = clampRange 0 100 (tgBackStrokeScale t)
        , fwBackCentreDeg = clampRange (-40) 40 (tgBackCentreDeg t)
        , fwBackAileronScale = clampRange 0 100 (tgBackAileronScale t)
        }
  in ctx { fwcServo = servo, fwcBattery = battery, fwcParams = params, fwcMass = max 0.01 (tgBodyMassKg t), fwcState = (fwcState ctx) {fvTangent=Nothing} }

clampRange :: Double -> Double -> Double -> Double
clampRange lo hi = max lo . min hi

-- | Clamp a 3-vector's magnitude to a ceiling, preserving direction. A divergent
-- strip (or an unreachable airspeed) can produce a *finite* force/moment far in
-- excess of anything physical; this bounds the impulse before it reaches the host.
clampVecMag :: Double -> Vec3 -> Vec3
clampVecMag cap v@(Vec3 a b c) =
  let m = sqrt (a*a + b*b + c*c)
  in if m <= cap then v else scaleVec (cap / m) v

b2f_math_step_firmware_vehicle :: Ptr () -> Ptr () -> Ptr () -> Ptr () -> IO Int32
b2f_math_step_firmware_vehicle contextPointer pilotPointer bodyPointer outputPointer
  | contextPointer == nullPtr || pilotPointer == nullPtr
      || bodyPointer == nullPtr || outputPointer == nullPtr = pure 0
  | otherwise = run `catch` failure
  where
    run = do
      contextRef <- deRefStablePtr (castPtrToStablePtr contextPointer :: StablePtr (IORef FwContext))
      context <- readIORef contextRef
      pilot <- peekPilot pilotPointer
      body <- peekBody bodyPointer
      if all (\v -> not (isNaN v || isInfinite v))
           [piThrottle pilot, piRoll pilot, piPitch pilot, piYaw pilot]
        then pure () else ioError (userError "nonfinite pilot input")
      let rc = pilotToRc pilot
          (output, nextState) = case fwcModelBack context of
            Nothing -> stepFirmwareVehicleWithMassInertia (fwcMass context) (bodyRollInertia body) (piCoupled pilot) rc (fwcParams context)
                         (fwcServo context) (fwcBattery context) (fwcModel context)
                         (bodyDelta body) (bodyVel body) (bodyRates body)
                         (bodyGroundClearance body) (bodyUp body) (fwcState context)
            Just backModel -> stepFirmwareVehicleQuad (fwcMass context) (bodyRollInertia body) (piCoupled pilot) rc (fwcParams context)
                         (fwcServo context) (fwcBattery context) (fwcModel context) backModel
                         (bodyDelta body) (bodyVel body) (bodyRates body)
                         (bodyGroundClearance body) (bodyUp body) (fwcState context)
      let Vec3 fx fy fz = totalForceN output
          Vec3 mx my mz = totalMomentNm output
          finiteOut = all (\v -> not (isNaN v || isInfinite v)) [fx, fy, fz, mx, my, mz]
          mass = max 0.001 (fwcMass context)
          -- Mass-scaled physical ceilings. A real ornithopter holds ~1 g in
          -- hover and 2-3 g in a hard pull-up, so 6 g of force / 3 g·m of
          -- moment leaves every reachable manoeuvre unclamped while stopping a
          -- divergent strip at unreachable airspeed from spinning the host body
          -- up (the positive feedback moment -> rate -> wingtip airspeed ->
          -- force). The raw surface force is clamped too, so the host's CG-shift
          -- correction never sees the pre-clamp multi-hundred-N spike.
          forceCap  = 6 * mass * 9.81
          momentCap = 3 * mass * 9.81
          output' = output
            { totalForceN  = clampVecMag forceCap (Vec3 fx fy fz)
            , totalMomentNm = clampVecMag momentCap (Vec3 mx my mz) }
          nextState' = nextState { fvExternalForce = clampVecMag forceCap (fvExternalForce nextState) }
      if outputFlags output /= 0 || not finiteOut
        then do
          -- Divergence guard: a transient strip blow-up (flag 2) or a non-finite
          -- force/moment must NOT disarm the host. Emit a zero impulse and keep the
          -- last good state (the abort already discarded the bad step), so the C++
          -- host stays armed and the next step re-integrates from the last valid
          -- state instead of treating the solver as crashed and recreating it.
          let zeroOut = output' { totalForceN = zeroVec, totalMomentNm = zeroVec
                                , totalMechanicalPowerW = 0, maxSeparation = 0, outputFlags = 0 }
          pokeFwOutput outputPointer zeroOut (fwcState context)
          pure 1
        else do
          -- Force/marshal before committing: an exception must not poison the context.
          -- A non-finite force/moment (a divergent strip or degenerate hinge) must
          -- never reach the host — emit no impulse and keep the last good state.
          -- A finite-but-absurd impulse (divergent strip at unreachable airspeed) is
          -- clamped to a mass-scaled ceiling so it cannot blow the host body up.
          pokeFwOutput outputPointer output' nextState'
          writeIORef contextRef context { fwcState = nextState' }
          pure 1
    failure :: SomeException -> IO Int32
    failure _ = pure 0

peekConfig :: Ptr () -> IO FwConfig
peekConfig pointer = do
  values <- mapM (peekElemOff (castPtr pointer :: Ptr CDouble)) [0 .. 5]
  case map (\(CDouble value) -> value) values of
    [speed, stall, backdrive, voltage, resistance, capacity] ->
      pure (FwConfig speed stall backdrive voltage resistance capacity)
    _ -> pure (FwConfig 0 0 0 0 0 0)

peekPilot :: Ptr () -> IO PilotInput
peekPilot pointer = do
  values <- mapM (peekElemOff (castPtr pointer :: Ptr CDouble)) [0 .. 6]
  case map (\(CDouble value) -> value) values of
    [throttle, roll, pitch, yaw, speedMod, phaseMod, coupled] ->
      pure (PilotInput throttle roll pitch yaw (clampRange 0 1 speedMod) (clampRange 0 1 phaseMod) (coupled >= 0.5))
    _ -> pure defaultPilotInput

data BodyState = BodyState
  { bodyDelta :: !Double
  , bodyVel :: !Vec3
  , bodyRates :: !Vec3
  , bodyRollInertia :: !Double
  , bodyGroundClearance :: !Double  -- ^ body-origin height above the surface below [m] (ABI v11)
  , bodyUp :: !Vec3                 -- ^ world-up in body frame; zero disables gravity coupling (ABI v13)
  }

peekBody :: Ptr () -> IO BodyState
peekBody pointer = do
  values <- mapM (peekElemOff (castPtr pointer :: Ptr CDouble)) [0 .. 11]
  case map (\(CDouble value) -> value) values of
    [dt, lvx, lvy, lvz, avx, avy, avz, ground, inertia, upx, upy, upz] ->
      pure (BodyState dt (Vec3 lvx lvy lvz) (Vec3 avx avy avz) inertia ground (Vec3 upx upy upz))
    _ -> pure (BodyState 0 zeroVec zeroVec 0 0 (Vec3 0 0 1))

pokeFwOutput :: Ptr () -> VehicleOutput -> FirmwareVehicleState -> IO ()
pokeFwOutput pointer output state = do
  let Vec3 fx fy fz = totalForceN output
      Vec3 mx my mz = totalMomentNm output
      leftFlap = servoAngleDeg (fvServoLeft state)
      rightFlap = servoAngleDeg (fvServoRight state)
      backLeftFlap = fvBackPrevFlapL state * 180 / pi
      backRightFlap = fvBackPrevFlapR state * 180 / pi
      soc = fvBatterySoc state
      pe = fvPhaseEnvelope state
      rp = fvResponsePhase state
      isFlapping = fwWasFlapping (fvFirmware state)
      doubles = [fx, fy, fz, mx, my, mz, totalMechanicalPowerW output
                , maxSeparation output, leftFlap, rightFlap, backLeftFlap, backRightFlap, soc
                , phaseEnvelope pe, phaseCoverage pe
                , rpPhaseError rp, fwKGainMod (fvFirmware state)
                , fvFlapHz state]
      doublePointer = castPtr pointer :: Ptr CDouble
  sequence_ [pokeElemOff doublePointer index (CDouble value) | (index, value) <- zip [0 ..] doubles]
  let flags = if isFlapping then 1 else 0 :: Word32
  pokeByteOff pointer 144 (CUInt flags)

posOr :: Double -> Double -> Double
posOr fallback value = if value > 0 then value else fallback
foreign export ccall "hs_b2f_math_get_mass_properties" b2f_math_get_mass_properties :: Ptr () -> Double -> Ptr () -> IO Int32
b2f_math_get_mass_properties :: Ptr () -> Double -> Ptr () -> IO Int32
b2f_math_get_mass_properties ctx cgX out
 | ctx == nullPtr || out == nullPtr || isNaN cgX || isInfinite cgX = pure 0
 | otherwise = run `catch` failure
 where
  run = do
   ref <- deRefStablePtr (castPtrToStablePtr ctx :: StablePtr (IORef FwContext))
   state <- readIORef ref
   let total=fwcMass state
       mBack=fwcModelBack state
       wingCount=2*(1+case mBack of Just _ -> 1; Nothing -> 0)
       (body,wing,tailMass)=airframeMasses wingCount total
       (ix,iy,iz)=case mBack of
                     Just back -> airframeInertiaQuad (fwcModel state) back total cgX
                     Nothing   -> airframeInertia (fwcModel state) total cgX
       values=[total,body,wing,tailMass,ix,iy,iz]
   sequence_ [pokeElemOff (castPtr out :: Ptr CDouble) i (CDouble v) | (i,v) <- zip [0..] values]
   pure 1
  failure :: SomeException -> IO Int32
  failure _ = pure 0